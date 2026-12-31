// The colour picker. Included by kids_screens.c. Open to kids: it changes nothing but the look of the menus.
typedef struct Kids_Colour { char* name; uint32_t light, deep; } Kids_Colour; // 0xRRGGBBAA. light: selected row, deep: button hints
static Kids_Colour kids_colours[] = {
	{"Berry", 0xffffffff,0x9b2257ff},	{"Red", 0xffb3abff,0xb3261eff},	{"Orange", 0xffc48aff,0xa84300ff},	{"Yellow", 0xffe06bff,0x7a5900ff},	{"Green", 0xa5e88fff,0x2a6b1fff},
	{"Mint", 0x8cebcbff,0x00695cff},	{"Sky", 0x9adcffff,0x0b5d92ff},	{"Blue", 0xb0c4ffff,0x2f47b5ff},	{"Purple", 0xd9baffff,0x6b2fa8ff},	{"Pink", 0xffb0d3ff,0xb01e68ff},
};
#define KIDS_COLOURS (int)(sizeof(kids_colours)/sizeof(kids_colours[0]))

static void Kids_colourSet(int i, uint32_t* c) {
	c[0] = kids_colours[i].light;
	c[1] = kids_colours[i].deep;
	c[2] = CFG_DEFAULT_COLOR3;
	c[3] = CFG_DEFAULT_COLOR4;
	c[4] = CFG_DEFAULT_COLOR5;
	c[5] = CFG_DEFAULT_COLOR6;
	c[6] = CFG_DEFAULT_COLOR7;
}

void Kids_pickColour(SDL_Surface* screen) {
	uint32_t before[7], c[7];
	int at = 0, dirty = 1, show_setting = 0, saved = 0;
	for (int i=0; i<7; i++) before[i] = CFG_getColor(i+1);
	for (int i=0; i<KIDS_COLOURS; i++) if (before[0]==kids_colours[i].light && before[1]==kids_colours[i].deep) at = i;
	kids_slept = 0;
	PAD_reset();
	while (1) {
		GFX_startFrame();
		PAD_poll();
		int was = at;
		if (PAD_justRepeated(BTN_LEFT)) at = at%5 ? at-1 : at+4;
		else if (PAD_justRepeated(BTN_RIGHT)) at = at%5<4 ? at+1 : at-4;
		if (PAD_justRepeated(BTN_UP) || PAD_justRepeated(BTN_DOWN)) at = (at+5)%KIDS_COLOURS; // also together with left or right: a diagonal
		if (PAD_justPressed(BTN_B)) break;
		if (PAD_justPressed(BTN_A)) { saved = 1; break; }
		if (at!=was) dirty = 1;
		PWR_update(&dirty, &show_setting, NULL, Kids_afterSleep);
		if (kids_slept) break;
		if (dirty) {
			Kids_colourSet(at, c);
			for (int i=0; i<7; i++) CFG_setColor(i+1, c[i]); // everything on the screen shows it right away
			GFX_clear(screen);
			Kids_text(screen, font.large, "Pick a colour", COLOR_WHITE, screen->w/2, SCALE1(28));
			for (int i=0; i<KIDS_COLOURS; i++) {
				int x = screen->w/2 + SCALE1((i%5-2)*52), y = SCALE1(74 + (i/5)*52), r = SCALE1(18);
				SDL_Color deep = uintToColour(kids_colours[i].deep), light = uintToColour(kids_colours[i].light);
				if (i==at) {
					int o = SCALE1(23), n = SCALE1(20);
					Kids_box(screen, x-o, y-o, o*2, o*2, o, COLOR_WHITE);
					Kids_box(screen, x-n, y-n, n*2, n*2, n, COLOR_BLACK);
				}
				Kids_box(screen, x-r, y-r, r*2, r*2, r, deep);
				Kids_box(screen, x-r/2, y-r/2, r, r, r/2, light);
			}
			SDL_Surface* text = TTF_RenderUTF8_Blended(font.large, kids_colours[at].name, uintToColour(THEME_COLOR5_255));
			int w = text->w+SCALE1(BUTTON_PADDING*2), h = SCALE1(PILL_SIZE), y = SCALE1(160);
			Kids_box(screen, (screen->w-w)/2, y, w, h, h/2, uintToColour(THEME_COLOR1_255));
			SDL_BlitSurface(text, NULL, screen, &(SDL_Rect){(screen->w-text->w)/2, y+(h-text->h)/2});
			SDL_FreeSurface(text);
			GFX_blitButtonGroup((char*[]){ "B","BACK", "A","OKAY", NULL }, 1, screen, 1);
			GFX_flip(screen);
			dirty = 0;
		}
		else GFX_sync();
	}
	if (saved) {
		Kids_colourSet(at, c);
		CFG_applyPalette("", c);
		CFG_sync();
		sync();
	}
	else for (int i=0; i<7; i++) CFG_setColor(i+1, before[i]);
	PAD_reset();
}
