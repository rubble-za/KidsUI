// KidsUI: lock state, raw button state and stick calibration. Shared by the game list and the game program.
#ifndef KIDS_H
#define KIDS_H
#include <stdint.h>
#include <stdio.h>
#include "sdl.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KIDS_ADULT_PATH "/tmp/kidsui-adult"	// exists while unlocked; also removed at every start by launch.sh
#define KIDS_TRIES_PATH "/tmp/kidsui-tries"
#define KIDS_CODE_PATH SHARED_USERDATA_PATH "/kidsui-code.txt"
#define KIDS_STICK_PATH SHARED_USERDATA_PATH "/kidsui-stick.txt"
#define KIDS_ANBERNIC_PATH SHARED_USERDATA_PATH "/open-anbernic-once"
#define KIDS_WELCOME_PATH SHARED_USERDATA_PATH "/kidsui-welcome"
#define KIDS_WELCOME_NOW "/tmp/kidsui-welcome"
#define KIDS_TOOL_PATH "/tmp/kidsui-tool"	// the tool chosen in the adult menu, see bridge/settings.sh

#define KIDS_KEY_COUNT 768
#define KIDS_AXIS_COUNT 4	// left x, left y, right x, right y
#define KIDS_AXIS_MAX 4096

typedef struct Kids_Axis { int on, lo, mid, hi; } Kids_Axis;
typedef struct Kids_Raw {
	uint8_t down[KIDS_KEY_COUNT];		// held right now
	uint32_t since[KIDS_KEY_COUNT];		// time of the last press, 0 = held since before the program started
	int axis[KIDS_AXIS_COUNT];			// as the stick reports it
	Kids_Axis cal[KIDS_AXIS_COUNT];
} Kids_Raw;
extern Kids_Raw kids_raw;

int Kids_isOn(void);		// kids mode is switched on
int Kids_isAdult(void);		// kids mode is on, but unlocked for now
int Kids_isLocked(void);	// what the kid gets
void Kids_unlock(void);
void Kids_lock(void);		// ends adult mode, leaves the kids mode switch alone
int Kids_answer(int on);	// switches kids mode on or off and saves it, see src/answer.c. Returns 1 when done

void Kids_openInput(int* fds, int count);
int Kids_input(int type, int code, int value);	// every input event passes through here
void Kids_stick(int p, int* x, int* y);	// calibrated position, p: 0 left stick, 2 right stick
void Kids_directions(int* x, int* y);	// left stick as a D-pad: turns a position into -32767, 0 or 32767 per axis
int Kids_saveStick(void);
// for the stick check: from now on every movement of the stick is written to file, as "phase ms axis value".
// It starts with where the axes are now. NULL ends the recording with an "end" line. The file is the caller's.
void Kids_record(FILE* file, const char* phase);

void Kids_blitLabel(SDL_Surface* dst);

// kids_screens.c: full screens, each returns when the person is done with it
int Kids_ask(SDL_Surface* screen, const char* title, const char* message, const char* yes);	// returns 1 for A
// check: compare with the saved code. Otherwise any code is accepted and returned in out[5]. Returns 0 when cancelled.
int Kids_enterCode(SDL_Surface* screen, const char* title, char* out, int check);
void Kids_buttonTest(SDL_Surface* screen);
void Kids_calibrate(SDL_Surface* screen);
void Kids_openAnbernic(SDL_Surface* screen);
void Kids_pickColour(SDL_Surface* screen);
void Kids_welcome(SDL_Surface* screen);
// only draws, in the middle of the game list, what an empty one says. root: no games at all, not just an empty folder
void Kids_noGames(SDL_Surface* screen, int root);
int Kids_hasWelcome(void);
void Kids_update(SDL_Surface* screen);
void Kids_files(SDL_Surface* screen);
void Kids_stickCheck(SDL_Surface* screen);
void Kids_smoothStick(SDL_Surface* screen);
void Kids_saves(SDL_Surface* screen);
void Kids_offerSaves(SDL_Surface* screen);	// at the first start, when the system card has saves this card lacks
// kids_setup.c: the offer, then the first setup. wifi: opens the Wi-Fi page and returns when it is left, NULL without one
void Kids_setup(SDL_Surface* screen, int has_stick, void (*wifi)(SDL_Surface*));
int Kids_offerSetup(SDL_Surface* screen, int has_stick, void (*wifi)(SDL_Surface*)); // in the adult menu, once on a new card that was locked at once. 1: it ran, close the menu
void Kids_showHold(SDL_Surface* screen);	// how to get back in, once after a setup without kids mode

#ifdef __cplusplus
}
#endif
#endif
