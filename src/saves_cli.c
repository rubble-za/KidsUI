// KidsUI save backup as a program: kidsui-saves.elf, run by launch.sh, at sleep and by the screens.
// usage: kidsui-saves.elf backup <why> [seconds] | status | list | check <id>/<name> | restore <id>/<name> keep|all
//        | offer | finish | sum <file> | reserve
// One fact per line, fields with tabs between. Ends with 0, or with 1 and "error <word> <sentence>".
#include "kids_safe.c" // first, for _GNU_SOURCE
#include "saves.c"

#ifndef KIDSUI_VERSION
#define KIDSUI_VERSION "dev"
#endif

static Sv_Card card = { "/mnt/SDCARD", "/mnt/mmc", "unknown", KIDSUI_VERSION };

static int stop(const Sv_Error* e) {
	printf("error\t%s\t%s\n", e->word, e->text);
	return 1;
}
static void print_found(const Sv_Found* f) {
	printf("backup\t%s/%s\t%s\t%d\t%s\t%s\n", f->id, f->name, f->when, f->count, f->why, f->mine ? "this" : "other");
}

static int status(void) {
	int one = sv_one_card(&card);
	printf("cards\t%d\n", one ? 1 : 2);
	Sv_Backup last;
	int fd = sv_newest(&card, &last);
	if (fd>=0) {
		printf("last\t%s\t%d\n", last.when, sv_count(&last.files));
		close(fd);
	}
	int same = sv_up_to_date(&card, &last);
	if (same>=0) printf("current\t%s\n", same ? "yes" : "no");
	char failed[200];
	sv_last_failure(&card, failed, sizeof(failed));
	if (!one && !sv_mounted(&card)) printf("failed\t%s\n", sv_e_nocard.text);
	else if (same<0) printf("failed\t%s\n", sv_e_read.text);
	else if (failed[0] && !one) printf("failed\t%s\n", failed);
	sv_free_backup(&last);
	return 0;
}

static int list(void) {
	Sv_Found* found;
	int n;
	const Sv_Error* error = sv_list(&card, &found, &n);
	if (error) return stop(error);
	for (int i=0; i<n; i++) print_found(&found[i]);
	free(found);
	return 0;
}

static int check(const char* name) {
	int fd = sv_open_backup(&card, name);
	if (fd<0) return stop(&sv_e_notfound);
	Sv_Backup b;
	const Sv_Error* error = sv_read(fd, &b, 1);
	close(fd);
	if (error) return stop(error);
	Sv_State* s = calloc(b.files.n+1, sizeof(Sv_State));
	error = s ? sv_plan(&card, &b, s) : &sv_e_memory;
	if (!error) {
		int count[5] = {0};
		for (int i=0; i<b.files.n; i++) if (!sv_rtc(b.files.f[i].path)) count[s[i].state]++;
		printf("made\t%s\nsaves\t%d\nnew\t%d\nsame\t%d\nolder\t%d\nnewer\t%d\nblocked\t%d\n", b.when, sv_count(&b.files),
			count[SV_NEW], count[SV_SAME], count[SV_OLDER], count[SV_NEWER], count[SV_BLOCKED]);
		for (int i=0; i<b.files.n; i++) if (s[i].state==SV_NEWER && !sv_rtc(b.files.f[i].path)) printf("name\t%s\n", b.files.f[i].path);
	}
	free(s);
	sv_free_backup(&b);
	return error ? stop(error) : 0;
}

static int restore(const char* name, const char* how) {
	int fd = sv_open_backup(&card, name);
	if (fd<0) return stop(&sv_e_notfound);
	int restored, kept;
	const Sv_Error* error = sv_restore(&card, fd, !strcmp(how, "all"), NULL, &restored, &kept);
	close(fd);
	if (kept) printf("kept\t1\n");
	if (error) return stop(error);
	printf("restored\t%d\n", restored);
	return 0;
}

// at the first start of a freshly made games card: is there something to put back?
static void offer(void) {
	char marker[512];
	sv_path(&card, ".userdata/shared/kidsui-restore-offer", marker, sizeof(marker));
	if (access(marker, F_OK) || !sv_mounted(&card)) return;
	Sv_List now;
	if (sv_scan(&card, &now)) return;
	Sv_Found* found = NULL;
	int n = 0;
	if (!now.n && sv_list(&card, &found, &n)) return;
	for (int i=0; i<n; i++) {
		char name[80];
		snprintf(name, sizeof(name), "%s/%s", found[i].id, found[i].name);
		int fd = sv_open_backup(&card, name);
		if (fd<0) continue;
		Sv_Backup b;
		const Sv_Error* error = sv_read(fd, &b, 1);
		close(fd);
		if (error) continue;
		sv_free_backup(&b);
		print_found(&found[i]);
		free(found);
		return;
	}
	free(found);
	sv_free_list(&now);
	unlink(marker);
}

int main(int argc, char** argv) {
	for (int fd=3; fd<1024; fd++) close(fd); // at sleep a game starts this, and its files and devices are not ours to keep open
	const char* model = getenv("DEVICE");
	if (model) card.model = model;
#ifdef KIDSUI_TEST
	if (getenv("KIDSUI_CARD")) card.card = getenv("KIDSUI_CARD");
	if (getenv("KIDSUI_SYSTEM")) card.system = getenv("KIDSUI_SYSTEM");
#endif
	const char* what = argc>1 ? argv[1] : "";
	if (!strcmp(what, "sum") && argc==3) {
		char hex[65];
		if (sv_sum(argv[2], hex)) return stop(&sv_e_read);
		printf("%s\n", hex);
		return 0;
	}
	if (!strcmp(what, "reserve") && argc==2) { // space set aside for saves, see kids_safe.h. No lock: a backup never waits
		char folder[512];
		sv_path(&card, ".userdata/shared", folder, sizeof(folder));
		Safe_topUp(folder);
		return 0;
	}
	static const char* whys[] = { "game", "sleep", "off", "start", "hand" };
	int backup = !strcmp(what, "backup") && (argc==3 || argc==4), known = 0;
	for (int i=0; backup && i<5; i++) known |= !strcmp(argv[2], whys[i]);
	if (!(known || (argc==2 && (!strcmp(what, "status") || !strcmp(what, "list") || !strcmp(what, "offer") || !strcmp(what, "finish"))) ||
		(argc==3 && !strcmp(what, "check")) || (argc==4 && !strcmp(what, "restore") && (!strcmp(argv[3], "keep") || !strcmp(argv[3], "all"))))) {
		fprintf(stderr, "usage: %s backup <why> [seconds] | status | list | check <name> | restore <name> keep|all | offer | finish | sum <file> | reserve\n", argv[0]);
		return 2;
	}
	if (known && argc==4) { // switching off must not hang here, and ending at any point is safe
		signal(SIGALRM, SIG_DFL);
		alarm(atoi(argv[3]));
	}
	int lock = sv_lock();
	if (lock<0) return stop(&sv_e_games);
	// an interrupted restore comes first, whatever was asked
	const Sv_Error* error = sv_finish(&card);
	int result = 0;
	if (error && !known) result = stop(error); // a backup is still worth making: every save is whole by itself
	else if (known) {
		char name[48];
		int count;
		error = sv_backup(&card, argv[2], name, &count);
		if (error) result = stop(error);
		else if (name[0]) printf("made\t%s\t%d\n", name, count);
		else printf("same\n");
	}
	else if (!strcmp(what, "status")) result = status();
	else if (!strcmp(what, "list")) result = list();
	else if (!strcmp(what, "check")) result = check(argv[2]);
	else if (!strcmp(what, "restore")) result = restore(argv[2], argv[3]);
	else if (!strcmp(what, "offer")) offer();
	sv_unlock(lock);
	return result;
}
