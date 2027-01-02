// KidsUI: the first setup, done by the adult before the list shows. Included by kids_screens.c. settings.elf runs it
// when launch.sh says so, src/answer.c decides whether there is a setup at all. The handheld is unlocked for it, and
// kids mode stays switched on, so a crash or a closed setup ends locked.
// A new games card beside a system card that says "a kid" is locked at once. It asks for an adult at the first start,
// and is offered the same setup behind the code. There sleep ends it, so that a kid never finds it open.
#define KIDS_SETUP_PATH "/tmp/kidsui-setup"	// made by launch.sh, removed here once an answer is saved
#define KIDS_HOLD_PATH SHARED_USERDATA_PATH "/kidsui-show-hold"	// kids mode was not wanted: show the way back in later
#define KIDS_HAND_PATH SHARED_USERDATA_PATH "/kidsui-hand-over"	// made by answer.c: ask for an adult at the start
#define KIDS_OFFER_PATH SHARED_USERDATA_PATH "/kidsui-setup-offer"	// and this one: offer the setup after the code

enum { KIDS_ANYONE, KIDS_LOCKED, KIDS_CODED }; // nothing to protect yet, before the code, after the code
static int kids_setupFor = KIDS_ANYONE;

// one frame of a page of the setup. Returns 0 when the setup has to end
static int Kids_pageTick(int* dirty, int* show_setting, uint32_t* since) {
	PWR_update(dirty, show_setting, NULL, Kids_afterSleep);
	if (kids_setupFor!=KIDS_ANYONE) {
		if (kids_slept || (kids_setupFor==KIDS_CODED && Kids_isLocked())) kids_setupEnd = 1;
	}
	else if (kids_slept || Kids_isLocked()) { // sleep locks, the setup stays open through it
		kids_slept = 0;
		Kids_unlock();
		PAD_reset();
		*since = SDL_GetTicks();
		*dirty = 1;
	}
	if (GFX_hdmiChanged()) kids_setupEnd = 1; // launch.sh starts it again
	return !kids_setupEnd;
}

// one page with one thing to do. step 0: no number. 1 for A, 0 for B, -1 end
static int Kids_setupPage(SDL_Surface* screen, int step, int total, const char* title, const char* message, const char* no, const char* yes) {
	int dirty = 1, show_setting = 0;
	uint32_t since = SDL_GetTicks();
	PAD_reset();
	while (1) {
		GFX_startFrame();
		PAD_poll();
		int settled = SDL_GetTicks()-since>KIDS_SETTLE; // mashing A does not run through the pages
		if (settled && PAD_justPressed(BTN_A)) return 1;
		if (settled && PAD_justPressed(BTN_B)) return 0;
		if (!Kids_pageTick(&dirty, &show_setting, &since)) return -1;
		if (dirty) {
			GFX_clear(screen);
			if (step) {
				char number[16];
				snprintf(number, sizeof(number), "%d of %d", step, total);
				Kids_text(screen, font.small, number, COLOR_LIGHT_TEXT, screen->w/2, SCALE1(20));
			}
			Kids_text(screen, font.large, title, COLOR_WHITE, screen->w/2, screen->h/2-SCALE1(60));
			Kids_lines(screen, font.medium, message, COLOR_LIGHT_TEXT, screen->h/2-SCALE1(36));
			GFX_blitButtonGroup((char*[]){ "B",(char*)no, "A",(char*)yes, NULL }, 1, screen, 1);
			GFX_flip(screen);
			dirty = 0;
		}
		else GFX_sync();
	}
}

// 1 a kid, 0 me, -1 end. There is no way past it
static int Kids_who(SDL_Surface* screen, int step, int total) {
	static const char* names[] = { "A kid", "Me" };
	static const char* says[] = { "Only the games. A code opens the rest.", "Everything is open, without a code." };
	int at = 0, dirty = 1, show_setting = 0;
	uint32_t since = SDL_GetTicks();
	PAD_reset();
	while (1) {
		GFX_startFrame();
		PAD_poll();
		if (PAD_justPressed(BTN_UP) || PAD_justPressed(BTN_DOWN)) { at = !at; dirty = 1; }
		if (SDL_GetTicks()-since>KIDS_SETTLE && PAD_justPressed(BTN_A)) return !at;
		if (!Kids_pageTick(&dirty, &show_setting, &since)) return -1;
		if (dirty) {
			GFX_clear(screen);
			char number[16];
			snprintf(number, sizeof(number), "%d of %d", step, total);
			Kids_text(screen, font.small, number, COLOR_LIGHT_TEXT, screen->w/2, SCALE1(20));
			Kids_text(screen, font.large, "Who is this for?", COLOR_WHITE, screen->w/2, SCALE1(48));
			for (int i=0; i<2; i++) {
				int w = SCALE1(280), y = SCALE1(72+i*56);
				SDL_Color ink = i==at ? uintToColour(THEME_COLOR5_255) : COLOR_WHITE;
				Kids_box(screen, (screen->w-w)/2, y, w, SCALE1(50), SCALE1(10), i==at ? uintToColour(THEME_COLOR1_255) : KIDS_IDLE);
				Kids_text(screen, font.large, names[i], ink, screen->w/2, y+SCALE1(17));
				Kids_text(screen, font.small, says[i], ink, screen->w/2, y+SCALE1(38));
			}
			GFX_blitButtonGroup((char*[]){ "A","OKAY", NULL }, 0, screen, 1);
			GFX_flip(screen);
			dirty = 0;
		}
		else GFX_sync();
	}
}

// how to get back in, and a place to try it. In the setup: B back, A start. Later: A okay only, and sleep ends it.
// 1 for A, 0 for B, -1 end
static int Kids_holdPage(SDL_Surface* screen, const char* code, int setup) {
	static const char* keys[] = { "L1", "R2", "SELECT", "X" };
	const int buttons[] = { BTN_L1, BTN_R2, BTN_SELECT, BTN_X };
	char message[96];
	snprintf(message, sizeof(message), "On the game list, hold these\nfor one second, then enter %s.", code);
	int dirty = 1, show_setting = 0, shown = 0, done = 0;
	uint32_t since = SDL_GetTicks(), held = 0;
	kids_slept = 0;
	PAD_reset();
	while (1) {
		GFX_startFrame();
		PAD_poll();
		int down = 0;
		for (int i=0; i<4; i++) if (PAD_isPressed(buttons[i])) down |= 1<<i;
		if (down!=shown) { shown = down; dirty = 1; }
		if (down!=15) held = 0;
		else if (!held) held = SDL_GetTicks();
		else if (!done && SDL_GetTicks()-held>=1000) done = dirty = 1;
		int settled = SDL_GetTicks()-since>KIDS_SETTLE;
		if (settled && PAD_justPressed(BTN_A)) return 1;
		if (setup && settled && PAD_justPressed(BTN_B)) return 0;
		if (setup) {
			if (!Kids_pageTick(&dirty, &show_setting, &since)) return -1;
		}
		else {
			PWR_update(&dirty, &show_setting, NULL, Kids_afterSleep);
			if (kids_slept || Kids_isLocked()) return -1;
		}
		if (dirty) {
			GFX_clear(screen);
			Kids_text(screen, font.large, "How you get back in", COLOR_WHITE, screen->w/2, SCALE1(30));
			Kids_lines(screen, font.medium, message, COLOR_LIGHT_TEXT, SCALE1(52));
			for (int i=0; i<4; i++) {
				int lit = down & 1<<i, w = SCALE1(58), x = screen->w/2 - SCALE1(128) + i*SCALE1(66), y = SCALE1(108);
				Kids_box(screen, x, y, w, SCALE1(32), SCALE1(10), lit ? COLOR_WHITE : KIDS_IDLE);
				Kids_text(screen, font.medium, keys[i], lit ? COLOR_BLACK : COLOR_WHITE, x+w/2, y+SCALE1(16));
			}
			Kids_text(screen, font.medium, done ? "That's it!" : "Try it, or press A.", done ? KIDS_GREEN : COLOR_LIGHT_TEXT, screen->w/2, SCALE1(166));
			if (setup) GFX_blitButtonGroup((char*[]){ "B","BACK", "A","START", NULL }, 1, screen, 1);
			else GFX_blitButtonGroup((char*[]){ "A","OKAY", NULL }, 0, screen, 1);
			GFX_flip(screen);
			dirty = 0;
		}
		else GFX_sync();
	}
}

static void Kids_setupDone(void) {
	unlink(KIDS_SETUP_PATH);
	unlink(KIDS_HAND_PATH);
	unlink(KIDS_OFFER_PATH);
}
static int Kids_putCode(const char* code) {
	FILE* file = fopen(KIDS_CODE_PATH, "w");
	if (!file) return 0;
	int ok = fputs(code, file)>=0 && !fflush(file) && !fsync(fileno(file));
	return !fclose(file) && ok;
}
static void Kids_notSaved(SDL_Surface* screen) {
	Kids_ask(screen, "Not saved", "The card could not be written.", NULL);
}

// A kid: the code, then how to get back in, then it is saved. Returns 1 when done, 0 for the question again
static int Kids_forKid(SDL_Surface* screen) {
	char start[5], code[5];
	Kids_getCode(start); // 1337, or the one already there
	while (Kids_codeScreen(screen, "Choose a code", code, 0, start, 1)) {
		int a = Kids_holdPage(screen, code, 1);
		if (a<0) return 0;
		if (!a) { strcpy(start, code); continue; }
		int ok = 1;
		if (strcmp(code, "1337") || exists(KIDS_CODE_PATH)) ok = Kids_putCode(code);
		if (!ok || !Kids_answer(1)) { Kids_notSaved(screen); return 0; }
		Kids_setupDone();
		return 1;
	}
	return 0;
}

// Me: kids mode off. Returns 1 when done
static int Kids_forMe(SDL_Surface* screen) {
	if (Kids_setupPage(screen, 0, 0, "Kids mode is off", "Press MENU on the game list for\nsettings, games and kids mode.", "BACK", "START")!=1) return 0;
	if (!Kids_answer(0)) { Kids_notSaved(screen); return 0; }
	Kids_setupDone();
	unlink(KIDS_WELCOME_PATH); // the welcome pages are for kids
	unlink(KIDS_WELCOME_NOW);
	putFile(KIDS_HOLD_PATH, "1");
	return 1;
}

static void Kids_setupStart(int who) {
	kids_setupFor = who;
	kids_setupEnd = kids_slept = 0;
	GFX_hdmiChanged(); // changes count from here
}

// all the steps. Ends locked, or with kids mode off
static void Kids_setupSteps(SDL_Surface* screen, int has_stick, void (*wifi)(SDL_Surface*)) {
	Kids_unlock();
	enum { WIFI, COLOURS, STICK, WHO };
	static const char* titles[] = { "Wi-Fi", "Colours", "Stick" };
	static const char* messages[] = { "For updates, and to add games\nfrom a phone or computer.", "Pick a colour for the menus.",
		"Set the middle and the edges,\nso it moves smoothly." };
	static const char* actions[] = { "SET UP", "CHOOSE", "CALIBRATE" };
	int steps[4], total = 0, at = 0;
	if (wifi) steps[total++] = WIFI;
	steps[total++] = COLOURS;
	if (has_stick) steps[total++] = STICK;
	steps[total++] = WHO;

	while (!kids_setupEnd) {
		int what = steps[at];
		if (what==WHO) {
			int kid = Kids_who(screen, at+1, total);
			if (kid<0 || (kid ? Kids_forKid(screen) : Kids_forMe(screen))) break;
			continue;
		}
		int a = Kids_setupPage(screen, at+1, total, titles[what], messages[what], "SKIP", actions[what]);
		if (a<0) break;
		if (a) {
			if (what==WIFI) {
				CFG_setWifi(true);
				wifi(screen);
			}
			else if (what==COLOURS) Kids_pickColour(screen);
			else Kids_calibrate(screen);
			if (Kids_isLocked()) { // it slept
				if (kids_setupFor!=KIDS_ANYONE) break;
				Kids_unlock(); // the same step again
				continue;
			}
		}
		at++;
	}
	Kids_lock();
	sync();
	GFX_clear(screen);
	PAD_reset();
}

void Kids_setup(SDL_Surface* screen, int has_stick, void (*wifi)(SDL_Surface*)) {
	Kids_offerSaves(screen);
	if (exists(KIDS_SETUP_PATH)) {
		Kids_setupStart(KIDS_ANYONE);
		Kids_setupSteps(screen, has_stick, wifi);
		return;
	}
	if (!exists(KIDS_HAND_PATH)) return;

	// locked: from here only the code unlocks. Closed by sleep or HDMI, launch.sh starts it again
	Kids_setupStart(KIDS_LOCKED);
	while (!kids_setupEnd) {
		int a = Kids_setupPage(screen, 0, 0, "New games card", "Hand this to an adult first.\nThey can set it up.", "NOT NOW", "SET UP");
		if (a<0) return;
		if (!a) { // it is offered once more after the code
			unlink(KIDS_HAND_PATH);
			sync();
			return;
		}
		if (Kids_codeScreen(screen, "Enter the code", NULL, 1, "0000", 1)) {
			Kids_setupStart(KIDS_CODED);
			Kids_setupSteps(screen, has_stick, wifi);
			return;
		}
	}
}

int Kids_offerSetup(SDL_Surface* screen, int has_stick, void (*wifi)(SDL_Surface*)) {
	if (!exists(KIDS_OFFER_PATH) || !Kids_isAdult()) return 0;
	Kids_setupStart(KIDS_CODED);
	int a = Kids_setupPage(screen, 0, 0, "Set up this card?", "Wi-Fi, colours, the stick,\nand who it is for.", "NO", "SET UP");
	if (a>0) Kids_setupSteps(screen, has_stick, wifi);
	else if (!a) Kids_setupDone();
	PAD_reset();
	return a!=0;
}

// in the adult menu, when kids mode is switched on after the setup said no: how to get back in, once
void Kids_showHold(SDL_Surface* screen) {
	if (!exists(KIDS_HOLD_PATH)) return;
	char code[5];
	Kids_getCode(code);
	if (Kids_holdPage(screen, code, 0)!=1) return; // asleep: the next time
	unlink(KIDS_HOLD_PATH);
	putFile(KIDS_WELCOME_PATH, "1");
	sync();
	PAD_reset();
}
