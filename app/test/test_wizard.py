"""Drives the real window against fake cards. Linux only.
Run "build-app.sh test" first. Needs mono, xvfb, imagemagick, mtools, dosfstools, fdisk, gdisk, libarchive-tools, p7zip-full."""
import os, subprocess, tempfile, time, sys, shutil, json
W=os.path.dirname(os.path.dirname(os.path.abspath(__file__))); T=tempfile.mkdtemp(prefix='kw'); CARDS=T+'/cards'; DL=T+'/dl'; SH=T+'/shots'
for d in (CARDS,DL,SH): os.makedirs(d)
sh=lambda c: subprocess.run(c,shell=True,capture_output=True,text=True,cwd=T)
fails=[]
def check(n,ok):
    print('PASS' if ok else 'FAIL',n); ok or fails.append(n)
def fake(path,mb,top,first='c'):
    sh(f"rm -f {path}; truncate -s {mb}M {path}; printf 'label: dos\\n2048,120000,c\\n130000,60000,83\\n' | sfdisk {path}; mkfs.vfat -F 32 -s 1 -n 'STOCK' --offset 2048 {path} 60000; mmd -i {path}@@1M ::/{top}")
# like the real thing: GPT, games partition numbered first but placed last
sh("truncate -s 1500M stock.img; printf 'label: gpt\\n1: start=200704, size=2800000, type=EBD0A0A2-B9E5-4433-87C0-68B6B72699C7, name=ROMS\\n2: start=73728, size=65536, name=boot\\n' | sfdisk stock.img; dd if=/dev/urandom of=stock.img bs=1M seek=36 count=30 conv=notrunc; mkfs.vfat -F 32 -s 8 -n STOCK --offset 200704 stock.img 1400000; mmd -i stock.img@@98M ::/anbernic; head -c 90M /dev/urandom > data.bin; mcopy -i stock.img@@98M data.bin ::/anbernic/")
sh(f"dd if=/dev/urandom of=pad.bin bs=1M count=60; 7z a -mx1 '{DL}/RG40XXV-V1.1.1.0-EN16GB-260521.7z' stock.img pad.bin; cp stock.img '{DL}/RG40XXH-V1.1.0.img'; zip -1 '{DL}/RG40XXV other.zip' stock.img")
def reset(n,mb): sh(f"rm -f {CARDS}/card{n}.img; truncate -s {mb}M {CARDS}/card{n}.img")
reset(1,16000); reset(2,64000); fake(CARDS+'/card3.img',16000,'MUOS')
DISP=':77'; xv=subprocess.Popen(['Xvfb',DISP,'-screen','0','800x680x24'],stderr=subprocess.DEVNULL); time.sleep(1)
env=dict(os.environ,KIDSUI_CARDS=CARDS,DISPLAY=DISP,TMPDIR=T)
log=open(T+'/log','w'); app=None
def start():
    global app
    app and app.poll() is None and app.kill()
    app=subprocess.Popen(['mono',W+'/../work/KidsUI-Wizard-test.exe'],env=env,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=log,text=True,bufsize=1)
def do(*c,ok=False):
    app.stdin.write('\t'.join(c)+'\n'); app.stdin.flush()
    while True:
        l=app.stdout.readline()
        if not l: raise SystemExit('the app closed: '+open(T+'/log').read()[-2000:])
        if l.startswith('> '): break
    r=l[2:].strip(); time.sleep(.15)
    if ok and r!='ok': raise Exception(f'{c}: {r}')
    return r
def until(f,sec=200):
    e=time.time()+sec
    while time.time()<e:
        if f(): return True
        time.sleep(.2)
    raise Exception('timeout: '+do('text'))
shot=lambda n: (time.sleep(.3),sh(f'DISPLAY={DISP} import -window root {SH}/{n}.png'))
def files(n): 
    o=json.loads(sh(f'sfdisk -J {CARDS}/card{n}.img').stdout)['partitiontable']['partitions'][0]['start']*512
    return sh(f'mdir -/ -b -a -i {CARDS}/card{n}.img@@{o} ::').stdout,o
def got(n,name):
    _,o=files(n); sh(f"rm -f x.bin; mcopy -n -i {CARDS}/card{n}.img@@{o} '::{name}' x.bin"); return open(T+'/x.bin','rb').read() if os.path.exists(T+'/x.bin') else b''
import zipfile,glob
z=zipfile.ZipFile(max(glob.glob(W+'/../release/KidsUI-*.zip'),key=lambda p: [int(n) for n in p.split('-')[-2].split('.')])); pk=lambda s: z.read([n for n in z.namelist() if n.endswith(s)][0])

def pick(slot,n,keep=False):
    do('check','mode1' if slot=='one' else 'mode2',ok=True)
    if slot!='one': do('check','slot'+slot,ok=True)
    if keep: do('check','keep',ok=True)
    shot('setup'+slot); do('click','next',ok=True); until(lambda: f'Reader {n},' in do('items','cards')); do('pick','cards',f'Reader {n},',ok=True); shot(f'card{n}')
def review(): do('click','next',ok=True)
def choose(f): do('file',f and DL+'/'+f); do('click','choose',ok=True)
def erase(): do('type','word','ERASE'); do('click','start',ok=True)
def finish(): until(lambda: do('has','again')=='1' or do('has','error')=='1')
def syscheck(n,label):
    d=json.loads(sh(f'sfdisk -J {CARDS}/card{n}.img').stdout)['partitiontable']['partitions'][0]; _,o=files(n)
    lo=sh(f"losetup -f --show -o {o} --sizelimit {d['size']*512} {CARDS}/card{n}.img").stdout.strip(); fs=sh(f'fsck.fat -n {lo}').returncode; sh(f'losetup -d {lo}')
    full=(d['start']+d['size'])*512/os.path.getsize(f'{CARDS}/card{n}.img'); used=os.stat(f'{CARDS}/card{n}.img').st_blocks*512
    check(label+': games partition fills the card and is clean',full>.999 and fs==0 and 'No problems' in sh(f'sgdisk -v {CARDS}/card{n}.img').stdout)
    check(label+': system and files are identical',sh(f'cmp -n {30*1048576} -i {36*1048576} stock.img {CARDS}/card{n}.img').returncode==0 and got(n,'anbernic/data.bin')==open(T+'/data.bin','rb').read())
    check(label+f': only real data was written ({used//1000000} MB)',used<320e6)
try:
    start(); shot('setup'); pick('1',3); check('muOS card gets a warning','muOS card' in do('get','warn'))
    do('click','back'); pick('1',1); review(); check('nothing is preselected or scanned','No file chosen' in do('text') and do('on','next')=='0' and 'RG40' not in do('text'))
    choose(''); check('cancelling the picker is fine',do('on','next')=='0' and do('has','error')=='0')
    choose('RG40XXH-V1.1.0.img'); shot('wrong'); check('the H image is refused',do('on','next')=='0')
    choose('RG40XXV-V1.1.1.0-EN16GB-260521.7z'); shot('system'); review()
    check('start is locked until ERASE is typed',do('on','start')=='0'); do('type','word','erase'); check('lower case is not enough',do('on','start')=='0')
    shot('confirm'); erase(); time.sleep(1); shot('prepare'); finish(); shot('done1')
    check('system card says to use both cards','both cards in' in do('text')); check('system card reports ready',do('get','title')=='The system card is ready'); syscheck(1,'two cards')
    check('start file is on the system card',got(1,'dmenu.bin')==pk('TF1 card/dmenu.bin')); check('nothing is left behind in Downloads',len(os.listdir(DL))==3)
    do('click','again'); check('goes on to SD2',do('has','full')=='1'); do('click','next',ok=True); until(lambda: 'Reader 2,' in do('items','cards')); do('pick','cards','Reader 2,',ok=True); review(); erase(); finish(); shot('done2')
    check('games card reports ready',do('get','title')=='The games card is ready'); f,o=files(2)
    check('games card has the package',got(2,'MinUI.zip')==pk('TF2 card/MinUI.zip') and 'Roms/Game Boy Advance (GBA)' in f)
    lo=sh(f'losetup -f --show -o {o} {CARDS}/card2.img').stdout.strip(); r=sh(f'fsck.fat -n {lo}'); sh(f'losetup -d {lo}'); check('games card file system is clean',r.returncode==0)
    sh(f"echo game > g.gba; mcopy -i {CARDS}/card2.img@@{o} g.gba '::/Roms/Game Boy Advance (GBA)/g.gba'; echo old > m; mcopy -o -i {CARDS}/card2.img@@{o} m ::MinUI.zip")
    start(); pick('2',2,True); review(); check('no ERASE needed when nothing is erased',do('has','word')=='0'); do('click','start',ok=True); finish()
    check('update keeps games and replaces KidsUI',got(2,'Roms/Game Boy Advance (GBA)/g.gba')==b'game\n' and got(2,'MinUI.zip')==pk('TF2 card/MinUI.zip'))
    sh('echo zip > b.zip'); _,o=files(1); check('no backup, no backup warning',(start(),pick('1',1),do('has','backup'))[-1]=='0')
    sh(f"mmd -i {CARDS}/card1.img@@{o} '::/KidsUI backup' '::/KidsUI backup/0123456789abcdef'; mcopy -i {CARDS}/card1.img@@{o} b.zip '::/KidsUI backup/0123456789abcdef/saves-000001.zip'")
    start(); pick('1',1); shot('backupcard'); check('a system card with a backup of saves gets a warning',do('has','backup')=='1' and 'backup of your saved games' in do('get','backup'))
    review(); choose('RG40XXV-V1.1.1.0-EN16GB-260521.7z'); review(); shot('backupconfirm'); check('and again before erasing, with ERASE still to type',do('has','backup')=='1' and do('on','start')=='0')
    start(); pick('1',1,True); check('keeping the card: no warning',do('has','backup')=='0')
    reset(1,64000); start(); pick('one',1); review(); choose('RG40XXV-V1.1.1.0-EN16GB-260521.7z'); review(); erase(); finish(); shot('doneone')
    check('one card reports ready',do('get','title')=='The card is ready'); syscheck(1,'one card')
    check('one card has the start file and KidsUI',got(1,'dmenu.bin')==pk('TF1 card/dmenu.bin') and got(1,'MinUI.zip')==pk('TF2 card/MinUI.zip') and 'Roms/Game Boy Advance (GBA)' in files(1)[0])
    start(); pick('one',1,True); review(); do('click','start',ok=True); finish(); check('one-card update keeps the system',got(1,'anbernic/data.bin')==open(T+'/data.bin','rb').read() and do('get','title')=='The card is ready')
    start(); pick('2',2); review(); fake(CARDS+'/card2.img',64000,'holiday'); hsh=lambda: sh(f'head -c 100M {CARDS}/card2.img|sha256sum').stdout; h=hsh(); erase(); until(lambda: do('has','error')=='1'); shot('swapped')
    check('a swapped card is not touched','swapped' in do('get','error') and h==hsh())
    start(); pick('1',2,True); review(); do('click','start',ok=True); until(lambda: 'Anbernic system card' in (do('get','error') if do('has','error')=='1' else '')); shot('refused'); check('start file is refused on a non-Anbernic card',h==hsh())
    start(); pick('one',1); review(); choose('RG40XXV other.zip'); review(); erase(); do('click','stop',ok=True); until(lambda: do('has','error')=='1'); check('stop works and is reported','Stopped' in do('get','error'))
    open(CARDS+'/ro1','w').close(); start(); pick('1',1); check('locked card is refused',do('on','next')=='0' and 'write-protected' in do('get','bad')); os.unlink(CARDS+'/ro1')
finally:
    app.poll() is None and app.kill(); xv.kill(); print('shots:',SH); fails and print(open(T+'/log').read()[-3000:]); [os.unlink(f) for f in glob.glob(CARDS+'/*.img')+glob.glob(DL+'/*')+glob.glob(T+'/*.img')+glob.glob(T+'/*.bin')]
print('FAILED: '+', '.join(fails) if fails else 'All passed'); sys.exit(bool(fails))
