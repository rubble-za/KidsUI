// KidsUI save backup: the files below Saves on the games card, copied to the system card and put back.
// Plain C and POSIX. saves.c is included by saves_cli.c (kidsui-saves.elf) and by files.c (File transfer).
//
// The backup format, version 1. The card app reads it too, later.
// An ordinary zip: entries stored without compression, UTF-8 flag set, no data descriptors, no zip64, no extra
// fields, no comments. The first entry is "KidsUI backup.txt", lines ending in \n:
//
//   KidsUI saves 1
//   made <unix seconds> <YYYY-MM-DD HH:MM local time>
//   model <text>
//   version <KidsUI version>
//   card <16 hex>
//   number <n>
//   why game|sleep|off|start|hand|restore|computer
//   saves <number of files that follow>
//   <sha256> <size> <mtime> <path below Saves, with />
//   ...
//   end
//
// Unknown "word value" lines before "saves" are ignored. Another number after "KidsUI saves" is a newer format.
// Then one entry per file, in that order, named Saves/<path>. Every byte of the zip follows from the manifest and
// the data: the checker builds each header, the central directory and the end record again and compares them (DOS
// time from gmtime of mtime), checks every SHA-256 and CRC, and that the file ends right there.
//
// File transfer hands it out as text, because Chrome blocks a zip from a page on plain http: a readable part, then the
// same zip as base64 between two marked lines. Made and undone by the page, see zipToText in src/files/app.js.
//
// Backups are <system card>/KidsUI backup/<card id>/saves-000042.zip, or ...-000042-before-restore.zip. The card id
// is 16 hex digits in .userdata/shared/kidsui-card on the games card.
#ifndef KIDSUI_SAVES_H
#define KIDSUI_SAVES_H
#include <stdint.h>

#define SV_MAX_FILES 5000
#define SV_MAX_MANIFEST (4*1024*1024)
#define SV_MAX_FILE (64LL*1024*1024)
#define SV_MAX_TOTAL (1024LL*1024*1024)
#define SV_MAX_ZIP (SV_MAX_TOTAL + 2*SV_MAX_MANIFEST + 12*1024*1024) // more than any backup can be
#define SV_MAX_DEPTH 16
#define SV_MAX_PATH 1024
#define SV_SPARE (50LL*1024*1024)	// stays free on the card that is written to
#define SV_FROM_2026 1767225600LL	// earlier times come from a clock that was never set
#define SV_FOLDER "KidsUI backup"

typedef struct Sv_Card {
	const char* card;	// the games card, /mnt/SDCARD
	const char* system;	// the system card, /mnt/mmc. With one card the same folder
	const char* model;
	const char* version;
} Sv_Card;

typedef struct Sv_Error { const char* word; const char* text; } Sv_Error; // NULL means all went well

typedef struct Sv_File {
	char* path;				// below Saves
	long long size, mtime;
	long long at;			// where the data starts in the backup, -1 when it is a file on the card
	uint32_t crc;
	unsigned char sum[32];
	int unread;				// on the card, but could not be read
} Sv_File;
typedef struct Sv_List { Sv_File* f; int n, cap; } Sv_List;
typedef struct Sv_Backup {
	Sv_List files;
	long long made, number;
	char when[20], model[64], version[32], card[17], why[12];
} Sv_Backup;

enum { SV_NEW, SV_SAME, SV_OLDER, SV_NEWER, SV_BLOCKED };
typedef struct Sv_State { int state, had; unsigned char old[32]; } Sv_State; // had: old is the card's sum

typedef struct Sv_Found { // one backup in the list
	char id[17], name[48], when[20], why[12];
	long long made, number;
	int count, mine;
} Sv_Found;

#endif
