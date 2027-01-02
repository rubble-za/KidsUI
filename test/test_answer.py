#!/usr/bin/env python3
"""Tests of what decides whether kids mode is on (src/answer.c), built for this computer with address and undefined
behaviour checks and a fault hook (KIDSUI_TEST, never in the shipped build). The cards are folders. Standard library
only. The read-only card check needs root and the right to mount, without them it is skipped.
usage: test_answer.py"""
import os, sys, re, shutil, signal, subprocess, tempfile

T = os.path.dirname(os.path.abspath(__file__))
fails = []
def check(name, good):
    print('PASS' if good else 'FAIL', name, flush=True)
    good or fails.append(name)

work = tempfile.mkdtemp(prefix='kidsui-answer-')
BIN = work + '/answer'
subprocess.run([os.environ.get('CC', 'gcc'), '-std=gnu11', '-g', '-O1', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
    '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-DKIDSUI_TEST', T + '/../src/answer.c', '-o', BIN], check=True)
sanitizer = []

SHARED = '.userdata/shared/'
G, SWITCH, VERSION, ID = SHARED + 'kidsui-answer', SHARED + 'enable-kids-mode', SHARED + 'kidsui-version', SHARED + 'kidsui-card'
HAND, OFFER = SHARED + 'kidsui-hand-over', SHARED + 'kidsui-setup-offer'
def text(word): return f'KidsUI answer 1 {word}\n'.encode()
# what is not one of the three lines
DAMAGED = dict(empty=b'', cut=text('on')[:-4], zeros=bytes(len(text('on'))), long=text('on') + b'x' * 5000,
    unknown=b'KidsUI answer 1 maybe\n', later=b'KidsUI answer 2 on\n', folder=None)

class Cards:
    def __init__(s, system=None, one=False):
        base = tempfile.mkdtemp(dir=work)
        s.card = base + '/card'
        s.system = s.card if one else system or base + '/system'
        os.makedirs(s.card, exist_ok=True)
        os.makedirs(s.system, exist_ok=True)
    def path(s, name): return f'{s.card}/{name}'
    def put(s, name, data, top=None): # None: a folder in its place
        p = f'{top or s.card}/{name}'
        os.makedirs(os.path.dirname(p), exist_ok=True)
        if os.path.isdir(p): os.rmdir(p)
        elif os.path.exists(p): os.unlink(p)
        if data is None: os.mkdir(p)
        else: open(p, 'wb').write(data)
    def get(s, name, top=None):
        p = f'{top or s.card}/{name}'
        return open(p, 'rb').read() if os.path.isfile(p) else None
    def drop(s, name, top=None):
        p = f'{top or s.card}/{name}'
        if os.path.isdir(p): os.rmdir(p)
        elif os.path.exists(p): os.unlink(p)
    def on(s): return os.path.exists(s.path(SWITCH))
    def games(s): return s.get(G)
    def copy_name(s):
        if s.get(ID) is None: s.put(ID, b'%016x\n' % (abs(hash(s.card)) % 2**63))
        return f'KidsUI setup/{s.get(ID).decode().strip()}.txt'
    def copy(s): return s.get(s.copy_name(), s.system)
    def set_copy(s, data):
        if data == 'none': s.drop(s.copy_name(), s.system)
        else: s.put(s.copy_name(), data, s.system)
    def run(s, *args, env=None):
        e = dict(os.environ, KIDSUI_CARD=s.card, KIDSUI_SYSTEM=s.system, ASAN_OPTIONS='detect_leaks=1', TZ='UTC', **(env or {}))
        p = subprocess.run([BIN, *args], env=e, capture_output=True, text=True, errors='replace', timeout=60)
        if re.search('AddressSanitizer|LeakSanitizer|runtime error:', p.stderr): sanitizer.append((args, p.stderr[-3000:]))
        s.code = p.returncode
        return p.stdout.strip()
    def start(s, env=None): return s.run('start', env=env)
    def log(s): return (s.get('.userdata/h700/logs/answer.txt') or b'').decode(errors='replace')

def used(games, copy='none', switch=False, version='0.5.0', cards=None):
    "a games card that was used before, with this answer (bytes, None: a folder, 'none': missing)"
    c = cards or Cards()
    if version is not None: c.put(VERSION, (version + '\n').encode())
    if games != 'none': c.put(G, games)
    if copy != 'none': c.set_copy(copy)
    if switch: c.put(SWITCH, b'1\n')
    return c

def holds(c, word):
    "printed word, the card and the switch say the same, and for on and off the copy too"
    return (c.games() == text(word) or c.games() is None and word == 'on') and c.on() == (word != 'off') and (word == 'ask' or c.copy() == text(word))

###############################

def table():
    O, F, A = text('on'), text('off'), text('ask')
    for games, copy, want in (
            (A, 'none', 'ask'), (A, F, 'ask'), (A, O, 'on'),
            (O, 'none', 'on'), (O, O, 'on'), (O, F, 'on'), (O, b'junk', 'on'),
            (F, F, 'off'), (F, 'none', 'off'), (F, O, 'on'),
            ('none', F, 'off'), ('none', O, 'on'), ('none', 'none', 'on'), ('none', b'junk', 'on'),
            (b'junk', F, 'off'), (b'junk', O, 'on'), (b'junk', 'none', 'on'), (b'junk', b'junk', 'on')):
        for switch in (False, True):
            c = used(games, copy, switch)
            got = c.start()
            check(f'used card: games {games!r}, copy {copy!r}, switch {switch}: {want}', got == want and c.code == 0 and holds(c, want)
                and (want != 'ask' or c.copy() == (None if copy == 'none' else copy)))

def damaged():
    for what, data in DAMAGED.items():
        a = used(data, text('on')); b = used(data, text('off'), switch=True); c = used(data)
        # a folder can not be replaced, and an off that can not be saved is on
        want = ('on', 'on', 'on') if data is None else ('on', 'off', 'on')
        check(f'a {what} answer: ' + ('it can not be saved again, on' if data is None else 'as the copy says, on without one'),
            (a.start(), b.start(), c.start()) == want and a.on() and b.on() == (data is None) and c.on())
        d = used('none', data); e = used(text('off'), data); f = used(text('on'), data)
        if data is None:
            check(f'a {what} in place of the copy: on when the card is lost, off stays off', (d.start(), e.start(), f.start()) == ('on', 'off', 'on'))
        else:
            check(f'a {what} copy: on when the card is lost, off stays off and repairs it', (d.start(), e.start(), f.start()) == ('on', 'off', 'on') and e.copy() == text('off') and f.copy() == text('on'))
    c = used('none', text('ask'))
    check('ask is never a copy, one that says it is damaged', c.start() == 'on')

def fresh():
    c = Cards()
    check('a new card, no system card file: the setup', c.start() == 'ask' and c.games() == text('ask') and c.on() and not os.path.exists(c.system + '/KidsUI setup'))
    check('with the welcome pages and the offer of saves marked', c.get(SHARED + 'kidsui-welcome') and c.get(SHARED + 'kidsui-restore-offer'))
    check('and again at the next start, before KidsUI wrote its version', c.start() == 'ask' and c.games() == text('ask'))
    c = Cards()
    for name in ('kidsui-update-url.txt', 'kidsui-welcome', 'kidsui-restore-offer', 'kidsui-card', 'kidsui-hand-over', 'kidsui-setup-offer', 'enable-kids-mode.new'):
        c.put(SHARED + name, b'0123456789abcdef\n' if name == 'kidsui-card' else b'x')
    check('what may be on a new card leaves it new', c.start() == 'ask')
    for name in ('kidsui-code.txt', 'minuisettings.txt', 'enable-kids-mode', 'kidsui-stick.txt'):
        c = Cards(); c.put(SHARED + name, b'1')
        check(f'{name} alone means the card was used: on', c.start() == 'on' and holds(c, 'on'))
    c = Cards(); os.makedirs(c.path(SHARED + '.minui'))
    check('so does a folder', c.start() == 'on')
    for what, data in list(DAMAGED.items()) + [('on', text('on'))]:
        c = Cards(); c.put('KidsUI setup/1111111111111111.txt', data, c.system); c.put('KidsUI setup/2222222222222222.txt', text('off'), c.system)
        check(f'a new card beside a copy that is {what}: locked at once', c.start() == 'on' and holds(c, 'on'))
        check(f'and it asks for an adult ({what})', c.get(HAND) and c.get(OFFER))
    c = Cards(); c.put('KidsUI setup/1111111111111111.txt', text('off'), c.system)
    check('a new card beside copies that only say off: the setup', c.start() == 'ask' and c.get(HAND) is None and c.get(OFFER) is None)
    c = Cards(); c.put('KidsUI setup', b'x', c.system)
    check('a new card and a system card folder that can not be read: on', c.start() == 'on')
    c = Cards(); shutil.rmtree(c.system)
    check('without a system card there is no copy', c.start() == 'ask' and not os.path.exists(c.system))
    c = used(text('off')); shutil.rmtree(c.system)
    check('and off stays off', c.start() == 'off' and not c.on() and not os.path.exists(c.system))

def versions():
    O, F = text('on'), text('off')
    for version in ('0.3.10', '0.4.3', '0.2.0'):
        a = used('none', version=version, switch=True); b = used('none', version=version)
        check(f'from {version} the switch is taken over, on and off', (a.start(), b.start()) == ('on', 'off') and holds(a, 'on') and holds(b, 'off'))
        c = used('none', F, version=version, switch=True); d = used('none', O, version=version)
        check(f'from {version} also against a copy', (c.start(), d.start()) == ('on', 'off'))
        e = used(F, version=version); f = used(F, version=version, switch=True); g = used(O, version=version); h = used(b'junk', version=version)
        check(f'from {version} with an answer: off only without the switch', (e.start(), f.start(), g.start(), h.start()) == ('off', 'on', 'on', 'on'))
    for version in ('0.5.0', '0.10.0', '1.0.0', 'abc', '0.4', '', '0.4.3x', '0.4.3.1', None):
        c = used('none', F, version='x' if version is None else version)
        if version is None: c.put(VERSION, None)
        check(f'version {version!r} is no old one: a lost answer follows the copy', c.start() == 'off')
        c = used('none', version='x' if version is None else version)
        if version is None: c.put(VERSION, None)
        check(f'version {version!r}, no copy: on', c.start() == 'on')
    c = used('none', version=None, switch=False); c.put(SHARED + 'kidsui-code.txt', b'1337')
    check('a card without a version is marked for the welcome pages and the offer', c.start() == 'on' and c.get(SHARED + 'kidsui-welcome') and c.get(SHARED + 'kidsui-restore-offer'))
    c = used(text('on'))
    c.start()
    check('a card with one is not', c.get(SHARED + 'kidsui-welcome') is None and c.get(SHARED + 'kidsui-restore-offer') is None)

def setting():
    c = used(text('ask'), switch=True)
    c.run('set', 'on'); check('set on', c.code == 0 and holds(c, 'on'))
    c.run('set', 'off'); check('set off', c.code == 0 and holds(c, 'off'))
    c.run('set', 'on'); check('and on again', c.code == 0 and holds(c, 'on'))
    for args in (('set',), ('set', 'ask'), ('start', 'x'), ()):
        c.run(*args)
        if c.code != 2: check(f'{args} is refused', False)
    check('nothing else is taken', holds(c, 'on'))

def two_cards():
    a = Cards(); b = Cards(system=a.system)
    a.start(); b.start(); a.run('set', 'on'); b.run('set', 'off')
    check('two games cards on one system card have a copy each', a.copy() == text('on') and b.copy() == text('off') and a.copy_name() != b.copy_name())
    a.put(VERSION, b'0.5.0\n'); b.put(VERSION, b'0.5.0\n'); a.drop(G); b.drop(G)
    check('and each gets its own back', a.start() == 'on' and b.start() == 'off')

def one_card():
    c = Cards(one=True)
    check('one card: the setup', c.start() == 'ask')
    c.put(VERSION, b'0.5.0\n'); c.run('set', 'on')
    check('the copy is on the same card', c.code == 0 and holds(c, 'on'))
    c.drop(G); check('a lost answer: on', c.start() == 'on')
    c.run('set', 'off'); c.drop(G); check('lost while off: off', c.start() == 'off')

def unwritable():
    # a folder where the new file is to be written stops every write of that file
    c = used(text('on'), text('on'), True); c.put(G + '.new', None)
    c.run('set', 'off')
    check('off fails when the games card can not be written, all stays on', c.code == 1 and holds(c, 'on'))
    c = used(text('on'), text('on'), True); c.put(c.copy_name() + '.new', None, c.system)
    c.run('set', 'off')
    check('off fails when a copy that says on can not be replaced', c.code == 1 and holds(c, 'on'))
    c = used(text('on'), 'none', True); c.put(c.copy_name() + '.new', None, c.system)
    c.run('set', 'off')
    check('off goes through when there is no copy to replace', c.code == 0 and not c.on() and c.games() == text('off') and c.copy() is None)
    c = used(text('off'), text('off')); c.put(G + '.new', None); c.put(c.copy_name() + '.new', None, c.system)
    c.run('set', 'on')
    check('on does what it can: the switch is enough', c.code == 0 and c.on())
    c = used(text('off'), text('off')); c.put(SWITCH + '.new', None)
    c.run('set', 'on')
    check('on fails only without the switch', c.code == 1 and not c.on())
    c = Cards(); c.put(G + '.new', None)
    check('a new card whose setup can not be noted is locked instead', c.start() == 'on' and c.on())
    c = Cards(); c.put(SWITCH + '.new', None)
    check('without a switch the start fails, so that launch.sh makes one', c.start() == '' and c.code == 1)
    c = used(text('off'), text('off'), True); os.unlink(c.path(SWITCH)); c.put(SWITCH + '/x', b'x')
    check('a switch that can not be removed: on', c.start() == 'on')
    if os.geteuid() == 0:
        for games, copy, want in ((text('on'), text('on'), 'on'), (text('off'), text('off'), 'off')):
            c = used(games, copy, want == 'on')
            if subprocess.run(['mount', '--bind', c.card, c.card]).returncode: return print('SKIP read-only card')
            try:
                subprocess.run(['mount', '-o', 'remount,bind,ro', c.card], check=True)
                check(f'a read-only games card that says {want} stays so', c.start() == want)
                c.run('set', 'off')
                check(f'a read-only card saying {want}: off ' + ('fails' if want == 'on' else 'is already there'), c.code == (1 if want == 'on' else 0) and c.games() == games)
            finally: subprocess.run(['umount', c.card], check=True)

def stopped():
    "the power goes at every step of switching off and on"
    for what, before in (('off', 'on'), ('on', 'off')):
        step, states = 0, []
        while step < 40:
            step += 1
            c = used(text(before), text(before), before == 'on')
            c.run('set', what, env=dict(KIDSUI_CRASH=str(step)))
            if c.code != -signal.SIGKILL: break
            files = (c.games(), c.copy())
            got = c.start()
            states.append(got)
            if got not in ('on', 'off') or got == 'off' and files != (text('off'), text('off')) or not holds(c, got):
                check(f'switching {what}, stopped at step {step}: {got} with {files}', False)
        check(f'switching {what} stopped at each of {len(states)} steps: off only once both answers say it', len(states) >= 6 and set(states) <= {'on', 'off'})
    # and with an answer that was already damaged, or a copy that was not there
    for games, copy in ((b'junk', text('on')), (text('on'), 'none'), ('none', text('on'))):
        for step in range(1, 40):
            c = used(games, copy, True)
            c.run('set', 'off', env=dict(KIDSUI_CRASH=str(step)))
            if c.code != -signal.SIGKILL: break
            files = (c.games(), c.copy())
            if c.start() == 'off' and text('off') not in files: check(f'off from {games!r} {copy!r} at step {step}', False)
    check('also from a damaged or missing answer', True)
    for step in range(1, 40):
        c = Cards()
        c.start(env=dict(KIDSUI_CRASH=str(step)))
        if c.code != -signal.SIGKILL: break
        got = c.start()
        if got != 'ask' or not c.on(): check(f'first start stopped at step {step}: {got}', False)
    check('a first start that is stopped at any step asks again', step > 4)
    for step in range(1, 60):
        c = Cards(); c.put('KidsUI setup/1111111111111111.txt', text('on'), c.system)
        c.start(env=dict(KIDSUI_CRASH=str(step)))
        if c.code != -signal.SIGKILL: break
        got = c.start()
        if got != 'on' or not c.on() or not c.get(HAND) or not c.get(OFFER): check(f'first start of a card that is locked at once, stopped at step {step}: {got}', False)
    check('one that is locked at once still asks for an adult', step > 6)

def log():
    c = used(text('on'), text('on'), True); c.start(); c.start()
    check('a start that changes nothing logs nothing', c.log() == '')
    c.put(G, b'junk'); c.start()
    check('a damaged answer is logged once', c.log().count('\n') == 1 and 'card said damaged, copy on' in c.log())
    for _ in range(300): c.put(G, b'junk'); c.start()
    check('and the log stays small', len(c.log()) < 9000)

for part in (table, damaged, fresh, versions, setting, two_cards, one_card, unwritable, stopped, log):
    part()
check('no memory or undefined behaviour report', not sanitizer)
if sanitizer: print(sanitizer[0])
shutil.rmtree(work, ignore_errors=True)
print('FAILED: ' + ', '.join(fails) if fails else 'All passed'); sys.exit(bool(fails))
