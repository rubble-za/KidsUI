// Runs src/kids_safe.c for test/test_safe.py and test/test_powercut.py. usage:
//   safe_driver write <path> <data file> <shared folder|-> [writer]   writer: wrap, bad or none (creates nothing)
//   safe_driver same <path> <data file> | topup <shared folder> | old <path> <data file> | odd <path>
// Ends with 0 for yes or done, 1 for no.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "../src/kids_safe.c"

static char* load(const char* path, size_t* size) {
	FILE* f = fopen(path, "rb");
	if (!f || fseek(f, 0, SEEK_END)) exit(3);
	*size = ftell(f);
	rewind(f);
	char* data = malloc(*size + 1);
	if (!data || fread(data, 1, *size, f) != *size) exit(3);
	fclose(f);
	return data;
}
// stands for the compressed format: writes something other than it is given, "Z" first
static int wrap_writer(const char* path, const void* data, size_t size) {
	FILE* f = fopen(path, "wb");
	if (!f) return 0;
	int good = fputc('Z', f) == 'Z' && fwrite(data, 1, size, f) == size;
	return (!fclose(f)) && good;
}
static int bad_writer(const char* path, const void* data, size_t size) {
	wrap_writer(path, data, size / 2);
	return 0;
}
static int none_writer(const char* path, const void* data, size_t size) {
	(void)path, (void)data, (void)size;
	return 1;
}

int main(int argc, char** argv) {
	const char* what = argc > 1 ? argv[1] : "";
	size_t size = 0;
	if (!strcmp(what, "topup") && argc == 3) {
		Safe_topUp(argv[2]);
		return 0;
	}
	if (!strcmp(what, "odd") && argc == 3) { // what has no room or no data
		char path[3000];
		memset(path, 'a', sizeof(path));
		path[0] = '/';
		path[sizeof(path) - 1] = 0;
		int none = !Safe_write(argv[2], "x", 1, NULL, NULL) && !Safe_write(NULL, "x", 1, NULL, "/tmp") && !Safe_write(argv[2], NULL, 1, NULL, "/tmp") &&
				   !Safe_write(path, "x", 1, NULL, "/tmp") && !Safe_same(NULL, "x", 1) && !Safe_same(argv[2], NULL, 0);
		Safe_topUp(NULL);
		return !none;
	}
	if (argc < 4) return 2;
	char* data = load(argv[3], &size);
	int result = 0;
	if (!strcmp(what, "same")) result = Safe_same(argv[2], data, size);
	else if (!strcmp(what, "write") && argc >= 5) {
		char beside[2000]; // "-": the folder of the save
		const char *shared = argv[4], *slash = strrchr(argv[2], '/');
		if (!strcmp(shared, "-")) {
			snprintf(beside, sizeof(beside), "%.*s", slash ? (int)(slash - argv[2]) : 1, slash ? argv[2] : ".");
			shared = beside;
		}
		const char* how = argc > 5 ? argv[5] : "";
		Safe_writer writer = !strcmp(how, "wrap") ? wrap_writer : !strcmp(how, "bad") ? bad_writer : !strcmp(how, "none") ? none_writer : NULL;
		result = Safe_write(argv[2], data, size, writer, shared);
	} else if (!strcmp(what, "old")) { // how the saves were written before: emptied first, then written
		int fd = open(argv[2], O_WRONLY | O_CREAT | O_TRUNC, 0644);
		result = fd >= 0 && write(fd, data, size) == (ssize_t)size;
		if (fd >= 0) close(fd);
		sync();
	}
	free(data);
	return !result;
}
