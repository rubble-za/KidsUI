// KidsUI updates. Included by kids_screens.c.
// A release is two files at one address: kidsui-update.txt describes the update, kidsui-update.zip is the update.
// The description is signed. Only the holder of the private key can make one, so it does not matter who hosts the
// files or whether the connection can be trusted. The zip has to match the size and SHA-256 in the description.
#include <openssl/evp.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include "monocypher-ed25519.h"
#include "kids_key.h" // KIDS_PUBLIC_KEY, 32 bytes

#define KIDS_UPDATE_URL "https://github.com/" KIDSUI_UPDATE_REPO "/releases/latest/download"
#define KIDS_UPDATE_URL_PATH SHARED_USERDATA_PATH "/kidsui-update-url.txt" // another address, for example a NAS
#define KIDS_UPDATE_INFO "/tmp/kidsui-update.txt"
#define KIDS_UPDATE_PART SDCARD_PATH "/kidsui-update.part"
#define KIDS_UPDATE_ZIP SDCARD_PATH "/MinUI.zip" // the start file installs this one
#define KIDS_UPDATE_MAX (300*1024*1024L)

typedef struct Kids_Update { char version[16], sha256[65], notes[161]; long size; } Kids_Update;

static int Kids_hex(const char* str, unsigned char* out, int len) {
	for (int i=0; i<len; i++) {
		int v = 0;
		for (int j=0; j<2; j++) {
			char c = str[i*2+j];
			int d = c>='0' && c<='9' ? c-'0' : c>='a' && c<='f' ? c-'a'+10 : -1;
			if (d<0) return 0;
			v = v*16 + d;
		}
		out[i] = v;
	}
	return 1;
}

static int Kids_signedBy(const char* body, size_t len, const unsigned char* signature) {
	static const unsigned char key[32] = KIDS_PUBLIC_KEY;
	return crypto_ed25519_check(signature, key, (const unsigned char*)body, len)==0;
}

static int Kids_versionParts(const char* str, int* v) {
	int n = 0;
	return sscanf(str, "%d.%d.%d%n", &v[0], &v[1], &v[2], &n)==3 && !str[n] && v[0]>=0 && v[1]>=0 && v[2]>=0;
}
static int Kids_isNewer(const char* a, const char* b) {
	int x[3], y[3];
	if (!Kids_versionParts(a,x) || !Kids_versionParts(b,y)) return 0;
	for (int i=0; i<3; i++) if (x[i]!=y[i]) return x[i]>y[i];
	return 0;
}

// Format: "KIDSUI-UPDATE-1", "signature=<128 hex digits>", then the signed lines, each name=value.
static int Kids_readUpdate(const char* path, Kids_Update* u) {
	char data[4096], *body, *line, *save = NULL;
	unsigned char signature[64], hash[32];
	const char* head = "KIDSUI-UPDATE-1\nsignature=";
	memset(u, 0, sizeof(*u));
	FILE* file = fopen(path, "rb");
	if (!file) return 0;
	size_t len = fread(data, 1, sizeof(data)-1, file);
	fclose(file);
	data[len] = '\0';
	size_t start = strlen(head);
	if (len<start+130 || strlen(data)!=len || strncmp(data, head, start) || data[start+128]!='\n') return 0;
	if (!Kids_hex(data+start, signature, 64)) return 0;
	body = data+start+129;
	if (!Kids_signedBy(body, len-start-129, signature)) return 0;
	
	int device = 0, v[3];
	for (line=strtok_r(body,"\n",&save); line; line=strtok_r(NULL,"\n",&save)) {
		char* value = strchr(line, '=');
		if (!value) continue;
		*value++ = '\0';
		if (!strcmp(line,"version")) snprintf(u->version, sizeof(u->version), "%s", value);
		else if (!strcmp(line,"platform")) device = !strcmp(value, PLATFORM);
		else if (!strcmp(line,"size")) u->size = atol(value);
		else if (!strcmp(line,"sha256")) snprintf(u->sha256, sizeof(u->sha256), "%s", value);
		else if (!strcmp(line,"notes")) snprintf(u->notes, sizeof(u->notes), "%s", value);
	}
	return device && Kids_versionParts(u->version,v) && u->size>0 && u->size<=KIDS_UPDATE_MAX && strlen(u->sha256)==64 && Kids_hex(u->sha256,hash,32);
}

static int Kids_fileMatches(const char* path, Kids_Update* u) {
	unsigned char want[32], got[32], *buffer = malloc(1<<18);
	unsigned int n = 0;
	long size = 0;
	size_t len;
	FILE* file = fopen(path, "rb");
	EVP_MD_CTX* ctx = EVP_MD_CTX_new();
	int ok = file && ctx && buffer && Kids_hex(u->sha256,want,32) && EVP_DigestInit_ex(ctx, EVP_sha256(), NULL)==1;
	while (ok && (len = fread(buffer, 1, 1<<18, file))>0) { size += len; ok = EVP_DigestUpdate(ctx, buffer, len)==1; }
	ok = ok && !ferror(file) && EVP_DigestFinal_ex(ctx, got, &n)==1 && n==32 && size==u->size && !memcmp(want,got,32);
	EVP_MD_CTX_free(ctx);
	if (file) fclose(file);
	free(buffer);
	return ok;
}

static void Kids_updateUrl(char* url, int len, const char* name) {
	char base[256] = KIDS_UPDATE_URL, own[256] = "";
	if (exists(KIDS_UPDATE_URL_PATH)) getFile(KIDS_UPDATE_URL_PATH, own, sizeof(own));
	own[strcspn(own, " \t\r\n")] = '\0';
	if (prefixMatch("https://", own) || prefixMatch("http://", own)) strcpy(base, own);
	int n = strlen(base);
	while (n && base[n-1]=='/') base[--n] = '\0';
	snprintf(url, len, "%s/%s", base, name);
}

static void Kids_progress(SDL_Surface* screen, char* title, long done, long total) {
	GFX_clear(screen);
	Kids_text(screen, font.large, title, COLOR_WHITE, screen->w/2, screen->h/2-SCALE1(24));
	if (total) {
		int w = SCALE1(200), x = (screen->w-w)/2, y = screen->h/2;
		if (done>total) done = total;
		char info[64];
		sprintf(info, "%.1f of %.1f MB", done/1e6, total/1e6);
		SDL_FillRect(screen, &(SDL_Rect){x,y,w,SCALE1(6)}, SDL_MapRGB(screen->format,48,48,48));
		SDL_FillRect(screen, &(SDL_Rect){x,y,(int)((double)done*w/total),SCALE1(6)}, SDL_MapRGB(screen->format,255,255,255));
		Kids_text(screen, font.small, info, COLOR_LIGHT_TEXT, screen->w/2, y+SCALE1(22));
	}
	GFX_blitButtonGroup((char*[]){ "B","CANCEL", NULL }, 0, screen, 1);
	GFX_flip(screen);
}

// Downloads with the curl program that comes with NextUI. Returns its exit code, -1 when cancelled.
static int Kids_download(SDL_Surface* screen, char* title, const char* name, const char* path, long total) {
	char url[320], max[32];
	Kids_updateUrl(url, sizeof(url), name);
	sprintf(max, "%ld", total ? total : 4096L);
	const char* proto = prefixMatch("https://", url) ? "=https" : "=http,https";
	unlink(path);
	pid_t pid = fork();
	if (pid<0) return 2;
	if (!pid) {
		int null = open("/dev/null", O_RDWR);
		dup2(null, 0);
		execlp("curl", "curl", "-gqfsSL", "--proto", proto, "--proto-redir", proto, "--max-redirs", "5", "--connect-timeout", "15",
			"--speed-limit", "200", "--speed-time", "30", "--max-filesize", max, "-o", path, url, (char*)NULL);
		_exit(127);
	}
	long shown = -1;
	uint32_t next = 0;
	int status = 0;
	PAD_reset();
	while (1) {
		GFX_startFrame();
		PAD_poll();
		pid_t done = waitpid(pid, &status, WNOHANG);
		if (done==pid) return WIFEXITED(status) ? WEXITSTATUS(status) : 2;
		if (done<0) return 2;
		if (PAD_justPressed(BTN_B)) {
			kill(pid, SIGKILL);
			waitpid(pid, &status, 0);
			unlink(path);
			return -1;
		}
		struct stat st;
		long size = stat(path, &st) ? 0 : (long)st.st_size;
		if (size!=shown && SDL_GetTicks()>=next) {
			Kids_progress(screen, title, size, total);
			shown = size;
			next = SDL_GetTicks()+200;
		}
		else GFX_sync();
	}
}

static void Kids_downloadFailed(SDL_Surface* screen, int code) {
	LOG_info("update: curl exit %i\n", code);
	if (code<0) return;
	if (code==22) Kids_ask(screen, "No update found", "There is nothing at the update address yet.", NULL);
	else if (code==60 || code==77 || code==35) Kids_ask(screen, "No secure connection", "Check the date and time under System,\nthen try again.", NULL);
	else if (code==23) Kids_ask(screen, "Not saved", "The card is full or could not be written.", NULL);
	else if (code==5 || code==6 || code==7 || code==28 || code==56) Kids_ask(screen, "No internet connection", "Connect to Wi-Fi under Network\nin this menu, then try again.", NULL);
	else Kids_ask(screen, "The download failed", "Nothing was changed. Try again later.", NULL);
}

// Fetches the description. Right after unlocking Wi-Fi needs a few seconds to connect, so this tries again
// for 20 seconds while there is no connection. Returns what Kids_download does.
static int Kids_downloadInfo(SDL_Surface* screen) {
	char* title = "Looking for updates";
	uint32_t start = SDL_GetTicks();
	while (1) {
		int code = Kids_download(screen, title, "kidsui-update.txt", KIDS_UPDATE_INFO, 0);
		int offline = code==5 || code==6 || code==7 || code==28;
		if (!offline || !WIFI_enabled() || SDL_GetTicks()-start>=20000) return code;
		title = "Connecting to Wi-Fi";
		Kids_progress(screen, title, 0, 0);
		uint32_t again = SDL_GetTicks()+1000;
		while (SDL_GetTicks()<again) {
			GFX_startFrame();
			PAD_poll();
			if (PAD_justPressed(BTN_B)) return -1;
			GFX_sync();
		}
	}
}

static void Kids_runUpdate(SDL_Surface* screen) {
	Kids_Update u;
	unlink(KIDS_UPDATE_PART); // left over from an interrupted download
	int code = Kids_downloadInfo(screen);
	if (code) {
		Kids_downloadFailed(screen, code);
		return;
	}
	int ok = Kids_readUpdate(KIDS_UPDATE_INFO, &u);
	unlink(KIDS_UPDATE_INFO);
	if (!ok) {
		Kids_ask(screen, "Update refused", "It is not a KidsUI update for this handheld.\nNothing was changed.", NULL);
		return;
	}
	if (!Kids_isNewer(u.version, KIDSUI_VERSION)) {
		Kids_ask(screen, "KidsUI is up to date", "Version " KIDSUI_VERSION, NULL);
		return;
	}
	
	char title[64], message[256];
	sprintf(title, "KidsUI %s is available", u.version);
	snprintf(message, sizeof(message), "You have %s. Download %.0f MB?\n%s", KIDSUI_VERSION, u.size/1e6, u.notes);
	if (!Kids_ask(screen, title, message, "UPDATE")) return;
	if (!PWR_isCharging() && PWR_getBattery()<40) {
		Kids_ask(screen, "The battery is low", "Plug in the charger, then try again.", NULL);
		return;
	}
	struct statvfs fs;
	if (!statvfs(SDCARD_PATH, &fs) && (double)fs.f_bavail*fs.f_frsize < u.size*4.0) {
		Kids_ask(screen, "The card is full", "Make some space on the games card first.", NULL);
		return;
	}
	
	code = Kids_download(screen, "Downloading", "kidsui-update.zip", KIDS_UPDATE_PART, u.size);
	if (code) {
		unlink(KIDS_UPDATE_PART);
		Kids_downloadFailed(screen, code);
		return;
	}
	GFX_clear(screen);
	Kids_text(screen, font.large, "Checking the update", COLOR_WHITE, screen->w/2, screen->h/2);
	GFX_flip(screen);
	sync();
	if (!Kids_fileMatches(KIDS_UPDATE_PART, &u)) {
		unlink(KIDS_UPDATE_PART);
		Kids_ask(screen, "The download is damaged", "Nothing was changed. Try again.", NULL);
		return;
	}
	if (rename(KIDS_UPDATE_PART, KIDS_UPDATE_ZIP)) {
		unlink(KIDS_UPDATE_PART);
		Kids_ask(screen, "Not saved", "The card could not be written.", NULL);
		return;
	}
	sync();
	PWR_powerOff(1); // the start file installs it
}

void Kids_update(SDL_Surface* screen) {
	Kids_runUpdate(screen);
	// PWR_update() was not running, so tell it there was input, or it would go to sleep right away
	PAD_reset();
	pad.is_pressed = BTN_A;
	PWR_update(NULL, NULL, NULL, Kids_afterSleep);
	PAD_reset();
}
