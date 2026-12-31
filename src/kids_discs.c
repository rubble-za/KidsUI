// KidsUI: one entry per disc game. Only the list changes: no file is moved, renamed or deleted.
// Plain C without SDL, so that test/test_discs.py can build it on any computer.
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "kids_discs.h"

#define SHEET_BYTES (64 * 1024) // a real sheet is a few kilobytes: a huge file under such a name must not stall the list
#define SHEET_FILES 99			// tracks of a .cue, discs of an .m3u
#define LINE_SIZE 1024

typedef char Name[DISCS_PATH];

static int ends(const char* name, const char* end) {
	size_t n = strlen(name), e = strlen(end);
	return n >= e && !strcasecmp(name + n - e, end);
}
static int endsAny(const char* name, const char* const* list) {
	for (int i = 0; list[i]; i++)
		if (ends(name, list[i])) return 1;
	return 0;
}
static const char* const SHEETS[] = {".cue", ".m3u", NULL};
static const char* const COMPANIONS[] = {".ccd", ".sub", ".mds", ".sbi", NULL};
static const char* const IMAGES[] = {".cue", ".img", ".bin", ".mdf", ".iso", ".chd", ".pbp", NULL};
static const char* const TRACKS[] = {".bin", ".img", ".iso", ".wav", ".mdf", NULL};

void Discs_clean(char* line) {
	char* s = line;
	if (!strncmp(s, "\xEF\xBB\xBF", 3)) s += 3;
	while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
	size_t n = strlen(s);
	while (n && strchr(" \t\r\n", s[n - 1])) n--;
	if (*s == '#') n = 0;
	memmove(line, s, n);
	line[n] = '\0';
}

// the next line into line[LINE_SIZE]. 1: a line, 0: the end, -1: one that cannot be used (too long, binary, past the limit)
static int nextLine(FILE* file, long* left, char* line) {
	int n = 0, bad = 0, any = 0, c = 0;
	while (*left > 0 && (c = getc(file)) != EOF) {
		(*left)--;
		any = 1;
		if (c == '\n') break;
		if (!c || n >= LINE_SIZE - 1) bad = 1;
		else line[n++] = c;
	}
	line[n] = '\0';
	if (!any) return 0;
	if (*left <= 0) bad = 1;
	return bad ? -1 : 1;
}

// the file a cue's FILE line names. 0: not such a line, 1: a name in this folder, -1: one that cannot be used
static int cueLine(const char* line, char* name) {
	if (strncasecmp(line, "FILE", 4) || (line[4] != ' ' && line[4] != '\t')) return 0;
	const char* s = line + 4;
	while (*s == ' ' || *s == '\t') s++;
	const char* end;
	if (*s == '"') {
		end = strchr(++s, '"');
		if (!end) return -1;
	}
	else { // without quotes the last word is the type, the rest is the name
		end = s + strlen(s);
		while (end > s && end[-1] != ' ' && end[-1] != '\t') end--;
		while (end > s && (end[-1] == ' ' || end[-1] == '\t')) end--;
	}
	size_t n = end - s;
	if (!n || n >= DISCS_PATH) return -1;
	memcpy(name, s, n);
	name[n] = '\0';
	return strpbrk(name, "/\\") ? -1 : 1;
}

// the files a sheet names, into out[SHEET_FILES]: the tracks of a .cue or the discs of an .m3u that belong to this folder.
// -1: not readable, or a .cue that is broken or names a file elsewhere
static int readSheet(const char* dir, const char* sheet, Name* out) {
	char path[1024], line[LINE_SIZE];
	if (snprintf(path, sizeof(path), "%s/%s", dir, sheet) >= (int)sizeof(path)) return -1;
	FILE* file = fopen(path, "r");
	if (!file) return -1;
	int cue = ends(sheet, ".cue"), count = 0, got;
	long left = SHEET_BYTES;
	while ((got = nextLine(file, &left, line))) {
		if (got < 0) {
			if (!cue) continue;
			count = -1;
			break;
		}
		Discs_clean(line);
		Name name;
		if (cue) {
			int is = cueLine(line, name);
			if (!is) continue;
			if (is < 0 || count >= SHEET_FILES) {
				count = -1;
				break;
			}
		}
		else {
			if (!line[0] || strpbrk(line, "/\\") || strlen(line) >= DISCS_PATH || count >= SHEET_FILES) continue;
			snprintf(name, sizeof(name), "%s", line);
		}
		memcpy(out[count++], name, sizeof(Name));
	}
	fclose(file);
	return count;
}

///////////////////////////////
// the files of a folder, sorted, to look names up in

typedef struct {
	const char* name;
	int i;
} Item;
typedef struct {
	const char* dir;
	Item* items;
	int count;
	char** own; // names read by loadFolder
} Folder;

static int byName(const void* a, const void* b) {
	return strcasecmp(((const Item*)a)->name, ((const Item*)b)->name);
}
static int indexFolder(Folder* f, const char* dir, char* const* names, int count) {
	f->dir = dir;
	f->count = count;
	f->own = NULL;
	f->items = malloc(sizeof(Item) * (count ? count : 1));
	if (!f->items) return 0;
	for (int i = 0; i < count; i++) f->items[i] = (Item){names[i], i};
	qsort(f->items, count, sizeof(Item), byName);
	return 1;
}
// without folders and without what the list never shows
static int loadFolder(Folder* f, const char* dir) {
	DIR* dh = opendir(dir);
	if (!dh) return 0;
	char** names = NULL;
	int count = 0, room = 0;
	struct dirent* dp;
	while ((dp = readdir(dh))) {
		if (dp->d_name[0] == '.' || ends(dp->d_name, ".disabled") || dp->d_type == DT_DIR) continue;
		if (count == room) {
			char** more = realloc(names, sizeof(char*) * (room = room ? room * 2 : 64));
			if (!more) break;
			names = more;
		}
		if (!(names[count] = strdup(dp->d_name))) break;
		count++;
	}
	closedir(dh);
	if (!indexFolder(f, dir, names, count)) {
		while (count) free(names[--count]);
		free(names);
		return 0;
	}
	f->own = names;
	return 1;
}
static void freeFolder(Folder* f) {
	if (f->own) {
		for (int i = 0; i < f->count; i++) free(f->own[i]);
		free(f->own);
	}
	free(f->items);
}
static const Item* find(const Folder* f, const char* name) {
	Item key = {name, 0};
	return bsearch(&key, f->items, f->count, sizeof(Item), byName);
}
// all files a .cue names are there, at least one. Also ones the list does not show, such as a hidden file
static int complete(const Folder* f, Name* files, int count) {
	for (int i = 0; i < count; i++) {
		if (find(f, files[i])) continue;
		char path[1024];
		if (snprintf(path, sizeof(path), "%s/%s", f->dir, files[i]) >= (int)sizeof(path) || access(path, F_OK)) return 0;
	}
	return count > 0;
}
static int named(const char* name, Name* files, int count) {
	for (int i = 0; i < count; i++)
		if (!strcasecmp(name, files[i])) return 1;
	return 0;
}
// "dir/name.ext" into its two parts
static int split(const char* path, char* dir, const char** name) {
	const char* slash = strrchr(path, '/');
	if (!slash || slash - path >= 1024) return 0;
	memcpy(dir, path, slash - path);
	dir[slash - path] = '\0';
	*name = slash + 1;
	return 1;
}

///////////////////////////////

void Discs_hide(const char* dir, char* const* names, int count, char* hidden) {
	memset(hidden, 0, count);
	Folder f;
	if (count <= 0 || !indexFolder(&f, dir, names, count)) return;
	Name* files = malloc(sizeof(Name) * SHEET_FILES);
	for (int i = 0; files && i < count; i++) {
		const char* name = names[i];
		if (endsAny(name, SHEETS)) {
			int cue = ends(name, ".cue");
			int n = readSheet(dir, name, files);
			if (n <= 0 || (cue && !complete(&f, files, n))) continue;
			for (int k = 0; k < n; k++) {
				const Item* part = find(&f, files[k]);
				// a .cue never hides a sheet. An .m3u hides its discs, but not another .m3u
				if (part && !(cue ? endsAny(part->name, SHEETS) : ends(part->name, ".m3u"))) hidden[part->i] = 1;
			}
		}
		else if (endsAny(name, COMPANIONS)) {
			const char* dot = strrchr(name, '.');
			for (int k = 0; IMAGES[k]; k++) {
				char image[512];
				if (snprintf(image, sizeof(image), "%.*s%s", (int)(dot - name), name, IMAGES[k]) < (int)sizeof(image) && find(&f, image)) {
					hidden[i] = 1;
					break;
				}
			}
		}
	}
	free(files);
	freeFolder(&f);
}

int Discs_findM3u(const char* rom_path, char* out) {
	char dir[1024];
	const char* base;
	Folder f;
	if (!split(rom_path, dir, &base) || !loadFolder(&f, dir)) return 0;
	Name* files = malloc(sizeof(Name) * SHEET_FILES);
	int found = 0;
	if (files && ends(base, ".m3u")) {
		int n = readSheet(dir, base, files);
		for (int k = 0; k < n && !found; k++)
			if (find(&f, files[k])) found = snprintf(out, DISCS_PATH, "%s", rom_path) < DISCS_PATH;
	}
	else if (files) {
		for (int i = 0; i < f.count && !found; i++) { // in the order of their names
			const char* m3u = f.items[i].name;
			if (!ends(m3u, ".m3u")) continue;
			int n = readSheet(dir, m3u, files);
			if (n > 0 && named(base, files, n)) found = snprintf(out, DISCS_PATH, "%s/%s", dir, m3u) < DISCS_PATH;
		}
	}
	free(files);
	freeFolder(&f);
	return found;
}

int Discs_main(const char* path, char* out) {
	char dir[1024];
	const char* base;
	Folder f;
	if (!endsAny(path, TRACKS) || !split(path, dir, &base) || !loadFolder(&f, dir)) return 0;
	Name* files = malloc(sizeof(Name) * SHEET_FILES);
	int found = 0;
	for (int i = 0; files && i < f.count && !found; i++) {
		const char* cue = f.items[i].name;
		if (!ends(cue, ".cue")) continue;
		int n = readSheet(dir, cue, files);
		if (n > 0 && named(base, files, n) && complete(&f, files, n)) found = snprintf(out, DISCS_PATH, "%s/%s", dir, cue) < DISCS_PATH;
	}
	free(files);
	freeFolder(&f);
	return found;
}

typedef struct {
	const char* saves_dir;
	char* out;
	int size;
	int found;
	time_t newest;
} Older;
static void consider(Older* o, const char* name) {
	char path[1024];
	struct stat st;
	if (snprintf(path, sizeof(path), "%s/%s.sav", o->saves_dir, name) >= (int)sizeof(path) || (int)strlen(path) >= o->size) return;
	if (stat(path, &st) || !S_ISREG(st.st_mode) || (o->found && st.st_mtime <= o->newest)) return;
	strcpy(o->out, path);
	o->found = 1;
	o->newest = st.st_mtime;
}
static void considerSheet(Older* o, const char* dir, const char* sheet) {
	Name* files = malloc(sizeof(Name) * SHEET_FILES);
	int n = files ? readSheet(dir, sheet, files) : 0;
	for (int k = 0; k < n; k++) {
		consider(o, files[k]);
		if (ends(sheet, ".m3u") && ends(files[k], ".cue")) considerSheet(o, dir, files[k]); // a .cue names no .m3u: one level
	}
	free(files);
}

int Discs_olderSave(const char* rom_path, const char* m3u_path, const char* saves_dir, char* out, int size) {
	Older o = {saves_dir, out, size, 0, 0};
	char dir[1024];
	const char* base;
	if (ends(rom_path, ".cue") && split(rom_path, dir, &base)) considerSheet(&o, dir, base);
	if (m3u_path && ends(m3u_path, ".m3u") && split(m3u_path, dir, &base)) considerSheet(&o, dir, base);
	return o.found;
}
