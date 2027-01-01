"""The stick check: src/stick.c, built for this computer, on pretend /proc, /sys and /dev trees. Needs Linux and cc, or
the zig package of the build. Needs no root. test_handheld.py uses the fake files and the rolled stick made here."""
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
STOCK=(0x6f6,0x700,0x6f0,0x700)
def iomem(zero=False):
    rows=[(0,RAM,RAM_LEN,'System RAM'),(2,*CODE,'Kernel code'),(2,*DATA,'Kernel data'),(2,*RESERVED,'reserved'),(0,0x01c00000,0x1000,'/soc/uart')]
    return ''.join(' '*i+('00000000-00000000' if zero else f'{a:08x}-{a+n-1:08x}')+f' : {name}\n' for i,a,n,name in rows)
KALLSYMS=('ffffff8008080000 T _text\nffffff8009200000 D _sdata\nffffff80087f1000 t adc_joystick_init\n'
          'ffffff8008100000 T something_else\nffffff8009400000 B _end\nffffff8009000000 d joypad_table\t[joypad]\nffffff8008200000 T _text_other\n')
def table(rest=STOCK,axes=4):
    "the driver's records, one per axis"
    return b''.join(struct.pack('<iiiiiiB3xiii',0,(5,4,3,2)[i],4096,-4096,rest[i],2,1,(300,500,300,400)[i],450,450) for i in range(axes))
def kdata(blocks,at,value): blocks[DATA[0]+at]=struct.pack('<Q',value&M64)
def memory(delta=DELTA,rest=STOCK,found=True,static=False):
    "physical address -> bytes: the kernel's data with a pointer to the table, and pointers that must lead nowhere"
    b={}
    if found and not static:
        b[HEAP]=table(rest); kdata(b,0x1000,delta+HEAP); b[DATA[0]+0xff4]=struct.pack('<I',4)
    if static: b[DATA[0]+0x8000]=table(rest)
    # whole tables where nothing may be read, or where a pointer may not lead
    bad=table((0x111,0x222,0x333,0x444))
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

def build(W):
    compilers=[[c] for c in ('cc','gcc','clang') if shutil.which(c)]+[[sys.executable,'-m','ziglang','cc']]; last=''
    flags=['-std=gnu99','-Wall','-Werror','-g','-O1','-DKIDSUI_VERSION="test"',T+'/../src/stick.c']
    for cc in compilers:
        for san in (['-fsanitize=address,undefined'],['-fsanitize=undefined'],[]):
            r=subprocess.run(cc+flags+san+['-o',W+'/stick'],capture_output=True,text=True)
            if not r.returncode and subprocess.run([W+'/stick'],capture_output=True).returncode==2:
                print('built with',' '.join(cc+san))
                # a second build writes down every pread, to show what is read
                open(W+'/spy.c','w').write(SPY)
                r=subprocess.run(cc+flags+['-U_FORTIFY_SOURCE',W+'/spy.c','-Wl,--wrap=pread','-o',W+'/spy'],capture_output=True,text=True)
                if r.returncode: print(r.stderr)
                return not r.returncode
            last=r.stderr
    sys.exit('cannot build: '+last)
SPY=r'''
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
ssize_t __real_pread(int fd, void* to, size_t n, off_t at);
ssize_t __wrap_pread(int fd, void* to, size_t n, off_t at) {
	char link[64], name[4096];
	snprintf(link, sizeof(link), "/proc/self/fd/%d", fd);
	ssize_t len = readlink(link, name, sizeof(name)-1);
	name[len<0 ? 0 : len] = '\0';
	FILE* log = fopen(getenv("STICK_READS"), "a");
	if (log) { fprintf(log, "%lld %zu %s\n", (long long)at, n, name); fclose(log); }
	return __real_pread(fd, to, n, at);
}
'''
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
            log=r+'-reads'; os.makedirs(os.path.dirname(log),exist_ok=True); run('memory',r+'-report2',r,exe='spy',env={'STICK_READS':log})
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
    check('with the pointer, what is around it, and the fields by name','pointer to it is at +0x1000' in text and '-12: 4 (0x4)' in text and 'Axis 3:' in text and 'rest zone 1782, as expected' in text and 'DIFFERENT' not in text,text)
    check('the ranges never read are listed','0x48000000 - 0x481fffff' in text and '0x50000000 - 0x500fffff' in text)
    said,text,at=search(memory(rest=(0x500,)*4)); check('other values: other',said=='memory other' and 'DIFFERENT, expected 1782' in text,(said,text))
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
    if not spy: print('SKIP: reads were not watched, the second build failed')
    shutil.rmtree(W)
    print('FAILED: '+', '.join(fails) if fails else 'All passed'); sys.exit(bool(fails))
if __name__=='__main__': main()
