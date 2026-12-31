// KidsUI: how the game list opens the adult menu. Included by nextui.c, so it can use its functions.
// The screens themselves are in kids_screens.c.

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

// the adult menu is NextUI's settings program with KidsUI's own items added, see bridge/settings.sh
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

// opens the menu, after the code if kids mode is locked. Returns 1 when the list has to close.
static int Kids_open(SDL_Surface* screen) {
	if (Kids_isLocked()) {
		if (!Kids_enterCode(screen, "Enter code", NULL, 1)) return 0;
		Kids_unlock();
		CFG_setWifi(true); // settings.elf reads this when it starts, bridge/wifi.sh switches the radio on
	}
	return Kids_openSettings(screen);
}
