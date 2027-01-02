#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include "defines.h"
#include "platform.h"
#include "api.h"
#include "utils.h"
#include "kids.h"

// from linux/input.h, which cannot be included because it redefines NextUI's BTN_ names
#define KIDS_EV_KEY 1
#define KIDS_EV_ABS 3
typedef struct Kids_AbsInfo { int32_t value, minimum, maximum, fuzz, flat, resolution; } Kids_AbsInfo;
#define KIDS_GET_KEYS(len) _IOC(_IOC_READ, 'E', 0x18, len)
#define KIDS_GET_ABS(axis) _IOR('E', 0x40 + (axis), Kids_AbsInfo)
#define KIDS_SET_ABS(axis) _IOW('E', 0xc0 + (axis), Kids_AbsInfo)

Kids_Raw kids_raw;

int Kids_isOn(void) { return exists(KIDS_MODE_PATH); }
int Kids_isAdult(void) { return Kids_isOn() && exists(KIDS_ADULT_PATH); }
int Kids_isLocked(void) { return Kids_isOn() && !exists(KIDS_ADULT_PATH); }
void Kids_unlock(void) { putFile(KIDS_ADULT_PATH, "1"); }
void Kids_lock(void) { unlink(KIDS_ADULT_PATH); }
#define KIDS_ANSWER SYSTEM_PATH "/bin/kidsui-answer.elf"
int Kids_answer(int on) { return system(on ? KIDS_ANSWER " set on" : KIDS_ANSWER " set off")==0; }

static int axisIndex(int code) { return code>=2 && code<=5 ? code-2 : -1; } // same codes as RAW_LSX to RAW_RSY

static int validAxis(Kids_Axis* c) {
	return c->mid-c->lo>=400 && c->hi-c->mid>=400 && c->lo>=-32768 && c->hi<=32767;
}

void Kids_openInput(int* fds, int count) {
	memset(&kids_raw, 0, sizeof(kids_raw));
	for (int f=0; f<count; f++) {
		if (fds[f]<0) continue;
		uint8_t bits[KIDS_KEY_COUNT/8];
		memset(bits, 0, sizeof(bits));
		if (ioctl(fds[f], KIDS_GET_KEYS(sizeof(bits)), bits)>=0) {
			for (int i=0; i<KIDS_KEY_COUNT; i++) if (bits[i/8] & (1<<(i%8))) kids_raw.down[i] = 1;
		}
		for (int i=0; i<KIDS_AXIS_COUNT; i++) {
			Kids_AbsInfo info;
			memset(&info, 0, sizeof(info));
			if (ioctl(fds[f], KIDS_GET_ABS(i+2), &info)<0 || info.maximum<=info.minimum) continue;
			kids_raw.axis[i] = info.value;
			if (info.fuzz) { // the system swallows small movements by default. Lasts until the next restart
				info.fuzz = 0;
				ioctl(fds[f], KIDS_SET_ABS(i+2), &info);
			}
		}
	}
	
	FILE* file = fopen(KIDS_STICK_PATH, "r");
	if (!file) return;
	int i;
	Kids_Axis c = {1};
	while (fscanf(file, "%d %d %d %d", &i, &c.lo, &c.mid, &c.hi)==4) {
		if (i>=0 && i<KIDS_AXIS_COUNT && validAxis(&c)) kids_raw.cal[i] = c;
	}
	fclose(file);
}

// Turns what the stick reports into -4096 to 4096. p is 0 for the left stick, 2 for the right.
// The rest zone is a circle around the middle. One per axis would flatten every direction close to straight up, down,
// left or right, which feels as if the stick snaps to them. Smooth stick takes the driver's own zone per axis away, so
// the round one here is also needed before any calibration.
void Kids_stick(int p, int* x, int* y) {
	int raw[2] = {kids_raw.axis[p], kids_raw.axis[p+1]};
	*x = raw[0];
	*y = raw[1];
	int on = kids_raw.cal[p].on && kids_raw.cal[p+1].on;
	double v[2];
	for (int i=0; i<2; i++) {
		Kids_Axis* c = &kids_raw.cal[p+i];
		int span = !on ? KIDS_AXIS_MAX : raw[i]>=c->mid ? c->hi-c->mid : c->mid-c->lo;
		v[i] = span>0 ? (double)(raw[i]-(on ? c->mid : 0))/span : 0;
	}
	double far = sqrt(v[0]*v[0]+v[1]*v[1]);
	double scale;
	if (on) {
		// rests within 8% of the middle, full tilt from 96%. The driver measures its middle again at every start,
		// so the one saved here can be a little off. A middle of exactly 0 on both axes was probably measured
		// while the driver still hid the middle, so the real one is not known as well: 10% then
		double zone = !kids_raw.cal[p].mid && !kids_raw.cal[p+1].mid ? 0.10 : 0.08;
		scale = far>zone ? (far-zone)/(0.96-zone)/far : 0;
	}
	else {
		// no calibration: rests within 8%, then catches up without a jump, so that from half way on it is as reported
		if (far>=0.5) return;
		scale = far>0.08 ? (far-0.08)*0.5/(0.5-0.08)/far : 0;
	}
	for (int i=0; i<2; i++) {
		double a = v[i]*scale*KIDS_AXIS_MAX;
		int n = (int)(a<0 ? a-0.5 : a+0.5);
		if (n>KIDS_AXIS_MAX) n = KIDS_AXIS_MAX;
		if (n<-KIDS_AXIS_MAX) n = -KIDS_AXIS_MAX;
		if (i) *y = n; else *x = n;
	}
}

// For everything that uses the stick as a D-pad: the menus and all games without analog control.
// NextUI looks at each axis by itself, and both have to pass half way for a diagonal. That leaves diagonals half the
// room of the straight directions, and none on a stick that does not reach its full range. Here all eight get 45 degrees.
// A direction that is on stays on a little longer, so it does not flicker at the edge.
void Kids_directions(int* x, int* y) {
	static int on[2] = {0};
	double v[2] = {*x, *y};
	double far = sqrt(v[0]*v[0]+v[1]*v[1]);
	int out = far <= KIDS_AXIS_MAX*(on[0]||on[1] ? 0.42 : 0.5);
	for (int i=0; i<2; i++) {
		int side = v[i]<0 ? -1 : 1;
		double need = on[i]==side ? 0.34 : 0.3827; // sine of 20 and 22.5 degrees
		on[i] = !out && fabs(v[i])>far*need ? side : 0;
	}
	*x = on[0]*32767;
	*y = on[1]*32767;
}

static struct { FILE* file; const char* phase; uint32_t start; } kids_rec;

void Kids_record(FILE* file, const char* phase) {
	uint32_t now = SDL_GetTicks();
	if (!file) {
		if (kids_rec.file) fprintf(kids_rec.file, "end %u 0 0\n", (unsigned)(now-kids_rec.start));
		kids_rec.file = NULL;
		return;
	}
	if (!kids_rec.file) kids_rec.start = now;
	kids_rec.file = file;
	kids_rec.phase = phase;
	for (int i=0; i<KIDS_AXIS_COUNT; i++) fprintf(file, "%s %u %d %d\n", phase, (unsigned)(now-kids_rec.start), i, kids_raw.axis[i]);
}

int Kids_input(int type, int code, int value) {
	if (type==KIDS_EV_KEY && code>=0 && code<KIDS_KEY_COUNT && value<2) {
		if (value && !kids_raw.down[code]) {
			kids_raw.since[code] = SDL_GetTicks();
			if (!kids_raw.since[code]) kids_raw.since[code] = 1;
		}
		kids_raw.down[code] = value;
	}
	else if (type==KIDS_EV_ABS) {
		int i = axisIndex(code);
		if (i>=0) {
			kids_raw.axis[i] = value;
			if (kids_rec.file) fprintf(kids_rec.file, "%s %u %d %d\n", kids_rec.phase, (unsigned)(SDL_GetTicks()-kids_rec.start), i, value);
		}
	}
	return value;
}

int Kids_saveStick(void) {
	int any = 0;
	for (int i=0; i<KIDS_AXIS_COUNT; i++) any |= kids_raw.cal[i].on;
	if (!any) {
		unlink(KIDS_STICK_PATH);
		sync();
		return 1;
	}
	FILE* file = fopen(KIDS_STICK_PATH, "w");
	if (!file) return 0;
	for (int i=0; i<KIDS_AXIS_COUNT; i++) {
		Kids_Axis* c = &kids_raw.cal[i];
		if (c->on) fprintf(file, "%d %d %d %d\n", i, c->lo, c->mid, c->hi);
	}
	int ok = !ferror(file);
	ok = fclose(file)==0 && ok;
	sync();
	return ok;
}

void Kids_blitLabel(SDL_Surface* dst) {
	SDL_Surface* text = TTF_RenderUTF8_Blended(font.small, "ADULT MODE", (SDL_Color){255,170,40});
	SDL_BlitSurface(text, NULL, dst, &(SDL_Rect){SCALE1(PADDING+BUTTON_PADDING), dst->h-SCALE1(PADDING+PILL_SIZE/2)-text->h/2});
	SDL_FreeSurface(text);
}
