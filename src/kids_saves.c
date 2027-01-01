// KidsUI save backup: the screens. Included by kids_screens.c. The work is done by kidsui-saves.elf (src/saves.c),
// which says one fact per line with tabs between.
#define KIDS_SAVES_PROGRAM SYSTEM_PATH "/bin/kidsui-saves.elf"
#define KIDS_RESTORE_OFFER SHARED_USERDATA_PATH "/kidsui-restore-offer" // made by launch.sh at the first start
#define KIDS_SAVES_WAIT (10*60*1000)
#define KIDS_BACKUPS 64

typedef struct Kids_Found { char name[80], when[20], why[12]; int count, other; } Kids_Found;

static char kids_saves_said[32*1024];

// 1 it went well, 0 it did not, -1 sleep or the lock ended it
static int Kids_savesRun(SDL_Surface* screen, const char* say, char* a, char* b, char* c) {
	char* argv[] = { "kidsui-saves.elf", a, b, c, NULL };
	kids_slept = 0;
	int ran = Kids_runHelper(screen, KIDS_SAVES_PROGRAM, argv, say, NULL, kids_saves_said, sizeof(kids_saves_said), KIDS_SAVES_WAIT);
	Kids_wasBusy(); // it can take a while, and sleep counts from the last button
	return ran;
}
// the n-th line that starts with key, cut at the tabs. Returns how many fields, 0 without such a line
static int Kids_savesLine(const char* key, int n, char fields[5][96]) {
	size_t len = strlen(key);
	for (const char* at=kids_saves_said; at && *at; ) {
		const char* end = strchr(at, '\n');
		if (!end) end = at+strlen(at);
		if (!strncmp(at, key, len) && (at[len]=='\t' || at+len==end) && !n--) {
			int count = 0;
			for (const char* p=at+len; p<end && count<5; count++) {
				p++;
				const char* tab = memchr(p, '\t', end-p);
				const char* stop = tab ? tab : end;
				snprintf(fields[count], 96, "%.*s", (int)(stop-p), p);
				p = stop;
			}
			return count;
		}
		at = *end ? end+1 : end;
	}
	return 0;
}
static int Kids_savesNumber(const char* key) {
	char f[5][96];
	return Kids_savesLine(key, 0, f) ? atoi(f[0]) : 0;
}

static const char* Kids_games(int n) { // "1 saved game", "23 saved games"
	static char text[4][32];
	static int turn = 0;
	turn = (turn+1)%4;
	snprintf(text[turn], 32, "%d saved game%s", n, n==1 ? "" : "s");
	return text[turn];
}
// "2027-01-01 18:40" as "1 January 2027, 18:40"
static void Kids_date(const char* when, char* out, int max, int clock) {
	static const char* months[] = { "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December" };
	int y, m, d, h, min;
	if (sscanf(when, "%d-%d-%d %d:%d", &y, &m, &d, &h, &min)!=5 || m<1 || m>12) snprintf(out, max, "%s", when);
	else if (clock) snprintf(out, max, "%d %s %d, %02d:%02d", d, months[m-1], y, h, min);
	else snprintf(out, max, "%d %s %d", d, months[m-1], y);
}
// breaks a sentence into lines no wider than width. out is as long as in
static void Kids_wrap(TTF_Font* f, const char* in, char* out, int width) {
	strcpy(out, in);
	char *line = out, *space = NULL;
	for (char* p=out; ; p++) {
		if (*p!=' ' && *p!='\n' && *p) continue;
		char was = *p;
		int w = 0;
		*p = '\0';
		TTF_SizeUTF8(f, line, &w, NULL);
		*p = was;
		if (w>width && space) { *space = '\n'; line = space+1; space = NULL; }
		if (!was) break;
		if (was=='\n') { line = p+1; space = NULL; }
		else space = p;
	}
}
// lines of text under each other, returns where the next one goes
static int Kids_paragraph(SDL_Surface* screen, TTF_Font* f, const char* text, SDL_Color c, int y, int step) {
	char wrapped[400], line[400];
	snprintf(line, sizeof(line), "%s", text);
	Kids_wrap(f, line, wrapped, screen->w-SCALE1(24));
	for (char* at=wrapped; at; y+=step) {
		char* end = strchr(at, '\n');
		if (end) *end++ = '\0';
		Kids_text(screen, f, at, c, screen->w/2, y);
		at = end;
	}
	return y;
}
// the sentence of "error <word> <sentence>", or what to say without one
static void Kids_savesTell(SDL_Surface* screen, const char* title) {
	char f[5][96], wrapped[96];
	Kids_wrap(font.medium, Kids_savesLine("error", 0, f)>1 ? f[1] : "It did not work.", wrapped, screen->w-SCALE1(24));
	Kids_ask(screen, title, wrapped, NULL);
}

// after a restore: what came back, and that what was there is not lost
static void Kids_restored(SDL_Surface* screen) {
	int n = Kids_savesNumber("restored"), kept = Kids_savesNumber("kept");
	char message[160];
	if (!n) snprintf(message, sizeof(message), "No saved games were changed.");
	else snprintf(message, sizeof(message), "%s %s back.%s", Kids_games(n), n==1 ? "is" : "are",
		kept ? "\nThe saves from before\nare kept as a backup." : "");
	Kids_ask(screen, n ? "Restored" : "Nothing changed", message, NULL);
}

// what a backup would do, and the choice about newer saves. Returns 1 after restoring, 0 back, -1 sleep
static int Kids_restoreOne(SDL_Surface* screen, const Kids_Found* found) {
	char name[80];
	snprintf(name, sizeof(name), "%s", found->name);
	int ran = Kids_savesRun(screen, "Looking at the backup", "check", name, NULL);
	if (ran<0) return -1;
	if (!ran) { Kids_savesTell(screen, "Can't restore"); return kids_slept ? -1 : 0; }

	char date[48], counts[160] = "", heading[64] = "", names[5][200];
	Kids_date(found->when, date, sizeof(date), 1);
	int total = Kids_savesNumber("saves"), news = Kids_savesNumber("new"), older = Kids_savesNumber("older");
	int newer = Kids_savesNumber("newer"), same = Kids_savesNumber("same"), blocked = Kids_savesNumber("blocked");
	const struct { int n; const char* what; } parts[] = { {news,"not on this card"}, {older,"older on this card"}, {same,"the same"}, {blocked,"can't be put back"} };
	for (int i=0; i<4; i++) if (parts[i].n) snprintf(counts+strlen(counts), sizeof(counts)-strlen(counts), "%s%d %s", counts[0] ? ", " : "", parts[i].n, parts[i].what);
	if (newer) snprintf(heading, sizeof(heading), "%d newer on this card:", newer);
	int listed = 0;
	char f[5][96];
	for (; listed<5 && Kids_savesLine("name", listed, f); listed++) {
		snprintf(names[listed], sizeof(names[0])-3, "%s", f[0]);
		Kids_cut(font.tiny, names[listed], screen->w-SCALE1(30));
	}
	int can = news+older+newer, replace = 0, dirty = 1, show_setting = 0;
	PAD_reset();
	while (1) {
		GFX_startFrame();
		PAD_poll();
		if (PAD_justPressed(BTN_B)) return 0;
		if (newer && (PAD_justPressed(BTN_UP) || PAD_justPressed(BTN_DOWN))) { replace = !replace; dirty = 1; }
		if (can && PAD_justPressed(BTN_A)) break;
		PWR_update(&dirty, &show_setting, NULL, Kids_afterSleep);
		if (kids_slept || Kids_isLocked()) return -1;
		if (dirty) {
			GFX_clear(screen);
			Kids_text(screen, font.large, date, COLOR_WHITE, screen->w/2, SCALE1(20));
			char line[64];
			snprintf(line, sizeof(line), "%s in this backup", Kids_games(total));
			Kids_text(screen, font.small, line, COLOR_LIGHT_TEXT, screen->w/2, SCALE1(40));
			int y = SCALE1(57);
			if (!can) {
				y = Kids_paragraph(screen, font.medium, blocked ? "Nothing here can be put back." : "Everything is the same.\nThere is nothing to restore.", COLOR_WHITE, SCALE1(90), SCALE1(18));
			}
			else if (counts[0]) y = Kids_paragraph(screen, font.small, counts, COLOR_WHITE, y, SCALE1(14));
			if (newer) {
				y += SCALE1(2);
				Kids_text(screen, font.small, heading, KIDS_AMBER, screen->w/2, y);
				y += SCALE1(13);
				for (int i=0; i<listed; i++, y+=SCALE1(11)) Kids_text(screen, font.tiny, names[i], COLOR_LIGHT_TEXT, screen->w/2, y);
				if (newer>listed) {
					snprintf(line, sizeof(line), "and %d more", newer-listed);
					Kids_text(screen, font.tiny, line, COLOR_LIGHT_TEXT, screen->w/2, y);
				}
				for (int i=0; i<2; i++) {
					int w = SCALE1(190), top = screen->h-SCALE1(86)+i*SCALE1(23);
					Kids_box(screen, (screen->w-w)/2, top, w, SCALE1(21), SCALE1(8), i==replace ? uintToColour(THEME_COLOR1_255) : KIDS_IDLE);
					Kids_text(screen, font.small, i ? "Replace them too" : "Keep the newer saves", i==replace ? uintToColour(THEME_COLOR5_255) : COLOR_WHITE, screen->w/2, top+SCALE1(21)/2);
				}
			}
			if (can) GFX_blitButtonGroup((char*[]){ "B","BACK", "A","RESTORE", NULL }, 1, screen, 1);
			else GFX_blitButtonGroup((char*[]){ "B","BACK", NULL }, 0, screen, 1);
			GFX_flip(screen);
			dirty = 0;
		}
		else GFX_sync();
	}
	ran = Kids_savesRun(screen, "Restoring", "restore", name, replace ? "all" : "keep");
	if (ran<0) return -1;
	if (ran) Kids_restored(screen);
	else Kids_savesTell(screen, "Not restored");
	return 1;
}

static int Kids_savesList(Kids_Found* found) { // what list said
	char f[5][96];
	int n = 0;
	for (; n<KIDS_BACKUPS && Kids_savesLine("backup", n, f)==5; n++) {
		snprintf(found[n].name, sizeof(found[n].name), "%.79s", f[0]);
		snprintf(found[n].when, sizeof(found[n].when), "%.19s", f[1]);
		found[n].count = atoi(f[2]);
		snprintf(found[n].why, sizeof(found[n].why), "%.11s", f[3]);
		found[n].other = !strcmp(f[4], "other");
	}
	return n;
}

#define KIDS_SAVE_ROWS 4
static void Kids_restoreList(SDL_Surface* screen, const Kids_Found* found, int count) {
	int at = 0, top = 0, dirty = 1, show_setting = 0;
	PAD_reset();
	while (1) {
		GFX_startFrame();
		PAD_poll();
		if (PAD_justPressed(BTN_B)) return;
		if (PAD_justRepeated(BTN_UP)) { at = (at+count-1)%count; dirty = 1; }
		if (PAD_justRepeated(BTN_DOWN)) { at = (at+1)%count; dirty = 1; }
		if (PAD_justPressed(BTN_A)) {
			if (Kids_restoreOne(screen, &found[at])) return; // restored, or asleep
			PAD_reset();
			dirty = 1;
			continue;
		}
		PWR_update(&dirty, &show_setting, NULL, Kids_afterSleep);
		if (kids_slept || Kids_isLocked()) return;
		if (dirty) {
			if (at<top) top = at;
			if (at>=top+KIDS_SAVE_ROWS) top = at-KIDS_SAVE_ROWS+1;
			GFX_clear(screen);
			char title[48];
			if (count>KIDS_SAVE_ROWS) snprintf(title, sizeof(title), "Restore saves, %d of %d", at+1, count);
			else strcpy(title, "Restore saves");
			Kids_text(screen, font.large, title, COLOR_WHITE, screen->w/2, SCALE1(20));
			for (int i=top; i<count && i<top+KIDS_SAVE_ROWS; i++) {
				const Kids_Found* b = &found[i];
				int w = screen->w-SCALE1(30), y = SCALE1(38)+(i-top)*SCALE1(40);
				SDL_Color ink = i==at ? uintToColour(THEME_COLOR5_255) : COLOR_WHITE;
				Kids_box(screen, (screen->w-w)/2, y, w, SCALE1(37), SCALE1(10), i==at ? uintToColour(THEME_COLOR1_255) : KIDS_IDLE);
				char date[48], detail[96];
				Kids_date(b->when, date, sizeof(date), 1);
				Kids_text(screen, font.medium, date, ink, screen->w/2, y+SCALE1(11));
				snprintf(detail, sizeof(detail), "%s%s%s", Kids_games(b->count), !strcmp(b->why,"restore") ? ", before a restore" : "", b->other ? ", other games card" : "");
				Kids_text(screen, font.tiny, detail, ink, screen->w/2, y+SCALE1(27));
			}
			GFX_blitButtonGroup((char*[]){ "B","BACK", "A","OKAY", NULL }, 1, screen, 1);
			GFX_flip(screen);
			dirty = 0;
		}
		else GFX_sync();
	}
}

void Kids_saves(SDL_Surface* screen) {
	static Kids_Found found[KIDS_BACKUPS];
	int show_setting = 0;
	while (1) {
		int ran = Kids_savesRun(screen, "One moment", "status", NULL, NULL);
		if (ran<0) break;
		if (!ran) { Kids_savesTell(screen, "Save backup"); break; }
		char last[5][96], f[5][96], current[8] = "", failed[96] = "", date[48] = "", line[128];
		int one = Kids_savesNumber("cards")==1, has = Kids_savesLine("last", 0, last)==2;
		if (Kids_savesLine("current", 0, f)) snprintf(current, sizeof(current), "%.7s", f[0]);
		if (Kids_savesLine("failed", 0, f)) snprintf(failed, sizeof(failed), "%s", f[0]);
		if (has) Kids_date(last[0], date, sizeof(date), 1);
		ran = Kids_savesRun(screen, "One moment", "list", NULL, NULL);
		if (ran<0) break;
		int count = ran ? Kids_savesList(found) : 0;

		int dirty = 1, again = 0;
		PAD_reset();
		while (!again) {
			GFX_startFrame();
			PAD_poll();
			if (PAD_justPressed(BTN_B)) goto done;
			if (count && PAD_justPressed(BTN_X)) {
				Kids_restoreList(screen, found, count);
				if (kids_slept || Kids_isLocked()) goto done;
				again = 1;
				continue;
			}
			if (!one && PAD_justPressed(BTN_A)) {
				ran = Kids_savesRun(screen, "Backing up", "backup", "hand", NULL);
				if (ran<0) goto done;
				if (!ran) Kids_savesTell(screen, "Not backed up");
				if (kids_slept || Kids_isLocked()) goto done;
				again = 1;
				continue;
			}
			PWR_update(&dirty, &show_setting, NULL, Kids_afterSleep);
			if (kids_slept || Kids_isLocked()) goto done;
			if (dirty) {
				int mid = screen->h/2;
				GFX_clear(screen);
				Kids_text(screen, font.large, "Save backup", COLOR_WHITE, screen->w/2, mid-SCALE1(70));
				if (one) Kids_lines(screen, font.medium, "With one card there is no second card\nto copy to. File transfer can keep\na copy on a computer, under More.", COLOR_LIGHT_TEXT, mid-SCALE1(36));
				else {
					if (has) {
						snprintf(line, sizeof(line), "Last backup: %s", date);
						Kids_text(screen, font.medium, line, COLOR_WHITE, screen->w/2, mid-SCALE1(36));
						Kids_text(screen, font.medium, Kids_games(atoi(last[1])), COLOR_WHITE, screen->w/2, mid-SCALE1(16));
						if (current[0]) Kids_text(screen, font.small, strcmp(current,"no") ? "Everything is backed up" : "Some saves are newer than that", COLOR_LIGHT_TEXT, screen->w/2, mid+SCALE1(8));
					}
					else {
						Kids_text(screen, font.medium, "No backup yet.", COLOR_WHITE, screen->w/2, mid-SCALE1(36));
						Kids_text(screen, font.small, "Saves are copied after every game.", COLOR_LIGHT_TEXT, screen->w/2, mid-SCALE1(16));
					}
					if (failed[0]) Kids_paragraph(screen, font.small, failed, KIDS_AMBER, mid+SCALE1(34), SCALE1(14));
				}
				if (count) GFX_blitButtonGroup((char*[]){ "X","RESTORE", NULL }, 0, screen, 0);
				if (one) GFX_blitButtonGroup((char*[]){ "B","BACK", NULL }, 0, screen, 1);
				else GFX_blitButtonGroup((char*[]){ "B","BACK", "A","BACK UP NOW", NULL }, 1, screen, 1);
				GFX_flip(screen);
				dirty = 0;
			}
			else GFX_sync();
		}
	}
done:
	PAD_reset();
}

// before the welcome pages of a fresh games card. No code: it can only add saves to a card that has none
void Kids_offerSaves(SDL_Surface* screen) {
	if (!exists(KIDS_RESTORE_OFFER)) return;
	GFX_clearLayers(LAYER_ALL);
	if (Kids_savesRun(screen, "One moment", "offer", NULL, NULL)<=0) return;
	Kids_Found found;
	char f[5][96];
	if (Kids_savesLine("backup", 0, f)!=5) return;
	snprintf(found.name, sizeof(found.name), "%.79s", f[0]);
	char date[48], message[120];
	Kids_date(f[1], date, sizeof(date), 0);
	int count = atoi(f[2]), dirty = 1, show_setting = 0;
	snprintf(message, sizeof(message), "%s from %s.\nPut them back?", Kids_games(count), date);
	uint32_t since = SDL_GetTicks();
	PAD_reset();
	while (1) {
		GFX_startFrame();
		PAD_poll();
		int settled = SDL_GetTicks()-since>800; // mashing A does not answer it
		if (settled && PAD_justPressed(BTN_B)) break;
		if (settled && PAD_justPressed(BTN_A)) {
			int ran = Kids_savesRun(screen, "Restoring", "restore", found.name, "keep");
			if (ran>0) { Kids_restored(screen); break; }
			if (ran==0) Kids_savesTell(screen, "Not restored"); // the offer stays
			kids_slept = 0;
			since = SDL_GetTicks();
			dirty = 1;
			PAD_reset();
			continue;
		}
		PWR_update(&dirty, &show_setting, NULL, Kids_afterSleep);
		if (kids_slept) { kids_slept = 0; dirty = 1; } // it is still there after waking
		if (dirty) {
			GFX_clear(screen);
			Kids_text(screen, font.large, "Saved games found", COLOR_WHITE, screen->w/2, screen->h/2-SCALE1(60));
			Kids_lines(screen, font.medium, message, COLOR_WHITE, screen->h/2-SCALE1(36));
			Kids_text(screen, font.small, "Later: adult mode, Save backup", COLOR_LIGHT_TEXT, screen->w/2, screen->h/2+SCALE1(34));
			GFX_blitButtonGroup((char*[]){ "B","NOT NOW", "A","PUT BACK", NULL }, 1, screen, 1);
			GFX_flip(screen);
			dirty = 0;
		}
		else GFX_sync();
	}
	unlink(KIDS_RESTORE_OFFER);
	sync();
	GFX_clear(screen);
	GFX_clearLayers(LAYER_ALL);
	PAD_reset();
}
