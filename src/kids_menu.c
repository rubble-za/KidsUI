// KidsUI: the code screen, the adult menu, the button test, stick calibration and updates.
// Included by nextui.c, so only the game list carries it.
#include <math.h>

#define KIDS_AMBER (SDL_Color){255,170,40}
#define KIDS_GREEN (SDL_Color){46,150,96}
#define KIDS_IDLE (SDL_Color){48,48,48}

static int kids_slept = 0;
static void Kids_afterSleep(void) { kids_slept = 1; }

///////////////////////////////
// drawing

static void Kids_box(SDL_Surface* dst, int x, int y, int w, int h, int r, SDL_Color c) {
	uint32_t color = SDL_MapRGB(dst->format, c.r, c.g, c.b);
	for (int i=0; i<h; i++) { // rounded corners, one line at a time
		int d = i<r ? r-i : (i>=h-r ? i-(h-r)+1 : 0);
		int cut = d ? r - (int)(sqrt((double)(r*r - (d-1)*(d-1))) + 0.5) : 0;
		SDL_FillRect(dst, &(SDL_Rect){x+cut,y+i,w-cut*2,1}, color);
	}
}
static void Kids_text(SDL_Surface* dst, TTF_Font* f, char* str, SDL_Color c, int cx, int cy) { // centered
	SDL_Surface* text = TTF_RenderUTF8_Blended(f, str, c);
	if (!text) return;
	SDL_BlitSurface(text, NULL, dst, &(SDL_Rect){cx-text->w/2, cy-text->h/2});
	SDL_FreeSurface(text);
}
static void Kids_lines(SDL_Surface* dst, TTF_Font* f, char* str, SDL_Color c, int y) {
	GFX_blitText(f, str, SCALE1(18), c, dst, &(SDL_Rect){0,y,dst->w,dst->h});
}

// a message with one or two choices, returns 1 for A
static int Kids_ask(SDL_Surface* screen, char* title, char* message, char* yes) {
	int dirty = 1, show_setting = 0;
	kids_slept = 0;
	PAD_reset();
	while (1) {
		GFX_startFrame();
		PAD_poll();
		if (PAD_justPressed(BTN_A)) return 1;
		if (PAD_justPressed(BTN_B)) return 0;
		PWR_update(&dirty, &show_setting, NULL, Kids_afterSleep);
		if (kids_slept) return 0;
		if (dirty) {
			GFX_clear(screen);
			Kids_text(screen, font.large, title, COLOR_WHITE, screen->w/2, screen->h/2-SCALE1(60));
			Kids_lines(screen, font.medium, message, COLOR_LIGHT_TEXT, screen->h/2-SCALE1(36));
			if (yes) GFX_blitButtonGroup((char*[]){ "B","BACK", "A",yes, NULL }, 1, screen, 1);
			else GFX_blitButtonGroup((char*[]){ "A","OKAY", NULL }, 0, screen, 1);
			GFX_flip(screen);
			dirty = 0;
		}
		else GFX_sync();
	}
}

///////////////////////////////
// the code

static void Kids_getCode(char* code) { // code[5]
	char tmp[256] = "";
	if (exists(KIDS_CODE_PATH)) getFile(KIDS_CODE_PATH, tmp, sizeof(tmp));
	int ok = 1;
	for (int i=0; i<4; i++) if (tmp[i]<'0' || tmp[i]>'9') { ok = 0; break; }
	strncpy(code, ok ? tmp : "1337", 4);
	code[4] = '\0';
}

static int Kids_seconds(void) { // since the handheld started, so changing the clock does not matter
	int seconds = 0;
	FILE* file = fopen("/proc/uptime", "r");
	if (file) {
		if (fscanf(file, "%d", &seconds)!=1) seconds = 0;
		fclose(file);
	}
	return seconds;
}
static int Kids_waitLeft(int* tries) { // seconds before the next try
	int until = 0;
	*tries = 0;
	FILE* file = fopen(KIDS_TRIES_PATH, "r");
	if (file) {
		if (fscanf(file, "%d %d", tries, &until)!=2) *tries = until = 0;
		fclose(file);
	}
	int left = until - Kids_seconds();
	return left>0 && left<=30 ? left : 0;
}
static void Kids_wrongCode(void) {
	int tries;
	Kids_waitLeft(&tries);
	tries += 1;
	FILE* file = fopen(KIDS_TRIES_PATH, "w");
	if (!file) return;
	fprintf(file, "%d %d\n", tries%3, tries%3 ? 0 : Kids_seconds()+30);
	fclose(file);
}

// check: compare with the saved code. Otherwise any code is accepted and returned in out. Returns 1 when done, 0 when cancelled.
static int Kids_enterCode(SDL_Surface* screen, char* title, char* out, int check) {
	char digits[5] = "0000", code[5];
	int at = 0, dirty = 1, show_setting = 0, tries, last_left = -1;
	char* note = "";
	Kids_getCode(code);
	kids_slept = 0;
	PAD_reset();
	while (1) {
		GFX_startFrame();
		PAD_poll();
		int left = check ? Kids_waitLeft(&tries) : 0;
		if (left!=last_left) { last_left = left; dirty = 1; }
		
		if (PAD_justPressed(BTN_B)) return 0;
		if (!left) {
			if (PAD_justRepeated(BTN_UP)) { digits[at] = digits[at]=='9' ? '0' : digits[at]+1; note = ""; dirty = 1; }
			else if (PAD_justRepeated(BTN_DOWN)) { digits[at] = digits[at]=='0' ? '9' : digits[at]-1; note = ""; dirty = 1; }
			else if (PAD_justRepeated(BTN_LEFT)) { at = (at+3)%4; dirty = 1; }
			else if (PAD_justRepeated(BTN_RIGHT)) { at = (at+1)%4; dirty = 1; }
			else if (PAD_justPressed(BTN_A)) {
				if (!check) { strcpy(out, digits); return 1; }
				if (!strcmp(digits, code)) { unlink(KIDS_TRIES_PATH); return 1; }
				Kids_wrongCode();
				strcpy(digits, "0000");
				at = 0;
				note = "Wrong code";
				dirty = 1;
			}
		}
		
		PWR_update(&dirty, &show_setting, NULL, Kids_afterSleep);
		if (kids_slept) return 0;
		if (dirty) {
			GFX_clear(screen);
			int cy = screen->h/2 - SCALE1(10);
			Kids_text(screen, font.large, title, COLOR_WHITE, screen->w/2, cy-SCALE1(56));
			for (int i=0; i<4; i++) {
				int w = SCALE1(36), x = screen->w/2 - SCALE1(84) + i*SCALE1(44);
				char s[2] = {digits[i],0};
				Kids_box(screen, x, cy-SCALE1(22), w, SCALE1(44), SCALE1(8), i==at && !left ? uintToColour(THEME_COLOR1_255) : KIDS_IDLE);
				Kids_text(screen, font.large, s, i==at && !left ? uintToColour(THEME_COLOR5_255) : COLOR_WHITE, x+w/2, cy);
			}
			char wait[64];
			sprintf(wait, "Too many tries. Wait %d seconds.", left);
			Kids_text(screen, font.small, left ? wait : note, KIDS_AMBER, screen->w/2, cy+SCALE1(44));
			GFX_blitButtonGroup((char*[]){ "B","BACK", "A","OKAY", NULL }, 1, screen, 1);
			GFX_flip(screen);
			dirty = 0;
		}
		else GFX_sync();
	}
}

///////////////////////////////
// button test

typedef struct Kids_Key { char* name; int code, x, y, w; } Kids_Key; // position in a 640x480 frame
static Kids_Key kids_keys[] = { // raw codes, so nothing NextUI does with them gets in the way
	{"L1",308,20,62,84},	{"L2",314,114,62,84},	{"R2",315,442,62,84},	{"R1",309,536,62,84},
	{"UP",103,104,126,84},	{"LEFT",105,20,178,84},	{"RIGHT",106,188,178,84},	{"DOWN",108,104,230,84},
	{"X",307,476,126,60},	{"Y",306,406,178,60},	{"A",304,546,178,60},	{"B",305,476,230,60},
	{"SELECT",310,20,300,120},	{"MENU",312,160,300,100},	{"START",311,500,300,120},	{"PRESS",313,280,300,100},
	{"VOL -",114,20,356,100},	{"VOL +",115,130,356,100},	{"POWER",116,500,356,120},
};
#define KIDS_KEYS (int)(sizeof(kids_keys)/sizeof(kids_keys[0]))


static void Kids_stickBox(SDL_Surface* dst, int cx, int cy, int size, int x, int y, SDL_Color edge) {
	int half = size/2, dot = SCALE1(5);
	Kids_box(dst, cx-half-2, cy-half-2, size+4, size+4, SCALE1(6), edge);
	Kids_box(dst, cx-half, cy-half, size, size, SCALE1(6), (SDL_Color){20,20,20});
	uint32_t line = SDL_MapRGB(dst->format, 70, 70, 70);
	SDL_FillRect(dst, &(SDL_Rect){cx-half,cy,size,1}, line);
	SDL_FillRect(dst, &(SDL_Rect){cx,cy-half,1,size}, line);
	if (x>KIDS_AXIS_MAX) x = KIDS_AXIS_MAX; else if (x<-KIDS_AXIS_MAX) x = -KIDS_AXIS_MAX;
	if (y>KIDS_AXIS_MAX) y = KIDS_AXIS_MAX; else if (y<-KIDS_AXIS_MAX) y = -KIDS_AXIS_MAX;
	Kids_box(dst, cx + x*(half-dot)/KIDS_AXIS_MAX - dot, cy + y*(half-dot)/KIDS_AXIS_MAX - dot, dot*2, dot*2, dot, COLOR_WHITE);
}

static void Kids_buttonTest(SDL_Surface* screen) {
	#define TEST_HOLD 3000
	#define TEST_IDLE 60000
	uint8_t seen[KIDS_KEYS] = {0};
	int edges = 0; // left, right, up, down
	uint32_t start = SDL_GetTicks(), last = start;
	int ox = (screen->w-640)/2, oy = (screen->h-480)/2;
	int dpad[4] = {BTN_DPAD_UP,BTN_DPAD_LEFT,BTN_DPAD_RIGHT,BTN_DPAD_DOWN};
	int hat[4] = {0};
	PAD_reset();
	while (1) {
		GFX_startFrame();
		PAD_poll();
		
		// D-pads that report as an axis never show up as keys. Let go first, so that a very short press is still drawn once.
		for (int i=0; i<4; i++) {
			int code = kids_keys[4+i].code;
			if (hat[i] && !PAD_isPressed(dpad[i])) { Kids_input(1, code, 0); hat[i] = 0; }
			else if (PAD_justPressed(dpad[i]) && !kids_raw.down[code]) { Kids_input(1, code, 1); hat[i] = 1; }
		}
		uint32_t now = SDL_GetTicks(); // after all presses are in, so no press is later than now
		
		uint32_t held = 0;
		int count = 0, stuck_any = 0;
		GFX_clear(screen);
		for (int i=0; i<KIDS_KEYS; i++) {
			Kids_Key* k = &kids_keys[i];
			int down = kids_raw.down[k->code];
			int fresh = down && kids_raw.since[k->code]>start; // pressed after the test opened
			int stuck = down && !fresh && now-start>1500;
			if (fresh) {
				seen[i] = 1;
				last = now;
				if (k->code==116) {
					if (now-kids_raw.since[k->code]>=1000) PWR_powerOff(0); // holding POWER always switches off
				}
				else held = MAX(held, now-kids_raw.since[k->code]);
			}
			stuck_any |= stuck;
			count += seen[i];
			SDL_Color fill = fresh ? COLOR_WHITE : stuck ? KIDS_AMBER : seen[i] ? KIDS_GREEN : KIDS_IDLE;
			Kids_box(screen, ox+k->x, oy+k->y, k->w, 44, 12, fill);
			Kids_text(screen, font.small, k->name, fresh||stuck ? COLOR_BLACK : COLOR_WHITE, ox+k->x+k->w/2, oy+k->y+22);
		}
		
		int x, y;
		Kids_stick(0, &x, &y);
		int far = KIDS_AXIS_MAX*3/4;
		if (x<-far) edges |= 1;
		if (x>far) edges |= 2;
		if (y<-far) edges |= 4;
		if (y>far) edges |= 8;
		if (abs(x)>far || abs(y)>far) last = now;
		Kids_stickBox(screen, ox+339, oy+206, 116, x, y, edges==15 ? KIDS_GREEN : KIDS_IDLE);
		
		char title[64];
		sprintf(title, "Button test: %d of %d", count + (edges==15), KIDS_KEYS+1);
		Kids_text(screen, font.medium, title, COLOR_WHITE, screen->w/2, oy+28);
		if (held>300) {
			SDL_FillRect(screen, &(SDL_Rect){ox+120,oy+436,400,8}, SDL_MapRGB(screen->format,48,48,48));
			SDL_FillRect(screen, &(SDL_Rect){ox+120,oy+436,(int)(held>TEST_HOLD ? TEST_HOLD : held)*400/TEST_HOLD,8}, SDL_MapRGB(screen->format,255,255,255));
		}
		else Kids_text(screen, font.small, stuck_any ? "Orange means stuck down" : "Hold any button 3 seconds to exit", stuck_any ? KIDS_AMBER : COLOR_LIGHT_TEXT, screen->w/2, oy+438);
		GFX_flip(screen);
		
		if (held>=TEST_HOLD || now-last>=TEST_IDLE) break;
	}
	// PWR_update() was not running, so tell it there was input, or it would go to sleep right away
	PAD_reset();
	pad.is_pressed = BTN_A;
	PWR_update(NULL, NULL, NULL, Kids_afterSleep);
	PAD_reset();
}

///////////////////////////////
// stick calibration

static void Kids_calibrate(SDL_Surface* screen) {
	enum { REST, SAMPLE, ROLL, CHECK };
	Kids_Axis before[KIDS_AXIS_COUNT], found[KIDS_AXIS_COUNT];
	memcpy(before, kids_raw.cal, sizeof(before));
	int stage = REST, pair = 0, samples = 0, show_setting = 0, dirty = 1;
	long sum[KIDS_AXIS_COUNT] = {0};
	uint32_t since = 0;
	int had = before[0].on || before[2].on;
	kids_slept = 0;
	PAD_reset();
	while (1) {
		GFX_startFrame();
		PAD_poll();
		uint32_t now = SDL_GetTicks();
		
		if (PAD_justPressed(BTN_B)) goto cancel;
		if (stage==REST) {
			if (PAD_justPressed(BTN_A)) { stage = SAMPLE; since = now; samples = 0; memset(sum,0,sizeof(sum)); }
			else if (had && PAD_justPressed(BTN_X)) {
				memset(kids_raw.cal, 0, sizeof(kids_raw.cal));
				Kids_saveStick();
				Kids_ask(screen, "Calibration removed", "The stick is used as it comes.", NULL);
				return;
			}
		}
		else if (stage==SAMPLE) {
			if (now-since>300) { // let the press settle
				for (int i=0; i<KIDS_AXIS_COUNT; i++) sum[i] += kids_raw.axis[i];
				samples += 1;
			}
			if (now-since>1300 && samples>0) {
				for (int i=0; i<KIDS_AXIS_COUNT; i++) {
					int mid = sum[i]/samples;
					found[i] = (Kids_Axis){0,mid,mid,mid};
				}
				stage = ROLL;
			}
		}
		else if (stage==ROLL) {
			for (int i=0; i<KIDS_AXIS_COUNT; i++) {
				found[i].lo = MIN(found[i].lo, kids_raw.axis[i]);
				found[i].hi = MAX(found[i].hi, kids_raw.axis[i]);
			}
			#define WIDTH(i) (found[i].hi-found[i].lo)
			pair = WIDTH(2)+WIDTH(3) > WIDTH(0)+WIDTH(1) ? 2 : 0;
			if (PAD_justPressed(BTN_A)) {
				int ok = 0;
				for (int p=0; p<KIDS_AXIS_COUNT; p+=2) {
					int good = 1;
					for (int i=p; i<p+2; i++) good &= found[i].mid-found[i].lo>=800 && found[i].hi-found[i].mid>=800;
					found[p].on = found[p+1].on = good;
					ok |= good;
				}
				if (!ok) {
					if (!Kids_ask(screen, "That did not work", "The stick has to reach the edge\nin every direction.", "TRY AGAIN")) goto cancel;
					stage = REST;
				}
				else {
					for (int i=0; i<KIDS_AXIS_COUNT; i++) if (found[i].on) kids_raw.cal[i] = found[i];
					stage = CHECK;
				}
			}
		}
		else if (PAD_justPressed(BTN_A)) {
			if (Kids_saveStick()) Kids_ask(screen, "Saved", "The stick is calibrated\nin the list and in games.", NULL);
			else { memcpy(kids_raw.cal, before, sizeof(before)); Kids_ask(screen, "Not saved", "The card could not be written.", NULL); }
			return;
		}
		
		PWR_update(&dirty, &show_setting, NULL, Kids_afterSleep);
		if (kids_slept) goto cancel;
		
		GFX_clear(screen);
		char* say = stage==REST ? "Let go of the stick,\nthen press A." : stage==SAMPLE ? "Keep your hands off the stick." :
			stage==ROLL ? "Roll the stick along its edge\na few times, then press A." : "Does the dot rest in the middle\nand reach every edge?";
		Kids_lines(screen, font.medium, say, COLOR_WHITE, SCALE1(14));
		int x = kids_raw.axis[pair], y = kids_raw.axis[pair+1];
		if (stage==CHECK) Kids_stick(pair, &x, &y);
		int cx = screen->w/2, cy = screen->h/2 + SCALE1(6), size = SCALE1(110);
		Kids_stickBox(screen, cx, cy, size, x, y, stage==CHECK ? KIDS_GREEN : KIDS_IDLE);
		char info[96];
		sprintf(info, "%d, %d", kids_raw.axis[pair], kids_raw.axis[pair+1]);
		Kids_text(screen, font.tiny, info, COLOR_DARK_TEXT, cx, cy+size/2+SCALE1(12));
		if (stage==REST && had) GFX_blitButtonGroup((char*[]){ "X","REMOVE", NULL }, 0, screen, 0);
		if (stage==SAMPLE) GFX_blitButtonGroup((char*[]){ "B","BACK", NULL }, 0, screen, 1);
		else GFX_blitButtonGroup((char*[]){ "B","BACK", "A",stage==CHECK?"SAVE":"NEXT", NULL }, 1, screen, 1);
		GFX_flip(screen);
	}
cancel:
	memcpy(kids_raw.cal, before, sizeof(before));
	PAD_reset();
}

///////////////////////////////
// the menu

static int Kids_combo(uint32_t now) { // L1 + R2 + SELECT + X for one second
	static uint32_t since = 0;
	static int done = 0;
	if (PAD_isPressed(BTN_L1) && PAD_isPressed(BTN_R2) && PAD_isPressed(BTN_SELECT) && PAD_isPressed(BTN_X)) {
		if (!since) since = now;
		if (!done && now-since>=1000) { done = 1; return 1; }
	}
	else since = done = 0;
	return 0;
}

static void Kids_openAnbernic(SDL_Surface* screen) {
	if (!Kids_ask(screen, "Open the Anbernic menu?", "The handheld restarts into it once.\nSwitch it off and on to come back.", "RESTART")) return;
	putFile(KIDS_ANBERNIC_PATH, "1");
	sync();
	PWR_powerOff(1);
}

#include "kids_colours.c"
#include "kids_welcome.c"
#include "kids_update.c"

// NextUI's own settings program, which also has the Wi-Fi setup
static int Kids_openSettings(SDL_Surface* screen) {
	Entry* entry = entryFromPakName("Settings");
	if (!entry) {
		Kids_ask(screen, "Settings are missing", "Install KidsUI again with the card app.", NULL);
		return 0;
	}
	char cmd[300];
	snprintf(cmd, sizeof(cmd), "'%s/launch.sh'", entry->path);
	Entry_free(entry);
	queueNext(cmd);
	return 1;
}

static int Kids_menu(SDL_Surface* screen) { // returns 1 when the list has to close to open a tool
	enum { LOCK, MODE, COLOURS, WELCOME, UPDATE, SETTINGS, TEST, STICK, CODE, ANBERNIC, ROWS };
	int selected = 0, dirty = 1, show_setting = 0;
	kids_slept = 0;
	PAD_reset();
	while (1) {
		GFX_startFrame();
		PAD_poll();
		int on = Kids_isOn();
		
		if (PAD_justRepeated(BTN_UP)) { selected = (selected+ROWS-1)%ROWS; dirty = 1; }
		else if (PAD_justRepeated(BTN_DOWN)) { selected = (selected+1)%ROWS; dirty = 1; }
		else if (PAD_justPressed(BTN_B)) return 0;
		else if (PAD_justPressed(BTN_A)) {
			dirty = 1;
			switch (selected) {
				case LOCK:
					putFile(KIDS_MODE_PATH, "1");
					Kids_lock();
					sync();
					return 0;
				case MODE:
					if (on) { unlink(KIDS_MODE_PATH); Kids_lock(); }
					else { putFile(KIDS_MODE_PATH, "1"); Kids_unlock(); }
					sync();
					break;
				case COLOURS: Kids_pickColour(screen); break;
				case WELCOME:
					if (!Kids_hasWelcome()) Kids_ask(screen, "Not for this model yet", "The welcome screen shows the buttons\nof the RG40XX V.", NULL);
					else if (exists(KIDS_WELCOME_PATH)) unlink(KIDS_WELCOME_PATH);
					else putFile(KIDS_WELCOME_PATH, "1");
					sync();
					break;
				case UPDATE: if (Kids_update(screen) && Kids_openSettings(screen)) return 1; break;
				case SETTINGS: if (Kids_openSettings(screen)) return 1; break;
				case TEST: Kids_buttonTest(screen); break;
				case STICK: Kids_calibrate(screen); break;
				case CODE: {
					char a[5], b[5];
					if (!Kids_enterCode(screen, "New code", a, 0)) break;
					if (!Kids_enterCode(screen, "Same code again", b, 0)) break;
					if (strcmp(a,b)) Kids_ask(screen, "The codes are different", "The old code still works.", NULL);
					else {
						putFile(KIDS_CODE_PATH, a);
						sync();
						Kids_ask(screen, "Code changed", "Write it down somewhere safe.", NULL);
					}
				} break;
				case ANBERNIC: Kids_openAnbernic(screen); break;
			}
			if (kids_slept) return 0;
			PAD_reset();
		}
		
		PWR_update(&dirty, &show_setting, NULL, Kids_afterSleep);
		if (kids_slept) return 0;
		if (dirty) {
			on = Kids_isOn();
			char* names[ROWS] = {"Lock now", on ? "Kids mode: on" : "Kids mode: off", "Colours", exists(KIDS_WELCOME_PATH) ? "Welcome at next start: on" : "Welcome at next start: off", "Updates", "Settings and Wi-Fi", "Button test", "Stick calibration", "Change code", "Open Anbernic menu"};
			GFX_clear(screen);
			GFX_blitHardwareGroup(screen, show_setting);
			for (int i=0; i<ROWS; i++) {
				SDL_Surface* text = TTF_RenderUTF8_Blended(font.medium, names[i], i==selected ? uintToColour(THEME_COLOR5_255) : COLOR_WHITE);
				int y = SCALE1(PADDING+i*19), h = SCALE1(19);
				if (i==selected) Kids_box(screen, SCALE1(PADDING), y, text->w+SCALE1(BUTTON_PADDING*2), h, h/2, uintToColour(THEME_COLOR1_255));
				SDL_BlitSurface(text, NULL, screen, &(SDL_Rect){SCALE1(PADDING+BUTTON_PADDING),y+(h-text->h)/2});
				SDL_FreeSurface(text);
			}
			if (show_setting && !GetHDMI()) GFX_blitHardwareHints(screen, show_setting);
			else {
				SDL_Surface* text = TTF_RenderUTF8_Blended(font.small, "KidsUI " KIDSUI_VERSION, COLOR_DARK_TEXT);
				SDL_BlitSurface(text, NULL, screen, &(SDL_Rect){SCALE1(PADDING*2),screen->h-SCALE1(PADDING+PILL_SIZE/2)-text->h/2});
				SDL_FreeSurface(text);
			}
			GFX_blitButtonGroup((char*[]){ "B","GAME LIST", "A","OPEN", NULL }, 1, screen, 1);
			GFX_flip(screen);
			dirty = 0;
		}
		else GFX_sync();
	}
}

// opens the menu, after the code if kids mode is locked
static int Kids_open(SDL_Surface* screen) {
	if (Kids_isLocked()) {
		if (!Kids_enterCode(screen, "Enter code", NULL, 1)) return 0;
		Kids_unlock();
	}
	return Kids_menu(screen);
}
