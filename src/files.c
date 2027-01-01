// KidsUI file transfer: a small web server that only runs while the "File transfer" screen is open.
// usage: kidsui-files.elf <bind address> <port> <card root> [<system card> <model>], with the PIN in KIDSUI_PIN. See kids_files.c.
// Reach: only Roms, Bios and Saves under the card root. Every name is opened inside its parent folder and
// links are never followed. Backing up and restoring saves is done by saves.c, which also keeps a copy on the
// system card before it puts anything back. stdin is a pipe from the menu: when that closes, this ends.
// stdout tells the screen what happens, one line per change.
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include "files_page.h" // the page, made from src/files/ by tools/embed_page.py
#include "saves.c"

#ifndef KIDSUI_VERSION
#define KIDSUI_VERSION "dev"
#endif

#define MAX_THREADS 8
#define HEAD_MAX 8192
#define BUF_SIZE (256*1024)
#define MAX_DEPTH 16
#define MAX_PATH 4352 // 16 names of 255 bytes
#define MAX_FILE 0xffffffffLL // FAT32
#define SPARE (50LL*1024*1024) // kept free on the card
#define TIMEOUT 30
#define TMP_NAME ".kidsui-upload"
#define SESSIONS 16

static const char* roots[3] = {"Roms","Bios","Saves"};
static int root_fd = -1, tmp_fd = -1, random_fd = -1, signal_pipe[2];
static pthread_mutex_t fs = PTHREAD_MUTEX_INITIALIZER;	 // every change to the card's folders
static pthread_mutex_t state = PTHREAD_MUTEX_INITIALIZER; // sign-in and what was said
static atomic_int closing, busy, refusing, transfers;
static char pin[5];
static char tokens[SESSIONS][33];
static int token_at, wrong_tries, connected;
static int64_t locked_until, seen_at, active_at;
static Sv_Card saves_card = { "", "/mnt/mmc", "unknown", KIDSUI_VERSION };
static char waiting[33]; // the backup that was sent here to be restored, in the temporary folder. Under fs

///////////////////////////////
// small things

static int64_t now_ms(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (int64_t)t.tv_sec*1000 + t.tv_nsec/1000000;
}
// a line for the screen. stdout does not block: when the screen is not reading, the line is dropped
static void say(const char* format, ...) {
	char line[600];
	va_list args;
	va_start(args, format);
	int n = vsnprintf(line, sizeof(line)-1, format, args);
	va_end(args);
	if (n<0) return;
	if (n>(int)sizeof(line)-2) n = sizeof(line)-2;
	line[n++] = '\n';
	if (write(1, line, n)<0) {}
}
static void random_hex(char* out) { // 32 digits and a zero
	unsigned char b[16];
	if (read(random_fd, b, 16)!=16) abort();
	for (int i=0; i<16; i++) sprintf(out+i*2, "%02x", b[i]);
}
static int same_secret(const char* a, const char* b, int n) { // takes the same time wherever they differ
	int diff = 0;
	for (int i=0; i<n; i++) diff |= a[i]^b[i];
	return !diff;
}

typedef struct Str { char* p; size_t n, cap; } Str; // text that grows
static void add(Str* s, const char* data, size_t n) {
	if (s->n+n+1>s->cap) {
		s->cap = (s->n+n+1)*2;
		s->p = realloc(s->p, s->cap);
		if (!s->p) abort();
	}
	memcpy(s->p+s->n, data, n);
	s->n += n;
	s->p[s->n] = '\0';
}
static void addf(Str* s, const char* format, ...) {
	char tmp[512];
	va_list args;
	va_start(args, format);
	int n = vsnprintf(tmp, sizeof(tmp), format, args);
	va_end(args);
	add(s, tmp, n<(int)sizeof(tmp) ? n : (int)sizeof(tmp)-1);
}
static void add_json(Str* s, const char* text) { // a quoted string, text is valid UTF-8
	add(s, "\"", 1);
	for (const unsigned char* c=(const unsigned char*)text; *c; c++) {
		if (*c=='"' || *c=='\\') { add(s, "\\", 1); add(s, (const char*)c, 1); }
		else if (*c<32) addf(s, "\\u%04x", *c);
		else add(s, (const char*)c, 1);
	}
	add(s, "\"", 1);
}

///////////////////////////////
// the request and the answer

typedef struct Conn {
	int fd, port;
	char address[INET_ADDRSTRLEN];
	char head[HEAD_MAX+1];
	size_t got, body; // bytes read, and where the body starts in them
	char *method, *target, *query;
	const char *host, *cookie, *csrf, *expect, *length_text;
	long long length; // of the body, -1 without one
} Conn;

static int send_all(int fd, const void* data, size_t n) {
	const char* p = data;
	while (n) {
		ssize_t done = send(fd, p, n, MSG_NOSIGNAL);
		if (done<=0) { if (done<0 && errno==EINTR) continue; return -1; }
		p += done;
		n -= done;
	}
	return 0;
}
static int send_head(int fd, int status, const char* type, long long length, const char* extra) {
	const char* name = status==200 ? "OK" : status==400 ? "Bad Request" : status==401 ? "Unauthorized" : status==403 ? "Forbidden" :
		status==404 ? "Not Found" : status==405 ? "Method Not Allowed" : status==409 ? "Conflict" : status==411 ? "Length Required" :
		status==413 ? "Content Too Large" : status==429 ? "Too Many Requests" : status==431 ? "Request Header Fields Too Large" :
		status==503 ? "Service Unavailable" : status==507 ? "Insufficient Storage" : "Internal Server Error";
	char head[2048];
	int n = snprintf(head, sizeof(head), "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %lld\r\nConnection: close\r\n"
		"Content-Security-Policy: default-src 'none'; script-src 'self'; style-src 'self'; connect-src 'self'; img-src 'self' data:; "
		"form-action 'none'; frame-ancestors 'none'; base-uri 'none'\r\n"
		"X-Content-Type-Options: nosniff\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\n%s\r\n", status, name, type, length, extra ? extra : "");
	if (n<0 || n>=(int)sizeof(head)) return -1;
	return send_all(fd, head, n);
}
static void reply(Conn* c, int status, const char* type, const void* body, size_t n, const char* extra) {
	if (!send_head(c->fd, status, type, n, extra)) send_all(c->fd, body, n);
}
static void json(Conn* c, int status, const char* body, const char* extra) { reply(c, status, "application/json", body, strlen(body), extra); }
static void fail(Conn* c, int status, const char* code) {
	char body[96];
	snprintf(body, sizeof(body), "{\"error\":\"%s\"}", code);
	json(c, status, body, NULL);
}
static void fail_number(Conn* c, int status, const char* code, const char* name, long long value) {
	char body[128];
	snprintf(body, sizeof(body), "{\"error\":\"%s\",\"%s\":%lld}", code, name, value);
	json(c, status, body, NULL);
}
static void fail_errno(Conn* c, int error) {
	if (error==ENOENT) fail(c, 404, "not_found");
	else if (error==ENOTDIR || error==ELOOP) fail(c, 409, "not_a_folder");
	else if (error==EEXIST || error==ENOTEMPTY) fail(c, 409, "exists");
	else if (error==ENOSPC || error==EDQUOT) fail(c, 507, "no_space");
	else if (error==EFBIG) fail(c, 413, "too_big");
	else if (error==ENAMETOOLONG || error==EINVAL) fail(c, 400, "bad_path");
	else fail(c, 500, "io_error");
}
// after the answer: say that nothing else comes, and take what is still on its way for a moment, so that the
// other side gets to read the answer instead of a reset
static void finish_connection(int fd, int seconds, long long most) {
	char buf[4096];
	shutdown(fd, SHUT_WR);
	struct timeval t = {1,0};
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &t, sizeof(t));
	int64_t end = now_ms() + seconds*1000;
	ssize_t n;
	while (most>0 && now_ms()<end && !closing && (n = recv(fd, buf, sizeof(buf), 0))>0) most -= n;
	close(fd);
}

// returns 0 when the request is whole and well formed, a status to answer with, or -1 to just hang up
static int read_request(Conn* c) {
	int64_t end = now_ms() + TIMEOUT*1000;
	char* blank = NULL;
	while (!blank) {
		if (c->got==HEAD_MAX) return 431;
		ssize_t n = recv(c->fd, c->head+c->got, HEAD_MAX-c->got, 0);
		if (n<=0 || now_ms()>end) return -1;
		c->got += n;
		blank = memmem(c->head, c->got, "\r\n\r\n", 4);
	}
	c->body = blank+4 - c->head;
	if (memchr(c->head, 0, c->body)) return 400;
	blank[2] = '\0';

	char* line = c->head;
	char* next = strstr(line, "\r\n");
	*next = '\0';
	c->method = line;
	c->target = strchr(line, ' ');
	if (!c->target) return 400;
	*c->target++ = '\0';
	char* version = strchr(c->target, ' ');
	if (!version) return 400;
	*version++ = '\0';
	if ((strcmp(version,"HTTP/1.1") && strcmp(version,"HTTP/1.0")) || c->target[0]!='/') return 400;
	for (line=next+2; *line; line=next+2) {
		next = strstr(line, "\r\n");
		if (!next) return 400;
		*next = '\0';
		if (*line==' ' || *line=='\t' || strchr(line,'\n') || strchr(line,'\r')) return 400;
		char* value = strchr(line, ':');
		if (!value || value==line) return 400;
		*value++ = '\0';
		if (strpbrk(line, " \t")) return 400;
		while (*value==' ' || *value=='\t') value++;
		char* last = value+strlen(value);
		while (last>value && (last[-1]==' ' || last[-1]=='\t')) *--last = '\0';
		const char** slot = !strcasecmp(line,"Host") ? &c->host : !strcasecmp(line,"Cookie") ? &c->cookie :
			!strcasecmp(line,"X-KidsUI") ? &c->csrf : !strcasecmp(line,"Expect") ? &c->expect : !strcasecmp(line,"Content-Length") ? &c->length_text : NULL;
		if (!strcasecmp(line,"Transfer-Encoding")) return 400;
		if (!slot) continue;
		if (*slot && slot!=&c->cookie) return 400; // twice
		*slot = value;
	}
	c->length = -1;
	if (c->length_text) { // digits only
		const char* p = c->length_text;
		if (!*p) return 400;
		c->length = 0;
		for (; *p; p++) {
			if (*p<'0' || *p>'9') return 400;
			if (c->length<(1LL<<50)) c->length = c->length*10 + (*p-'0');
		}
	}
	c->query = strchr(c->target, '?');
	if (c->query) *c->query++ = '\0';
	return 0;
}

///////////////////////////////
// names and folders

static int hex(char c) { return c>='0' && c<='9' ? c-'0' : c>='a' && c<='f' ? c-'a'+10 : c>='A' && c<='F' ? c-'A'+10 : -1; }
// the value of name=... in the query, decoded once. 1 found, 0 not there, -1 broken
static int param(const char* query, const char* name, char* out, size_t max) {
	int found = 0;
	size_t len = strlen(name);
	for (const char* p=query; p && *p; ) {
		const char* end = strchr(p, '&');
		if (!end) end = p+strlen(p);
		if ((size_t)(end-p)>len && !strncmp(p,name,len) && p[len]=='=') {
			if (found) return -1;
			found = 1;
			size_t n = 0;
			for (const char* s=p+len+1; s<end; s++) {
				int c = (unsigned char)*s;
				if (c=='%') {
					if (end-s<3 || hex(s[1])<0 || hex(s[2])<0) return -1;
					c = hex(s[1])*16 + hex(s[2]);
					s += 2;
				}
				if (!c || n+1>=max) return -1;
				out[n++] = c;
			}
			out[n] = '\0';
		}
		p = *end ? end+1 : end;
	}
	return found;
}
static int flag(Conn* c, const char* name) {
	char value[4];
	return param(c->query, name, value, sizeof(value))==1 && !strcmp(value,"1");
}
typedef struct Path { char text[MAX_PATH]; char* part[MAX_DEPTH]; int n; } Path;
// reads the path in the query: names with / between them, the first one of the three folders. Empty is the top
static int get_path(Conn* c, const char* name, Path* p) {
	p->n = 0;
	p->text[0] = '\0';
	int got = param(c->query, name, p->text, sizeof(p->text));
	if (got<0) return 0;
	if (!p->text[0]) return got || !c->query;
	for (char* at=p->text; at; ) {
		char* slash = strchr(at, '/');
		if (slash) *slash = '\0';
		if (p->n==MAX_DEPTH || !sv_good_name(at)) return 0;
		p->part[p->n++] = at;
		at = slash ? slash+1 : NULL;
	}
	for (int i=0; i<3; i++) if (!strcmp(p->part[0], roots[i])) return 1;
	return 0;
}
static int open_dir(int in, const char* name) { return openat(in, name, O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC); }
// the folder that holds the last name, opened one step at a time. make: create what is missing.
// Returns a descriptor, or -errno
static int parent_of(Path* p, int make) {
	int fd = fcntl(root_fd, F_DUPFD_CLOEXEC, 0);
	if (fd<0) return -errno;
	for (int i=0; i<p->n-1; i++) {
		int next = -1;
		if (!make || !mkdirat(fd, p->part[i], 0755) || errno==EEXIST) next = open_dir(fd, p->part[i]);
		int error = errno;
		close(fd);
		if (next<0) return -error;
		fd = next;
	}
	return fd;
}
enum { MISSING, A_FILE, A_FOLDER, OTHER };
static int kind(int in, const char* name, struct stat* st) {
	struct stat tmp;
	if (!st) st = &tmp;
	if (fstatat(in, name, st, AT_SYMLINK_NOFOLLOW)) return errno==ENOENT ? MISSING : OTHER;
	return S_ISREG(st->st_mode) ? A_FILE : S_ISDIR(st->st_mode) ? A_FOLDER : OTHER;
}
// files in a folder and below it. remove: delete them and the folders. Links are removed, never followed.
// Returns 0, or -1 when something could not be done
static int walk(int fd, int depth, int remove, long long* files, int stoppable) {
	int copy = fcntl(fd, F_DUPFD_CLOEXEC, 0);
	DIR* dir = copy<0 ? NULL : fdopendir(copy);
	if (!dir) { if (copy>=0) close(copy); return -1; }
	int result = depth>64 ? -1 : 0, removed = 1;
	while (!result && removed) { // once more after deleting, so nothing is skipped
		removed = 0;
		rewinddir(dir);
		struct dirent* e;
		while (!result && (e = readdir(dir))) {
			if (!strcmp(e->d_name,".") || !strcmp(e->d_name,"..")) continue;
			if (stoppable && closing) { result = -1; break; }
			struct stat st;
			if (fstatat(fd, e->d_name, &st, AT_SYMLINK_NOFOLLOW)) { result = -1; break; }
			if (S_ISDIR(st.st_mode)) {
				int sub = open_dir(fd, e->d_name);
				if (sub<0) { result = -1; break; }
				result = walk(sub, depth+1, remove, files, stoppable);
				close(sub);
				if (!result && remove) {
					if (unlinkat(fd, e->d_name, AT_REMOVEDIR)) result = -1; else removed = 1;
				}
			}
			else {
				if (files) *files += 1;
				if (remove) {
					if (unlinkat(fd, e->d_name, 0)) result = -1; else removed = 1;
				}
			}
		}
	}
	closedir(dir);
	return result;
}

///////////////////////////////
// what can be asked

static void api_list(Conn* c, Path* p) {
	struct statvfs v;
	if (fstatvfs(root_fd, &v)) { fail_errno(c, errno); return; }
	int fd = -1;
	if (p->n) {
		int in = parent_of(p, 0);
		if (in<0) { fail_errno(c, -in); return; }
		fd = open_dir(in, p->part[p->n-1]);
		int error = errno;
		close(in);
		if (fd<0) { fail_errno(c, error); return; }
	}
	Str s = {0};
	add(&s, "{\"model\":", 9);
	add_json(&s, saves_card.model);
	addf(&s, ",\"free\":%llu,\"total\":%llu,\"entries\":[", (unsigned long long)v.f_bavail*v.f_frsize, (unsigned long long)v.f_blocks*v.f_frsize);
	int count = 0, root = 0;
	DIR* dir = p->n ? fdopendir(fd) : NULL;
	if (p->n && !dir) { close(fd); free(s.p); fail(c, 500, "io_error"); return; }
	while (1) {
		const char* name;
		if (dir) {
			struct dirent* e = readdir(dir);
			if (!e) break;
			name = e->d_name;
		}
		else {
			if (root==3) break;
			name = roots[root++];
		}
		struct stat st;
		if (!sv_good_name(name)) continue;
		int k = kind(dir ? fd : root_fd, name, &st);
		if (k!=A_FILE && k!=A_FOLDER) continue;
		addf(&s, "%s{\"name\":", count++ ? "," : "");
		add_json(&s, name);
		addf(&s, ",\"dir\":%s,\"size\":%lld,\"time\":%lld}", k==A_FOLDER ? "true" : "false", k==A_FOLDER ? 0LL : (long long)st.st_size, (long long)st.st_mtime);
	}
	if (dir) closedir(dir);
	add(&s, "]}", 2);
	json(c, 200, s.p, NULL);
	free(s.p);
}

// as a file to keep, under this name
static void send_file(Conn* c, int fd, long long total, const char* name) {
	char plain[256], coded[800], extra[1200];
	int n = 0, m = 0;
	for (const unsigned char* s=(const unsigned char*)name; *s; s++) {
		plain[n++] = *s<128 ? *s : '_';
		if ((*s>='a' && *s<='z') || (*s>='A' && *s<='Z') || (*s>='0' && *s<='9') || strchr("!#$&+-.^_`|~", *s)) coded[m++] = *s;
		else m += sprintf(coded+m, "%%%02X", *s);
	}
	plain[n] = coded[m] = '\0';
	snprintf(extra, sizeof(extra), "Content-Disposition: attachment; filename=\"%s\"; filename*=UTF-8''%s\r\n", plain, coded);
	char* buf = malloc(BUF_SIZE);
	long long done = 0;
	int64_t next = 0;
	transfers++;
	if (buf && !send_head(c->fd, 200, "application/octet-stream", total, extra)) {
		while (done<total && !closing) {
			ssize_t got = read(fd, buf, total-done<BUF_SIZE ? total-done : BUF_SIZE);
			if (got<=0 || send_all(c->fd, buf, got)) break;
			done += got;
			if (now_ms()>=next) { say("down %lld %lld %s", done, total, name); next = now_ms()+200; }
		}
		if (done==total) say("done %s", name); else say("error Copying stopped");
	}
	transfers--;
	free(buf);
}

static void api_download(Conn* c, Path* p) {
	if (!p->n) { fail(c, 400, "bad_path"); return; }
	int in = parent_of(p, 0);
	if (in<0) { fail_errno(c, -in); return; }
	const char* name = p->part[p->n-1];
	int fd = openat(in, name, O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC);
	close(in);
	struct stat st;
	if (fd<0 || fstat(fd, &st) || !S_ISREG(st.st_mode)) {
		if (fd>=0) close(fd);
		fail(c, 404, "not_found");
		return;
	}
	send_file(c, fd, st.st_size, name);
	close(fd);
}

static int room_for(long long length) {
	struct statvfs v;
	return !fstatvfs(root_fd, &v) && (long long)v.f_bavail*(long long)v.f_frsize >= length+SPARE;
}
// is the place for an upload free? Answers and returns 0 when not
static int upload_fits(Conn* c, int in, const char* name, int overwrite) {
	int k = kind(in, name, NULL);
	if (k==A_FOLDER) fail(c, 409, "is_folder");
	else if (k==OTHER) fail(c, 403, "forbidden");
	else if (k==A_FILE && !overwrite) fail(c, 409, "exists");
	else return 1;
	return 0;
}
// takes the body of the request into fd, and closes it. Returns 1 when it broke off, error is errno of a failed write
static int receive(Conn* c, int fd, const char* name, int* failed) {
	char* buf = malloc(BUF_SIZE);
	if (!buf) { close(fd); *failed = ENOMEM; return 0; }
	int error = 0;
	if (c->expect && !strcasecmp(c->expect,"100-continue")) send_all(c->fd, "HTTP/1.1 100 Continue\r\n\r\n", 25);
	say("up 0 %lld %s", c->length, name);
	long long done = 0;
	size_t have = c->got - c->body; // the start of the file came with the header
	if ((long long)have>c->length) have = c->length;
	memcpy(buf, c->head+c->body, have);
	int64_t next = 0;
	error = 0;
	int broken = 0;
	while (1) {
		while (have<BUF_SIZE && done+(long long)have<c->length) { // fill the buffer
			long long left = c->length-done-have;
			ssize_t got = recv(c->fd, buf+have, left<(long long)(BUF_SIZE-have) ? (size_t)left : BUF_SIZE-have, 0);
			if (got<0 && errno==EINTR) continue;
			if (got<=0 || closing) { broken = 1; break; }
			have += got;
			if (now_ms()>=next) { say("up %lld %lld %s", done+(long long)have, c->length, name); next = now_ms()+200; }
		}
		if (broken) break;
		for (size_t at=0; at<have; ) {
			ssize_t put = write(fd, buf+at, have-at);
			if (put<=0) { error = put ? errno : ENOSPC; break; }
			at += put;
		}
		if (error) break;
		done += have;
		have = 0;
		if (done>=c->length) break;
	}
	free(buf);
	struct stat st;
	if (!broken && !error && (fsync(fd) || fstat(fd, &st))) error = errno;
	if (close(fd) && !error) error = errno;
	if (!broken && !error && st.st_size!=c->length) error = EIO;
	*failed = error;
	return broken;
}

static void api_upload(Conn* c, Path* p) {
	int overwrite = flag(c,"overwrite"), parents = flag(c,"parents");
	if (c->length<0) { fail(c, 411, "length_required"); return; }
	if (p->n<2) { fail(c, 403, "protected"); return; }
	const char* name = p->part[p->n-1];
	if (!strcmp(p->part[0],"Roms") && p->n==2) { fail(c, 400, "roms_root"); return; } // the game list would not show it
	if (c->length>MAX_FILE) { fail(c, 413, "too_big"); return; }
	if (!room_for(c->length)) { fail(c, 507, "no_space"); say("error The card is full"); return; }

	// what can be refused is refused before the file is sent. Nothing is created yet
	int in = parent_of(p, 0);
	if (in>=0) {
		int fits = upload_fits(c, in, name, overwrite);
		close(in);
		if (!fits) return;
	}
	else if (!(in==-ENOENT && parents)) { fail_errno(c, -in); return; }

	char part[33];
	random_hex(part);
	pthread_mutex_lock(&fs);
	int fd = closing ? -1 : openat(tmp_fd, part, O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC, 0644);
	int error = errno;
	pthread_mutex_unlock(&fs);
	if (fd<0) { fail_errno(c, error); return; }

	transfers++;
	int broken = receive(c, fd, name, &error);

	int stored = 0;
	in = -1;
	if (!broken && !error) {
		pthread_mutex_lock(&fs);
		if (!closing) {
			in = parent_of(p, parents);
			if (in<0) fail_errno(c, -in);
			else if (upload_fits(c, in, name, overwrite)) { // again: it may have appeared meanwhile
				if (renameat(tmp_fd, part, in, name)) fail_errno(c, errno);
				else stored = 1;
			}
		}
		pthread_mutex_unlock(&fs);
	}
	if (stored) {
		fsync(in);
		json(c, 200, "{\"ok\":true}", NULL);
		say("done %s", name);
	}
	else {
		unlinkat(tmp_fd, part, 0);
		if (error) fail_errno(c, error);
		else if (broken) fail(c, 400, "incomplete");
		say("error %s", error==ENOSPC ? "The card is full" : "Copying stopped");
	}
	if (in>=0) close(in);
	transfers--;
}

static void api_folder(Conn* c, Path* p) {
	if (p->n<2) { fail(c, 403, "protected"); return; }
	pthread_mutex_lock(&fs);
	int in = closing ? -ECANCELED : parent_of(p, 0);
	int error = in<0 ? -in : mkdirat(in, p->part[p->n-1], 0755) ? errno : 0;
	pthread_mutex_unlock(&fs);
	if (error) fail_errno(c, error);
	else { fsync(in); json(c, 200, "{\"ok\":true}", NULL); }
	if (in>=0) close(in);
}

static void api_move(Conn* c, Path* from) {
	Path to;
	if (!get_path(c, "to", &to)) { fail(c, 400, "bad_path"); return; }
	if (from->n<2 || to.n<2) { fail(c, 403, "protected"); return; }
	const char *a = from->part[from->n-1], *b = to.part[to.n-1];
	int in = -1, out = -1, error = 0;
	const char* refuse = NULL;
	int status = 409;
	struct stat st, there, d1, d2;
	pthread_mutex_lock(&fs);
	if (closing) error = ECANCELED;
	else if ((in = parent_of(from, 0))<0) error = -in;
	else if ((out = parent_of(&to, 0))<0) error = -out;
	else {
		int k = kind(in, a, &st);
		if (k==MISSING) error = ENOENT;
		else if (k==OTHER) { refuse = "forbidden"; status = 403; }
		else if (k==A_FILE && to.n==2 && !strcmp(to.part[0],"Roms")) { refuse = "roms_root"; status = 400; }
		else if (k==A_FOLDER) { // not into itself: none of the folders on the way there may be the one that moves
			Path way = to; // its names point into the text of "to"
			for (way.n=2; way.n<=to.n && !refuse; way.n++) {
				int up = parent_of(&way, 0);
				struct stat s;
				if (up<0 || fstat(up, &s)) { if (up>=0) close(up); break; }
				if (s.st_dev==st.st_dev && s.st_ino==st.st_ino) { refuse = "into_itself"; status = 400; }
				close(up);
			}
		}
		if (!error && !refuse) {
			if (kind(out, b, &there)==MISSING) { if (renameat(in, a, out, b)) error = errno; }
			// FAT32 finds the file itself under a new mix of upper and lower case, and renaming it onto
			// itself would do nothing, so it takes two steps
			else if (there.st_dev==st.st_dev && there.st_ino==st.st_ino && (S_ISDIR(st.st_mode) || st.st_nlink==1)
				&& !fstat(in, &d1) && !fstat(out, &d2) && d1.st_dev==d2.st_dev && d1.st_ino==d2.st_ino) {
				if (strcmp(a, b)) {
					char tmp[64] = ".kidsui-rename-";
					random_hex(tmp+15);
					if (renameat(in, a, in, tmp)) error = errno;
					else if (renameat(in, tmp, out, b)) { error = errno; if (renameat(in, tmp, in, a)) {} }
				}
			}
			else refuse = "exists";
		}
	}
	pthread_mutex_unlock(&fs);
	if (error) fail_errno(c, error);
	else if (refuse) fail(c, status, refuse);
	else { fsync(in); fsync(out); json(c, 200, "{\"ok\":true}", NULL); }
	if (in>=0) close(in);
	if (out>=0) close(out);
}

static void api_delete(Conn* c, Path* p) {
	if (p->n<2) { fail(c, 403, "protected"); return; }
	const char* name = p->part[p->n-1];
	int all = flag(c,"all"), error = 0, forbidden = 0, full = 0;
	long long files = 0;
	pthread_mutex_lock(&fs);
	int in = closing ? -ECANCELED : parent_of(p, 0);
	if (in<0) error = -in;
	else {
		int k = kind(in, name, NULL);
		if (k==MISSING) error = ENOENT;
		else if (k==OTHER) forbidden = 1;
		else if (k==A_FILE) { if (unlinkat(in, name, 0)) error = errno; }
		else if (unlinkat(in, name, AT_REMOVEDIR)) { // there is something in it
			if (errno!=ENOTEMPTY && errno!=EEXIST) error = errno;
			else {
				int fd = open_dir(in, name);
				if (fd<0) error = errno;
				else {
					if (!all) { if (walk(fd, 0, 0, &files, 1)) error = EIO; else full = 1; }
					else if (walk(fd, 0, 1, NULL, 1) || unlinkat(in, name, AT_REMOVEDIR)) error = EIO;
					close(fd);
				}
			}
		}
	}
	pthread_mutex_unlock(&fs);
	if (error) fail_errno(c, error);
	else if (forbidden) fail(c, 403, "forbidden");
	else if (full) fail_number(c, 409, "not_empty", "count", files);
	else {
		if (all) syncfs(in); else fsync(in);
		json(c, 200, "{\"ok\":true}", NULL);
	}
	if (in>=0) close(in);
}

///////////////////////////////
// saved games

static void fail_saves(Conn* c, const Sv_Error* e) { fail(c, 409, e->word); }

// the lock shared with kidsui-saves.elf, with an interrupted restore finished first. -1: answered already
static int saves_lock(Conn* c) {
	int lock = sv_lock();
	const Sv_Error* error = lock<0 ? &sv_e_games : sv_finish(&saves_card);
	if (!error) return lock;
	sv_unlock(lock);
	fail_saves(c, error);
	return -1;
}

static void api_backup(Conn* c) {
	char name[200], file[210], part[33];
	int got = param(c->query, "name", name, sizeof(name));
	if (got<0) { fail(c, 400, "bad_path"); return; }
	if (!got || !name[0]) strcpy(name, "KidsUI saves");
	snprintf(file, sizeof(file), "%s.zip", name);
	if (!sv_good_name(file)) { fail(c, 400, "bad_path"); return; }
	random_hex(part);
	int lock = saves_lock(c);
	if (lock<0) return;
	pthread_mutex_lock(&fs);
	int fd = closing ? -1 : openat(tmp_fd, part, O_RDWR|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC, 0644);
	int error = errno;
	pthread_mutex_unlock(&fs);
	int count = 0;
	const Sv_Error* failed = fd<0 ? NULL : sv_download(&saves_card, fd, &count);
	sv_unlock(lock);
	struct stat st;
	if (fd<0) fail_errno(c, error);
	else if (failed) fail_saves(c, failed);
	else if (!count) fail(c, 404, "no_saves");
	else if (fstat(fd, &st) || lseek(fd, 0, SEEK_SET)) fail(c, 500, "io_error");
	else send_file(c, fd, st.st_size, file);
	if (fd>=0) { close(fd); unlinkat(tmp_fd, part, 0); }
}

// a backup is sent here, looked at, and waits for the choice of what to put back
static void api_restore_send(Conn* c) {
	static const char* states[] = { "new", "same", "older", "newer", "blocked" };
	if (c->length<0) { fail(c, 411, "length_required"); return; }
	if (c->length>SV_MAX_ZIP) { fail(c, 413, "too_big"); return; }
	if (!room_for(c->length)) { fail(c, 507, "no_space"); say("error The card is full"); return; }
	char part[33];
	random_hex(part);
	pthread_mutex_lock(&fs);
	int fd = closing ? -1 : openat(tmp_fd, part, O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC, 0644);
	int error = errno;
	pthread_mutex_unlock(&fs);
	if (fd<0) { fail_errno(c, error); return; }
	transfers++;
	int broken = receive(c, fd, "saved games", &error);
	Sv_Backup b = {0};
	Sv_State* s = NULL;
	Str out = {0};
	const Sv_Error* failed = NULL;
	int keep = 0;
	if (!broken && !error) {
		int lock = saves_lock(c);
		if (lock>=0) {
			fd = openat(tmp_fd, part, O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
			failed = fd<0 ? &sv_e_games : sv_read(fd, &b, 1);
			if (!failed) {
				s = calloc(b.files.n+1, sizeof(Sv_State));
				failed = s ? sv_plan(&saves_card, &b, s) : &sv_e_memory;
				if (!failed) {
					pthread_mutex_lock(&fs);
					if (waiting[0]) unlinkat(tmp_fd, waiting, 0); // one at a time
					memcpy(waiting, part, sizeof(waiting));
					pthread_mutex_unlock(&fs);
					keep = 1;
					int same = 0, count = 0;
					for (int i=0; i<b.files.n; i++) if (!sv_rtc(b.files.f[i].path)) same += s[i].state==SV_SAME;
					addf(&out, "{\"id\":\"%s\",\"date\":\"%s\",\"count\":%d,\"same\":%d,\"files\":[", part, b.when, sv_count(&b.files), same);
					for (int i=0; i<b.files.n; i++) {
						if (sv_rtc(b.files.f[i].path) || s[i].state==SV_SAME) continue;
						addf(&out, "%s{\"n\":%d,\"state\":\"%s\",\"name\":", count++ ? "," : "", i, states[s[i].state]);
						add_json(&out, b.files.f[i].path);
						add(&out, "}", 1);
					}
					add(&out, "]}", 2);
				}
				sv_free_backup(&b);
			}
			if (fd>=0) close(fd);
			free(s);
			sv_unlock(lock); // before answering: the other side may be slow
			if (failed) fail_saves(c, failed);
			else json(c, 200, out.p, NULL);
			free(out.p);
		}
		say("done saved games");
	}
	else {
		if (error) fail_errno(c, error);
		else fail(c, 400, "incomplete");
		say("error %s", error==ENOSPC ? "The card is full" : "Copying stopped");
	}
	if (!keep) unlinkat(tmp_fd, part, 0);
	transfers--;
}

// the body: the numbers of the chosen files, with commas between
static void api_restore_go(Conn* c, const char* id) {
	if (c->length<0) { fail(c, 411, "length_required"); return; }
	if (c->length>SV_MAX_FILES*5) { fail(c, 400, "bad_request"); return; }
	char* body = calloc(1, c->length+1);
	unsigned char* pick = calloc(SV_MAX_FILES, 1);
	if (!body || !pick) { free(body); free(pick); fail(c, 500, "io_error"); return; }
	size_t have = c->got - c->body;
	if ((long long)have>c->length) have = c->length;
	memcpy(body, c->head+c->body, have);
	while ((long long)have<c->length) {
		ssize_t n = recv(c->fd, body+have, c->length-have, 0);
		if (n<=0) break;
		have += n;
	}
	int bad = (long long)have!=c->length;
	for (const char* p=body; *p && !bad; ) {
		int n = 0, digits = 0;
		for (; *p>='0' && *p<='9' && digits<5; p++, digits++) n = n*10 + *p-'0';
		if (!digits || n>=SV_MAX_FILES || (*p && (*p!=',' || !p[1]))) bad = 1;
		else { pick[n] = 1; p += *p==','; }
	}
	int lock = bad ? -1 : saves_lock(c);
	if (bad) fail(c, 400, "bad_request");
	else if (lock>=0) {
		int restored = 0, kept = 0, gone;
		const Sv_Error* failed = NULL;
		pthread_mutex_lock(&fs); // nothing is moved or deleted on the card meanwhile
		int fd = closing || !waiting[0] || strcmp(id, waiting) ? -1 : openat(tmp_fd, waiting, O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
		gone = fd<0;
		if (!gone) {
			transfers++;
			say("up 0 1 saved games"); // so that closing the screen asks first
			failed = sv_restore(&saves_card, fd, 0, pick, &restored, &kept);
			say("done saved games");
			transfers--;
			close(fd);
			if (!failed) {
				unlinkat(tmp_fd, waiting, 0);
				waiting[0] = '\0';
			}
		}
		pthread_mutex_unlock(&fs);
		sv_unlock(lock);
		if (gone) fail(c, 404, "gone");
		else if (failed) fail_saves(c, failed);
		else {
			char out[80];
			snprintf(out, sizeof(out), "{\"restored\":%d,\"kept\":%s}", restored, kept ? "true" : "false");
			json(c, 200, out, NULL);
		}
	}
	free(body);
	free(pick);
}

static void api_restore(Conn* c, int put, int post, int del) {
	char id[40] = "";
	if (put) { api_restore_send(c); return; }
	if (param(c->query, "id", id, sizeof(id))!=1) { fail(c, 400, "bad_request"); return; }
	if (post) api_restore_go(c, id);
	else if (del) {
		pthread_mutex_lock(&fs);
		if (waiting[0] && !strcmp(id, waiting)) { unlinkat(tmp_fd, waiting, 0); waiting[0] = '\0'; }
		pthread_mutex_unlock(&fs);
		json(c, 200, "{\"ok\":true}", NULL);
	}
	else fail(c, 405, "method");
}

///////////////////////////////
// signing in

static int signed_in(const char* cookie) {
	int ok = 0;
	for (const char* p=cookie; p && *p; ) {
		while (*p==' ' || *p==';') p++;
		const char* end = strchr(p, ';');
		if (!end) end = p+strlen(p);
		if (end-p==7+32 && !strncmp(p,"kidsui=",7)) {
			pthread_mutex_lock(&state);
			for (int i=0; i<SESSIONS; i++) if (tokens[i][0]) ok |= same_secret(tokens[i], p+7, 32);
			pthread_mutex_unlock(&state);
		}
		p = end;
	}
	return ok;
}
// tells the screen that someone signed in is here
static void seen(void) {
	pthread_mutex_lock(&state);
	int64_t now = now_ms();
	seen_at = now;
	if (!connected) { connected = 1; say("connected"); }
	if (now-active_at>=1000) { active_at = now; say("active"); }
	pthread_mutex_unlock(&state);
}
static void api_login(Conn* c) {
	if (c->length<0) { fail(c, 411, "length_required"); return; }
	if (c->length>16) { fail(c, 400, "bad_request"); return; }
	char body[17];
	size_t have = c->got - c->body;
	if ((long long)have>c->length) have = c->length;
	memcpy(body, c->head+c->body, have);
	while ((long long)have<c->length) {
		ssize_t n = recv(c->fd, body+have, c->length-have, 0);
		if (n<=0) return;
		have += n;
	}
	char cookie[128] = "";
	int status = 200;
	long long wait = 0;
	pthread_mutex_lock(&state);
	int64_t now = now_ms();
	if (now<locked_until) status = 429;
	else if (have!=4 || !same_secret(body, pin, 4)) {
		status = 401;
		if (++wrong_tries%5==0) { locked_until = now+30000; status = 429; }
	}
	else {
		random_hex(tokens[token_at]);
		snprintf(cookie, sizeof(cookie), "Set-Cookie: kidsui=%s; HttpOnly; SameSite=Strict; Path=/\r\n", tokens[token_at]);
		token_at = (token_at+1)%SESSIONS;
	}
	if (status==429) wait = (locked_until-now+999)/1000;
	pthread_mutex_unlock(&state);
	if (status==200) { seen(); json(c, 200, "{\"ok\":true}", cookie); }
	else if (status==429) fail_number(c, 429, "locked", "wait", wait);
	else fail(c, 401, "wrong_pin");
}

static void handle(Conn* c) {
	// only this address by its number, or a web page elsewhere could talk to us through a made-up name
	char with_port[64];
	snprintf(with_port, sizeof(with_port), "%s:%d", c->address, c->port);
	if (!c->host || (strcmp(c->host, c->address) && strcmp(c->host, with_port))) { fail(c, 403, "wrong_host"); return; }

	int get = !strcmp(c->method,"GET"), post = !strcmp(c->method,"POST"), put = !strcmp(c->method,"PUT"), del = !strcmp(c->method,"DELETE");
	if (strncmp(c->target,"/api/",5)) { // the page itself holds nothing about the card
		if (!get) fail(c, 405, "method");
		else if (!strcmp(c->target,"/")) reply(c, 200, "text/html; charset=utf-8", page_html, sizeof(page_html), NULL);
		else if (!strcmp(c->target,"/app.js")) reply(c, 200, "text/javascript; charset=utf-8", page_js, sizeof(page_js), NULL);
		else if (!strcmp(c->target,"/app.css")) reply(c, 200, "text/css; charset=utf-8", page_css, sizeof(page_css), NULL);
		else fail(c, 404, "not_found");
		return;
	}
	const char* what = c->target+5;
	int csrf = c->csrf && !strcmp(c->csrf,"1");
	if (!strcmp(what,"login")) {
		if (!post) fail(c, 405, "method");
		else if (!csrf) fail(c, 403, "forbidden");
		else api_login(c);
		return;
	}
	if (!signed_in(c->cookie)) { fail(c, 401, "unauthorized"); return; }
	if (!get && !csrf) { fail(c, 403, "forbidden"); return; }
	seen();
	if (!strcmp(what,"backup")) { if (get) api_backup(c); else fail(c, 405, "method"); return; } // no path in these
	if (!strcmp(what,"restore")) { api_restore(c, put, post, del); return; }
	Path p;
	if (!get_path(c, !strcmp(what,"move") ? "from" : "path", &p)) { fail(c, 400, "bad_path"); return; }
	if (!strcmp(what,"list") && get) api_list(c, &p);
	else if (!strcmp(what,"file") && get) api_download(c, &p);
	else if (!strcmp(what,"file") && put) api_upload(c, &p);
	else if (!strcmp(what,"folder") && post) api_folder(c, &p);
	else if (!strcmp(what,"move") && post) api_move(c, &p);
	else if (!strcmp(what,"item") && del) api_delete(c, &p);
	else fail(c, 404, "not_found");
}

///////////////////////////////
// running

static void* serve(void* arg) {
	Conn* c = arg;
	int status = read_request(c);
	if (!status) handle(c);
	else if (status>0) fail(c, status, "bad_request");
	finish_connection(c->fd, 5, 16*1024*1024);
	free(c);
	busy--;
	return NULL;
}
static void* refuse(void* arg) { // all places are taken
	int fd = (int)(intptr_t)arg;
	const char* body = "{\"error\":\"busy\"}";
	if (!send_head(fd, 503, "application/json", strlen(body), "Retry-After: 1\r\n")) send_all(fd, body, strlen(body));
	finish_connection(fd, 1, 65536);
	refusing--;
	return NULL;
}
static int start_thread(void* (*run)(void*), void* arg) {
	pthread_attr_t attr;
	pthread_t t;
	pthread_attr_init(&attr);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	pthread_attr_setstacksize(&attr, 1024*1024); // musl's own is too small
	int failed = pthread_create(&t, &attr, run, arg);
	pthread_attr_destroy(&attr);
	return !failed;
}
static void accept_one(int listener) {
	struct sockaddr_in local;
	socklen_t len = sizeof(local);
	int fd = accept4(listener, NULL, NULL, SOCK_CLOEXEC);
	if (fd<0) { if (errno!=EINTR) usleep(100000); return; }
	struct timeval t = {TIMEOUT,0};
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &t, sizeof(t));
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &t, sizeof(t));
	if (busy>=MAX_THREADS) {
		if (refusing<MAX_THREADS) {
			refusing++;
			if (start_thread(refuse, (void*)(intptr_t)fd)) return;
			refusing--;
		}
		close(fd);
		return;
	}
	Conn* c = calloc(1, sizeof(Conn));
	if (!c || getsockname(fd, (struct sockaddr*)&local, &len) || !inet_ntop(AF_INET, &local.sin_addr, c->address, sizeof(c->address))) {
		free(c);
		close(fd);
		return;
	}
	c->fd = fd;
	c->port = ntohs(local.sin_port);
	busy++;
	if (!start_thread(serve, c)) { busy--; free(c); close(fd); }
}

static void empty_tmp(void) { if (tmp_fd>=0) walk(tmp_fd, 0, 1, NULL, 0); }
static void leave(int code) {
	closing = 1;
	struct timespec t;
	clock_gettime(CLOCK_REALTIME, &t);
	t.tv_sec += 1;
	pthread_mutex_timedlock(&fs, &t); // kept, so nothing is put in place any more
	empty_tmp();
	unlinkat(root_fd, TMP_NAME, AT_REMOVEDIR);
	_exit(code);
}
static void on_signal(int n) { (void)n; if (write(signal_pipe[1], "x", 1)<0) {} }

static int listen_on(const char* address, int port) {
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(port) };
	if (inet_pton(AF_INET, address, &a.sin_addr)!=1) return -1;
	int fd = socket(AF_INET, SOCK_STREAM|SOCK_CLOEXEC, 0), one = 1;
	if (fd<0) return -1;
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	if (bind(fd, (struct sockaddr*)&a, sizeof(a)) || listen(fd, 16)) { close(fd); return -1; }
	return fd;
}

int main(int argc, char** argv) {
	const char* given = getenv("KIDSUI_PIN");
	if ((argc!=4 && argc!=6) || !given || strlen(given)!=4 || strspn(given,"0123456789")!=4) {
		fprintf(stderr, "usage: KIDSUI_PIN=<4 digits> %s <address> <port> <card root> [<system card> <model>]\n", argv[0]);
		return 2;
	}
	memcpy(pin, given, 4);
	unsetenv("KIDSUI_PIN");
	saves_card.card = argv[3];
	if (argc==6) { saves_card.system = argv[4]; saves_card.model = argv[5]; }

	// end with the menu, however it ends
	pid_t parent = getppid();
	prctl(PR_SET_PDEATHSIG, SIGKILL);
	if (getppid()!=parent) return 0;
	signal(SIGPIPE, SIG_IGN);
	if (pipe2(signal_pipe, O_CLOEXEC|O_NONBLOCK)) return 1;
	struct sigaction sa = { .sa_handler = on_signal };
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGHUP, &sa, NULL);
	fcntl(1, F_SETFL, fcntl(1, F_GETFL)|O_NONBLOCK);

	random_fd = open("/dev/urandom", O_RDONLY|O_CLOEXEC);
	root_fd = open(argv[3], O_RDONLY|O_DIRECTORY|O_CLOEXEC);
	if (random_fd<0 || root_fd<0) { say("error The card could not be read"); return 1; }
	int listener = listen_on(argv[1], atoi(argv[2]));
	if (listener<0) listener = listen_on(argv[1], 8080);
	if (listener<0) { say("error The network port is taken"); return 1; }
	// only now, so a second copy that cannot start leaves the first one's files alone
	mkdirat(root_fd, TMP_NAME, 0755);
	tmp_fd = open_dir(root_fd, TMP_NAME);
	if (tmp_fd<0) { // something else by that name: the name goes, what a link points to stays
		unlinkat(root_fd, TMP_NAME, 0);
		mkdirat(root_fd, TMP_NAME, 0755);
		tmp_fd = open_dir(root_fd, TMP_NAME);
	}
	if (tmp_fd<0) { say("error The card could not be written"); return 1; }
	empty_tmp();
	struct sockaddr_in bound;
	socklen_t len = sizeof(bound);
	getsockname(listener, (struct sockaddr*)&bound, &len);
	say("ready %d", ntohs(bound.sin_port));
	say("idle");

	while (1) {
		struct pollfd p[3] = { {0, POLLIN, 0}, {signal_pipe[0], POLLIN, 0}, {listener, POLLIN, 0} };
		if (poll(p, 3, 1000)<0) continue;
		if (p[0].revents) {
			char tmp[64];
			if (read(0, tmp, sizeof(tmp))<=0) leave(0);
		}
		if (p[1].revents) leave(0);
		if (p[2].revents) accept_one(listener);
		pthread_mutex_lock(&state);
		if (connected && !transfers && now_ms()-seen_at>5*60*1000) { connected = 0; say("idle"); }
		pthread_mutex_unlock(&state);
	}
}
