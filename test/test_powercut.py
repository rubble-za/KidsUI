#!/usr/bin/env python3
"""A power cut at every moment of a save, on a real FAT32 file system. The kernel's dm-log-writes records every write and
flush while src/kids_safe.c works on a small card image. Each state the card could be left in is then made again:
every prefix of the writes, and, among writes with no flush between them (they may land in any order), each one left out
and each one alone. In every state the save has to be the old or the new one, and the handheld has to be able to go on:
next save, a filled card, no file system error, nothing else changed.
Needs root, Linux with dm-log-writes, dmsetup and mkfs.vfat. The driver is built with gcc, or give a static one built
with the small sizes below in KIDSUI_SAFE_DRIVER. Without those it says why and ends with 0. Standard library only.
usage: test_powercut.py"""
import os, sys, shutil, struct, subprocess, tempfile, time, hashlib

T = os.path.dirname(os.path.abspath(__file__))
PIECE = 256 * 1024
SMALL = [f'-DSAFE_PIECE={PIECE}', '-DSAFE_CHUNK=65536', '-DSAFE_PAUSE=0', '-DSAFE_SPARE=131072', '-DSAFE_MARGIN=65536']
SECTOR_FLUSH, SECTOR_FUA, SECTOR_DISCARD, SECTOR_MARK = 1, 2, 4, 8
IMAGE_MB = 16 # small, so that filling every free cluster after each cut stays quick
SAVE, RESERVE = 'Saves/GB/Puzzle Pond.gb.sav', '.userdata/shared'

def skip(why):
    print('SKIP test_powercut.py: ' + why)
    sys.exit(0)
def sh(*c, ok=True):
    p = subprocess.run(c, capture_output=True, text=True, errors='replace')
    assert not ok or not p.returncode, (c, p.stdout, p.stderr)
    return p

if sys.platform != 'linux' or os.geteuid(): skip('needs root on Linux')
for tool in ('dmsetup', 'mkfs.vfat', 'losetup', 'blockdev'):
    if not shutil.which(tool): skip(tool + ' is missing')
sh('modprobe', 'dm-log-writes', ok=False)
if 'log-writes' not in sh('dmsetup', 'targets', ok=False).stdout: skip('the kernel has no dm-log-writes')

work = tempfile.mkdtemp(prefix='kidsui-powercut-', dir='/dev/shm' if os.path.isdir('/dev/shm') else None)
DRIVER = os.environ.get('KIDSUI_SAFE_DRIVER')
if not DRIVER:
    if not shutil.which('gcc'): skip('no compiler and no KIDSUI_SAFE_DRIVER')
    DRIVER = work + '/driver'
    sh('gcc', '-std=gnu11', '-O2', *SMALL, T + '/safe_driver.c', '-o', DRIVER)
MNT, DM = work + '/mnt', f'kidsui-cut-{os.getpid()}'
os.mkdir(MNT)
loops, fails = [], []
def check(name, good):
    print('PASS' if good else 'FAIL', name, flush=True)
    good or fails.append(name)

def attach(file):
    dev = sh('losetup', '--find', '--show', file).stdout.strip()
    loops.append(dev)
    return dev
def detach(dev):
    for _ in range(20):
        if not sh('losetup', '-d', dev, ok=False).returncode: break
        time.sleep(.1)
    loops.remove(dev)
def mount(dev): sh('mount', '-t', 'vfat', '-o', 'rw,utf8,noatime', dev, MNT)
def umount(): sh('umount', MNT)
def cleanup():
    sh('umount', MNT, ok=False)
    sh('dmsetup', 'remove', '--retry', DM, ok=False)
    for dev in list(loops): sh('losetup', '-d', dev, ok=False); loops.remove(dev)
    shutil.rmtree(work, ignore_errors=True)

def content(seed, size): return (hashlib.sha256(seed.encode()).digest() * (size // 32 + 1))[:size]
def put(name, data):
    os.makedirs(os.path.dirname(f'{MNT}/{name}'), exist_ok=True)
    open(f'{MNT}/{name}', 'wb').write(data)
def read(name):
    try: return open(f'{MNT}/{name}', 'rb').read()
    except FileNotFoundError: return None
    except OSError as e: return f'unreadable: {e}'
def everything():
    "all files but the save, the temp and the reserve"
    out = {}
    for d, _, files in os.walk(MNT):
        for f in files:
            name = os.path.relpath(f'{d}/{f}', MNT)
            if name != SAVE and not name.startswith(RESERVE + '/kidsfree.') and f != 'kidssave.new': out[name] = read(name)
    return out
def data(name, value):
    open(f'{work}/{name}', 'wb').write(value)
    return f'{work}/{name}'
def driver(*args): return subprocess.run([DRIVER, *args], capture_output=True).returncode

def make_image(file, prepare, cluster):
    open(file, 'wb').truncate(IMAGE_MB << 20)
    sh('mkfs.vfat', '-F', '32', '-s', str(cluster), file)
    dev = attach(file); mount(dev)
    # free clusters of a used card hold old rubbish, not zeros: whatever points at one too early must not get away with it
    try:
        with open(MNT + '/rubbish', 'wb', buffering=0) as f:
            while f.write(b'\xee' * 65536): pass
    except OSError: pass
    os.unlink(MNT + '/rubbish'); umount(); mount(dev)
    put('Roms/GB/Puzzle Pond.gb', content('rom', 40000))
    put('Saves/GB/Rocket Rabbit.gb.sav', content('rabbit', 8192))
    put('Bios/some bios.bin', content('bios', 3000))
    os.makedirs(MNT + '/Saves/GB', exist_ok=True); os.makedirs(MNT + '/.userdata/shared', exist_ok=True)
    prepare()
    others = everything()
    umount(); detach(dev)
    return others

def record(start, action):
    "the writes made from mounting to unmounting, around action()"
    image, log = work + '/record.img', work + '/log.img'
    shutil.copy(start, image)
    open(log, 'wb').truncate(64 << 20)
    dev, logdev = attach(image), attach(log)
    sectors = sh('blockdev', '--getsz', dev).stdout.strip()
    sh('dmsetup', 'create', DM, '--table', f'0 {sectors} log-writes {dev} {logdev}')
    try:
        mount('/dev/mapper/' + DM)
        action()
        umount()
    finally:
        sh('umount', MNT, ok=False)
        sh('dmsetup', 'remove', '--retry', DM)
    detach(dev); detach(logdev)
    raw = open(log, 'rb').read()
    magic, version, count, size = struct.unpack_from('<QQQI', raw)
    assert magic == 0x6a736677736872 and version == 1, ('not a write log', magic, version)
    at, entries = size, []
    for _ in range(count):
        sector, n, flags, data_len = struct.unpack_from('<QQQQ', raw, at)
        at += size
        length = 0 if flags & (SECTOR_DISCARD | SECTOR_MARK) else n * size
        entries.append((sector * size, raw[at:at + length], flags))
        at += length
    return entries

def states(entries):
    "every card the cut could leave: (description, writes that landed)"
    writes = [(i, w) for i, w in enumerate(entries) if w[1]]
    for n in range(len(writes) + 1):
        yield f'the first {n} of {len(writes)} writes', [w for _, w in writes[:n]]
    groups, group = [], []
    for i, e in enumerate(entries):
        if e[2] & SECTOR_FLUSH and group: groups.append(group); group = [] # a flush comes before its own data
        if e[1]: group.append((i, e))
        if e[2] & SECTOR_FUA and group: groups.append(group); group = []
    if group: groups.append(group)
    done = []
    for g, group in enumerate(groups):
        if len(group) > 1:
            for k, (i, e) in enumerate(group):
                yield f'group {g}, without write {i} (sector {e[0] // 512}, {len(e[1])} bytes)', done + [w for j, w in group if j != i]
                yield f'group {g}, only write {i} (sector {e[0] // 512}, {len(e[1])} bytes)', done + [e]
        done += [w for _, w in group]

def card_state(start, writes):
    image = bytearray(start)
    for offset, value, _ in writes: image[offset:offset + len(value)] = value
    return image

def kernel_log():
    "the kernel's messages from now on. dmesg would not do: its buffer is a ring"
    fd = os.open('/dev/kmsg', os.O_RDONLY | os.O_NONBLOCK)
    os.lseek(fd, 0, os.SEEK_END)
    return fd
def kernel_errors(fd, dev):
    tag, found = f'FAT-fs ({os.path.basename(dev)})', []
    while True:
        try: line = os.read(fd, 8192).decode(errors='replace')
        except BrokenPipeError: continue # some were overwritten before they were read
        except BlockingIOError: break
        if tag in line and 'error' in line.lower(): found.append(line.split(';', 1)[-1].strip())
    os.close(fd)
    return found

def after_cut(image, allowed, others, next_steps):
    "what is wrong with this card, or ''"
    file = work + '/state.img'
    open(file, 'wb').write(image)
    dev = attach(file)
    wrong = []
    try:
        log = kernel_log()
        try: mount(dev)
        except AssertionError as e: return f'does not mount: {e}'
        got = read(SAVE)
        if got not in allowed: wrong.append('the save is ' + ('gone' if got is None else got if isinstance(got, str) else f'{len(got)} bytes, neither old nor new'))
        if everything() != others: wrong.append('another file changed')
        if not wrong or next_steps.always:
            want = next_steps()
            if want is not None and read(SAVE) != want: wrong.append('the next save is not there')
            if want is None: wrong.append('the next save failed')
            # every free cluster gets new content: anything that still points at one would change
            try:
                with open(MNT + '/filler', 'wb', buffering=0) as f:
                    while f.write(b'\xee' * 65536): pass
            except OSError: pass
            if os.path.exists(MNT + '/filler'): os.unlink(MNT + '/filler')
            if not any(l.split()[1] == MNT and 'rw' in l.split()[3].split(',') for l in open('/proc/mounts')): wrong.append('the card is read-only now')
            umount(); mount(dev) # read back from the card, not from memory
            if want is not None and read(SAVE) != want: wrong.append('the next save is gone after a remount')
            if everything() != others: wrong.append('another file changed after the next save')
            wrong += next_steps.verify()
        errors = kernel_errors(log, dev)
        if errors: wrong.append(f"the kernel reports: {errors[0]}")
    except OSError as e:
        wrong.append(f'{e}')
    finally:
        sh('umount', MNT, ok=False)
        detach(dev)
    return ', '.join(dict.fromkeys(wrong))

class Next:
    "what the handheld does after the cut"
    always = False
    def __init__(s, topup=False): s.topup = topup
    def __call__(s):
        if s.topup: driver('topup', f'{MNT}/{RESERVE}')
        new = content('next', 150000)
        return new if not driver('write', f'{MNT}/{SAVE}', data('next', new), f'{MNT}/{RESERVE}') else None
    def verify(s):
        if not s.topup: return []
        got = {n: read(f'{RESERVE}/{n}') for n in os.listdir(f'{MNT}/{RESERVE}') if n.startswith('kidsfree')}
        return [] if got == {'kidsfree.' + n: bytes(PIECE) for n in '1234'} else ['the reserve is not whole again']

def scenario(name, prepare, action, allowed, next_steps, count_only=False, cluster=8): # 4 KB clusters, the smallest on real cards
    start = work + '/start.img'
    others = make_image(start, prepare, cluster)
    entries = record(start, action)
    flushes = sum(1 for e in entries if e[2] & SECTOR_FLUSH)
    writes = sum(1 for e in entries if e[1])
    base = open(start, 'rb').read()
    seen, total, bad = {}, 0, []
    for what, landed in states(entries):
        total += 1
        image = card_state(base, landed)
        key = hashlib.sha256(image).digest()
        if key not in seen:
            seen[key] = after_cut(image, allowed, others, next_steps)
        if seen[key]: bad.append((what, seen[key]))
    print(f'{name}: {writes} writes, {flushes} flushes, {total} states ({len(seen)} different), {len(bad)} bad', flush=True)
    if count_only: return len(bad), total
    check(f'{name}: every state is good', not bad and flushes > 0)
    if bad:
        for what, why in bad[:25]: print(f'   {what}: {why}')
        print('   all writes:')
        for i, (offset, value, flags) in enumerate(entries):
            print(f'   {i}: sector {offset // 512}, {len(value)} bytes, flags {flags}')
    return len(bad), total

try:
    old, new = content('old', 200000), content('new', 180000)
    saved = lambda value: put(SAVE, value)
    write = lambda value, reserve=RESERVE: (lambda: check('  (the recorded save succeeds)', not driver('write', f'{MNT}/{SAVE}', data('new', value), f'{MNT}/{reserve}')))

    scenario('replacing a save', lambda: saved(old), write(new), [old, new], Next())
    scenario('a small save over a small one', lambda: saved(old[:8192]), write(new[:8192]), [old[:8192], new[:8192]], Next())
    scenario('the first save', lambda: None, write(new), [None, b'', new], Next())

    def crowded():
        saved(old)
        for n in range(61): put(f'Saves/GB/A game with a long name {n}.sav', b'x'); put(f'{RESERVE}/setting number {n}.txt', b'y')
    scenario('replacing a save in folders with many files', crowded, write(new), [old, new], Next())

    def nearly_full():
        saved(old)
        driver('topup', f'{MNT}/{RESERVE}')
        v = os.statvfs(MNT)
        put('filler.dat', content('filler', v.f_bavail * v.f_frsize - 20 * 1024))
    def took_one():
        write(new, RESERVE)()
        check('  (a reserve piece had to be taken)', len([n for n in os.listdir(f'{MNT}/{RESERVE}') if n.startswith('kidsfree')]) == 3)
    scenario('a nearly full card with a reserve', nearly_full, took_one, [old, new], Next())

    def top_up():
        driver('topup', f'{MNT}/{RESERVE}')
        check('  (the four pieces are made)', len([n for n in os.listdir(f'{MNT}/{RESERVE}') if n.startswith('kidsfree')]) == 4)
    scenario('making the reserve', lambda: saved(old), top_up, [old], Next(topup=True))

    # the smallest clusters, 16 entries to a folder's cluster. Names of one entry keep even this good. A limit of FAT
    # remains: a folder that needs another cluster is two writes nothing can order, whoever adds the file
    scenario('making the reserve with tiny clusters', lambda: saved(old), top_up, [old], Next(topup=True), cluster=1)

    lost, total = scenario('the old way, for comparison (emptied, then written)', lambda: saved(old),
        lambda: driver('old', f'{MNT}/{SAVE}', data('new', new)), [old, new], Next(), count_only=True)
    check(f'the simulation finds the old fault: {lost} of {total} states lose the save', lost > 0)
finally:
    cleanup()
print('FAILED: ' + ', '.join(fails) if fails else 'All passed')
sys.exit(bool(fails))
