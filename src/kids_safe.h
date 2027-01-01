// KidsUI: a save is written under another name and renamed into place, so a power cut leaves one of the two
#ifndef KIDS_SAFE_H
#define KIDS_SAFE_H

#include <stddef.h>

typedef int (*Safe_writer)(const char* path, const void* data, size_t size); // creates path and writes, 1 = good

// 1 = a regular file with exactly these bytes
int Safe_same(const char* path, const void* data, size_t size);
// writer NULL = plain bytes. shared: a folder on the same card, holds kidssave.new and the space set aside, kidsfree.1 to .4
// 1 = the new file is in place, 0 = the old one is as it was
int Safe_write(const char* path, const void* data, size_t size, Safe_writer writer, const char* shared);
// makes the reserve pieces that are missing, as far as there is room
void Safe_topUp(const char* shared);

#endif
