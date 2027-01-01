#!/usr/bin/env python3
"""Tests of the save backup (src/saves.c through src/saves_cli.c), built for this computer with address and undefined
behaviour checks and a fault hook (KIDSUI_TEST, never in the shipped build). The cards are folders. Standard library
only. Full-card and read-only checks need root and the right to mount, without them they are skipped.
usage: test_saves.py"""
import os, sys, shutil, signal, subprocess, tempfile, zipfile, zlib, struct, hashlib, time, re

T = os.path.dirname(os.path.abspath(__file__))
fails = []
def check(name, good):
    print('PASS' if good else 'FAIL', name, flush=True)
    good or fails.append(name)

work = tempfile.mkdtemp(prefix='kidsui-saves-')
BIN = work + '/saves'
subprocess.run([os.environ.get('CC', 'gcc'), '-std=gnu11', '-g', '-O1', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
    '-fno-sanitize-recover=all', '-DKIDSUI_TEST', '-DKIDSUI_VERSION="9.9.9"', T + '/../src/saves_cli.c', '-o', BIN], check=True)
ROOT_USER = os.geteuid() == 0
sanitizer = []

GAME, OTHER = 'GB/Puzzle Pond.gb.sav', 'GBA/Star Hop.gba.sav'
NEW, OLD = 1790000000, 1770000000  # both after 2026

class Cards:
    def __init__(s, base=None, card=None, system=None):
        s.base = base or tempfile.mkdtemp(dir=work)
        s.card = card or s.base + '/card'
        s.system = system or s.base + '/system'
        os.makedirs(s.card, exist_ok=True)
        os.makedirs(s.system, exist_ok=True)
    def run(s, *args, env=None, code=False):
        e = dict(os.environ, KIDSUI_CARD=s.card, KIDSUI_SYSTEM=s.system, KIDSUI_LOCK=s.base + '/lock', DEVICE='rg40xxv',
            ASAN_OPTIONS='detect_leaks=1', TZ='UTC', **(env or {}))
        p = subprocess.run([BIN, *args], env=e, capture_output=True, text=True, errors='replace', timeout=60)
        if re.search('AddressSanitizer|LeakSanitizer|runtime error:', p.stderr): sanitizer.append((args, p.stderr[-3000:]))
        s.code = p.returncode
        return [l.split('\t') for l in p.stdout.splitlines()]
    def word(s, *args, **k):
        out = s.run(*args, **k)
        return out[-1][1] if out and out[-1][0] == 'error' else out[-1][0] if out else ''
    def value(s, out, key): return next((l[1] for l in out if l[0] == key), None)
    def put(s, name, data, when=NEW):
        p = f'{s.card}/Saves/{name}'
        os.makedirs(os.path.dirname(p), exist_ok=True)
        open(p, 'wb').write(data)
        os.utime(p, (when, when))
    def get(s, name):
        p = f'{s.card}/Saves/{name}'
        return open(p, 'rb').read() if os.path.isfile(p) else None
    def saves(s):
        top = s.card + '/Saves'
        return {os.path.relpath(f'{d}/{f}', top): open(f'{d}/{f}', 'rb').read() for d, _, fs in os.walk(top) for f in fs if not os.path.islink(f'{d}/{f}')}
    def id(s):
        p = s.card + '/.userdata/shared/kidsui-card'
        return open(p).read().strip() if os.path.exists(p) else None
    def folder(s, id=None): return f'{s.system}/KidsUI backup/{id or s.id()}'
    def zips(s, id=None):
        f = s.folder(id)
        return sorted(os.listdir(f)) if os.path.isdir(f) else []
    def newest(s): return f'{s.id()}/{[z for z in s.zips() if z.endswith(".zip")][-1]}'
    def zip(s, name=None): return zipfile.ZipFile(f'{s.system}/KidsUI backup/{name or s.newest()}')

def snapshot(*tops):  # every file and folder with its content and time: was anything written?
    out = []
    for top in tops:
        for d, ds, fs in os.walk(top):
            for f in ds + fs:
                p = f'{d}/{f}'
                st = os.lstat(p)
                out.append((p, st.st_mtime_ns, st.st_mode, open(p, 'rb').read() if os.path.isfile(p) and not os.path.islink(p) else None))
    return sorted(out)
def valid(path):
    try:
        with zipfile.ZipFile(path) as z: return z.testzip() is None and z.namelist()[0] == 'KidsUI backup.txt'
    except Exception: return False
def started(c=None):  # two saves, backed up once
    c = c or Cards()
    c.put(GAME, b'pond one' * 100)
    c.put(OTHER, b'star one' * 100)
    c.run('backup', 'game')
    return c

###############################

def round_trip():
    c = Cards()
    c.put(GAME, b'pond one' * 100); c.put(OTHER, os.urandom(300000)); c.put('GB/Puzzle Pond.gb.rtc', b'clock'); c.put('SFC/Ünïcödé (Eu) [!].sfc.sav', b'x')
    c.put('KidsUI stick check.txt', b'report'); c.put('KidsUI stick check (stopped).txt', b'report'); c.put('GB/.hidden', b'h')
    out = c.run('backup', 'hand')
    check('a backup is made, the count leaves the clock file out', out == [['made', 'saves-000001.zip', '3']] and c.code == 0)
    check('the card got an id of 16 hex digits', re.fullmatch('[0-9a-f]{16}', c.id() or ''))
    want = {k: v for k, v in c.saves().items() if not k.startswith('KidsUI') and '.hidden' not in k}
    z = c.zip()
    check('Python opens it: stored, every byte right', z.testzip() is None and all(i.compress_type == 0 and i.flag_bits == 0x800 for i in z.infolist()))
    check('it holds exactly the saves, not the stick check or hidden files', {n[6:]: z.read(n) for n in z.namelist()[1:]} == want)
    text = z.read('KidsUI backup.txt').decode()
    check('the manifest says what it is', z.namelist()[0] == 'KidsUI backup.txt' and text.startswith('KidsUI saves 1\nmade ') and text.endswith('end\n')
        and all(x in text for x in ('model rg40xxv\n', 'version 9.9.9\n', f'card {c.id()}\n', 'number 1\n', 'why hand\n', 'saves 4\n', hashlib.sha256(want[GAME]).hexdigest())))
    out = c.run('status')
    check('status: two cards, the last backup, all copied', c.value(out, 'cards') == '2' and c.value(out, 'current') == 'yes' and out[1][0] == 'last' and out[1][2] == '3' and not c.value(out, 'failed'))
    out = c.run('list')
    check('list shows it', len(out) == 1 and out[0][:2] == ['backup', c.newest()] and out[0][3:] == ['3', 'hand', 'this'])
    out = c.run('check', c.newest())
    check('check: all the same', [c.value(out, k) for k in ('saves', 'new', 'same', 'older', 'newer', 'blocked')] == ['3', '0', '3', '0', '0', '0'])
    open(c.base + '/sum', 'wb').write(want[OTHER])
    check('sum is SHA-256', c.run('sum', c.base + '/sum') == [[hashlib.sha256(want[OTHER]).hexdigest()]])
    shutil.rmtree(c.card + '/Saves')
    out = c.run('restore', c.newest(), 'keep')
    check('all of it comes back to an empty card, with the times', out == [['restored', '3']] and c.saves() == want and abs(os.stat(f'{c.card}/Saves/{GAME}').st_mtime - NEW) < 3)
    check('nothing is left of the restore', not os.path.exists(c.card + '/.kidsui-restore'))
    for bad in ('../x', c.id() + '/../saves-000001.zip', c.id() + '/saves-000001.part', c.id() + '/x.zip', c.id(), ''):
        if c.word('check', bad) != 'notfound': check('a name like ' + repr(bad) + ' is refused', False)
    check('only a name of the list is taken', True)

def unchanged():
    c = started()
    c.put('GB/Puzzle Pond.gb.rtc', b'one'); c.run('backup', 'game')
    before = snapshot(c.card, c.system)
    check('unchanged: said so', c.run('backup', 'game') == [['same']])
    check('and nothing is written to either card', snapshot(c.card, c.system) == before)
    c.put(GAME, b'pond one' * 100, NEW + 500)
    before = snapshot(c.card, c.system)
    check('the same save written again with a new time: nothing is written', c.run('backup', 'game') == [['same']] and snapshot(c.card, c.system) == before)
    c.put('GB/Puzzle Pond.gb.rtc', b'two')
    before = snapshot(c.card, c.system)
    check('only the clock file changed: nothing is written', c.run('backup', 'sleep') == [['same']] and snapshot(c.card, c.system) == before)
    big = f'{c.card}/Saves/GB/Huge.gb.sav'; open(big, 'wb').truncate(65 * 1024 * 1024)
    before = snapshot(c.card + '/.userdata', c.system)
    check('a file too big to copy: nothing is written for it alone', c.run('backup', 'game') == [['same']] and snapshot(c.card + '/.userdata', c.system) == before)
    c.put(GAME, b'pond two')
    check('a changed save: the next backup, with the new clock file', c.run('backup', 'game')[0][:2] == ['made', 'saves-000002.zip'] and c.zip().read('Saves/GB/Puzzle Pond.gb.rtc') == b'two')
    log = open(c.card + '/.userdata/h700/logs/saves.txt').read()
    check('which also says once what was too big', log.count('over 64 MB: GB/Huge.gb.sav') == 1 and 'Saves/GB/Huge.gb.sav' not in c.zip().namelist())

def carried_over():
    c = started()
    good = c.get(GAME)
    c.put(GAME, b'', NEW + 100)
    before = snapshot(c.card, c.system)
    check('an emptied save alone: nothing to do', c.run('backup', 'game') == [['same']] and snapshot(c.card, c.system) == before)
    c.put(OTHER, b'star two')
    c.run('backup', 'game')
    check('the next backup keeps the good copy of the emptied save', c.zip().read('Saves/' + GAME) == good and c.zip().read('Saves/' + OTHER) == b'star two' and c.get(GAME) == b'')
    c.put(GAME, b'cannot be read'); c.put(OTHER, b'star three')
    c.run('backup', 'game', env={'KIDSUI_UNREAD': 'Puzzle'})
    check('an unreadable save is taken from the last backup', c.zip().read('Saves/' + GAME) == good and c.zip().read('Saves/' + OTHER) == b'star three')
    c.put('GB/New.gb.sav', b'never copied')
    out = c.run('backup', 'game', env={'KIDSUI_UNREAD': 'New'})
    st = c.run('status')
    check('unreadable and never copied: the rest is backed up and the screen is told', out[0][0] == 'made' and 'Saves/GB/New.gb.sav' not in c.zip().namelist() and 'read' in (c.value(st, 'failed') or ''))
    c.run('backup', 'game')
    check('the failure goes after a success', not c.value(c.run('status'), 'failed') and not os.path.exists(c.card + '/.userdata/shared/kidsui-saves-failed'))
    os.remove(f'{c.card}/Saves/{GAME}')
    c.run('backup', 'game')
    check('a deleted save is not carried over', 'Saves/' + GAME not in c.zip().namelist())

def none():
    c = Cards()
    before = snapshot(c.card, c.system)
    check('no Saves folder: no backup, no failure, nothing written', c.run('backup', 'game') == [['same']] and c.code == 0 and snapshot(c.card, c.system) == before)
    os.makedirs(c.card + '/Saves/GB')
    c.put('KidsUI stick check.txt', b'report')
    before = snapshot(c.card, c.system)
    check('no saves: the same', c.run('backup', 'start') == [['same']] and snapshot(c.card, c.system) == before)

def other_cards():
    c = started()
    theirs = c.folder('0123456789abcdef')
    os.makedirs(theirs)
    shutil.copy(c.folder() + '/saves-000001.zip', theirs + '/saves-000001.zip')
    for f in ('saves-000002.part', 'notes.txt'): open(f'{theirs}/{f}', 'w').write('theirs')
    before = snapshot(theirs)
    for i in range(9):
        c.put(GAME, b'%d' % i); c.run('backup', 'game')
    check("another card's folder is never changed", snapshot(theirs) == before and len(c.zips()) == 5)
    out = c.run('list')
    check('its backups are listed after this card\'s own', [l[5] for l in out] == ['this'] * 5 + ['other'])
    open(c.card + '/.userdata/shared/kidsui-card', 'w').write('nonsense')
    c.put(GAME, b'new id'); c.run('backup', 'game')
    check('a broken card id is made again', re.fullmatch('[0-9a-f]{16}', c.id()) and len(c.zips()) == 1)

def one_card():
    base = tempfile.mkdtemp(dir=work)
    c = Cards(base, card=base + '/card', system=base + '/card')
    c.put(GAME, b'one')
    before = snapshot(c.card)
    check('one card: no automatic backups, nothing written', c.run('backup', 'game') == [['same']] and c.run('backup', 'off', '5') == [['same']] and snapshot(c.card) == before)
    check('one card: BACK UP NOW is refused', c.word('backup', 'hand') == 'onecard' and c.code == 1)
    check('one card: status says so', c.value(c.run('status'), 'cards') == '1')

def missing_card():
    c = started()
    c.put(GAME, b'changed')
    before = snapshot(c.system)
    env = {'KIDSUI_MOUNTS': '1'}  # the folder is there, but nothing is mounted on it
    check('no system card: refused, nothing written there', c.word('backup', 'game', env=env) == 'nocard' and snapshot(c.system) == before)
    check('and the screen is told', 'no system card' in (c.value(c.run('status', env=env), 'failed') or ''))
    check('list and restore refuse too', c.word('list', env=env) == 'nocard' and c.word('restore', c.newest(), 'all', env=env) == 'notfound' and c.get(GAME) == b'changed')

def busy():
    c = started()
    c.put(GAME, b'before')
    once = f'test -e {c.base}/done || {{ echo after > "{c.card}/Saves/{GAME}"; touch {c.base}/done; }}'
    out = c.run('backup', 'game', env={'KIDSUI_AT': 'verify', 'KIDSUI_DO': once})
    check('a save that changes during the backup: done again', out[0][0] == 'made' and c.zip().read('Saves/' + GAME) == b'after\n' and len(c.zips()) == 2)
    c.put(OTHER, b'moving')
    before = c.zips()
    word = c.word('backup', 'game', env={'KIDSUI_AT': 'verify', 'KIDSUI_DO': f'echo more >> "{c.card}/Saves/{GAME}"'})
    check('one that keeps changing: given up, the old backups stay, nothing half made', word == 'busy' and c.zips() == before)
    check('and the screen is told', 'saving' in (c.value(c.run('status'), 'failed') or ''))

def retention():
    c = Cards()
    kept = {25: [10, 20, 21, 22, 23, 24, 25], 45: [20, 30, 40, 41, 42, 43, 44, 45]}
    c.put(GAME, b'0'); c.run('backup', 'game')
    open(c.folder() + '/saves-000000.zip', 'w').write('not a backup')
    for i in range(2, 46):
        c.put(GAME, b'%d' % i); c.run('backup', 'game')
        if i in kept:
            got = [int(n[6:12]) for n in c.zips() if n != 'saves-000000.zip']
            check(f'after {i} backups the newest 5 and 3 tens stay', got == kept[i])
    check('a file that is not a backup is never removed', 'saves-000000.zip' in c.zips())
    c.put(GAME, b'safety')
    c.run('restore', c.newest(), 'all')
    for i in range(12):
        c.put(GAME, b'later %d' % i); c.run('backup', 'game')
    check('the newest copy from before a restore stays', [n for n in c.zips() if 'before-restore' in n] == ['saves-000046-before-restore.zip'])
    open(c.folder() + '/saves-000999.part', 'w').write('left by a power cut')
    c.put(GAME, b'again'); c.run('backup', 'game')
    check('a half made file is removed by the next run', not [n for n in c.zips() if n.endswith('.part')])

def keep_and_all():
    c = Cards()
    c.put(GAME, b'pond backup'); c.put(OTHER, b'star backup'); c.put('GB/Third.gb.sav', b'third'); c.put('GB/Fourth.gb.sav', b'fourth')
    c.put('GB/Puzzle Pond.gb.rtc', b'clock backup'); c.put('SFC/Alone.sfc.rtc', b'lonely clock')
    c.run('backup', 'hand'); name = c.newest()
    def change():
        c.put(GAME, b'pond later', NEW + 1000)         # newer
        c.put(OTHER, b'star earlier', OLD)             # older
        os.remove(f'{c.card}/Saves/GB/Third.gb.sav')   # new
        c.put('GB/Puzzle Pond.gb.rtc', b'clock card', OLD)
        if os.path.exists(f'{c.card}/Saves/SFC/Alone.sfc.rtc'): os.remove(f'{c.card}/Saves/SFC/Alone.sfc.rtc')
        c.put('GB/Only here.gb.sav', b'only here')
    change()
    out = c.run('check', name)
    check('check counts without the clock files', [c.value(out, k) for k in ('saves', 'new', 'same', 'older', 'newer')] == ['4', '1', '1', '1', '1'] and ['name', GAME] in out)
    out = c.run('restore', name, 'keep')
    check('keep: new and older come back, the newer stays', out == [['kept', '1'], ['restored', '2']] and c.get(GAME) == b'pond later' and c.get(OTHER) == b'star backup' and c.get('GB/Third.gb.sav') == b'third')
    check('the clock file of a save that stays stays too, a lonely one comes back', c.get('GB/Puzzle Pond.gb.rtc') == b'clock card' and c.get('SFC/Alone.sfc.rtc') == b'lonely clock')
    c.put(GAME, b'pond later', NEW + 1000); os.remove(f'{c.card}/Saves/GB/Puzzle Pond.gb.rtc')
    c.run('restore', name, 'keep')
    check('nor does a missing clock file come back for it', c.get('GB/Puzzle Pond.gb.rtc') is None and c.get(GAME) == b'pond later')
    c.put(GAME, b'pond backup'); c.run('restore', name, 'keep')
    check('but it does when the save is the same', c.get('GB/Puzzle Pond.gb.rtc') == b'clock backup')
    c.put(GAME, b'pond later', NEW + 1000); c.put(OTHER, b'star backup')
    check('saves that are not in the backup are not touched', c.get('GB/Only here.gb.sav') == b'only here')
    safety = [n for n in c.zips() if 'before-restore' in n]
    z = c.zip(f'{c.id()}/{safety[0]}')
    check('what was there before is in a safety copy', z.read('Saves/' + GAME) == b'pond later' and z.read('Saves/' + OTHER) == b'star earlier' and b'why restore\n' in z.read('KidsUI backup.txt'))
    change()
    out = c.run('restore', name, 'all')
    check('all: the newer one is replaced too, with its clock file', c.value(out, 'restored') == '3' and c.get(GAME) == b'pond backup' and c.get('GB/Puzzle Pond.gb.rtc') == b'clock backup')
    before = snapshot(c.card, c.system)
    check('a restore with nothing to do writes nothing', c.run('restore', name, 'all') == [['restored', '0']] and snapshot(c.card, c.system) == before)

def clocks():
    for label, card_time, backup_time, state in (('card 3 seconds before the backup', NEW - 3, NEW, 'older'), ('2 seconds before', NEW - 2, NEW, 'newer'),
            ('card after the backup', NEW + 100, NEW, 'newer'), ('card clock lost, 1970', 1000, NEW, 'newer'), ('card time before 2026', 1700000000, NEW, 'newer'),
            ('backup time before 2026', 1600000000, 1700000000, 'newer'), ('both on the first second of 2026 and after', 1767225600, 1767225700, 'older')):
        c = Cards()
        c.put(GAME, b'from the backup', backup_time); c.run('backup', 'game')
        c.put(GAME, b'on the card', card_time)
        out = c.run('check', c.newest())
        check(f'{label}: {state}', c.value(out, state) == '1')
    c.put(GAME, b'', NEW + 100)
    check('an empty file on the card loses nothing: older', c.value(c.run('check', c.newest()), 'older') == '1')

def offer():
    c = started()
    mark = c.card + '/.userdata/shared/kidsui-restore-offer'
    fresh = Cards(system=c.system)
    mark2 = fresh.card + '/.userdata/shared/kidsui-restore-offer'
    os.makedirs(os.path.dirname(mark2))
    check('no marker, no offer', fresh.run('offer') == [])
    open(mark2, 'w').write('1\n')
    out = fresh.run('offer')
    check('a fresh card is offered the newest backup, and the mark stays', len(out) == 1 and out[0][0] == 'backup' and out[0][1] == c.newest() and out[0][3] == '2' and out[0][5] == 'other' and os.path.exists(mark2))
    check('no system card: nothing said, the mark stays', fresh.run('offer', env={'KIDSUI_MOUNTS': '1'}) == [] and os.path.exists(mark2))
    c.put(GAME, b'second'); c.run('backup', 'game')
    data = bytearray(open(f'{c.system}/KidsUI backup/{c.newest()}', 'rb').read()); data[-40] ^= 1
    open(f'{c.system}/KidsUI backup/{c.newest()}', 'wb').write(data)
    check('a damaged newest backup: the one before is offered', fresh.run('offer')[0][1].endswith('saves-000001.zip'))
    fresh.put(GAME, b'played already')
    check('a card with saves is never offered, and the mark goes', fresh.run('offer') == [] and not os.path.exists(mark2))
    empty = Cards()
    os.makedirs(empty.card + '/.userdata/shared')
    open(empty.card + '/.userdata/shared/kidsui-restore-offer', 'w').write('1\n')
    check('no backups: no offer, and the mark goes', empty.run('offer') == [] and not os.path.exists(empty.card + '/.userdata/shared/kidsui-restore-offer'))

def safety_fails():
    c = started()
    c.put(GAME, b'precious', NEW + 100)
    other = c.folder('0123456789abcdef')
    os.makedirs(other)
    shutil.copy(c.folder() + '/saves-000001.zip', other)
    shutil.rmtree(c.folder()); open(c.folder(), 'w').write('a file where the folder should be')
    before = c.saves()
    word = c.word('restore', '0123456789abcdef/saves-000001.zip', 'all')
    check('the safety copy fails: nothing is restored', word == 'safety' and c.saves() == before and not os.path.exists(c.card + '/.kidsui-restore'))

###############################
# power cuts: kill -9 at every step, then the next start

def crashes():
    def setup():
        c = Cards()
        for i in range(3): c.put(f'GB/{i}.gb.sav', b'first %d' % i * 20000)
        c.run('backup', 'game')
        for i in range(3): c.put(f'GB/{i}.gb.sav', b'second %d' % i * 20000)
        return c
    n, bad, points = 0, [], 0
    while True:
        n += 1
        c = setup()
        first = open(c.folder() + '/saves-000001.zip', 'rb').read()
        c.run('backup', 'game', env={'KIDSUI_CRASH': str(n)})
        if c.code != -signal.SIGKILL: break
        zips = [z for z in c.zips() if z.endswith('.zip')]
        if open(c.folder() + '/saves-000001.zip', 'rb').read() != first or not all(valid(f'{c.folder()}/{z}') for z in zips): bad.append((n, 'after', c.zips()))
        c.run('finish'); out = c.run('backup', 'start')
        z = c.zip()
        if c.code or any(z.read(f'Saves/GB/{i}.gb.sav') != c.get(f'GB/{i}.gb.sav') for i in range(3)) or [x for x in c.zips() if x.endswith('.part')]: bad.append((n, 'next', out, c.zips()))
    check(f'killed at {n - 1} points during a backup: the last one stays good, the next run works {bad[:3]}', not bad and n > 10)

    n, bad, seen = 0, [], set()
    while True:
        n += 1
        c = setup()
        old = c.saves()
        os.remove(c.card + '/Saves/GB/2.gb.sav'); old = c.saves()
        new = {f'GB/{i}.gb.sav': b'first %d' % i * 20000 for i in range(3)}
        name = c.id() + '/saves-000001.zip'
        first = open(f'{c.system}/KidsUI backup/{name}', 'rb').read()
        c.run('restore', name, 'all', env={'KIDSUI_CRASH': str(n)})
        if c.code != -signal.SIGKILL: break
        # the next start is cut off too, now and then
        if n % 3 == 0: c.run('finish', env={'KIDSUI_CRASH': str(1 + n % 7)})
        c.run('finish')
        now = c.saves()
        seen.add('old' if now == old else 'new' if now == new else 'mixed')
        if now not in (old, new) or c.code or os.path.exists(c.card + '/.kidsui-restore'): bad.append((n, sorted((k, v[:8]) for k, v in now.items())))
        if open(f'{c.system}/KidsUI backup/{name}', 'rb').read() != first or not all(valid(f'{c.folder()}/{z}') for z in c.zips() if z.endswith('.zip')): bad.append((n, 'backups', c.zips()))
    check(f'killed at {n - 1} points during a restore: the saves are all old or all new {bad[:3]}', not bad and seen == {'old', 'new'})
    check('and uninterrupted it is all new', c.saves() == new)

    def cut_at(point):
        c = setup()
        c.run('restore', c.id() + '/saves-000001.zip', 'all', env={'KIDSUI_AT': point, 'KIDSUI_DO': 'kill -9 $PPID'})
        return c
    c = cut_at('gone')
    c.put('GB/1.gb.sav', b'a game saved here after the power cut')
    c.run('finish')
    check('a save written after the power cut is not overwritten', c.get('GB/1.gb.sav') == b'a game saved here after the power cut' and c.get('GB/0.gb.sav') == b'first 0' * 20000)
    c = cut_at('gone')
    before = c.saves()
    text = open(c.card + '/.kidsui-restore/go', 'rb').read()
    open(c.card + '/.kidsui-restore/go', 'wb').write(text[:-3])
    c.run('finish')
    check('a list that is not whole is never used', c.saves() == before and not os.path.exists(c.card + '/.kidsui-restore'))
    c = cut_at('gone')
    outside = c.base + '/outside'; open(outside, 'w').write('outside')
    text = open(c.card + '/.kidsui-restore/go').read().replace('GB/0.gb.sav', '../../outside').replace('GB/1.gb.sav', outside)
    open(c.card + '/.kidsui-restore/go', 'w').write(text)
    c.run('finish')
    check('a list with paths out of Saves does nothing with them', open(outside).read() == 'outside' and c.get('GB/0.gb.sav') == b'second 0' * 20000)
    c = cut_at('gone')
    os.remove(c.card + '/.kidsui-restore/go'); os.mkdir(c.card + '/.kidsui-restore/go')
    c.put('GB/0.gb.sav', b'played on')
    check('a list that can not be read: said so, and it is kept', c.word('status') == 'unfinished' and os.path.exists(c.card + '/.kidsui-restore/go'))
    check('but saves are still backed up', c.run('backup', 'game')[0][0] == 'made' and c.zip().read('Saves/GB/0.gb.sav') == b'played on')
    c = cut_at('go')
    before = c.saves()
    c.run('backup', 'start')
    check('cut off before the list was in place: nothing changes', c.saves() == before and not os.path.exists(c.card + '/.kidsui-restore'))

###############################
# damaged and hostile files

def build(entries, card='0123456789abcdef', first=None, count=None, sizes=None, manifest=None, extra=b''):
    """a backup as KidsUI writes it: entries are (path, data, time)"""
    made = NEW
    lines = [first or 'KidsUI saves 1', f'made {made} 2026-09-21 14:13', 'model rg40xxv', 'version 9.9.9', f'card {card}', 'number 1', 'why hand',
             f'saves {len(entries) if count is None else count}']
    lines += [f'{hashlib.sha256(d).hexdigest()} {len(d) if sizes is None else sizes} {t} {p}' for p, d, t in entries]
    text = manifest or ('\n'.join(lines + ['end']) + '\n').encode('utf-8', 'surrogateescape')
    body, central = b'', b''
    for name, data, when in [('KidsUI backup.txt', text, made)] + [('Saves/' + p, d, t) for p, d, t in entries]:
        raw = name.encode('utf-8', 'surrogateescape')
        y, mo, d, h, mi, s = time.gmtime(when)[:6]
        clock, date, crc = h << 11 | mi << 5 | s // 2, (y - 1980) << 9 | mo << 5 | d, zlib.crc32(data)
        central += struct.pack('<IHHHHHHIIIHHHHHII', 0x02014b50, 20, 20, 0x800, 0, clock, date, crc, len(data), len(data), len(raw), 0, 0, 0, 0, 0, len(body)) + raw
        body += struct.pack('<IHHHHHIIIHH', 0x04034b50, 20, 0x800, 0, clock, date, crc, len(data), len(data), len(raw), 0) + raw + data
    n = len(entries) + 1
    return body + central + struct.pack('<IHHHHIIH', 0x06054b50, 0, 0, n, n, len(central), len(body), 0) + extra

def place(c, data, name='0123456789abcdef/saves-000001.zip'):
    p = f'{c.system}/KidsUI backup/{name}'
    os.makedirs(os.path.dirname(p), exist_ok=True)
    open(p, 'wb').write(data)
    return name

def damaged():
    c = Cards()
    c.put(GAME, b'on the card', OLD)
    good = build([(GAME, b'pond', NEW), ('GB/Puzzle Pond.gb.rtc', b'c', NEW), (OTHER, b'star ' * 9, NEW)])
    name = place(c, good)
    check('the test builds backups as KidsUI does', c.value(c.run('check', name), 'saves') == '2')
    before = snapshot(c.card)
    bad = []
    for n in range(len(good)):
        place(c, good[:n])
        if not c.word('check', name) in ('damaged', 'bad'): bad.append(n)
        if n % 37 == 0:
            c.run('restore', name, 'all')
            if c.code != 1: bad.append(('restore', n))
    check(f'cut off at each of {len(good)} places: refused {bad[:5]}', not bad and snapshot(c.card) == before)
    for n in range(len(good)):
        data = bytearray(good); data[n] ^= 1 << (n % 8)
        place(c, bytes(data))
        if c.word('check', name) not in ('damaged', 'bad', 'newer'): bad.append(n)
        if n % 37 == 0:
            c.run('restore', name, 'all')
            if c.code != 1: bad.append(('restore', n))
    check(f'one flipped bit in each of {len(good)} places: refused {bad[:5]}', not bad and snapshot(c.card) == before)

def hostile():
    c = Cards()
    c.put(GAME, b'on the card', OLD)
    open(c.base + '/target', 'w').write('target')
    one = [(GAME, b'x', NEW)]
    cases = {'.. path': build([('../../escape', b'x', NEW)]), '.. inside': build([('GB/../../escape', b'x', NEW)]),
        'absolute path': build([(c.base + '/escape', b'x', NEW)]), 'backslash': build([('GB\\escape', b'x', NEW)]),
        'hidden name': build([('.escape', b'x', NEW)]), 'empty part': build([('GB//x', b'x', NEW)]), 'control character': build([('GB/a\x01', b'x', NEW)]),
        'not UTF-8': build([('GB/a\udcff', b'x', NEW)]), 'too deep': build([('a/' * 17 + 'x', b'x', NEW)]), 'very long': build([('a' * 300, b'x', NEW)]),
        'the same name twice': build(one * 2), 'names that differ in case': build([('GB/Game.sav', b'x', NEW), ('gb/game.SAV', b'y', NEW)]),
        'accented names that differ in case': build([('GB/É.sav', b'x', NEW), ('GB/é.sav', b'y', NEW)]),
        'a file that is also a folder': build([('GB/a', b'x', NEW), ('GB/a/b', b'y', NEW)]), 'a stick check report': build([('KidsUI stick check.txt', b'x', NEW)]),
        'a huge count': build(one, count=999999999), 'a count past the limit': build(one, count=5001), 'a wrong count': build(one, count=0),
        'a huge size': build(one, sizes=10**18), 'a size past 64 MB': build(one, sizes=64 * 1024 * 1024 + 1), 'a wrong size': build(one, sizes=2),
        'extra bytes': build(one, extra=b'x'), 'a newer format': build(one, first='KidsUI saves 2'), 'no manifest': build(one, manifest=b'hello\n'),
        'a zero in the manifest': build(one, manifest=b'KidsUI saves 1\n\0\n'), 'not a zip': b'hello', 'empty': b''}
    import io
    packed = io.BytesIO()
    with zipfile.ZipFile(io.BytesIO(build(one))) as a, zipfile.ZipFile(packed, 'w', zipfile.ZIP_DEFLATED) as b:
        for i in a.namelist(): b.writestr(i, a.read(i))
    cases['compressed entries'] = packed.getvalue()
    for label, data in cases.items():
        name = place(c, data)
        before = snapshot(c.base + '/card')
        word = c.word('check', name)
        c.run('restore', name, 'all')
        check(f'{label}: refused, nothing changed ({word})', word in ('bad', 'damaged', 'newer') and c.code == 1 and snapshot(c.base + '/card') == before
            and not os.path.exists(c.base + '/escape') and not os.path.exists(c.card + '/escape'))
    check('a newer format is named as that', c.word('check', place(c, cases['a newer format'])) == 'newer')

    # links and folders in the way on the card
    c = started()
    name = c.newest()
    outside = c.base + '/outside'; os.makedirs(outside); open(outside + '/Puzzle Pond.gb.sav', 'w').write('outside')
    shutil.rmtree(c.card + '/Saves/GB'); os.symlink(outside, c.card + '/Saves/GB')
    os.remove(f'{c.card}/Saves/{OTHER}'); os.symlink(outside + '/Puzzle Pond.gb.sav', f'{c.card}/Saves/{OTHER}')
    os.symlink(outside, c.card + '/Saves/link'); os.mkfifo(c.card + '/Saves/pipe')
    out = c.run('check', name)
    check('links where folders or files should be are blocked', c.value(out, 'blocked') == '2')
    out = c.run('restore', name, 'all')
    check('and never followed or replaced', c.value(out, 'restored') == '0' and os.listdir(outside) == ['Puzzle Pond.gb.sav'] and open(outside + '/Puzzle Pond.gb.sav').read() == 'outside' and os.path.islink(c.card + '/Saves/GB'))
    c.put('N64/Real.sav', b'real')
    c.run('backup', 'game')
    check('links and special files are left out of a backup', c.zip().namelist() == ['KidsUI backup.txt', 'Saves/N64/Real.sav'])
    os.remove(c.card + '/Saves/N64/Real.sav'); os.makedirs(c.card + '/Saves/N64/Real.sav/x')
    check('a folder where the file goes is blocked', c.value(c.run('check', c.newest()), 'blocked') == '1')
    shutil.rmtree(c.card + '/Saves/N64'); open(c.card + '/Saves/N64', 'w').write('a file')
    check('a file where the folder goes is blocked', c.value(c.run('check', c.newest()), 'blocked') == '1' and c.value(c.run('restore', c.newest(), 'all'), 'restored') == '0')
    shutil.rmtree(c.card + '/Saves'); os.symlink(outside, c.card + '/Saves')
    before = snapshot(outside, c.system)
    word = c.word('backup', 'game')
    check('Saves itself a link: nothing is read or written through it', word == 'read' and snapshot(outside) == [x for x in before if x[0].startswith(outside)] and c.word('restore', c.newest(), 'all') in ('read', 'safety', 'games'))
    check('nothing appeared in the folder it points to', os.listdir(outside) == ['Puzzle Pond.gb.sav'])

###############################
# a full or read-only card, on a real file system

def with_mounts(run):
    ats = [tempfile.mkdtemp(dir=work) for _ in range(2)]
    done = []
    for at, size in zip(ats, ('70m', '70m')):
        if ROOT_USER and not subprocess.run(['mount', '-t', 'tmpfs', '-o', 'size=' + size, 'tmpfs', at], capture_output=True).returncode: done.append(at)
    if len(done) < 2: print('SKIP full and read-only cards (needs root and the right to mount)', flush=True)
    else:
        try: run(*ats)
        except Exception as e: check(f'mounted cards: {e!r}', False)
    for at in done: subprocess.run(['umount', '-l', at])

def full_and_read_only(card, system):
    c = started(Cards(card=card, system=system))
    env = {'KIDSUI_MOUNTS': '1'}
    check('a mounted system card is recognised', c.run('status', env=env) and not c.value(c.run('status', env=env), 'failed'))
    c.put(GAME, b'changed', NEW + 100)
    filler = lambda at: subprocess.run(['fallocate', '-l', str(os.statvfs(at).f_bavail * os.statvfs(at).f_frsize - 40 * 1024 * 1024), at + '/filler'], check=True)
    filler(system)
    before = snapshot(c.folder())
    check('a full system card: refused, the backups stay as they are', c.word('backup', 'game', env=env) == 'space' and [x[0] for x in snapshot(c.folder())] == [x[0] for x in before] and valid(c.folder() + '/saves-000001.zip'))
    check('the screen is told', 'full' in (c.value(c.run('status', env=env), 'failed') or ''))
    saves = c.saves()
    check('a restore without room for the safety copy changes nothing', c.word('restore', c.newest(), 'all', env=env) == 'space' and c.saves() == saves)
    os.remove(system + '/filler')
    filler(card)
    check('a full games card: nothing is restored', c.word('restore', c.newest(), 'all', env=env) == 'room' and c.saves() == saves and not os.path.exists(card + '/.kidsui-restore'))
    os.remove(card + '/filler')
    for at in (system, card):
        subprocess.run(['mount', '-o', 'remount,ro', at], check=True)
        c.put(GAME, b'changed again') if at == system else None
        saves = c.saves()
        before = (c.saves(), snapshot(system) if at == system else None)
        a = c.word('backup', 'game', env=env) if at == system else 'card'
        b = c.word('restore', c.newest(), 'all', env=env)
        check(f'a read-only {"system" if at == system else "games"} card: refused ({a}, {b}), nothing changes', a == 'card' and b == ('safety' if at == system else 'games') and c.code == 1 and (c.saves(), snapshot(system) if at == system else None) == before)
        subprocess.run(['mount', '-o', 'remount,rw', at], check=True)

try:
    for part in (round_trip, unchanged, carried_over, none, other_cards, one_card, missing_card, busy, retention, keep_and_all, clocks, offer, safety_fails,
                 crashes, damaged, hostile):
        print('--', part.__name__, flush=True)
        part()
    print('-- full and read-only cards', flush=True)
    with_mounts(full_and_read_only)
    check('the memory and undefined behaviour checks found nothing', not sanitizer)
    if sanitizer: print(sanitizer[0])
finally:
    shutil.rmtree(work, ignore_errors=True)
print('FAILED: ' + ', '.join(fails) if fails else 'All passed'); sys.exit(bool(fails))
