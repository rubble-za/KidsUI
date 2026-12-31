// Puts a 640x480 RGB picture on the screen, for the start file. Built static, because nothing else is running yet.
// usage: splash <picture.rgb> [ring.bin]    With a ring it keeps running around the little screen until it is stopped.
#include <fcntl.h>
#include <linux/fb.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#define W 640
#define H 480
static uint32_t part(int v, struct fb_bitfield f) { return f.length ? (uint32_t)(v >> (8-(f.length>8?8:f.length))) << f.offset : 0; }
int main(int argc, char** argv) {
	static uint8_t pic[W*H*3];
	if (argc<2) return 1;
	int in = open(argv[1], O_RDONLY), got = 0, n;
	while (in>=0 && got<(int)sizeof(pic) && (n = read(in, pic+got, sizeof(pic)-got))>0) got += n;
	if (got!=(int)sizeof(pic)) return 1;
	int fd = open("/dev/fb0", O_RDWR);
	struct fb_var_screeninfo v;
	struct fb_fix_screeninfo f;
	if (fd<0 || ioctl(fd, FBIOGET_VSCREENINFO, &v) || ioctl(fd, FBIOGET_FSCREENINFO, &f)) return 1;
	int bytes = v.bits_per_pixel/8;
	if (bytes!=2 && bytes!=4) return 1;
	size_t page = (size_t)f.line_length*v.yres, len = f.smem_len;
	if (len<page || f.line_length<v.xres*bytes) return 1;
	uint8_t* fb = mmap(NULL, len, PROT_READ|PROT_WRITE, MAP_SHARED, fd, 0);
	if (fb==MAP_FAILED) return 1;
	int ox = ((int)v.xres-W)/2, oy = ((int)v.yres-H)/2;
	for (int y=0; y<(int)v.yres; y++) for (int x=0; x<(int)v.xres; x++) {
		int px = x-ox, py = y-oy;
		uint8_t* c = px>=0 && px<W && py>=0 && py<H ? pic+(py*W+px)*3 : pic; // the corner colour fills the rest
		uint32_t p = part(c[0],v.red)|part(c[1],v.green)|part(c[2],v.blue)|part(255,v.transp);
		memcpy(fb+(size_t)y*f.line_length+x*bytes, &p, bytes);
	}
	int halves = len>=page*2 ? 2 : 1; // whichever half is showing
	if (halves==2) memcpy(fb+page, fb, page);
	if (argc<3) return 0;

	static uint8_t ring[65536]; // see ring_file() in branding/make_splash.py
	uint32_t count = 0;
	int file = open(argv[2], O_RDONLY), size = 0;
	while (file>=0 && size<(int)sizeof(ring) && (n = read(file, ring+size, sizeof(ring)-size))>0) size += n;
	if (size<1028) return 1;
	memcpy(&count, ring+1024, 4);
	if (count>(uint32_t)(size-1028)/6) return 1;
	while (1) {
		struct timespec t, wait = {0, 33000000};
		clock_gettime(CLOCK_MONOTONIC, &t);
		int head = (int)(((uint64_t)t.tv_sec*1000 + t.tv_nsec/1000000) % 1500 * 256 / 1500);
		for (uint32_t i=0; i<count; i++) {
			uint8_t* r = ring+1028+i*6;
			int px = r[0]|r[1]<<8, py = r[2]|r[3]<<8, x = px+ox, y = py+oy;
			if (px>=W || py>=H || x<0 || y<0 || x>=(int)v.xres || y>=(int)v.yres) continue;
			uint8_t* c = pic+(py*W+px)*3;
			uint8_t* l = ring+((head-r[5])&255)*4;
			int w = r[4]*l[3]/255, m[3];
			for (int k=0; k<3; k++) m[k] = c[k] + (l[k]-c[k])*w/255;
			uint32_t p = part(m[0],v.red)|part(m[1],v.green)|part(m[2],v.blue)|part(255,v.transp);
			for (int h=0; h<halves; h++) memcpy(fb+page*h+(size_t)y*f.line_length+x*bytes, &p, bytes);
		}
		nanosleep(&wait, NULL);
	}
}
