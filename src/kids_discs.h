// KidsUI: one entry per disc game in the game list. All names are matched without regard to case, as FAT32 does
#ifndef KIDS_DISCS_H
#define KIDS_DISCS_H

#define DISCS_PATH 256 // NextUI's length of a path, and of the lines in an .m3u

// an .m3u line as it should be read: no byte order mark, line end or outer spaces, and a # line is empty
void Discs_clean(char* line);
// marks the names of one folder (files only) that are just a part of another entry: tracks, discs, companion files
void Discs_hide(const char* dir, char* const* names, int count, char* hidden);
// the .m3u next to a file that lists it, or the file itself if it is an .m3u with a disc there. out: DISCS_PATH
int Discs_findM3u(const char* rom_path, char* out);
// the .cue that stands in the list for a hidden track. out: DISCS_PATH
int Discs_main(const char* path, char* out);
// for a .cue or .m3u game: the newest .sav named after one of its parts, as written before they were hidden
int Discs_olderSave(const char* rom_path, const char* m3u_path, const char* saves_dir, char* out, int size);

#endif
