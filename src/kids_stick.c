// KidsUI stick check and smooth stick: the screens. Included by kids_screens.c.
// The check records the stick while it is left alone and rolled round, then runs kidsui-stick.elf (src/stick.c), which
// writes one report to the games card and changes nothing. Smooth stick runs the same program to switch the driver's
// rest zones per axis off or back on, in memory only.
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>

#define KIDS_STICK_PROGRAM SYSTEM_PATH "/bin/kidsui-stick.elf"
#define KIDS_STICK_SAMPLES "/tmp/kidsui-stick-samples.txt"
#define KIDS_STICK_REPORT SDCARD_PATH "/Saves/KidsUI stick check.txt" // File transfer reaches Saves
#define KIDS_STICK_STOPPED SDCARD_PATH "/Saves/KidsUI stick check (stopped).txt"
// there while the driver is being looked at. Still there at the next check: reading it froze the handheld
#define KIDS_STICK_MARKER SHARED_USERDATA_PATH "/kidsui-stick-reading"
#define KIDS_STICK_REST 3000
#define KIDS_STICK_ROLL 20000
#define KIDS_STICK_TIMEOUT 90000
#define KIDS_SMOOTH_STATE SHARED_USERDATA_PATH "/kidsui-stick-fix" // also in launch.sh, see src/stick.c for what is in it
#define KIDS_SMOOTH_LOG USERDATA_PATH "/logs/stickfix.txt"
#define KIDS_SMOOTH_BEFORE USERDATA_PATH "/logs/stickfix-before.txt" // the run before it, launch.sh keeps it too

static pid_t kids_helper = 0;

// asks it to end, and waits at most a second: one stuck inside the kernel cannot be ended, and is left
static int Kids_helperGone(void) {
	for (int i=0; i<100 && kids_helper>0; i++) {
		if (waitpid(kids_helper, NULL, WNOHANG)!=0) kids_helper = 0;
		else usleep(10000);
	}
	return kids_helper<=0;
}
static void Kids_stopHelper(void) {
	if (kids_helper<=0) return;
	kill(kids_helper, SIGKILL);
	Kids_helperGone();
}

static void Kids_stickWait(SDL_Surface* screen, const char* say, const char* small) {
	GFX_clear(screen);
	Kids_text(screen, font.large, say, COLOR_WHITE, screen->w/2, screen->h/2-SCALE1(24));
	if (small) Kids_lines(screen, font.small, small, COLOR_LIGHT_TEXT, screen->h/2+SCALE1(4));
	GFX_flip(screen);
}

// runs a helper program, with the screen kept going. Returns 1 when it ended well, with what it said in result,
// 0 when it failed or took longer than timeout, -1 when sleep or the lock ended it. Also used by the save backup
static int Kids_runHelper(SDL_Surface* screen, const char* program, char* const* argv, const char* say, const char* small, char* result, int max, int timeout) {
	int out[2], len = 0, dirty = 1, show_setting = 0;
	int was_locked = Kids_isLocked(); // the offer at the first start runs while locked
	result[0] = '\0';
	if (pipe2(out, O_CLOEXEC)) return 0;
	pid_t pid = fork();
	if (!pid) {
		dup2(out[1], 1);
		for (int fd=3; fd<1024; fd++) close(fd); // nothing of the menu's
		execv(program, argv);
		_exit(127);
	}
	close(out[1]);
	if (pid<0) { close(out[0]); return 0; }
	fcntl(out[0], F_SETFL, O_NONBLOCK);
	kids_helper = pid;
	uint32_t start = SDL_GetTicks();
	int done = 0;
	PAD_reset();
	while (!done) {
		GFX_startFrame();
		PAD_poll(); // B does not stop it here
		int status = 0;
		pid_t ended = waitpid(pid, &status, WNOHANG);
		ssize_t n;
		while (len<max-1 && (n = read(out[0], result+len, max-1-len))>0) len += n;
		result[len] = '\0';
		char rest[256]; // more than fits is dropped, or the program would wait for ever
		while (len>=max-1 && read(out[0], rest, sizeof(rest))>0) {}
		if (ended) {
			kids_helper = 0;
			done = !status; // anything else: it could not run, or not write
			break;
		}
		if (SDL_GetTicks()-start>(uint32_t)timeout) {
			Kids_stopHelper();
			break;
		}
		PWR_disableAutosleep();
		PWR_update(&dirty, &show_setting, Kids_stopHelper, Kids_afterSleep);
		if (kids_slept || (!was_locked && Kids_isLocked())) {
			Kids_stopHelper();
			done = -1;
			break;
		}
		if (dirty) {
			Kids_stickWait(screen, say, small);
			dirty = 0;
		}
		else GFX_sync();
	}
	close(out[0]);
	PWR_enableAutosleep();
	return done;
}

// hands off for a moment, then rolling. Returns 0 when B, sleep or the lock stopped it
static int Kids_stickRecord(SDL_Surface* screen, FILE* file) {
	int show_setting = 0, dirty = 1, rolling = 0, ok = 0;
	int lo[KIDS_AXIS_COUNT], hi[KIDS_AXIS_COUNT];
	kids_slept = 0;
	PAD_reset();
	uint32_t since = SDL_GetTicks();
	Kids_record(file, "rest");
	while (1) {
		GFX_startFrame();
		PAD_poll();
		uint32_t now = SDL_GetTicks();
		if (PAD_justPressed(BTN_B)) break;
		if (!rolling && now-since>=KIDS_STICK_REST) {
			rolling = 1;
			since = now;
			Kids_record(file, "roll");
			memcpy(lo, kids_raw.axis, sizeof(lo));
			memcpy(hi, kids_raw.axis, sizeof(hi));
		}
		if (rolling && now-since>=KIDS_STICK_ROLL) { ok = 1; break; }
		PWR_disableAutosleep(); // rolling the stick presses no button
		PWR_update(&dirty, &show_setting, NULL, Kids_afterSleep);
		if (kids_slept || Kids_isLocked()) break;

		int pair = 0;
		if (rolling) {
			for (int i=0; i<KIDS_AXIS_COUNT; i++) {
				lo[i] = MIN(lo[i], kids_raw.axis[i]);
				hi[i] = MAX(hi[i], kids_raw.axis[i]);
			}
			pair = hi[2]-lo[2]+hi[3]-lo[3] > hi[0]-lo[0]+hi[1]-lo[1] ? 2 : 0;
		}
		GFX_clear(screen);
		Kids_lines(screen, font.medium, rolling ? "Roll the stick slowly round its edge,\nagain and again." : "Keep your hands off the stick.", COLOR_WHITE, SCALE1(14));
		int cx = screen->w/2, cy = screen->h/2 + SCALE1(6), size = SCALE1(110);
		Kids_stickBox(screen, cx, cy, size, kids_raw.axis[pair], kids_raw.axis[pair+1], KIDS_IDLE);
		if (rolling) {
			char left[32];
			snprintf(left, sizeof(left), "%d seconds left", (int)(KIDS_STICK_ROLL-(now-since)+999)/1000);
			Kids_text(screen, font.small, left, COLOR_LIGHT_TEXT, cx, cy+size/2+SCALE1(12));
		}
		GFX_blitButtonGroup((char*[]){ "B","BACK", NULL }, 0, screen, 1);
		GFX_flip(screen);
	}
	Kids_record(NULL, NULL);
	PWR_enableAutosleep();
	return ok;
}

static void Kids_syncFolder(const char* path) {
	int fd = open(path, O_RDONLY);
	if (fd<0) return;
	fsync(fd);
	close(fd);
}
static int Kids_setMarker(void) {
	int fd = open(KIDS_STICK_MARKER, O_WRONLY|O_CREAT|O_TRUNC, 0644);
	if (fd<0) return 0;
	int ok = write(fd, "1\n", 2)==2;
	ok = fsync(fd)==0 && ok;
	close(fd);
	Kids_syncFolder(SHARED_USERDATA_PATH);
	return ok;
}
static void Kids_clearMarker(void) {
	unlink(KIDS_STICK_MARKER);
	sync();
}
static void Kids_addToReport(const char* line) {
	FILE* file = fopen(KIDS_STICK_REPORT, "a");
	if (!file) return;
	fprintf(file, "\n%s\n", line);
	fflush(file);
	fsync(fileno(file));
	fclose(file);
}

// what smooth stick said, so that one file from Saves tells it all
static void Kids_addLog(const char* title, const char* path) {
	static char text[16384];
	FILE* file = fopen(path, "r");
	if (!file) return;
	int at = snprintf(text, sizeof(text), "== %s ==\n", title);
	at += fread(text+at, 1, sizeof(text)-1-at, file);
	text[at] = '\0';
	fclose(file);
	Kids_addToReport(text);
}

// the whole check after the first screen. Returns the title and message to end with, NULL to leave without one
static const char* Kids_stickSteps(SDL_Surface* screen, char* message, int max) {
	FILE* file = fopen(KIDS_STICK_SAMPLES, "w");
	if (!file) { snprintf(message, max, "It did not start."); return "Stick check stopped"; }
	int ok = Kids_stickRecord(screen, file);
	fclose(file);
	if (!ok) return NULL;

	int stopped = exists(KIDS_STICK_MARKER); // an earlier check froze while reading the driver
	Kids_stickWait(screen, "Saving the report", NULL);
	mkdir(SDCARD_PATH "/Saves", 0755);
	if (stopped && exists(KIDS_STICK_REPORT) && !exists(KIDS_STICK_STOPPED)) rename(KIDS_STICK_REPORT, KIDS_STICK_STOPPED); // it shows where

	char said[128], verdict[8] = "";
	char* report[] = { "kidsui-stick.elf", "report", KIDS_STICK_SAMPLES, KIDS_STICK_REPORT, NULL };
	int ran = Kids_runHelper(screen, KIDS_STICK_PROGRAM, report, "Saving the report", NULL, said, sizeof(said), KIDS_STICK_TIMEOUT);
	if (ran<0) return NULL;
	if (!ran || sscanf(said, "stick %7s", verdict)!=1) {
		snprintf(message, max, "The card could not be written.");
		return "Not saved";
	}
	sync();
	if (!strcmp(verdict, "roll")) {
		Kids_addToReport("The driver was not looked at: the stick was not rolled far or long enough.");
		snprintf(message, max, "It has to reach the edge all the way\nround. Please do the check again.");
		return "Roll it further round";
	}
	int snaps = !strcmp(verdict, "snaps");

	char found[16] = "";
	if (stopped) Kids_addToReport("The driver was not looked at: an earlier check did not finish reading it.");
	else if (!Kids_setMarker()) Kids_addToReport("The driver was not looked at: the card could not be written.");
	else {
		char* memory[] = { "kidsui-stick.elf", "memory", KIDS_STICK_REPORT, NULL };
		ran = Kids_runHelper(screen, KIDS_STICK_PROGRAM, memory, "Looking at the stick driver",
			"If this stays for more than two minutes, hold POWER\nuntil it switches off. The report is already saved.", said, sizeof(said), KIDS_STICK_TIMEOUT);
		if (kids_helper<=0) Kids_clearMarker(); // it ended, so it did not freeze anything
		if (ran<0) return NULL;
		if (!ran || sscanf(said, "memory %15s", found)!=1) Kids_addToReport("Looking at the driver did not finish.");
	}
	Kids_addLog("Smooth stick, last run", KIDS_SMOOTH_LOG);
	Kids_addLog("Smooth stick, the run before", KIDS_SMOOTH_BEFORE);
	const char* first = !strcmp(found, "fixed") ? "Smooth stick is on." :
		!strcmp(found, "found") ? (snaps ? "The cause is in the stick driver." : "The driver has its usual settings.") :
		!strcmp(found, "other") ? "The driver looks different than expected." :
		!strcmp(found, "missing") ? "The driver's settings were not found." : "The driver could not be read.";
	snprintf(message, max, "%s\nThe report is in Saves on the games card,\nFile transfer can fetch it.", first);
	return snaps ? "The stick snaps" : "No snapping seen";
}

void Kids_stickCheck(SDL_Surface* screen) {
	if (!Kids_ask(screen, "Stick check", "Looks at why the stick snaps.\nChanges nothing. Takes a minute.", "START")) return;
	char message[200];
	const char* title = Kids_stickSteps(screen, message, sizeof(message));
	unlink(KIDS_STICK_SAMPLES);
	sync();
	if (title) {
		Kids_wasBusy(); // only buttons count as input, and the last one was before the rolling
		Kids_ask(screen, title, message, NULL);
	}
	PAD_reset();
}

///////////////////////////////
// smooth stick

enum { KIDS_SMOOTH_ON, KIDS_SMOOTH_OFF, KIDS_SMOOTH_FAILED, KIDS_SMOOTH_OTHER };

static void Kids_firstLine(const char* path, char* line, int max) { // "" when there is none
	line[0] = '\0';
	FILE* file = fopen(path, "r");
	if (!file) return;
	if (!fgets(line, max, file)) line[0] = '\0';
	line[strcspn(line, "\r\n")] = '\0';
	fclose(file);
}
static void Kids_lastLine(const char* path, char* line, int max) {
	char next[256];
	line[0] = '\0';
	FILE* file = fopen(path, "r");
	if (!file) return;
	while (fgets(next, sizeof(next), file)) {
		next[strcspn(next, "\r\n")] = '\0';
		if (next[0]) snprintf(line, max, "%s", next);
	}
	fclose(file);
}

// the state file says why it is left alone. Without one the log tells how the last run went
static int Kids_smoothState(void) {
	char line[256];
	if (exists(KIDS_SMOOTH_STATE)) {
		Kids_firstLine(KIDS_SMOOTH_STATE, line, sizeof(line));
		if (!strcmp(line, "off")) return KIDS_SMOOTH_OFF;
		return strncmp(line, "other ", 6) ? KIDS_SMOOTH_FAILED : KIDS_SMOOTH_OTHER;
	}
	Kids_lastLine(KIDS_SMOOTH_LOG, line, sizeof(line));
	if (!strcmp(line, "fix on")) return KIDS_SMOOTH_ON;
	if (!strcmp(line, "fix other")) return KIDS_SMOOTH_OTHER;
	return strcmp(line, "fix failed") ? KIDS_SMOOTH_OFF : KIDS_SMOOTH_FAILED;
}

// runs fix or unfix and keeps all it said in the log. Returns 0 when sleep or the lock ended it
static int Kids_smoothRun(SDL_Surface* screen, char* command, char* last, int max) {
	static char said[16384];
	char* argv[] = { "kidsui-stick.elf", command, KIDS_SMOOTH_STATE, NULL };
	int ran = Kids_runHelper(screen, KIDS_STICK_PROGRAM, argv, "One moment", NULL, said, sizeof(said), KIDS_STICK_TIMEOUT);
	char before[32];
	Kids_lastLine(KIDS_SMOOTH_LOG, before, sizeof(before));
	if (strncmp(before, "fix skipped", 11)) rename(KIDS_SMOOTH_LOG, KIDS_SMOOTH_BEFORE); // a skipped run says nothing worth keeping
	FILE* file = fopen(KIDS_SMOOTH_LOG, "w");
	if (file) {
		fputs(said, file);
		fclose(file);
	}
	sync();
	if (ran<0) return 0;
	int len = strlen(said);
	while (len>0 && said[len-1]=='\n') said[--len] = '\0';
	char* at = strrchr(said, '\n');
	snprintf(last, max, "%s", ran ? (at ? at+1 : said) : "");
	Kids_wasBusy(); // it can take a while, and sleep counts from the last button
	return 1;
}

void Kids_smoothStick(SDL_Surface* screen) {
	char last[32];
	int state = Kids_smoothState();
	const char* other = "The stick driver is not the one\nKidsUI knows. Nothing was changed.";
	if (state==KIDS_SMOOTH_ON) {
		if (Kids_ask(screen, "Smooth stick is on", "The stick moves freely in every direction.\nIt is set again at every start.", "TURN OFF") &&
			Kids_smoothRun(screen, "unfix", last, sizeof(last))) {
			if (!strcmp(last, "fix off")) Kids_ask(screen, "Smooth stick is off", "The stick works as Anbernic made it.", NULL);
			else Kids_ask(screen, "That did not work", "Switch the handheld off and on.\nThat puts the stick back.", NULL);
		}
	}
	else if (Kids_ask(screen, state==KIDS_SMOOTH_OTHER ? "Not for this handheld" : "Smooth stick is off",
		state==KIDS_SMOOTH_OTHER ? other : state==KIDS_SMOOTH_FAILED ? "It did not work last time,\nso it is left alone." : "The stick snaps to straight lines.",
		state==KIDS_SMOOTH_OFF ? "TURN ON" : "TRY AGAIN")) {
		unlink(KIDS_SMOOTH_STATE);
		sync();
		if (Kids_smoothRun(screen, "fix", last, sizeof(last))) {
			if (!strcmp(last, "fix on")) Kids_ask(screen, "Smooth stick is on", "Check the middle now with\nStick calibration.", NULL);
			else if (!strcmp(last, "fix other")) Kids_ask(screen, "Not for this handheld", other, NULL);
			else Kids_ask(screen, "Smooth stick is off", "It did not work,\nso it is left alone.", NULL);
		}
	}
	PAD_reset();
}
