#!/usr/bin/env python3
"""Tests of the power-cut safe saves (src/kids_safe.c through test/safe_driver.c), built for this computer with address
and undefined behaviour checks, crash and fault hooks (KIDSUI_TEST) and small reserve pieces. Standard library only.
The full-card checks need root and the right to mount a tmpfs, without them they are skipped. What a power cut does to
a real FAT32 card is in test/test_powercut.py.
usage: test_safe.py"""
import os, sys, fcntl, shutil, signal, subprocess, tempfile, re

T = os.path.dirname(os.path.abspath(__file__))
fails = []
def check(name, good):
    print('PASS' if good else 'FAIL', name, flush=True)
    good or fails.append(name)

PIECE, CHUNK, SPARE, MARGIN = 256 * 1024, 64 * 1024, 128 * 1024, 64 * 1024
SMALL = [f'-DSAFE_PIECE={PIECE}', f'-DSAFE_CHUNK={CHUNK}', '-DSAFE_PAUSE=0', f'-DSAFE_SPARE={SPARE}', f'-DSAFE_MARGIN={MARGIN}']
TEMP = 'kidssave.new'
os.umask(0o022)
work = tempfile.mkdtemp(prefix='kidsui-safe-')
CC = os.environ.get('CC', 'gcc')
for std in ('gnu99', 'gnu11'): # as shipped: no hooks, the real sizes
    subprocess.run([CC, f'-std={std}', '-O2', '-Wall', '-Wextra', '-Werror', '-c', T + '/../src/kids_safe.c', '-o', f'{work}/{std}.o'], check=True)
    check(f'builds without warnings as {std}', True)
BIN = work + '/safe'
subprocess.run([CC, '-std=gnu11', '-g', '-O1', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
    '-DKIDSUI_TEST', *SMALL, T + '/safe_driver.c', '-o', BIN], check=True)
sanitizer = []

def run(*args, **env):
    p = subprocess.run([BIN, *args], env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1', **env), capture_output=True, text=True, errors='replace', timeout=60)
    if re.search('AddressSanitizer|LeakSanitizer|runtime error:', p.stderr): sanitizer.append((args, p.stderr[-3000:]))
    return p.returncode
def data(content):
    f = tempfile.mkstemp(dir=work)
    os.write(f[0], content); os.close(f[0])
    return f[1]
def read(p): return open(p, 'rb').read() if os.path.isfile(p) else None
def put(p, content):
    os.makedirs(os.path.dirname(p), exist_ok=True)
    open(p, 'wb').write(content)
def folder(): return tempfile.mkdtemp(dir=work)
def write(path, content, reserve='-', how='', **env): return run('write', path, data(content), reserve, how, **env) # 0 = written
def temp_left(d): return os.path.lexists(f'{d}/{TEMP}')
P = 'kidsfree.'
def pieces(r): return {n[len(P):]: os.stat(f'{r}/{n}').st_size for n in os.listdir(r) if n.startswith(P)}
def empty(r):
    shutil.rmtree(r, ignore_errors=True)
    os.mkdir(r)
FULL = {n: PIECE for n in '1234'}

OLD, NEW, NEXT = os.urandom(200000), os.urandom(180000), os.urandom(1000)

def basics():
    d = folder(); f = d + '/Puzzle Pond.gb.sav'
    check('a new save is written', write(f, OLD) == 0 and read(f) == OLD and not temp_left(d))
    check('with the mode old saves got', os.stat(f).st_mode & 0o777 == 0o644)
    check('and replaced', write(f, NEW) == 0 and read(f) == NEW and os.listdir(d) == ['Puzzle Pond.gb.sav'])
    check('an empty one', write(f, b'') == 0 and read(f) == b'')
    big = os.urandom(3 * CHUNK + 5)
    check('one of several chunks', write(f, big) == 0 and read(f) == big)
    os.chdir(d)
    check('a name without a folder', write('plain.sav', NEXT) == 0 and read(d + '/plain.sav') == NEXT)
    os.chdir(work)
    check('a missing folder: no', write(d + '/nowhere/x.sav', NEW) == 1)
    os.mkdir(d + '/taken.sav')
    check('a folder under that name: no, and no temp is left', write(d + '/taken.sav', NEW) == 1 and os.path.isdir(d + '/taken.sav') and not temp_left(d))
    check('no data, no path, or a path without room: no', run('odd', d + '/odd.sav') == 0 and not os.path.exists(d + '/odd.sav'))

def same():
    d = folder(); f = d + '/x.sav'; put(f, OLD)
    yes = lambda c, p=f: run('same', p, data(c)) == 0
    check('Safe_same: the same bytes', yes(OLD))
    check('Safe_same: shorter, longer or one byte different', not yes(OLD[:-1]) and not yes(OLD + b'x') and not yes(OLD[:-1] + bytes([OLD[-1] ^ 1])) and not yes(bytes([OLD[0] ^ 1]) + OLD[1:]))
    check('Safe_same: missing or a folder', not yes(OLD, d + '/no') and not yes(b'', d) and not yes(b'', d + '/no'))
    put(f, b'')
    check('Safe_same: an empty file', yes(b'') and not yes(b'x'))

def crashes():
    "dies at every step in turn: the save is always one of the two, whole"
    for what, old, how, leftover in (('replacing a save', OLD, '', None), ('replacing, with a leftover temp', OLD, '', b'junk' * 100),
            ('replacing through a writer', OLD, 'wrap', None), ('the first save', None, '', None), ('over an empty file', b'', '', None),
            ('the first save through a writer', None, 'wrap', b'junk')):
        new = b'Z' + NEW if how else NEW
        n, bad, after = 0, [], []
        while n < 200:
            n += 1
            d = folder(); f = d + '/x.sav'
            if old is not None: put(f, old)
            if leftover: put(f'{d}/{TEMP}', leftover)
            code = write(f, NEW, how=how, KIDSUI_CRASH=str(n))
            if code != -signal.SIGKILL: break
            if read(f) not in (old, new): bad.append(n)
            if not (write(f, NEXT) == 0 and read(f) == NEXT and not temp_left(d)): after.append(n)
        check(f'{what}: cut at each of {n - 1} steps, always the old or the new one, whole', n > 5 and not bad)
        check(f'{what}: and the next save works and leaves no temp', not after)
        check(f'{what}: without a cut it is written', code == 0 and read(f) == new)

def faults():
    for leftover in (False, True):
        for name in ('open', 'write', 'fsync_dir', 'fsync_file', 'rename', 'close'):
            def attempt(spec):
                d = folder(); f = d + '/x.sav'; put(f, OLD)
                if leftover: put(f'{d}/{TEMP}', b'junk')
                code = write(f, NEW, KIDSUI_FAIL=spec)
                return code, read(f), temp_left(d) and not (name == 'open' and read(f'{d}/{TEMP}') == b'junk') # no folder, nothing touched
            what = name + (', with a leftover temp' if leftover else '')
            code, got, temp = attempt(name)
            check(f'{what} always fails: says no, the old save stays, no temp', code == 1 and got == OLD and not temp)
            good, late = True, 0
            for k in range(1, 9):
                code, got, temp = attempt(f'{name}:{k}')
                good &= not temp and code in (0, 1) and (got == NEW if code == 0 else got in (OLD, NEW))
                if code == 1 and got == NEW: late += 1; good &= name.startswith('fsync') # only a sync after the rename
            check(f'{what} fails once, at any of its calls: old or new, no temp', good and (late > 0) == name.startswith('fsync'))

def leftovers_and_writers():
    d = folder(); f = d + '/x.sav'; put(f, OLD); put(f'{d}/{TEMP}', os.urandom(999999))
    check('a leftover temp, also a garbage one, is replaced', write(f, NEW) == 0 and read(f) == NEW and not temp_left(d))
    put(f'{d}/{TEMP}', b'junk')
    check('also through a writer', write(f, OLD, how='wrap') == 0 and read(f) == b'Z' + OLD and not temp_left(d))
    check('a writer that fails: the old one stays, no temp', write(f, NEW, how='bad') == 1 and read(f) == b'Z' + OLD and not temp_left(d))
    check('a writer that says yes but creates nothing: no', write(f, NEW, how='none') == 1 and read(f) == b'Z' + OLD and not temp_left(d))

def reserve():
    d = folder(); r = d + '/shared'
    check('topUp without the folder: nothing happens', run('topup', r) == 0 and not os.path.exists(r))
    os.mkdir(r)
    check('topUp makes four whole pieces of zeros', run('topup', r) == 0 and pieces(r) == FULL and all(read(f'{r}/{P}{n}') == bytes(PIECE) for n in FULL))
    stamp = lambda: sorted((n, s.st_ino, s.st_mtime_ns, s.st_ctime_ns) for n, s in [('.', os.stat(r))] + [(n, os.stat(f'{r}/{n}')) for n in os.listdir(r)])
    before = stamp(); run('topup', r)
    check('a second topUp writes nothing', stamp() == before)
    p = f'{r}/{P}'; os.unlink(p + '3'); put(p + '2', b'short'); put(p + '4', bytes(PIECE + 1)); put(p + 'new', b'half'); put(r + '/other.txt', b'mine'); keep = os.stat(p + '1').st_ino
    run('topup', r)
    check('missing and wrong-size pieces are made again, a leftover part goes', pieces(r) == FULL and os.stat(p + '1').st_ino == keep and read(r + '/other.txt') == b'mine')
    os.unlink(p + '1')
    fd = os.open(r, os.O_RDONLY); fcntl.flock(fd, fcntl.LOCK_EX)
    run('topup', r); busy = '1' not in pieces(r); os.close(fd)
    check('while another topUp is at work it does nothing', busy)
    empty(r)
    both = [subprocess.Popen([BIN, 'topup', r]) for _ in range(2)]
    check('two topUps at once: four whole pieces', [p.wait() for p in both] == [0, 0] and pieces(r) == FULL)
    n, bad = 0, []
    while n < 300:
        n += 1
        empty(r)
        if run('topup', r, KIDSUI_CRASH=str(n)) != -signal.SIGKILL: break
        run('topup', r)
        if pieces(r) != FULL: bad.append(n)
    check(f'cut at each of {n - 1} steps of topUp, the next one completes it', n > 10 and not bad)
    for name in ('open', 'write', 'fsync_dir', 'fsync_file', 'rename'):
        empty(r)
        run('topup', r, KIDSUI_FAIL=name)
        left = pieces(r)
        run('topup', r)
        check(f'topUp with {name} failing leaves no part, and the next one completes it', 'new' not in left and pieces(r) == FULL)

def full_card():
    m = folder()
    if os.geteuid() or subprocess.run(['mount', '-t', 'tmpfs', '-o', 'size=4m', 'tmpfs', m], capture_output=True).returncode:
        print('SKIP the full-card checks: they need root and the right to mount')
        return
    try:
        r = m + '/shared'; f = m + '/saves/x.sav'; filler = m + '/filler'
        os.mkdir(m + '/saves')
        free = lambda: os.statvfs(m).f_bavail * os.statvfs(m).f_frsize
        def fill(leave):
            if os.path.exists(filler): os.unlink(filler)
            put(filler, bytes(free() - leave))
        def setup(old=OLD):
            for p in (filler, f):
                if os.path.exists(p): os.unlink(p)
            empty(r)
            run('topup', r)
            if old is not None: put(f, old)
            fill(16 * 1024)
        big, huge = os.urandom(200 * 1024), os.urandom(450 * 1024)
        setup()
        check('a full card without a reserve: no, and the old save is intact', write(f, big) == 1 and read(f) == OLD and not temp_left(r) and pieces(r) == FULL)
        check('with the reserve the new one is in place', write(f, big, r) == 0 and read(f) == big and not temp_left(r))
        check('and only the piece needed is gone, the highest', sorted(pieces(r)) == ['1', '2', '3'])
        setup()
        check('a bigger save takes two', write(f, huge, r) == 0 and read(f) == huge and sorted(pieces(r)) == ['1', '2'])
        os.unlink(filler); run('topup', r)
        check('once there is room topUp puts them back', pieces(r) == FULL)
        setup()
        check('a save that no reserve makes room for: no, the old one stays', write(f, os.urandom(2 * 1024 * 1024), r) == 1 and read(f) == OLD and not temp_left(r))
        setup()
        check('the first save on a full card', os.unlink(f) is None and write(f, big, r) == 0 and read(f) == big)
        setup(); os.truncate(f'{r}/{P}4', 5); fill(16 * 1024)
        check('an incomplete piece is not taken', write(f, big, r) == 0 and sorted(pieces(r)) == ['1', '2', '4'])
        n, bad, after = 0, [], []
        while n < 300:
            n += 1
            setup()
            if write(f, big, r, KIDSUI_CRASH=str(n)) != -signal.SIGKILL: break
            if read(f) not in (OLD, big): bad.append(n)
            if not (write(f, NEXT, r) == 0 and read(f) == NEXT and not temp_left(r)): after.append(n)
        check(f'full card: cut at each of {n - 1} steps, old or new, and the next save works', n > 10 and not bad and not after)
        empty(r); os.unlink(filler)
        fill(600 * 1024); run('topup', r); got = pieces(r)
        check('on a fuller card topUp makes only what fits, and leaves room', 0 < len(got) < 4 and set(got.values()) == {PIECE} and free() >= SPARE)
        empty(r); fill(PIECE); run('topup', r)
        check('on a too full card it makes none', pieces(r) == {})
    finally:
        subprocess.run(['umount', m])

try:
    os.chdir(work)
    for part in (basics, same, crashes, faults, leftovers_and_writers, reserve, full_card): part()
    check('no address or undefined behaviour errors', not sanitizer)
    for args, text in sanitizer[:3]: print(args, text)
finally:
    os.chdir('/')
    shutil.rmtree(work, ignore_errors=True)
print('FAILED: ' + ', '.join(fails) if fails else 'All passed')
sys.exit(bool(fails))
