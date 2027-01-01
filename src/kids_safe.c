// KidsUI: power-cut safe saves. The card is FAT32 and turns read-only once the kernel finds it inconsistent, so the
// order of the steps matters. Plain C without SDL, also part of kidsui-saves.elf and of test/test_safe.py.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include "kids_safe.h"

#ifndef SAFE_PIECE // the tests use small ones
#define SAFE_PIECE (16 << 20) // four of them: 64 MB set aside for a full card
#define SAFE_CHUNK (1 << 20)
#define SAFE_PAUSE 50000	  // microseconds after each chunk, so the handheld stays responsive
#define SAFE_SPARE (8 << 20)  // left free by topUp, so a save at the same moment has room
#define SAFE_MARGIN (1 << 20) // free space beyond the save below which a piece is taken
#endif
#define SAFE_PIECES 4
// all in the one settings folder, with names of 8.3 small letters. A longer name is several entries in a FAT folder, and
// a power cut between two of its blocks could leave half a name there. A folder of their own would have to be made
// first, which cannot be ordered either
#define SAFE_TEMP "kidssave.new" // one name: only one game runs, and the next write replaces a leftover
#define SAFE_PART "kidsfree.new"
#define SAFE_PATH 1024

#ifdef KIDSUI_TEST
// KIDSUI_CRASH=n dies at the n-th step, KIDSUI_FAIL=<name>[:k] makes that operation fail, only the k-th time with :k
static int safe_hit(const char* name) {
	static int step, count;
	const char* crash = getenv("KIDSUI_CRASH");
	if (crash && ++step == atoi(crash)) raise(SIGKILL);
	const char* fail = getenv("KIDSUI_FAIL");
	if (!fail || !name) return 0;
	size_t n = strlen(name);
	if (strncmp(fail, name, n) || (fail[n] && fail[n] != ':')) return 0;
	count++;
	if (fail[n] && atoi(fail + n + 1) != count) return 0;
	errno = strcmp(name, "write") ? EIO : ENOSPC;
	return 1;
}
#else
static int safe_hit(const char* name) {
	(void)name;
	return 0;
}
#endif

static int safe_open(int dir, const char* name, int flags) {
	return safe_hit("open") ? -1 : openat(dir, name, flags | O_CLOEXEC, 0644);
}
static int safe_write_all(int fd, const char* data, size_t size) {
	while (size) {
		if (safe_hit("write")) return 0;
		ssize_t n = write(fd, data, size < SAFE_CHUNK ? size : SAFE_CHUNK);
		if (n < 0 && errno == EINTR) continue;
		if (n <= 0) return 0;
		data += n;
		size -= n;
	}
	return 1;
}
static int safe_sync_dir(int dir) {
	return !safe_hit("fsync_dir") && (!fsync(dir) || errno == EINVAL);
}
static int safe_sync_file(int fd) {
	return !safe_hit("fsync_file") && !fsync(fd);
}

// the entry leaves the card before its clusters are freed, which happens at the last close
static int safe_remove(int dir, const char* name) {
	safe_hit(NULL);
	int fd = openat(dir, name, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
	if (fd < 0 && errno == ENOENT) return 0;
	safe_hit(NULL);
	int removed = !unlinkat(dir, name, 0);
	if (removed) safe_sync_dir(dir);
	if (fd >= 0) close(fd);
	if (removed) safe_sync_dir(dir);
	return removed;
}

static long long safe_free(int dir) {
	struct statvfs v;
	return fstatvfs(dir, &v) ? -1 : (long long)v.f_bavail * (long long)v.f_frsize;
}

static void safe_piece_name(char name[32], int i) {
	snprintf(name, 32, "kidsfree.%d", i);
}
static int safe_whole_piece(int dir, const char* name) {
	struct stat st;
	return !fstatat(dir, name, &st, 0) && S_ISREG(st.st_mode) && st.st_size == SAFE_PIECE;
}
// gives one piece back to the card, 0 = there is none
static int safe_take(int dir) {
	for (int i = SAFE_PIECES; i >= 1; i--) {
		char name[32];
		safe_piece_name(name, i);
		if (safe_whole_piece(dir, name)) return safe_remove(dir, name);
	}
	return 0;
}

int Safe_same(const char* path, const void* data, size_t size) {
	if (!path || !data) return 0;
	int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
	if (fd < 0) return 0;
	struct stat st;
	int same = !fstat(fd, &st) && S_ISREG(st.st_mode) && (size_t)st.st_size == size;
	const char* want = data;
	while (same && size) {
		char got[16384];
		ssize_t n = read(fd, got, size < sizeof(got) ? size : sizeof(got));
		if (n < 0 && errno == EINTR) continue;
		same = n > 0 && !memcmp(got, want, n);
		if (same) {
			want += n;
			size -= n;
		}
	}
	close(fd);
	return same;
}

// the new content under the temp name and safely on the card. Returns it open, or -1
static int safe_put(int dir, const char* temp, const void* data, size_t size, Safe_writer writer) {
	int fd;
	if (writer) {
		safe_hit(NULL);
		if (writer(temp, data, size) != 1) return -1;
	} else {
		fd = safe_open(dir, SAFE_TEMP, O_CREAT | O_EXCL | O_WRONLY);
		if (fd < 0) return -1;
		if (!safe_write_all(fd, data, size)) {
			close(fd);
			return -1;
		}
		if (safe_hit("close")) {
			close(fd);
			return -1;
		}
		if (close(fd)) return -1;
	}
	fd = safe_open(dir, SAFE_TEMP, O_RDWR);
	if (fd < 0) return -1;
	// the folder first: on FAT an fsync of a file writes its entry before the allocation table, one of the folder
	// writes the table alone. So an entry never points at clusters the table calls free: deleting such a file later
	// would make the kernel set the card read-only
	if (!safe_sync_dir(dir) || !safe_sync_file(fd)) {
		close(fd);
		return -1;
	}
	return fd;
}

// moves the temp over the save. 1 = done and on the card, 0 = done but maybe not on the card yet, -1 = not done
static int safe_place(int box, int dir, const char* name, int fd) {
	// held open, so its clusters stay taken until the new file is surely in place
	int old = safe_open(dir, name, O_RDONLY | O_NONBLOCK);
	if (old < 0 && errno != ENOENT) return -1;
	if (safe_hit("rename") || renameat(box, SAFE_TEMP, dir, name)) {
		if (old >= 0) close(old);
		return -1;
	}
	int good = safe_sync_dir(box); // the temp's entry goes
	good &= safe_sync_dir(dir);	   // a new name gets its entry, still empty
	good &= safe_sync_file(fd);	   // then the save's entry points to the new content
	safe_hit(NULL);
	if (old >= 0) close(old); // and only now are the old clusters freed
	good &= safe_sync_dir(dir);
	safe_hit(NULL);
	return good;
}

int Safe_write(const char* path, const void* data, size_t size, Safe_writer writer, const char* shared) {
	if (!path || !data || !shared) return 0;
	char folder[SAFE_PATH], temp[SAFE_PATH];
	const char* slash = strrchr(path, '/');
	const char* name = slash ? slash + 1 : path;
	int len = slash ? (int)(slash - path) : 0;
	if (!*name || snprintf(folder, sizeof(folder), "%.*s", len ? len : 1, len ? path : slash ? "/" : ".") >= (int)sizeof(folder) ||
		snprintf(temp, sizeof(temp), "%s/%s", shared, SAFE_TEMP) >= (int)sizeof(temp))
		return 0;
	int dir = safe_open(AT_FDCWD, folder, O_RDONLY | O_DIRECTORY);
	if (dir < 0) return 0;
	int box = safe_open(AT_FDCWD, shared, O_RDONLY | O_DIRECTORY);
	if (box < 0) {
		close(dir);
		return 0;
	}
	safe_remove(box, SAFE_TEMP);

	int fd = safe_put(box, temp, data, size, writer);
	if (fd < 0) { // a full card? Then the reserve makes room, and one more try
		safe_remove(box, SAFE_TEMP);
		long long need = (long long)size + SAFE_MARGIN, space = safe_free(box);
		int taken = 0;
		while (space >= 0 && space < need && safe_take(box)) {
			taken = 1;
			space = safe_free(box);
		}
		if (taken) fd = safe_put(box, temp, data, size, writer);
	}
	int good = fd >= 0 ? safe_place(box, dir, name, fd) : -1;
	if (fd >= 0) close(fd);
	if (good < 0) safe_remove(box, SAFE_TEMP); // nothing was renamed
	close(box);
	close(dir);
	return good == 1;
}

// one piece of zeros, written as SAFE_PART and renamed when whole. 0 = it failed
static int safe_make_piece(int dir, const char* name) {
	static const char zeros[SAFE_CHUNK];
	int fd = safe_open(dir, SAFE_PART, O_CREAT | O_EXCL | O_WRONLY);
	if (fd < 0) return 0;
	int good = 1;
	for (long long at = 0; good && at < SAFE_PIECE; at += SAFE_CHUNK) {
		size_t n = SAFE_PIECE - at < SAFE_CHUNK ? SAFE_PIECE - at : SAFE_CHUNK;
		good = safe_write_all(fd, zeros, n);
		// only the data: fdatasync would write the entry before the allocation table
		if (good) sync_file_range(fd, at, n, SYNC_FILE_RANGE_WAIT_BEFORE | SYNC_FILE_RANGE_WRITE | SYNC_FILE_RANGE_WAIT_AFTER);
		if (SAFE_PAUSE) usleep(SAFE_PAUSE);
	}
	good = good && safe_sync_dir(dir) && safe_sync_file(fd);
	good = good && !safe_hit("rename") && !renameat(dir, SAFE_PART, dir, name);
	good = good && safe_sync_dir(dir) && safe_sync_file(fd);
	safe_hit(NULL);
	close(fd);
	return good;
}

void Safe_topUp(const char* shared) {
	if (!shared) return;
	int dir = open(shared, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (dir < 0) return;
	if (!flock(dir, LOCK_EX | LOCK_NB)) { // busy: another one is at it
		safe_remove(dir, SAFE_PART);
		for (int i = 1; i <= SAFE_PIECES; i++) {
			char name[32];
			safe_piece_name(name, i);
			if (safe_whole_piece(dir, name)) continue;
			safe_remove(dir, name); // the wrong size
			if (safe_free(dir) < (long long)SAFE_PIECE + SAFE_SPARE) continue;
			if (!safe_make_piece(dir, name)) {
				safe_remove(dir, SAFE_PART);
				break;
			}
		}
	}
	close(dir);
}
