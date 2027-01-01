// KidsUI file transfer: the screen. Included by kids_screens.c.
// It runs kidsui-files.elf (src/files.c) for as long as it is open, and shows how to reach it. Nothing is saved:
// after closing, sleeping or switching off the server is gone.
#include <signal.h>
#include <sys/wait.h>
#include "qrcodegen.h"

#define KIDS_FILES_PROGRAM SYSTEM_PATH "/bin/kidsui-files.elf"
#define KIDS_FILES_PORT "80"
#define KIDS_FILES_AWAKE (5*60*1000) // no sleep by itself this long after the phone or computer did something

static struct Kids_Server {
	pid_t pid;
	int in, out;		// its stdin, which ends it when closed, and what it says
	char text[1024];	// an unfinished line
	int len;
	int port, connected, copying, sending;
	long long done, total;
	uint32_t active_at;
	char name[256], last[256], error[160];
} kids_server;

// closing its stdin ends it. After a second it is ended the hard way
static void Kids_stopServer(void) {
	if (kids_server.pid<=0) return;
	close(kids_server.in);
	int gone = 0;
	for (int i=0; i<100 && !gone; i++) {
		gone = waitpid(kids_server.pid, NULL, WNOHANG)!=0;
		if (!gone) usleep(10000);
	}
	if (!gone) {
		kill(kids_server.pid, SIGKILL);
		waitpid(kids_server.pid, NULL, 0);
	}
	close(kids_server.out);
	kids_server.pid = 0;
}

static int Kids_startServer(const char* address, const char* pin) {
	int in[2], out[2];
	memset(&kids_server, 0, sizeof(kids_server));
	if (pipe2(in, O_CLOEXEC)) return 0;
	if (pipe2(out, O_CLOEXEC)) { close(in[0]); close(in[1]); return 0; }
	char secret[24];
	snprintf(secret, sizeof(secret), "KIDSUI_PIN=%s", pin);
	char* env[] = { secret, NULL }; // the PIN goes nowhere else
	pid_t pid = fork();
	if (!pid) {
		dup2(in[0], 0);
		dup2(out[1], 1);
		for (int fd=3; fd<1024; fd++) close(fd); // nothing of the menu's
		const char* model = getenv("DEVICE");
		// the system card and the model are for the save backup
		execle(KIDS_FILES_PROGRAM, "kidsui-files.elf", address, KIDS_FILES_PORT, SDCARD_PATH, "/mnt/mmc", model ? model : "unknown", (char*)NULL, env);
		_exit(127);
	}
	close(in[0]);
	close(out[1]);
	if (pid<0) { close(in[1]); close(out[0]); return 0; }
	fcntl(out[0], F_SETFL, O_NONBLOCK);
	kids_server.pid = pid;
	kids_server.in = in[1];
	kids_server.out = out[0];
	return 1;
}

static void Kids_serverSaid(char* line) {
	struct Kids_Server* s = &kids_server;
	int at = 0;
	if (!strncmp(line,"ready ",6)) s->port = atoi(line+6);
	else if (!strcmp(line,"idle")) s->connected = 0;
	else if (!strcmp(line,"connected")) { s->connected = 1; s->error[0] = '\0'; }
	else if (!strcmp(line,"active")) s->active_at = SDL_GetTicks();
	else if ((!strncmp(line,"up ",3) && sscanf(line+3, "%lld %lld %n", &s->done, &s->total, &at)==2 && at) ||
		(!strncmp(line,"down ",5) && sscanf(line+5, "%lld %lld %n", &s->done, &s->total, &at)==2 && at)) {
		s->sending = line[0]=='d';
		snprintf(s->name, sizeof(s->name), "%s", line+(s->sending ? 5 : 3)+at);
		s->copying = 1;
		s->active_at = SDL_GetTicks();
		s->error[0] = s->last[0] = '\0';
	}
	else if (!strncmp(line,"done ",5)) { s->copying = 0; s->error[0] = '\0'; snprintf(s->last, sizeof(s->last), "%s", line+5); }
	else if (!strncmp(line,"error ",6)) { s->copying = 0; snprintf(s->error, sizeof(s->error), "%s", line+6); }
}
// takes in what the server said. Returns 1 when something changed, -1 when the server is gone
static int Kids_serverRead(void) {
	struct Kids_Server* s = &kids_server;
	int changed = 0;
	while (1) {
		ssize_t n = read(s->out, s->text+s->len, sizeof(s->text)-1-s->len);
		if (n==0) return -1;
		if (n<0) return changed;
		s->len += n;
		char* end;
		while ((end = memchr(s->text, '\n', s->len))) {
			*end = '\0';
			Kids_serverSaid(s->text);
			changed = 1;
			s->len -= end+1 - s->text;
			memmove(s->text, end+1, s->len);
		}
		if (s->len>=(int)sizeof(s->text)-1) s->len = 0;
	}
}

// 4 digits, every one as likely as the others, and none that is easy to guess
static int Kids_newPin(char* pin) {
	char code[5];
	Kids_getCode(code);
	int fd = open("/dev/urandom", O_RDONLY), ok = 0;
	while (fd>=0 && !ok) {
		uint32_t n;
		if (read(fd, &n, 4)!=4) break;
		if (n >= UINT32_MAX - UINT32_MAX%10000) continue;
		sprintf(pin, "%04u", (unsigned)(n%10000));
		ok = strcmp(pin,"1337") && strcmp(pin,code) && !(pin[0]==pin[1] && pin[1]==pin[2] && pin[2]==pin[3]);
	}
	if (fd>=0) close(fd);
	return ok;
}

static int Kids_wifiAddress(struct WIFI_connection* net) {
	memset(net, 0, sizeof(*net));
	WIFI_connectionInfo(net);
	return net->valid && net->ip[0] && strcmp(net->ip, "0.0.0.0");
}

static void Kids_cut(TTF_Font* f, char* str, int max) { // str needs 3 bytes to spare
	int w = 0, n = strlen(str);
	TTF_SizeUTF8(f, str, &w, NULL);
	while (w>max && n>0) {
		do n--; while (n>0 && (str[n]&0xc0)==0x80);
		strcpy(str+n, "\xe2\x80\xa6"); // …
		TTF_SizeUTF8(f, str, &w, NULL);
	}
}

static void Kids_drawQR(SDL_Surface* screen, const char* text, int x, int y, int room) {
	uint8_t qr[qrcodegen_BUFFER_LEN_FOR_VERSION(10)], tmp[qrcodegen_BUFFER_LEN_FOR_VERSION(10)];
	if (!qrcodegen_encodeText(text, tmp, qr, qrcodegen_Ecc_MEDIUM, 1, 10, qrcodegen_Mask_AUTO, true)) return;
	int n = qrcodegen_getSize(qr), dot = room/(n+8), size = dot*(n+8); // 4 white dots all round
	x += (room-size)/2;
	SDL_FillRect(screen, &(SDL_Rect){x,y,size,size}, SDL_MapRGB(screen->format,255,255,255));
	for (int j=0; j<n; j++) for (int i=0; i<n; i++)
		if (qrcodegen_getModule(qr, i, j)) SDL_FillRect(screen, &(SDL_Rect){x+(i+4)*dot,y+(j+4)*dot,dot,dot}, SDL_MapRGB(screen->format,0,0,0));
}

static void Kids_drawFiles(SDL_Surface* screen, const char* ip, const char* ssid, const char* pin) {
	struct Kids_Server* s = &kids_server;
	int ox = (screen->w-640)/2, oy = (screen->h-480)/2; // laid out for 640x480, centred on larger screens
	int cx = ox+466;
	char address[64], url[80], line[300];
	if (s->port==80) snprintf(address, sizeof(address), "http://%s", ip);
	else snprintf(address, sizeof(address), "http://%s:%d", ip, s->port);
	snprintf(url, sizeof(url), "%s/#%s", address, pin);

	GFX_clear(screen);
	Kids_text(screen, font.large, "File transfer", COLOR_WHITE, screen->w/2, oy+30);
	Kids_drawQR(screen, url, ox+16, oy+62, 266);
	Kids_text(screen, font.small, "Scan the code, or open", COLOR_LIGHT_TEXT, cx, oy+84);
	int w = 0;
	TTF_SizeUTF8(font.small, address, &w, NULL);
	Kids_text(screen, w>336 ? font.tiny : font.small, address, COLOR_WHITE, cx, oy+116);
	snprintf(line, sizeof(line)-3, "Wi-Fi: %s", ssid);
	Kids_cut(font.small, line, 336);
	Kids_text(screen, font.small, line, COLOR_LIGHT_TEXT, cx, oy+164);
	Kids_text(screen, font.small, "PIN", COLOR_LIGHT_TEXT, cx, oy+212);
	sprintf(line, "%c %c %c %c", pin[0], pin[1], pin[2], pin[3]);
	SDL_Surface* text = TTF_RenderUTF8_Blended(font.large, line, COLOR_WHITE);
	if (text) {
		SDL_BlitScaled(text, NULL, screen, &(SDL_Rect){cx-text->w, oy+264-text->h, text->w*2, text->h*2});
		SDL_FreeSurface(text);
	}

	if (s->copying) {
		char name[260], percent[24];
		snprintf(name, sizeof(name)-3, "%s", s->name);
		Kids_cut(font.small, name, 400);
		int p = s->total>0 ? (int)(s->done*100/s->total) : 0;
		snprintf(percent, sizeof(percent), ", %d%%", p);
		snprintf(line, sizeof(line), "%s %s%s", s->sending ? "Sending" : "Copying", name, percent);
		Kids_text(screen, font.small, line, COLOR_WHITE, screen->w/2, oy+352);
		SDL_FillRect(screen, &(SDL_Rect){ox+120,oy+376,400,10}, SDL_MapRGB(screen->format,48,48,48));
		SDL_FillRect(screen, &(SDL_Rect){ox+120,oy+376,p*4,10}, SDL_MapRGB(screen->format,255,255,255));
	}
	else {
		if (s->error[0]) snprintf(line, sizeof(line)-3, "%s", s->error);
		else if (s->last[0]) snprintf(line, sizeof(line)-3, "Done: %s", s->last);
		else strcpy(line, s->connected ? "Connected" : "Waiting for a phone or computer");
		Kids_cut(font.small, line, 600);
		Kids_text(screen, font.small, line, s->error[0] ? KIDS_AMBER : COLOR_LIGHT_TEXT, screen->w/2, oy+352);
	}
	GFX_blitButtonGroup((char*[]){ "B","CLOSE", NULL }, 0, screen, 1);
	GFX_flip(screen);
}

// waits for Wi-Fi to be connected. Returns 0 when the person gave up, or it did not come
static int Kids_waitForWifi(SDL_Surface* screen, struct WIFI_connection* net) {
	uint32_t start = SDL_GetTicks(), next = 0;
	int dirty = 1, show_setting = 0;
	kids_slept = 0;
	PAD_reset();
	while (1) {
		GFX_startFrame();
		PAD_poll();
		if (PAD_justPressed(BTN_B)) return 0;
		if (SDL_GetTicks()>=next) {
			if (Kids_wifiAddress(net)) return 1;
			next = SDL_GetTicks()+1000;
		}
		if (SDL_GetTicks()-start>=30000) {
			Kids_ask(screen, "No Wi-Fi connection", "Connect to Wi-Fi under Network\nin this menu, then try again.", NULL);
			return 0;
		}
		PWR_update(&dirty, &show_setting, NULL, Kids_afterSleep);
		if (kids_slept || Kids_isLocked()) return 0;
		if (dirty) {
			GFX_clear(screen);
			Kids_text(screen, font.large, "Connecting to Wi-Fi", COLOR_WHITE, screen->w/2, screen->h/2);
			GFX_blitButtonGroup((char*[]){ "B","CANCEL", NULL }, 0, screen, 1);
			GFX_flip(screen);
			dirty = 0;
		}
		else GFX_sync();
	}
}

// the open screen, with the server running. Returns a message when it has to close by itself
static const char* Kids_shareFiles(SDL_Surface* screen, struct WIFI_connection* net, const char* pin) {
	struct WIFI_connection now_net;
	uint32_t start = SDL_GetTicks(), checked = start, drawn = 0;
	int dirty = 1, show_setting = 0, asking = 0, changed = 1, misses = 0;
	static char why[160];
	kids_slept = 0;
	PAD_reset();
	while (1) {
		GFX_startFrame();
		PAD_poll();
		uint32_t now = SDL_GetTicks();

		int said = Kids_serverRead();
		if (said<0) {
			snprintf(why, sizeof(why), "%s", kids_server.error[0] ? kids_server.error : "Open it again to go on.");
			return why;
		}
		changed |= said;
		if (!kids_server.port && now-start>15000) return "It did not start.";

		if (asking) {
			if (PAD_justPressed(BTN_A)) return NULL;
			if (PAD_justPressed(BTN_B)) { asking = 0; dirty = 1; }
		}
		else if (PAD_justPressed(BTN_B)) {
			if (!kids_server.copying) return NULL;
			asking = 1;
			dirty = 1;
		}

		if (now-checked>=5000) {
			// a short hiccup must not end a long copy: only 3 failed readings in a row do, or another address
			int up = Kids_wifiAddress(&now_net);
			misses = up ? 0 : misses+1;
			if (misses>=3 || (up && strcmp(now_net.ip, net->ip))) return "The Wi-Fi connection was lost.";
			checked = SDL_GetTicks();
		}
		// the phone or computer is busy with us: no sleep by itself
		if (kids_server.active_at && SDL_GetTicks()-kids_server.active_at<KIDS_FILES_AWAKE) PWR_disableAutosleep();
		else PWR_enableAutosleep();

		PWR_update(&dirty, &show_setting, Kids_stopServer, Kids_afterSleep);
		if (kids_slept || Kids_isLocked() || !kids_server.pid) return NULL;

		if (dirty || (changed && !asking && now-drawn>=100)) {
			if (asking) {
				GFX_clear(screen);
				Kids_text(screen, font.large, "Stop copying?", COLOR_WHITE, screen->w/2, screen->h/2-SCALE1(60));
				Kids_lines(screen, font.medium, "A file that is not complete\nis not kept.", COLOR_LIGHT_TEXT, screen->h/2-SCALE1(36));
				GFX_blitButtonGroup((char*[]){ "B","BACK", "A","STOP", NULL }, 1, screen, 1);
				GFX_flip(screen);
			}
			else if (kids_server.port) Kids_drawFiles(screen, net->ip, net->ssid, pin);
			drawn = now;
			changed = dirty = 0;
		}
		else GFX_sync();
	}
}

void Kids_files(SDL_Surface* screen) {
	struct WIFI_connection net;
	char pin[5];
	if (!WIFI_enabled()) {
		Kids_ask(screen, "Wi-Fi is off", "Switch it on under Network\nin this menu, then try again.", NULL);
		return;
	}
	if (!Kids_waitForWifi(screen, &net)) return;
	if (!Kids_newPin(pin) || !Kids_startServer(net.ip, pin)) {
		Kids_ask(screen, "File transfer stopped", "It did not start.", NULL);
		return;
	}
	const char* why = Kids_shareFiles(screen, &net, pin);
	Kids_stopServer();
	PWR_enableAutosleep();
	sync();
	if (why) Kids_ask(screen, "File transfer stopped", why, NULL);
	PAD_reset();
}
