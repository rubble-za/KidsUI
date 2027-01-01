// KidsUI stick check and smooth stick. See kids_stick.c.
// usage: kidsui-stick.elf report <samples file> <report file> [root]
//        kidsui-stick.elf memory <report file> [root]
//        kidsui-stick.elf fix <state file> [root]
//        kidsui-stick.elf unfix <state file> [root]
// report and memory only read: nothing but the report is opened for writing.
// fix takes the rest zone per axis out of the joystick driver, which is what makes the stick snap to straight directions.
// unfix puts it back. Only these two open /dev/mem for writing, and only once the driver's table matched in every value.
// It is two numbers in memory, so switching off undoes it. root goes in front of every /proc, /sys and /dev path,
// for the tests. report and memory say how it went in one line on stdout, fix and unfix end their log with it.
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
// The driver of the RG40XX V, one record per axis. Every 20 ms, for records 2 and 3 only (the stick, 0 and 1 are not used):
// reading * scale - middle, made 0 when smaller than the rest zone, then stretched up and down by a percentage.
// The middle is measured when the system opens the stick, so it differs at every start. NEVER write it: the stick would
// run to one side. The rest zone is the one that makes it snap
#define AXES 4
#define FIRST 2 // the first record that is used
#define MIDDLE 0x10
#define ZONE 0x1c
static const struct { int at; const char* name; } fields[] = {{0,"first number"}, {4,"axis code"}, {8,"highest"}, {0xc,"lowest"},
	{MIDDLE,"middle"}, {0x14,"scale"}, {0x18,"flag"}, {ZONE,"rest zone"}, {0x20,"stretch up"}, {0x24,"stretch down"}};
#define NFIELDS (int)(sizeof(fields)/sizeof(fields[0]))
static const int32_t stock_zone = 300, no_zone = 1;
static int32_t field(const uint8_t* record, int f) { return fields[f].at==0x18 ? record[0x18] : i32at(record+fields[f].at); }
static void wanted(int r, int f, int32_t* from, int32_t* to) { // what a field may hold, a changed rest zone aside
	static const int32_t codes[AXES] = {5,4,3,2}, fixed[NFIELDS] = {0,0,4096,-4096,0,2,1,300,300,300};
	*from = *to = fields[f].at==4 ? codes[r] : fixed[f];
	if (fields[f].at!=MIDDLE) return;
	*from = r<FIRST ? r ? 1792 : 1782 : 400; // only the two of the stick are measured
	*to = r<FIRST ? *from : 3200;
}
static int field_fits(const uint8_t* record, int r, int f) {
	int32_t got = field(record, f), from, to;
	wanted(r, f, &from, &to);
	return (got>=from && got<=to) || (r>=FIRST && fields[f].at==ZONE && got==no_zone);
}

static int records(const Match* m) { // how many can be read by name
	if (m->o!=8 || m->s!=0x28) return 0;
	int n = 0;
	while (n<4 && is_range(m->b+n*0x28+8)) n++;
	return n;
}
// 1: everything as expected, 2: as KidsUI left it, both rest zones 1, 3: only one of them, 0: not this driver
static int fits(const uint8_t* b) { // b: 0xC0 bytes
	int stock = 1, ones = 1;
	for (int r=0; r<AXES; r++) {
		for (int f=0; f<NFIELDS; f++) if (!field_fits(b+r*0x28, r, f)) return 0;
		if (r<FIRST) continue;
		stock &= i32at(b+r*0x28+ZONE)==stock_zone;
		ones &= i32at(b+r*0x28+ZONE)==no_zone;
	}
	if (is_range(b+AXES*0x28+8)) return 0; // a fifth one
	return stock ? 1 : ones ? 2 : 3;
}

// What fix and unfix may write to: also the count of axes 12 bytes in front of a pointer to it, and no second table like it
static const uint8_t* looked; // the kernel's data
static uint64_t ours;
static uint8_t ours_b[0xA0];
static int nours;
static int counted(uint64_t phys, uint64_t delta) { // one pointer with the count is enough, others to the same table do no harm
	for (uint64_t at=(8-(kdata.start&7))&7; at+8<=kdata.len; at+=8) {
		uint64_t v;
		memcpy(&v, looked+at, 8);
		if (v-delta==phys && at>=12 && u32at(looked+at-12)==AXES) return 1;
	}
	return 0;
}
static void keep(uint64_t phys, uint32_t loc, int o, int s, int table, const uint8_t* b, uint64_t delta) {
	if (!table && o==8 && s==0x28 && fits(b) && counted(phys, delta) && (!nours || phys!=ours)) {
		if (!nours) { ours = phys; memcpy(ours_b, b, sizeof(ours_b)); }
		if (nours<2) nours++;
	}
	Match m = {phys, loc, o, s, table, 0, {0}};
	memcpy(m.b, b, 0xC0);
	m.expected = o==8 && s==0x28 ? fits(b) : 0;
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
			if (allowed(kdata.start+x-8, 0xC0)) keep(kdata.start+x-8, (uint32_t)(x-8), 8, s, 1, data+x-8, 0);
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
		if (pattern(b, &o, &stride)) keep(p[i].phys, p[i].loc, o, stride, 0, b, s->delta);
	}
	say("Followed %d pointers.", followed);
	free(p);
}

static void show_bytes(const Match* m) {
	for (int i=0; i<0xC0; i+=16) {
		char hex[16*3+1] = "";
		for (int k=0; k<16; k++) snprintf(hex+k*3, 4, " %02x", m->b[i+k]);
		say("  %02x:%s", i, hex);
	}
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
	show_bytes(m);
	for (int r=0; r<records(m); r++) {
		const uint8_t* p = m->b+r*0x28;
		say("Axis %d:", r);
		for (int f=1; f<NFIELDS; f++) {
			int32_t got = field(p, f), from, to;
			wanted(r, f, &from, &to);
			if (got>=from && got<=to) say("  %s %d, as expected", fields[f].name, got);
			else if (field_fits(p, r, f)) say("  %s %d, changed by KidsUI", fields[f].name, got);
			else if (from==to) say("  %s %d, DIFFERENT, expected %d", fields[f].name, got, from);
			else say("  %s %d, DIFFERENT, expected %d to %d", fields[f].name, got, from, to);
		}
	}
}

// works out what may be read and makes room for the kernel's data. NULL when there is nothing to look at
static uint8_t* prepare(void) {
	if (!memory_ranges()) return NULL;
	if (!nram || !kdata.len || kdata.len>(64<<20)) {
		say("/proc/iomem does not say where the kernel's data is, so no memory is read.");
		return NULL;
	}
	device_tree();
	say("Never read:");
	for (int i=0; i<nno; i++) say("  0x%llx - 0x%llx", (unsigned long long)no[i].start, (unsigned long long)(no[i].start+no[i].len-1));
	if (!nno) say("  nothing is reserved");
	if (!nram) return NULL;
	uint8_t* data = malloc(kdata.len);
	if (!data) say("Not enough free memory to go on.");
	return data;
}
static void find_tables(Src* src, const uint8_t* data) {
	looked = data;
	say("Looking in the kernel's data for a table ...");
	save();
	search_data(data);
	for (int d=0; d<(src->kcore ? 1 : 3); d++) {
		if (!src->kcore) src->delta = known_delta(d);
		say("Following pointers, with memory taken to start at 0x%llx ...", (unsigned long long)src->delta);
		save();
		int before = nmatch;
		search_pointers(src, data);
		if (nmatch>before) break;
	}
}

// for the log: what keeps a table from being the one fits() and keep() accept. Decides nothing
static void explain(const Match* m, const uint8_t* data, uint64_t delta) {
	if (m->table) { say("Smooth stick: not used, it is a static table."); return; }
	if (m->o!=8 || m->s!=0x28) { say("Smooth stick: not used, its records are laid out differently."); return; }
	int wrong = 0;
	for (int r=0; r<4; r++) {
		const uint8_t* p = m->b+r*0x28;
		for (int f=0; f<NFIELDS; f++) {
			if (field_fits(p, r, f)) continue;
			int32_t from, to;
			wanted(r, f, &from, &to);
			say("Smooth stick: axis %d has %d as %s, at +0x%02x, expected %d%s", r, field(p, f), fields[f].name, fields[f].at, from, from<to ? " or more" : "");
			wrong = 1;
		}
	}
	if (is_range(m->b+4*0x28+8)) { say("Smooth stick: there is a fifth record."); wrong = 1; }
	int shown = 0, right = 0;
	for (uint64_t at=(8-(kdata.start&7))&7; at+8<=kdata.len && shown<16; at+=8) {
		uint64_t v;
		memcpy(&v, data+at, 8);
		if (v-delta!=m->phys) continue;
		uint32_t count = at>=12 ? u32at(data+at-12) : 0;
		say("Smooth stick: a pointer to it at +0x%llx, with %u in front", (unsigned long long)at, count);
		shown++;
		right |= count==AXES;
	}
	if (!right && shown<16) { say("Smooth stick: none of them has %d in front.", AXES); wrong = 1; }
	if (!wrong) say("Smooth stick: this table is as expected.");
}

static const char* look(void) {
	uint8_t* data = prepare();
	if (!data) return "unreadable";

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

	find_tables(&src, data);

	int expected = 0, fixed = 0;
	for (int i=0; i<nmatch; i++) { show(&matches[i], data); explain(&matches[i], data, src.delta); expected |= matches[i].expected==1; fixed |= matches[i].expected>1; }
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
	return expected ? "found" : fixed ? "fixed" : nmatch ? "other" : "missing";
}

///////////////////////////////
// fix and unfix: the rest zones of the driver's table. The log is on stdout

static int write_fd = -1;
static uint64_t may_write[AXES-FIRST]; // the rest zones of the table that matched, nothing else

// the only thing that writes to memory
static int wr32(const Src* s, uint64_t phys, int32_t value) {
	int i = 0;
	while (i<AXES-FIRST && may_write[i]!=phys) i++;
	if (i==AXES-FIRST || (phys&3) || !allowed(phys, 4)) return 0;
	if (pwrite(write_fd, &value, 4, (off_t)phys)!=4) return 0;
	int32_t back = 0;
	return rd(s, phys, &back, 4, 4) && back==value;
}
static int write_zones(const Src* s, int32_t to) { // both are tried
	int ok = 1;
	for (int i=0; i<AXES-FIRST; i++) if (!wr32(s, may_write[i], to)) ok = 0;
	return ok;
}
static int zones_are(int32_t to) { // as they were when the table was found
	for (int r=FIRST; r<AXES; r++) if (i32at(ours_b+r*0x28+ZONE)!=to) return 0;
	return 1;
}

// 1 when the rest zones are now to and nothing else changed. When it goes wrong the driver's own are put back
static int change(const Src* s, int32_t to) {
	char p[PATHLEN];
	write_fd = full(p, "/dev/mem") ? open(p, O_WRONLY|O_CLOEXEC) : -1;
	if (write_fd<0) { say("/dev/mem cannot be written: %s", strerror(errno)); return 0; }
	uint8_t now[0xA0], after[0xA0];
	int ok = 0;
	if (!rd(s, ours, now, sizeof(now), 8) || memcmp(now, ours_b, sizeof(now))) say("The table changed, so nothing is written.");
	else {
		for (int r=FIRST; r<AXES; r++) {
			may_write[r-FIRST] = ours + r*0x28 + ZONE;
			memcpy(now+r*0x28+ZONE, &to, 4); // what it has to look like afterwards
		}
		ok = write_zones(s, to);
		if (ok) {
			usleep(200000); // the driver reads the stick every 20 ms
			ok = rd(s, ours, after, sizeof(after), 8) && !memcmp(after, now, sizeof(after));
		}
		if (!ok) {
			say("That did not work, so the driver's own rest zones are put back.");
			if (write_zones(s, stock_zone)) ok = to==stock_zone;
		}
	}
	close(write_fd);
	write_fd = -1;
	return ok;
}

// 1 when exactly one table in memory is this driver's. Only /dev/mem, the same that is written
static int find(Src* s) {
	uint8_t* data = prepare();
	if (!data) return 0;
	s->kcore = 0;
	s->fd = open_ro("/dev/mem");
	if (s->fd<0) say("/dev/mem: %s", strerror(errno));
	else if (read_data(s, data)) find_tables(s, data);
	for (int i=0; i<nmatch; i++) {
		say("A table at physical 0x%llx%s", (unsigned long long)matches[i].phys, matches[i].table ? ", static" : "");
		show_bytes(&matches[i]);
		explain(&matches[i], data, s->delta);
	}
	free(data);
	looked = NULL;
	say("Tables of this driver: %s.", !nours ? "none" : nours==1 ? "one" : "more than one");
	return nours==1;
}

static void sync_folder(const char* path) { // the folder the file is in
	char folder[PATHLEN];
	const char* slash = strrchr(path, '/');
	int fd = fmt(folder, sizeof(folder), "%.*s", slash ? (int)(slash-path+1) : 1, slash ? path : ".") ?
		open(folder, O_RDONLY|O_DIRECTORY|O_CLOEXEC) : -1;
	if (fd<0 || fsync(fd)) sync(); // not every kind of card format can do a folder by itself
	if (fd>=0) close(fd);
}
static int write_state(const char* path, const char* text) { // 1 when it is on the card
	int fd = open(path, O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC, 0644);
	if (fd<0) return 0;
	size_t n = strlen(text);
	int ok = write(fd, text, n)==(ssize_t)n && write(fd, "\n", 1)==1;
	if (fsync(fd)) ok = 0;
	if (close(fd)) ok = 0;
	if (ok) sync_folder(path);
	return ok;
}
static int read_state(const char* path, char* line, int max) { // 1: read, 0: there is none, -1: cannot tell
	int fd = open(path, O_RDONLY|O_NONBLOCK|O_CLOEXEC);
	if (fd<0) return errno==ENOENT ? 0 : -1;
	ssize_t n = read(fd, line, max-1);
	close(fd);
	if (n<0) return -1;
	line[n] = '\0';
	chomp(line);
	return 1;
}
static void kernel(char* to, int max) { // the first line of /proc/version
	int n = slurp("/proc/version", to, max-1);
	to[n<0 ? 0 : n] = '\0';
	chomp(to);
}

// state: one line that says why the next start should leave the stick alone. No file: go ahead
static const char* fix(const char* state) {
	char line[600], version[512] = KIDSUI_VERSION " "; // another KidsUI or another kernel is worth a new look
	size_t own = strlen(version);
	kernel(version+own, (int)(sizeof(version)-own));
	int got = read_state(state, line, sizeof(line));
	if (got) {
		const char* why = got<0 ? "the state file cannot be read" :
			!strcmp(line, "trying") ? "an earlier attempt did not finish" :
			!strcmp(line, "off") ? "switched off" :
			!strcmp(line, "failed") ? "it did not work before" :
			strncmp(line, "other ", 6) ? "the state file says something unknown" :
			!strcmp(line+6, version) ? "not this driver" : NULL;
		if (why) { say("fix skipped %s", why); return NULL; }
	}
	// there until the end: a handheld that freezes on the way is not tried again
	if (!write_state(state, "trying")) {
		say("The state file cannot be written, so nothing is changed.");
		return "fix failed";
	}
	save();
	static Src src;
	const char* result = !find(&src) ? "fix other" : zones_are(no_zone) || change(&src, no_zone) ? "fix on" : "fix failed";
	if (!strcmp(result, "fix on")) {
		if (unlink(state)) say("The state file could not be removed.");
		sync_folder(state);
	}
	else {
		if (!strcmp(result, "fix other")) snprintf(line, sizeof(line), "other %s", version);
		else snprintf(line, sizeof(line), "failed");
		if (!write_state(state, line)) say("The state file could not be written.");
	}
	return result;
}
static const char* unfix(const char* state) {
	static Src src;
	int ok = 1;
	if (find(&src) && !zones_are(stock_zone)) ok = change(&src, stock_zone);
	if (!write_state(state, "off")) {
		say("The state file could not be written.");
		ok = 0;
	}
	return ok ? "fix off" : "fix failed";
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
	if (argc>=3 && argc<=4 && (!strcmp(argv[1], "fix") || !strcmp(argv[1], "unfix"))) {
		if (argc==4) root = argv[3];
		out = stdout;
		const char* result = !strcmp(argv[1], "fix") ? fix(argv[2]) : unfix(argv[2]);
		if (result) say("%s", result);
		return fflush(out) ? 1 : 0;
	}
	fprintf(stderr, "usage: %s report <samples> <report> [root] | memory <report> [root] | fix|unfix <state file> [root]\n", argv[0]);
	return 2;
}
