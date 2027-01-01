#!/usr/bin/env python3
"""Tests of the file transfer server (src/files.c), built for this computer with address and undefined behaviour
checks. Standard library only, under a minute. Full-card and FAT32 checks need root, without it they are skipped.
usage: test_files.py"""
import os, sys, io, json, time, shutil, signal, socket, subprocess, tempfile, threading, http.client, re, zipfile
from urllib.parse import quote

T = os.path.dirname(os.path.abspath(__file__))
fails = []
def check(name, good):
    print('PASS' if good else 'FAIL', name, flush=True)
    good or fails.append(name)

work = tempfile.mkdtemp(prefix='kidsui-files-')
BIN = work + '/files'
subprocess.run([sys.executable, T + '/../tools/embed_page.py', work], check=True)
subprocess.run([os.environ.get('CC', 'gcc'), '-std=gnu11', '-g', '-O1', '-Wall', '-Wextra', '-Werror', '-pthread', '-fsanitize=address,undefined',
    '-fno-sanitize-recover=all', '-DKIDSUI_TEST', '-I' + work, T + '/../src/files.c', '-o', BIN], check=True)
PIN = '4821'
ROOT_USER = os.geteuid() == 0

def free_port():
    s = socket.socket(); s.bind(('127.0.0.1', 0)); p = s.getsockname()[1]; s.close(); return p

class Server:
    def __init__(s, card, port=None, pin=PIN, system=None):
        s.card = card; s.lines = []; s.log = open(work + '/server.log', 'a')
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0', KIDSUI_LOCK=work + '/lock')
        if pin is not None: env['KIDSUI_PIN'] = pin
        else: env.pop('KIDSUI_PIN', None)
        s.p = subprocess.Popen([BIN, '127.0.0.1', str(port or free_port()), card, *([system, 'rg40xxv'] if system else [])], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=s.log, env=env)
        threading.Thread(target=lambda: [s.lines.append(l.decode('utf-8', 'replace').rstrip('\n')) for l in s.p.stdout], daemon=True).start()
        s.port = None
        end = time.time() + 10
        while time.time() < end and s.p.poll() is None and not s.port:
            r = [l for l in s.lines if l.startswith('ready ')]
            if r: s.port = int(r[0].split()[1])
            time.sleep(.01)
        s.cookie = None
    def said(s, pattern, sec=3):
        end = time.time() + sec
        while time.time() < end:
            if any(re.match(pattern, l) for l in s.lines): return True
            time.sleep(.02)
        return False
    def req(s, method, path, body=None, headers=None, cookie=True, csrf=True, host=None, timeout=20):
        c = http.client.HTTPConnection('127.0.0.1', s.port, timeout=timeout)
        h = {}
        if cookie and s.cookie: h['Cookie'] = s.cookie
        if csrf and method != 'GET': h['X-KidsUI'] = '1'
        if host: h['Host'] = host
        h.update(headers or {})
        try:
            c.request(method, path, body, h)
            r = c.getresponse()
            return r.status, dict(r.getheaders()), r.read()
        finally: c.close()
    def api(s, method, what, **k):
        status, _, body = s.req(method, '/api/' + what, **k)
        try: return status, json.loads(body)
        except ValueError: return status, body
    def login(s):
        status, h, _ = s.req('POST', '/api/login', PIN, cookie=False)
        assert status == 200, status
        s.cookie = h['Set-Cookie'].split(';')[0]
        return h['Set-Cookie']
    def raw(s, data, sec=10):
        c = socket.create_connection(('127.0.0.1', s.port), timeout=sec)
        try:
            c.sendall(data)
        except OSError: pass
        out = b''
        try:
            while True:
                x = c.recv(65536)
                if not x: break
                out += x
        except OSError: pass
        c.close()
        return out
    def head(s, method, target, extra=''):
        return f'{method} {target} HTTP/1.1\r\nHost: 127.0.0.1:{s.port}\r\nCookie: {s.cookie}\r\nX-KidsUI: 1\r\n{extra}\r\n'.encode()
    def stop(s):
        if s.p.poll() is None:
            s.p.stdin.close()
            try: s.p.wait(3)
            except subprocess.TimeoutExpired: s.p.kill(); s.p.wait()

def status_of(answer): return int(answer.split()[1]) if answer.startswith(b'HTTP/1.1 ') else 0
q = lambda p: quote(p, safe='')

def new_card(path=None):
    path = path or tempfile.mkdtemp(dir=work)
    for d in ('Roms/GBA', 'Bios', 'Saves', '.system', '.userdata', 'Tools'): os.makedirs(f'{path}/{d}', exist_ok=True)
    for f, data in (('MinUI.zip', b'zip'), ('.system/secret', b'system'), ('.userdata/code', b'1337'), ('Tools/t', b'tool'), ('Roms/GBA/Old Game.gba', b'old game')):
        open(f'{path}/{f}', 'wb').write(data)
    return path
def read(card, f): return open(f'{card}/{f}', 'rb').read() if os.path.isfile(f'{card}/{f}') else None
def temp_files(card): return os.listdir(card + '/.kidsui-upload') if os.path.isdir(card + '/.kidsui-upload') else []
def tree(path): # what is on the card, to see that nothing outside the three folders changed
    out = []
    for d, ds, fs in os.walk(path):
        ds[:] = [x for x in ds if not (d == path and x in ('Roms', 'Bios', 'Saves', '.kidsui-upload'))]
        for f in fs: out.append((os.path.relpath(f'{d}/{f}', path), open(f'{d}/{f}', 'rb').read()))
    return sorted(out)
def put(s, path, data, extra='', **k): return s.api('PUT', 'file?path=' + q(path) + extra, body=data, **k)

def signing_in():
    card = new_card(); s = Server(card)
    check('starts and says where it listens', s.port and s.said('idle'))
    check('without a PIN it does not start', Server(card, pin=None).p.wait(5) != 0)
    check('nor with a PIN that is not 4 digits', Server(card, pin='12a4').p.wait(5) != 0 and Server(card, pin='12345').p.wait(5) != 0)
    check('everything else needs a sign-in', all(s.api(m, w)[0] == 401 for m, w in (('GET', 'list?path='), ('GET', 'file?path=Roms%2FGBA%2FOld%20Game.gba'),
        ('PUT', 'file?path=Roms%2FGBA%2Fx'), ('POST', 'folder?path=Roms%2Fx'), ('POST', 'move?from=Roms%2FGBA&to=Roms%2Fx'), ('DELETE', 'item?path=Roms%2FGBA&all=1'))))
    check('a made-up cookie does not count', s.req('GET', '/api/list?path=', headers={'Cookie': 'kidsui=' + '0' * 32})[0] == 401)
    check('signing in needs the X-KidsUI header', s.api('POST', 'login', body=PIN, csrf=False)[0] == 403)
    for bad in ('0000', '48210', '482', ''):
        st = s.api('POST', 'login', body=bad)[0]
        if st != 401: check(f'wrong PIN {bad!r} is refused ({st})', False)
    check('4 wrong PINs are refused', not s.said('connected', .2))
    cookie = s.login()
    check('the right PIN signs in', s.api('GET', 'list?path=')[0] == 200 and s.said('connected') and s.said('active'))
    check('the cookie is HttpOnly, SameSite=Strict, Path=/', all(x in cookie for x in ('HttpOnly', 'SameSite=Strict', 'Path=/')) and len(cookie.split(';')[0].split('=')[1]) == 32)
    first = s.cookie; s.login()
    check('a second sign-in gets its own token and the first stays', s.cookie != first and s.req('GET', '/api/list?path=', headers={'Cookie': 'a=b; ' + first}, cookie=False)[0] == 200)
    for bad in ('POST folder?path=Roms%2Fx', 'PUT file?path=Roms%2FGBA%2Fx', 'DELETE item?path=Roms%2FGBA&all=1', 'POST move?from=Roms%2FGBA&to=Roms%2Fx'):
        m, w = bad.split(' ', 1)
        if s.api(m, w, csrf=False, body=b'x' if m == 'PUT' else None)[0] != 403: check('without X-KidsUI: ' + bad, False)
    check('changes need the X-KidsUI header', sorted(os.listdir(card + '/Roms')) == ['GBA'] and os.listdir(card + '/Roms/GBA') == ['Old Game.gba'])
    for h in ('evil.example', 'evil.example:%d' % s.port, 'localhost', '127.0.0.1:1', '127.0.0.1.evil.example'):
        if s.req('GET', '/', host=h)[0] != 403 or s.api('GET', 'list?path=', host=h)[0] != 403: check('wrong Host ' + h, False)
    check('a Host other than the address is refused', status_of(s.raw(b'GET / HTTP/1.1\r\n\r\n')) == 403)
    check('the address is accepted with and without the port', s.req('GET', '/', host='127.0.0.1')[0] == 200 and s.req('GET', '/', host=f'127.0.0.1:{s.port}')[0] == 200)
    got = [s.api('POST', 'login', body='1111') for _ in range(1)]  # the 5th wrong try
    st, body = got[0]
    check('the 5th wrong PIN locks sign-in', st == 429 and 25 <= body.get('wait', 0) <= 30)
    st, body = s.api('POST', 'login', body=PIN)
    check('then even the right PIN waits', st == 429 and body.get('error') == 'locked')
    check('who is signed in stays signed in', s.api('GET', 'list?path=')[0] == 200)
    s.stop()

def headers_and_page():
    s = Server(new_card()); s.login()
    want = {'Content-Security-Policy': "default-src 'none'; script-src 'self'; style-src 'self'; connect-src 'self'; img-src 'self' data:; form-action 'none'; frame-ancestors 'none'; base-uri 'none'",
            'X-Content-Type-Options': 'nosniff', 'Cache-Control': 'no-store', 'Referrer-Policy': 'no-referrer', 'Connection': 'close'}
    answers = [s.req('GET', '/', cookie=False), s.req('GET', '/app.js', cookie=False), s.req('GET', '/app.css', cookie=False), s.req('GET', '/api/list?path=', cookie=False),
               s.req('GET', '/api/list?path='), s.req('GET', '/api/file?path=' + q('Roms/GBA/Old Game.gba')), s.req('GET', '/nothing'), s.req('GET', '/', host='evil')]
    check('security headers on every answer', all(all(h.get(k) == v for k, v in want.items()) for _, h, _ in answers))
    page = b''.join(a[2] for a in answers[:3]).decode()
    check('the page needs no sign-in', all(a[0] == 200 for a in answers[:3]) and 'app.js' in page)
    check('the page has no external addresses', not re.search(r'https?:|[\'"(=]//\w|@import|url\(', page))
    check('the page puts names in as text only', not re.search(r'innerHTML|outerHTML|insertAdjacentHTML|document\.write|\beval\(', page) and ' style=' not in page)
    check('the page holds nothing about the card', 'Old Game' not in page)
    s.stop()

def paths():
    card = new_card(); outside = tempfile.mkdtemp(dir=work)
    open(outside + '/precious', 'w').write('keep me')
    before = tree(card)
    s = Server(card); s.login()
    bad = ['..', '.', 'Roms/..', 'Roms/../.system', 'Roms/GBA/../../MinUI.zip', '/etc', '/Roms', '//Roms', 'Roms/', 'Roms//GBA',
        'Roms\\..\\..', 'Roms/GBA\\..', '.system', '.system/secret', '.userdata/code', 'MinUI.zip', 'Tools', 'Tools/t', 'roms', 'ROMS/GBA', 'bios', 'Roms/.hidden',
        'Roms/GBA/.kidsui-upload', '.kidsui-upload', 'Roms/a:b', 'Roms/a*b', 'Roms/a?b', 'Roms/a"b', 'Roms/a<b', 'Roms/a>b', 'Roms/a|b', 'Roms/a\\b', 'Roms/end.', 'Roms/end ', 'Roms/a\nb', 'Roms/a\x7fb', 'Roms/a\tb',
        'Roms/\udcff', 'Roms/' + 'x' * 256, 'Roms' + '/d' * 16]
    encoded = [quote(p, safe='', errors='surrogateescape') for p in bad]
    encoded += ['Roms%2F%c0%ae%c0%ae', 'Roms%2F%ed%a0%80', 'Roms%2F%zz', 'Roms%2F%2', '%2e%2e%2f%2e%2e', 'Roms/../..', 'Roms%2F%2E%2E%2FMinUI.zip', 'Roms&path=Bios',
        '%2e%2e', 'Roms%2F%2e%2e%2F%2e%2e', 'Roms%2f..%2f..', 'Roms/%2e%2e', 'Roms%2F%00', 'Roms%2Fa%00b', 'Roms%00']
    wrong = []
    for e in encoded:
        for m, w in (('GET', 'list?path=' + e), ('GET', 'file?path=' + e), ('PUT', 'file?parents=1&overwrite=1&path=' + e), ('POST', 'folder?path=' + e), ('DELETE', 'item?all=1&path=' + e),
                     ('POST', 'move?from=' + e + '&to=Roms%2Fmoved'), ('POST', 'move?from=Roms%2FGBA%2FOld%20Game.gba&to=' + e)):
            st = int(status_of(s.raw(s.head(m, '/api/' + w, 'Content-Length: 1\r\n' if m == 'PUT' else '') + (b'x' if m == 'PUT' else b''))))
            if st < 400 or st >= 500: wrong.append((m, w, st))
    check(f'{len(encoded)} bad paths are refused for every request' + (f' {wrong[:5]}' if wrong else ''), not wrong)
    check('nothing outside the three folders changed', tree(card) == before and os.listdir(card + '/Roms') == ['GBA'] and read(card, 'Roms/GBA/Old Game.gba') == b'old game')
    st = put(s, 'Bios/%2e%2e/%2e%2e', b'literal', '&parents=1')[0]
    check('double encoding is decoded only once: it is just a name', st == 200 and read(card, 'Bios/%2e%2e/%2e%2e') == b'literal' and tree(card) == before)
    check('the longest and deepest allowed names work', s.api('POST', 'folder?path=' + q('Roms/' + 'é' * 127))[0] == 200 and put(s, 'Bios/' + 'd/' * 14 + 'f', b'x', '&parents=1')[0] == 200)
    for n in ('Roms', 'Bios', 'Saves'):
        r = [s.api('DELETE', f'item?path={n}&all=1')[0], s.api('POST', f'move?from={n}&to=Roms%2Fx')[0], s.api('POST', f'move?from=Roms%2FGBA&to={n}')[0], put(s, n, b'x', '&overwrite=1')[0], s.api('POST', 'folder?path=' + n)[0]]
        if not all(x == 403 for x in r): check(f'{n} itself can be changed {r}', False)
    check('the three folders themselves stay', all(os.path.isdir(f'{card}/{n}') for n in ('Roms', 'Bios', 'Saves')))

    # links, devices
    os.symlink(outside, card + '/Roms/GBA/out'); os.symlink(outside + '/precious', card + '/Roms/GBA/link'); os.mkfifo(card + '/Roms/GBA/pipe')
    st, l = s.api('GET', 'list?path=Roms%2FGBA')
    check('links and pipes are not listed', [e['name'] for e in l['entries']] == ['Old Game.gba'])
    refused = lambda *a: all(400 <= x < 500 for x in a)
    check('a link cannot be read or listed through', refused(s.api('GET', 'file?path=Roms%2FGBA%2Flink')[0], s.api('GET', 'file?path=Roms%2FGBA%2Fout%2Fprecious')[0], s.api('GET', 'list?path=Roms%2FGBA%2Fout')[0], s.api('GET', 'file?path=Roms%2FGBA%2Fpipe')[0]))
    check('nothing can be written through or over a link', refused(put(s, 'Roms/GBA/link', b'new', '&overwrite=1')[0], put(s, 'Roms/GBA/out/new', b'new', '&parents=1')[0], s.api('POST', 'folder?path=Roms%2FGBA%2Fout%2Fd')[0], put(s, 'Roms/GBA/pipe', b'x', '&overwrite=1')[0]))
    check('nor moved or deleted', refused(s.api('DELETE', 'item?path=Roms%2FGBA%2Flink')[0], s.api('DELETE', 'item?path=Roms%2FGBA%2Fout&all=1')[0], s.api('DELETE', 'item?path=Roms%2FGBA%2Fout%2Fprecious')[0],
        s.api('POST', 'move?from=Roms%2FGBA%2Flink&to=Bios%2Fl')[0], s.api('POST', 'move?from=Roms%2FGBA%2Fout%2Fprecious&to=Bios%2Fp')[0], s.api('POST', 'move?from=Roms%2FGBA%2FOld%20Game.gba&to=Roms%2FGBA%2Fout%2Fp')[0],
        s.api('POST', 'move?from=Roms%2FGBA%2FOld%20Game.gba&to=Roms%2FGBA%2Flink')[0]))
    st = s.api('DELETE', 'item?path=Roms%2FGBA&all=1')[0]
    check('deleting a folder removes links in it without following them', st == 200 and not os.path.exists(card + '/Roms/GBA') and read(outside, 'precious') == b'keep me' and os.listdir(outside) == ['precious'])
    s.stop()
    # a link where the temporary folder belongs
    shutil.rmtree(card + '/.kidsui-upload', ignore_errors=True); os.symlink(outside, card + '/.kidsui-upload')
    s = Server(card); s.login()
    check('a link in place of the temporary folder is removed, not followed', put(s, 'Bios/a', b'a')[0] == 200 and not os.path.islink(card + '/.kidsui-upload') and os.listdir(outside) == ['precious'])
    s.stop()

def transfers():
    card = new_card(); s = Server(card); s.login()
    big = os.urandom(20 * 1024 * 1024)
    for name, data in (('empty', b''), ('one', b'x'), ('big.bin', big)):
        st, _ = put(s, 'Roms/GBA/' + name, data)
        st2, h, got = s.req('GET', '/api/file?path=' + q('Roms/GBA/' + name))
        check(f'{len(data)} bytes up and down again, identical', st == 200 and st2 == 200 and read(card, 'Roms/GBA/' + name) == data and got == data and h['Content-Length'] == str(len(data)))
    check('the screen hears about it', s.said(r'up \d+ 20971520 big\.bin') and s.said(r'done big\.bin') and s.said(r'down \d+ 20971520 big\.bin'))
    check('no temporary file stays', temp_files(card) == [])
    name = "Pokémon – \u00fc 'x' (1) 100%+&=#;.gba"
    st, _ = put(s, 'Roms/GBA/' + name, b'u')
    st2, h, got = s.req('GET', '/api/file?path=' + q('Roms/GBA/' + name))
    check('unicode and odd names, offered under their name', st == 200 and got == b'u' and h['Content-Disposition'].endswith("filename*=UTF-8''" + quote(name, safe="!#$&+-.^_`|~")) and h['Content-Type'] == 'application/octet-stream')
    st, l = s.api('GET', 'list?path=Roms%2FGBA')
    open(card + '/Roms/GBA/quo"te\\', 'w').close()
    check('names are escaped in the list', st == 200 and name in [e['name'] for e in l['entries']] and l['free'] > 0 and l['total'] >= l['free'] and next(e for e in l['entries'] if e['name'] == 'one')['size'] == 1)
    open(card + '/Roms/GBA/.hidden', 'w').close()
    check('hidden files and names the card could not hold are not listed', not {'.hidden', 'quo"te\\'} & {e['name'] for e in s.api('GET', 'list?path=Roms%2FGBA')[1]['entries']})
    st, l = s.api('GET', 'list?path=')
    check('the top is the three folders', [e['name'] for e in l['entries']] == ['Roms', 'Bios', 'Saves'] and all(e['dir'] for e in l['entries']))

    st, r = put(s, 'Roms/GBA/one', b'new')
    check('an existing file is not replaced unasked', st == 409 and r['error'] == 'exists' and read(card, 'Roms/GBA/one') == b'x')
    check('overwrite=1 replaces it', put(s, 'Roms/GBA/one', b'new', '&overwrite=1')[0] == 200 and read(card, 'Roms/GBA/one') == b'new')
    os.mkdir(card + '/Roms/GBA/folder')
    check('a folder is never replaced by a file', put(s, 'Roms/GBA/folder', b'x', '&overwrite=1')[1].get('error') == 'is_folder')
    st, r = put(s, 'Roms/loose.gba', b'x')
    check('a file directly in Roms is refused', st == 400 and r['error'] == 'roms_root' and not os.path.exists(card + '/Roms/loose.gba'))
    st = s.api('POST', 'move?from=Roms%2FGBA%2Fone&to=Roms%2Fone')[1]
    check('and cannot be moved there', st.get('error') == 'roms_root' and read(card, 'Roms/GBA/one') == b'new')
    check('a missing folder is only made with parents=1', put(s, 'Roms/SFC/a/b.sfc', b'x')[0] == 404 and not os.path.exists(card + '/Roms/SFC') and put(s, 'Roms/SFC/a/b.sfc', b'x', '&parents=1')[0] == 200 and read(card, 'Roms/SFC/a/b.sfc') == b'x')
    check('a file in place of a folder', put(s, 'Roms/GBA/one/x', b'x', '&parents=1')[1].get('error') == 'not_a_folder')
    check('more than FAT32 holds is refused', status_of(s.raw(s.head('PUT', '/api/file?path=Bios%2Fhuge', 'Content-Length: 4294967296\r\n'))) == 413 and status_of(s.raw(s.head('PUT', '/api/file?path=Bios%2Fhuge', 'Content-Length: 99999999999999999999999\r\n'))) == 413)
    check('a length is required', status_of(s.raw(s.head('PUT', '/api/file?path=Bios%2Fx'))) == 411)
    for n, extra in (('two lengths', 'Content-Length: 1\r\nContent-Length: 1\r\n'), ('two different lengths', 'Content-Length: 1\r\nContent-Length: 5\r\n'), ('chunked', 'Transfer-Encoding: chunked\r\n'),
                     ('length and chunked', 'Content-Length: 1\r\nTransfer-Encoding: identity\r\n'), ('a signed length', 'Content-Length: +1\r\n'), ('a negative length', 'Content-Length: -1\r\n'),
                     ('a hex length', 'Content-Length: 0x1\r\n'), ('an empty length', 'Content-Length: \r\n'), ('a space before the colon', 'Content-Length : 1\r\n'), ('a folded line', 'X-A: b\r\n Content-Length: 1\r\n')):
        check('refuses ' + n, status_of(s.raw(s.head('PUT', '/api/file?path=Bios%2Fx', extra) + b'1\r\nx\r\n0\r\n\r\n')) == 400 and not os.path.exists(card + '/Bios/x'))
    check('a header over 8 KB is refused', status_of(s.raw(s.head('GET', '/', 'X-Big: ' + 'a' * 9000 + '\r\n'))) == 431)
    check('rubbish is refused', status_of(s.raw(b'hello\r\n\r\n')) == 400 and status_of(s.raw(b'GET /\0 HTTP/1.1\r\n\r\n')) == 400)

    # more bytes than announced: only the announced ones are kept. Fewer: nothing is kept
    a = s.raw(s.head('PUT', '/api/file?path=Bios%2Fshort', 'Content-Length: 3\r\n') + b'abcdefgh')
    check('a length that is too small keeps that much', status_of(a) == 200 and read(card, 'Bios/short') == b'abc')
    c = socket.create_connection(('127.0.0.1', s.port))
    c.sendall(s.head('PUT', '/api/file?path=Roms%2FGBA%2Fone&overwrite=1', 'Content-Length: 1000000\r\n') + b'y' * 300000)
    check('a running upload is in the temporary folder only', s.said(r'up \d+ 1000000 one') and len(temp_files(card)) == 1 and read(card, 'Roms/GBA/one') == b'new')
    s.lines.clear(); c.close()
    check('a broken-off upload leaves the old file and no temporary one', s.said('error Copying stopped') and read(card, 'Roms/GBA/one') == b'new' and temp_files(card) == [])
    a = s.raw(s.head('PUT', '/api/file?path=Bios%2Fbig-refused', 'Content-Length: 1\r\nExpect: 100-continue\r\n') + b'z')
    check('Expect: 100-continue is answered', a.startswith(b'HTTP/1.1 100 Continue') and read(card, 'Bios/big-refused') == b'z')
    a = s.raw(s.head('PUT', '/api/file?path=Roms%2FGBA%2Fone', 'Content-Length: 5000000\r\n') + b'z' * 5000000)
    check('a refusal reaches someone who is still sending', status_of(a) == 409)

    # one that appears while uploading is not replaced
    c = socket.create_connection(('127.0.0.1', s.port), timeout=10)
    c.sendall(s.head('PUT', '/api/file?path=Bios%2Frace', 'Content-Length: 4\r\n') + b'ab'); time.sleep(.3)
    open(card + '/Bios/race', 'w').write('mine'); c.sendall(b'cd')
    check('a file that appears during the upload is kept', status_of(c.recv(4096)) == 409 and read(card, 'Bios/race') == b'mine' and temp_files(card) == []); c.close()

    # slow ones do not hold up others, the 9th is told to wait
    slow = []
    for i in range(7):
        c = socket.create_connection(('127.0.0.1', s.port)); c.sendall(b'GET / HTTP/1.1\r\n'); slow.append(c)
    time.sleep(.3); t = time.time()
    check('slow connections do not block others', s.api('GET', 'list?path=')[0] == 200 and time.time() - t < 2)
    c = socket.create_connection(('127.0.0.1', s.port)); c.sendall(b'GET / HTTP/1.1\r\n'); slow.append(c); time.sleep(.3)
    st, h, body = s.req('GET', '/api/list?path=')
    check('the 9th connection gets 503', st == 503 and h.get('Retry-After'))
    for c in slow: c.close()
    time.sleep(.5)
    check('and works again afterwards', s.api('GET', 'list?path=')[0] == 200)
    s.stop()

def folders():
    card = new_card(); s = Server(card); s.login()
    mv = lambda a, b: s.api('POST', f'move?from={q(a)}&to={q(b)}')
    check('a new folder', s.api('POST', 'folder?path=Roms%2FNES')[0] == 200 and os.path.isdir(card + '/Roms/NES'))
    check('not twice, and not without its parent', s.api('POST', 'folder?path=Roms%2FNES')[0] == 409 and s.api('POST', 'folder?path=Roms%2Fa%2Fb')[0] == 404)
    check('rename', mv('Roms/GBA/Old Game.gba', 'Roms/GBA/New Game.gba')[0] == 200 and read(card, 'Roms/GBA/New Game.gba') == b'old game')
    check('move to another folder', mv('Roms/GBA/New Game.gba', 'Saves/New Game.gba')[0] == 200 and read(card, 'Saves/New Game.gba') == b'old game')
    put(s, 'Bios/taken', b't')
    check('never onto something that is there', mv('Saves/New Game.gba', 'Bios/taken')[0] == 409 and read(card, 'Bios/taken') == b't' and mv('Roms/NES', 'Roms/GBA')[0] == 409)
    check('a missing one', mv('Bios/nothing', 'Bios/x')[0] == 404 and s.api('DELETE', 'item?path=Bios%2Fnothing')[0] == 404)
    os.makedirs(card + '/Roms/NES/sub/deep')
    check('a folder is not moved into itself', all(mv('Roms/NES', d)[1].get('error') == 'into_itself' for d in ('Roms/NES/x', 'Roms/NES/sub/x', 'Roms/NES/sub/deep/x')) and os.path.isdir(card + '/Roms/NES/sub/deep'))
    check('a change of upper and lower case only', mv('Roms/NES', 'Roms/nes')[0] == 200 and 'nes' in os.listdir(card + '/Roms') and mv('Roms/nes', 'Roms/nes')[0] == 200)
    os.mkdir(card + '/Roms/nes/.media'); open(card + '/Roms/nes/.media/a.png', 'w').close(); open(card + '/Roms/nes/sub/r', 'w').close()
    st, r = s.api('DELETE', 'item?path=Roms%2Fnes')
    check('a folder with content is not deleted unasked, hidden files counted', st == 409 and r == {'error': 'not_empty', 'count': 2} and os.path.exists(card + '/Roms/nes/sub/r'))
    check('all=1 deletes it', s.api('DELETE', 'item?path=Roms%2Fnes&all=1')[0] == 200 and not os.path.exists(card + '/Roms/nes'))
    s.api('POST', 'folder?path=Bios%2Fempty')
    check('an empty folder and a file', s.api('DELETE', 'item?path=Bios%2Fempty')[0] == 200 and s.api('DELETE', 'item?path=Bios%2Ftaken')[0] == 200 and os.listdir(card + '/Bios') == [])
    s.stop()

def ending():
    card = new_card(); s = Server(card); s.login()
    c = socket.create_connection(('127.0.0.1', s.port))
    c.sendall(s.head('PUT', '/api/file?path=Bios%2Fx', 'Content-Length: 1000000\r\n') + b'y' * 500000); s.said('up')
    t = time.time(); s.p.stdin.close()
    try: code = s.p.wait(3)
    except subprocess.TimeoutExpired: code = None
    check('closing stdin ends it within a second, also while copying', code == 0 and time.time() - t < 1.5)
    check('and nothing of the upload stays', not os.path.exists(card + '/.kidsui-upload') and not os.path.exists(card + '/Bios/x'))
    c.close()
    os.makedirs(card + '/.kidsui-upload/dir'); open(card + '/.kidsui-upload/left', 'w').close(); open(card + '/.kidsui-upload/dir/f', 'w').close()
    s = Server(card)
    check('left-overs are cleared at the start', temp_files(card) == [])
    s.p.send_signal(signal.SIGTERM)
    check('SIGTERM ends it and clears up', s.p.wait(3) == 0 and not os.path.exists(card + '/.kidsui-upload'))

    # the parent killed: a pipe that stays open elsewhere, so only the parent's death can end it
    r, w = os.pipe()
    code = 'import os,subprocess,sys,time\np=subprocess.Popen(sys.argv[1:4]+[sys.argv[4]],stdin=%d,stdout=subprocess.DEVNULL,pass_fds=(%d,))\nprint(p.pid,flush=True)\ntime.sleep(30)' % (r, r)
    parent = subprocess.Popen([sys.executable, '-c', code, BIN, '127.0.0.1', str(free_port()), card], stdout=subprocess.PIPE, pass_fds=(r,), env=dict(os.environ, KIDSUI_PIN=PIN))
    pid = int(parent.stdout.readline()); time.sleep(.5)
    def alive():
        try: return open(f'/proc/{pid}/stat').read().rsplit(')', 1)[1].split()[0] != 'Z'
        except OSError: return False
    was = alive(); parent.kill(); parent.wait(); time.sleep(.5)
    check('killing what started it ends it', was and not alive())
    os.close(r); os.close(w)

    taken = socket.socket(); taken.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); taken.bind(('127.0.0.1', 0)); taken.listen(); port = taken.getsockname()[1]
    s = Server(card, port=port)
    check('a port that is taken: 8080 instead', s.port == 8080 and s.req('GET', '/', host='127.0.0.1:8080')[0] == 200)
    other = Server(card, port=port)
    check('both taken: it says so and ends', other.p.wait(5) != 0 and other.said('error The network port is taken'))
    s.stop(); taken.close()

def saved_games():
    card, system = new_card(), tempfile.mkdtemp(dir=work)
    def save(name, data, when=1790000000):
        p = f'{card}/Saves/{name}'; os.makedirs(os.path.dirname(p), exist_ok=True); open(p, 'wb').write(data); os.utime(p, (when, when))
    s = Server(card, system=system); s.login()
    zips = lambda: sorted(os.path.relpath(f'{d}/{f}', system) for d, _, fs in os.walk(system) for f in fs)
    check('the list names the model, for the file name the page suggests', s.api('GET', 'list?path=')[1].get('model') == 'rg40xxv')
    check('with no saves there is nothing to back up', s.api('GET', 'backup?name=x')[1].get('error') == 'no_saves' and temp_files(card) == [])
    save('GB/Pond.gb.sav', b'pond one'); save('GBA/Star.gba.sav', b'star one'); save('GB/Third.gb.sav', b'third')
    check('backup and restore need a sign-in and the header', all(s.api(m, w, cookie=False)[0] == 401 for m, w in (('GET', 'backup?name=x'), ('PUT', 'restore'), ('POST', 'restore?id=x'), ('DELETE', 'restore?id=x')))
        and all(s.api(m, w, csrf=False)[0] == 403 for m, w in (('PUT', 'restore'), ('POST', 'restore?id=x'), ('DELETE', 'restore?id=x'))))
    check('only the right method', s.api('PUT', 'backup')[0] == 405 and s.api('GET', 'restore?id=x')[0] == 405)
    st, h, body = s.req('GET', '/api/backup?name=' + q('KidsUI saves RG40XXV 2027-01-01'))
    z = zipfile.ZipFile(io.BytesIO(body)) if st == 200 else None
    check('all saves come as one zip under that name', z is not None and z.testzip() is None and 'KidsUI%20saves%20RG40XXV%202027-01-01.zip' in h.get('Content-Disposition', '')
        and sorted(z.namelist()) == ['KidsUI backup.txt', 'Saves/GB/Pond.gb.sav', 'Saves/GB/Third.gb.sav', 'Saves/GBA/Star.gba.sav'] and b'why computer\n' in z.read('KidsUI backup.txt'))
    check('it leaves nothing on the card and nothing on the system card', temp_files(card) == [] and zips() == [])
    check('a name with a path is refused', all(s.api('GET', 'backup?name=' + q(n))[0] == 400 for n in ('../x', 'a/b', '.x', 'a\\b')))
    save('GB/Pond.gb.sav', b'pond two', 1795000000); save('GBA/Star.gba.sav', b'star old', 1780000000); os.remove(card + '/Saves/GB/Third.gb.sav')
    st, info = s.api('PUT', 'restore', body=body)
    files = {f['name']: f for f in info.get('files', [])}
    check('sent back: what it holds, file by file', st == 200 and info['count'] == 3 and info['same'] == 0 and re.fullmatch(r'\d{4}-\d\d-\d\d \d\d:\d\d', info['date'])
        and {n: f['state'] for n, f in files.items()} == {'GB/Pond.gb.sav': 'newer', 'GB/Third.gb.sav': 'new', 'GBA/Star.gba.sav': 'older'})
    check('looking changes nothing', read(card, 'Saves/GB/Pond.gb.sav') == b'pond two' and read(card, 'Saves/GB/Third.gb.sav') is None and zips() == [] and len(temp_files(card)) == 1)
    st, again = s.api('PUT', 'restore', body=body)
    check('one waits at a time, the second replaces the first', st == 200 and len(temp_files(card)) == 1 and s.api('POST', 'restore?id=' + info['id'], body=b'0')[1].get('error') == 'gone')
    check('a wrong choice is refused', all(s.api('POST', 'restore?id=' + again['id'], body=b)[0] == 400 for b in (b'x', b'1,', b'-1', b'999999', b'1;2')) and read(card, 'Saves/GB/Third.gb.sav') is None)
    pick = ','.join(str(files[n]['n']) for n in ('GB/Third.gb.sav', 'GBA/Star.gba.sav')).encode()
    st, done = s.api('POST', 'restore?id=' + again['id'], body=pick)
    check('only the chosen ones come back', st == 200 and done == {'restored': 2, 'kept': True} and read(card, 'Saves/GB/Third.gb.sav') == b'third'
        and read(card, 'Saves/GBA/Star.gba.sav') == b'star one' and read(card, 'Saves/GB/Pond.gb.sav') == b'pond two')
    check('after a copy of what was there went to the system card', len(zips()) == 1 and zips()[0].endswith('-before-restore.zip') and zipfile.ZipFile(f'{system}/{zips()[0]}').read('Saves/GBA/Star.gba.sav') == b'star old')
    check('and the waiting file is gone', temp_files(card) == [] and s.api('POST', 'restore?id=' + again['id'], body=b'0')[0] == 404)
    st, info = s.api('PUT', 'restore', body=body)
    check('dropping it', st == 200 and s.api('DELETE', 'restore?id=' + info['id'])[0] == 200 and temp_files(card) == [])
    damaged = bytearray(body); damaged[-1] ^= 1
    for label, data, want in (('not a zip', b'hello', 'damaged'), ('another zip', make_zip(), 'bad'), ('changed', bytes(damaged), 'damaged'), ('cut off', body[:-9], 'damaged')):
        st, answer = s.api('PUT', 'restore', body=data)
        check(f'{label}: refused', st == 409 and answer.get('error') in (want, 'bad', 'damaged') and temp_files(card) == [])
    check('too big is refused before it is sent', status_of(s.raw(s.head('PUT', '/api/restore', 'Content-Length: 2000000000\r\n'))) == 413)
    c = socket.create_connection(('127.0.0.1', s.port)); c.sendall(s.head('PUT', '/api/restore', f'Content-Length: {len(body)}\r\n') + body[:50]); c.shutdown(socket.SHUT_WR); a = c.recv(4096); c.close()
    time.sleep(.3)
    check('a broken off upload leaves nothing', temp_files(card) == [])
    ident = read(card, '.userdata/shared/kidsui-card').decode().strip()
    st, info = s.api('PUT', 'restore', body=body)
    shutil.rmtree(f'{system}/KidsUI backup/{ident}'); open(f'{system}/KidsUI backup/{ident}', 'w').write('in the way')
    before = tree_of(card + '/Saves')
    st, answer = s.api('POST', 'restore?id=' + info['id'], body=str(info['files'][0]['n']).encode())
    check('the copy of what is there fails: nothing is restored', st == 409 and answer.get('error') == 'safety' and tree_of(card + '/Saves') == before)
    s.stop()
    check('closing leaves nothing waiting', not os.path.exists(card + '/.kidsui-upload'))

def make_zip():
    out = io.BytesIO()
    with zipfile.ZipFile(out, 'w') as z: z.writestr('Saves/GB/x.sav', 'x')
    return out.getvalue()
def tree_of(path): return sorted((os.path.relpath(f'{d}/{f}', path), open(f'{d}/{f}', 'rb').read()) for d, _, fs in os.walk(path) for f in fs)

def with_mount(name, how, run):
    at = tempfile.mkdtemp(dir=work)
    if not ROOT_USER or subprocess.run(how.format(at=at, img=work + '/' + name + '.img'), shell=True, capture_output=True).returncode:
        print('SKIP', name, '(needs root and the right to mount)', flush=True); return
    try: run(at)
    finally: subprocess.run(['umount', '-l', at])

def full_card(at):
    card = new_card(at); s = Server(card); s.login()
    st, r = put(s, 'Bios/too-much', b'x' * (10 * 1024 * 1024))
    check('a full card: refused before it starts, 50 MB stay free', st == 507 and r['error'] == 'no_space' and not os.path.exists(card + '/Bios/too-much') and temp_files(card) == [])
    check('what fits still goes', put(s, 'Bios/fits', b'x' * (1024 * 1024))[0] == 200)
    c = socket.create_connection(('127.0.0.1', s.port), timeout=10)
    c.sendall(s.head('PUT', '/api/file?path=Bios%2Ffills', 'Content-Length: 5000000\r\n') + b'y' * 1000000); time.sleep(.3)
    with open(card + '/filler', 'wb') as f:
        try:
            while True: f.write(b'\0' * 65536); f.flush()
        except OSError: pass
    try: c.sendall(b'y' * 4000000)
    except OSError: pass
    a = c.recv(4096); c.close(); os.unlink(card + '/filler')
    check('a card that fills up meanwhile: 507 and nothing left', status_of(a) == 507 and temp_files(card) == [] and not os.path.exists(card + '/Bios/fills'))
    s.stop()

def fat32(at): # the card's own file system
    card = new_card(at); s = Server(card); s.login()
    mv = lambda a, b: s.api('POST', f'move?from={q(a)}&to={q(b)}')
    check('FAT32: upload, replace, and names that differ in case are one', put(s, 'Roms/GBA/Game.gba', b'1')[0] == 200 and put(s, 'Roms/GBA/game.gba', b'2')[1].get('error') == 'exists' and put(s, 'Roms/GBA/game.gba', b'3', '&overwrite=1')[0] == 200 and read(card, 'Roms/GBA/Game.gba') == b'3')
    check('FAT32: rename of case only, a file', mv('Roms/GBA/Game.gba', 'Roms/GBA/GAME.gba')[0] == 200 and 'GAME.gba' in os.listdir(card + '/Roms/GBA') and read(card, 'Roms/GBA/GAME.gba') == b'3')
    check('FAT32: rename of case only, a folder', mv('Roms/GBA', 'Roms/Gba')[0] == 200 and 'Gba' in os.listdir(card + '/Roms') and read(card, 'Roms/Gba/GAME.gba') == b'3' and not [n for n in os.listdir(card + '/Roms') if n.startswith('.')])
    check('FAT32: not into itself under another case', mv('Roms/Gba', 'Roms/gBA/x')[1].get('error') == 'into_itself')
    check('FAT32: a long unicode name', put(s, 'Roms/Gba/' + 'é' * 120 + '.gba', b'x')[0] == 200 and 'é' * 120 + '.gba' in [e['name'] for e in s.api('GET', 'list?path=Roms%2FGba')[1]['entries']])
    check('FAT32: delete a folder with content', s.api('DELETE', 'item?path=Roms%2FGba&all=1')[0] == 200 and not os.path.exists(card + '/Roms/Gba'))
    s.stop()

try:
    for part in (signing_in, headers_and_page, paths, transfers, folders, saved_games, ending):
        print('--', part.__name__, flush=True)
        part()
    with_mount('full card', 'mount -t tmpfs -o size=56m tmpfs {at}', full_card)
    with_mount('FAT32', 'truncate -s 64M "{img}" && mkfs.vfat -F 32 "{img}" && mount -t vfat -o loop,utf8 "{img}" {at}', fat32)
    log = open(work + '/server.log', errors='replace').read()
    check('the memory and undefined behaviour checks found nothing', not re.search('AddressSanitizer|runtime error|Sanitizer:', log))
    if fails: print(log[-4000:])
finally:
    shutil.rmtree(work, ignore_errors=True)
print('FAILED: ' + ', '.join(fails) if fails else 'All passed'); sys.exit(bool(fails))
