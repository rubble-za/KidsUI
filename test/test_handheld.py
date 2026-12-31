"""Whole-handheld tests: install, kids mode, adult mode, updates. Run as root after build.sh and setup.sh.
usage: test_handheld.py [part ...]    Screenshots land in work/shots/."""
import sys,json,re,threading,http.server,functools,socket,http.client
from harness import *
sys.path.insert(0,T+'/../tools'); import release
from PIL import Image
KEY=T+'/../private/signing-key.pem'; fails=[]
def check(n,good): print('PASS' if good else 'FAIL',n,flush=True); good or fails.append(n)
def px(n): return Image.open(f'{SHOTS}/{n}.png').tobytes()
S='.userdata/shared/'; COMBO=('L1','R2','SELECT','X')
# the adult menu (settings.elf) from the top, as an RG40XX V shows it, and its submenus. A tool gets its own name in TOOLS
MAIN=['lock','mode','update','files','network','bluetooth','display','system','appearance','controls','code','ingame','tools','anbernic','about']
SUB=dict(appearance=['colours'],controls=['test','stick'],code=['change','welcome'])
def top(n): return Image.open(f'{SHOTS}/{n}.png').convert('RGB').crop((0,0,640,400)) # without the button hints
def same_top(a,b): return max(m for _,m in ImageChops.difference(top(a),top(b)).getextrema())<80
def tools(): # as the menu lists them
    z=zipfile.ZipFile(io.BytesIO(pkg('TF2 card/MinUI.zip')))
    return sorted(n.split('/')[2][:-4] for n in z.namelist() if re.fullmatch(r'Tools/h700/[^/]+\.pak/launch\.sh',n) and n.split('/')[2] not in ('Settings.pak','Input.pak'))
def boot(a,b,welcome=True,**k):
    d=Device(a,b,**k); d.until(lambda: d.running('nextui.elf'),90,'boot'); d.settle()
    if welcome and d.tmp('kidsui-welcome'): through(d)
    return d
def through(d):
    for _ in range(3): d.tap('A',t=1.5)
    d.until(lambda: not d.tmp('kidsui-welcome'),10,'welcome'); d.settle()
def code(d,c='1337',send=True):
    for i,ch in enumerate(c):
        for _ in range(int(ch)): d.tap('UP',t=.2)
        if i<3: d.tap('RIGHT',t=.2)
    if send: d.tap('A',t=1.5)
def in_menu(d): d.until(lambda: d.running('settings.elf'),30,'menu'); d.settle()
def in_list(d): d.until(lambda: not d.running('settings.elf') and d.running('nextui.elf'),30,'list'); d.settle()
def unlock(d):
    d.combo(*COMBO); code(d); time.sleep(1)
    if not d.tmp('kidsui-adult'): print('a press got lost in the slow emulation, typing the code again',flush=True); code(d)
    d.until(lambda: d.tmp('kidsui-adult'),5,'unlock'); in_menu(d)
def pick(d,i):
    for _ in range(i): d.tap('DOWN',t=.3)
    d.tap('A',t=1.5)
def row(d,name): # from the top of the menu, also to an item in a submenu
    for menu,items in SUB.items():
        if name in items: pick(d,MAIN.index(menu)); d.shot('m_'+menu); pick(d,items.index(name)); return
    for _ in range(MAIN.index(name)): d.tap('DOWN',t=.3)
    d.shot('m_at_'+name); d.tap('A',t=1.5)
    if name=='tools': d.shot('m_tools')
def play(d):
    d.tap('A',t=1); d.settle(); d.tap('A'); d.until(lambda: d.running('minarch.elf'),30,'game'); time.sleep(6)

def install():
    a,b=cards(); d=Device(a,b); time.sleep(2.4); d.shot('install'); d.until(lambda: d.running('nextui.elf'),90,'boot'); d.settle(); check('the welcome pages come first',d.tmp('kidsui-welcome')); through(d); d.shot('home')
    check('installs by itself and starts in kids mode',not b.has('MinUI.zip') and b.has(S+'enable-kids-mode'))
    check('the power-on picture is replaced and the old one kept',open(a.p+'-boot/bootlogo.bmp','rb').read()==open(W+'/n/splash/bootlogo.bmp','rb').read() and a.get('bootlogo-before-kidsui.bmp')==OLD_LOGO)
    d.tap('SELECT',t=1.5); d.shot('k2'); check('SELECT does nothing in the list',d.same('home','k2'))
    play(d); d.shot('game'); d.combo('MENU','SELECT',t=.3); time.sleep(2); d.shot('gmenu'); check('MENU+SELECT cannot quit a game',d.running('minarch.elf'))
    d.tap('DOWN',t=1.5); d.tap('A',t=1.5); d.shot('remind'); d.tap('B',t=1.5); check('the reminder comes before quitting',not d.same('remind','gmenu') and d.running('minarch.elf'))
    d.tap('DOWN',t=1.5); d.tap('A',t=1.5); d.tap('DOWN',t=1.5); d.tap('A',t=1); d.until(lambda: not d.running('minarch.elf') and d.running('nextui.elf'),60,'quit'); check('Quit game goes back to the list',True)
    d.close()
def welcome():
    a,b=cards(); d=boot(a,b,welcome=False); d.shot('v1'); check('a fresh install shows the welcome',d.tmp('kidsui-welcome')); d.tap('A',t=1.5); d.shot('v2'); d.tap('A',t=1.5); d.shot('v3'); d.tap('B',t=1.5); d.shot('v2b'); check('A goes on and B goes back',len({px('v1'),px('v2'),px('v3')})==3 and px('v2')==px('v2b')); d.close()
    d=boot(a,b,welcome=False); check('switching off halfway shows it again',d.tmp('kidsui-welcome')); through(d); d.shot('v_home'); d.close()
    d=boot(a,b,welcome=False); check('after that it stays away',not d.tmp('kidsui-welcome')); unlock(d); row(d,'welcome'); d.shot('v_on'); check('adult mode switches it on for the next start only',b.has(S+'kidsui-welcome') and not d.tmp('kidsui-welcome')); d.tap('A',t=1); check('and off again',not b.has(S+'kidsui-welcome')); d.tap('A',t=1); d.close()
    d=boot(a,b,welcome=False); check('it shows once more',d.tmp('kidsui-welcome')); through(d); check('and is off after that',not b.has(S+'kidsui-welcome')); d.close()
def colours():
    a,b=cards(); d=boot(a,b); d.shot('c_home'); d.tap('MENU',t=1.5); d.shot('c_pick'); d.tap('RIGHT',t=1); d.tap('DOWN',t=1); d.shot('c_blue'); check('MENU opens the colours, without a code',not d.same('c_pick','c_home') and not d.same('c_blue','c_pick') and not d.tmp('kidsui-adult'))
    d.tap('B',t=1); d.settle(); d.shot('c_back'); check('B keeps the old colour',d.same('c_back','c_home'))
    # 28 degrees off straight: a diagonal, although up and down alone is less than half way
    d.tap('MENU',t=1.5); d.axis(2,3616); d.axis(3,1923); time.sleep(.2); d.axis(2,0); d.axis(3,0); time.sleep(1); d.shot('c_stick'); check('the stick reaches diagonals as easily as straight directions',d.same('c_stick','c_blue') and not d.same('c_stick','c_pick')); d.tap('B',t=1); d.settle()
    d.tap('MENU',t=1.5); d.tap('LEFT',t=1); d.tap('DOWN',t=1); d.shot('c_pink'); d.tap('A',t=1); d.settle(); d.shot('c_new'); play(d); d.tap('MENU',t=2.5); d.shot('c_game'); d.close(); d=boot(a,b); d.shot('c_again')
    check('A keeps the new colour, also after a restart',not d.same('c_new','c_home') and b'color2=0xb01e68' in (b.get(S+'minuisettings.txt') or b'').lower()); unlock(d); d.shot('c_adult'); row(d,'colours'); d.shot('c_adult2'); check('the adult menu has it too',d.same('c_adult2','c_pink')); d.close()
def adult():
    a,b=cards(); d=boot(a,b); d.shot('a_home'); d.combo(*COMBO[:3]); d.shot('a_three'); check('three of the four buttons do nothing',d.same('a_home','a_three'))
    d.combo(*COMBO); d.shot('a_code'); check('the combo asks for the code',not d.same('a_code','a_home') and not d.tmp('kidsui-adult'))
    for _ in range(3): code(d,'1111')
    d.shot('a_wait'); code(d); check('three wrong codes give a wait',not d.tmp('kidsui-adult')); d.tap('B'); time.sleep(31)
    saved=lambda: b.get('.userdata/h700/msettings.bin') or b''
    def moved(*ks): x=saved(); d.volume_key(*ks); y=saved(); return {i for i in range(len(y)) if x[i:i+1]!=y[i:i+1]}
    d.volume_key('MINUS'); vol=moved('PLUS'); check('SELECT with volume only changes the volume for kids',len(vol)>0 and moved('SELECT','MINUS')==vol)
    unlock(d); d.shot('a_menu'); check('1337 opens the adult menu',True); temp=moved('SELECT','PLUS'); check('and the colour temperature for adults',len(temp)>0 and not temp&vol); d.tap('B',t=2); in_list(d); d.shot('a_list'); check('the list shows adult mode',not d.same('a_list','a_home') and d.tmp('kidsui-adult')); check('Tools is not in the game list',same_top('a_list','a_home'))
    d.tap('MENU',t=1.5); in_menu(d); d.shot('a_menu2'); check('MENU opens the adult menu',d.same('a_menu2','a_menu'))
    d.nap(); in_list(d); d.shot('a_relocked'); check('sleep locks it, also inside the menu',not d.tmp('kidsui-adult') and d.same('a_relocked','a_home'))
    def clock():
        unlock(d); row(d,'tools'); pick(d,tools().index('Clock')); d.until(lambda: d.running('clock.elf') and not d.running('settings.elf'),30,'clock'); time.sleep(2)
    clock(); d.shot('a_clock'); check('a tool opens from Tools',True); os.kill(d.procs()['clock.elf'],9); in_menu(d); d.shot('a_menu3'); check('and the menu comes back after it',d.same('a_menu3','a_menu')); d.tap('B',t=2); in_list(d)
    d.tap('MENU',t=1.5); in_menu(d); row(d,'tools'); pick(d,tools().index('Clock')); d.until(lambda: d.running('clock.elf'),30,'clock'); time.sleep(2); d.nap(); in_list(d); d.shot('a_relocked2'); check('sleep locks it, also inside a tool',not d.tmp('kidsui-adult') and not d.running('clock.elf') and d.same('a_relocked2','a_home'))
    unlock(d); d.tap('B',t=2); in_list(d); d.tap('A',t=1); d.settle(); d.tap('A'); d.until(lambda: d.running('minarch.elf'),30); time.sleep(6); d.tap('MENU',t=2.5); d.shot('a_gmenu')
    d.tap('B',t=1); d.combo('MENU','SELECT',t=.3); time.sleep(2); check('no save state from MENU+SELECT either',d.running('minarch.elf') and not glob.glob(b.p+'/.userdata/shared/*/*.st*')); d.tap('B',t=1)
    d.nap(); d.tap('MENU',t=2.5); d.shot('a_gmenu2'); check('sleep in a game locks the game menu',not d.same('a_gmenu','a_gmenu2') and not d.tmp('kidsui-adult')); d.close()
    d=boot(a,b); unlock(d); row(d,'mode'); check('kids mode can be switched off',not b.has(S+'enable-kids-mode')); d.close()
    d=boot(a,b); d.shot('a_off'); check('and stays off after a restart',not b.has(S+'enable-kids-mode') and not d.same('a_off','a_home'))
    d.tap('MENU',t=1.5); in_menu(d); d.shot('a_menu_off'); check('MENU then opens the menu without a code',not d.tmp('kidsui-adult')); d.tap('B',t=2); in_list(d); d.close()
def controls():
    a,b=cards(); d=boot(a,b); unlock(d); row(d,'test'); d.shot('t_empty')
    for k in [k for k in d.K if k!='POWER']: d.tap(k,t=.15)
    d.tap('POWER',t=.2)
    for _ in range(12):
        for c in (16,17):
            for v in (1,0,-1,0): d.axis(c,v); time.sleep(.09)
    d.shot('t_hat')
    for c,v in ((2,4096),(2,-4096),(2,0),(3,4096),(3,-4096),(3,900)): d.axis(c,v); time.sleep(.3)
    d.shot('t_full'); d.ev('X',1); time.sleep(1.2); d.shot('t_hold'); time.sleep(3); d.ev('X',0); time.sleep(1); d.shot('t_exit'); check('quick D-pad presses as an axis do not close the test',not d.same('t_hat','t_exit')); check('holding a button for 3 seconds leaves the test',not d.same('t_exit','t_hold') and d.tmp('kidsui-adult'))
    d.axis(3,0); d.tap('DOWN',t=.5); d.tap('A',t=1.5); d.axis(2,300); d.axis(3,-200); time.sleep(.5); d.shot('s1'); d.tap('A',t=2.5)
    for x,y in ((2300,-200),(300,1800),(-1700,-200),(300,-2200),(300,-200)): d.axis(2,x); d.axis(3,y); time.sleep(.4)
    d.shot('s2'); d.tap('A',t=1); d.shot('s3'); d.tap('A',t=1.5); got=(b.get(S+'kidsui-stick.txt') or b'').decode(); print(got); check('calibration is saved',got.split('\n')[:2]==['0 -1700 300 2300','1 -2200 -200 1800']); d.close()
def anbernic():
    a,b=cards(); d=boot(a,b); unlock(d); row(d,'anbernic'); d.shot('an'); d.tap('A'); d.until(lambda: not d.on,40,'restart'); check('restarts for the Anbernic menu',d.ran('power')==['reboot']); d.close()
    d=Device(a,b); d.until(lambda: d.ran('stock-menu'),40,'stock'); check('opens it once',not b.has(S+'open-anbernic-once')); d.close()
    d=boot(a,b); check('and KidsUI is back after that',not d.ran('stock-menu')); d.close()
class Web:
    def __init__(s):
        s.dir=TMP+'/web'; shutil.rmtree(s.dir,ignore_errors=True); os.makedirs(s.dir); s.asked=[]
        me=s
        class H(http.server.SimpleHTTPRequestHandler):
            def __init__(h,*a,**k): super().__init__(*a,directory=me.dir,**k)
            def log_message(h,*a): pass
            def do_GET(h): me.asked.append(h.path); super().do_GET()
            def copyfile(h,i,o):
                try:
                    while True:
                        x=i.read(1<<16)
                        if not x: break
                        o.write(x); time.sleep(me.slow)
                except OSError: pass
        s.slow=0; s.H=H; s.up()
    def up(s): s.h=http.server.ThreadingHTTPServer(('127.0.0.1',8099),s.H); threading.Thread(target=s.h.serve_forever,daemon=True).start()
    def down(s): s.h.shutdown(); s.h.server_close()
    def offer(s,version,data,key=KEY,platform='h700',change=None,serve=None):
        import hashlib
        t=release.info(key,version,len(data),hashlib.sha256(data).hexdigest(),'Test notes',platform); t=change(t) if change else t
        open(s.dir+'/kidsui-update.txt','wb').write(t); open(s.dir+'/kidsui-update.zip','wb').write(data if serve is None else serve)
def updates():
    w=Web(); a,b=cards(); b.put('http://127.0.0.1:8099/\n',S+'kidsui-update-url.txt'); d=boot(a,b); unlock(d); row(d,'update'); time.sleep(3); d.shot('u_none'); d.tap('A'); 
    v=b.get('.system/kidsui-version').decode().strip(); small=os.urandom(3000000); part=lambda: b.has('kidsui-update.part') or b.has('MinUI.zip')
    def again(n,wait=4): d.tap('A',t=1); time.sleep(wait); d.shot(n)  # the menu stays on Updates
    other=TMP+'/other.pem'; sh(f'rm -f {other}'); release.run('openssl','genpkey','-algorithm','ed25519','-out',other)
    w.offer(v,small); again('u_same'); d.tap('A'); w.offer('0.0.9',small); again('u_old'); d.tap('A'); check('the same or an older version is not offered',d.same('u_same','u_old') and '/kidsui-update.zip' not in w.asked)
    for n,k in (('someone else\'s key',dict(key=other)),('a changed description',dict(change=lambda t:t.replace(b'version=9.0.0',b'version=9.0.1'))),('another device',dict(platform='tg5040')),('a broken file',dict(change=lambda t:b'<html>'+t))):
        w.offer('9.0.0',small,**k); again('u_bad'); d.tap('A'); check('refuses '+n,'/kidsui-update.zip' not in w.asked and not part())
    w.offer('9.0.0',small,serve=small[:-1]+bytes([small[-1]^1])); again('u_offer'); d.tap('A',t=4); d.shot('u_damaged'); check('a damaged download is thrown away','/kidsui-update.zip' in w.asked and not part()); d.tap('A')
    w.offer('9.0.0',small); w.slow=.4; again('u_offer2'); d.tap('A',t=4); d.shot('u_loading'); d.tap('B',t=2); check('a download can be cancelled',not part() and d.running('settings.elf')); w.slow=0
    w.down(); late=threading.Timer(5,w.up); late.start(); d.tap('A',t=1); time.sleep(10); d.shot('u_late'); late.join(); check('waits for a connection that is not there yet',d.same('u_late','u_offer')); d.tap('B'); d.close()
    d=boot(a,b,battery=20); unlock(d); row(d,'update'); time.sleep(4); d.tap('A',t=1.5); d.shot('u_battery'); check('a low battery stops it',not part()); d.close()
    # a real one, with kids mode switched off by the parent
    os.unlink(b.p+'/'+S+'enable-kids-mode'); p=TMP+'/next.zip'; open(p,'wb').write(pkg('TF2 card/MinUI.zip')); os.makedirs(TMP+'/n/.system',exist_ok=True); open(TMP+'/n/.system/kidsui-version','w').write('9.0.0\n'); ok(f'cd {TMP}/n && zip -q {p} .system/kidsui-version')
    w.offer('9.0.0',open(p,'rb').read()); b.put('mine','Saves/GB/Puzzle Pond.gb.sav'); d=boot(a,b); d.combo(*COMBO); in_menu(d); row(d,'update'); time.sleep(4); d.shot('u_real'); d.tap('A'); d.until(lambda: not d.on,90,'update'); check('downloads, then restarts',b.has('MinUI.zip') and d.ran('power')==['reboot']); d.close()
    d=Device(a,b); time.sleep(2.4); d.shot('u_install'); d.until(lambda: d.running('nextui.elf'),90,'boot'); d.settle(); check('an update does not show the welcome',not d.tmp('kidsui-welcome'))
    check('the update is installed',b.get('.system/kidsui-version')==b'9.0.0\n' and not b.has('MinUI.zip')); check('saves and the kids mode choice are kept',b.get('Saves/GB/Puzzle Pond.gb.sav')==b'mine' and not b.has(S+'enable-kids-mode')); d.close(); w.down()
def layouts():
    a,b=cards(); d=Device(a,None); d.until(lambda: d.ran('stock-menu'),40,'stock'); check('without the games card the Anbernic menu opens',True); d.close()
    a,_=cards(False); a.put(pkg('TF2 card/MinUI.zip'),'MinUI.zip'); add_games(a); a.put('x','anbernic/x')
    for n in ('one card installs','one card starts again'): d=boot(a,None); check(n,not a.has('MinUI.zip') and a.has('.system/h700/bin/nextui.elf') and not d.ran('stock-menu')); d.close()
    old=T+'/../release/KidsUI-0.2.0-RG40XX.zip'
    if os.path.exists(old):
        a,b=cards(); a.put(pkg('TF1 card/dmenu.bin',old),'dmenu.bin'); z=zipfile.ZipFile(io.BytesIO(pkg('TF2 card/MinUI.zip',old))); z.extractall(b.p); sh(f'chmod -R a+x {b.p}/.system'); b.put('2468',S+'kidsui-code.txt'); b.put('mine','Saves/GB/Puzzle Pond.sav')
        d=boot(a,b); d.shot('o_first'); check('a 0.2 card upgrades with only the games card changed',a.get('dmenu.bin')==pkg('TF1 card/dmenu.bin') and open(a.p+'-boot/bootlogo.bmp','rb').read()==open(W+'/n/splash/bootlogo.bmp','rb').read() and b.has('.system/h700') and b.has(S+'enable-kids-mode')); time.sleep(3); check('old parts are removed, code and saves stay',not b.has('.system/rg35xxplus') and b.get(S+'kidsui-code.txt')==b'2468' and b.get('Saves/GB/Puzzle Pond.sav')==b'mine')
        d.combo(*COMBO); code(d,'2468'); check('the parent\'s own code still works',d.tmp('kidsui-adult')); d.close(); d=boot(a,b); check('and it starts again',True); d.close()
    new=zipfile.ZipFile(io.BytesIO(pkg('TF2 card/MinUI.zip'))); version=new.read('.system/kidsui-version')
    check('NextUI\'s button test is not in the package',not any(n.startswith('Tools/h700/Input.pak') for n in new.namelist()))
    for v in ('0.3.1','0.3.2','0.3.3','0.3.4'):
        older=T+f'/../release/KidsUI-{v}-RG40XX.zip'
        if not os.path.exists(older) or os.path.realpath(older)==os.path.realpath(PKG): continue
        a,b=cards(); a.put(pkg('TF1 card/dmenu.bin',older),'dmenu.bin'); zipfile.ZipFile(io.BytesIO(pkg('TF2 card/MinUI.zip',older))).extractall(b.p); sh(f'chmod -R a+x {b.p}/.system {b.p}/Tools')
        b.put(v+'\n',S+'kidsui-version'); b.put('1',S+'enable-kids-mode'); b.put('2468',S+'kidsui-code.txt')
        d=boot(a,b); check(f'a {v} card upgrades',b.get('.system/kidsui-version')==version and b.get(S+'kidsui-version')==version and not b.has('MinUI.zip')); check('NextUI\'s button test is removed',not b.has('Tools/h700/Input.pak')); check('kids mode and the code are kept',b.has(S+'enable-kids-mode') and b.get(S+'kidsui-code.txt')==b'2468' and b'kidsui-tool' in b.get('Tools/h700/Settings.pak/launch.sh'))
        d.combo(*COMBO); code(d,'2468'); in_menu(d); check('and the code opens the adult menu',d.tmp('kidsui-adult')); d.close()
def wifi():
    a,b=cards(); conf='.userdata/h700/wifi/wpa_supplicant.conf'; net=b'ctrl_interface=/tmp/wifi/sockets\nnetwork={\n\tssid="Home"\n\tpsk="not a real one"\n}\n'; b.put(net,conf)
    def last(v): # what Wi-Fi was last told
        try: d.until(lambda: d.ran('wifi')[-1:]==[v],20,'wifi '+v); return True
        except Exception as e: print(e,d.ran('wifi')); return False
    d=boot(a,b); time.sleep(3); check('off after a start in kids mode',last('block') and 'unblock' not in d.ran('wifi'))
    unlock(d); check('on after the code',last('unblock') and b'wifi=1' in b.get(S+'minuisettings.txt'))
    row(d,'lock'); in_list(d); check('off after Lock now',last('block'))
    unlock(d); check('and on again',last('unblock')); d.nap(); in_list(d); check('off after sleep',last('block'))
    unlock(d); check('on before a restart',last('unblock')); d.close(); d=boot(a,b); time.sleep(3); check('off after a restart',last('block') and 'unblock' not in d.ran('wifi'))
    unlock(d); row(d,'mode'); check('kids mode is off',not b.has(S+'enable-kids-mode')); d.close()
    d=boot(a,b); check('with kids mode off it follows the setting',last('unblock')); d.close()
    check('the saved network is kept',b.get(conf)==net)
def lights():
    a,b=cards(); d=boot(a,b); dark=lambda: d.light() is not None and (not d.light()[1] or d.light()[2]==(0,0,0))
    shows=lambda m: d.light() is not None and d.light()[0]==m and d.light()[1]>0 and d.light()[2]==(0,255,0); pulse=lambda: shows(3); solid=lambda: shows(1)
    def becomes(f):
        try: d.until(f,20,'light'); return True
        except Exception as e: print(e,d.light()); return False
    check('the stick is dark after a fresh start',becomes(dark) and not d.lit); check('our programs talk to the light at its speed',d.speed_ok())
    d.charge(True); check('plugged in while running it pulses green',becomes(pulse)); d.charge(True,0); time.sleep(7); check('also before the chip reports a time to full',pulse())
    d.charge(True,0,100); check('steady green when full',becomes(solid)); seen=[]; d.nap(lambda: (time.sleep(6),seen.append(solid()))); check('full and asleep too',seen==[True])
    d.charge(False,capacity=80); check('dark when unplugged',becomes(dark)); time.sleep(6); d.lit=False
    d.nap(); in_list(d); check('and in sleep',not d.lit)
    unlock(d); row(d,'tools'); pick(d,tools().index('Clock')); d.until(lambda: d.running('clock.elf') and not d.running('settings.elf'),30,'clock'); time.sleep(3); d.nap(); in_list(d); check('and in a ready-built tool, asleep too',not d.lit); d.close()
    d=boot(a,b,charging=True); check('pulses when started while charging',becomes(pulse))
    seen=[]; d.nap(lambda: seen.append(pulse())); check('also in sleep',seen==[True])
    d.charge(False); check('and dark again when unplugged',becomes(dark)); d.close()
    d=boot(a,b,battery=5); time.sleep(8); check('dark with a low battery',dark() and not d.lit); d.close()
    f=S+'ledsettings_h700.txt'; own=b.get(f).replace(b'color1=0x000000',b'color1=0x0000FF').replace(b'\nbrightness=0',b'\nbrightness=100'); b.put(own,f)
    d=boot(a,b); check('a choice made in LedControl survives a restart',becomes(lambda: d.light() is not None and d.light()[2]==(0,0,255)) and b.get(f)==own); d.close()
def files():
    "File transfer: the screen and its server. The handheld shares the network, Wi-Fi is this computer's own address"
    a,b=cards(); d=boot(a,b); online=R+'/run/wifi-online'; NAME='Upload Test.gbc'; GBC='Roms/Game Boy Color (GBC)/'
    server=lambda: d.procs().get('kidsui-files.elf')
    def reachable():
        try: socket.create_connection(('127.0.0.1',80),timeout=2).close(); return True
        except OSError: return False
    gone=lambda: not server() and not reachable()
    def pin(): return [v for v in open(f'/proc/{server()}/environ','rb').read().split(b'\0') if v.startswith(b'KIDSUI_PIN=')][0][11:].decode()
    def req(method,path,body=None,cookie=None):
        c=http.client.HTTPConnection('127.0.0.1',80,timeout=20); h={'X-KidsUI':'1'}
        if cookie: h['Cookie']=cookie
        c.request(method,path,body,h); r=c.getresponse(); out=(r.status,r.getheader('Set-Cookie'),r.read()); c.close(); return out
    def shown(n): time.sleep(2); d.settle(); d.shot(n)
    def opened(): d.until(lambda: server() and reachable(),40,'file transfer'); shown('f_open'); p=pin(); return p,req('POST','/api/login',p)[1].split(';')[0]
    def slow(cookie,name,size=3000000):
        c=socket.create_connection(('127.0.0.1',80),timeout=30)
        c.sendall(f'PUT /api/file?path={quote(GBC+name)}&parents=1 HTTP/1.1\r\nHost: 127.0.0.1\r\nCookie: {cookie}\r\nX-KidsUI: 1\r\nContent-Length: {size}\r\n\r\n'.encode()+bytes(size//3))
        return c,size-size//3
    unlock(d); d.tap('B',t=2); in_list(d); d.shot('f_list0'); check('not reachable before File transfer is opened',gone())
    d.tap('MENU',t=1.5); in_menu(d); row(d,'files'); time.sleep(2); d.shot('f_connecting'); d.tap('B',t=2); d.shot('f_menu'); check('waits for Wi-Fi, B cancels',not d.same('f_connecting','f_menu') and gone() and d.running('settings.elf'))
    d.tap('A',t=1); time.sleep(33); d.shot('f_nowifi'); check('says so when there is no Wi-Fi',not d.same('f_nowifi','f_connecting') and gone()); d.tap('A',t=1.5)
    open(online,'w').close(); d.tap('A',t=1); first,cookie=opened()
    check('the screen opens and the page is reachable',req('GET','/')[0]==200 and len(first)==4 and first!='1337' and len(set(first))>1)
    check('the PIN signs in',req('GET','/api/list?path=',cookie=cookie)[0]==200)
    rom=open(TMP+'/rom','rb').read()
    st=req('PUT',f'/api/file?path={quote(GBC+NAME)}&parents=1',rom,cookie)[0]; check('a game is uploaded into a new console folder',st==200 and b.get(GBC+NAME)==rom); shown('f_done')
    c,left=slow(cookie,'Slow Game.gbc'); time.sleep(3); d.shot('f_copy'); check('the screen shows the copying',not d.same('f_copy','f_done'))
    d.tap('B',t=2); d.shot('f_ask'); check('B while copying asks first',server() and not d.same('f_ask','f_copy')); d.tap('B',t=2); check('and goes on when not stopped',server())
    c.sendall(bytes(left)); answer=c.recv(4096); c.close(); check('the copy finishes',b'200 OK' in answer and len(b.get(GBC+'Slow Game.gbc') or b'')==3000000); shown('f_done2')
    c,left=slow(cookie,'Stopped Game.gbc'); time.sleep(3); d.tap('B',t=2); d.tap('A',t=2.5); c.close()
    check('Stop closes: server gone, port closed',gone() and d.running('settings.elf'))
    check('nothing is left of the stopped file',not b.has(GBC+'Stopped Game.gbc') and not b.has('.kidsui-upload'))
    d.tap('B',t=2); in_list(d); d.shot('f_list1'); check('the new game is in the list after leaving the menu',not d.same('f_list0','f_list1'))
    d.tap('MENU',t=1.5); in_menu(d); row(d,'files'); second,cookie2=opened()
    check('opened again: a new PIN, and the old sign-in is refused',second!=first and req('GET','/api/list?path=',cookie=cookie)[0]==401)
    d.tap('B',t=2.5); check('B closes it when nothing is copying',gone() and d.running('settings.elf'))
    d.tap('A',t=1); opened(); seen=[]; d.nap(lambda: seen.append(gone())); in_list(d); check('POWER: the server is gone before sleep, and it is locked',seen==[True] and gone() and not d.tmp('kidsui-adult'))
    unlock(d); row(d,'files'); opened(); os.kill(d.procs()['settings.elf'],9); time.sleep(3); check('killing the menu ends the server too',gone())
    d.close()
import io
from urllib.parse import quote
parts=dict(install=install,welcome=welcome,colours=colours,adult=adult,controls=controls,anbernic=anbernic,updates=updates,layouts=layouts,wifi=wifi,lights=lights,files=files)
for n in sys.argv[1:] or parts:
    print('--',n,flush=True)
    try: parts[n]()
    except Exception as e: check(f'{n}: {e}',False)
print('FAILED: '+', '.join(fails) if fails else 'All passed'); sys.exit(bool(fails))
