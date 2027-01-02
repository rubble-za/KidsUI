"""The stick check and smooth stick: src/stick.c, built for this computer, on pretend /proc, /sys and /dev trees, and
the stick maths of src/kids.c. Needs Linux and cc, or the zig package of the build. Needs no root. test_handheld.py uses the
fake files and the rolled stick made here."""
import gzip,math,os,random,re,shutil,stat,struct,subprocess,sys,tempfile
T=os.path.dirname(os.path.abspath(__file__)); fails=[]
def check(n,good,got=None): print('PASS' if good else 'FAIL',n,'' if good or got is None else got,flush=True); good or fails.append(n)

###############################
# pretend memory: 2 GB of RAM at 0x40000000, as sparse files

M64=(1<<64)-1
RAM,RAM_LEN=0x40000000,0x80000000
CODE,DATA=(0x40080000,0xf80000),(0x41200000,0x200000)
RESERVED,DT=(0x48000000,0x200000),(0x50000000,0x100000) # reserved in /proc/iomem, and in the device tree
HEAP=0x60000000
KOFF=0x10000 # where memory starts in the fake /proc/kcore
BASES=(0xffffffc000000000,0xffff800000000000,0xffff000000000000)
DELTA=(BASES[0]-RAM)&M64
STOCK=(300,300) # the driver's rest zones for the two axes of the stick on the RG40XX V
SMOOTH=(1,1) # and as KidsUI leaves them
MIDDLE=(1782,1792,1726,1728) # the last two are measured at every start
VERSION='Linux version 4.9.170 (test)'
def iomem(zero=False):
    rows=[(0,RAM,RAM_LEN,'System RAM'),(2,*CODE,'Kernel code'),(2,*DATA,'Kernel data'),(2,*RESERVED,'reserved'),(0,0x01c00000,0x1000,'/soc/uart')]
    return ''.join(' '*i+('00000000-00000000' if zero else f'{a:08x}-{a+n-1:08x}')+f' : {name}\n' for i,a,n,name in rows)
KALLSYMS=('ffffff8008080000 T _text\nffffff8009200000 D _sdata\nffffff80087f1000 t adc_joystick_init\n'
          'ffffff8008100000 T something_else\nffffff8009400000 B _end\nffffff8009000000 d joypad_table\t[joypad]\nffffff8008200000 T _text_other\n')
def table(rest=STOCK,axes=4,middle=MIDDLE):
    "the driver's records, one per axis"
    return b''.join(struct.pack('<iiiiiiB3xiii',0,(5,4,3,2)[i],4096,-4096,middle[i],2,1,(300,300,*rest)[i],300,300) for i in range(axes))
def kdata(blocks,at,value): blocks[DATA[0]+at]=struct.pack('<Q',value&M64)
def memory(delta=DELTA,rest=STOCK,found=True,static=False,middle=MIDDLE):
    "physical address -> bytes: the kernel's data with a pointer to the table, and pointers that must lead nowhere"
    b={}
    if found and not static:
        b[HEAP]=table(rest,middle=middle); kdata(b,0x1000,delta+HEAP); b[DATA[0]+0xff4]=struct.pack('<I',4)
    if static: b[DATA[0]+0x8000]=table(rest)
    # whole tables where nothing may be read, or where a pointer may not lead
    bad=table((0x333,0x444))
    for i,to in enumerate((RESERVED[0]+0x100,DT[0]+0x100,0x10000000,HEAP+0x100004,CODE[0]+0x1000,RAM+RAM_LEN-0x40)):
        if to==RAM+RAM_LEN-0x40: b[to]=bad[:0x40]
        else: b[to]=bad
        kdata(b,0x2000+i*8,delta+to)
    # the input core keeps its own range the other way round: value, min, max, fuzz, flat, resolution
    b[HEAP+0x200000]=struct.pack('<6i',0,-4096,4096,0,0,0)*6; kdata(b,0x3000,delta+HEAP+0x200000)
    kdata(b,0x3010,0x1234); kdata(b,0x3018,M64); kdata(b,0x3020,delta+RAM+RAM_LEN); kdata(b,0x3028,delta+HEAP+0x300000)
    return b
def write_devmem(path,blocks):
    with open(path,'wb') as f:
        for at,x in blocks.items(): f.seek(at); f.write(x)
        f.truncate(RAM+RAM_LEN)
def write_kcore(path,blocks,delta=DELTA,extra=0,phnum=None):
    "an ELF core: the kernel's own mapping and vmalloc as decoys, then all of RAM"
    segs=[(KOFF+0x100000000,0xffffff8008080000,0xf80000),(KOFF+0x200000000,0xffffff8010000000,0x3dff0000000),(KOFF,(delta+RAM)&M64,RAM_LEN+extra)]
    head=b'\x7fELF\x02\x01\x01'+bytes(9)+struct.pack('<HHIQQQIHHHHHH',4,183,1,0,64,0,0,64,56,phnum or len(segs)+1,0,0,0)
    head+=struct.pack('<IIQQQQQQ',4,0,0x200,0,0,16,0,4)
    for off,vaddr,n in segs: head+=struct.pack('<IIQQQQQQ',1,7,off,vaddr,0,n,n,0x1000)
    with open(path,'wb') as f:
        f.write(head)
        for at,x in blocks.items():
            if RAM<=at<RAM+RAM_LEN: f.seek(KOFF+at-RAM); f.write(x)
        f.truncate(KOFF+RAM_LEN+extra)
def fake_proc(folder):
    "for the emulated handheld: what to put over its /proc"
    os.makedirs(folder,exist_ok=True); b=memory(); del b[DT[0]+0x100] # the handheld has no device tree that says this is reserved
    write_kcore(folder+'/kcore',b)
    return dict(iomem=iomem().encode(),kallsyms=KALLSYMS.encode(),kcore=folder+'/kcore')
def fake_mem(path,rest=STOCK):
    "for the emulated handheld: its /dev/mem, and what to put over its /proc/iomem"
    b=memory(rest=rest); del b[DT[0]+0x100]; write_devmem(path,b); return iomem().encode()
def rests(path):
    "the two rest zones of the table in a fake /dev/mem"
    with open(path,'rb') as f: return tuple(struct.unpack('<i',os.pread(f.fileno(),4,HEAP+i*0x28+0x1c))[0] for i in (2,3))

###############################
# pretend stick

def shaped(v,zone,mode):
    "what a rest zone per axis does: nothing inside it, then a jump, or a smooth start from 0"
    if not zone: return int(round(v))
    if abs(v)<zone: return 0
    return int(round(v if mode=='jump' else math.copysign((abs(v)-zone)*4096/(4096-zone),v)))
def roll_xy(t,zone=0,mode='jump',period=2.0,offset=0,half=False,radius=4000):
    "where the stick is t seconds into rolling it round its edge"
    turn=t/period
    a=math.pi*abs(turn%2-1) if half else 2*math.pi*turn+0.013
    r=radius*min(1,t/0.3)
    return shaped(r*math.cos(a)+offset,zone,mode),shaped(r*math.sin(a)+offset,zone,mode)
def samples(seconds=20,pair=0,noise=0,offset=0,**k):
    rnd=random.Random(1); lines=[]; now=[None]*4
    def put(phase,ms,axis,v):
        if v!=now[axis]: now[axis]=v; lines.append(f'{phase} {ms} {axis} {v}')
    for i in range(4): put('rest',0,i,offset if i in (pair,pair+1) else 0)
    for ms in range(10,3000,10):
        if noise:
            for i in (pair,pair+1): put('rest',ms,i,offset+rnd.randint(-noise,noise))
    now=[None]*4
    for i in range(4): put('roll',3000,i,offset if i in (pair,pair+1) else 0)
    for ms in range(10,int(seconds*1000),10):
        x,y=roll_xy(ms/1000,offset=offset,**k); put('roll',3000+ms,pair,x); put('roll',3000+ms,pair+1,y)
    lines.append(f'end {3000+int(seconds*1000)} 0 0')
    return '\n'.join(lines)+'\n'

###############################
# the tests

WRAP=['-Wl,--wrap='+n for n in ('pread','pwrite','open','fopen','fsync')]
CC=[] # the compiler that worked
def build(W):
    compilers=[[c] for c in ('cc','gcc','clang') if shutil.which(c)]+[[sys.executable,'-m','ziglang','cc']]; last=''
    flags=['-std=gnu99','-Wall','-Werror','-g','-O1','-DKIDSUI_VERSION="test"',T+'/../src/stick.c']
    for cc in compilers:
        for san in (['-fsanitize=address,undefined'],['-fsanitize=undefined'],[]):
            r=subprocess.run(cc+flags+san+['-o',W+'/stick'],capture_output=True,text=True)
            if not r.returncode and subprocess.run([W+'/stick'],capture_output=True).returncode==2:
                print('built with',' '.join(cc+san)); CC[:]=cc+san
                # a second build writes down what is read, written and opened for writing, and can make a write fail
                open(W+'/spy.c','w').write(SPY)
                r=subprocess.run(cc+flags+['-U_FORTIFY_SOURCE',W+'/spy.c',*WRAP,'-o',W+'/spy'],capture_output=True,text=True)
                if r.returncode: print(r.stderr)
                return not r.returncode
            last=r.stderr
    sys.exit('cannot build: '+last)
SPY=r'''
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
ssize_t __real_pread(int fd, void* to, size_t n, off_t at);
ssize_t __real_pwrite(int fd, const void* from, size_t n, off_t at);
int __real_open(const char* path, int flags, ...);
FILE* __real_fopen(const char* path, const char* mode);
int __real_fsync(int fd);
static void name_of(int fd, char* name, size_t max) {
	char link[64];
	snprintf(link, sizeof(link), "/proc/self/fd/%d", fd);
	ssize_t len = readlink(link, name, max-1);
	name[len<0 ? 0 : len] = '\0';
}
__attribute__((format(printf,2,3))) static void note(const char* to, const char* format, ...) {
	const char* path = getenv(to);
	FILE* log = path ? __real_fopen(path, "a") : NULL;
	if (!log) return;
	va_list a;
	va_start(a, format);
	vfprintf(log, format, a);
	va_end(a);
	fclose(log);
}
static void poke(void) { // something else changes a value in memory
	const char* at = getenv("STICK_POKE");
	const char* mem = getenv("STICK_MEM");
	if (!at || !mem) return;
	int fd = __real_open(mem, O_WRONLY), v = 7;
	if (fd<0) return;
	if (__real_pwrite(fd, &v, 4, atoll(at))!=4) abort();
	close(fd);
}
ssize_t __wrap_pread(int fd, void* to, size_t n, off_t at) {
	char name[4096];
	name_of(fd, name, sizeof(name));
	note("STICK_READS", "%lld %zu %s\n", (long long)at, n, name);
	return __real_pread(fd, to, n, at);
}
ssize_t __wrap_pwrite(int fd, const void* from, size_t n, off_t at) {
	static int count = 0;
	char name[4096], state[64] = "absent";
	name_of(fd, name, sizeof(name));
	const char* path = getenv("STICK_STATE");
	FILE* f = path ? __real_fopen(path, "r") : NULL;
	if (f) {
		if (!fgets(state, sizeof(state), f)) state[0] = '\0';
		state[strcspn(state, " \n")] = '\0';
		fclose(f);
	}
	int value = 0;
	memcpy(&value, from, n<4 ? n : 4);
	note("STICK_LOG", "pwrite %lld %zu %d %s %s\n", (long long)at, n, value, state, name);
	count++;
	const char* fail = getenv("STICK_FAIL"); // "3": the third write fails, "3+": and all after it
	const char* lose = getenv("STICK_LOSE"); // says it worked, writes nothing
	if (fail && (count==atoi(fail) || (strchr(fail, '+') && count>atoi(fail)))) { errno = EIO; return -1; }
	if (lose && count==atoi(lose)) return n;
	ssize_t r = __real_pwrite(fd, from, n, at);
	if (count==2) poke(); // both rest zones are written
	return r;
}
int __wrap_open(const char* path, int flags, ...) {
	int mode = 0;
	if (flags & O_CREAT) {
		va_list a;
		va_start(a, flags);
		mode = va_arg(a, int);
		va_end(a);
	}
	if ((flags & O_ACCMODE)!=O_RDONLY) {
		note("STICK_LOG", "open %s\n", path);
		if (getenv("STICK_POKE_FIRST") && strstr(path, "/dev/mem")) poke();
	}
	return __real_open(path, flags, mode);
}
FILE* __wrap_fopen(const char* path, const char* mode) {
	if (strpbrk(mode, "wa+")) note("STICK_LOG", "open %s\n", path);
	return __real_fopen(path, mode);
}
int __wrap_fsync(int fd) {
	char name[4096];
	name_of(fd, name, sizeof(name));
	note("STICK_LOG", "fsync %s\n", name);
	return __real_fsync(fd);
}
'''
# src/kids.c with just enough of NextUI to compile it, to try Kids_stick()
STUBS={'platform.h':'','api.h':'static struct { void* small; } font;\n',
'defines.h':'#define KIDS_MODE_PATH "/nowhere"\n#define SHARED_USERDATA_PATH "/nowhere"\n#define SYSTEM_PATH "/nowhere"\n#define PADDING 1\n#define BUTTON_PADDING 1\n#define PILL_SIZE 2\n#define SCALE1(x) (x)\n',
'utils.h':'static inline int exists(char* p) { (void)p; return 0; }\nstatic inline void putFile(char* p, char* s) { (void)p; (void)s; }\n',
'sdl.h':'''#include <stddef.h>
#include <stdint.h>
typedef struct SDL_Surface { int h; } SDL_Surface;
typedef struct SDL_Rect { int x, y, w, h; } SDL_Rect;
typedef struct SDL_Color { int r, g, b; } SDL_Color;
static inline uint32_t SDL_GetTicks(void) { return 0; }
static inline SDL_Surface* TTF_RenderUTF8_Blended(void* f, const char* s, SDL_Color c) { (void)f; (void)s; (void)c; return NULL; }
static inline void SDL_BlitSurface(SDL_Surface* a, void* b, SDL_Surface* c, SDL_Rect* d) { (void)a; (void)b; (void)c; (void)d; }
static inline void SDL_FreeSurface(SDL_Surface* s) { (void)s; }
''',
'driver.c':'''#include <stdlib.h>
#include "kids.c"
// usage: maths [lo mid hi lo mid hi], then "x y" lines on stdin, as the left stick reports them
int main(int argc, char** argv) {
	for (int i=0; i<2 && argc==7; i++) kids_raw.cal[i] = (Kids_Axis){1, atoi(argv[1+i*3]), atoi(argv[2+i*3]), atoi(argv[3+i*3])};
	int a, b;
	while (scanf("%d %d", &a, &b)==2) {
		int x, y;
		kids_raw.axis[0] = a;
		kids_raw.axis[1] = b;
		Kids_stick(0, &x, &y);
		printf("%d %d\\n", x, y);
	}
	return 0;
}
'''}
def maths(W):
    for n,x in STUBS.items(): open(f'{W}/{n}','w').write(x)
    r=subprocess.run(CC+['-std=gnu99','-Wall','-g','-O1','-D_GNU_SOURCE','-I'+W,'-I'+T+'/../src',W+'/driver.c','-o',W+'/maths','-lm'],capture_output=True,text=True)
    if r.returncode: check('the stick maths builds',False,r.stderr); return
    def out(points,cal=()):
        r=subprocess.run([W+'/maths',*map(str,cal)],input=''.join(f'{x} {y}\n' for x,y in points),capture_output=True,text=True,timeout=60)
        if r.returncode or r.stderr: check('no error in the stick maths',False,r.stderr)
        return [tuple(map(int,l.split())) for l in r.stdout.splitlines()]
    def circle(radius): return [(round(radius*math.cos(i/57)),round(radius*math.sin(i/57))) for i in range(358)]
    def turned(points,got): return max(abs(math.remainder(math.atan2(y,x)-math.atan2(b,a),2*math.pi)) for (x,y),(a,b) in zip(points,got))
    zero=lambda got: set(got)=={(0,0)}
    check('no calibration: nothing within 8% of the middle',zero(out([(0,0),(327,0),(0,-327),(-231,231)]))and not zero(out([(335,0)])))
    for name,dx,dy in (('straight',1,0),('a diagonal',math.sqrt(.5),math.sqrt(.5)),('20 degrees',.94,.342),('the other way',-.6,-.8)):
        got=out([(round(d*dx),round(d*dy)) for d in range(2300)])
        check(f'{name}: no jump and never backwards',all(abs(b[i])>=abs(a[i]) and abs(b[i]-a[i])<=3 for a,b in zip(got,got[1:]) for i in (0,1)))
    far=[(2048,0),(0,-2049),(-3000,1500),(4096,4096),(1500,1500),(5000,0)]
    check('from half way on it is as reported',out(far)==far,out(far))
    for share in (.3,.6):
        p=circle(share*4096); got=out(p); check(f'no direction is bent at {share:.0%}',turned(p,got)<.003,turned(p,got))
    middle0,middle1=(-4096,0,4096)*2,(-4095,1,4097)*2
    check('a calibration with middle 0: 10%',zero(out([(409,0),(0,-409),(287,287)],middle0)) and not zero(out([(413,0)],middle0)))
    check('any other calibration: 8%',zero(out([(327,1),(1,-325)],middle1)) and not zero(out([(331,1)],middle1)) and not zero(out([(331,1)],(-4096,0,4096,-4095,1,4097))))
    p=circle(.6*4096); got=out(p,middle0); check('calibrated: no direction is bent either',turned(p,got)<.003,turned(p,got))

def snapshot(folder):
    "everything about a tree that writing would change. The sparse memory files are too big to read"
    o={}
    for d,dirs,files in os.walk(folder):
        for n in dirs+files:
            p=os.path.join(d,n); s=os.lstat(p)
            o[p]=(s.st_mode,s.st_size,s.st_mtime_ns,open(p,'rb').read() if stat.S_ISREG(s.st_mode) and s.st_mode&0o400 and s.st_size<1<<20 else None)
    return o
def unchanged(a,b): check('nothing under the root changed',a==b,[(k,(a.get(k) or ())[:4],(b.get(k) or ())[:4]) for k in {*a,*b} if a.get(k)!=b.get(k)])
def main():
    W=tempfile.mkdtemp(); spy=build(W); n=[0]
    def run(*a,exe='stick',env=None):
        r=subprocess.run([W+'/'+exe,*a],capture_output=True,text=True,errors='replace',timeout=300,env={**os.environ,**(env or {})})
        if r.returncode or 'runtime error' in r.stderr or 'Sanitizer' in r.stderr: check(f'no error in {a[0]}',False,(r.returncode,r.stderr))
        return r.stdout.strip()
    def put(root,to,data,mode=0o644):
        f=f'{root}/{to}'; os.makedirs(os.path.dirname(f),exist_ok=True); open(f,'wb').write(data if isinstance(data,bytes) else data.encode()); os.chmod(f,mode)
    def new():
        n[0]+=1; r=f'{W}/root{n[0]}'; os.makedirs(r); return r

    # the stick
    def report(text,root=None):
        n[0]+=1; s=f'{W}/samples{n[0]}'; out=f'{W}/report{n[0]}'
        if text is not None: open(s,'wb').write(text if isinstance(text,bytes) else text.encode())
        root=root or new(); before=snapshot(root); said=run('report',s,out,root); unchanged(before,snapshot(root))
        return said.split(),open(out,errors='replace').read()
    def verdict(what,expect,text):
        said,_=report(text); check(f'{what}: {expect}',said[:2]==['stick',expect],said); return said
    round_=dict(zone=1800)
    s=verdict('a rest zone per axis, with a jump','snaps',samples(**round_)); check('with how often it stuck and how big the jump is',int(s[2])>=25 and int(s[3])>=25 and int(s[4])>=1800 and int(s[5])>=1800,s)
    s=verdict('a rest zone taken off, so it starts at 0','snaps',samples(mode='subtract',**round_)); check('which only shows as sticking',int(s[2])>=25 and int(s[4])<300,s)
    s=verdict('a round rest zone or none','smooth',samples()); check('hardly ever exactly at rest',int(s[2])<8 and int(s[3])<8,s)
    verdict('the right stick','snaps',samples(pair=2,**round_))
    verdict('rolled fast','smooth',samples(period=0.31))
    verdict('rolled fast, with rest zones','snaps',samples(period=0.31,**round_))
    verdict('a centre that is off','smooth',samples(offset=200))
    verdict('a noisy centre','smooth',samples(noise=8))
    verdict('half a roll','roll',samples(half=True))
    verdict('too short a roll','roll',samples(seconds=3))
    verdict('a small circle','roll',samples(radius=1200))
    verdict('an empty file','roll','')
    verdict('no file','roll',None)
    verdict('garbage','roll',bytes(range(256))*500)
    verdict('broken lines','roll','rest 0 9 1\nroll x\nroll -5 0 99999999\nroll 10 0\n'+'a'*5000+'\nend 5 0 0\n')
    said,text=report(samples(seconds=6,**round_))
    check('the report shows the raw samples and where the rolling starts','-- the rest ends, rolling begins --' in text and re.search(r'^3000 0 0$',text,re.M) and re.search(r'^\d+ -?\d{4} 0$',text,re.M))

    # the rest of the report
    r=new()
    put(r,'proc/version','Linux version 4.9.170 (test)\n'); put(r,'proc/sys/kernel/kptr_restrict','2\n'); put(r,'proc/cmdline','androidboot.serialno=SECRETSERIAL\n')
    put(r,'proc/config.gz',gzip.compress(b'CONFIG_DEVMEM=y\n# CONFIG_STRICT_DEVMEM is not set\nCONFIG_PROC_KCORE=y\nCONFIG_UNRELATED=y\nCONFIG_ARM64_VA_BITS=39\n'))
    put(r,'proc/iomem',iomem()); put(r,'proc/kallsyms',KALLSYMS); put(r,'proc/kcore','x'); put(r,'dev/input/event0','')
    dev='sys/class/input/event0/device'
    put(r,dev+'/capabilities/abs','3c\n'); put(r,dev+'/device/uevent','SECRETCONTENT\n'); put(r,dev+'/device/poke','SECRETCONTENT\n',0o200)
    put(r,dev+'/device/of_node/compatible',b'anbernic,joystick\0'); put(r,dev+'/device/of_node/deadzone',struct.pack('>I',0x700)); put(r,dev+'/device/of_node/long',b'\x01'*200)
    put(r,dev+'/device/of_node/axis@0/reg',struct.pack('>I',5))
    put(r,'sys/drivers/adc-joystick/bind','SECRETCONTENT\n',0o200); os.symlink(r+'/sys/drivers/adc-joystick',f'{r}/{dev}/device/driver')
    _,text=report(samples(),r)
    for what,want in (('version','KidsUI stick check\nVersion test'),('the kernel','Linux version 4.9.170'),('the memory files','/proc/kcore: exists, can be opened, size 1'),('a missing one','/dev/mem: not there'),
        ('kernel settings','# CONFIG_STRICT_DEVMEM is not set'),('the memory map','40000000-bfffffff : System RAM'),('the driver symbol','t adc_joystick_init'),('a joypad symbol','joypad_table'),('the input device','/dev/input/event0: not an input device'),
        ('the driver name','driver: adc-joystick'),('the names of its files','poke 0200'),('a setting as text','"anbernic,joystick "'),('a setting as numbers','deadzone (size 4): 00000700'),('a long one cut','the first 64 bytes'),('one level down','of_node/axis@0:')):
        check(f'the report has {what}',want in text,text)
    for what,never in (('file contents','SECRETCONTENT'),('the command line','SECRETSERIAL'),('other settings','UNRELATED'),('other symbols','something_else'),('other memory','uart'),('names like the ones asked for','_text_other')):
        check(f'and not {what}',never not in text)

    # the driver in memory
    def allowed(at,size): return RAM<=at and at+size<=RAM+RAM_LEN and not any(at<a+n and a<at+size for a,n in (RESERVED,DT,CODE))
    def search(blocks=None,delta=DELTA,kcore=True,devmem=True,zero=False,change=None,**k):
        blocks=memory(delta) if blocks is None else blocks; r=new(); out=r+'-report'
        put(r,'proc/iomem',iomem(zero))
        base='proc/device-tree/reserved-memory'
        put(r,base+'/#address-cells',struct.pack('>I',2)); put(r,base+'/#size-cells',struct.pack('>I',2))
        put(r,base+'/secmon@50000000/reg',struct.pack('>QQ',*DT)); put(r,base+'/dynamic/size',struct.pack('>Q',0x100000)); put(r,base+'/odd/reg',b'\1\2\3')
        if kcore: write_kcore(r+'/proc/kcore',blocks,delta,**k)
        if devmem: os.makedirs(r+'/dev'); write_devmem(r+'/dev/mem',blocks)
        if change: change(r+'/proc/kcore')
        open(out,'w').write('before\n')
        before=snapshot(r); said=run('memory',out,r); unchanged(before,snapshot(r))
        text=open(out,errors='replace').read()
        check('the report is added to, and ends with Finished.',text.startswith('before\n') and text.endswith('Finished.\n'),text[-300:])
        if spy:
            log=r+'-reads'; os.makedirs(os.path.dirname(log),exist_ok=True); run('memory',r+'-report2',r,exe='spy',env={'STICK_READS':log,'STICK_LOG':r+'-writes'})
            check('memory opens nothing but the report for writing',open(r+'-writes').read().split('\n')[:1]==[f'open {r}-report2'] and not [l for l in open(r+'-writes').read().splitlines() if l.startswith(('open ','pwrite ')) and l!=f'open {r}-report2'])
            reads=[l.split(' ',2) for l in open(log).read().splitlines()] if os.path.exists(log) else []; bad=[]
            for at,size,name in reads:
                at,size=int(at),int(size)
                if name.endswith('/proc/kcore'):
                    if at+size<=KOFF: continue # headers
                    if not (KOFF<=at<KOFF+RAM_LEN+k.get('extra',0) and allowed(RAM+at-KOFF,size)): bad.append(('kcore',hex(at),size))
                elif not (name.endswith('/dev/mem') and allowed(at,size)): bad.append((name,hex(at),size))
            check(f'{len(reads)} reads, none of anything forbidden',not bad and (reads or zero or not (kcore or devmem)),bad[:5])
        return said,text,re.findall(r'Found at physical (0x\w+)',text)
    said,text,at=search()
    check('the table is found',said=='memory found' and at==['0x60000000'],(said,at,text))
    check('through /proc/kcore, and /dev/mem reads the same','through /proc/kcore' in text and 'through /dev/mem: the same' in text and 'half a second later it was the same' in text)
    check('with the pointer, what is around it, and the fields by name','pointer to it is at +0x1000' in text and '-12: 4 (0x4)' in text and 'Axis 3:' in text and 'rest zone 300, as expected' in text and 'middle 1726, as expected' in text and 'DIFFERENT' not in text,text)
    check('the ranges never read are listed','0x48000000 - 0x481fffff' in text and '0x50000000 - 0x500fffff' in text)
    said,text,at=search(memory(rest=SMOOTH)); check('all rest zones 1: fixed',said=='memory fixed' and at==['0x60000000'] and 'rest zone 1, changed by KidsUI' in text and 'DIFFERENT' not in text,(said,text))
    said,text,at=search(memory(rest=(0x500,)*2)); check('other values: other',said=='memory other' and 'DIFFERENT, expected 300' in text,(said,text))
    said,text,at=search(memory(found=False)); check('no table: missing',said=='memory missing' and not at and re.search(r'Followed [1-9]\d* pointers',text),(said,text))
    said,text,at=search(memory(static=True)); check('a static table in the kernel data',said=='memory found' and at==['0x41208000'] and 'static table' in text,(said,at,text))
    end=RAM+RAM_LEN-0xc0; b=memory(found=False); del b[RAM+RAM_LEN-0x40]; b[end]=table(); kdata(b,0x1000,DELTA+end)
    said,text,at=search(b); check('a table right at the end of RAM',said=='memory found' and at==[hex(end)],(said,at))
    b=memory(found=False); kdata(b,0x1000,DELTA+end+8); b[end+8]=table()[:0xb8]
    said,text,at=search(b); check('one that would reach past the end is not read',said=='memory missing' and not at,(said,at))
    said,text,at=search(kcore=False); check('only /dev/mem',said=='memory found' and at==['0x60000000'] and 'through /dev/mem ...' in text,(said,text))
    other=(BASES[1]-RAM)&M64
    said,text,at=search(memory(other),other,kcore=False); check('only /dev/mem, memory mapped elsewhere',said=='memory found' and at==['0x60000000'],(said,text))
    said,text,at=search(kcore=False,devmem=False); check('neither: unreadable',said=='memory unreadable',(said,text))
    said,text,at=search(zero=True); check('addresses hidden in /proc/iomem: unreadable',said=='memory unreadable',(said,text))
    said,text,at=search(extra=0x1000000,devmem=False); check('a map of another size is still found',said=='memory found',(said,text))
    def cut(size): return lambda f: os.truncate(f,size)
    def junk(f): open(f,'r+b').write(random.Random(2).randbytes(4096))
    for what,k in (('cut short',dict(change=cut(KOFF+0x100000))),('cut inside its headers',dict(change=cut(100))),('garbage',dict(change=junk)),('too many headers',dict(phnum=60000))):
        said,text,at=search(**k); check(f'/proc/kcore {what}: /dev/mem is used',said=='memory found' and 'through /dev/mem ...' in text,(said,text))
        said,text,at=search(devmem=False,**k); check(f'/proc/kcore {what}, and no /dev/mem',said=='memory unreadable',(said,text))

    if spy:
        r=new(); put(r,'proc/version',VERSION); out=r+'-report'; run('report',r+'-none',out,r,exe='spy',env={'STICK_LOG':r+'-writes'})
        check('report opens nothing but the report for writing',open(r+'-writes').read().splitlines()[:1]==[f'open {out}'] and not [l for l in open(r+'-writes').read().splitlines() if l.startswith(('open ','pwrite ')) and l!=f'open {out}'])
    else: print('SKIP: reads and writes were not watched, the second build failed')

    # smooth stick
    RESTS=[HEAP+i*0x28+0x1c for i in (2,3)]
    def root(blocks=None,version=VERSION,devmem=True,zero=False):
        blocks=memory() if blocks is None else blocks; r=new(); put(r,'proc/iomem',iomem(zero)); put(r,'proc/version',version+'\nsecond line\n')
        if devmem: os.makedirs(r+'/dev'); write_devmem(r+'/dev/mem',blocks)
        return r,blocks
    def state(r):
        try: return open(r+'-state').read()
        except OSError: return None
    def holds(r,blocks,rest=None):
        "the fake memory is as it was made, but for the rest zones"
        want=dict(blocks)
        if rest: t=bytearray(want[HEAP]); [struct.pack_into('<i',t,i*0x28+0x1c,v) for i,v in zip((2,3),rest)]; want[HEAP]=bytes(t)
        with open(r+'/dev/mem','rb') as f: return os.fstat(f.fileno()).st_size==RAM+RAM_LEN and all(os.pread(f.fileno(),len(x),at)==x for at,x in want.items())
    def fix(r,cmd='fix',watch=False,env={},at=None):
        "returns the last line, and with watch what was written and opened"
        at=at or r+'-state'; log,reads=r+'-log',r+'-reads'
        for f in (log,reads): os.path.exists(f) and os.unlink(f)
        said=run(cmd,at,r,exe='spy' if watch else 'stick',env={'STICK_LOG':log,'STICK_READS':reads,'STICK_STATE':at,'STICK_MEM':r+'/dev/mem',**env} if watch else None)
        last=said.split('\n')[-1]
        if not watch: return last
        lines=[l.split(' ') for l in open(log).read().splitlines()] if os.path.exists(log) else []
        for l in open(reads).read().splitlines() if os.path.exists(reads) else []:
            where,size,name=l.split(' ',2)
            if not name.endswith('/dev/mem') or any(int(where)<a+n and a<int(where)+int(size) for a,n in (RESERVED,CODE)) or not RAM<=int(where)<=RAM+RAM_LEN-int(size): check('only allowed memory is read',False,l)
        return last,lines
    writes=lambda lines: [(int(l[1]),int(l[2]),int(l[3])) for l in lines if l[0]=='pwrite']
    opened=lambda lines,r: [l[1] for l in lines if l[0]=='open' and l[1]==r+'/dev/mem']

    # with the sanitizers
    r,b=root()
    check('fix: on',fix(r)=='fix on' and state(r) is None,state(r)); check('only the rest zones changed, each now 1',holds(r,b,SMOOTH))
    check('again: still on',fix(r)=='fix on' and holds(r,b,SMOOTH) and state(r) is None)
    check('unfix: off, memory exactly as before',fix(r,'unfix')=='fix off' and holds(r,b) and state(r)=='off\n')
    check('and the next start leaves it alone',fix(r)=='fix skipped switched off' and holds(r,b) and state(r)=='off\n')
    os.unlink(r+'-state'); check('without the state file it is on again',fix(r)=='fix on' and holds(r,b,SMOOTH))
    r,b=root(memory(rest=(1,300))); check('changed in part: completed',fix(r)=='fix on' and holds(r,b,SMOOTH))
    r,b=root(memory(rest=(1,300))); check('changed in part: undone',fix(r,'unfix')=='fix off' and holds(r,b,STOCK))
    r,b=root(); check('unfix when never on',fix(r,'unfix')=='fix off' and holds(r,b) and state(r)=='off\n')

    if spy:
        r,b=root(); said,lines=fix(r,watch=True)
        check('two writes of four bytes, to the rest zones of the stick, each of 1. Never to a middle',said=='fix on' and writes(lines)==[(a,4,1) for a in RESTS],lines)
        check('/dev/mem is opened for writing once, and nothing but it and the state file',[l[1] for l in lines if l[0]=='open']==[r+'-state',r+'/dev/mem'],lines)
        first=next((i for i,l in enumerate(lines) if l[0]=='pwrite'),0)
        check('trying is on the card before the first write',lines[first][4]=='trying' and ['fsync',r+'-state'] in lines[:first] and ['fsync',os.path.dirname(r)] in lines[:first],lines)
        said,lines=fix(r,watch=True); check('already on: nothing written, /dev/mem not opened for writing',said=='fix on' and not writes(lines) and not opened(lines,r),lines)
        said,lines=fix(r,'unfix',watch=True); check('unfix writes the driver\'s own two',said=='fix off' and writes(lines)==[(a,4,v) for a,v in zip(RESTS,STOCK)] and holds(r,b),lines)

        def untouched(what,said_want,blocks=None,state_want='other',**k):
            r,b=root(blocks,**k); said,lines=fix(r,watch=True)
            good=said==said_want and not writes(lines) and not opened(lines,r) and (not k.get('devmem',True) or holds(r,b))
            if state_want=='other': good=good and state(r)==f'other test {VERSION}\n'
            check(f'{what}: {said_want}, nothing written',good,(said,state(r),lines))
            return r,b
        def changed(record,at,rest=STOCK):
            m=memory(rest=rest); t=bytearray(m[HEAP]); p=record*0x28+at
            if at==0x18: t[p]^=3
            else: struct.pack_into('<i',t,p,struct.unpack_from('<i',t,p)[0]+5)
            m[HEAP]=bytes(t); return m
        for i in range(4):
            for at in (0,4,8,0xc,0x10,0x14,0x18,0x1c,0x20,0x24):
                if not (i>1 and at==0x10): untouched(f'record {i}, another value at +{at:#x}','fix other',changed(i,at))
        for what,m,word in (('a value','v','axis 2 has 305 as rest zone, at +0x1c, expected 300'),('the count','c','none of them has 4 in front')):
            x=changed(2,0x1c) if m=='v' else memory()
            if m=='c': x[DATA[0]+0xff4]=struct.pack('<I',5)
            r,b=root(x); q=run('fix',r+'-state',r); check(f'the log names {what} that is not right',word in q and q.endswith('fix other'),q)
        untouched('another value beside rest zones of 1','fix other',changed(2,0x1c,SMOOTH))
        for m in ((1782,1792,1688,1712),(1782,1792,400,3200)):
            r,b=root(memory(middle=m)); said,lines=fix(r,watch=True); check(f'middles of {m[2:]} at this start: on, and they stay',said=='fix on' and writes(lines)==[(a,4,1) for a in RESTS] and holds(r,b,SMOOTH),(said,lines))
        x=memory(); kdata(x,0x800,DELTA+HEAP); r,b=root(x); said,lines=fix(r,watch=True); check('a second pointer to the table, lower in memory: on',said=='fix on' and len(writes(lines))==2 and holds(r,b,SMOOTH),(said,lines))
        for m in ((1782,1792,399,1728),(1782,1792,1726,3201),(1782,1792,1726,1),(1792,1782,1726,1728)): untouched(f'middles of {m}','fix other',memory(middle=m))
        for m in (memory(rest=(300,1)),): r,b=root(m); said,lines=fix(r,watch=True); check('one of two already changed: both written, nothing else',said=='fix on' and all(w[0] in RESTS for w in writes(lines)) and holds(r,b,SMOOTH),(said,lines))
        for axes in (3,5):
            m=memory(); m[DATA[0]+0xff4]=struct.pack('<I',axes); untouched(f'{axes} axes in front of the pointer','fix other',m)
        m=memory(); m[HEAP]=table(axes=2); untouched('only two records','fix other',m)
        m=memory(); m[HEAP]=table()+table()[3*0x28:]; untouched('five records','fix other',m)
        m=memory(); m[HEAP+0x400000]=table(); kdata(m,0x4000,DELTA+HEAP+0x400000); m[DATA[0]+0x3ff4]=struct.pack('<I',4); untouched('two such tables','fix other',m)
        untouched('a static table','fix other',memory(static=True))
        m=memory(found=False); m[RESERVED[0]+0x200]=table(); kdata(m,0x1000,DELTA+RESERVED[0]+0x200); m[DATA[0]+0xff4]=struct.pack('<I',4); untouched('a table in reserved memory','fix other',m)
        untouched('no /dev/mem','fix other',devmem=False)
        untouched('addresses hidden in /proc/iomem','fix other',zero=True)
        r,b=root(devmem=False); os.makedirs(r+'/dev/mem'); said,lines=fix(r,watch=True); check('/dev/mem that cannot be read: fix other',said=='fix other' and not writes(lines),(said,lines))
        r,b=root(memory(found=False)); check('unfix with no table: off',fix(r,'unfix')=='fix off' and state(r)=='off\n')
        r,b=root(devmem=False); check('unfix without /dev/mem: off',fix(r,'unfix')=='fix off' and state(r)=='off\n')

        for text in ('trying\n','off\n','failed\n','garbage\n','',f'other test {VERSION}\n'):
            r,b=root(); open(r+'-state','w').write(text); said,lines=fix(r,watch=True)
            check(f'state {text.strip()!r}: skipped',said.startswith('fix skipped ') and not lines and holds(r,b) and state(r)==text,(said,lines))
        r,b=root(); os.makedirs(r+'-state'); said,lines=fix(r,watch=True); check('a state file that cannot be read: skipped',said=='fix skipped the state file cannot be read' and not writes(lines) and holds(r,b),said)
        r,b=root(); said,lines=fix(r,watch=True,at=r+'/nowhere/state'); check('a state file that cannot be written: failed, nothing written',said=='fix failed' and not writes(lines) and not opened(lines,r) and holds(r,b),(said,lines))
        r,b=root(); open(r+'-state','w').write(f'other {VERSION}\n'); check('as 0.3.9 left it: another KidsUI looks again',fix(r)=='fix on' and holds(r,b,SMOOTH) and state(r) is None)
        r,b=root(); open(r+'-state','w').write('other test Linux version of before\n'); check('another kernel is looked at again',fix(r)=='fix on' and holds(r,b,SMOOTH) and state(r) is None)

        for what,env in (('the second write fails',{'STICK_FAIL':'2'}),('the first write fails',{'STICK_FAIL':'1'}),('a write does not stick',{'STICK_LOSE':'2'}),
            ('something else changes afterwards',{'STICK_POKE':str(HEAP+0x28*3)})):
            r,b=root(); said,lines=fix(r,watch=True,env=env)
            check(f'{what}: failed, the driver\'s own rest zones are back',said=='fix failed' and rests(r+'/dev/mem')==STOCK and writes(lines)[-2:]==[(a,4,v) for a,v in zip(RESTS,STOCK)] and state(r)=='failed\n',(said,state(r),lines))
        r,b=root(); said,lines=fix(r,watch=True,env={'STICK_POKE':str(HEAP+4),'STICK_POKE_FIRST':'1'})
        check('the table changes before the first write: nothing written',said=='fix failed' and not writes(lines) and rests(r+'/dev/mem')==STOCK,(said,lines))
        r,b=root(); fix(r); said,lines=fix(r,'unfix',watch=True,env={'STICK_FAIL':'1+'})
        check('unfix that cannot write: failed, and off from the next start',said=='fix failed' and state(r)=='off\n',(said,state(r)))
    maths(W)
    shutil.rmtree(W)
    print('FAILED: '+', '.join(fails) if fails else 'All passed'); sys.exit(bool(fails))
if __name__=='__main__': main()
