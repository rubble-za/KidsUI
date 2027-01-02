"""A pretend RG40XX V: two cards, the real start file, installer and ARM programs in emulation.
Everything runs in its own process and mount space, so its power and kill commands cannot reach the computer."""
from PIL import Image,ImageChops
import io,os,sys,struct,subprocess,time,shutil,glob,zipfile,threading,select,tty,termios
T=os.path.dirname(os.path.abspath(__file__)); W=os.path.abspath(T+'/../work'); R=W+'/root64'; SHOTS=W+'/shots'; TMP=W+'/cards'
for d in (SHOTS,TMP): os.makedirs(d,exist_ok=True)
sh=lambda c,**k: subprocess.run(c,shell=True,capture_output=True,text=True,**k)
def ok(c):
    r=sh(c); assert r.returncode==0,(c,r.stderr); return r.stdout
PKG=max(glob.glob(T+'/../release/KidsUI-0.*.zip'),key=lambda p: tuple(map(int,p.split('-')[-2].split('.')))) # by number, 0.3.10 comes after 0.3.9
def pkg(suffix,z=PKG):
    z=zipfile.ZipFile(z); return z.read([n for n in z.namelist() if n.endswith(suffix)][0])
OLD_LOGO=b'BM'+bytes(8)+struct.pack('<IIiiHHI',54,40,640,480,1,24,0)+bytes(20)+bytes([90,40,10])*(640*480) # what another system left there
GAMES={'Game Boy (GB)':['Puzzle Pond.gb','Rocket Rabbit.gb'],'Super Nintendo Entertainment System (SFC)':['Star Farm.sfc']}
class Card:
    "a folder, mounted where the handheld mounts the card. The test computer's kernel may not have FAT32"
    def __init__(s,name,mb=0): s.p=f'{TMP}/{name}'; shutil.rmtree(s.p,ignore_errors=True); os.makedirs(s.p)
    def put(s,data,to):
        f=s.p+'/'+to; os.makedirs(os.path.dirname(f),exist_ok=True); open(f,'wb').write(data if isinstance(data,bytes) else data.encode()); os.chmod(f,0o755)
    def get(s,f): return open(s.p+'/'+f,'rb').read() if os.path.exists(s.p+'/'+f) else None
    def has(s,f): return os.path.exists(s.p+'/'+f)
SHARED='.userdata/shared/'
def answer_text(word): return f'KidsUI answer 1 {word}\n'
def answered(c):
    "a games card that has been through the first setup: kids mode on, the welcome pages still to come"
    version=zipfile.ZipFile(io.BytesIO(pkg('TF2 card/MinUI.zip'))).read('.system/kidsui-version')
    c.put(version,SHARED+'kidsui-version'); c.put(answer_text('on'),SHARED+'kidsui-answer'); c.put('1\n',SHARED+'kidsui-welcome')
def cards(games=True,fresh=False):
    "the system card and the games card. fresh: a games card KidsUI has never seen, which gets the first setup"
    a,b=Card('tf1',300),Card('tf2',1000); a.put(pkg('TF1 card/dmenu.bin'),'dmenu.bin'); b.put(pkg('TF2 card/MinUI.zip'),'MinUI.zip')
    if games: add_games(b)
    if not fresh: answered(b)
    return a,b
def kids_off(c,system=None):
    "kids mode switched off on the card, as the adult menu leaves it: also the copy on the system card"
    if c.has(SHARED+'enable-kids-mode'): os.unlink(c.p+'/'+SHARED+'enable-kids-mode')
    c.put(answer_text('off'),SHARED+'kidsui-answer')
    if c.has(SHARED+'kidsui-card'): (system or c).put(answer_text('off'),f"KidsUI setup/{c.get(SHARED+'kidsui-card').decode().strip()}.txt")
def add_games(b):
    subprocess.run(['python3',T+'/mkrom.py',TMP+'/rom'],check=True); rom=open(TMP+'/rom','rb').read()
    for d,fs in GAMES.items():
        for f in fs: b.put(rom,f'Roms/{d}/{f}')
xv=None
import atexit; atexit.register(lambda: xv and xv.kill())
class Device:
    "one power-on. The next one is a new Device with the same cards"
    K=dict(UP=103,DOWN=108,LEFT=105,RIGHT=106,A=304,B=305,X=307,Y=306,START=311,SELECT=310,MENU=312,L1=308,R1=309,L2=314,R2=315,L3=313,PLUS=115,MINUS=114,POWER=116)
    def __init__(s,tf1,tf2,battery=90,charging=False,proc={},mem=None):
        global xv
        for d in glob.glob('/proc/[0-9]*'): # an earlier run that broke off
            try: os.readlink(d+'/root')==R and os.kill(int(d[6:]),9)
            except OSError: pass
        if not xv or xv.poll() is not None: sh('pkill -f "Xvfb :78"'); xv=subprocess.Popen(['Xvfb',':78','-screen','0','640x480x24'],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,start_new_session=True); time.sleep(1)
        for f in glob.glob(R+'/tmp/*')+glob.glob(R+'/run/*')+glob.glob(R+'/dev/shm/*')+glob.glob(R+'/dev/input/*')+glob.glob(R+'/dev/mmcblk*'): shutil.rmtree(f) if os.path.isdir(f) and not os.path.islink(f) else os.unlink(f)
        B=R+'/sys/class/power_supply/axp2202-battery/'; open(B+'capacity','w').write(f'{battery}\n')
        os.makedirs(R+'/sys/class/power_supply/axp2202-usb',exist_ok=True); s.charge(charging)
        # the light controller of the stick: a serial port whose other end is read here
        open(B+'mcu_pwr','w').write('0\n'); open(R+'/dev/ttyS5','a').close()
        s.tty,s.port=os.openpty(); tty.setraw(s.port); port=os.ttyname(s.port); s.frame=None; s.lit=False; s.stop=threading.Event()
        s.reader=threading.Thread(target=s._lights,daemon=True); s.reader.start()
        # deep sleep: writing to power/state blocks until wake_deep() reads it, as a real suspend blocks
        os.makedirs(R+'/sys/power',exist_ok=True); os.makedirs(R+'/sys/class/disp/disp/attr',exist_ok=True)
        for f in ('power/state','class/graphics/fb0/blank','class/disp/disp/attr/color_temperature'):
            if os.path.lexists(R+'/sys/'+f): os.unlink(R+'/sys/'+f)
        os.mkfifo(R+'/sys/power/state'); open(B+'os_sleep','w').close()
        for e in ('event0','event1','keymon'): os.mkfifo(f'{R}/dev/input/{e}')
        s.fd={e:os.open(f'{R}/dev/input/{e}',os.O_RDWR|os.O_NONBLOCK) for e in ('event0','event1','keymon')}
        os.makedirs(tf1.p+'-boot',exist_ok=True); boot=tf1.p+'-boot/bootlogo.bmp'
        if not tf1.has('nextui-h700.log'): open(boot,'wb').write(OLD_LOGO)
        s.cards=(tf1,tf2); second=f"mount --bind '{tf2.p}' cards/2; : > dev/mmcblk1p1;" if tf2 else ''
        over='' # proc: name -> what the handheld finds in /proc/<name> instead, bytes or a file
        for n,x in proc.items():
            if isinstance(x,bytes): f=f'{TMP}/proc-{n}'; open(f,'wb').write(x); x=f
            over+=f"mount --bind '{x}' proc/{n}; "
        # mem: a file that is the handheld's /dev/mem. Without it there is none
        if os.path.lexists(R+'/dev/mem'): os.unlink(R+'/dev/mem')
        if mem: open(R+'/dev/mem','w').close(); over+=f"mount --bind '{mem}' dev/mem; "
        inner=f'''mount --make-rprivate /; mount --bind {R} {R}; cd {R}; mount -t proc proc proc; [ -e proc/sysrq-trigger ] && mount --bind /dev/null proc/sysrq-trigger
{over}
mount --bind {port} dev/ttyS5; mkdir -p cards/2; mount --bind '{tf1.p}' mnt/mmc; mount --bind '{tf1.p}-boot' cards/boot; {second} exec setpriv --bounding-set -sys_boot,-sys_rawio,-sys_module,-sys_time chroot {R} /bin/sh -c 'export PATH=/usr/bin:/bin:/usr/sbin:/sbin; /bin/sh /mnt/mmc/dmenu.bin; echo $? > /run/ended; kill -9 -1' '''
        s.log=open(W+'/device.log','w'); s.p=subprocess.Popen(['unshare','--mount','--pid','--fork','--uts','--ipc','sh','-c',inner],stdout=s.log,stderr=s.log,env={'PATH':os.environ['PATH']})
    def _lights(s):
        "keeps the whole frames: mode, brightness, payload, checksum. Without power the controller hears and keeps nothing"
        b=b''
        while not s.stop.is_set():
            got=os.read(s.tty,4096) if select.select([s.tty],[],[],.2)[0] else b''
            if s._read('class/power_supply/axp2202-battery/mcu_pwr')=='0': b=b''; s.frame=None; continue
            b+=got
            while b:
                n=6 if b[0] in (5,6) else 51 if b[0] in (1,2,3,4) else 0
                if len(b)<n: break
                if not n or sum(b[:n-1])&255!=b[n-1]: b=b[1:]; continue
                f,b=b[:n],b[n:]; s.frame=(f[0],f[1],tuple(f[2:5]))
                if f[1] and (f[0]>4 or any(f[2:-1])): s.lit=True # set s.lit=False to watch from now on
    def _read(s,f):
        try: return open(f'{R}/sys/{f}').read().strip()
        except OSError: return ''
    def deep(s): return s._read('class/power_supply/axp2202-battery/os_sleep')=='16' # the script writes this right before it suspends
    def wake_deep(s,cause=None):
        "end deep sleep, after cause(). The kernel turns the screen on again"
        if cause: cause()
        open(R+'/sys/class/power_supply/axp2202-battery/os_sleep','w').close(); open(R+'/sys/class/graphics/fb0/blank','w').write('0\n')
        f=os.open(R+'/sys/power/state',os.O_RDONLY|os.O_NONBLOCK); e=time.time()+20
        try:
            while True:
                try:
                    if os.read(f,16): return
                except BlockingIOError: pass
                assert time.time()<e,'nothing is suspending'; time.sleep(.1)
        finally: os.close(f)
    def screen_off(s): return s._read('class/graphics/fb0/blank')=='1'
    def light(s): return s.frame # mode, brightness, colour of the first pixel. None before the first frame
    def speed_ok(s): return termios.tcgetattr(s.port)[4:6]==[termios.B115200]*2 # the light understands nothing else
    def charge(s,on,left=3600,capacity=None):
        if capacity is not None: open(R+'/sys/class/power_supply/axp2202-battery/capacity','w').write(f'{capacity}\n')
        for f,v in (('axp2202-battery/status','Charging' if on else 'Discharging'),('axp2202-battery/time_to_full_now',left if on else 0),('axp2202-usb/online',int(on))): open(R+'/sys/class/power_supply/'+f,'w').write(f'{v}\n')
    @property
    def on(s): return s.p.poll() is None
    def procs(s):
        "programs of the handheld by name -> pid on the computer"
        o={}; seen={}
        for d in glob.glob('/proc/[0-9]*'):
            try:
                if os.readlink(d+'/root')!=R: continue
                a=[x for x in open(d+'/cmdline').read().split('\0') if x]
                seen[int(d[6:])]=a,int(open(d+'/stat').read().rsplit(')',1)[1].split()[1])
            except OSError: pass
        for p,(a,parent) in seen.items():
            if parent in seen and seen[parent][0]==a: continue # a copy that is about to start another program, not the program itself
            for x in a[:3]:
                if x.endswith(('.elf','dmenu.bin','launch.sh','curl')): o[os.path.basename(x)]=p; break
        return o
    def running(s,n): return n in s.procs()
    def asleep(s):
        "NextUI pauses the volume key program for as long as it sleeps"
        p=s.procs().get('keymon.elf') # gone while switching off
        if p is None: return False
        try: return open(f'/proc/{p}/stat').read().rsplit(')',1)[1].split()[0]=='T'
        except OSError: return False
    def nap(s,during=None):
        "sleep and wake with the power button. during() runs while asleep"
        s.tap('POWER',t=0); s.until(s.asleep,20,'the handheld never went to sleep'); time.sleep(3)
        if during: during()
        for _ in range(3):
            s.tap('POWER',t=0); e=time.time()+5
            while s.asleep() and time.time()<e: time.sleep(.2)
            if not s.asleep(): break
        else: raise Exception('the handheld did not wake up')
        time.sleep(2)
    def has(s,f,n=2): return s.cards[n-1].has(f)
    def tmp(s,f): return os.path.exists(f'{R}/tmp/{f}')
    def ran(s,f): return open(f'{R}/run/{f}').read().split() if os.path.exists(f'{R}/run/{f}') else []
    def until(s,f,sec=60,what=''):
        e=time.time()+sec
        while time.time()<e:
            try:
                if f(): return True
            except (AssertionError,OSError): pass
            time.sleep(.2)
        s.shot('timeout'); raise Exception('timeout '+what+' '+str(s.on and s.procs())+(' asleep' if s.asleep() else ' awake')+' '+' '.join(s.ran('power')))
    def ev(s,k,v,type=1):
        code=s.K[k] if type==1 else k; os.write(s.fd['event0' if k=='POWER' else 'event1'],struct.pack('<qqHHi',0,0,type,code,v))
    def volume_key(s,*ks):
        "for the volume key program: hold all, let go"
        for v in (1,0):
            for k in ks: os.write(s.fd['keymon'],struct.pack('<qqHHi',0,0,1,s.K[k],v)); time.sleep(.15)
        time.sleep(.5)
    def axis(s,code,v): s.ev(code,v,3)
    def tap(s,*ks,t=.7,hold=.3): # the D-pad repeats from .3 on, which would count twice
        for k in ks: s.ev(k,1); time.sleep(.12 if k in ('MENU','SELECT') else min(hold,.2) if k in ('UP','DOWN','LEFT','RIGHT') else hold); s.ev(k,0); time.sleep(t) # held longer, MENU and SELECT do something else
    def combo(s,*ks,t=1.8):
        for k in ks: s.ev(k,1)
        time.sleep(t)
        for k in ks: s.ev(k,0)
        time.sleep(.8)
    def same(s,a,b):
        "allows for a slightly different shade of the selected line"
        x,y=(Image.open(f'{SHOTS}/{n}.png').convert('RGB') for n in (a,b)); return max(m for _,m in ImageChops.difference(x,y).getextrema())<80
    def shot(s,n): sh(f'DISPLAY=:78 import -window root {SHOTS}/{n}.png')
    def settle(s,sec=60):
        "wait for a steady picture that is not black"
        e=time.time()+sec; last=None; same=0
        while time.time()<e:
            s.shot('now'); i=Image.open(SHOTS+'/now.png').convert('RGB'); x=i.tobytes()
            same=same+1 if x==last and i.getextrema()!=((0,0),)*3 else 0
            if same>=2: return
            last=x; time.sleep(.7)
        raise Exception('no steady picture')
    def close(s):
        if s.on: sh(f'pkill -9 -P {s.p.pid}'); s.p.kill() 
        s.p.wait(); time.sleep(.5)
        s.stop.set(); s.reader.join()
        for f in [*s.fd.values(),s.tty,s.port]: os.close(f)
