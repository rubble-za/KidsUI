// KidsUI stick check: writes down why the stick might snap. See kids_stick.c.
// usage: kidsui-stick.elf report <samples file> <report file> [root]
//        kidsui-stick.elf memory <report file> [root]
// Only reads: nothing but the report is ever opened for writing. root goes in front of every /proc, /sys and /dev path,
// for the tests. One line on stdout says how it went.
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#ifndef KIDSUI_VERSION
#define KIDSUI_VERSION "dev"
#endif
#define PATHLEN 4096

static const char* root = "";
static FILE* out;

///////////////////////////////
// small things

__attribute__((format(printf,3,4))) static int fmt(char* to, size_t cap, const char* format, ...) { // 1 when it fitted
	va_list a;
	va_start(a, format);
	int n = vsnprintf(to, cap, format, a);
	va_end(a);
	return n>=0 && (size_t)n<cap;
}
static void save(void) { // on the card now, so that a freeze shows how far it got
	if (fflush(out) || fsync(fileno(out))) {} // looked at once, at the end
}
__attribute__((format(printf,1,2))) static void say(const char* format, ...) {
	va_list a;
	va_start(a, format);
	vfprintf(out, format, a);
	va_end(a);
	fputc('\n', out);
}
static void heading(const char* title) {
	save();
	say("\n== %s ==", title);
}
static int full(char* to, const char* path) { return fmt(to, PATHLEN, "%s%s", root, path); }
static int open_ro(const char* path) {
	char p[PATHLEN];
	if (!full(p, path)) { errno = ENAMETOOLONG; return -1; }
	return open(p, O_RDONLY|O_NONBLOCK|O_CLOEXEC);
}
static FILE* read_ro(const char* path) {
	int fd = open_ro(path);
	if (fd<0) return NULL;
	FILE* f = fdopen(fd, "r");
	if (!f) close(fd);
	return f;
}
static int slurp(const char* path, void* to, int max) { // bytes read, -1 when it cannot be opened or read
	int fd = open_ro(path), n = 0;
	if (fd<0) return -1;
	while (n<max) {
		ssize_t r = read(fd, (char*)to+n, max-n);
		if (r<0 && !n) n = -1;
		if (r<=0) break;
		n += r;
	}
	close(fd);
	return n;
}
static void chomp(char* s) { s[strcspn(s, "\r\n")] = '\0'; }
static void printable(char* s) { for (; *s; s++) if ((unsigned char)*s<32 || *s==127) *s = '.'; }
static uint32_t u32at(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return v; }
static int32_t i32at(const uint8_t* p) { int32_t v; memcpy(&v, p, 4); return v; }

///////////////////////////////
// the system

static void copy_lines(const char* path, int max) {
	FILE* f = read_ro(path);
	if (!f) { say("%s: %s", path, errno==ENOENT ? "not there" : strerror(errno)); return; }
	char line[512];
	for (int i=0; i<max && fgets(line, sizeof(line), f); i++) {
		chomp(line);
		printable(line);
		say("%s: %s", path, line);
	}
	fclose(f);
}
static void openable(const char* path) {
	char p[PATHLEN];
	struct stat st;
	if (!full(p, path) || stat(p, &st)) { say("%s: %s", path, errno==ENOENT ? "not there" : strerror(errno)); return; }
	int fd = open_ro(path);
	say("%s: exists, %s, size %lld", path, fd<0 ? strerror(errno) : "can be opened", (long long)st.st_size);
	if (fd>=0) close(fd);
}
static void config(void) {
	static const char* names[] = {"DEVMEM","DEVKMEM","STRICT_DEVMEM","IO_STRICT_DEVMEM","PROC_KCORE","KALLSYMS","KALLSYMS_ALL",
		"RANDOMIZE_BASE","MODULES","MODULE_SIG","MODULE_SIG_FORCE","MODVERSIONS","MODULE_FORCE_LOAD","KPROBES","KPROBE_EVENTS",
		"DEBUG_FS","ARM64_VA_BITS","ARM64_PAGE_SHIFT","UNMAP_KERNEL_AT_EL0","DEBUG_RODATA","STRICT_KERNEL_RWX",
		"ARM64_SW_TTBR0_PAN","HARDENED_USERCOPY","HARDENED_USERCOPY_PAGESPAN"};
	char p[PATHLEN], command[PATHLEN+64], line[512];
	if (!full(p, "/proc/config.gz") || access(p, R_OK) || strchr(p, '\'')) { say("Kernel settings: /proc/config.gz is not there or cannot be read."); return; }
	if (!fmt(command, sizeof(command), "zcat '%s' 2>/dev/null", p)) return;
	FILE* f = popen(command, "r");
	if (!f) { say("Kernel settings: zcat did not start: %s", strerror(errno)); return; }
	int found = 0;
	for (int i=0; i<100000 && fgets(line, sizeof(line), f); i++) {
		chomp(line);
		const char* at = !strncmp(line, "CONFIG_", 7) ? line+7 : !strncmp(line, "# CONFIG_", 9) ? line+9 : NULL;
		if (!at) continue;
		for (size_t n=0; n<sizeof(names)/sizeof(names[0]); n++) {
			size_t len = strlen(names[n]);
			if (!strncmp(at, names[n], len) && (at[len]=='=' || at[len]==' ')) { say("%s", line); found++; break; }
		}
	}
	pclose(f);
	if (!found) say("Kernel settings: none of the ones looked for.");
}
static void memory_map(void) {
	char line[512];
	FILE* f = read_ro("/proc/iomem");
	if (!f) say("/proc/iomem: %s", errno==ENOENT ? "not there" : strerror(errno));
	else {
		for (int i=0; i<4000 && fgets(line, sizeof(line), f); i++) {
			chomp(line);
			printable(line);
			if (strstr(line, "System RAM") || strstr(line, "Kernel code") || strstr(line, "Kernel data") || strstr(line, "reserved")) say("%s", line);
		}
		fclose(f);
	}
	f = read_ro("/proc/kallsyms");
	if (!f) { say("/proc/kallsyms: %s", errno==ENOENT ? "not there" : strerror(errno)); return; }
	static const char* exact[] = {"_text","_sdata","_edata","__bss_start","__bss_stop","_end"};
	int shown = 0;
	for (int i=0; i<2000000 && shown<80 && fgets(line, sizeof(line), f); i++) {
		char name[200], type;
		unsigned long long address;
		if (sscanf(line, "%llx %c %199s", &address, &type, name)!=3) continue;
		int want = strstr(name, "joystick") || strstr(name, "joypad") || strstr(name, "adc_joy");
		for (int n=0; n<6; n++) want |= !strcmp(name, exact[n]);
		if (!want) continue;
		chomp(line);
		printable(line);
		say("%s", line);
		shown++;
	}
	fclose(f);
	if (!shown) say("/proc/kallsyms: none of the names looked for.");
}

///////////////////////////////
// input devices and their driver

#define BIT_SET(bits, i) ((bits)[(i)/8] & (1<<((i)%8)))
static int private_name(const char* s) { // a Bluetooth device is often called by its address, or after its owner
	if (strstr(s, "AVRCP")) return 1;
	for (; strlen(s)>=8; s++)
		if (isxdigit((unsigned char)s[0]) && isxdigit((unsigned char)s[1]) && s[2]==':' && isxdigit((unsigned char)s[3]) &&
			isxdigit((unsigned char)s[4]) && s[5]==':' && isxdigit((unsigned char)s[6]) && isxdigit((unsigned char)s[7])) return 1;
	return 0;
}
static void inputs(int* has_abs) { // 16 entries
	say("KidsUI itself sets fuzz to 0 on the stick's axes when it starts.");
	for (int n=0; n<16; n++) {
		char path[64], p[PATHLEN], name[256];
		struct stat st;
		has_abs[n] = 0;
		if (!fmt(path, sizeof(path), "/dev/input/event%d", n) || !full(p, path) || stat(p, &st)) continue;
		int fd = open_ro(path);
		if (fd<0) say("%s: %s", path, strerror(errno));
		memset(name, 0, sizeof(name));
		if (fd>=0 && ioctl(fd, EVIOCGNAME(sizeof(name)-1), name)>=0) {
			printable(name);
			say("%s: %s", path, private_name(name) ? "(a Bluetooth device, name left out)" : name);
			uint8_t types[EV_MAX/8+1] = {0}, axes[ABS_MAX/8+1] = {0};
			if (ioctl(fd, EVIOCGBIT(0, sizeof(types)), types)>=0 && BIT_SET(types, EV_ABS) && ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(axes)), axes)>=0) {
				int shown = 0;
				for (int a=0; a<=ABS_MAX && shown<16; a++) {
					struct input_absinfo i;
					if (!BIT_SET(axes, a)) continue;
					has_abs[n] = 1;
					shown++;
					if (ioctl(fd, EVIOCGABS(a), &i)<0) say("  axis %d: %s", a, strerror(errno));
					else say("  axis %d: value %d, min %d, max %d, fuzz %d, flat %d, resolution %d", a, i.value, i.minimum, i.maximum, i.fuzz, i.flat, i.resolution);
				}
			}
		}
		else {
			if (fd>=0) say("%s: not an input device that answers (%s)", path, strerror(errno));
			char caps[256] = "", sys[128];
			if (fmt(sys, sizeof(sys), "/sys/class/input/event%d/device/capabilities/abs", n) && slurp(sys, caps, sizeof(caps)-1)>0)
				has_abs[n] = strspn(caps, "0 \n")<strlen(caps);
		}
		if (fd>=0) close(fd);
	}
}

typedef char Name[128];
static int by_name(const void* a, const void* b) { return strcmp(a, b); }
static int list_dir(const char* path, Name* list, int max) {
	char p[PATHLEN];
	DIR* d = full(p, path) ? opendir(p) : NULL;
	if (!d) return -1;
	int n = 0;
	struct dirent* e;
	while (n<max && (e = readdir(d))) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
		if (fmt(list[n], sizeof(Name), "%s", e->d_name)) n++;
	}
	closedir(d);
	qsort(list, n, sizeof(Name), by_name);
	return n;
}
static int kind(const char* path, struct stat* st) { // the entry itself, not where a link leads
	char p[PATHLEN];
	return full(p, path) && !lstat(p, st) ? (int)(st->st_mode & S_IFMT) : 0;
}
// the names only: reading a file of a driver may do something
static void names_and_modes(const char* dir) {
	Name list[128];
	int n = list_dir(dir, list, 128);
	if (n<0) { say("  %s: %s", dir, strerror(errno)); return; }
	say("  files in %s:", dir);
	for (int i=0; i<n; i++) {
		char path[PATHLEN];
		struct stat st;
		if (!fmt(path, sizeof(path), "%s/%s", dir, list[i]) || kind(path, &st)!=S_IFREG) continue;
		say("    %s %04o", list[i], (unsigned)(st.st_mode & 07777));
	}
}
static void properties(const char* dir, const char* label, int deeper) {
	Name list[128];
	int n = list_dir(dir, list, 128);
	if (n<0) { say("  %s: %s", label, errno==ENOENT ? "not there" : strerror(errno)); return; }
	say("  %s:", label);
	for (int i=0; i<n; i++) {
		char path[PATHLEN];
		struct stat st;
		if (!strcmp(list[i], "phandle") || !strcmp(list[i], "linux,phandle")) continue;
		if (!fmt(path, sizeof(path), "%s/%s", dir, list[i]) || kind(path, &st)!=S_IFREG) continue;
		uint8_t b[65];
		int got = slurp(path, b, sizeof(b));
		if (got<0) { say("    %s: %s", list[i], strerror(errno)); continue; }
		int shown = got>64 ? 64 : got, text = shown>0 && b[0];
		char hex[64*2+1] = "", words[65] = "";
		for (int k=0; k<shown; k++) {
			snprintf(hex+k*2, 3, "%02x", b[k]);
			if (b[k] && (b[k]<32 || b[k]>126)) text = 0;
			words[k] = b[k] ? b[k] : ' ';
		}
		if (shown && b[shown-1]) text = 0; // a string ends in a zero
		say("    %s (size %lld%s): %s%s%s%s", list[i], (long long)st.st_size, got>64 ? ", the first 64 bytes" : "", hex,
			text ? "  \"" : "", text ? words : "", text ? "\"" : "");
	}
	for (int i=0; i<n && deeper; i++) {
		char path[PATHLEN], sub[PATHLEN];
		struct stat st;
		if (!fmt(path, sizeof(path), "%s/%s", dir, list[i]) || kind(path, &st)!=S_IFDIR) continue;
		if (fmt(sub, sizeof(sub), "%s/%s", label, list[i])) properties(path, sub, 0);
	}
}
static void driver(const int* has_abs) {
	int any = 0;
	for (int n=0; n<16; n++) {
		char dir[128], path[PATHLEN], p[PATHLEN], link[512];
		if (!has_abs[n] || !fmt(dir, sizeof(dir), "/sys/class/input/event%d/device/device", n)) continue;
		any = 1;
		say("event%d:", n);
		ssize_t len = fmt(path, sizeof(path), "%s/driver", dir) && full(p, path) ? readlink(p, link, sizeof(link)-1) : -1;
		if (len<0) say("  driver: not there");
		else {
			link[len] = '\0';
			char* base = strrchr(link, '/');
			say("  driver: %s", base ? base+1 : link);
		}
		names_and_modes(dir);
		if (len>=0) names_and_modes(path);
		if (fmt(path, sizeof(path), "%s/of_node", dir)) properties(path, "of_node", 1);
	}
	if (!any) say("No input device with an axis.");
}

///////////////////////////////
// the recorded stick

typedef struct Ev { long ms; int roll, axis, value; } Ev;
typedef struct Held { int value; long time; } Held;
typedef struct Stat { int rest, min, max, gap, left, median, stuck; } Stat;
#define MAX_EVENTS 200000

static int by_value(const void* a, const void* b) { int x = ((const Held*)a)->value, y = ((const Held*)b)->value; return (x>y)-(x<y); }
static int by_int(const void* a, const void* b) { int x = *(const int*)a, y = *(const int*)b; return (x>y)-(x<y); }

static int load(const char* file, Ev* ev, long* end) {
	int n = 0;
	long last = 0;
	*end = 0;
	int fd = open(file, O_RDONLY|O_NONBLOCK|O_CLOEXEC);
	FILE* f = fd<0 ? NULL : fdopen(fd, "r");
	if (!f) {
		say("The samples: %s", strerror(errno));
		if (fd>=0) close(fd);
		return 0;
	}
	char line[128], phase[8];
	while (n<MAX_EVENTS && fgets(line, sizeof(line), f)) {
		long ms;
		int axis, value;
		if (sscanf(line, "%7s %ld %d %d", phase, &ms, &axis, &value)!=4) continue;
		if (ms<last) ms = last;
		if (ms>1000000000) continue;
		if (!strcmp(phase, "end")) { *end = ms; break; }
		int roll = !strcmp(phase, "roll");
		if ((!roll && strcmp(phase, "rest")) || axis<0 || axis>3 || value<-1000000 || value>1000000) continue;
		last = ms;
		ev[n++] = (Ev){ms, roll, axis, value};
	}
	fclose(f);
	if (*end<last) *end = last;
	return n;
}
// how long the values after event i stayed as they were
static long lasted(const Ev* ev, int n, int i, long end) { return (i+1<n ? ev[i+1].ms : end) - ev[i].ms; }

// what it rests at: the value it held longest while the hands were off
static int rest_of(const Ev* ev, int n, long end, int axis, Held* held) {
	int v = 0, count = 0, first = 0, have = 0;
	for (int i=0; i<n; i++) {
		if (ev[i].axis==axis) {
			v = ev[i].value;
			if (!have) { first = v; have = 1; }
		}
		if (have && !ev[i].roll) held[count++] = (Held){v, lasted(ev, n, i, end)};
	}
	if (!count) return first;
	qsort(held, count, sizeof(Held), by_value);
	int best = held[0].value;
	long most = -1, sum = 0;
	for (int i=0; i<count; i++) {
		sum += held[i].time;
		if (i+1<count && held[i+1].value==held[i].value) continue;
		if (sum>most) { most = sum; best = held[i].value; }
		sum = 0;
	}
	return best;
}

static void stick(const char* file) {
	Ev* ev = malloc(MAX_EVENTS*sizeof(Ev));
	Held* held = malloc(MAX_EVENTS*sizeof(Held));
	int* firsts = malloc(MAX_EVENTS*sizeof(int));
	if (!ev || !held || !firsts) exit(1);
	long end;
	int n = load(file, ev, &end);

	// the stick that was rolled is the pair that moved more
	int v[4] = {0}, lo[4] = {0}, hi[4] = {0}, seen = 0;
	long roll_from = -1;
	for (int i=0; i<n; i++) {
		v[ev[i].axis] = ev[i].value;
		if (!ev[i].roll) continue;
		if (roll_from<0) roll_from = ev[i].ms;
		for (int a=0; a<4; a++) {
			lo[a] = seen && lo[a]<v[a] ? lo[a] : v[a];
			hi[a] = seen && hi[a]>v[a] ? hi[a] : v[a];
		}
		seen = 1;
	}
	int pair = (hi[2]-lo[2])+(hi[3]-lo[3]) > (hi[0]-lo[0])+(hi[1]-lo[1]) ? 2 : 0;
	long roll_time = roll_from<0 ? 0 : end-roll_from;

	Stat st[2];
	for (int k=0; k<2; k++) {
		int a = pair+k;
		Stat* s = &st[k];
		*s = (Stat){rest_of(ev, n, end, a, held), lo[a], hi[a], 0, 0, 0, 0};
		int at_rest = 1, count = 0;
		for (int i=0; i<n; i++) {
			if (ev[i].axis!=a) continue;
			int d = abs(ev[i].value - s->rest);
			if (d && (!s->gap || d<s->gap)) s->gap = d;
			if (ev[i].roll && at_rest && d) { s->left++; firsts[count++] = d; }
			at_rest = !d;
		}
		qsort(firsts, count, sizeof(int), by_int);
		if (count) s->median = firsts[count/2];
	}
	// how often it sat exactly at rest while the other axis was well away from its own
	for (int k=0; k<2; k++) {
		int a = pair+k, b = pair+1-k;
		int far = abs(hi[b]-st[1-k].rest), other = abs(lo[b]-st[1-k].rest);
		if (other>far) far = other;
		long away = 0, sat = 0;
		int now[4] = {0};
		for (int i=0; i<n; i++) {
			now[ev[i].axis] = ev[i].value;
			if (!ev[i].roll || 2*abs(now[b]-st[1-k].rest)<=far) continue;
			long t = lasted(ev, n, i, end);
			away += t;
			if (now[a]==st[k].rest) sat += t;
		}
		st[k].stuck = away>0 ? (int)(sat*100/away) : 0;
	}

	// Without a rest zone per axis an axis crosses its middle quickly while the stick goes round. With one it sits
	// exactly on it for a good part of the turn, or leaves it with a jump.
	const char* verdict = "smooth";
	for (int k=0; k<2; k++)
		if (st[k].stuck>=8 || (st[k].gap>=300 && st[k].left>=4)) verdict = "snaps";
	for (int k=0; k<2; k++)
		if (st[k].max-st[k].rest<1500 || st[k].rest-st[k].min<1500) verdict = "roll";
	if (roll_time<5000) verdict = "roll";

	say("%d movements recorded, rolled for %ld ms. Looked at the %s stick.", n, roll_time, pair ? "right" : "left");
	for (int k=0; k<2; k++) {
		Stat* s = &st[k];
		say("Axis %c (%s):", k ? 'B' : 'A', k ? "up and down" : "left and right");
		say("  rest %d: the value it held longest with hands off", s->rest);
		say("  min %d, max %d: how far it went while rolling", s->min, s->max);
		say("  gap %d: the smallest distance from rest of any other value", s->gap);
		say("  left rest %d times while rolling", s->left);
		say("  first step %d: the middle value of how far from rest it was right after leaving", s->median);
		say("  stuck %d%%: of the time the other axis was far out, how long this one sat exactly at rest", s->stuck);
	}
	say("Verdict: %s", !strcmp(verdict, "snaps") ? "the stick snaps" : !strcmp(verdict, "smooth") ? "no snapping seen" : "not rolled far or long enough to tell");

	say("\nThe samples. Columns: milliseconds, left and right, up and down.");
	int now[4] = {0}, moved = 0, began = 0, lines = 0;
	for (int i=0; i<n && lines<20000; i++) {
		now[ev[i].axis] = ev[i].value;
		moved |= ev[i].axis==pair || ev[i].axis==pair+1;
		if (ev[i].roll && !began) { say("-- the rest ends, rolling begins --"); began = 1; }
		if (i+1<n && ev[i+1].ms==ev[i].ms && ev[i+1].roll==ev[i].roll) continue;
		if (moved) { say("%ld %d %d", ev[i].ms, now[pair], now[pair+1]); lines++; }
		moved = 0;
	}
	printf("stick %s %d %d %d %d\n", verdict, st[0].stuck, st[1].stuck, st[0].gap, st[1].gap);
	free(ev);
	free(held);
	free(firsts);
}

///////////////////////////////
// the driver's table in memory. Reading the wrong physical address can hang the handheld, so every read goes through
// rd(), and rd() asks allowed()

typedef struct Range { uint64_t start, len; } Range;
typedef struct Seg { uint64_t vaddr, offset, len; } Seg;
typedef struct Src { int fd, kcore, nseg; uint64_t delta; Seg seg[256]; } Src;

#define MAX_RANGES 256
static Range ram[MAX_RANGES], no[MAX_RANGES], kcode, kdata;
static int nram, nno;

static int overlaps(uint64_t a, uint64_t alen, Range r) { return r.len && a<r.start+r.len && r.start<a+alen; }
static int allowed(uint64_t phys, uint64_t len) {
	if (!len || phys+len<phys) return 0;
	for (int i=0; i<nno; i++) if (overlaps(phys, len, no[i])) return 0;
	for (int i=0; i<nram; i++) if (phys>=ram[i].start && len<=ram[i].len && phys-ram[i].start<=ram[i].len-len) return 1;
	return 0;
}
// step: how much one pread asks for. The kernel's check on copies stops a program that reads across two of its objects
static int rd(const Src* s, uint64_t phys, void* to, size_t len, size_t step) {
	if (!allowed(phys, len)) { errno = EPERM; return 0; }
	uint64_t at = phys;
	if (s->kcore) {
		uint64_t v = phys + s->delta;
		int i = 0;
		while (i<s->nseg && !(v>=s->seg[i].vaddr && len<=s->seg[i].len && v-s->seg[i].vaddr<=s->seg[i].len-len)) i++;
		if (i==s->nseg) { errno = ENXIO; return 0; }
		at = s->seg[i].offset + (v - s->seg[i].vaddr);
	}
	for (size_t done=0; done<len;) {
		size_t want = len-done<step ? len-done : step;
		ssize_t r = pread(s->fd, (char*)to+done, want, (off_t)(at+done));
		if (!r) errno = EIO;
		if (r<=0) return 0;
		done += r;
	}
	return 1;
}
static void exclude(uint64_t start, uint64_t len) {
	if (!len) return;
	if (nno==MAX_RANGES) { nram = 0; say("Too many reserved ranges, so nothing is read."); return; }
	if (start+len<start) len = UINT64_MAX-start;
	no[nno++] = (Range){start, len};
}
static int memory_ranges(void) {
	FILE* f = read_ro("/proc/iomem");
	if (!f) { say("/proc/iomem: %s", strerror(errno)); return 0; }
	char line[512];
	int dropped = 0;
	for (int i=0; i<4000 && fgets(line, sizeof(line), f); i++) {
		chomp(line);
		int depth = (int)strspn(line, " "), at = 0;
		unsigned long long from, to;
		if (sscanf(line, "%llx-%llx : %n", &from, &to, &at)<2 || !at || to<=from) continue; // all zero without the right to see them
		Range r = {from, to-from+1};
		char* name = line+at;
		if (!depth && !strcmp(name, "System RAM")) {
			if (nram<MAX_RANGES) ram[nram++] = r;
		}
		else if (!strcmp(name, "Kernel code")) kcode = r;
		else if (!strcmp(name, "Kernel data")) kdata = r;
		else if (strcasestr(name, "reserved")) {
			if (nno<MAX_RANGES) no[nno++] = r;
			else dropped = 1;
		}
	}
	fclose(f);
	if (dropped) { say("Too many reserved ranges."); return 0; }
	return 1;
}
static uint64_t cells(const uint8_t* p, int n) { // big-endian
	uint64_t v = 0;
	for (int i=0; i<n*4; i++) v = v<<8 | p[i];
	return v;
}
static void device_tree(void) {
	const char* base = "/proc/device-tree/reserved-memory";
	Name list[200];
	int n = list_dir(base, list, 200), ac = 2, sc = 2;
	if (n<0) { say("No reserved-memory in the device tree (%s).", strerror(errno)); return; }
	char path[PATHLEN];
	uint8_t b[512];
	if (fmt(path, sizeof(path), "%s/#address-cells", base) && slurp(path, b, 4)==4) ac = (int)cells(b, 1);
	if (fmt(path, sizeof(path), "%s/#size-cells", base) && slurp(path, b, 4)==4) sc = (int)cells(b, 1);
	if (ac<1 || ac>2) ac = 2;
	if (sc<1 || sc>2) sc = 2;
	for (int i=0; i<n; i++) {
		struct stat st;
		if (!fmt(path, sizeof(path), "%s/%s", base, list[i]) || kind(path, &st)!=S_IFDIR) continue;
		if (!fmt(path, sizeof(path), "%s/%s/reg", base, list[i])) continue;
		int got = slurp(path, b, sizeof(b)), step = (ac+sc)*4;
		if (got<step) { say("reserved-memory %s: no fixed place", list[i]); continue; }
		for (int at=0; at+step<=got; at+=step) exclude(cells(b+at, ac), cells(b+at+ac*4, sc));
	}
}

// 1: found the map of memory, 0: not sure from the sizes, -1: do not use it
static int kcore_open(Src* s) {
	s->kcore = 1;
	s->nseg = 0;
	s->fd = open_ro("/proc/kcore");
	if (s->fd<0) { say("/proc/kcore: %s", strerror(errno)); return -1; }
	Elf64_Ehdr h;
	if (pread(s->fd, &h, sizeof(h), 0)!=(ssize_t)sizeof(h) || memcmp(h.e_ident, ELFMAG, SELFMAG) || h.e_ident[EI_CLASS]!=ELFCLASS64 ||
		h.e_phentsize<sizeof(Elf64_Phdr) || !h.e_phnum || h.e_phnum>1024 || h.e_phoff>(1<<20)) {
		say("/proc/kcore: not the kind of file expected");
		return -1;
	}
	for (int i=0; i<h.e_phnum && s->nseg<256; i++) {
		Elf64_Phdr p;
		if (pread(s->fd, &p, sizeof(p), (off_t)(h.e_phoff + (uint64_t)i*h.e_phentsize))!=(ssize_t)sizeof(p)) break;
		if (p.p_type!=PT_LOAD || p.p_vaddr+p.p_memsz<p.p_vaddr || p.p_offset>(1ULL<<62) || p.p_memsz>(1ULL<<62)) continue;
		s->seg[s->nseg++] = (Seg){p.p_vaddr, p.p_offset, p.p_memsz};
	}
	// the map of all memory: its parts are as large as the ranges of RAM
	int found = 0;
	for (int i=0; i<s->nseg; i++) for (int r=0; r<nram; r++) {
		Seg* g = &s->seg[i];
		uint64_t diff = g->len>ram[r].len ? g->len-ram[r].len : ram[r].len-g->len, delta = g->vaddr-ram[r].start;
		if (diff>=0x10000 || !(g->vaddr>>63) || (delta&0xfff)) continue;
		if (found && delta!=s->delta) { say("/proc/kcore: its parts do not agree on where memory is, so the usual places are tried"); return 0; }
		s->delta = delta;
		found = 1;
	}
	return found;
}
static const uint64_t bases[3] = {0xffffffc000000000ULL, 0xffff800000000000ULL, 0xffff000000000000ULL};
static uint64_t known_delta(int i) {
	uint64_t first = ram[0].start;
	for (int r=1; r<nram; r++) if (ram[r].start<first) first = ram[r].start;
	return bases[i] - (first & ~0x3fffffffULL);
}
static int kcore_guess(Src* s) { // no part of that size: one that holds the kernel's data where it usually is
	for (int d=0; d<3; d++) {
		uint64_t v = kdata.start + known_delta(d);
		for (int i=0; i<s->nseg; i++)
			if (v>=s->seg[i].vaddr && kdata.len<=s->seg[i].len && v-s->seg[i].vaddr<=s->seg[i].len-kdata.len) {
				s->delta = known_delta(d);
				return 1;
			}
	}
	say("/proc/kcore: the map of memory was not found in it");
	return 0;
}
static int read_data(const Src* s, uint8_t* data) { // 1 when it holds anything but zeros
	uint64_t got = 0;
	int any = 0;
	memset(data, 0, kdata.len);
	for (uint64_t at=0; at<kdata.len; at+=0x10000) {
		uint64_t len = kdata.len-at<0x10000 ? kdata.len-at : 0x10000;
		if (!rd(s, kdata.start+at, data+at, len, len)) { memset(data+at, 0, len); continue; }
		got += len;
		for (uint64_t i=0; i<len && !any; i++) any = data[at+i]!=0;
	}
	say("Read %llu of %llu bytes of the kernel's data%s.", (unsigned long long)got, (unsigned long long)kdata.len, any ? "" : ", all of it zero");
	return any;
}

// The table: a range of 4096 and -4096 per axis, the next one s bytes on. (The input core keeps -4096 before 4096.)
static int is_range(const uint8_t* p) { return i32at(p)==4096 && i32at(p+4)==-4096; }
static int pattern(const uint8_t* b, int* o, int* s) { // b: 0xC0 bytes
	for (int i=0; i<=0x20; i+=4) {
		if (!is_range(b+i)) continue;
		for (int k=0x18; k<=0x60; k+=4) if (is_range(b+i+k)) { *o = i; *s = k; return 1; }
	}
	return 0;
}

typedef struct Match { uint64_t phys; uint32_t loc; int o, s, table, expected; uint8_t b[0xC0]; } Match;
static Match matches[8];
static int nmatch;
static const int32_t want_rest[4] = {0x6f6,0x700,0x6f0,0x700}, want_1c[4] = {300,500,300,400}, want_channel[4] = {5,4,3,2};

static int records(const Match* m) { // how many can be read by name
	if (m->o!=8 || m->s!=0x28) return 0;
	int n = 0;
	while (n<4 && is_range(m->b+n*0x28+8)) n++;
	return n;
}
static int as_expected(const Match* m) {
	int n = records(m);
	for (int r=0; r<n; r++) {
		const uint8_t* p = m->b+r*0x28;
		if (i32at(p+4)!=want_channel[r] || i32at(p+0x10)!=want_rest[r] || i32at(p+0x14)!=2 || p[0x18]!=1 ||
			i32at(p+0x1c)!=want_1c[r] || i32at(p+0x20)!=450 || i32at(p+0x24)!=450) return 0;
	}
	return n>=2;
}
static void keep(uint64_t phys, uint32_t loc, int o, int s, int table, const uint8_t* b) {
	Match m = {phys, loc, o, s, table, 0, {0}};
	memcpy(m.b, b, 0xC0);
	m.expected = as_expected(&m);
	int at = -1;
	for (int i=0; i<nmatch; i++) if (matches[i].phys+matches[i].o==phys+o) { // the same table again
		if (matches[i].o==8 || o!=8) return;
		at = i;
	}
	if (at<0 && nmatch<8) at = nmatch++;
	for (int i=0; i<nmatch && at<0 && m.expected; i++) if (!matches[i].expected) at = i;
	if (at>=0) matches[at] = m;
}
static void search_data(const uint8_t* data) { // a table that is not on the heap
	for (uint64_t x=8; x+0xC0<=kdata.len; x+=4) {
		if (!is_range(data+x)) continue;
		for (int s=0x18; s<=0x60; s+=4) {
			if (!is_range(data+x+s)) continue;
			if (allowed(kdata.start+x-8, 0xC0)) keep(kdata.start+x-8, (uint32_t)(x-8), 8, s, 1, data+x-8);
			int n = 2;
			while (n<4 && x+(uint64_t)n*s+8<=kdata.len && is_range(data+x+(uint64_t)n*s)) n++;
			x += (uint64_t)(n-1)*s+4;
			break;
		}
	}
}
typedef struct Ptr { uint64_t phys; uint32_t loc; } Ptr;
static int by_ptr(const void* a, const void* b) {
	const Ptr* x = a; const Ptr* y = b;
	if (x->phys!=y->phys) return x->phys<y->phys ? -1 : 1;
	return (x->loc>y->loc)-(x->loc<y->loc);
}
#define MAX_PTRS 400000
static void search_pointers(const Src* s, const uint8_t* data) {
	Ptr* p = malloc(MAX_PTRS*sizeof(Ptr));
	if (!p) { say("Not enough free memory to go on."); return; }
	int n = 0, followed = 0;
	for (uint64_t at=(8-(kdata.start&7))&7; at+8<=kdata.len && n<MAX_PTRS; at+=8) {
		uint64_t v;
		memcpy(&v, data+at, 8);
		uint64_t phys = v - s->delta;
		if (!(v>>63) || (phys&7) || !allowed(phys, 0xC0) || overlaps(phys, 0xC0, kcode) || overlaps(phys, 0xC0, kdata)) continue;
		p[n++] = (Ptr){phys, (uint32_t)at};
	}
	if (n==MAX_PTRS) say("More pointers than are followed.");
	qsort(p, n, sizeof(Ptr), by_ptr);
	for (int i=0; i<n; i++) {
		if (i && p[i].phys==p[i-1].phys) continue;
		uint8_t b[0xC0];
		followed++;
		if (!rd(s, p[i].phys, b, 0x28, 8)) continue; // only as far as a first range can reach, then the rest
		int near = 0, o, stride;
		for (int k=0; k<=0x20; k+=4) near |= is_range(b+k);
		if (!near || !rd(s, p[i].phys+0x28, b+0x28, 0xC0-0x28, 8)) continue;
		if (pattern(b, &o, &stride)) keep(p[i].phys, p[i].loc, o, stride, 0, b);
	}
	say("Followed %d pointers.", followed);
	free(p);
}

static void show(const Match* m, const uint8_t* data) {
	say("\nFound at physical 0x%llx, first range at +0x%x, %#x bytes to the next.", (unsigned long long)m->phys, m->o, m->s);
	if (m->table) say("It is a static table in the kernel's data, at +0x%x.", m->loc);
	else {
		say("The pointer to it is at +0x%x in the kernel's data. Around it:", m->loc);
		for (int k=-16; k<=12; k+=4) {
			if (k>=0 && k<8) continue; // the pointer itself
			int64_t at = (int64_t)m->loc+k;
			if (at>=0 && (uint64_t)at+4<=kdata.len) say("  %+d: %u (0x%x)", k, u32at(data+at), u32at(data+at));
		}
	}
	for (int i=0; i<0xC0; i+=16) {
		char hex[16*3+1] = "";
		for (int k=0; k<16; k++) snprintf(hex+k*3, 4, " %02x", m->b[i+k]);
		say("  %02x:%s", i, hex);
	}
	for (int r=0; r<records(m); r++) {
		const uint8_t* p = m->b+r*0x28;
		const struct { const char* name; int at; int32_t want; int byte; } fields[] = {
			{"channel",0x04,want_channel[r],0}, {"highest",0x08,4096,0}, {"lowest",0x0c,-4096,0}, {"rest zone",0x10,want_rest[r],0},
			{"scale",0x14,2,0}, {"flag",0x18,1,1}, {"tuning 1",0x1c,want_1c[r],0}, {"tuning 2",0x20,450,0}, {"tuning 3",0x24,450,0}};
		say("Axis %d:", r);
		for (int f=0; f<9; f++) {
			int32_t got = fields[f].byte ? p[fields[f].at] : i32at(p+fields[f].at);
			if (got==fields[f].want) say("  %s %d, as expected", fields[f].name, got);
			else say("  %s %d, DIFFERENT, expected %d", fields[f].name, got, fields[f].want);
		}
	}
}

static const char* look(void) {
	if (!memory_ranges()) return "unreadable";
	if (!nram || !kdata.len || kdata.len>(64<<20)) {
		say("/proc/iomem does not say where the kernel's data is, so no memory is read.");
		return "unreadable";
	}
	device_tree();
	say("Never read:");
	for (int i=0; i<nno; i++) say("  0x%llx - 0x%llx", (unsigned long long)no[i].start, (unsigned long long)(no[i].start+no[i].len-1));
	if (!nno) say("  nothing is reserved");
	if (!nram) return "unreadable";
	uint8_t* data = malloc(kdata.len);
	if (!data) { say("Not enough free memory to go on."); return "unreadable"; }

	static Src src;
	say("Reading the kernel's data through /proc/kcore ...");
	save();
	int have = kcore_open(&src), ok = 0;
	if (!have) have = kcore_guess(&src);
	if (have>0) ok = read_data(&src, data);
	if (!ok) {
		if (src.fd>=0) close(src.fd);
		say("Reading the kernel's data through /dev/mem ...");
		save();
		src.kcore = 0;
		src.fd = open_ro("/dev/mem");
		if (src.fd<0) say("/dev/mem: %s", strerror(errno));
		else ok = read_data(&src, data);
	}
	if (!ok) {
		say("The kernel's memory could not be read.");
		if (src.fd>=0) close(src.fd);
		free(data);
		return "unreadable";
	}

	say("Looking in the kernel's data for a table ...");
	save();
	search_data(data);
	for (int d=0; d<(src.kcore ? 1 : 3); d++) {
		if (!src.kcore) src.delta = known_delta(d);
		say("Following pointers, with memory taken to start at 0x%llx ...", (unsigned long long)src.delta);
		save();
		int before = nmatch;
		search_pointers(&src, data);
		if (nmatch>before) break;
	}

	int expected = 0;
	for (int i=0; i<nmatch; i++) { show(&matches[i], data); expected |= matches[i].expected; }
	if (nmatch) {
		say("\nReading each once more ...");
		save();
		usleep(500000);
		Src mem = {0};
		mem.fd = src.kcore ? open_ro("/dev/mem") : -1;
		int mem_error = errno;
		for (int i=0; i<nmatch; i++) {
			Match* m = &matches[i];
			uint8_t b[0xC0];
			size_t part = records(m) ? (size_t)records(m)*0x28 : 0x28;
			if (!rd(&src, m->phys, b, 0xC0, 8)) say("0x%llx: %s", (unsigned long long)m->phys, strerror(errno));
			else say("0x%llx: half a second later %s", (unsigned long long)m->phys, memcmp(b, m->b, part) ? "it had changed" : "it was the same");
			if (!src.kcore) continue;
			if (mem.fd<0) say("  through /dev/mem: %s", strerror(mem_error));
			else if (!rd(&mem, m->phys, b, 0xC0, 8)) say("  through /dev/mem: %s", strerror(errno));
			else say("  through /dev/mem: %s", memcmp(b, m->b, part) ? "different" : "the same");
		}
		if (mem.fd>=0) close(mem.fd);
	}
	else say("No table was found.");
	close(src.fd);
	free(data);
	return expected ? "found" : nmatch ? "other" : "missing";
}

///////////////////////////////

static int finish(void) {
	save();
	int bad = ferror(out);
	bad = fclose(out) || bad;
	return bad ? 1 : 0;
}

int main(int argc, char** argv) {
	if (argc>=4 && argc<=5 && !strcmp(argv[1], "report")) {
		if (argc==5) root = argv[4];
		out = fopen(argv[3], "we");
		if (!out) { fprintf(stderr, "%s\n", strerror(errno)); return 1; }
		say("KidsUI stick check\nVersion %s\nOnly reads, changes nothing.", KIDSUI_VERSION);
		heading("System");
		copy_lines("/proc/version", 2);
		copy_lines("/proc/sys/kernel/kptr_restrict", 1);
		openable("/dev/mem");
		openable("/dev/kmem");
		openable("/proc/kcore");
		openable("/proc/kallsyms");
		openable("/proc/config.gz");
		openable("/proc/modules");
		config();
		heading("Memory map");
		memory_map();
		heading("Input devices");
		int has_abs[16];
		inputs(has_abs);
		heading("The driver's settings");
		driver(has_abs);
		heading("Stick");
		stick(argv[2]);
		return finish();
	}
	if (argc>=3 && argc<=4 && !strcmp(argv[1], "memory")) {
		if (argc==4) root = argv[3];
		out = fopen(argv[2], "ae");
		if (!out) { fprintf(stderr, "%s\n", strerror(errno)); return 1; }
		heading("The driver in memory");
		const char* result = look();
		say("Finished.");
		printf("memory %s\n", result);
		return finish();
	}
	fprintf(stderr, "usage: %s report <samples> <report> [root] | memory <report> [root]\n", argv[0]);
	return 2;
}
