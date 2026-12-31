// Calls src/kids_discs.c for test_discs.py. Built for the test computer.
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../src/kids_discs.h"

static double now(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

int main(int argc, char** argv) {
	char out[1024] = "";
	if (argc == 3 && !strcmp(argv[1], "clean")) {
		char* line = strdup(argv[2]);
		Discs_clean(line);
		fputs(line, stdout);
		free(line);
	}
	else if (argc == 3 && !strcmp(argv[1], "hide")) { // prints what the list keeps, as NextUI would ask
		static char* names[20000];
		static char hidden[20000];
		int count = 0;
		DIR* dh = opendir(argv[2]);
		struct dirent* dp;
		while (dh && (dp = readdir(dh)) && count < 20000) {
			size_t n = strlen(dp->d_name);
			if (dp->d_name[0] == '.' || dp->d_type == DT_DIR || (n > 9 && !strcmp(dp->d_name + n - 9, ".disabled"))) continue;
			names[count++] = strdup(dp->d_name);
		}
		if (dh) closedir(dh);
		double start = now();
		Discs_hide(argv[2], names, count, hidden);
		fprintf(stderr, "%f", now() - start);
		for (int i = 0; i < count; i++) {
			if (!hidden[i]) puts(names[i]);
			free(names[i]);
		}
	}
	else if (argc == 3 && !strcmp(argv[1], "m3u")) {
		if (Discs_findM3u(argv[2], out)) fputs(out, stdout);
	}
	else if (argc == 3 && !strcmp(argv[1], "main")) {
		if (Discs_main(argv[2], out)) fputs(out, stdout);
	}
	else if (argc == 5 && !strcmp(argv[1], "older")) {
		if (Discs_olderSave(argv[2], argv[3], argv[4], out, sizeof(out))) fputs(out, stdout);
	}
	else return 2;
	return 0;
}
