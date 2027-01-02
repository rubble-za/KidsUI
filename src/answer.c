// KidsUI: what a card answers to "kids mode?", and the switch all other parts read, set from that answer. The only
// program that decides and writes it. Plain C and POSIX, built by itself and tested by test/test_answer.py.
// usage: kidsui-answer.elf start | set on|off
// start: run by launch.sh at every start, prints ask, on or off. set: run by settings.elf. In any doubt or error: on.
//
// The answer is on the games card, and for on and off also copied to the system card, one file for each games card,
// so that a lost or damaged file does not switch kids mode off. The files hold exactly one of the three lines below.
#include "saves.c" // for the card's id, the mounted system card and the small file helpers

enum { MISSING, DAMAGED, ASK, ON, OFF };
static const char* words[] = { "missing", "damaged", "ask", "on", "off" };

static Sv_Card card = { "/mnt/SDCARD", "/mnt/mmc", "unknown", "" };
static char shared[600], answer_path[600], switch_path[600], copies_path[600];
static int mounted;		// the system card is there to keep copies on
static int changed;		// something was written, for the log

static void text_of(int answer, char* out, size_t max) { snprintf(out, max, "KidsUI answer 1 %s\n", words[answer]); }

static int read_answer(const char* path) { // only a file that is not there is MISSING
	int fd = open(path, O_RDONLY|O_NONBLOCK|O_CLOEXEC);
	if (fd<0) return errno==ENOENT ? MISSING : DAMAGED;
	char text[64], want[64];
	size_t n = 0;
	ssize_t got = 0;
	while (n<sizeof(text) && (got = read(fd, text+n, sizeof(text)-n))>0) n += got;
	close(fd);
	if (got<0) return DAMAGED;
	for (int a=ASK; a<=OFF; a++) {
		text_of(a, want, sizeof(want));
		if (n==strlen(want) && !memcmp(text, want, n)) return a;
	}
	return DAMAGED;
}

static int sync_folder(const char* path) {
	int fd = open(path, O_RDONLY|O_DIRECTORY|O_CLOEXEC);
	if (fd<0) return -1;
	int bad = sv_sync_dir(fd);
	close(fd);
	return bad;
}
// written beside the old one, synced, renamed, and the folder synced
static int put(const char* path, const char* text) {
	char tmp[700], folder[700];
	snprintf(tmp, sizeof(tmp), "%s.new", path);
	snprintf(folder, sizeof(folder), "%s", path);
	*strrchr(folder, '/') = '\0';
	sv_point("answer-write");
	int fd = open(tmp, O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC, 0644);
	if (fd<0) return -1;
	int bad = sv_write(fd, text, strlen(text)) || fsync(fd);
	sv_point("answer-rename");
	if (close(fd) || bad || rename(tmp, path)) { unlink(tmp); return -1; }
	sv_point("answer-sync");
	changed = 1;
	return sync_folder(folder);
}

static void make_shared(void) { sv_folders(&card, ".userdata/shared/x"); }

///////////////////////////////
// the copy on the system card

// where this games card's copy is. make: give the card an id when it has none
static int copy_path(char* out, size_t max, int make) {
	char id[17];
	if (!mounted || !sv_card_id(&card, id, make)) return 0;
	snprintf(out, max, "%s/%s.txt", copies_path, id);
	return 1;
}
static int read_copy(void) {
	char path[700];
	if (!copy_path(path, sizeof(path), 0)) return MISSING;
	int a = read_answer(path);
	return a==ASK ? DAMAGED : a; // ask is never copied
}
static int write_copy(int answer) { // 0 also without a system card
	if (!mounted) return 0;
	char path[700], text[64];
	make_shared();
	if (!copy_path(path, sizeof(path), 1)) return -1;
	if (!mkdir(copies_path, 0755)) sync_folder(card.system);
	text_of(answer, text, sizeof(text));
	return put(path, text);
}

///////////////////////////////
// writing an answer. Kids mode on: the switch first. Off: the switch last

static int switch_there(void) { struct stat st; return !stat(switch_path, &st); }
static void make_switch(void) {
	if (switch_there()) return;
	make_shared();
	put(switch_path, "1\n");
}
static void write_games(int answer) {
	char text[64];
	if (read_answer(answer_path)==answer) return;
	make_shared();
	text_of(answer, text, sizeof(text));
	put(answer_path, text);
}

// ask and on: does all it can, fails only without the switch at the end. ask is not copied. For ask the answer comes
// first: with the switch alone, a power cut would leave a new card that looks used, and it would never get its setup
static int set_locked(int answer) {
	if (answer==ASK) write_games(answer);
	make_switch();
	write_games(answer);
	if (answer==ON && read_copy()!=ON) write_copy(ON);
	return switch_there() ? 0 : -1;
}

static int keep_on(void) { // off failed, so all of it says on again
	make_switch();
	write_games(ON);
	if (read_copy()!=ON) write_copy(ON);
	return -1;
}
static int set_off(void) {
	int copy = read_copy(), games = read_answer(answer_path);
	// a copy that says on and stays would switch kids mode on again at the next start
	if (copy!=OFF && write_copy(OFF) && copy==ON) return keep_on();
	if (games!=OFF) {
		char text[64];
		make_shared();
		text_of(OFF, text, sizeof(text));
		if (put(answer_path, text)) return keep_on();
	}
	sv_point("answer-switch");
	if (unlink(switch_path)) {
		struct stat st; // a read-only card says so also when there is nothing to remove
		if (!stat(switch_path, &st) || errno!=ENOENT) return keep_on();
	}
	else {
		changed = 1;
		sync_folder(shared);
	}
	return 0;
}

///////////////////////////////
// at the start

// no trace of KidsUI on this games card
static int is_fresh(void) {
	static const char* allowed[] = { "kidsui-update-url.txt", "kidsui-welcome", "kidsui-restore-offer", "kidsui-card", "kidsui-hand-over", "kidsui-setup-offer" };
	DIR* dir = opendir(shared);
	if (!dir) return errno==ENOENT;
	int fresh = 1;
	struct dirent* e;
	errno = 0;
	while (fresh && (e = readdir(dir))) {
		const char* name = e->d_name;
		size_t n = strlen(name);
		int known = !strcmp(name, ".") || !strcmp(name, "..") || (n>4 && !strcmp(name+n-4, ".new"));
		for (int i=0; i<6; i++) known |= !strcmp(name, allowed[i]);
		if (!known) fresh = 0;
		errno = 0;
	}
	if (fresh && errno) fresh = 0;
	closedir(dir);
	return fresh;
}

// any games card's copy that says on, or can not be read
static int other_card_on(void) {
	if (!mounted) return 0;
	DIR* dir = opendir(copies_path);
	if (!dir) return errno!=ENOENT;
	int on = 0;
	struct dirent* e;
	errno = 0;
	while (!on && (e = readdir(dir))) {
		if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) {
			char path[900];
			snprintf(path, sizeof(path), "%s/%s", copies_path, e->d_name);
			int a = read_answer(path);
			on = a!=OFF && a!=MISSING;
		}
		errno = 0;
	}
	if (!on && errno) on = 1;
	closedir(dir);
	return on;
}

// kidsui-version of the start before this one: 1 below 0.5.0, which had no answer yet
static int before_the_answer(const char* path) {
	char text[32];
	if (!sv_get_file(path, text, sizeof(text))) return 0;
	text[strcspn(text, "\r\n")] = '\0';
	int major, minor, patch;
	char rest;
	if (!text[0] || strspn(text, "0123456789.")!=strlen(text) || sscanf(text, "%d.%d.%d%c", &major, &minor, &patch, &rest)!=3) return 0;
	return major==0 && minor<5;
}

static void log_line(const char* what, int games, int copy) {
	char path[600], line[200], when[32];
	sv_folders(&card, ".userdata/h700/logs/x");
	sv_path(&card, ".userdata/h700/logs/answer.txt", path, sizeof(path));
	struct stat st;
	int big = !stat(path, &st) && st.st_size>8192;
	int fd = open(path, O_WRONLY|O_CREAT|O_APPEND|O_CLOEXEC|(big ? O_TRUNC : 0), 0644);
	if (fd<0) return;
	time_t now = time(NULL);
	struct tm t;
	localtime_r(&now, &t);
	strftime(when, sizeof(when), "%Y-%m-%d %H:%M", &t);
	int n = snprintf(line, sizeof(line), "%s start: %s (card said %s, copy %s)\n", when, what, words[games], words[copy]);
	sv_write(fd, line, n);
	close(fd);
}

static int start(void) {
	char version[600], marker[600];
	int fresh = is_fresh();
	sv_path(&card, ".userdata/shared/kidsui-version", version, sizeof(version));
	struct stat st;
	if (stat(version, &st) && errno==ENOENT) {
		// the welcome pages, and a new games card can take the saves back from the system card
		make_shared();
		sv_path(&card, ".userdata/shared/kidsui-welcome", marker, sizeof(marker));
		put(marker, "1\n");
		sv_path(&card, ".userdata/shared/kidsui-restore-offer", marker, sizeof(marker));
		put(marker, "1\n");
		changed = 0;
	}
	int games = read_answer(answer_path), copy = read_copy(), answer;
	if (before_the_answer(version)) { // an update takes over what was switched on or off
		int off = stat(switch_path, &st) && errno==ENOENT;
		if (games==MISSING) answer = off ? OFF : ON;
		else answer = games==OFF && off ? OFF : ON;
	}
	else if (fresh) {
		answer = other_card_on() ? ON : ASK;
		if (answer==ON) { // locked at once, so an adult is asked to set it up: at the start, and after the code
			sv_path(&card, ".userdata/shared/kidsui-hand-over", marker, sizeof(marker));
			put(marker, "1\n");
			sv_path(&card, ".userdata/shared/kidsui-setup-offer", marker, sizeof(marker));
			put(marker, "1\n");
		}
	}
	else if (games==ON) answer = ON;
	else if (games==ASK) answer = copy==ON ? ON : ASK;
	else if (games==OFF) answer = copy==ON ? ON : OFF;
	else answer = copy==OFF ? OFF : ON; // lost or damaged, and the card was used before

	if (answer==OFF) {
		if (set_off()) {
			answer = ON;
			if (!switch_there()) return 1;
		}
	}
	else {
		int failed = set_locked(answer);
		// a setup whose start can not be written would be gone at the next one
		if (answer==ASK && read_answer(answer_path)!=ASK) {
			answer = ON;
			failed = set_locked(ON);
		}
		if (failed) return 1; // launch.sh then makes the switch itself
	}
	if (changed || games==DAMAGED || copy==DAMAGED) log_line(words[answer], games, copy);
	printf("%s\n", words[answer]);
	return 0;
}

int main(int argc, char** argv) {
#ifdef KIDSUI_TEST
	if (getenv("KIDSUI_CARD")) card.card = getenv("KIDSUI_CARD");
	if (getenv("KIDSUI_SYSTEM")) card.system = getenv("KIDSUI_SYSTEM");
#endif
	int starting = argc==2 && !strcmp(argv[1], "start");
	int setting = argc==3 && !strcmp(argv[1], "set") && (!strcmp(argv[2], "on") || !strcmp(argv[2], "off"));
	if (!starting && !setting) {
		fprintf(stderr, "usage: %s start | set on|off\n", argv[0]);
		return 2;
	}
	sv_path(&card, ".userdata/shared", shared, sizeof(shared));
	sv_path(&card, ".userdata/shared/kidsui-answer", answer_path, sizeof(answer_path));
	sv_path(&card, ".userdata/shared/enable-kids-mode", switch_path, sizeof(switch_path));
	snprintf(copies_path, sizeof(copies_path), "%s/KidsUI setup", card.system);
	mounted = sv_mounted(&card);
	if (starting) return start();
	return (strcmp(argv[2], "on") ? set_off() : set_locked(ON)) ? 1 : 0;
}
