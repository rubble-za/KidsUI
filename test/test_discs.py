"""One entry per disc game: src/kids_discs.c, built for this computer. Needs cc, or the zig package of the build."""
import os,shutil,subprocess,sys,tempfile
T=os.path.dirname(os.path.abspath(__file__)); W=tempfile.mkdtemp(); fails=[]
def check(n,good,got=None): print('PASS' if good else 'FAIL',n,'' if good or got is None else got,flush=True); good or fails.append(n)
def build():
    compilers=[[c] for c in ('cc','gcc','clang') if shutil.which(c)]+[[sys.executable,'-m','ziglang','cc']]
    for cc in compilers:
        for san in (['-fsanitize=address,undefined'],['-fsanitize=undefined'],[]):
            r=subprocess.run(cc+['-std=gnu99','-Wall','-Werror','-g','-O1','-D_GNU_SOURCE',*san,T+'/discs_driver.c',T+'/../src/kids_discs.c','-o',W+'/discs'],capture_output=True,text=True)
            if not r.returncode and not subprocess.run([W+'/discs','clean','x'],capture_output=True).returncode: print('built with',' '.join(cc+san)); return
            last=r.stderr
    sys.exit('cannot build: '+last)
def run(*a):
    r=subprocess.run([W+'/discs',*a],capture_output=True,text=True,errors='replace',timeout=60)
    if r.returncode or 'runtime error' in r.stderr or 'Sanitizer' in r.stderr: check(f'no error in {a[0]}',False,r.stderr)
    return r
n=0
def folder(files):
    "name -> content. A list is a .cue naming those files, a tuple an .m3u"
    global n; n+=1; d=f'{W}/{n}'; os.makedirs(d)
    for name,c in files.items():
        if isinstance(c,list): c=''.join(f'FILE "{f}" BINARY\n  TRACK 01 MODE2/2352\n' for f in c)
        if isinstance(c,tuple): c=''.join(f+'\n' for f in c)
        open(f'{d}/{name}','wb').write(c if isinstance(c,bytes) else c.encode())
    return d
def kept(files): return sorted(run('hide',folder(files)).stdout.split('\n')[:-1])
def lists(what,files,expect): got=kept(files); check(what,got==sorted(expect),got)
build()

lists('a loose cue and bin show once',{'Game.cue':['Game.bin'],'Game.bin':''},['Game.cue'])
many={f'Game (Track {i}).bin':'' for i in range(1,13)}; lists('many tracks',{'Game.cue':list(many),**many},['Game.cue'])
lists('unquoted names, also with spaces',{'a.cue':'FILE My Game (Track 1).bin BINARY\nfile second.wav wave\n','My Game (Track 1).bin':'','second.wav':''},['a.cue'])
lists('case does not matter',{'GAME.CUE':'file "game.BIN" binary\n','Game.bin':''},['GAME.CUE'])
lists('CRLF, byte order mark and indents',{'a.cue':b'\xef\xbb\xbf  FILE "a.bin" BINARY  \r\n\tTRACK 01 AUDIO\r\n\tFILE "b.bin" BINARY\r\n','a.bin':'','b.bin':''},['a.cue'])
two={'G.m3u':('G (Disc 1).cue','G (Disc 2).cue'),'G (Disc 1).cue':['d1.bin'],'d1.bin':'','G (Disc 2).cue':['d2.bin'],'d2.bin':''}
lists('an m3u of cues with tracks shows once',two,['G.m3u'])
lists('# lines and a missing disc in an m3u',{'G.m3u':b'\xef\xbb\xbf#EXTM3U\r\n\r\n#x.chd\r\nmissing.chd\r\nOne.chd\r\n','one.chd':'','x.chd':''},['G.m3u','x.chd'])
lists('an m3u with none of its discs hides nothing',{'G.m3u':('no.chd',),'other.chd':''},['G.m3u','other.chd'])
lists('an m3u never hides an m3u',{'A.m3u':('B.m3u','a.chd'),'B.m3u':('A.m3u',),'a.chd':''},['A.m3u','B.m3u'])
lists('a cue with a missing track hides nothing',{'a.cue':['a.bin','b.bin'],'a.bin':''},['a.cue','a.bin'])
lists('a cue never hides a cue or m3u',{'a.cue':['b.cue','c.m3u'],'b.cue':'','c.m3u':''},['a.cue','b.cue','c.m3u'])
lists('a cue naming a path hides nothing',{'a.cue':['sub/a.bin'],'b.cue':['..\\b.bin'],'a.bin':'','b.bin':''},['a.cue','a.bin','b.cue','b.bin'])
lists('an m3u path is left out, the rest still counts',{'G.m3u':('sub/a.chd','b.chd'),'a.chd':'','b.chd':''},['G.m3u','a.chd'])
lists('ccd, img and sub show as the img',{'x.ccd':'','x.img':'','x.sub':''},['x.img'])
lists('mds and sbi beside their image',{'y.mds':'','y.mdf':'','z.sbi':'','Z.CHD':''},['y.mdf','Z.CHD'])
lists('companions without an image stay',{'x.ccd':'','y.sub':''},['x.ccd','y.sub'])
lists('a lone bin stays',{'Omega.bin':''},['Omega.bin'])
lists('Mega Drive .bin files next to other things stay',{'Sonic.bin':'','Other.md':'','notes.txt':'','Another.bin':''},['Sonic.bin','Other.md','notes.txt','Another.bin'])
lists('chd and pbp stay',{'a.chd':'','b.pbp':''},['a.chd','b.pbp'])
lists('two m3us in one folder',{'A.m3u':('a1.chd','a2.chd'),'B.m3u':('b1.chd',),'a1.chd':'','a2.chd':'','b1.chd':''},['A.m3u','B.m3u'])
lists('a hidden file still completes a cue',{'a.cue':['.x.bin','a.bin'],'.x.bin':'','a.bin':''},['a.cue'])
for what,sheet in (('empty',b''),('garbage',bytes(range(256))*200),('an endless line',b'FILE "a.bin'+b'x'*300000),('a huge file',b'FILE "a.bin" BINARY\n'+b'REM\n'*40000),
    ('an open quote',b'FILE "a.bin BINARY\n'),('no type and no quotes',b'FILE a.bin\n'),('100 files',b'FILE "a.bin" BINARY\n'*100),('a long name',b'FILE "'+b'a'*600+b'" BINARY\n'),('a zero byte',b'FILE "a.bin\0" BINARY\n')):
    lists(f'a broken cue hides nothing: {what}',{'b.cue':sheet,'a.bin':''},['b.cue','a.bin'])
    d=folder({'b.m3u':sheet,'a.bin':''}); check(f'a broken m3u is harmless: {what}',sorted(run('hide',d).stdout.split())==['a.bin','b.m3u'])
    run('m3u',d+'/a.bin'); run('main',d+'/a.bin'); run('older',d+'/b.cue',d+'/b.m3u',d)
for a,b in (('\ufeff  x.cue \r\n','x.cue'),('#EXTM3U',''),('   ',''),('',''),('a #b.cue\t','a #b.cue')): check(f'clean {a!r}',run('clean',a).stdout==b,run('clean',a).stdout)

d=folder({**two,'Z.m3u':('g (disc 2).CUE',),'lone.chd':'','empty.m3u':('no.chd',)})
m3u=lambda f: run('m3u',f'{d}/{f}').stdout
check('findM3u: the m3u that lists a disc',m3u('G (Disc 1).cue')==d+'/G.m3u',m3u('G (Disc 1).cue'))
check('findM3u: the first of two by name',m3u('G (Disc 2).cue')==d+'/G.m3u',m3u('G (Disc 2).cue'))
check('findM3u: an m3u with a disc is its own',m3u('Z.m3u')==d+'/Z.m3u')
check('findM3u: not an m3u without discs, not a file no m3u lists',m3u('empty.m3u')=='' and m3u('lone.chd')=='' and m3u('d1.bin')=='')
d=folder({'Game.cue':['Game.bin','b.wav'],'Game.bin':'','b.wav':'','half.cue':['h.bin','gone.bin'],'h.bin':'','lone.bin':'','x.chd':''})
main=lambda f: run('main',f'{d}/{f}').stdout
check('main: a track stands for its cue',main('Game.bin')==d+'/Game.cue' and main('b.wav')==d+'/Game.cue')
check('main: not a broken cue, a lone bin or another ending',main('h.bin')=='' and main('lone.bin')=='' and main('x.chd')=='' and main('Game.cue')=='')

d=folder({**two,'t.cue':['t (Track 1).bin','t (Track 2).bin']}); s=folder({})
def save(name,age): open(f'{s}/{name}.sav','w').close(); os.utime(f'{s}/{name}.sav',(1e9-age,1e9-age))
older=lambda rom,m3u='': run('older',f'{d}/{rom}',m3u and f'{d}/{m3u}',s).stdout
check('older: nothing without saves',older('t.cue')=='')
save('t (Track 1).bin',50); save('t (Track 2).bin',20); check('older: the newest of the tracks',older('t.cue')==s+'/t (Track 2).bin.sav',older('t.cue'))
save('d1.bin',30); save('G (Disc 2).cue',40); check('older: discs and tracks of the m3u, the newest',older('G (Disc 1).cue','G.m3u')==s+'/d1.bin.sav',older('G (Disc 1).cue','G.m3u'))
save('d2.bin',10); check('older: also from the other disc',older('G (Disc 1).cue','G.m3u')==s+'/d2.bin.sav')
save('lone.chd',1); check('older: nothing for other games',older('lone.chd')=='')

files={}
for g in range(300):
    for t in range(10): files[f'Game {g:03d} (Track {t}).bin']=''
    files[f'Game {g:03d}.cue']=[f'Game {g:03d} (Track {t}).bin' for t in range(10)]
for i in range(5000): files[f'Other {i:04d}.gb']=''
d=folder(files); r=run('hide',d); took=float(r.stderr.split()[-1]); got=r.stdout.count('\n')
check(f'{len(files)} files with 300 cues in under a second ({took:.3f}s)',took<1 and got==5300,(took,got))
shutil.rmtree(W)
print('FAILED: '+', '.join(fails) if fails else 'All passed'); sys.exit(bool(fails))
