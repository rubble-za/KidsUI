"""Whole-handheld tests: install, kids mode, adult mode, updates. Run as root after build.sh and setup.sh.
usage: test_handheld.py [part ...]    Screenshots land in work/shots/.
Most parts start with a games card that has already answered the first setup. "setup" and "install" go through it."""
import sys,json,re,signal,zlib,threading,http.server,functools,socket,http.client
from harness import *
from mkpsx import disc,cue
sys.path.insert(0,T+'/../tools'); import release
from PIL import Image
KEY=T+'/../private/signing-key.pem'; fails=[]
def check(n,good): print('PASS' if good else 'FAIL',n,flush=True); good or fails.append(n)
def px(n): return Image.open(f'{SHOTS}/{n}.png').tobytes()
S='.userdata/shared/'; COMBO=('L1','R2','SELECT','X')
# the adult menu (settings.elf) from the top, as an RG40XX V shows it, and its submenus. A tool gets its own name in TOOLS
MAIN=['lock','mode','update','files','saves','network','bluetooth','display','system','appearance','controls','code','ingame','tools','anbernic','about']
SUB=dict(appearance=['colours'],controls=['test','stick','check','smooth'],code=['change','welcome'])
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
    if d.tmp('kidsui-welcome'): print('a press got lost in the slow emulation, A again',flush=True); d.tap('A',t=1.5)
    d.until(lambda: not d.tmp('kidsui-welcome'),10,'welcome'); d.settle()
def code(d,c='1337',send=True):
    for i,ch in enumerate(c):
        for _ in range(int(ch)): d.tap('UP',t=.2)
        if i<3: d.tap('RIGHT',t=.2)
    if send: d.tap('A',t=1.5)
def in_menu(d): d.until(lambda: d.running('settings.elf'),30,'menu'); d.settle()
def in_list(d): d.until(lambda: not d.running('settings.elf') and d.running('nextui.elf'),30,'list'); d.settle()
def unlock(d,c='1337'):
    d.combo(*COMBO); code(d,c); time.sleep(1)
    if not d.tmp('kidsui-adult'): print('a press got lost in the slow emulation, typing the code again',flush=True); code(d,c)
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
# the first setup, and the offer of saves, are settings.elf before the list
def in_setup(d): d.until(lambda: d.running('settings.elf'),90,'setup'); time.sleep(2); d.settle()
def page(d,key,n):
    "press on a page of the first setup and keep a picture of what follows. A press that gets lost is made again"
    d.shot('su_before')
    for _ in range(3):
        d.tap(key,t=1.5); d.settle(); d.shot(n)
        if not d.same(n,'su_before'): return True
        print('a press got lost in the slow emulation,',key,'again',flush=True)
    return False
def kid_setup(d,name='su_kid',change=None):
    "from Who is this for?: A kid, the code, the way back in, start"
    page(d,'A',name+'_code')
    if change: code(d,change,False); d.shot(name+'_typed')
    page(d,'A',name+'_hold')
    page(d,'A',name+'_done')
def not_now(d,n='su_hand_no'):
    "a new card beside one that is on asks for an adult: not now"
    in_setup(d); page(d,'B',n)
def setup_done(d):
    d.until(lambda: d.running('nextui.elf'),90,'list after the setup'); d.settle()
def play(d):
    d.tap('A',t=1); d.settle(); d.tap('A'); d.until(lambda: d.running('minarch.elf'),30,'game'); time.sleep(6)

def install():
    a,b=cards(fresh=True); d=Device(a,b); time.sleep(2.4); d.shot('install'); in_setup(d); d.shot('su_install')
    check('a new card starts with the first setup, locked underneath',b.has(S+'enable-kids-mode') and d.tmp('kidsui-setup') and not d.running('nextui.elf') and b.get(S+'kidsui-answer')==answer_text('ask').encode())
    for i in range(3): page(d,'B',f'su_install{i+2}')
    kid_setup(d,'su_install_kid'); setup_done(d); check('the welcome pages come first',d.tmp('kidsui-welcome')); through(d); d.shot('home')
    check('after A kid it is locked and saved',not d.tmp('kidsui-adult') and not d.tmp('kidsui-setup') and b.get(S+'kidsui-answer')==answer_text('on').encode() and not b.has(S+'kidsui-code.txt'))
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
def stickcheck(frozen=False):
    "Stick check: its screens, the report on the games card and cancelling. frozen: an earlier attempt that froze, sleep, and a table that is found"
    from test_stick import roll_xy
    a,b=cards(); d=boot(a,b); unlock(d)
    REP='Saves/KidsUI stick check.txt'; OLD='Saves/KidsUI stick check (stopped).txt'; MARK=S+'kidsui-stick-reading'
    report=lambda: (b.get(REP) or b'').decode(errors='replace')
    def forget(): b.has(REP) and os.unlink(b.p+'/'+REP)
    def hold(n,step,sec=8): # stop the helper for a moment, to see the screen it runs under. It is quick, so this can miss
        e=time.time()+sec
        while time.time()<e:
            p=d.procs().get('kidsui-stick.elf')
            try: mine=p and step.encode() in open(f'/proc/{p}/cmdline','rb').read().split(b'\0')
            except OSError: mine=False
            if mine:
                try: os.kill(p,signal.SIGSTOP); time.sleep(1.5); d.shot(n); os.kill(p,signal.SIGCONT)
                except ProcessLookupError: pass
                return
            time.sleep(.01)
    def roll(sec,shot=None): # a stick with a rest zone per axis
        start=time.time()
        while time.time()-start<sec:
            x,y=roll_xy(time.time()-start,1800,period=2.5); d.axis(2,x); d.axis(3,y); time.sleep(.03)
            if shot and time.time()-start>sec/2: d.shot(shot); shot=None
        d.axis(2,0); d.axis(3,0)
    def check_stick(shots=False):
        forget(); d.tap('A',t=1) # START
        if shots: d.shot('sc_rest')
        time.sleep(3); roll(12,'sc_roll' if shots else None)
        if shots: hold('sc_saving','report',25); hold('sc_looking','memory')
        d.until(lambda: 'Finished.' in report() or 'was not looked at' in report(),120,'report'); time.sleep(3); d.settle()
    if frozen: return stickfreeze(d,a,b,REP,OLD,MARK,report,forget,roll,check_stick)
    row(d,'check'); d.settle(); d.shot('sc_ask'); check_stick(True); d.shot('sc_result'); time.sleep(1); text=report()
    check('the report is in Saves, with the roll and the verdict',text.startswith('KidsUI stick check') and 'Verdict: the stick snaps' in text and re.search(r'^\d+ -?\d{4} 0$',text,re.M) and '-- the rest ends, rolling begins --' in text)
    check('and the driver part ran to the end','== The driver in memory ==' in text and '\nFinished.\n' in text); check('with what smooth stick said at the start after it',text.rstrip().endswith('fix other') and '== Smooth stick, last run ==' in text)
    check('no trace of the attempt is left, and it stays adult mode',not b.has(MARK) and d.tmp('kidsui-adult') and d.running('settings.elf'))
    d.tap('A',t=1.5); d.shot('sc_menu'); check('OKAY goes back to the menu',not d.same('sc_result','sc_menu'))
    forget(); d.tap('A',t=1.5); d.tap('A',t=1.5); d.tap('B',t=1.5); d.settle(); d.shot('sc_back_rest'); check('B while the stick rests: no report',not b.has(REP) and d.same('sc_menu','sc_back_rest'))
    d.tap('A',t=1.5); d.tap('A',t=1); time.sleep(4); d.axis(2,3000); time.sleep(.5); d.tap('B',t=1.5); d.axis(2,0); time.sleep(3); d.settle(); d.shot('sc_back_roll'); check('B while rolling: no report',not b.has(REP) and d.same('sc_menu','sc_back_roll'))
    d.tap('A',t=1.5); d.tap('A',t=1); d.until(lambda: 'was not looked at' in report(),60,'report'); time.sleep(2); d.settle(); d.shot('sc_noroll'); check('a stick that is not rolled: a report, without the driver part','not rolled far' in report() and 'The driver in memory' not in report())
    time.sleep(42); d.shot('sc_awake'); check('the result stays: the minute until sleep starts with it, not with the last button',not d.asleep() and d.same('sc_noroll','sc_awake')); d.tap('A',t=1.5); d.close()
def stickfreeze(d,a,b,REP,OLD,MARK,report,forget,roll,check_stick):
    from test_stick import fake_proc
    row(d,'check'); d.tap('B',t=1.5)
    b.put('1\n',MARK); b.put('the report of that time\n',REP); old=b.get(REP); d.tap('A',t=1.5)
    def after_freeze():
        d.tap('A',t=1); time.sleep(3); roll(12); d.until(lambda: 'did not finish reading' in report(),90,'report'); time.sleep(3); d.settle()
    after_freeze(); d.shot('sc_skipped')
    check('after a check that froze, the driver is left alone','The driver in memory' not in report() and b.has(MARK))
    check('and the report of that time is kept under another name',b.get(OLD)==old)
    d.tap('A',t=1.5); d.tap('A',t=1.5); forget(); after_freeze(); check('also the next time, which keeps the first one',b.get(OLD)==old and 'The driver in memory' not in report() and b.has(MARK)); d.tap('A',t=1.5)
    os.unlink(b.p+'/'+MARK); forget()
    d.tap('A',t=1.5); d.tap('A',t=1); time.sleep(5); d.nap(); in_list(d); d.shot('sc_slept'); check('POWER while rolling leaves and locks, without a report',not d.tmp('kidsui-adult') and not b.has(REP))
    d.close()
    # with memory to find a table in: the handheld's own /proc files are covered with pretend ones
    d=boot(a,b,proc=fake_proc(TMP+'/stickproc')); unlock(d); row(d,'check'); check_stick(True); d.shot('sc_found'); text=report()
    check('the table in memory is found',text.count('Found at physical 0x60000000')==1 and 'rest zone 300, as expected' in text and 'DIFFERENT' not in text and 'Smooth stick: this table is as expected.' in text and '\nFinished.\n' in text)
    check('and the screen says so',not d.same('sc_found','sc_skipped') and not b.has(MARK)); d.close()
FIX,FIXLOG=S+'kidsui-stick-fix','.userdata/h700/logs/stickfix.txt'
def fixed(d,b,line,what):
    "waits for the log to end with line"
    last=lambda: ((b.get(FIXLOG) or b'').decode(errors='replace').strip().split('\n'))[-1]
    try: d.until(lambda: last()==line,60,line); check(what,True)
    except Exception as e: print(e,last()); check(what,False)
def stickfix():
    "smooth stick at start: set every time, and left alone when it has to be"
    from test_stick import fake_mem,rests,STOCK,SMOOTH
    a,b=cards(); m=TMP+'/stickmem'
    def start(rest=STOCK):
        io_=fake_mem(m,rest); return boot(a,b,proc=dict(iomem=io_),mem=m)
    d=start(); fixed(d,b,'fix on','the start sets it'); check('the rest zones in memory are 1, and no state file is left',rests(m)==SMOOTH and not b.has(FIX)); d.close()
    d=start(); fixed(d,b,'fix on','and the next start again'); check('in the fresh memory too',rests(m)==SMOOTH); d.close()
    b.put('trying\n',FIX); d=start(); fixed(d,b,'fix skipped an earlier attempt did not finish','after an attempt that froze it is skipped'); check('memory is untouched and the handheld starts',rests(m)==STOCK and d.running('nextui.elf') and b.get(FIX)==b'trying\n'); d.close()
    os.unlink(b.p+'/'+FIX); other=(0x500,)*2; d=start(other); fixed(d,b,'fix other','another driver is recognised'); check('untouched, and remembered',rests(m)==other and (b.get(FIX) or b'').startswith(('other '+re.search(r'KidsUI-([\d.]+)-',PKG)[1]+' ').encode())); d.close()
    d=start(); fixed(d,b,'fix skipped not this driver','and not looked at again'); check('the log of the run before is kept, with what was not right',b'axis 2 has 1280 as rest zone' in (b.get(FIXLOG.replace('.txt','-before.txt')) or b'')); check('memory untouched',rests(m)==STOCK)
    unlock(d); row(d,'smooth'); d.settle(); d.shot('ss_other'); d.tap('A',t=1); fixed(d,b,'fix on','TRY AGAIN looks again'); check('and sets it when it is this driver after all',rests(m)==SMOOTH and not b.has(FIX)); d.close()
def stickmenu():
    "Controls, Smooth stick: off stays off after a restart, and on again"
    from test_stick import fake_mem,rests,STOCK,SMOOTH
    a,b=cards(); m=TMP+'/stickmem'
    def start():
        io_=fake_mem(m); return boot(a,b,proc=dict(iomem=io_),mem=m)
    d=start(); fixed(d,b,'fix on','on after the start'); unlock(d); row(d,'smooth'); d.settle(); d.shot('ss_on')
    d.tap('A',t=1); fixed(d,b,'fix off','TURN OFF'); d.settle(); d.shot('ss_turned_off'); check('memory is as before, and it stays so',rests(m)==STOCK and b.get(FIX)==b'off\n'); d.tap('A',t=1.5); d.close()
    d=start(); fixed(d,b,'fix skipped switched off','off after a restart'); check('memory untouched',rests(m)==STOCK)
    unlock(d); row(d,'smooth'); d.settle(); d.shot('ss_off'); check('the screens for on and off differ',not d.same('ss_on','ss_off'))
    d.tap('A',t=1); fixed(d,b,'fix on','TURN ON'); d.settle(); d.shot('ss_turned_on'); check('memory is changed again, no state file',rests(m)==SMOOTH and not b.has(FIX)); d.tap('A',t=1.5); d.close()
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
    kids_off(b,a); p=TMP+'/next.zip'; open(p,'wb').write(pkg('TF2 card/MinUI.zip')); os.makedirs(TMP+'/n/.system',exist_ok=True); open(TMP+'/n/.system/kidsui-version','w').write('9.0.0\n'); ok(f'cd {TMP}/n && zip -q {p} .system/kidsui-version')
    w.offer('9.0.0',open(p,'rb').read()); b.put('mine','Saves/GB/Puzzle Pond.gb.sav'); d=boot(a,b); d.combo(*COMBO); in_menu(d); row(d,'update'); time.sleep(4); d.shot('u_real'); d.tap('A'); d.until(lambda: not d.on,90,'update'); check('downloads, then restarts',b.has('MinUI.zip') and d.ran('power')==['reboot']); d.close()
    d=Device(a,b); time.sleep(2.4); d.shot('u_install'); d.until(lambda: d.running('nextui.elf'),90,'boot'); d.settle(); check('an update does not show the welcome',not d.tmp('kidsui-welcome'))
    check('the update is installed',b.get('.system/kidsui-version')==b'9.0.0\n' and not b.has('MinUI.zip')); check('saves and the kids mode choice are kept',b.get('Saves/GB/Puzzle Pond.gb.sav')==b'mine' and not b.has(S+'enable-kids-mode')); d.close(); w.down()
def layouts():
    a,b=cards(); d=Device(a,None); d.until(lambda: d.ran('stock-menu'),40,'stock'); check('without the games card the Anbernic menu opens',True); d.close()
    a,_=cards(False); a.put(pkg('TF2 card/MinUI.zip'),'MinUI.zip'); add_games(a); a.put('x','anbernic/x'); answered(a)
    for n in ('one card installs','one card starts again'): d=boot(a,None); check(n,not a.has('MinUI.zip') and a.has('.system/h700/bin/nextui.elf') and not d.ran('stock-menu')); d.close()
    old=T+'/../release/KidsUI-0.2.0-RG40XX.zip'
    if os.path.exists(old):
        a,b=cards(fresh=True); a.put(pkg('TF1 card/dmenu.bin',old),'dmenu.bin'); z=zipfile.ZipFile(io.BytesIO(pkg('TF2 card/MinUI.zip',old))); z.extractall(b.p); sh(f'chmod -R a+x {b.p}/.system'); b.put('2468',S+'kidsui-code.txt'); b.put('mine','Saves/GB/Puzzle Pond.sav')
        d=boot(a,b); d.shot('o_first'); check('a 0.2 card gets no setup',not d.tmp('kidsui-setup')); check('a 0.2 card upgrades with only the games card changed',a.get('dmenu.bin')==pkg('TF1 card/dmenu.bin') and open(a.p+'-boot/bootlogo.bmp','rb').read()==open(W+'/n/splash/bootlogo.bmp','rb').read() and b.has('.system/h700') and b.has(S+'enable-kids-mode')); time.sleep(3); check('old parts are removed, code and saves stay',not b.has('.system/rg35xxplus') and b.get(S+'kidsui-code.txt')==b'2468' and b.get('Saves/GB/Puzzle Pond.sav')==b'mine')
        unlock(d,'2468'); check('the parent\'s own code still works',d.tmp('kidsui-adult')); d.close(); d=boot(a,b); check('and it starts again',True); d.close()
    new=zipfile.ZipFile(io.BytesIO(pkg('TF2 card/MinUI.zip'))); version=new.read('.system/kidsui-version')
    check('NextUI\'s button test is not in the package',not any(n.startswith('Tools/h700/Input.pak') for n in new.namelist()))
    for v,kids in [(v,True) for v in ('0.3.1','0.3.2','0.3.3','0.3.4','0.3.5','0.3.6','0.3.7','0.3.8','0.3.9','0.3.10','0.4.0','0.4.2','0.4.3')]+[('0.4.3',False)]:
        older=T+f'/../release/KidsUI-{v}-RG40XX.zip'
        if not os.path.exists(older) or os.path.realpath(older)==os.path.realpath(PKG): continue
        a,b=cards(fresh=True); a.put(pkg('TF1 card/dmenu.bin',older),'dmenu.bin'); zipfile.ZipFile(io.BytesIO(pkg('TF2 card/MinUI.zip',older))).extractall(b.p); sh(f'chmod -R a+x {b.p}/.system {b.p}/Tools')
        b.put(v+'\n',S+'kidsui-version'); b.put('2468',S+'kidsui-code.txt')
        if kids: b.put('1',S+'enable-kids-mode')
        what=f'a {v} card' + ('' if kids else ' with kids mode off')
        d=boot(a,b); check(f'{what} upgrades',b.get('.system/kidsui-version')==version and b.get(S+'kidsui-version')==version and not b.has('MinUI.zip')); check('NextUI\'s button test is removed',not b.has('Tools/h700/Input.pak'))
        check(f'{what}: no first setup, kids mode and the code are kept',not d.tmp('kidsui-setup') and b.has(S+'enable-kids-mode')==kids and b.get(S+'kidsui-answer')==answer_text('on' if kids else 'off').encode() and b.get(S+'kidsui-code.txt')==b'2468' and b'kidsui-tool' in b.get('Tools/h700/Settings.pak/launch.sh'))
        if kids: unlock(d,'2468'); check('and the code opens the adult menu',d.tmp('kidsui-adult'))
        d.close()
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
def sleep():
    "a charger wakes it from deep sleep without the screen, POWER always wakes it"
    a,b=cards(); d=boot(a,b); d.close(); f=S+'minuisettings.txt'; b.put(re.sub(rb'suspendTimeout=\d+\n',b'',b.get(f) or b'')+b'suspendTimeout=6\n',f)
    d=boot(a,b); check('deep sleep after 6 seconds for this test',b'suspendTimeout=6' in b.get(f)); d.shot('sl_home')
    temp=R+'/sys/class/disp/disp/attr/color_temperature' # written when the display settings are put back
    forget=lambda: os.path.exists(temp) and os.unlink(temp)
    off=lambda: d.asleep() and d.screen_off(); awake=lambda: not d.asleep() and not d.screen_off()
    pulse=lambda: d.light() is not None and d.light()[0]==3 and d.light()[1]>0 and d.light()[2]==(0,255,0)
    solid=lambda: d.light() is not None and d.light()[0]==1 and d.light()[1]>0 and d.light()[2]==(0,255,0)
    dark=lambda: d.light() is None or not d.light()[1] or d.light()[2]==(0,0,0)
    def becomes(f,sec=30):
        try: d.until(f,sec); return True
        except Exception as e: print(e,d.light(),'screen off' if d.screen_off() else 'screen on','deep' if d.deep() else '',flush=True); return False
    def stays(f,sec):
        e=time.time()+sec
        while time.time()<e:
            if not f() or d.deep(): print('asleep',d.asleep(),'screen off',d.screen_off(),'deep',d.deep(),d.light(),flush=True); return False
            time.sleep(.2)
        return True
    def press(): d.tap('POWER',t=0)
    def lie_down():
        # in the pipe a press and its release can go to two different readers, and POWER then counts as held: switch off.
        # Handed over while the program stands still, both reach the same one
        for _ in range(3): # also lost when it comes while a game is still loading
            pids=[p for n,p in d.procs().items() if n in ('nextui.elf','minarch.elf','settings.elf')]
            for p in pids: os.kill(p,signal.SIGSTOP)
            d.ev('POWER',1); d.ev('POWER',0)
            for p in pids: os.kill(p,signal.SIGCONT)
            e=time.time()+8
            while not d.asleep() and time.time()<e: time.sleep(.2)
            if d.asleep(): break
        d.until(d.asleep,5,'sleep')
    def doze(): lie_down(); d.until(d.deep,40,'deep sleep'); forget()
    def plug(): d.charge(True)
    def wake():
        for _ in range(3):
            press(); e=time.time()+8
            while d.asleep() and time.time()<e: time.sleep(.2)
            if not d.asleep(): break
        ok=becomes(awake,10); time.sleep(2); return ok
    def unplug(): d.charge(False,capacity=90); time.sleep(6)

    doze(); d.wake_deep(plug)
    check('a charger wakes it from deep sleep with the screen off',becomes(off) and stays(off,10))
    check('and the display settings are left alone',not os.path.exists(temp))
    check('the stick pulses green',becomes(pulse))
    d.charge(True,0,100); check('steady green when full, screen still off',becomes(solid) and off())
    d.charge(False,capacity=90); check('unplugged: the light is dark and the screen off',becomes(dark) and off())
    check('and it goes to deep sleep again',becomes(d.deep) and d.screen_off()); forget(); d.wake_deep(plug)
    check('plugged in again: pulses, screen still off',becomes(pulse) and becomes(off) and stays(off,4) and not os.path.exists(temp))
    check('POWER then wakes it',wake()); check('with the display settings put back',os.path.exists(temp))
    unplug(); d.settle(); d.shot('sl_back'); check('the list is as before, kids mode locked',d.same('sl_back','sl_home') and not d.tmp('kidsui-adult'))

    unlock(d); doze(); d.wake_deep(press); check('POWER wakes it from deep sleep',becomes(awake) and stays(awake,3))
    check('adult mode is locked after it',not d.tmp('kidsui-adult')); in_list(d); check('and it is back in the list',True); time.sleep(2)

    unlock(d); doze(); d.wake_deep(plug); check('adult mode, charger: the screen stays off',becomes(off) and stays(off,4))
    check('and it is locked while still dark',not d.tmp('kidsui-adult') and off())
    check('POWER then shows the list, locked',wake() and not d.tmp('kidsui-adult')); in_list(d); unplug()

    doze(); d.wake_deep(lambda: (plug(),press())); check('charger and POWER together wake it with the screen on',becomes(awake) and stays(awake,4) and os.path.exists(temp)); unplug()

    doze(); d.wake_deep(); check('deep sleep ending without a known cause turns the screen on',becomes(awake) and stays(awake,3) and os.path.exists(temp)); time.sleep(2)

    slow=R+'/run/slow-suspend'; open(slow,'w').close(); lie_down()
    d.until(lambda: d._read('class/power_supply/axp2202-battery/mcu_pwr')=='0',30,'preparing'); plug()
    check('a charger plugged in while it prepares: no deep sleep, screen off',becomes(lambda: not d.deep() and pulse()) and stays(off,20))
    check('and the light pulses',pulse()); os.unlink(slow); check('POWER wakes it then',wake()); unplug()

    # the delay counts from unplugging. The battery is looked at every 5 seconds, so each plugged stretch is longer than that
    doze(); d.wake_deep(plug); d.until(pulse,30,'pulse'); time.sleep(8); good=True
    for out,back in ((3.5,5.5),(1.2,6.3),(2.8,5.2)):
        d.charge(False); good=stays(off,out) and good; plug(); good=stays(off,back) and good
    check('a loose cable does not send it to deep sleep or light the screen',good); check('and the light pulses again',becomes(pulse))
    check('POWER wakes it after that',wake()); unplug()

    play(d); doze(); d.wake_deep(plug); check('in a game: a charger leaves the screen off',becomes(off) and stays(off,4) and d.running('minarch.elf'))
    check('POWER: the game goes on',wake() and stays(awake,3) and d.running('minarch.elf'))
    check('and nothing was ever switched off',d.on and not d.ran('power')); d.close()
def discs():
    "one entry per disc game: what the list shows, what starts, whose save it is and what resumes"
    PS='Roms/Sony PlayStation (PS)/'; MD='Roms/Sega Genesis (MD)/'; RED,BLUE,GREEN=(255,0,0),(0,0,255),(0,255,0); silence=bytes(2352*200) # colours: what a disc fills the screen with
    beta=[f'Beta Quest (Track {i}).bin' for i in (1,2,3)]
    main={PS+'Alpha Racer.cue':cue('Alpha Racer.bin'),PS+'Beta Quest.cue':cue(*beta),PS+'Delta Folder/Echo.cue':cue('Echo.bin'),PS+'Gamma Saga.m3u':'#EXTM3U\r\nGamma Saga (Disc 1).cue\r\nGamma Saga (Disc 2).cue\r\n',
        PS+'Omega.bin':silence,PS+'Theta.m3u':'Theta (Disc 1).cue\r\n',MD+'Sprint.bin':bytes(65536)}
    parts={PS+'Alpha Racer.bin':disc(RED),PS+beta[0]:disc(BLUE),PS+beta[1]:silence,PS+beta[2]:silence,PS+'Delta Folder/Echo.bin':disc(RED),PS+'Theta (Disc 1).cue':cue('Theta (Disc 1).bin'),PS+'Theta (Disc 1).bin':disc(RED)}
    for i,c in ((1,BLUE),(2,GREEN)): parts[PS+f'Gamma Saga (Disc {i}).cue']=cue(f'Gamma Saga (Disc {i}).bin'); parts[PS+f'Gamma Saga (Disc {i}).bin']=disc(c)
    def card(files):
        a,b=cards(False)
        for f,x in files.items(): b.put(x,f)
        return a,b
    def go(*keys):
        for k in keys: d.tap(k,t=1); d.settle()
    def lists(n): # ends in the PlayStation list, on the folder
        d.settle(); d.shot(n+'_root'); go('A'); d.shot(n+'_md'); go('B','DOWN','A'); d.shot(n+'_ps'); go('DOWN','DOWN','A'); d.shot(n+'_odd'); go('B')
    a,b=card(main); d=boot(a,b); lists('d_ref'); d.close()
    a,b=card({**main,**parts})
    save=lambda n: (n.encode()*131072)[:131072]; S_PS='Saves/PS/'
    b.put(b'MC'+save('alpha')[2:],S_PS+'Alpha Racer.bin.sav'); b.put(b'MC'+save('gamma')[2:],S_PS+'Gamma Saga (Disc 1).bin.sav'); old={n:b.get(S_PS+n) for n in ('Alpha Racer.bin.sav','Gamma Saga (Disc 1).bin.sav')}
    d=boot(a,b); lists('d')
    for n,what in (('root','the systems'),('md','the Mega Drive list'),('ps','the PlayStation list'),('odd','a folder with another name')): check(f'{what}: the same as with the main files only',d.same('d_'+n,'d_ref_'+n))
    check('(and those pictures do tell lists apart)',not d.same('d_ps','d_md') and not d.same('d_odd','d_ps'))
    def started():
        d.until(lambda: d.running('minarch.elf'),90,'game'); return open(f"/proc/{d.procs()['minarch.elf']}/cmdline").read().split('\0')[-2]
    def shows(colour,n):
        def f():
            d.shot(n); return max(abs(x-y) for x,y in zip(Image.open(f'{SHOTS}/{n}.png').convert('RGB').getpixel((320,240)),colour))<40
        try: d.until(f,60,'colour'); return True
        except Exception as e: print(e); return False
    def leave():
        d.tap('MENU',t=3); d.tap('DOWN',t=1.5); d.tap('A',t=1.5); d.tap('DOWN',t=1.5); d.tap('A',t=1); d.until(lambda: not d.running('minarch.elf') and d.running('nextui.elf'),90,'quit'); d.settle()
    go('UP','UP'); d.shot('d_at_alpha'); d.tap('A',t=1)
    check('Alpha Racer starts its .cue',started().endswith('/Alpha Racer.cue')); check('and the disc runs',shows(RED,'d_alpha')); leave(); d.shot('d_back_alpha')
    check('the save made under the .bin name is read and goes on as the .cue one',b.get(S_PS+'Alpha Racer.cue.sav')==old['Alpha Racer.bin.sav']); check('and the old file stays',b.get(S_PS+'Alpha Racer.bin.sav')==old['Alpha Racer.bin.sav'])
    check('back in the list on the same entry',d.same('d_back_alpha','d_at_alpha'))
    go('DOWN'); d.shot('d_at_beta'); d.tap('A',t=1); check('the three track game starts its .cue',started().endswith('/Beta Quest.cue') and shows(BLUE,'d_beta')); leave(); d.shot('d_back_beta'); check('and returns to it',d.same('d_back_beta','d_at_beta'))
    go('DOWN','DOWN'); d.shot('d_at_gamma'); d.tap('A',t=1); check('a loose .m3u starts its first disc',started().endswith('/Gamma Saga (Disc 1).cue') and shows(BLUE,'d_gamma')); leave(); d.shot('d_back_gamma')
    check('the save is named after the .m3u, read from the track that was played',b.get(S_PS+'Gamma Saga.m3u.sav')==old['Gamma Saga (Disc 1).bin.sav']); check('and the list is back on the .m3u',d.same('d_back_gamma','d_at_gamma'))
    d.tap('A',t=1); started(); shows(BLUE,'d_gamma'); d.tap('MENU',t=3); d.shot('d_disc1'); d.tap('RIGHT',t=1.5); d.shot('d_disc2'); check('the game menu offers the second disc',not d.same('d_disc1','d_disc2'))
    d.tap('A',t=8); changed=open(R+'/tmp/change_disc.txt').read() if d.tmp('change_disc.txt') else ''
    check('switching discs works and the game goes on',d.running('minarch.elf') and changed.strip().endswith('/Gamma Saga (Disc 2).cue'))
    d.ev('POWER',1); time.sleep(3); d.ev('POWER',0); d.until(lambda: not d.on,90,'off'); d.close()
    # resuming brings back the running program too, which came from disc 1, with disc 2 in the drive
    d=Device(a,b); check('switching off and on resumes with disc 2',started().endswith('/Gamma Saga (Disc 2).cue') and shows(BLUE,'d_resumed'))
    d.tap('MENU',t=3); d.shot('d_resumed_menu'); check('and the game menu says so',d.same('d_resumed_menu','d_disc2') and not d.same('d_resumed_menu','d_disc1')); d.tap('B',t=2); leave()
    saves=sorted(os.listdir(b.p+'/'+S_PS)); check('with the save still under the .m3u name',b.get(S_PS+'Gamma Saga.m3u.sav')==old['Gamma Saga (Disc 1).bin.sav'] and not any(n.startswith('Gamma Saga (Disc 2)') for n in saves)); print(saves); d.close()
    path=lambda n: f'/{PS}{n}'
    b.put(''.join(path(n)+'\n' for n in (beta[1],'Gamma Saga.m3u','Theta.m3u','Beta Quest.cue')),'.userdata/shared/.minui/recent.txt')
    d=boot(a,b); kept=b.get('.userdata/shared/.minui/recent.txt').decode().split('\n')[:-1]; print(kept)
    check('a recent track becomes its .cue, once, and two .m3u games in a folder both stay',kept==[path(n) for n in ('Beta Quest.cue','Gamma Saga.m3u','Theta.m3u')])
    go('A'); d.shot('d_recent'); d.tap('A',t=1); check('and it starts from Recently Played',started().endswith('/Beta Quest.cue') and shows(BLUE,'d_from_recent')); leave() # a key pressed while it loads is lost
    go('DOWN'); d.tap('A',t=1); check('so does the .m3u game',started().endswith('/Gamma Saga (Disc 1).cue')); d.close()
class Keys:
    "where the cursor of the on-screen keyboard is, moved by the rules of keyboardprompt.cpp. Keys are named by what is on them"
    LAYOUTS=[[list(r) for r in rows]+[['shift','space','enter']] for rows in (('`1234567890-=','qwertyuiop[]\\',"asdfghjkl;'",'zxcvbnm,./'),
        ('~!@#$%^&*()_+','QWERTYUIOP{}|','ASDFGHJKL:"','ZXCVBNM<>?'),('~!@#$%^&*()_+','{}|\\<>?";:[]\\','±§¶©®™€£¥¢¤','°•·†‡¬¦¡'))]
    def __init__(s,d): s.d=d; s.row=s.col=s.layout=0; s.once=False
    def line(s,r): return s.LAYOUTS[s.layout][r]
    def move(s,k):
        r,c=s.row,s.col; n=len(s.line(r)); offset=lambda a,b: int((len(s.line(b))-len(s.line(a)))/2) # towards zero, as in C
        leave=lambda o: o-1 if c==0 else o+1 if c==2 else o; enter=lambda o,m: o-1 if c>m else o+1 if c<m else o
        if k=='LEFT': c=c-1 if c>0 else n-1
        elif k=='RIGHT': c=c+1 if c+1<n else 0
        elif k=='UP':
            if r>0: o=offset(r,r-1); c+=leave(o) if r==4 else o; r-=1
            else: m=(n-1)//2; o=offset(0,4); c+=o if n%2==0 and c==m-1 else enter(o,m); r=4
        elif r<4: m=(n-1)//2; o=offset(r,r+1); c+=enter(o,m) if r+1==4 and (c>m or (n%2 and c<m)) else o; r+=1
        else: c+=leave(offset(4,0)); r=0
        s.row,s.col=r,max(0,min(c,len(s.line(r))-1))
        for _ in range(4): # NextUI drops a press that starts and ends in one slow frame, so look where the cursor is
            s.d.tap(k,hold=.1,t=.1); e=time.time()+1.5 # held for .3 it would repeat
            while time.time()<e:
                if s.here(): return
                time.sleep(.1)
            print('pressed again:',k,flush=True)
        raise Exception(f'the cursor is not on {s.line(s.row)[s.col]}')
    def here(s):
        "the key under the cursor is white on the screen: look at its lower left corner"
        s.d.shot('now'); i=Image.open(SHOTS+'/now.png').convert('RGB'); n=len(s.line(s.row)); w=96 if s.row==4 else 40
        return i.getpixel(((i.width-n*w-(n-1)*5)//2+s.col*(w+5)+2,160+s.row*45+37))==(255,255,255)
    def go(s,key):
        r,c=next((r,l.index(key)) for r,l in enumerate(s.LAYOUTS[s.layout]) if key in l)
        while s.row!=r: s.move('DOWN' if (r-s.row)%5<=2 else 'UP')
        n=len(s.line(r)); right=(c-s.col)%n
        for _ in range(min(right,n-right)): s.move('RIGHT' if right<=n-right else 'LEFT')
        assert s.col==c,(key,s.row,s.col)
    def short(s,key,hold=.12):
        s.go(key); s.d.tap('A',hold=hold,t=.5)
        if key=='shift': s.layout=(s.layout+1)%3; s.once=s.layout==1
        elif key!='enter' and s.once: s.layout=0; s.once=False
    def long(s,key,hold=1.1): s.short(key,hold)
    def select(s): s.d.tap('SELECT',t=.5); s.layout=(s.layout+1)%3; s.once=False; s.col=min(s.col,len(s.line(s.row))-1)
def keyboard():
    "the on-screen keyboard: short and held A, shift, delete, leaving. And a Wi-Fi password, for a pretend network"
    a,b=cards(); d=boot(a,b); unlock(d); row(d,'ingame'); pick(d,1); d.tap('DOWN',t=.5); k=Keys(d)
    def saved(want,key='raUsername'):
        get=lambda: re.findall(f'^{key}=(.*)$'.encode(),b.get(S+'minuisettings.txt') or b'',re.M); e=time.time()+5
        while get()!=[want.encode()] and time.time()<e: time.sleep(.2)
        if get()!=[want.encode()]: print('wanted',want.encode(),'got',get(),flush=True)
        return get()==[want.encode()]
    def again(): d.tap('A',t=1.5)
    def done(): d.tap('X',t=1.5)
    def hold(key,sec): d.ev(key,1); time.sleep(sec); d.ev(key,0); time.sleep(1)
    hold('A',1.5); d.settle(); done(); check('A still held from opening the keyboard types nothing',saved(''))
    again(); k.go('4'); d.settle(); d.shot('kb_lower'); k.short('q'); k.short('5'); k.short('-'); done(); check('a short press types the letter, digit or sign on the key',saved('q5-'))
    again(); k.long('q'); k.long('4'); k.long('-'); done(); check('holding A types the capital letter or the corner character',saved('q5-Q$_'))
    again(); k.long('e',2.5); done(); check('one hold types one character, and letting go adds nothing',saved('q5-Q$_E'))
    again(); k.go('w'); d.settle(); d.shot('kb_before'); d.ev('A',1); time.sleep(1.5); d.shot('kb_held'); d.ev('A',0); time.sleep(1); done(); check('the second character shows while A is still held',not d.same('kb_before','kb_held') and saved('q5-Q$_EW'))
    again(); k.go('r'); d.ev('A',1); time.sleep(1); d.tap('RIGHT',hold=.1,t=.2); d.tap('DOWN',hold=.1,t=.2); d.ev('A',0); time.sleep(.5); d.tap('A',hold=.12,t=.5); done(); check('the D-pad does not move the cursor while A is held',saved('q5-Q$_EWRr'))
    again(); k.short('shift'); k.short('A'); k.short('b'); done(); check('shift is for one character, then the letters are small again',saved('q5-Q$_EWRrAb'))
    again(); k.short('shift'); k.long('G'); k.short('h'); done(); check('after shift, holding A gives the small letter and shift is off',saved('q5-Q$_EWRrAbgh'))
    again(); k.select(); d.settle(); d.shot('kb_upper'); k.short('C'); k.short('D'); done(); check('capitals chosen with SELECT stay for more than one character',saved('q5-Q$_EWRrAbghCD'))
    again(); k.select(); d.settle(); d.shot('kb_special'); k.short('€'); done(); typed=saved('q5-Q$_EWRrAbghCD€'); again(); d.tap('B',hold=.12,t=.5); done(); check('B deletes a whole special character and leaves the one before it',typed and saved('q5-Q$_EWRrAbghCD'))
    again(); k.select(); hold('B',12); done(); check('holding B empties the text',saved(''))
    again(); k.short('a'); k.short('space'); k.short('b'); done(); check('the space key types a space',saved('a b'))
    again(); k.short('c'); k.go('enter'); d.settle(); d.shot('kb_enter'); d.ev('A',1); time.sleep(1.2); d.shot('kb_enter_held'); check('enter does not confirm while A is held',d.same('kb_enter','kb_enter_held') and saved('a b')); d.ev('A',0); time.sleep(1.5); check('and confirms when A is let go',saved('a bc'))
    again(); k.short('d'); d.tap('Y',t=1.5); kept=saved('a bc'); again(); done(); check('Y leaves and keeps the old name',kept and saved('a bc'))
    again(); k.short('e'); done(); check('after Y the keyboard opens again and types',saved('a bce'))
    again(); k.short('f'); d.tap('MENU',t=1.5); kept=saved('a bce'); again(); k.short('g'); done(); check('MENU leaves like Y, and the keyboard and menu work after it',kept and saved('a bceg'))
    d.tap('DOWN',t=.5); again(); p=Keys(d); p.short('a'); p.long('a'); p.short('1'); p.long('1'); done(); check('the password takes short and held presses too',saved('aA1!','raPassword') and saved('a bceg')); d.close()
    d=boot(a,b); unlock(d); open(R+'/run/wifi-scan','w').close(); row(d,'network')
    wpa=lambda: open(R+'/run/wpa').read().splitlines() if os.path.exists(R+'/run/wpa') else []
    d.until(lambda: any('scan_results' in l for l in wpa()),60,'scan'); time.sleep(4); d.settle(); d.tap('DOWN',t=.5); d.tap('DOWN',t=.5); d.settle(); d.shot('w_list')
    def prompt(): d.tap('A',t=1.5); d.tap('A',t=1.5); d.settle() # the network's options, then "Enter WiFi passcode"
    prompt(); d.shot('w_prompt'); d.tap('Y',t=3); d.settle(); d.shot('w_back'); check('Y leaves the Wi-Fi password, back to the network list',not d.same('w_list','w_prompt') and d.same('w_list','w_back'))
    prompt(); w=Keys(d); w.long('k')
    for c in 'ids-2027': w.short(c)
    w.long('4'); w.short('o'); w.short('k'); w.long('/'); d.settle(); d.shot('kb_wifi'); d.tap('X',t=1)
    told=lambda: any(l.endswith('set_network 0 psk "Kids-2027$ok?"') for l in wpa())
    try: d.until(told,30,'password')
    except Exception as e: print(e,wpa()[-12:])
    check('the Wi-Fi prompt opens again and the typed password reaches Wi-Fi',told()); time.sleep(8); d.close()
def saves():
    "Save backup: after a game, sleep and before switching off, the adult screen, the offer on a fresh games card, File transfer"
    a,b=cards(); d=boot(a,b); ONE='Saves/GB/Puzzle Pond.gb.sav'; TWO='Saves/GB/Rocket Rabbit.gb.sav'
    zips=lambda: sorted(glob.glob(a.p+'/KidsUI backup/*/saves-*.zip'))
    def inside(f=None): z=zipfile.ZipFile(f or zips()[-1]); return {n:z.read(n) for n in z.namelist()[1:]}
    why=lambda: re.search('\nwhy (\\w+)\n',zipfile.ZipFile(zips()[-1]).read('KidsUI backup.txt').decode())[1]
    def made(n,what):
        try: d.until(lambda: len(zips())>=n,40,what); time.sleep(1); return len(zips())==n
        except Exception as e: print(e); return False
    def quit(): d.tap('MENU',t=3); d.tap('DOWN',t=1.5); d.tap('A',t=1.5); d.tap('DOWN',t=1.5); d.tap('A',t=1); d.until(lambda: not d.running('minarch.elf') and d.running('nextui.elf'),60,'quit'); d.settle()
    def again(): d.tap('A'); d.until(lambda: d.running('minarch.elf'),30,'game'); time.sleep(6)
    time.sleep(5); check('no saves: no backup, and nothing is made on the system card',not a.has('KidsUI backup') and not b.has(S+'kidsui-saves-failed'))
    b.put('pond one',ONE); play(d); quit()
    check('after quitting a game with a new save, it is on the system card',made(1,'after the game') and inside()=={ONE:b'pond one'} and why()=='game')
    again(); quit(); time.sleep(8); check('quitting again without a change makes none',len(zips())==1)
    b.put('rabbit',TWO); d.nap(); check('after sleep',made(2,'after sleep') and why()=='sleep' and inside()=={ONE:b'pond one',TWO:b'rabbit'})
    b.put('pond two',ONE); d.ev('POWER',1); time.sleep(2.5); d.ev('POWER',0); d.until(lambda: not d.on,60,'power off')
    check('before switching off',d.ran('power')==['poweroff'] and len(zips())==3 and why()=='off' and inside()[ONE]==b'pond two'); d.close()

    d=boot(a,b); time.sleep(4); check('a start with nothing changed makes none',len(zips())==3)
    unlock(d); row(d,'saves'); time.sleep(3); d.settle(); d.shot('sv_screen'); d.tap('B',t=2); d.shot('sv_menu'); check('B goes back to the menu',not d.same('sv_screen','sv_menu') and d.running('settings.elf'))
    b.put('pond three',ONE); d.tap('A',t=1); time.sleep(3); d.settle(); d.shot('sv_newer'); check('the screen says when saves are newer than the last backup',not d.same('sv_newer','sv_screen'))
    d.tap('A',t=1); check('BACK UP NOW',made(4,'by hand') and why()=='hand' and inside()[ONE]==b'pond three'); time.sleep(3); d.settle(); d.shot('sv_done'); check('and then says everything is backed up',not d.same('sv_done','sv_newer'))
    b.put('pond four',ONE); os.unlink(b.p+'/'+TWO)
    d.tap('X',t=1.5); d.settle(); d.shot('sv_list'); check('X lists the backups',not d.same('sv_list','sv_done'))
    d.tap('A',t=1); time.sleep(3); d.settle(); d.shot('sv_summary'); d.tap('DOWN',t=1); d.shot('sv_summary_replace'); check('up and down choose what happens to newer saves',not d.same('sv_summary','sv_summary_replace')); d.tap('UP',t=1)
    d.tap('A',t=1); time.sleep(4); d.settle(); d.shot('sv_restored'); check('keep: the missing save is back, the newer one stays',b.get(TWO)==b'rabbit' and b.get(ONE)==b'pond four')
    safe=[z for z in zips() if 'before-restore' in z]; check('what was there is kept as a backup first',len(safe)==1 and inside(safe[0])=={ONE:b'pond four'})
    d.tap('A',t=2); time.sleep(3); d.settle(); d.tap('X',t=1.5); d.settle(); d.shot('sv_list2'); d.tap('DOWN',t=1); d.tap('A',t=1); time.sleep(3); d.settle(); d.shot('sv_summary2'); d.tap('DOWN',t=1); d.tap('A',t=1); time.sleep(4); d.settle(); d.shot('sv_restored2')
    check('replace: the newer one is replaced',b.get(ONE)==b'pond three' and b.get(TWO)==b'rabbit')
    d.tap('A',t=2); time.sleep(3); d.settle(); d.tap('B',t=2); d.tap('B',t=2); in_list(d); d.close()

    # File transfer: the whole backup out, and back in
    d=boot(a,b); open(R+'/run/wifi-online','w').close(); unlock(d); row(d,'files')
    server=lambda: d.procs().get('kidsui-files.elf')
    def reachable():
        try: socket.create_connection(('127.0.0.1',80),timeout=2).close(); return True
        except OSError: return False
    d.until(lambda: server() and reachable(),40,'file transfer')
    pin=[v for v in open(f'/proc/{server()}/environ','rb').read().split(b'\0') if v.startswith(b'KIDSUI_PIN=')][0][11:].decode()
    def req(method,path,body=None,cookie=None):
        c=http.client.HTTPConnection('127.0.0.1',80,timeout=60); h={'X-KidsUI':'1'}
        if cookie: h['Cookie']=cookie
        c.request(method,path,body,h); r=c.getresponse(); out=(r.status,r.getheader('Set-Cookie'),r.read()); c.close(); return out
    cookie=req('POST','/api/login',pin)[1].split(';')[0]
    st,_,body=req('GET','/api/backup?name=my%20saves',cookie=cookie)
    got=zipfile.ZipFile(io.BytesIO(body)) if st==200 else None
    check('the page downloads all saves as one zip',got is not None and got.testzip() is None and got.read(ONE)==b'pond three' and got.read(TWO)==b'rabbit')
    b.put('pond five',ONE)
    st,_,answer=req('PUT','/api/restore',body,cookie); info=json.loads(answer); print(info)
    check('and takes it back: the newer save is marked',st==200 and info['count']==2 and info['same']==1 and [(f['name'],f['state']) for f in info['files']]==[('GB/Puzzle Pond.gb.sav','newer')])
    st,_,answer=req('POST','/api/restore?id='+info['id'],str(info['files'][0]['n']),cookie)
    check('the chosen save is restored, with a copy of what was there',st==200 and json.loads(answer)=={'restored':1,'kept':True} and b.get(ONE)==b'pond three' and inside([z for z in zips() if 'before-restore' in z][-1])[ONE]==b'pond five')
    d.tap('B',t=3); d.close()

    # a fresh games card beside the old system card
    def fresh(saved=False):
        g=Card('tf2',1000); g.put(pkg('TF2 card/MinUI.zip'),'MinUI.zip'); add_games(g)
        if saved: g.put('mine','Saves/GB/Puzzle Pond.gb.sav')
        os.path.exists(a.p+'/nextui-h700.log') and os.unlink(a.p+'/nextui-h700.log')
        d=Device(a,g)
        d.until(lambda: d.running('settings.elf'),90,'offer')
        time.sleep(6); d.settle(); return g,d
    mark=S+'kidsui-restore-offer'
    g,d=fresh(); d.shot('sv_offer'); check('a fresh games card is offered the saves',g.has(mark) and d.tmp('kidsui-welcome') and not g.has(ONE))
    check('beside a card that says on it is locked at once, without a setup',g.has(S+'enable-kids-mode') and g.get(S+'kidsui-answer')==answer_text('on').encode() and not d.tmp('kidsui-setup') and not d.tmp('kidsui-adult'))
    page(d,'B','sv_hand'); check('after the offer it asks for an adult',g.has(S+'kidsui-hand-over') and not g.has(mark)); page(d,'B','sv_hand_no'); setup_done(d); d.shot('sv_offer_no'); check('B: not now, and the welcome pages follow',not g.has(mark) and not g.has(ONE) and not d.same('sv_offer','sv_offer_no')); d.close()
    g,d=fresh(); d.tap('A',t=1); time.sleep(5); d.settle(); d.shot('sv_offer_done'); check('A: the saves are put back',g.get(ONE) is not None and g.get(TWO)==b'rabbit')
    page(d,'A','sv_hand2'); page(d,'B','sv_hand_no2'); setup_done(d); check('then the welcome pages',not g.has(mark) and d.tmp('kidsui-welcome')); through(d); d.close()
    g,d=fresh(True); page(d,'B','sv_hand_no3'); setup_done(d); d.shot('sv_offer_none'); check('a games card with saves is not offered anything',not g.has(mark) and d.same('sv_offer_none','sv_offer_no') and g.get(ONE)==b'mine'); d.close()

    # one card
    a,_=cards(False); a.put(pkg('TF2 card/MinUI.zip'),'MinUI.zip'); add_games(a); answered(a); d=boot(a,None); a.put('only one',ONE)
    play(d); quit(); time.sleep(6); check('one card: no automatic backup',not a.has('KidsUI backup'))
    unlock(d); row(d,'saves'); time.sleep(3); d.settle()
    def full(): # its title is where the two-card screen has it
        d.shot('sv_onecard'); x,y=(Image.open(f'{SHOTS}/{n}.png').convert('RGB').crop((200,80,440,122)) for n in ('sv_screen','sv_onecard')); return max(m for _,m in ImageChops.difference(x,y).getextrema())<80
    for _ in range(2):
        if full(): break
        print('a press got lost or doubled in the slow emulation, opening it again',flush=True); d.tap('B',t=2); d.tap('B',t=2); in_list(d); d.tap('MENU',t=1.5); in_menu(d); row(d,'saves'); time.sleep(3); d.settle()
    check('one card: the Save backup screen opens',full()); d.tap('A',t=2); d.tap('X',t=2); d.shot('sv_onecard2'); check('one card: the screen says why, and offers nothing else',d.same('sv_onecard','sv_onecard2') and not a.has('KidsUI backup')); d.close()
def crashes(b): return sum(int(x)>=128 for x in re.findall(r'nextui\.elf exited (\d+)',(b.get('.userdata/h700/logs/launch.txt') or b'').decode(errors='replace')))
def nogames():
    "a games card without games: the list says so and nothing crashes, and a menu that always crashes switches the handheld off"
    a,b=cards(False); d=boot(a,b,welcome=False); GBC='Roms/Game Boy Color (GBC)/'; GAME=GBC+'Upload Test.gbc'
    pid=lambda: d.procs().get('nextui.elf')
    def shot(n): time.sleep(1); d.settle(); d.shot(n)
    def still(sec=10): p=pid(); time.sleep(sec); return p is not None and pid()==p
    try:
        if d.tmp('kidsui-welcome'): through(d)
        shot('ng_kids'); drawn=True
    except Exception as e: print(e,flush=True); drawn=False
    check('no games: the list draws',drawn); ran=still(); check('and the menu keeps running, without a crash',ran and crashes(b)==0)
    if not (drawn and ran): d.close(); return
    p=pid()
    for k in ('L1','R1','A','B','UP','DOWN','LEFT','RIGHT','X','SELECT'): d.tap(k)
    shot('ng_keys'); check('the buttons change nothing',pid()==p and d.same('ng_kids','ng_keys'))
    d.tap('MENU',t=1.5); shot('ng_colours'); check('MENU opens the colours without a code',not d.same('ng_colours','ng_kids') and not d.tmp('kidsui-adult'))
    d.tap('B',t=1); shot('ng_back'); check('and B comes back to the same picture',d.same('ng_back','ng_kids'))
    d.nap(); shot('ng_woke'); check('sleep and wake keep the picture',d.same('ng_woke','ng_kids'))
    unlock(d); d.tap('B',t=2); in_list(d); shot('ng_adult'); check('adult mode says how to add games',not d.same('ng_adult','ng_kids') and crashes(b)==0)
    d.tap('SELECT',t=1.5); shot('ng_switcher'); d.tap('SELECT',t=1.5); shot('ng_switched'); check('the empty game switcher opens and closes',not d.same('ng_switcher','ng_adult') and d.same('ng_switched','ng_adult') and crashes(b)==0)

    # a game comes and goes through File transfer, without a restart
    def server(): return d.procs().get('kidsui-files.elf')
    def req(method,path,body=None,cookie=None):
        c=http.client.HTTPConnection('127.0.0.1',80,timeout=20); h={'X-KidsUI':'1'}
        if cookie: h['Cookie']=cookie
        c.request(method,path,body,h); r=c.getresponse(); out=(r.status,r.getheader('Set-Cookie'),r.read()); c.close(); return out
    def transfer(method,path,body=None): # opens the screen, signs in, asks, and goes back to the list
        open(R+'/run/wifi-online','w').close(); d.tap('MENU',t=1.5); in_menu(d); row(d,'files')
        def reachable():
            try: socket.create_connection(('127.0.0.1',80),timeout=2).close(); return True
            except OSError: return False
        d.until(lambda: server() and reachable(),40,'file transfer'); time.sleep(2); d.settle()
        pin=[v for v in open(f'/proc/{server()}/environ','rb').read().split(b'\0') if v.startswith(b'KIDSUI_PIN=')][0][11:].decode()
        st=req(method,path,body,req('POST','/api/login',pin)[1].split(';')[0])[0]
        time.sleep(2); d.tap('B',t=2.5); d.tap('B',t=2); in_list(d)
        os.unlink(R+'/run/wifi-online'); time.sleep(12); d.settle(); return st # or its Wi-Fi sign alone would make the pictures differ
    subprocess.run(['python3',T+'/mkrom.py',TMP+'/rom'],check=True); rom=open(TMP+'/rom','rb').read()
    st=transfer('PUT',f'/api/file?path={quote(GAME)}&parents=1',rom); shot('ng_game')
    check('a game sent over File transfer shows up without a restart',st==200 and b.get(GAME)==rom and not d.same('ng_game','ng_adult') and d.ran('power')==[])
    play(d); check('and it starts',d.running('minarch.elf'))
    d.tap('MENU',t=3); d.tap('DOWN',t=1.5); d.tap('DOWN',t=1.5); d.tap('A',t=1.5); d.tap('DOWN',t=1.5); d.tap('A',t=1) # in adult mode Options is above Quit
    d.until(lambda: not d.running('minarch.elf') and d.running('nextui.elf'),60,'quit'); d.settle(); d.tap('B',t=2); d.settle()
    st=transfer('DELETE',f'/api/item?path={quote(GAME)}'); shot('ng_gone')
    check('the last game gone: the empty list is back',st==200 and not b.has(GAME) and d.same('ng_gone','ng_adult') and crashes(b)==0)
    check('with the empty console folder still there',os.path.isdir(b.p+'/'+GBC))

    d.nap(); shot('ng_locked'); check('sleep locks it, with the kids\' text',not d.tmp('kidsui-adult') and d.same('ng_locked','ng_kids') and crashes(b)==0)
    d.ev('POWER',1); time.sleep(2.5); d.ev('POWER',0)
    try: d.until(lambda: not d.on,60,'power off')
    except Exception as e: print(e,flush=True)
    check('holding POWER switches it off',d.ran('power')==['poweroff']); d.close()

    kids_off(b,a); d=boot(a,b); shot('ng_off'); check('kids mode off: the same as for adults',same_top('ng_off','ng_adult') and crashes(b)==0)
    d.tap('MENU',t=1.5); in_menu(d); check('and MENU opens the menu without a code',not d.tmp('kidsui-adult')); d.tap('B',t=2); in_list(d); d.close()

    a,b=cards(False); os.makedirs(b.p+'/Roms/Game Boy (GB)/Empty Folder'); d=boot(a,b); shot('ng_console')
    d.tap('A',t=1.5); shot('ng_sub'); p=pid(); d.tap('A',t=1.5); shot('ng_folder'); check('an empty folder says so',not d.same('ng_folder','ng_sub') and not d.same('ng_folder','ng_console') and pid()==p and crashes(b)==0)
    d.tap('L1'); d.tap('R1'); shot('ng_folder2'); check('L1 and R1 in it change nothing',pid()==p and d.same('ng_folder2','ng_folder') and crashes(b)==0)
    d.tap('B',t=1.5); shot('ng_sub2'); check('B goes back out',d.same('ng_sub2','ng_sub') and pid()==p and crashes(b)==0); d.close()

    a,_=cards(False); a.put(pkg('TF2 card/MinUI.zip'),'MinUI.zip'); answered(a); d=boot(a,None); shot('ng_one')
    check('one card without games: the list shows',d.same('ng_one','ng_kids') and crashes(a)==0 and not d.ran('stock-menu')); d.close()

    a,b=cards(False); d=boot(a,b); hdmi=R+'/sys/class/extcon/hdmi'; os.makedirs(hdmi,exist_ok=True)
    try:
        for v,what in (('1','plugging in'),('0','unplugging')):
            p=pid(); open(hdmi+'/state','w').write(v+'\n')
            try: d.until(lambda: pid() not in (None,p),40,'restart'); time.sleep(8); ran=still(5)
            except Exception as e: print(e,flush=True); ran=False
            check(f'HDMI {what} with an empty list restarts the menu without a crash',ran and crashes(b)==0)
    finally: shutil.rmtree(hdmi,ignore_errors=True)
    d.close()

    b.put('#!/bin/sh\nkill -SEGV $$\n','.system/h700/bin/nextui.elf'); d=Device(a,b)
    try: d.until(lambda: not d.on,90,'switch off')
    except Exception as e: print(e,flush=True)
    check('a menu that always crashes switches the handheld off',d.ran('power')==['poweroff'] and crashes(b)==5); d.close()
def powersafe():
    "saves: written only when changed, whole, plain and compressed, and the space set aside for a full card"
    a,b=cards(); GB='Saves/GB/'; SAV=GB+'Puzzle Pond.gb.sav'; SRM=GB+'Puzzle Pond.srm'; R4=S+'kidsfree.'
    subprocess.run(['python3',T+'/mkrom.py',TMP+'/rom-battery','--battery'],check=True); b.put(open(TMP+'/rom-battery','rb').read(),'Roms/Game Boy (GB)/Puzzle Pond.gb')
    stamp=lambda f: (os.stat(b.p+'/'+f).st_ino,os.stat(b.p+'/'+f).st_mtime_ns) if b.has(f) else None
    temps=lambda: [os.path.join(r,f) for r,_,fs in os.walk(b.p) for f in fs if f=='kidssave.new']
    expect=lambda n,base=b'\xff'*8192: bytes([n])+base[1:16]+b'SAFE'+base[20:]
    def menu(): d.tap('MENU',t=3)
    def close_menu(): d.tap('B',t=2)
    def quit(): d.tap('MENU',t=3); d.tap('DOWN',t=1.5); d.tap('A',t=1.5); d.tap('DOWN',t=1.5); d.tap('A',t=1); d.until(lambda: not d.running('minarch.elf') and d.running('nextui.elf'),60,'quit'); d.settle()
    def again(): d.tap('A'); d.until(lambda: d.running('minarch.elf'),30,'game'); time.sleep(6)
    def saved(want,f=SAV,read=lambda x: x):
        try: d.until(lambda: b.has(f) and read(b.get(f))==want,20,'save'); return True
        except Exception as e: print(e,(b.get(f) or b'')[:24]); return False
    def rzip(x):
        if not x or x[:6]!=b'#RZIPv': return None
        out,at=b'',20
        while at<len(x): n=int.from_bytes(x[at:at+4],'little'); out+=zlib.decompress(x[at+4:at+4+n]); at+=4+n
        return out
    whole=lambda: all(b.get(R4+n)==bytes(16<<20) for n in '1234')
    def reserve(what):
        try: d.until(whole,120,'reserve'); check(what,len(glob.glob(b.p+'/'+R4+'*'))==4)
        except Exception as e: print(e); check(what,False)
    d=boot(a,b); reserve('after the start four pieces of 16 MB are set aside')
    play(d); menu(); d.shot('ps_menu'); check('opening the game menu writes the save, counted up from empty',saved(expect(0))); first=stamp(SAV)
    close_menu(); menu(); time.sleep(2); check('the menu again without a change does not write it',stamp(SAV)==first)
    close_menu(); quit(); time.sleep(3); check('nor does quitting',stamp(SAV)==first and not temps())
    again(); menu(); check('played again it counts up',saved(expect(1))); close_menu(); quit()
    check('and no temporary file is left anywhere',not temps())
    hand=bytes([40])+os.urandom(8191); b.put(hand,SAV); again(); menu(); check('a save put there by hand loads, the rest of it is kept',saved(expect(41,hand)))
    close_menu(); before=stamp(SAV); d.nap(); time.sleep(3)
    states=glob.glob(b.p+'/.userdata/shared/*/*.st*'); print('snapshot sizes',[(os.path.basename(s),os.path.getsize(s)) for s in states])
    check('sleep writes the snapshot, and leaves the unchanged save alone',len(states)==1 and os.path.getsize(states[0])>0 and stamp(SAV)==before and not temps())
    quit(); b.put('junk',S+'kidssave.new'); zips=lambda: sorted(glob.glob(a.p+'/KidsUI backup/*/saves-*.zip')); n=len(zips())
    b.put(b'y',GB+'Rocket Rabbit.gb.sav'); d.nap(); time.sleep(2)
    try: d.until(lambda: len(zips())>n,40,'backup'); time.sleep(1)
    except Exception as e: print(e)
    names=zipfile.ZipFile(zips()[-1]).namelist() if zips() else []
    check('the backup gets the save and never the temporary file',SAV in names and not any('kidssave' in x for x in names))
    again(); menu(); check('the next changed save clears the leftover away',saved(expect(42,hand)) and not temps()); close_menu(); quit()
    again(); time.sleep(5); d.nap(); check('sleep in a game writes the save too',saved(expect(43,hand))); quit(); d.close()

    f=S+'minuisettings.txt'
    def form(n): b.put(re.sub(rb'saveFormat=\d+\n',b'',b.get(f) or b'')+f'saveFormat={n}\n'.encode(),f)
    form(1); os.unlink(b.p+'/'+R4+'2')
    d=boot(a,b); reserve('a piece that was taken is made again at the next start')
    plain=bytes([7])+os.urandom(100)+bytes(8091); b.put(plain,SRM)
    play(d); menu(); check('compressed format: written as a compressed file',saved(expect(8,plain),SRM,rzip)); first=stamp(SRM)
    close_menu(); menu(); time.sleep(2); close_menu(); quit(); time.sleep(3); check('and not rewritten when unchanged',stamp(SRM)==first)
    again(); menu(); check('it loads again',saved(expect(9,plain),SRM,rzip)); close_menu(); quit(); d.close()
    form(3); d=boot(a,b); play(d); menu(); check('back to the plain format: the same name is written plain',saved(expect(10,plain),SRM)); close_menu(); quit(); check('and no temporary file is left',not temps()); d.close()
def setup():
    "The first setup: every step done and skipped, A kid and Me, and what a lost or damaged answer gives"
    G=S+'kidsui-answer'; SWITCH=S+'enable-kids-mode'; HOLD=S+'kidsui-show-hold'; CODE=S+'kidsui-code.txt'
    said=lambda c: (c.get(G) or b'').decode(errors='replace')
    def copy(a,c): return f"KidsUI setup/{(c.get(S+'kidsui-card') or b'').decode().strip()}.txt"
    def start(a,b):
        d=Device(a,b); in_setup(d); return d

    # every step skipped, then A kid
    a,b=cards(fresh=True); d=start(a,b); d.shot('su_wifi_step')
    check('a fresh card gets the setup',d.tmp('kidsui-setup') and d.tmp('kidsui-adult') and said(b)==answer_text('ask') and b.has(SWITCH) and not a.has('KidsUI setup'))
    page(d,'B','su_colour_step'); page(d,'B','su_stick_step'); page(d,'B','su_who')
    d.tap('B',t=1.5); d.settle(); d.shot('su_who_b'); check('there is no way past the question',d.same('su_who','su_who_b'))
    page(d,'DOWN','su_who_me'); page(d,'UP','su_who_kid'); check('A kid is selected first',d.same('su_who','su_who_kid') and not d.same('su_who','su_who_me'))
    d.close()
    # switched off half way
    d=start(a,b); d.shot('su_again'); check('switching off half way brings it back',d.same('su_again','su_wifi_step') and said(b)==answer_text('ask') and b.has(SWITCH))
    # every step done
    open(R+'/run/wifi-scan','w').close()
    page(d,'A','su_wifi'); time.sleep(5); d.settle(); d.shot('su_wifi'); page(d,'B','su_after_wifi'); check('the Wi-Fi page opens, and B goes on to the next step',not d.same('su_wifi','su_wifi_step') and d.same('su_after_wifi','su_colour_step'))
    page(d,'A','su_colours'); d.tap('RIGHT',t=1); page(d,'A','su_after_colours'); check('a colour is picked',b'color2=' in (b.get(S+'minuisettings.txt') or b'') and not d.same('su_after_colours','su_colours'))
    page(d,'A','su_calibrate'); d.tap('A',t=2.5)
    for x,y in ((3000,0),(0,2600),(-2200,0),(0,-2900),(0,0)): d.axis(2,x); d.axis(3,y); time.sleep(.4)
    d.tap('A',t=1.5); d.tap('A',t=1.5); d.settle(); d.shot('su_saved_stick'); page(d,'A','su_who2'); check('the stick is calibrated',b.has(S+'kidsui-stick.txt'))
    # sleep in the middle, on the question and on the code page
    d.nap(); d.settle(); d.shot('su_slept'); check('sleep stays in the setup',d.running('settings.elf') and d.same('su_slept','su_who2') and d.tmp('kidsui-adult'))
    page(d,'A','su_code'); d.nap(); d.settle(); d.shot('su_slept_code'); check('also on the code page',d.running('settings.elf') and d.same('su_slept_code','su_code'))
    page(d,'B','su_back'); check('B on the code page goes back to the question',not d.same('su_back','su_code'))
    page(d,'A','su_code2'); code(d,'1111',False); d.shot('su_code_typed'); page(d,'A','su_hold')
    for k in COMBO: d.ev(k,1)
    time.sleep(2.5); d.settle(); d.shot('su_hold_lit')
    for k in COMBO: d.ev(k,0)
    time.sleep(1); d.settle(); d.shot('su_thats_it')
    check('the four buttons light up while pressed',not d.same('su_hold_lit','su_hold') and not d.same('su_hold_lit','su_thats_it'))
    check('and after a second it says that is it',not d.same('su_thats_it','su_hold') and d.running('settings.elf'))
    check('nothing is saved before START',said(b)==answer_text('ask') and not b.has(CODE))
    page(d,'A','su_welcome'); setup_done(d)
    new=(b.get(CODE) or b'').decode(); print('code',new)
    check('A kid: saved on both cards, with the changed code',said(b)==answer_text('on') and a.get(copy(a,b))==answer_text('on').encode() and new=='2448' and not d.tmp('kidsui-setup') and not d.tmp('kidsui-adult'))
    check('then the welcome pages',d.tmp('kidsui-welcome')); through(d); unlock(d,new); check('and the new code opens the menu',d.tmp('kidsui-adult')); d.close()

    # lost and damaged, two cards, kids mode on
    for what,data in (('lost',None),('damaged',b'KidsUI answ')):
        if data is None: os.unlink(b.p+'/'+G)
        else: b.put(data,G)
        os.unlink(b.p+'/'+SWITCH); d=boot(a,b); check(f'a {what} answer beside a copy that says on: kids mode is on',b.has(SWITCH) and said(b)==answer_text('on') and not d.tmp('kidsui-setup') and not d.tmp('kidsui-adult')); d.close()
    os.unlink(b.p+'/'+G); os.unlink(a.p+'/'+copy(a,b)); os.unlink(b.p+'/'+SWITCH); d=boot(a,b); check('both answers gone: on',b.has(SWITCH) and said(b)==answer_text('on') and a.get(copy(a,b))==answer_text('on').encode() and not d.tmp('kidsui-setup')); d.close()

    # fresh cards beside a system card that says on, and an empty one
    g=Card('tf2b',1000); g.put(pkg('TF2 card/MinUI.zip'),'MinUI.zip'); add_games(g); HAND=S+'kidsui-hand-over'; OFFER=S+'kidsui-setup-offer'
    d=start(a,g); d.shot('su_hand')
    check('a fresh games card beside a card that is on is locked at once, and asks for an adult',g.has(SWITCH) and said(g)==answer_text('on') and g.has(HAND) and g.has(OFFER) and not d.tmp('kidsui-setup') and not d.tmp('kidsui-adult'))
    page(d,'A','su_hand_code'); code(d,'1111'); d.settle(); d.shot('su_hand_wrong'); check('a wrong code opens nothing',not d.tmp('kidsui-adult') and not d.same('su_hand_wrong','su_wifi_step'))
    page(d,'B','su_hand_back'); check('B goes back to asking',d.same('su_hand_back','su_hand'))
    page(d,'A','su_hand_code2'); code(d); d.settle(); d.shot('su_hand_setup'); check('the code opens the setup',d.tmp('kidsui-adult') and d.same('su_hand_setup','su_wifi_step'))
    for i in range(3): page(d,'B',f'su_hand_step{i}')
    d.nap(); in_setup(d); d.shot('su_hand_slept'); check('sleep closes and locks it, and it asks for an adult again',not d.tmp('kidsui-adult') and d.same('su_hand_slept','su_hand') and g.has(HAND) and said(g)==answer_text('on'))
    page(d,'B','su_hand_no'); setup_done(d); check('not now: locked, with the welcome pages',not g.has(HAND) and g.has(OFFER) and d.tmp('kidsui-welcome') and not d.tmp('kidsui-adult')); through(d)
    unlock(d); d.shot('su_offer'); d.nap(); in_list(d); check('the setup is offered after the code, sleep closes and locks that too',not d.tmp('kidsui-adult') and g.has(OFFER))
    unlock(d); d.shot('su_offer2'); page(d,'B','su_offer_no'); check('no: the adult menu opens, and it is not offered again',d.same('su_offer2','su_offer') and not g.has(OFFER) and d.running('settings.elf') and d.tmp('kidsui-adult'))
    d.tap('B',t=2); in_list(d); d.tap('MENU',t=1.5); in_menu(d); d.shot('su_offer_gone'); check('also not the next time',d.same('su_offer_gone','su_offer_no')); d.close()
    g=Card('tf2b',1000); g.put(pkg('TF2 card/MinUI.zip'),'MinUI.zip'); add_games(g); d=start(a,g); page(d,'B','su_hand_no2'); setup_done(d); through(d)
    unlock(d); page(d,'A','su_offer_setup')
    for i in range(3): page(d,'B',f'su_offer_step{i}')
    kid_setup(d,'su_offer_kid'); in_list(d); check('the setup after the code, A kid: locked, and not offered again',not d.tmp('kidsui-adult') and said(g)==answer_text('on') and not g.has(OFFER) and not g.has(HAND)); d.close()
    g=Card('tf2b',1000); g.put(pkg('TF2 card/MinUI.zip'),'MinUI.zip'); add_games(g); d=start(a,g); page(d,'A','su_hand_code3'); code(d); d.settle()
    for i in range(3): page(d,'B',f'su_hand_me{i}')
    page(d,'DOWN','su_hand_me3'); page(d,'A','su_hand_me4'); page(d,'A','su_hand_me5'); setup_done(d); check('the setup with the code, Me: kids mode is off on this card',not g.has(SWITCH) and said(g)==answer_text('off') and not g.has(OFFER) and not g.has(HAND)); d.close()
    d=boot(a,g); check('and stays off beside the old answers',not g.has(SWITCH) and not d.tmp('kidsui-setup')); d.close()

    # Me
    a,b=cards(False,fresh=True); d=start(a,b); d.shot('su_empty'); check('an empty games card gets the setup too',d.tmp('kidsui-setup'))
    for i in range(3): page(d,'B',f'su_me{i}')
    page(d,'DOWN','su_me_selected'); page(d,'A','su_off_page'); page(d,'B','su_off_back'); check('B goes back from Kids mode is off',d.same('su_off_back','su_me2'))
    page(d,'DOWN','su_me_selected2'); page(d,'A','su_off_page2'); page(d,'A','su_me_done'); setup_done(d); d.shot('su_me_list')
    check('Me: kids mode is off on both cards, the list is open, without the welcome pages',said(b)==answer_text('off') and a.get(copy(a,b))==answer_text('off').encode() and not b.has(SWITCH) and b.has(HOLD) and not b.has(S+'kidsui-welcome') and not d.tmp('kidsui-welcome') and not d.tmp('kidsui-setup'))
    d.tap('MENU',t=1.5); in_menu(d); d.shot('su_menu_off'); check('MENU opens the menu without a code',not d.tmp('kidsui-adult')); d.tap('DOWN',t=.5); d.settle(); d.shot('su_menu_off_mode'); d.close()
    d=boot(a,b); d.shot('su_me_again'); check('and stays off after a restart',not b.has(SWITCH) and not d.tmp('kidsui-setup') and said(b)==answer_text('off'))
    d.tap('MENU',t=1.5); in_menu(d); d.tap('DOWN',t=.5); page(d,'A','su_later_hold'); d.shot('su_later_hold')
    check('switching kids mode on later shows the way back in',said(b)==answer_text('on') and b.has(SWITCH) and b.has(HOLD))
    page(d,'A','su_later_menu'); check('once, and the welcome pages come at the next start',not b.has(HOLD) and b.has(S+'kidsui-welcome') and not d.same('su_later_menu','su_later_hold'))
    d.tap('A',t=1.5); d.settle(); check('off again',said(b)==answer_text('off') and a.get(copy(a,b))==answer_text('off').encode() and not b.has(SWITCH))
    d.tap('A',t=1.5); d.settle(); d.shot('su_later_again'); check('and on again without the page',said(b)==answer_text('on') and d.same('su_later_again','su_later_menu'))
    d.tap('A',t=1.5); d.settle(); d.tap('B',t=2); in_list(d); d.close()

    # lost and damaged, two cards, kids mode off
    for what,data in (('lost',None),('damaged',b'KidsUI answer 1 on\nmore')):
        if data is None: os.unlink(b.p+'/'+G)
        else: b.put(data,G)
        d=boot(a,b); check(f'a {what} answer beside a copy that says off: kids mode stays off',not b.has(SWITCH) and said(b)==answer_text('off') and not d.tmp('kidsui-setup')); d.close()
    g=Card('tf2b',1000); g.put(pkg('TF2 card/MinUI.zip'),'MinUI.zip'); add_games(g); d=start(a,g)
    check('a fresh games card beside one that is off gets the setup',d.tmp('kidsui-setup') and said(g)==answer_text('ask')); d.close()

    # one card
    a,_=cards(False,fresh=True); a.put(pkg('TF2 card/MinUI.zip'),'MinUI.zip'); add_games(a); d=start(a,None)
    for i in range(3): page(d,'B',f'su_one{i}')
    kid_setup(d,'su_one_kid'); setup_done(d); through(d)
    check('one card: set up, with the copy on the same card',said(a)==answer_text('on') and a.get(copy(a,a))==answer_text('on').encode() and not d.tmp('kidsui-adult')); d.close()
    os.unlink(a.p+'/'+G); os.unlink(a.p+'/'+SWITCH); d=boot(a,None); check('one card, answer lost: on',a.has(SWITCH) and said(a)==answer_text('on')); d.close()
    kids_off(a); os.unlink(a.p+'/'+G); d=boot(a,None); check('one card, lost while off: stays off',not a.has(SWITCH) and said(a)==answer_text('off')); d.close()

    # a card from 0.4.3 never sees it
    a,b=cards(fresh=True); b.put('0.4.3\n',S+'kidsui-version'); b.put('1\n',SWITCH); d=boot(a,b); d.shot('su_updated')
    check('an updated card never sees the setup',not d.tmp('kidsui-setup') and said(b)==answer_text('on') and 'starting the setup' not in (b.get('.userdata/h700/logs/launch.txt') or b'').decode()); d.close()
import io
from urllib.parse import quote
parts=dict(setup=setup,install=install,welcome=welcome,colours=colours,adult=adult,controls=controls,anbernic=anbernic,updates=updates,layouts=layouts,wifi=wifi,lights=lights,stickcheck=stickcheck,stickfreeze=lambda: stickcheck(True),stickfix=stickfix,stickmenu=stickmenu,files=files,sleep=sleep,discs=discs,keyboard=keyboard,saves=saves,powersafe=powersafe,nogames=nogames)
for n in sys.argv[1:] or parts:
    print('--',n,flush=True)
    try: parts[n]()
    except Exception as e: check(f'{n}: {e}',False)
print('FAILED: '+', '.join(fails) if fails else 'All passed'); sys.exit(bool(fails))
