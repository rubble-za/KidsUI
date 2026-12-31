// Preloaded into every program of the emulated handheld: send the picture to a window on the test display.
#define _GNU_SOURCE
#include <stdlib.h>
#include <unistd.h>
__attribute__((constructor)) static void on_start(void) {
	extern char* program_invocation_short_name;
	if (!getenv("SDL_VIDEODRIVER") && __builtin_strcmp(program_invocation_short_name, "show2.elf")) return;
	setenv("SDL_VIDEODRIVER", "x11", 1); setenv("SDL_AUDIODRIVER", "dummy", 1); setenv("DISPLAY", ":78", 1);
	setenv("GALLIUM_DRIVER", "llvmpipe", 0); setenv("LIBGL_ALWAYS_SOFTWARE", "1", 1);
	setenv("SDL_VIDEO_X11_FORCE_EGL", "1", 1); setenv("SDL_OPENGL_ES_DRIVER", "1", 1);
	unsetenv("SDL_VIDEO_EGL_DRIVER"); unsetenv("SDL_VIDEO_GL_DRIVER");
}
// the handheld's driver always gives OpenGL ES, a desktop driver has to be told
#include <dlfcn.h>
void* SDL_CreateWindow(const char* t, int x, int y, int w, int h, unsigned flags) {
	int (*attr)(int,int) = dlsym(RTLD_NEXT, "SDL_GL_SetAttribute");
	void* (*make)(const char*,int,int,int,int,unsigned) = dlsym(RTLD_NEXT, "SDL_CreateWindow");
	attr(21, 4); attr(17, 3); attr(18, 0); // profile ES, version 3.0
	return make(t, 0, 0, w>1 ? w : 640, h>1 ? h : 480, (flags & ~0x1001u) | 0x10); // no full screen, no border
}
// Buttons come through a pipe here, and a pipe gives each press to one reader only. The volume key program gets a pipe of its own.
#include <fcntl.h>
#include <errno.h>
#include <string.h>
#include <stdarg.h>
extern char* program_invocation_short_name;
static const char* path_for(const char* p) { return !strncmp(p, "/dev/input/", 11) && !strcmp(program_invocation_short_name, "keymon.elf") ? !strcmp(p, "/dev/input/event1") ? "/dev/input/keymon" : "/dev/input/none" : p; }
int open(const char* p, int flags, ...) { va_list a; va_start(a, flags); int mode = va_arg(a, int); va_end(a); int (*f)(const char*,int,...) = dlsym(RTLD_NEXT, "open"); return f(path_for(p), flags, mode); }
