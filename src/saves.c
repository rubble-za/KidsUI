// KidsUI save backup: the library, see saves.h. Everything here starts with sv_, as files.c includes it.
// The rules it keeps: a backup appears only once it is checked, older ones go only after that, a restore is either
// not started or always finished, and nothing outside Saves is ever written on the games card but its own files.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>
#include "saves.h"

#define SV_STAGE ".kidsui-restore"
#define SV_MANIFEST "KidsUI backup.txt"
#define SV_BUF 65536

const Sv_Error sv_e_nocard = { "nocard", "There is no system card." };
const Sv_Error sv_e_onecard = { "onecard", "With one card there is no second card." };
const Sv_Error sv_e_space = { "space", "The system card is too full." };
const Sv_Error sv_e_room = { "room", "The games card is too full. Nothing changed." };
const Sv_Error sv_e_busy = { "busy", "A game was saving. Try again." };
const Sv_Error sv_e_card = { "card", "The system card could not be written." };
const Sv_Error sv_e_games = { "games", "The games card could not be written." };
const Sv_Error sv_e_read = { "read", "The saved games could not be read." };
const Sv_Error sv_e_unread = { "unread", "A save could not be read and is left out." };
const Sv_Error sv_e_toobig = { "toobig", "There are too many saved games to copy." };
const Sv_Error sv_e_bad = { "bad", "Not a KidsUI backup, or it was changed." };
const Sv_Error sv_e_damaged = { "damaged", "The backup is cut off or damaged." };
const Sv_Error sv_e_newer = { "newer", "This backup is from a newer KidsUI." };
const Sv_Error sv_e_notfound = { "notfound", "The backup was not found." };
const Sv_Error sv_e_safety = { "safety", "The saves could not be copied first." };
const Sv_Error sv_e_restore = { "restore", "Some saves could not be put back." };
const Sv_Error sv_e_unfinished = { "unfinished", "A restore could not be finished." };
const Sv_Error sv_e_memory = { "memory", "Not enough memory." };

///////////////////////////////
// for the tests: die or do something at a named step

#ifdef KIDSUI_TEST
static void sv_point(const char* name) {
	static int count = 0;
	const char* crash = getenv("KIDSUI_CRASH");
	const char* at = getenv("KIDSUI_AT");
	if (crash && ++count==atoi(crash)) raise(SIGKILL);
	if (at && !strcmp(at, name) && getenv("KIDSUI_DO")) { if (system(getenv("KIDSUI_DO"))) {} }
}
#else
#define sv_point(name) ((void)0)
#endif

///////////////////////////////
// SHA-256 and CRC-32

typedef struct Sv_Sha { uint32_t h[8]; uint64_t n; unsigned char buf[64]; } Sv_Sha;
static uint32_t sv_ror(uint32_t x, int n) { return x>>n | x<<(32-n); }
static void sv_sha_block(Sv_Sha* s, const unsigned char* p) {
	static const uint32_t k[64] = {
		0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
		0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
		0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
		0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
	uint32_t w[64], v[8];
	for (int i=0; i<16; i++) w[i] = (uint32_t)p[i*4]<<24 | (uint32_t)p[i*4+1]<<16 | (uint32_t)p[i*4+2]<<8 | p[i*4+3];
	for (int i=16; i<64; i++) w[i] = w[i-16] + w[i-7] + (sv_ror(w[i-15],7)^sv_ror(w[i-15],18)^(w[i-15]>>3)) + (sv_ror(w[i-2],17)^sv_ror(w[i-2],19)^(w[i-2]>>10));
	memcpy(v, s->h, sizeof(v));
	for (int i=0; i<64; i++) {
		uint32_t t1 = v[7] + (sv_ror(v[4],6)^sv_ror(v[4],11)^sv_ror(v[4],25)) + ((v[4]&v[5])^(~v[4]&v[6])) + k[i] + w[i];
		uint32_t t2 = (sv_ror(v[0],2)^sv_ror(v[0],13)^sv_ror(v[0],22)) + ((v[0]&v[1])^(v[0]&v[2])^(v[1]&v[2]));
		memmove(v+1, v, 7*sizeof(v[0]));
		v[4] += t1;
		v[0] = t1+t2;
	}
	for (int i=0; i<8; i++) s->h[i] += v[i];
}
static void sv_sha_start(Sv_Sha* s) {
	static const uint32_t h[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
	memcpy(s->h, h, sizeof(h));
	s->n = 0;
}
static void sv_sha_add(Sv_Sha* s, const void* data, size_t n) {
	const unsigned char* p = data;
	size_t have = s->n%64;
	s->n += n;
	while (n) {
		size_t take = 64-have<n ? 64-have : n;
		memcpy(s->buf+have, p, take);
		have += take; p += take; n -= take;
		if (have==64) { sv_sha_block(s, s->buf); have = 0; }
	}
}
static void sv_sha_end(Sv_Sha* s, unsigned char* out) {
	uint64_t bits = s->n*8;
	unsigned char pad = 0x80, len[8];
	sv_sha_add(s, &pad, 1);
	pad = 0;
	while (s->n%64!=56) sv_sha_add(s, &pad, 1);
	for (int i=0; i<8; i++) len[i] = bits>>(56-i*8);
	sv_sha_add(s, len, 8);
	for (int i=0; i<32; i++) out[i] = s->h[i/4]>>(24-i%4*8);
}
static uint32_t sv_crc(uint32_t crc, const void* data, size_t n) {
	static uint32_t table[256];
	if (!table[1]) for (int i=0; i<256; i++) {
		uint32_t c = i;
		for (int j=0; j<8; j++) c = c&1 ? 0xedb88320^(c>>1) : c>>1;
		table[i] = c;
	}
	const unsigned char* p = data;
	crc = ~crc;
	while (n--) crc = table[(crc^*p++)&255]^(crc>>8);
	return ~crc;
}
static void sv_hex(const unsigned char* sum, char* out) { // 64 digits and a zero
	for (int i=0; i<32; i++) sprintf(out+i*2, "%02x", sum[i]);
}
static int sv_unhex(const char* text, unsigned char* sum) {
	for (int i=0; i<64; i++) {
		char c = text[i];
		int v = c>='0' && c<='9' ? c-'0' : c>='a' && c<='f' ? c-'a'+10 : -1;
		if (v<0) return 0;
		sum[i/2] = i%2 ? sum[i/2]|v : v<<4;
	}
	return 1;
}

///////////////////////////////
// names

// a name the card can hold and that is not hidden: valid UTF-8 without control or FAT32 characters
int sv_good_name(const char* name) {
	const unsigned char* s = (const unsigned char*)name;
	size_t n = strlen(name);
	// 255 bytes is at most 255 UTF-16 units, so this covers both limits
	if (!n || n>255 || s[0]=='.' || s[n-1]=='.' || s[n-1]==' ') return 0;
	for (size_t i=0; i<n; ) {
		uint32_t c = s[i], least = 0;
		int more = 0;
		if (c>=0x80) {
			if (c>=0xc2 && c<=0xdf) { more = 1; c &= 0x1f; least = 0x80; }
			else if (c>=0xe0 && c<=0xef) { more = 2; c &= 0x0f; least = 0x800; }
			else if (c>=0xf0 && c<=0xf4) { more = 3; c &= 0x07; least = 0x10000; }
			else return 0;
		}
		for (i++; more; more--, i++) {
			if (i>=n || (s[i]&0xc0)!=0x80) return 0;
			c = c<<6 | (s[i]&0x3f);
		}
		if (c<least || c>0x10ffff || (c>=0xd800 && c<=0xdfff)) return 0;
		if (c<32 || (c>=127 && c<160) || (c<128 && strchr("/\\:*?\"<>|", c))) return 0;
	}
	return 1;
}
// what the stick check writes: a report, not a saved game
static int sv_left_out(const char* path) {
	return !strcasecmp(path, "KidsUI stick check.txt") || !strcasecmp(path, "KidsUI stick check (stopped).txt");
}
static int sv_good_path(const char* path) {
	if (strlen(path)>SV_MAX_PATH || sv_left_out(path)) return 0;
	char part[260];
	int depth = 0;
	for (const char* at=path; ; ) {
		const char* slash = strchr(at, '/');
		size_t n = slash ? (size_t)(slash-at) : strlen(at);
		if (++depth>SV_MAX_DEPTH || n>=sizeof(part)) return 0;
		memcpy(part, at, n);
		part[n] = '\0';
		if (!sv_good_name(part)) return 0;
		if (!slash) return 1;
		at = slash+1;
	}
}
static int sv_rtc(const char* path) {
	size_t n = strlen(path);
	return n>4 && !strcasecmp(path+n-4, ".rtc");
}
// how many of these the person would call saved games
int sv_count(const Sv_List* l) {
	int n = 0;
	for (int i=0; i<l->n; i++) n += !sv_rtc(l->f[i].path);
	return n;
}
// upper and lower case are the same to the card, also for the accented letters of western languages
static void sv_fold(const char* from, char* to) {
	const unsigned char* s = (const unsigned char*)from;
	unsigned char* d = (unsigned char*)to;
	while (*s) {
		if (*s==0xc3 && s[1]>=0x80 && s[1]<=0x9e && s[1]!=0x97) { *d++ = *s++; *d++ = *s++ + 0x20; }
		else { *d++ = *s>='A' && *s<='Z' ? *s+32 : *s; s++; }
	}
	*d = '\0';
}

///////////////////////////////
// lists of files

void sv_free_list(Sv_List* l) {
	for (int i=0; i<l->n; i++) free(l->f[i].path);
	free(l->f);
	memset(l, 0, sizeof(*l));
}
static Sv_File* sv_push(Sv_List* l, const char* path) {
	if (l->n==l->cap) {
		int cap = l->cap ? l->cap*2 : 64;
		Sv_File* f = realloc(l->f, cap*sizeof(Sv_File));
		if (!f) return NULL;
		l->f = f;
		l->cap = cap;
	}
	Sv_File* f = &l->f[l->n];
	memset(f, 0, sizeof(*f));
	f->path = strdup(path);
	f->at = -1;
	if (!f->path) return NULL;
	l->n++;
	return f;
}
typedef struct Sv_Key { char* folded; int i; } Sv_Key;
static int sv_by_key(const void* a, const void* b) { return strcmp(((const Sv_Key*)a)->folded, ((const Sv_Key*)b)->folded); }
static void sv_free_keys(Sv_Key* k, int n) {
	for (int i=0; k && i<n; i++) free(k[i].folded);
	free(k);
}
static Sv_Key* sv_keys(const Sv_List* l) { // the names as the card sees them, sorted
	Sv_Key* k = calloc(l->n ? l->n : 1, sizeof(Sv_Key));
	if (!k) return NULL;
	for (int i=0; i<l->n; i++) {
		k[i].folded = malloc(strlen(l->f[i].path)+1);
		if (!k[i].folded) { sv_free_keys(k, i); return NULL; }
		sv_fold(l->f[i].path, k[i].folded);
		k[i].i = i;
	}
	qsort(k, l->n, sizeof(Sv_Key), sv_by_key);
	return k;
}
static int sv_find(const Sv_Key* k, int n, const char* folded) {
	Sv_Key want = { (char*)folded, 0 };
	const Sv_Key* found = bsearch(&want, k, n, sizeof(Sv_Key), sv_by_key);
	return found ? found->i : -1;
}

///////////////////////////////
// small file things

static int sv_open_dir(int in, const char* name) { return openat(in, name, O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC); }
static int sv_sync_dir(int fd) { return fsync(fd) && errno!=EINVAL ? -1 : 0; } // FAT can not always
static int sv_write(int fd, const void* data, size_t n) {
	const char* p = data;
	while (n) {
		ssize_t done = write(fd, p, n);
		if (done<0 && errno==EINTR) continue;
		if (done<=0) { if (!done) errno = ENOSPC; return -1; }
		p += done;
		n -= done;
	}
	return 0;
}
static int sv_read_at(int fd, void* data, size_t n, long long at) { // all of it, or -1
	char* p = data;
	while (n) {
		ssize_t got = pread(fd, p, n, at);
		if (got<0 && errno==EINTR) continue;
		if (got<=0) return -1;
		p += got; at += got; n -= got;
	}
	return 0;
}
static int sv_room(int fd, long long bytes) {
	struct statvfs v;
	return !fstatvfs(fd, &v) && (long long)v.f_bavail*(long long)v.f_frsize >= bytes+SV_SPARE;
}
static int sv_random_hex(char* out) { // 16 digits and a zero
	unsigned char b[8];
	int fd = open("/dev/urandom", O_RDONLY|O_CLOEXEC);
	int ok = fd>=0 && read(fd, b, 8)==8;
	if (fd>=0) close(fd);
	if (ok) for (int i=0; i<8; i++) sprintf(out+i*2, "%02x", b[i]);
	return ok;
}
// the SHA-256 of an open file from where it is, its size and CRC. -1 when it can not be read or is too big
static int sv_hash_fd(int fd, unsigned char* sum, long long* size, uint32_t* crc) {
	char buf[SV_BUF];
	Sv_Sha s;
	sv_sha_start(&s);
	long long n = 0;
	uint32_t c = 0;
	while (1) {
		ssize_t got = read(fd, buf, sizeof(buf));
		if (got<0 && errno==EINTR) continue;
		if (got<0) return -1;
		if (!got) break;
		n += got;
		if (n>SV_MAX_FILE) return -1;
		sv_sha_add(&s, buf, got);
		c = sv_crc(c, buf, got);
	}
	sv_sha_end(&s, sum);
	if (size) *size = n;
	if (crc) *crc = c;
	return 0;
}
int sv_sum(const char* path, char* hex) {
	unsigned char sum[32];
	int fd = open(path, O_RDONLY|O_CLOEXEC);
	if (fd<0) return -1;
	Sv_Sha s;
	char buf[SV_BUF];
	ssize_t got;
	sv_sha_start(&s);
	while ((got = read(fd, buf, sizeof(buf)))>0) sv_sha_add(&s, buf, got);
	close(fd);
	if (got<0) return -1;
	sv_sha_end(&s, sum);
	sv_hex(sum, hex);
	return 0;
}

///////////////////////////////
// where things are

int sv_lock(void) {
	const char* path = "/tmp/kidsui-saves.lock";
#ifdef KIDSUI_TEST
	if (getenv("KIDSUI_LOCK")) path = getenv("KIDSUI_LOCK");
#endif
	int fd = open(path, O_RDWR|O_CREAT|O_CLOEXEC|O_NOFOLLOW, 0600);
	while (fd>=0 && flock(fd, LOCK_EX)) {
		if (errno==EINTR) continue;
		close(fd);
		return -1;
	}
	return fd;
}
void sv_unlock(int fd) { if (fd>=0) close(fd); }

int sv_one_card(const Sv_Card* c) {
	struct stat a, b;
	return !stat(c->card, &a) && !stat(c->system, &b) && a.st_dev==b.st_dev && a.st_ino==b.st_ino;
}
// without the system card in, its folder is part of Anbernic's system, and a copy there would help nobody
static int sv_mounted(const Sv_Card* c) {
#ifdef KIDSUI_TEST
	if (!getenv("KIDSUI_MOUNTS")) { struct stat st; return !stat(c->system, &st); }
#endif
	FILE* file = fopen("/proc/self/mounts", "r");
	if (!file) return 0;
	char line[1024], at[512];
	int found = 0;
	while (!found && fgets(line, sizeof(line), file)) found = sscanf(line, "%*s %511s", at)==1 && !strcmp(at, c->system);
	fclose(file);
	return found;
}
static void sv_path(const Sv_Card* c, const char* name, char* out, size_t max) { snprintf(out, max, "%s/%s", c->card, name); }

static void sv_folders(const Sv_Card* c, const char* rest) { // mkdir -p below the card
	char path[512];
	sv_path(c, rest, path, sizeof(path));
	for (char* at = path+strlen(c->card)+1; (at = strchr(at, '/')); at++) {
		*at = '\0';
		mkdir(path, 0755);
		*at = '/';
	}
}
// a small file, replaced in one step
static int sv_put_file(const char* path, const char* text) {
	char tmp[600];
	snprintf(tmp, sizeof(tmp), "%s.new", path);
	int fd = open(tmp, O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC, 0644);
	if (fd<0) return -1;
	int bad = sv_write(fd, text, strlen(text)) || fsync(fd);
	if (close(fd) || bad || rename(tmp, path)) { unlink(tmp); return -1; }
	return 0;
}
static int sv_get_file(const char* path, char* out, size_t max) {
	int fd = open(path, O_RDONLY|O_CLOEXEC);
	out[0] = '\0';
	if (fd<0) return 0;
	ssize_t n = read(fd, out, max-1);
	close(fd);
	if (n<0) return 0;
	out[n] = '\0';
	return 1;
}

// the card's own id, made when missing or not one. make 0: only reads
static int sv_card_id(const Sv_Card* c, char* id, int make) {
	char path[512], text[40];
	sv_path(c, ".userdata/shared/kidsui-card", path, sizeof(path));
	if (sv_get_file(path, text, sizeof(text))) {
		text[strcspn(text, "\r\n")] = '\0';
		if (strlen(text)==16 && strspn(text, "0123456789abcdef")==16) { strcpy(id, text); return 1; }
	}
	id[0] = '\0';
	if (!make) return 0;
	if (!sv_random_hex(id)) return 0;
	snprintf(text, sizeof(text), "%s\n", id);
	sv_folders(c, ".userdata/shared/kidsui-card");
	return !sv_put_file(path, text);
}

void sv_log(const Sv_Card* c, const char* format, ...) {
	char path[512], line[1300], when[32];
	time_t now = time(NULL);
	struct tm t;
	localtime_r(&now, &t);
	strftime(when, sizeof(when), "%Y-%m-%d %H:%M", &t);
	int at = snprintf(line, sizeof(line), "%s ", when);
	va_list args;
	va_start(args, format);
	vsnprintf(line+at, sizeof(line)-at-1, format, args);
	va_end(args);
	strcat(line, "\n");
	sv_folders(c, ".userdata/h700/logs/saves.txt");
	sv_path(c, ".userdata/h700/logs/saves.txt", path, sizeof(path));
	struct stat st;
	if (!stat(path, &st) && st.st_size>32*1024) { // the last half stays
		static char old[16*1024+1];
		int fd = open(path, O_RDONLY|O_CLOEXEC);
		if (fd>=0) {
			ssize_t n = pread(fd, old, 16*1024, st.st_size-16*1024);
			close(fd);
			if (n>0) { old[n] = '\0'; sv_put_file(path, old); }
		}
	}
	int fd = open(path, O_WRONLY|O_CREAT|O_APPEND|O_CLOEXEC, 0644);
	if (fd<0) return;
	if (sv_write(fd, line, strlen(line))) {}
	close(fd);
}
// what the screen shows as the last failure. Written only when it changes, gone after a success
static void sv_failed(const Sv_Card* c, const Sv_Error* e) {
	char path[512], text[200], old[200];
	sv_path(c, ".userdata/shared/kidsui-saves-failed", path, sizeof(path));
	int had = sv_get_file(path, old, sizeof(old));
	if (!e) { if (had) unlink(path); return; }
	snprintf(text, sizeof(text), "%s\t%s\n", e->word, e->text);
	if (had && !strcmp(old, text)) return;
	sv_log(c, "failed: %s", e->text);
	sv_folders(c, ".userdata/shared/kidsui-saves-failed");
	sv_put_file(path, text);
}
void sv_last_failure(const Sv_Card* c, char* text, size_t max) {
	char path[512], line[200];
	sv_path(c, ".userdata/shared/kidsui-saves-failed", path, sizeof(path));
	text[0] = '\0';
	if (!sv_get_file(path, line, sizeof(line))) return;
	line[strcspn(line, "\r\n")] = '\0';
	char* tab = strchr(line, '\t');
	if (tab) snprintf(text, max, "%s", tab+1);
}

///////////////////////////////
// looking at Saves

typedef struct Sv_Scan { const Sv_Card* c; Sv_List* list; long long total; } Sv_Scan;
static int sv_tell = 0; // log what is left out: only while a backup is really made, or every look would write to the card

static const Sv_Error* sv_scan_dir(Sv_Scan* s, int fd, const char* prefix, int depth) {
	int copy = fcntl(fd, F_DUPFD_CLOEXEC, 0);
	DIR* dir = copy<0 ? NULL : fdopendir(copy);
	if (!dir) { if (copy>=0) close(copy); return &sv_e_read; }
	const Sv_Error* error = NULL;
	struct dirent* e;
	rewinddir(dir);
	while (!error) {
		errno = 0;
		if (!(e = readdir(dir))) { if (errno) error = &sv_e_read; break; }
		if (!sv_good_name(e->d_name)) continue;
		char path[SV_MAX_PATH+300];
		snprintf(path, sizeof(path), "%s%s", prefix, e->d_name);
		struct stat st;
		if (fstatat(fd, e->d_name, &st, AT_SYMLINK_NOFOLLOW)) { error = &sv_e_read; break; }
		if (!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode)) continue; // links and special files
		if (strlen(path)>SV_MAX_PATH || depth+1>SV_MAX_DEPTH) { if (sv_tell) sv_log(s->c, "left out, too deep or too long a name: %s", path); continue; }
		if (S_ISDIR(st.st_mode)) {
			int sub = sv_open_dir(fd, e->d_name);
			if (sub<0) { error = &sv_e_read; break; }
			strcat(path, "/");
			error = sv_scan_dir(s, sub, path, depth+1);
			close(sub);
			continue;
		}
		if (sv_left_out(path)) continue;
		if (st.st_size>SV_MAX_FILE) { if (sv_tell) sv_log(s->c, "left out, over 64 MB: %s", path); continue; }
		if (s->list->n>=SV_MAX_FILES) { error = &sv_e_toobig; break; }
		Sv_File* f = sv_push(s->list, path);
		if (!f) { error = &sv_e_memory; break; }
		f->mtime = st.st_mtime>0 ? st.st_mtime : 0;
		int file = openat(fd, e->d_name, O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC);
		if (file<0 || sv_hash_fd(file, f->sum, &f->size, &f->crc)) { f->unread = 1; f->size = 0; }
#ifdef KIDSUI_TEST
		if (getenv("KIDSUI_UNREAD") && strstr(path, getenv("KIDSUI_UNREAD"))) { f->unread = 1; f->size = 0; }
#endif
		if (file>=0) close(file);
		s->total += f->size;
		if (s->total>SV_MAX_TOTAL) error = &sv_e_toobig;
	}
	closedir(dir);
	return error;
}
static int sv_by_path(const void* a, const void* b) { return strcmp(((const Sv_File*)a)->path, ((const Sv_File*)b)->path); }

// every file below Saves, with its sum. No Saves folder: no files
const Sv_Error* sv_scan(const Sv_Card* c, Sv_List* list) {
	memset(list, 0, sizeof(*list));
	char path[512];
	sv_path(c, "Saves", path, sizeof(path));
	int fd = open(path, O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
	if (fd<0) {
		struct stat st;
		if (errno==ENOENT && !stat(c->card, &st)) return NULL;
		return &sv_e_read;
	}
	Sv_Scan s = { c, list, 0 };
	const Sv_Error* error = sv_scan_dir(&s, fd, "", 0);
	close(fd);
	if (error) { sv_free_list(list); return error; }
	if (list->n) qsort(list->f, list->n, sizeof(Sv_File), sv_by_path);
	return NULL;
}

///////////////////////////////
// the zip

static void sv_le16(unsigned char* p, uint32_t v) { p[0] = v; p[1] = v>>8; }
static void sv_le32(unsigned char* p, uint32_t v) { sv_le16(p, v); sv_le16(p+2, v>>16); }
static void sv_dos(long long when, uint32_t* date, uint32_t* clock) {
	time_t t = when;
	struct tm m;
	if (!gmtime_r(&t, &m) || m.tm_year<80) { *date = 1<<5|1; *clock = 0; return; } // 1 January 1980
	if (m.tm_year>207) { *date = 127<<9|12<<5|31; *clock = 0; return; }
	*date = (uint32_t)(m.tm_year-80)<<9 | (m.tm_mon+1)<<5 | m.tm_mday;
	*clock = m.tm_hour<<11 | m.tm_min<<5 | m.tm_sec/2;
}
// header of one entry. Returns its length. at>=0 makes the one of the central directory
static int sv_header(unsigned char* h, const char* name, long long size, uint32_t crc, long long when, long long at) {
	uint32_t date, clock;
	sv_dos(when, &date, &clock);
	int n = strlen(name), extra = at>=0 ? 2 : 0;
	memset(h, 0, 46);
	sv_le32(h, at>=0 ? 0x02014b50 : 0x04034b50);
	if (at>=0) sv_le16(h+4, 20);
	sv_le16(h+4+extra, 20);
	sv_le16(h+6+extra, 0x0800); // names are UTF-8
	sv_le16(h+10+extra, clock);
	sv_le16(h+12+extra, date);
	sv_le32(h+14+extra, crc);
	sv_le32(h+18+extra, size);
	sv_le32(h+22+extra, size);
	sv_le16(h+26+extra, n);
	if (at>=0) sv_le32(h+42, at);
	int len = at>=0 ? 46 : 30;
	memcpy(h+len, name, n);
	return len+n;
}
static void sv_end(unsigned char* h, int entries, long long size, long long at) {
	memset(h, 0, 22);
	sv_le32(h, 0x06054b50);
	sv_le16(h+8, entries);
	sv_le16(h+10, entries);
	sv_le32(h+12, size);
	sv_le32(h+16, at);
}
#define SV_NAME_MAX (SV_MAX_PATH+8)

static char* sv_manifest(const Sv_Card* c, const Sv_List* l, long long made, const char* card, long long number, const char* why, long long* size) {
	char model[64], when[32];
	snprintf(model, sizeof(model), "%s", c->model && c->model[0] ? c->model : "unknown");
	for (char* p=model; *p; p++) if ((unsigned char)*p<32) *p = ' ';
	time_t t = made;
	struct tm m;
	localtime_r(&t, &m);
	strftime(when, 20, "%Y-%m-%d %H:%M", &m);
	size_t cap = 512;
	for (int i=0; i<l->n; i++) cap += strlen(l->f[i].path)+128;
	if (cap>SV_MAX_MANIFEST+4096) return NULL;
	char* text = malloc(cap);
	if (!text) return NULL;
	size_t n = snprintf(text, cap, "KidsUI saves 1\nmade %lld %s\nmodel %s\nversion %.31s\ncard %s\nnumber %lld\nwhy %s\nsaves %d\n",
		made, when, model, c->version ? c->version : "dev", card, number, why, l->n);
	for (int i=0; i<l->n; i++) {
		char hex[65];
		sv_hex(l->f[i].sum, hex);
		n += snprintf(text+n, cap-n, "%s %lld %lld %s\n", hex, l->f[i].size, l->f[i].mtime, l->f[i].path);
	}
	n += snprintf(text+n, cap-n, "end\n");
	if (n>SV_MAX_MANIFEST) { free(text); return NULL; }
	*size = n;
	return text;
}
// how long the zip with this manifest is
static long long sv_zip_size(const Sv_List* l, long long manifest) {
	long long size = 30+strlen(SV_MANIFEST)+manifest + 46+strlen(SV_MANIFEST) + 22;
	for (int i=0; i<l->n; i++) size += 30+46+2*(6+strlen(l->f[i].path)) + l->f[i].size;
	return size;
}

// opens a file below Saves, one folder at a time
static int sv_open_save(int saves, const char* path) {
	char text[SV_MAX_PATH+1];
	snprintf(text, sizeof(text), "%s", path);
	int fd = fcntl(saves, F_DUPFD_CLOEXEC, 0);
	char* at = text;
	for (char* slash; fd>=0 && (slash = strchr(at, '/')); at = slash+1) {
		*slash = '\0';
		int next = sv_open_dir(fd, at);
		close(fd);
		fd = next;
	}
	if (fd<0) return -1;
	int file = openat(fd, at, O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC);
	close(fd);
	return file;
}
// copies one file's data and checks it is what the list says. Returns 0, -1 it differs or can not be read, -2 not written
static int sv_copy(int from, long long at, int to, const Sv_File* f) {
	char buf[SV_BUF];
	Sv_Sha s;
	sv_sha_start(&s);
	unsigned char sum[32];
	long long left = f->size;
	while (left>0) {
		size_t n = left<(long long)sizeof(buf) ? (size_t)left : sizeof(buf);
		if (sv_read_at(from, buf, n, at)) return -1;
		sv_sha_add(&s, buf, n);
		sv_point("write");
		if (sv_write(to, buf, n)) return -2;
		at += n;
		left -= n;
	}
	sv_sha_end(&s, sum);
	return memcmp(sum, f->sum, 32) ? -1 : 0;
}
// writes the whole zip. old: the backup the entries with at>=0 come from
static const Sv_Error* sv_write_zip(const Sv_Card* c, int out, const Sv_List* l, const char* manifest, long long size, long long made, int old) {
	unsigned char h[46+SV_NAME_MAX];
	long long at = 0;
	long long* offsets = malloc((l->n+1)*sizeof(long long));
	if (!offsets) return &sv_e_memory;
	char path[512];
	sv_path(c, "Saves", path, sizeof(path));
	int saves = open(path, O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
	const Sv_Error* error = NULL;
	uint32_t crc = sv_crc(0, manifest, size);
	int n = sv_header(h, SV_MANIFEST, size, crc, made, -1);
	offsets[0] = 0;
	if (sv_write(out, h, n) || sv_write(out, manifest, size)) error = &sv_e_card;
	at = n+size;
	for (int i=0; i<l->n && !error; i++) {
		Sv_File* f = &l->f[i];
		char name[SV_NAME_MAX];
		snprintf(name, sizeof(name), "Saves/%s", f->path);
		offsets[i+1] = at;
		n = sv_header(h, name, f->size, f->crc, f->mtime, -1);
		if (sv_write(out, h, n)) { error = &sv_e_card; break; }
		sv_point("entry");
		int from = f->at>=0 ? old : saves<0 ? -1 : sv_open_save(saves, f->path);
		int copied = from<0 ? -1 : sv_copy(from, f->at>=0 ? f->at : 0, out, f);
		if (f->at<0 && from>=0) close(from);
		if (copied) error = copied==-2 ? &sv_e_card : &sv_e_busy;
		at += n+f->size;
	}
	long long central = at;
	for (int i=0; i<=l->n && !error; i++) {
		char name[SV_NAME_MAX];
		if (i) snprintf(name, sizeof(name), "Saves/%s", l->f[i-1].path);
		else strcpy(name, SV_MANIFEST);
		n = i ? sv_header(h, name, l->f[i-1].size, l->f[i-1].crc, l->f[i-1].mtime, offsets[i]) : sv_header(h, name, size, crc, made, 0);
		if (sv_write(out, h, n)) error = &sv_e_card;
		at += n;
		sv_point("central");
	}
	if (!error) {
		sv_end(h, l->n+1, at-central, central);
		if (sv_write(out, h, 22)) error = &sv_e_card;
	}
	if (saves>=0) close(saves);
	free(offsets);
	return error;
}

///////////////////////////////
// reading a backup

void sv_free_backup(Sv_Backup* b) {
	sv_free_list(&b->files);
	memset(b, 0, sizeof(*b));
}
static int sv_number(const char** at, long long* out) { // digits only, then a space or the end
	const char* p = *at;
	long long v = 0;
	if (*p<'0' || *p>'9') return 0;
	for (; *p>='0' && *p<='9'; p++) {
		if (v>(1LL<<50)) return 0;
		v = v*10 + (*p-'0');
	}
	if (*p && *p!=' ') return 0;
	*out = v;
	*at = *p ? p+1 : p;
	return 1;
}
// the manifest, which is cut up on the way
static const Sv_Error* sv_parse(char* text, Sv_Backup* b) {
	char* at = text;
	char* line;
	#define SV_LINE() (line = at, at = strchr(at, '\n'), at ? (*at++ = '\0', 1) : 0)
	if (!SV_LINE() || strncmp(line, "KidsUI saves ", 13)) return &sv_e_bad;
	if (strcmp(line, "KidsUI saves 1")) return &sv_e_newer;
	long long count = -1;
	int seen = 0;
	while (count<0) {
		if (!SV_LINE()) return &sv_e_bad;
		char* value = strchr(line, ' ');
		if (!value) return &sv_e_bad;
		*value++ = '\0';
		const char* p = value;
		int bit = 0;
		if (!strcmp(line, "made")) {
			bit = 1;
			if (!sv_number(&p, &b->made) || strlen(p)!=16 || strspn(p, "0123456789-: ")!=16) return &sv_e_bad;
			strcpy(b->when, p);
		}
		else if (!strcmp(line, "model")) { bit = 2; snprintf(b->model, sizeof(b->model), "%s", value); }
		else if (!strcmp(line, "version")) { bit = 4; snprintf(b->version, sizeof(b->version), "%s", value); }
		else if (!strcmp(line, "card")) {
			bit = 8;
			if (strlen(value)!=16 || strspn(value, "0123456789abcdef")!=16) return &sv_e_bad;
			strcpy(b->card, value);
		}
		else if (!strcmp(line, "number")) { bit = 16; if (!sv_number(&p, &b->number) || *p) return &sv_e_bad; }
		else if (!strcmp(line, "why")) {
			bit = 32;
			static const char* whys[] = { "game", "sleep", "off", "start", "hand", "restore", "computer" };
			int known = 0;
			for (int i=0; i<7; i++) known |= !strcmp(value, whys[i]);
			if (!known) return &sv_e_bad;
			strcpy(b->why, value);
		}
		else if (!strcmp(line, "saves")) { if (!sv_number(&p, &count) || *p || count>SV_MAX_FILES) return &sv_e_bad; }
		if (seen&bit) return &sv_e_bad;
		seen |= bit;
	}
	if (seen!=63) return &sv_e_bad;
	long long total = 0;
	for (int i=0; i<count; i++) {
		if (!SV_LINE() || strlen(line)<66 || line[64]!=' ') return &sv_e_bad;
		unsigned char sum[32];
		long long size, mtime;
		const char* p = line+65;
		if (!sv_unhex(line, sum) || !sv_number(&p, &size) || !sv_number(&p, &mtime) || size>SV_MAX_FILE || !sv_good_path(p)) return &sv_e_bad;
		total += size;
		if (total>SV_MAX_TOTAL) return &sv_e_bad;
		Sv_File* f = sv_push(&b->files, p);
		if (!f) return &sv_e_memory;
		memcpy(f->sum, sum, 32);
		f->size = size;
		f->mtime = mtime;
	}
	if (!SV_LINE() || strcmp(line, "end") || *at) return &sv_e_bad;
	#undef SV_LINE
	// no name twice, upper and lower case being the same, and none that is also a folder of another
	Sv_Key* k = sv_keys(&b->files);
	if (!k) return &sv_e_memory;
	const Sv_Error* error = NULL;
	for (int i=0; i<b->files.n && !error; i++) {
		if (i && !strcmp(k[i].folded, k[i-1].folded)) error = &sv_e_bad;
		char folder[SV_MAX_PATH+1];
		for (const char* slash = k[i].folded; !error && (slash = strchr(slash, '/')); slash++) {
			snprintf(folder, sizeof(folder), "%.*s", (int)(slash-k[i].folded), k[i].folded);
			if (sv_find(k, b->files.n, folder)>=0) error = &sv_e_bad;
		}
	}
	sv_free_keys(k, b->files.n);
	return error;
}
// one header as it must be, at this place
static const Sv_Error* sv_expect(int fd, long long at, const unsigned char* want, int n) {
	unsigned char got[46+SV_NAME_MAX];
	if (sv_read_at(fd, got, n, at)) return &sv_e_damaged;
	return memcmp(got, want, n) ? &sv_e_damaged : NULL;
}
// full 0: the manifest and the length only. Otherwise every byte of the file is looked at
const Sv_Error* sv_read(int fd, Sv_Backup* b, int full) {
	memset(b, 0, sizeof(*b));
	struct stat st;
	if (fstat(fd, &st) || !S_ISREG(st.st_mode)) return &sv_e_bad;
	unsigned char h[46+SV_NAME_MAX], head[30+sizeof(SV_MANIFEST)-1];
	if (st.st_size<(long long)sizeof(head) || st.st_size>SV_MAX_ZIP || sv_read_at(fd, head, sizeof(head), 0)) return st.st_size>SV_MAX_ZIP ? &sv_e_bad : &sv_e_damaged;
	if (memcmp(head, "PK\3\4", 4) || memcmp(head+30, SV_MANIFEST, sizeof(SV_MANIFEST)-1)) return &sv_e_bad;
	long long size = head[22] | head[23]<<8 | head[24]<<16 | (long long)head[25]<<24;
	if (size>SV_MAX_MANIFEST) return &sv_e_bad;
	if ((long long)sizeof(head)+size>st.st_size) return &sv_e_damaged;
	char* text = malloc(size+1);
	char* parsed = malloc(size+1);
	const Sv_Error* error = !text || !parsed ? &sv_e_memory : sv_read_at(fd, text, size, sizeof(head)) ? &sv_e_damaged : NULL;
	uint32_t crc = 0;
	if (!error) {
		text[size] = '\0';
		memcpy(parsed, text, size+1);
		error = memchr(text, 0, size) ? &sv_e_bad : sv_parse(parsed, b);
		crc = sv_crc(0, text, size);
	}
	free(text);
	free(parsed);
	if (!error && sv_zip_size(&b->files, size)!=st.st_size) error = &sv_e_damaged;
	long long at = sizeof(head)+size;
	if (!error) {
		int n = sv_header(h, SV_MANIFEST, size, crc, b->made, -1);
		error = sv_expect(fd, 0, h, n);
	}
	for (int i=0; i<b->files.n && !error; i++) {
		Sv_File* f = &b->files.f[i];
		char name[SV_NAME_MAX];
		snprintf(name, sizeof(name), "Saves/%s", f->path);
		long long start = at;
		at += 30+strlen(name);
		f->at = at;
		if (full) {
			char buf[SV_BUF];
			Sv_Sha s;
			sv_sha_start(&s);
			unsigned char sum[32];
			for (long long done=0; done<f->size && !error; ) {
				size_t n = f->size-done<(long long)sizeof(buf) ? (size_t)(f->size-done) : sizeof(buf);
				if (sv_read_at(fd, buf, n, at+done)) error = &sv_e_damaged;
				else { sv_sha_add(&s, buf, n); f->crc = sv_crc(f->crc, buf, n); done += n; }
			}
			sv_sha_end(&s, sum);
			if (!error && memcmp(sum, f->sum, 32)) error = &sv_e_damaged;
			if (!error) {
				int n = sv_header(h, name, f->size, f->crc, f->mtime, -1);
				error = sv_expect(fd, start, h, n);
			}
		}
		at += f->size;
	}
	if (full && !error) {
		long long central = at, offset = 0;
		for (int i=0; i<=b->files.n && !error; i++) {
			Sv_File* f = i ? &b->files.f[i-1] : NULL;
			char name[SV_NAME_MAX];
			if (f) snprintf(name, sizeof(name), "Saves/%s", f->path);
			else strcpy(name, SV_MANIFEST);
			int n = f ? sv_header(h, name, f->size, f->crc, f->mtime, offset) : sv_header(h, name, size, crc, b->made, 0);
			error = sv_expect(fd, at, h, n);
			at += n;
			offset = f ? f->at+f->size : (long long)sizeof(head)+size;
		}
		if (!error) {
			sv_end(h, b->files.n+1, at-central, central);
			error = sv_expect(fd, at, h, 22);
		}
	}
	if (error) sv_free_backup(b);
	return error;
}

///////////////////////////////
// the folder of backups on the system card

// saves-000042.zip, saves-000042-before-restore.zip, and the same ending in .part. Returns the number, or -1
static long long sv_parse_name(const char* name, int* before, int* part) {
	if (strncmp(name, "saves-", 6)) return -1;
	const char* p = name+6;
	int digits = strspn(p, "0123456789");
	if (digits<6 || digits>15) return -1;
	long long number = atoll(p);
	p += digits;
	*before = !strncmp(p, "-before-restore", 15);
	if (*before) p += 15;
	*part = !strcmp(p, ".part");
	return *part || !strcmp(p, ".zip") ? number : -1;
}
static int sv_id_name(const char* name) { return strlen(name)==16 && strspn(name, "0123456789abcdef")==16; }
// KidsUI backup/<id> on the system card
static int sv_open_folder(const Sv_Card* c, const char* id, int make) {
	int root = open(c->system, O_RDONLY|O_DIRECTORY|O_CLOEXEC);
	if (root<0) return -1;
	if (make && !mkdirat(root, SV_FOLDER, 0755)) sv_sync_dir(root);
	int all = sv_open_dir(root, SV_FOLDER);
	close(root);
	if (all<0) return -1;
	if (make && !mkdirat(all, id, 0755)) sv_sync_dir(all);
	int fd = sv_open_dir(all, id);
	close(all);
	return fd;
}
typedef struct Sv_Name { long long number; int before, part; char name[48]; } Sv_Name;
static int sv_newest_first(const void* a, const void* b) {
	long long x = ((const Sv_Name*)a)->number, y = ((const Sv_Name*)b)->number;
	return x<y ? 1 : x>y ? -1 : 0;
}
// our files in a folder, highest number first
static Sv_Name* sv_names(int fd, int* count) {
	*count = 0;
	int copy = fcntl(fd, F_DUPFD_CLOEXEC, 0);
	DIR* dir = copy<0 ? NULL : fdopendir(copy);
	if (!dir) { if (copy>=0) close(copy); return NULL; }
	rewinddir(dir);
	Sv_Name* list = NULL;
	int cap = 0, n = 0;
	struct dirent* e;
	while ((e = readdir(dir)) && n<10000) {
		int before, part;
		long long number = sv_parse_name(e->d_name, &before, &part);
		if (number<0 || strlen(e->d_name)>=sizeof(list->name)) continue;
		if (n==cap) {
			cap = cap ? cap*2 : 32;
			Sv_Name* more = realloc(list, cap*sizeof(Sv_Name));
			if (!more) break;
			list = more;
		}
		list[n] = (Sv_Name){ number, before, part, "" };
		strcpy(list[n++].name, e->d_name);
	}
	closedir(dir);
	if (n) qsort(list, n, sizeof(Sv_Name), sv_newest_first);
	*count = n;
	return list;
}
static int sv_open_file(int in, const char* name) {
	int fd = openat(in, name, O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC);
	struct stat st;
	if (fd>=0 && (fstat(fd, &st) || !S_ISREG(st.st_mode))) { close(fd); errno = EINVAL; return -1; }
	return fd;
}
// the newest backup of this card that passes the full check. Returns its descriptor, -1 without one
int sv_newest(const Sv_Card* c, Sv_Backup* b) {
	memset(b, 0, sizeof(*b));
	char id[17];
	if (!sv_card_id(c, id, 0) || !sv_mounted(c)) return -1;
	int folder = sv_open_folder(c, id, 0);
	if (folder<0) return -1;
	int n, found = -1;
	Sv_Name* names = sv_names(folder, &n);
	for (int i=0; i<n && found<0; i++) {
		if (names[i].part) continue;
		int fd = sv_open_file(folder, names[i].name);
		if (fd<0) continue;
		if (!sv_read(fd, b, 1)) found = fd;
		else close(fd);
	}
	free(names);
	close(folder);
	return found;
}
// <id>/<name>, nothing else
int sv_open_backup(const Sv_Card* c, const char* name) {
	if (strlen(name)<18 || strlen(name)>=17+48 || name[16]!='/') return -1;
	char id[17];
	memcpy(id, name, 16);
	id[16] = '\0';
	int before, part;
	if (!sv_id_name(id) || strchr(name+17, '/') || sv_parse_name(name+17, &before, &part)<0 || part || !sv_mounted(c)) return -1;
	int folder = sv_open_folder(c, id, 0);
	if (folder<0) return -1;
	int fd = sv_open_file(folder, name+17);
	close(folder);
	return fd;
}
static int sv_list_order(const void* a, const void* b) {
	const Sv_Found *x = a, *y = b;
	if (x->mine!=y->mine) return y->mine-x->mine;
	if (x->made!=y->made) return x->made<y->made ? 1 : -1;
	return x->number<y->number ? 1 : x->number>y->number ? -1 : 0;
}
// every backup on the system card whose manifest can be read, this card's first, newest first
const Sv_Error* sv_list(const Sv_Card* c, Sv_Found** out, int* count) {
	*out = NULL;
	*count = 0;
	if (!sv_mounted(c)) return &sv_e_nocard;
	int root = open(c->system, O_RDONLY|O_DIRECTORY|O_CLOEXEC);
	int all = root<0 ? -1 : sv_open_dir(root, SV_FOLDER);
	if (root>=0) close(root);
	if (all<0) return NULL;
	char mine[17];
	sv_card_id(c, mine, 0);
	DIR* dir = fdopendir(all);
	if (!dir) { close(all); return &sv_e_read; }
	struct dirent* e;
	int cap = 0;
	while ((e = readdir(dir)) && *count<500) {
		if (!sv_id_name(e->d_name)) continue;
		int folder = sv_open_dir(dirfd(dir), e->d_name);
		if (folder<0) continue;
		int n;
		Sv_Name* names = sv_names(folder, &n);
		for (int i=0; i<n && *count<500; i++) {
			if (names[i].part) continue;
			int fd = sv_open_file(folder, names[i].name);
			if (fd<0) continue;
			Sv_Backup b;
			if (!sv_read(fd, &b, 0)) {
				if (*count==cap) {
					cap = cap ? cap*2 : 16;
					Sv_Found* more = realloc(*out, cap*sizeof(Sv_Found));
					if (!more) { sv_free_backup(&b); close(fd); break; }
					*out = more;
				}
				Sv_Found* f = &(*out)[(*count)++];
				memset(f, 0, sizeof(*f));
				strcpy(f->id, e->d_name);
				strcpy(f->name, names[i].name);
				strcpy(f->when, b.when);
				strcpy(f->why, b.why);
				f->made = b.made;
				f->number = names[i].number;
				f->count = sv_count(&b.files);
				f->mine = !strcmp(f->id, mine);
				sv_free_backup(&b);
			}
			close(fd);
		}
		free(names);
		close(folder);
	}
	closedir(dir);
	if (*count) qsort(*out, *count, sizeof(Sv_Found), sv_list_order);
	return NULL;
}

///////////////////////////////
// making a backup

// the same saves with the same contents? Times say nothing: games write an unchanged save at every quit
static int sv_same_saves(const Sv_List* now, const Sv_List* last) {
	if (sv_count(now)!=sv_count(last)) return 0;
	Sv_Key* k = sv_keys(last);
	int same = k!=NULL;
	for (int i=0; same && i<now->n; i++) {
		if (sv_rtc(now->f[i].path)) continue;
		char folded[SV_MAX_PATH+1];
		sv_fold(now->f[i].path, folded);
		int j = sv_find(k, last->n, folded);
		same = j>=0 && !strcmp(now->f[i].path, last->f[j].path) && !memcmp(now->f[i].sum, last->f[j].sum, 32);
	}
	sv_free_keys(k, last->n);
	return same;
}
// what a backup made now would hold: Saves, with a save that is now empty or unreadable taken from the last backup,
// so that one damaged by a power cut never pushes out the good one
static const Sv_Error* sv_wanted(const Sv_Card* c, const Sv_Backup* last, Sv_List* list, int* unread) {
	*unread = 0;
	const Sv_Error* error = sv_scan(c, list);
	if (error) return error;
	Sv_Key* k = sv_keys(&last->files);
	Sv_Key* own = sv_keys(list);
	if (!k || !own) { sv_free_keys(k, last->files.n); sv_free_keys(own, list->n); sv_free_list(list); return &sv_e_memory; }
	// two names that only differ in case can not be on a FAT card, and would make the backup unusable
	for (int i=1; i<list->n; i++) if (!strcmp(own[i].folded, own[i-1].folded)) {
		if (sv_tell) sv_log(c, "left out, the same name twice: %s", list->f[own[i].i].path);
		free(list->f[own[i].i].path);
		list->f[own[i].i].path = NULL;
	}
	sv_free_keys(own, list->n);
	int kept = 0;
	for (int i=0; i<list->n; i++) {
		Sv_File* f = &list->f[i];
		if (!f->path) continue;
		if (f->unread || !f->size) {
			char folded[SV_MAX_PATH+1];
			sv_fold(f->path, folded);
			int j = sv_find(k, last->files.n, folded);
			if (j>=0 && last->files.f[j].size>0) {
				const Sv_File* old = &last->files.f[j];
				f->size = old->size;
				f->mtime = old->mtime;
				f->at = old->at;
				f->crc = old->crc;
				memcpy(f->sum, old->sum, 32);
				f->unread = 0;
			}
			else if (f->unread) {
				*unread = 1;
				free(f->path);
				continue;
			}
		}
		list->f[kept++] = *f;
	}
	list->n = kept;
	sv_free_keys(k, last->files.n);
	return NULL;
}
static int sv_same_files(const Sv_List* a, const Sv_List* b) { // every one, as read again after writing
	if (a->n!=b->n) return 0;
	for (int i=0; i<a->n; i++)
		if (strcmp(a->f[i].path, b->f[i].path) || a->f[i].size!=b->f[i].size || memcmp(a->f[i].sum, b->f[i].sum, 32)) return 0;
	return 1;
}
// after a success only: the newest 5 stay, the newest 3 of the others whose number divides by 10, and the newest
// safety copy. keep: a backup that is being restored right now
static void sv_remove_old(int folder, const struct stat* keep) {
	int n, all = 0, tens = 0, before = 0, removed = 0;
	Sv_Name* names = sv_names(folder, &n);
	for (int i=0; i<n; i++) {
		if (names[i].part) continue;
		int fd = sv_open_file(folder, names[i].name);
		if (fd<0) continue;
		Sv_Backup b;
		struct stat st;
		int known = !fstat(fd, &st) && !sv_read(fd, &b, 0); // what can not be read is not counted and not removed
		close(fd);
		if (!known) continue;
		sv_free_backup(&b);
		int stays = all<5;
		all++;
		if (!stays && names[i].number%10==0 && tens<3) { stays = 1; tens++; }
		if (names[i].before && !before++) stays = 1;
		if (keep && st.st_dev==keep->st_dev && st.st_ino==keep->st_ino) stays = 1;
		if (!stays) {
			sv_point("remove");
			removed |= !unlinkat(folder, names[i].name, 0);
		}
	}
	free(names);
	if (removed) sv_sync_dir(folder);
}
// writes one into this card's folder. safety: the copy before a restore, made even when nothing changed
static const Sv_Error* sv_make(const Sv_Card* c, const char* why, int safety, const struct stat* keep, char* made_name, int* count, int* partial) {
	made_name[0] = '\0';
	*count = 0;
	*partial = 0;
	if (!sv_mounted(c)) return &sv_e_nocard;
	for (int turn=0; turn<3; turn++) {
		Sv_Backup last;
		Sv_List now = {0}, again = {0};
		int old = sv_newest(c, &last);
		const Sv_Error* error = sv_wanted(c, &last, &now, partial);
		char id[17], part[64] = "", name[48];
		int folder = -1, out = -1, n = 0;
		Sv_Name* names = NULL;
		char* manifest = NULL;
		if (error || !now.n || (!safety && old>=0 && sv_same_saves(&now, &last.files))) goto done;
		if (!sv_card_id(c, id, 1)) { error = &sv_e_games; goto done; }
		folder = sv_open_folder(c, id, 1);
		if (folder<0) { error = &sv_e_card; goto done; }
		names = sv_names(folder, &n);
		long long number = n ? names[0].number+1 : 1, size = 0, made = time(NULL);
		int removed = 0;
		for (int i=0; i<n; i++) if (names[i].part) removed |= !unlinkat(folder, names[i].name, 0); // left by a power cut
		if (removed) sv_sync_dir(folder);
		manifest = sv_manifest(c, &now, made, id, number, why, &size);
		if (!manifest) { error = &sv_e_toobig; goto done; }
		if (!sv_room(folder, sv_zip_size(&now, size))) { error = &sv_e_space; goto done; }
		snprintf(name, sizeof(name), "saves-%06lld%s.zip", number, safety ? "-before-restore" : "");
		snprintf(part, sizeof(part), "saves-%06lld%s.part", number, safety ? "-before-restore" : "");
		sv_point("create");
		out = openat(folder, part, O_RDWR|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC, 0644);
		if (out<0) { error = errno==ENOSPC ? &sv_e_space : &sv_e_card; goto done; }
		error = sv_write_zip(c, out, &now, manifest, size, made, old);
		if (!error) {
			sv_point("written");
			if (fsync(out)) error = errno==ENOSPC ? &sv_e_space : &sv_e_card;
		}
		if (!error) {
			posix_fadvise(out, 0, 0, POSIX_FADV_DONTNEED); // read from the card, not from memory
			Sv_Backup check;
			if (sv_read(out, &check, 1)) error = &sv_e_card;
			else {
				if (!sv_same_files(&check.files, &now)) error = &sv_e_card;
				sv_free_backup(&check);
			}
		}
		if (!error) { // a game may have saved meanwhile
			int unread;
			sv_point("verify");
			sv_tell = 1;
			error = sv_wanted(c, &last, &again, &unread);
			sv_tell = 0;
			if (!error && !sv_same_files(&now, &again)) error = &sv_e_busy;
		}
		if (!error) {
			sv_point("rename");
			if (renameat(folder, part, folder, name) || sv_sync_dir(folder)) error = &sv_e_card;
		}
		if (!error) {
			sv_point("renamed");
			part[0] = '\0';
			snprintf(made_name, 48, "%s", name);
			*count = sv_count(&now);
			sv_log(c, "%s: %d saved games copied to %s/%s", why, *count, id, name);
			sv_remove_old(folder, keep);
		}
done:
		if (out>=0) close(out);
		if (part[0] && folder>=0) unlinkat(folder, part, 0);
		if (folder>=0) close(folder);
		if (old>=0) close(old);
		free(manifest);
		free(names);
		sv_free_backup(&last);
		sv_free_list(&now);
		sv_free_list(&again);
		if (error!=&sv_e_busy) return error;
	}
	return &sv_e_busy;
}
// would a backup made now hold other saves than last? 1 no, 0 yes, -1 the card could not be read
int sv_up_to_date(const Sv_Card* c, const Sv_Backup* last) {
	Sv_List now;
	int unread;
	if (sv_wanted(c, last, &now, &unread)) return -1;
	int same = !now.n || (last->number && sv_same_saves(&now, &last->files));
	sv_free_list(&now);
	return same;
}
// one of the automatic ones, or BACK UP NOW. name is left empty when there was nothing to do
const Sv_Error* sv_backup(const Sv_Card* c, const char* why, char* name, int* count) {
	name[0] = '\0';
	*count = 0;
	if (sv_one_card(c)) return !strcmp(why, "hand") ? &sv_e_onecard : NULL;
	int partial;
	const Sv_Error* error = sv_make(c, why, 0, NULL, name, count, &partial);
	sv_failed(c, error ? error : partial ? &sv_e_unread : NULL);
	return error;
}
// for File transfer: the whole backup into an open, empty file. count 0 and nothing written when there are no saves
const Sv_Error* sv_download(const Sv_Card* c, int out, int* count) {
	*count = 0;
	Sv_Backup last;
	Sv_List now;
	int old = sv_newest(c, &last), unread;
	const Sv_Error* error = sv_wanted(c, &last, &now, &unread);
	if (!error && now.n) {
		char id[17];
		long long size = 0, made = time(NULL);
		char* manifest = NULL;
		if (!sv_card_id(c, id, 1)) error = &sv_e_games;
		else if (!(manifest = sv_manifest(c, &now, made, id, 0, "computer", &size))) error = &sv_e_toobig;
		else if (!sv_room(out, sv_zip_size(&now, size))) error = &sv_e_room;
		else error = sv_write_zip(c, out, &now, manifest, size, made, old);
		if (error==&sv_e_card) error = &sv_e_games;
		if (!error) *count = sv_count(&now);
		free(manifest);
	}
	if (old>=0) close(old);
	sv_free_backup(&last);
	sv_free_list(&now);
	return error;
}

///////////////////////////////
// comparing a backup with the card

// the folder that holds the last name of a path below Saves. make: create what is missing.
// Returns a descriptor, or -errno: ENOTDIR and ELOOP mean something else is where a folder should be
static int sv_parent(int saves, char* path, int make, char** name) {
	int fd = fcntl(saves, F_DUPFD_CLOEXEC, 0);
	char* at = path;
	if (fd<0) return -errno;
	for (char* slash; (slash = strchr(at, '/')); at = slash+1) {
		*slash = '\0';
		int next = -1, error = 0;
		if (make && !mkdirat(fd, at, 0755)) sv_sync_dir(fd);
		next = sv_open_dir(fd, at);
		if (next<0) error = errno;
		*slash = '/';
		close(fd);
		if (next<0) return -error;
		fd = next;
	}
	*name = at;
	return fd;
}
static int sv_open_saves(const Sv_Card* c, int make) {
	char path[512];
	sv_path(c, "Saves", path, sizeof(path));
	if (make) mkdir(path, 0755);
	return open(path, O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
}
const Sv_Error* sv_plan(const Sv_Card* c, const Sv_Backup* b, Sv_State* states) {
	int saves = sv_open_saves(c, 0);
	struct stat st;
	if (saves<0 && (errno!=ENOENT || stat(c->card, &st))) return &sv_e_read;
	for (int i=0; i<b->files.n; i++) {
		const Sv_File* f = &b->files.f[i];
		Sv_State* s = &states[i];
		memset(s, 0, sizeof(*s));
		s->state = SV_NEW;
		if (saves<0) continue;
		char path[SV_MAX_PATH+1], *name;
		snprintf(path, sizeof(path), "%s", f->path);
		int in = sv_parent(saves, path, 0, &name);
		if (in<0) { if (in!=-ENOENT) s->state = SV_BLOCKED; continue; }
		if (fstatat(in, name, &st, AT_SYMLINK_NOFOLLOW)) { if (errno!=ENOENT) s->state = SV_BLOCKED; }
		else if (!S_ISREG(st.st_mode) || st.st_size>SV_MAX_FILE) s->state = SV_BLOCKED; // what can not be copied first stays
		else {
			int fd = sv_open_file(in, name);
			long long size = 0;
			if (fd<0 || sv_hash_fd(fd, s->old, &size, NULL)) s->state = SV_NEWER; // in doubt it is newer
			else {
				s->had = 1;
				if (!memcmp(s->old, f->sum, 32)) s->state = SV_SAME;
				// an empty file has nothing to lose, and the clock can be wrong in every other case
				else if (!size && f->size) s->state = SV_OLDER;
				else s->state = f->mtime>=SV_FROM_2026 && st.st_mtime>=SV_FROM_2026 && st.st_mtime+3<=f->mtime ? SV_OLDER : SV_NEWER;
			}
			if (fd>=0) close(fd);
		}
		close(in);
	}
	if (saves>=0) close(saves);
	return NULL;
}
// is this save the one the clock file belongs to? Same name, with or without the ending of the game
static int sv_rtc_of(const char* rtc, const char* save) {
	char a[SV_MAX_PATH+1], b[SV_MAX_PATH+1];
	sv_fold(rtc, a);
	sv_fold(save, b);
	a[strlen(a)-4] = '\0';
	char* dot = strrchr(b, '.');
	if (dot && !strchr(dot, '/')) *dot = '\0';
	if (!strcmp(a, b)) return 1;
	dot = strrchr(a, '.');
	if (dot && !strchr(dot, '/')) *dot = '\0';
	return !strcmp(a, b);
}
// which files a restore writes. keep: new and older ones, all: newer ones too, pick: these ones
static void sv_choose(const Sv_Backup* b, const Sv_State* s, int all, const unsigned char* pick, unsigned char* chosen) {
	for (int i=0; i<b->files.n; i++)
		chosen[i] = s[i].state!=SV_SAME && s[i].state!=SV_BLOCKED && (pick ? pick[i] : all || s[i].state!=SV_NEWER);
	for (int i=0; i<b->files.n; i++) { // a clock file goes with its save, and counts as chosen without one
		if (!sv_rtc(b->files.f[i].path)) continue;
		if (s[i].state==SV_SAME || s[i].state==SV_BLOCKED) { chosen[i] = 0; continue; }
		int found = 0, with = 0;
		for (int j=0; j<b->files.n; j++) {
			if (sv_rtc(b->files.f[j].path) || !sv_rtc_of(b->files.f[i].path, b->files.f[j].path)) continue;
			found = 1;
			with |= chosen[j] || (s[j].state==SV_SAME && s[i].state==SV_NEW); // the save is there already, only its clock is gone
		}
		chosen[i] = !found || with;
	}
}

///////////////////////////////
// restoring

static void sv_remove_stage(int root) {
	int stage = sv_open_dir(root, SV_STAGE);
	if (stage<0) { unlinkat(root, SV_STAGE, 0); return; } // something else by that name
	int copy = fcntl(stage, F_DUPFD_CLOEXEC, 0);
	DIR* dir = copy<0 ? NULL : fdopendir(copy);
	struct dirent* e;
	// the list goes first: without it nothing in here is ever used
	unlinkat(stage, "go", 0);
	sv_sync_dir(stage);
	while (dir && (e = readdir(dir))) {
		if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) unlinkat(stage, e->d_name, 0);
	}
	if (dir) closedir(dir);
	else if (copy>=0) close(copy);
	close(stage);
	unlinkat(root, SV_STAGE, AT_REMOVEDIR);
	sync();
}
static int sv_lasting(int error) { // will be the same at every next try
	return error==ENOENT || error==ENOTDIR || error==EISDIR || error==ELOOP || error==ENOTEMPTY || error==EEXIST || error==ENAMETOOLONG || error==EINVAL;
}
// one line of the list. Returns 1 done, 0 skipped for good, -1 try again later
static int sv_place(const Sv_Card* c, int stage, int saves, int n, const unsigned char* sum, const unsigned char* old, long long mtime, const char* path) {
	char text[SV_MAX_PATH+1], number[16], *name;
	snprintf(text, sizeof(text), "%s", path);
	snprintf(number, sizeof(number), "%d", n);
	unsigned char got[32];
	int staged = sv_open_file(stage, number);
	if (staged<0 && !sv_lasting(errno)) return -1;
	if (staged>=0) {
		int bad = sv_hash_fd(staged, got, NULL, NULL);
		close(staged);
		if (bad) return -1;
		if (memcmp(got, sum, 32)) { sv_log(c, "not put back, the copy is damaged: %s", path); return 0; }
	}
	int in = sv_parent(saves, text, staged>=0, &name);
	if (in<0) {
		if (!sv_lasting(-in)) return -1;
		sv_log(c, "not put back, something else is in the way: %s", path);
		return 0;
	}
	int result = 0, have = 0;
	struct stat st;
	int there = !fstatat(in, name, &st, AT_SYMLINK_NOFOLLOW);
	if (there && S_ISREG(st.st_mode)) {
		int fd = sv_open_file(in, name);
		have = fd>=0 && !sv_hash_fd(fd, got, NULL, NULL);
		if (fd>=0) close(fd);
	}
	if (staged<0) { // already in place
		result = have && !memcmp(got, sum, 32);
		if (!result) sv_log(c, "not put back, the copy is gone: %s", path);
	}
	else if (there && !S_ISREG(st.st_mode)) sv_log(c, "not put back, something else is in the way: %s", path);
	else if (there && have && memcmp(got, sum, 32) && (!old || memcmp(got, old, 32))) sv_log(c, "not put back, a game saved here since: %s", path);
	else {
		struct timespec times[2] = { { mtime, 0 }, { mtime, 0 } };
		utimensat(stage, number, times, AT_SYMLINK_NOFOLLOW);
		sv_point("place");
		if (!renameat(stage, number, in, name)) { result = sv_sync_dir(in) ? -1 : 1; sv_point("placed"); }
		else if (!sv_lasting(errno)) result = -1;
		else sv_log(c, "not put back, something else is in the way: %s", path);
	}
	close(in);
	return result;
}
// carries out a complete list. Returns NULL, sv_e_restore when some were skipped, or sv_e_unfinished to try again
static const Sv_Error* sv_apply(const Sv_Card* c, int root, int stage, char* list, int* placed) {
	int saves = sv_open_saves(c, 1), later = 0, skipped = 0;
	if (saves<0) return &sv_e_unfinished;
	for (char* line = list; strcmp(line, "end\n"); ) {
		char* end = strchr(line, '\n');
		if (!end) break;
		*end = '\0';
		unsigned char sum[32], old[32];
		const char* p = line;
		long long n, mtime;
		int had = 0, ok = sv_number(&p, &n) && n<SV_MAX_FILES && strlen(p)>66 && sv_unhex(p, sum) && p[64]==' ';
		if (ok) {
			p += 65;
			if (p[0]=='-' && p[1]==' ') p += 2;
			else if (strlen(p)>65 && sv_unhex(p, old) && p[64]==' ') { had = 1; p += 65; }
			else ok = 0;
		}
		ok = ok && sv_number(&p, &mtime) && sv_good_path(p);
		int r = ok ? sv_place(c, stage, saves, n, sum, had ? old : NULL, mtime, p) : 0;
		if (r<0) later = 1;
		else if (!r) skipped = 1;
		else if (placed && !sv_rtc(p)) (*placed)++;
		line = end+1;
	}
	close(saves);
	sync();
	if (later) return &sv_e_unfinished;
	sv_point("done");
	sv_remove_stage(root);
	return skipped ? &sv_e_restore : NULL;
}
// go, into text. 1 whole, 0 not a complete list, -1 could not be read just now
static int sv_read_list(int stage, char** text) {
	*text = NULL;
	int fd = sv_open_file(stage, "go"), result = -1;
	struct stat st;
	if (fd>=0 && !fstat(fd, &st)) {
		if (st.st_size<4 || st.st_size>2*SV_MAX_MANIFEST) result = 0;
		else if ((*text = malloc(st.st_size+1)) && !sv_read_at(fd, *text, st.st_size, 0)) {
			(*text)[st.st_size] = '\0';
			result = !memcmp(*text+st.st_size-4, "end\n", 4);
		}
	}
	if (fd>=0) close(fd);
	if (result!=1) { free(*text); *text = NULL; }
	return result;
}
// finishes an interrupted restore, or clears one that never started
const Sv_Error* sv_finish(const Sv_Card* c) {
	int root = open(c->card, O_RDONLY|O_DIRECTORY|O_CLOEXEC);
	if (root<0) return &sv_e_read;
	struct stat st;
	const Sv_Error* error = NULL;
	if (!fstatat(root, SV_STAGE, &st, AT_SYMLINK_NOFOLLOW)) {
		int stage = sv_open_dir(root, SV_STAGE);
		int is_dir = S_ISDIR(st.st_mode), go = stage>=0 && !fstatat(stage, "go", &st, AT_SYMLINK_NOFOLLOW);
		if (!go && is_dir && errno!=ENOENT) error = &sv_e_unfinished; // not known: it must not be thrown away
		else if (go) {
			char* list;
			int whole = sv_read_list(stage, &list);
			if (whole>0) {
				sv_log(c, "finishing a restore that was interrupted");
				error = sv_apply(c, root, stage, list, NULL);
				if (error==&sv_e_restore) error = NULL; // said in the log, and there is nothing more to try
				free(list);
			}
			else if (whole<0) error = &sv_e_unfinished;
			else { sv_log(c, "a damaged restore list, nothing done with it"); sv_remove_stage(root); }
		}
		else sv_remove_stage(root);
		if (stage>=0) close(stage);
	}
	close(root);
	return error;
}
// writes the chosen files beside the saves, checked, then the list of what goes where
static const Sv_Error* sv_stage(int stage, int backup, const Sv_Backup* b, const Sv_State* s, const unsigned char* chosen) {
	long long total = 0;
	for (int i=0; i<b->files.n; i++) if (chosen[i]) total += b->files.f[i].size + SV_BUF;
	if (!sv_room(stage, total)) return &sv_e_room;
	for (int i=0; i<b->files.n; i++) {
		if (!chosen[i]) continue;
		char number[16];
		snprintf(number, sizeof(number), "%d", i);
		sv_point("stage");
		int fd = openat(stage, number, O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC, 0644);
		if (fd<0) return errno==ENOSPC ? &sv_e_room : &sv_e_games;
		int r = sv_copy(backup, b->files.f[i].at, fd, &b->files.f[i]);
		int error = r==-2 || (!r && fsync(fd)) ? errno : 0;
		if (close(fd) && !error && !r) error = errno;
		if (r==-1) return &sv_e_damaged;
		if (error) return error==ENOSPC ? &sv_e_room : &sv_e_games;
	}
	int fd = openat(stage, "go.part", O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC, 0644);
	if (fd<0) return &sv_e_games;
	int bad = 0;
	for (int i=0; i<b->files.n && !bad; i++) {
		if (!chosen[i]) continue;
		char line[SV_MAX_PATH+200], hex[65], old[65] = "-";
		sv_hex(b->files.f[i].sum, hex);
		if (s[i].had) sv_hex(s[i].old, old);
		int n = snprintf(line, sizeof(line), "%d %s %s %lld %s\n", i, hex, old, b->files.f[i].mtime, b->files.f[i].path);
		bad = sv_write(fd, line, n);
		sv_point("list");
	}
	bad = bad || sv_write(fd, "end\n", 4) || fsync(fd);
	if (close(fd) || bad) return errno==ENOSPC ? &sv_e_room : &sv_e_games;
	// from here on the restore is always finished
	sv_point("go");
	if (renameat(stage, "go.part", stage, "go")) return &sv_e_games;
	if (sv_sync_dir(stage)) { unlinkat(stage, "go", 0); return &sv_e_games; }
	sv_point("gone");
	return NULL;
}
// restored: saved games put back. kept: 1 when the saves from before were copied first
const Sv_Error* sv_restore(const Sv_Card* c, int backup, int all, const unsigned char* pick, int* restored, int* kept) {
	*restored = *kept = 0;
	const Sv_Error* error = sv_finish(c);
	if (error) return error;
	Sv_Backup b;
	error = sv_read(backup, &b, 1); // the whole file again, through the same descriptor
	if (error) return error;
	Sv_State* s = calloc(b.files.n+1, sizeof(Sv_State));
	unsigned char* chosen = calloc(b.files.n+1, 1);
	int root = -1, stage = -1, any = 0;
	error = s && chosen ? sv_plan(c, &b, s) : &sv_e_memory;
	if (!error) {
		sv_choose(&b, s, all, pick, chosen);
		for (int i=0; i<b.files.n; i++) any |= chosen[i];
	}
	if (!error && any) {
		struct stat st;
		char name[48];
		int count, partial;
		error = fstat(backup, &st) ? &sv_e_read : sv_make(c, "restore", 1, &st, name, &count, &partial);
		if (error) {
			sv_log(c, "not restored: %s", error->text);
			if (error!=&sv_e_space && error!=&sv_e_nocard) error = &sv_e_safety;
		}
		else {
			*kept = name[0]!=0;
			// what the safety copy saw is what is there now
			error = sv_plan(c, &b, s);
			if (!error) sv_choose(&b, s, all, pick, chosen);
		}
		if (!error) {
			root = open(c->card, O_RDONLY|O_DIRECTORY|O_CLOEXEC);
			if (root>=0) {
				sv_remove_stage(root);
				if (!mkdirat(root, SV_STAGE, 0755)) stage = sv_open_dir(root, SV_STAGE);
			}
			error = stage<0 ? &sv_e_games : sv_stage(stage, backup, &b, s, chosen);
			if (error) {
				if (root>=0) sv_remove_stage(root);
				sv_log(c, "not restored: %s", error->text);
			}
			else {
				char* list;
				error = sv_read_list(stage, &list)>0 ? sv_apply(c, root, stage, list, restored) : &sv_e_unfinished;
				free(list);
				sv_log(c, "restored %d saved games%s%s", *restored, error ? ". " : "", error ? error->text : "");
			}
		}
	}
	if (stage>=0) close(stage);
	if (root>=0) close(root);
	free(s);
	free(chosen);
	sv_free_backup(&b);
	return error;
}
