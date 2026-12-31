// The welcome pages. Included by kids_menu.c. The pictures are drawn by branding/make_welcome.py for the RG40XX V.
// launch.sh makes the first file on a fresh install, and copies it to the second at every start, so switching it on
// in adult mode counts from the next start.
#define KIDS_WELCOME_PATH SHARED_USERDATA_PATH "/kidsui-welcome"
#define KIDS_WELCOME_NOW "/tmp/kidsui-welcome"
#define KIDS_WELCOME_PAGES 3

static int Kids_hasWelcome(void) { // the buttons sit elsewhere on other models
	char* device = getenv("DEVICE");
	return device && !strcmp(device, "rg40xxv");
}

static void Kids_welcome(SDL_Surface* screen) {
	int page = 0, shown = -1, dirty = 1, show_setting = 0;
	uint32_t since = 0;
	GFX_clearLayers(LAYER_ALL);
	PAD_reset();
	while (page<KIDS_WELCOME_PAGES) {
		GFX_startFrame();
		PAD_poll();
		// a moment per page, so mashing A does not skip them all
		if (PAD_justPressed(BTN_A) && shown==page && SDL_GetTicks()-since>800) page += 1;
		else if (PAD_justPressed(BTN_B) && page>0) page -= 1;
		PWR_update(&dirty, &show_setting, NULL, NULL);
		if (page<KIDS_WELCOME_PAGES && (dirty || shown!=page)) {
			char path[256];
			sprintf(path, "%s/kidsui/welcome%d.png", RES_PATH, page+1);
			SDL_Surface* picture = IMG_Load(path);
			GFX_clear(screen);
			if (picture) {
				SDL_FillRect(screen, NULL, SDL_MapRGB(screen->format, 24, 19, 62));
				SDL_BlitSurface(picture, NULL, screen, &(SDL_Rect){(screen->w-picture->w)/2, (screen->h-picture->h)/2});
				SDL_FreeSurface(picture);
			}
			else page = KIDS_WELCOME_PAGES;
			if (show_setting) GFX_blitHardwareGroup(screen, show_setting); // trying the volume buttons shows them working
			GFX_flip(screen);
			if (shown!=page) since = SDL_GetTicks();
			shown = page;
			dirty = 0;
		}
		else GFX_sync();
	}
	unlink(KIDS_WELCOME_PATH);
	unlink(KIDS_WELCOME_NOW);
	sync();
	GFX_clear(screen);
	GFX_clearLayers(LAYER_ALL);
	PAD_reset();
}
