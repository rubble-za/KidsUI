// KidsUI stick check: the screen. Included by kids_screens.c.
// It records the stick while it is left alone and rolled round, then runs kidsui-stick.elf (src/stick.c), which writes
// one report to the games card. Nothing on the handheld is changed.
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

// runs the helper, with the screen kept going. Returns 1 when it ended well, with what it said in result,
// 0 when it failed or took too long, -1 when sleep or the lock ended it
static int Kids_runHelper(SDL_Surface* screen, char* const* argv, const char* say, const char* small, char* result, int max) {
	int out[2], len = 0, dirty = 1, show_setting = 0;
	result[0] = '\0';
	if (pipe2(out, O_CLOEXEC)) return 0;
	pid_t pid = fork();
	if (!pid) {
		dup2(out[1], 1);
		for (int fd=3; fd<1024; fd++) close(fd); // nothing of the menu's
		execv(KIDS_STICK_PROGRAM, argv);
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
		if (ended) {
			kids_helper = 0;
			done = !status; // anything else: it could not run, or not write
			break;
		}
		if (SDL_GetTicks()-start>KIDS_STICK_TIMEOUT) {
			Kids_stopHelper();
			break;
		}
		PWR_disableAutosleep();
		PWR_update(&dirty, &show_setting, Kids_stopHelper, Kids_afterSleep);
		if (kids_slept || Kids_isLocked()) {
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
	int ran = Kids_runHelper(screen, report, "Saving the report", NULL, said, sizeof(said));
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
		ran = Kids_runHelper(screen, memory, "Looking at the stick driver",
			"If this stays for more than two minutes, hold POWER\nuntil it switches off. The report is already saved.", said, sizeof(said));
		if (kids_helper<=0) Kids_clearMarker(); // it ended, so it did not freeze anything
		if (ran<0) return NULL;
		if (!ran || sscanf(said, "memory %15s", found)!=1) Kids_addToReport("Looking at the driver did not finish.");
	}
	const char* first = !strcmp(found, "found") ? (snaps ? "The cause is in the stick driver." : "The driver has its usual settings.") :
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
