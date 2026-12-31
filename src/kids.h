// KidsUI: lock state, raw button state and stick calibration. Shared by the game list and the game program.
#ifndef KIDS_H
#define KIDS_H
#include <stdint.h>
#include "sdl.h"

#define KIDS_ADULT_PATH "/tmp/kidsui-adult"	// exists while unlocked; also removed at every start by launch.sh
#define KIDS_TRIES_PATH "/tmp/kidsui-tries"
#define KIDS_CODE_PATH SHARED_USERDATA_PATH "/kidsui-code.txt"
#define KIDS_STICK_PATH SHARED_USERDATA_PATH "/kidsui-stick.txt"
#define KIDS_ANBERNIC_PATH SHARED_USERDATA_PATH "/open-anbernic-once"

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

void Kids_openInput(int* fds, int count);
int Kids_input(int type, int code, int value);	// every input event passes through here
void Kids_stick(int p, int* x, int* y);	// calibrated position, p: 0 left stick, 2 right stick
int Kids_saveStick(void);

void Kids_blitLabel(SDL_Surface* dst);
#endif
