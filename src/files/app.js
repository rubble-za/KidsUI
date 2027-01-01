'use strict';
// KidsUI File transfer page. Names from the card only ever go in as text.
const $ = id => document.getElementById(id);
const ROOTS = { Roms: 'Games', Bios: 'BIOS files', Saves: 'Saved games' }; // in the order Home shows them
let path = [], entries = [], free = 0, gone = false, selected = new Set(), started = false, model = '';
// tag, name, extensions. The folder of a console is "Name (TAG)"
const CONSOLES = [['GB', 'Game Boy', 'gb'], ['GBC', 'Game Boy Color', 'gbc'], ['GBA', 'Game Boy Advance', 'gba'],
	['FC', 'Nintendo Entertainment System', 'nes fds unf'], ['SFC', 'Super Nintendo Entertainment System', 'sfc smc'],
	['MD', 'Sega Genesis', 'md gen smd'], ['PS', 'Sony PlayStation', 'cue chd pbp m3u']
].map(([tag, name, ext]) => ({ tag, name, full: name + ' (' + tag + ')', ext: ext.split(' ') }));
// the console a folder below Games is for: the tag in its last brackets, or the whole name
function consoleOf(name) {
	const m = /\(([^()]*)\)[^()]*$/.exec(name);
	return CONSOLES.find(c => c.tag === (m ? m[1] : name));
}
const inGames = p => p.length === 1 && p[0] === 'Roms';
const order = top => (a, b) => top ? Object.keys(ROOTS).indexOf(a.name) - Object.keys(ROOTS).indexOf(b.name) :
	b.dir - a.dir || a.name.localeCompare(b.name, undefined, { numeric: true, sensitivity: 'base' });

function el(tag, text, cls) {
	const e = document.createElement(tag);
	if (text !== undefined) e.textContent = text;
	if (cls) e.className = cls;
	return e;
}
function icon(name) {
	return $('i-' + name).content.firstElementChild.cloneNode(true);
}
function button(text, run, cls) {
	const b = el('button', text, cls);
	b.type = 'button';
	b.addEventListener('click', run);
	return b;
}
// a button that is only a picture: the label is read out and shows as a tooltip
function iconButton(name, label, run, cls) {
	const b = button(undefined, run, 'icon' + (cls ? ' ' + cls : ''));
	b.append(icon(name));
	b.setAttribute('aria-label', label);
	b.title = label;
	return b;
}
for (const e of document.querySelectorAll('[data-icon]')) e.prepend(icon(e.dataset.icon));
function size(n) {
	const u = ['B', 'KB', 'MB', 'GB'];
	let i = 0;
	while (n >= 1000 && i < 3) { n /= 1000; i++; }
	return (i ? n.toFixed(n < 10 ? 1 : 0) : n) + ' ' + u[i];
}
const enc = encodeURIComponent;
const lower = s => s.toLowerCase(); // the card does not tell upper and lower case apart

const MESSAGES = {
	bad_path: 'This name can\'t be used. Leave out \\ / : * ? " < > | and don\'t start with a dot or end with a dot or space.',
	not_found: 'That is not there any more.',
	exists: 'There is already something with this name.',
	is_folder: 'There is a folder with this name.',
	not_a_folder: 'There is a file where a folder is needed.',
	roms_root: 'Put games inside the folder of their console, or the handheld will not show them.',
	too_big: 'The file is too big for the card (4 GB is the most).',
	no_space: 'Not enough space on the card.',
	protected: 'This folder can\'t be changed.',
	forbidden: 'The handheld does not allow that.',
	into_itself: 'A folder can\'t be moved into itself.',
	not_empty: 'This folder is not empty.',
	busy: 'The handheld is busy. Try again in a moment.',
	io_error: 'The card could not be read or written.',
	incomplete: 'The file did not arrive completely.',
	length_required: 'The browser did not say how big the file is.',
	wrong_host: 'Use the address shown on the handheld.',
	unauthorized: 'Sign in again.',
	wrong_pin: 'That PIN is not right.',
	no_saves: 'There are no saved games yet.',
	bad: 'This is not a KidsUI backup, or it was changed.',
	damaged: 'This backup is cut off or damaged.',
	newer: 'This backup was made by a newer KidsUI. Update KidsUI first.',
	safety: 'The saves on the handheld could not be copied first, so nothing was changed.',
	nocard: 'There is no system card in the handheld, so nothing was changed.',
	space: 'The system card is too full, so nothing was changed.',
	room: 'Not enough space on the games card, so nothing was changed.',
	card: 'The system card could not be written.',
	games: 'The games card could not be written.',
	read: 'The saved games could not be read.',
	toobig: 'There are too many saved games.',
	restore: 'Some saved games could not be put back.',
	unfinished: 'An earlier restore could not be finished. Switch the handheld off and on.',
	gone: 'Choose the backup file again.',
	closed: 'The transfer was closed on the handheld.'
};
const explain = e => MESSAGES[e.error] || 'Something went wrong (' + (e.error || e.status) + ').';

function closed() {
	gone = true;
	$('closed').hidden = false;
}
async function api(method, url, body) {
	for (let turn = 0; ; turn++) {
		let r, data = {};
		try {
			r = await fetch('/api/' + url, { method, body, headers: method === 'GET' ? {} : { 'X-KidsUI': '1' } });
			data = await r.json();
		} catch (e) {
			closed();
			throw { error: 'closed' };
		}
		$('closed').hidden = true;
		gone = false;
		if (r.ok) return data;
		if (r.status === 503 && turn < 5) { await new Promise(ok => setTimeout(ok, 1000)); continue; }
		data.status = r.status;
		if (r.status === 401 && url !== 'login') signedOut();
		throw data;
	}
}

// signing in
function signedOut() {
	for (const d of document.querySelectorAll('dialog')) if (d.open) d.close();
	$('app').hidden = $('tools').hidden = true;
	$('crumbs').textContent = '';
	$('signin').hidden = false;
	$('pin').focus();
}
async function signIn(pin) {
	$('signerr').textContent = '';
	try {
		await api('POST', 'login', pin);
	} catch (e) {
		signedOut();
		$('signerr').textContent = e.error === 'locked' ? 'Too many wrong tries. Wait ' + e.wait + ' seconds.' : explain(e);
		return;
	}
	$('signin').hidden = true;
	$('pin').value = '';
	start();
}
// Games the first time, afterwards where you were
const start = () => open(started ? path : ['Roms']);
$('signin').addEventListener('submit', e => { e.preventDefault(); signIn($('pin').value); });

// the list
async function open(to) {
	let data;
	try {
		data = await api('GET', 'list?path=' + enc(to.join('/')));
	} catch (e) {
		if (e.status === 404 && to.length) return open(to.slice(0, -1));
		if (e.status !== 401 && e.error !== 'closed') { $('app').hidden = false; $('message').textContent = explain(e); }
		return;
	}
	if (to.join('/') !== path.join('/')) { selected.clear(); $('message').textContent = ''; }
	path = to;
	started = true;
	free = data.free;
	model = data.model;
	entries = data.entries.sort(order(!to.length));
	$('app').hidden = false;
	draw();
}
const reload = () => open(path);

const plural = (n, word) => n + ' ' + word + (n === 1 ? '' : 's');
const pretty = (name, i) => i ? name : ROOTS[name] || name;
const where = () => path.length ? path.map(pretty).join(' / ') : 'Home';
const kind = e => e.dir ? 'Folder' : e.name.lastIndexOf('.') > 0 ? e.name.slice(e.name.lastIndexOf('.') + 1).toUpperCase() + ' file' : 'File';

function draw() {
	const crumbs = $('crumbs'), top = !path.length;
	crumbs.textContent = '';
	crumbs.append(iconButton('home', 'Home', () => open([])));
	path.forEach((name, i) => {
		const b = button(pretty(name, i), () => open(path.slice(0, i + 1)));
		b.title = b.textContent; // shortened on a wide screen
		crumbs.append(el('span', '/', 'dim'), b);
	});
	$('tools').hidden = false;
	$('upload').disabled = $('newdir').disabled = top;
	$('newdir').lastChild.textContent = inGames(path) ? 'Add console' : 'New folder';
	$('hint').textContent = inGames(path) ? 'Upload here and every game goes to its own console, or open a console first.' :
		path[0] === 'Saves' ? 'Careful: these are saved games. Changing or deleting them loses progress.' : '';
	$('hint').className = path[0] === 'Saves' ? 'warn' : 'dim';
	const folders = entries.filter(e => e.dir).length, files = entries.length - folders;
	$('summary').textContent = plural(folders, 'folder') + ', ' + plural(files, 'file') + ', ' + size(entries.reduce((n, e) => n + e.size, 0)) + ' \u00b7 ' + size(free) + ' free';
	const list = $('list');
	list.textContent = '';
	for (const name of selected) if (!entries.some(e => e.name === name)) selected.delete(name);
	for (const e of entries) {
		const row = el('tr', undefined, e.dir ? 'folder' : ''), full = [...path, e.name];
		const check = el('td', undefined, 'check'), name = el('td', undefined, 'name'), acts = el('td', undefined, 'acts');
		if (!top) {
			const label = el('label'), box = el('input');
			box.type = 'checkbox';
			box.checked = selected.has(e.name);
			box.setAttribute('aria-label', 'Select ' + e.name);
			box.addEventListener('change', () => { box.checked ? selected.add(e.name) : selected.delete(e.name); picked(); });
			label.append(box);
			check.append(label);
		}
		const shown = top ? (ROOTS[e.name] || e.name) + ' (' + e.name + ')' : e.name;
		const item = e.dir ? button(undefined, () => open(full), 'item') : el('span', undefined, 'item');
		item.append(icon(e.dir ? 'folder' : 'file'), el('span', shown));
		name.append(item);
		if (top && e.name === 'Saves') name.append(el('span', 'Careful: progress lives here', 'warn'));
		if (!top) {
			if (!e.dir) {
				const a = el('a', undefined, 'button icon');
				a.href = '/api/file?path=' + enc(full.join('/'));
				a.download = e.name;
				a.title = 'Download';
				a.setAttribute('aria-label', 'Download ' + e.name);
				a.append(icon('download'));
				a.addEventListener('click', async ev => {
					if (toldChrome || !/Chrome\//.test(navigator.userAgent) || CHROME_TAKES.test(e.name)) return;
					ev.preventDefault();
					toldChrome = true;
					if (await ask('Download ' + e.name, b => b.append(el('p', 'Chrome blocks files like this one from a page without a secure connection. If it does, open the list of downloads in Chrome and choose "Download insecure file" next to it.')),
						[['Cancel', false], ['Download', true, 'main']])) a.click();
				});
				acts.append(a);
			}
			if (!isConsole(e)) acts.append(iconButton('move', 'Move ' + e.name, () => move([e])), iconButton('rename', 'Rename ' + e.name, () => rename(e)));
			acts.append(iconButton('trash', 'Delete ' + e.name, () => remove([e]), 'danger'));
		}
		row.append(check, name, el('td', kind(e), 'type'), el('td', e.dir ? '\u2013' : size(e.size), 'size'), acts);
		list.append(row);
	}
	$('empty').hidden = !!entries.length;
	$('all').hidden = top || !entries.length;
	picked();
}
// renaming or moving the folder of a console would hide its games
const CHROME_TAKES = /\.(txt|css|json|csv|tsv|jpe?g|png|gif|tiff?|ico|webp|avif|aac|midi|ogg|wav|webm|mp[34]|m4a|flac|mpeg|mov|wmv)$/i; // on plain http
let toldChrome = false;
const isConsole = e => e.dir && inGames(path) && !!consoleOf(e.name);
function picked() {
	$('movesel').hidden = !selected.size || chosen().some(isConsole);
	$('delsel').disabled = !selected.size;
	$('all').checked = selected.size > 0 && selected.size === entries.length;
	$('all').indeterminate = selected.size > 0 && selected.size < entries.length;
}
$('all').addEventListener('change', () => {
	selected = new Set($('all').checked ? entries.map(e => e.name) : []);
	draw();
});
const chosen = () => entries.filter(e => selected.has(e.name));
$('delsel').addEventListener('click', () => remove(chosen()));
$('movesel').addEventListener('click', () => move(chosen()));

// dialogs, one at a time. Resolves with the value of the button, null for Escape
let dialogs = Promise.resolve();
function ask(title, fill, buttons) {
	const next = dialogs.then(() => new Promise(resolve => {
		const d = $('dialog'), body = $('dbody'), row = $('dbuttons');
		$('dtitle').textContent = title;
		body.textContent = '';
		row.textContent = '';
		let done = false;
		const end = value => {
			if (done) return;
			done = true;
			d.removeEventListener('close', escaped);
			if (d.open) d.close();
			resolve(value);
		};
		// the close of the dialog before this one can arrive late, when this one is already open
		const escaped = () => { if (!d.open) end(null); };
		if (fill) fill(body, end);
		for (const [text, value, cls] of buttons) row.append(button(text, () => end(typeof value === 'function' ? value() : value), cls));
		d.showModal();
		d.addEventListener('close', escaped);
	}));
	dialogs = next;
	return next;
}
const say = (title, text) => ask(title, b => b.append(el('p', text)), [['OK', true, 'main']]);
function askName(title, value, yes) {
	let input;
	return ask(title, (body, end) => {
		input = el('input');
		input.type = 'text';
		input.value = value;
		input.setAttribute('aria-label', 'Name');
		setTimeout(() => input.focus());
		input.addEventListener('keydown', e => { if (e.key === 'Enter') { e.preventDefault(); end(input.value); } });
		body.append(input);
		setTimeout(() => input.select());
	}, [['Cancel', null], [yes, () => input.value, 'main']]);
}
const goodName = n => n && n !== '.' && n !== '..' && !n.includes('/');

async function makeFolder(title, name) {
	try { await api('POST', 'folder?path=' + enc([...path, name].join('/'))); }
	catch (e) { await say(title, explain(e)); }
	reload();
}
$('newdir').addEventListener('click', async () => {
	if (inGames(path)) return addConsole();
	const name = await askName('New folder', '', 'Create');
	if (name === null) return;
	if (!goodName(name)) return say('New folder', MESSAGES.bad_path);
	makeFolder('New folder', name);
});
// in Games only the folder of a console works
async function addConsole() {
	const missing = CONSOLES.filter(c => !entries.some(e => e.dir && consoleOf(e.name) === c));
	if (!missing.length) return say('Add console', 'All consoles are there already.');
	const c = await ask('Add a console', null, [...missing.map(c => [c.name, c]), ['Cancel', null]]);
	if (c) makeFolder('Add a console', c.full);
}
async function rename(entry) {
	const name = await askName('Rename ' + entry.name, entry.name, 'Rename');
	if (name === null || name === entry.name) return;
	if (!goodName(name)) return say('Rename', MESSAGES.bad_path);
	try { await api('POST', 'move?from=' + enc([...path, entry.name].join('/')) + '&to=' + enc([...path, name].join('/'))); }
	catch (e) { await say('Rename', explain(e)); }
	reload();
}
async function remove(list) {
	const what = list.length === 1 ? list[0].name : list.length + ' items';
	const caution = path[0] === 'Saves' ? ' These are saved games: the progress in them is lost.' : '';
	const goes = body => {
		const names = el('ul');
		for (const e of list) names.append(el('li', e.name + (e.dir ? ' (folder)' : '')));
		body.append(names, el('p', 'This can\'t be undone.' + caution));
	};
	if (!await ask('Delete ' + what + '?', goes, [['Cancel', false], ['Delete', true, 'red']])) return;
	const at = path.join('/');
	for (const entry of list) {
		const url = 'item?path=' + enc(at + '/' + entry.name);
		try {
			await api('DELETE', url);
		} catch (e) {
			if (e.error !== 'not_empty') { await say(entry.name, explain(e)); if (gone) break; continue; }
			const files = e.count + (e.count === 1 ? ' file' : ' files');
			if (!await ask(entry.name + ' is not empty', b => b.append(el('p', 'Delete the folder with everything in it? ' + files + ' inside. This can\'t be undone.' + caution)),
				[['Cancel', false], ['Delete everything', true, 'red']])) continue;
			try { await api('DELETE', url + '&all=1'); }
			catch (e2) { await say(entry.name, explain(e2)); }
		}
	}
	selected.clear();
	reload();
}
async function move(list) {
	const from = path.slice();
	const moving = list.map(e => [...from, e.name].join('/'));
	let at = from.slice();
	const place = el('p'), folders = el('ul');
	let here;
	async function show() {
		place.textContent = at.length ? 'To: ' + at.map(pretty).join(' / ') : 'Choose where to move to';
		folders.textContent = '';
		let data;
		try { data = await api('GET', 'list?path=' + enc(at.join('/'))); }
		catch (e) { folders.append(el('li', explain(e), 'warn')); return; }
		if (at.length) {
			const li = el('li');
			li.append(button('Back up', () => { at.pop(); show(); }));
			folders.append(li);
		}
		for (const e of data.entries.filter(e => e.dir).sort(order(!at.length))) {
			if (moving.includes([...at, e.name].join('/'))) continue;
			const li = el('li');
			const folder = button(undefined, () => { at.push(e.name); show(); });
			folder.append(icon('folder'), el('span', at.length ? e.name : ROOTS[e.name] || e.name));
			li.append(folder);
			folders.append(li);
		}
		if (here) here.disabled = !at.length;
	}
	const answer = ask(list.length === 1 ? 'Move ' + list[0].name : 'Move ' + list.length + ' items', body => {
		body.append(place, folders);
		show();
		setTimeout(() => { here = $('dbuttons').lastChild; here.disabled = !at.length; });
	}, [['Cancel', false], ['Move here', true, 'main']]);
	if (!await answer || !at.length || at.join('/') === from.join('/')) return;
	for (const e of list) {
		try { await api('POST', 'move?from=' + enc([...from, e.name].join('/')) + '&to=' + enc([...at, e.name].join('/'))); }
		catch (err) { await say(e.name, explain(err)); if (gone) break; }
	}
	selected.clear();
	reload();
}

// uploads, one after the other
const queue = [];
let running = null, known = new Map(), answerAll = null;

const junk = name => name.startsWith('.') || ['thumbs.db', 'desktop.ini'].includes(lower(name));

// what is in a folder, asked once per batch: lower case name -> entry
async function inside(folder) {
	if (!known.has(folder)) {
		let map = new Map();
		try {
			const data = await api('GET', 'list?path=' + enc(folder));
			for (const e of data.entries) map.set(lower(e.name), e);
		} catch (e) {
			if (e.status !== 404) throw e;
		}
		known.set(folder, map);
	}
	return known.get(folder);
}
const conflict = name => ask('Already there', b => b.append(el('p', name + ' is already on the handheld.')),
	[['Replace', 'replace', 'main'], ['Skip', 'skip'], ['Replace all', 'replaceall'], ['Skip all', 'skipall']]);

// files: [{file, rel}] where rel is the name, or folders and name, below the open folder
let adding = Promise.resolve();
function add(files) {
	const base = path.slice();
	adding = adding.then(() => addNow(base, files)).catch(e => say('Upload', explain(e)));
}
// which console a file is for, by its ending. Parts of a disc go with its cue sheet in the same folder
function guess(f, discs) {
	const ext = lower(f.rel.slice(f.rel.lastIndexOf('.') + 1)), dir = f.rel.slice(0, f.rel.lastIndexOf('/') + 1);
	if (['bin', 'img', 'sub'].includes(ext) && discs.has(dir)) return CONSOLES.find(c => c.tag === 'PS');
	return CONSOLES.find(c => c.ext.includes(ext));
}
// uploading in Games itself: every game not already in a console folder goes to the folder of its console.
// Sets to (the place below Games), shown (the name in the list) and skip
async function sortGames(files) {
	const discs = new Set(files.filter(f => /\.(cue|m3u|ccd)$/i.test(f.rel)).map(f => f.rel.slice(0, f.rel.lastIndexOf('/') + 1)));
	const loose = files.filter(f => !f.rel.includes('/') || !consoleOf(f.rel.split('/')[0]));
	for (const f of loose) f.console = guess(f, discs);
	const unknown = loose.filter(f => !f.console);
	if (unknown.length) {
		const c = await ask('Which console are these for?', body => {
			const names = el('ul');
			for (const f of unknown.slice(0, 8)) names.append(el('li', f.rel));
			if (unknown.length > 8) names.append(el('li', 'and ' + (unknown.length - 8) + ' more', 'dim'));
			body.append(names);
		}, [...CONSOLES.map(c => [c.name, c]), ['Skip these', null]]);
		for (const f of unknown) { f.console = c; f.skip = !c; }
	}
	const there = [...(await inside('Roms')).values()].filter(e => e.dir);
	for (const f of loose) {
		const c = f.console;
		if (!c) continue;
		const own = there.filter(e => consoleOf(e.name) === c);
		const folder = own.find(e => lower(e.name) === lower(c.full)) || own[0];
		f.to = (folder ? folder.name : c.full) + '/' + f.rel;
		f.shown = c.name + ' / ' + f.rel;
	}
}
async function addNow(base, files) {
	if (!base.length) return say('Upload', 'Open Games, BIOS files or Saved games first.');
	files = files.map(f => ({ file: f.file, rel: f.rel }));
	if (inGames(base)) files = files.filter(f => !f.rel.split('/').some(junk));
	if (!files.length) return;
	known = new Map();
	answerAll = null;
	if (inGames(base)) await sortGames(files);
	let room = free - 50e6;
	tidy();
	for (const u of queue) if (busy(u)) room -= u.file.size;
	for (const f of files) {
		const full = [...base, ...(f.to || f.rel).split('/')];
		const name = full.pop(), folder = full.join('/');
		const item = { file: f.file, name: f.shown || f.rel, path: folder + '/' + name, state: 'waiting', sent: 0, overwrite: false, note: '' };
		const there = f.skip ? null : (await inside(folder)).get(lower(name));
		if (f.skip) { item.state = 'skipped'; item.note = 'Skipped'; }
		else if (there && there.dir) fault(item, 'is_folder');
		else if (there) {
			let a = answerAll || await conflict(item.name);
			if (a === 'replaceall') a = answerAll = 'replace';
			if (a === 'skipall') a = answerAll = 'skip';
			if (a === 'replace') item.overwrite = true;
			else { item.state = 'skipped'; item.note = 'Skipped, already there'; }
		}
		if (item.state === 'waiting') {
			if (f.file.size > 0xffffffff) fault(item, 'too_big');
			else if (f.file.size > room) fault(item, 'no_space');
			else room -= f.file.size;
		}
		addRow(item);
		queue.push(item);
		update(item);
		if (item.state === 'failed') banner();
		pump();
	}
}
function fault(item, code) {
	item.state = 'failed';
	item.code = code;
	item.note = MESSAGES[code];
}
// trying these again can't help
const retryable = u => !['bad_path', 'too_big', 'is_folder', 'roms_root'].includes(u.code);
function addRow(item) {
	item.row = el('li');
	item.status = el('span', '', 'dim');
	item.bar = el('progress');
	item.bar.max = 1;
	item.bar.setAttribute('aria-label', item.name);
	item.cancel = button('Cancel', () => cancel(item));
	item.row.append(el('span', item.name, 'what'), item.status, item.cancel, item.bar);
	$('items').append(item.row);
}
function update(item) {
	const s = item.state;
	item.bar.value = s === 'done' ? 1 : item.file.size ? item.sent / item.file.size : 0;
	item.bar.hidden = s !== 'running';
	item.cancel.hidden = s !== 'running' && s !== 'waiting';
	item.status.textContent = s === 'running' ? size(item.sent) + ' of ' + size(item.file.size) + (item.speed ? ', ' + size(item.speed) + '/s' : '') :
		s === 'done' ? 'Done' : s === 'waiting' ? 'Waiting' : s === 'cancelled' ? 'Cancelled' : item.note;
	item.status.className = s === 'failed' ? 'warn' : 'dim';
	totals();
}
const busy = u => u.state === 'waiting' || u.state === 'running';
function totals() {
	const counted = queue.filter(u => busy(u) || u.state === 'done');
	const bytes = counted.reduce((n, u) => n + u.file.size, 0), sent = counted.reduce((n, u) => n + (u.state === 'done' ? u.file.size : u.sent), 0);
	const done = queue.filter(u => u.state === 'done').length, failed = queue.filter(u => u.state === 'failed').length;
	const left = queue.some(busy);
	const speed = running && running.speed ? ', ' + size(running.speed) + '/s' : '';
	const text = (left ? 'Uploading ' + Math.min(done + 1, counted.length) : 'Uploaded ' + done) + ' of ' + counted.length + (bytes && left ? ' (' + Math.floor(sent / bytes * 100) + '%' + speed + ')' : '') + (failed ? ', ' + failed + ' failed' : '');
	$('total').textContent = $('minitext').textContent = text;
	$('totalbar').value = $('minibar').value = bytes ? sent / bytes : left ? 0 : 1;
	$('cancelall').hidden = $('keep').hidden = !left;
	$('queue').hidden = !queue.length;
	mini();
}
const mini = () => { $('mini').hidden = !queue.some(busy) || $('uploads').open; };
// what failed stays at the top of the page until it is retried or dismissed
function banner() {
	const failed = queue.filter(u => u.state === 'failed' && !u.dismissed);
	$('failed').hidden = !failed.length;
	$('failedtitle').textContent = plural(failed.length, 'upload') + ' failed';
	const list = $('failedlist');
	list.textContent = '';
	for (const u of failed) {
		const li = el('li');
		li.append(el('span', u.name + ': ' + u.note));
		if (retryable(u)) li.append(button('Retry', () => retry([u])));
		list.append(li);
	}
	$('retryall').hidden = !failed.some(retryable);
}
function retry(items) {
	known = new Map();
	for (const u of items) { u.state = 'waiting'; u.sent = 0; u.speed = 0; u.dismissed = false; update(u); }
	banner();
	pump();
}
$('retryall').addEventListener('click', () => retry(queue.filter(u => u.state === 'failed' && !u.dismissed && retryable(u))));
$('dismiss').addEventListener('click', () => { for (const u of queue) if (u.state === 'failed') u.dismissed = true; banner(); });
function cancel(item) {
	if (item.state === 'running') { item.state = 'cancelled'; item.xhr.abort(); }
	else if (item.state === 'waiting') item.state = 'cancelled';
	update(item);
}
$('cancelall').addEventListener('click', () => { for (const u of queue.slice().reverse()) cancel(u); });
// a new lot starts with a clean list. Failures stay, the banner shows them
function tidy() {
	if (queue.some(busy)) return;
	for (let i = queue.length - 1; i >= 0; i--) if (queue[i].state !== 'failed' || queue[i].dismissed) queue.splice(i, 1)[0].row.remove();
}

// the upload dialog
$('upload').addEventListener('click', () => {
	tidy();
	$('uptitle').textContent = 'Upload to ' + where();
	$('uphint').textContent = inGames(path) ? 'Every game goes to the folder of its console.' : '';
	totals();
	$('uploads').showModal();
	mini();
});
$('show').addEventListener('click', () => { $('uploads').showModal(); mini(); });
$('upclose').addEventListener('click', () => $('uploads').close());
$('uploads').addEventListener('close', mini);

function send(item) {
	return new Promise(resolve => {
		const xhr = item.xhr = new XMLHttpRequest();
		const started = Date.now();
		item.speed = 0;
		xhr.open('PUT', '/api/file?path=' + enc(item.path) + '&parents=1' + (item.overwrite ? '&overwrite=1' : ''));
		xhr.setRequestHeader('X-KidsUI', '1');
		xhr.upload.onprogress = e => {
			item.sent = e.loaded;
			item.speed = e.loaded / Math.max(1, Date.now() - started) * 1000;
			update(item);
		};
		xhr.onload = () => {
			let data = {};
			try { data = JSON.parse(xhr.responseText); } catch (e) {}
			data.status = xhr.status;
			resolve(data);
		};
		xhr.onerror = xhr.onabort = () => resolve({ status: 0 });
		xhr.send(item.file);
	});
}
async function pump() {
	if (running) return;
	const item = running = queue.find(u => u.state === 'waiting');
	if (!item) return;
	item.state = 'running';
	item.sent = 0;
	update(item);
	const r = await send(item);
	if (item.state === 'running') {
		if (r.status === 200) item.state = 'done';
		else if (r.status === 503) { item.state = 'waiting'; await new Promise(ok => setTimeout(ok, 1000)); }
		else if (r.status === 409 && r.error === 'exists') {
			let a = answerAll || await conflict(item.name);
			if (a === 'replaceall') a = answerAll = 'replace';
			if (a === 'skipall') a = answerAll = 'skip';
			item.overwrite = a === 'replace';
			item.state = a === 'replace' ? 'waiting' : 'skipped';
			item.note = 'Skipped, already there';
		}
		else {
			item.state = 'failed';
			item.code = r.error;
			item.note = r.status ? explain(r) : 'The upload broke off.';
			// no answer at all: is the handheld still there?
			if (r.status === 401) signedOut();
			if (!r.status) try { await api('GET', 'list?path='); } catch (e) { item.note = explain(e); }
			if (gone || r.status === 401) for (const u of queue) if (u.state === 'waiting') { u.state = 'failed'; u.code = item.code; u.note = item.note; update(u); }
		}
	}
	running = null;
	update(item);
	banner();
	if (!queue.some(u => u.state === 'waiting') && !gone && !$('app').hidden) reload();
	pump();
}
addEventListener('beforeunload', e => {
	if (queue.some(u => u.state === 'waiting' || u.state === 'running')) { e.preventDefault(); e.returnValue = ''; }
});

// choosing and dropping
$('upfiles').addEventListener('click', () => $('pickfiles').click());
$('updir').addEventListener('click', () => $('pickdir').click());
if (!('webkitdirectory' in $('pickdir'))) $('updir').remove();
$('pickfiles').addEventListener('change', e => {
	add([...e.target.files].map(f => ({ file: f, rel: f.name })));
	e.target.value = '';
});
$('pickdir').addEventListener('change', e => {
	add([...e.target.files].map(f => ({ file: f, rel: f.webkitRelativePath || f.name })).filter(f => !f.rel.split('/').some(junk)));
	e.target.value = '';
});
async function walk(entry, prefix, out, top) {
	if (!top && junk(entry.name)) return;
	if (entry.isFile) {
		const file = await new Promise((ok, no) => entry.file(ok, no));
		out.push({ file, rel: prefix + entry.name });
		return;
	}
	const reader = entry.createReader();
	for (;;) { // a folder comes in portions
		const some = await new Promise((ok, no) => reader.readEntries(ok, no));
		if (!some.length) return;
		for (const e of some) await walk(e, prefix + entry.name + '/', out, false);
	}
}
const hasFiles = e => [...e.dataTransfer.types].includes('Files');
addEventListener('dragover', e => { if (hasFiles(e)) { e.preventDefault(); document.body.classList.add('over'); } });
addEventListener('dragleave', e => { if (!e.relatedTarget) document.body.classList.remove('over'); });
addEventListener('drop', async e => {
	document.body.classList.remove('over');
	if (!hasFiles(e)) return;
	e.preventDefault();
	if ($('app').hidden || $('dialog').open) return;
	const items = [...e.dataTransfer.items].map(i => i.webkitGetAsEntry && i.webkitGetAsEntry()).filter(Boolean);
	const plain = [...e.dataTransfer.files].map(f => ({ file: f, rel: f.name }));
	if (!items.length) return add(plain);
	const out = [];
	try { for (const entry of items) await walk(entry, '', out, true); }
	catch (err) { return say('Upload', 'Some of this could not be read.'); }
	add(out);
});

// text backup, tested by test/test_page.mjs
// Chrome blocks a zip from a page on plain http, and lets a .txt through. So the zip the handheld makes is kept as
// real text: what is in it, then the same bytes as base64. The handheld only ever sees the zip, and checks all of it
const TEXT = 'KidsUI saves as text ', BEGIN = '-----BEGIN KIDSUI SAVES-----', END = '-----END KIDSUI SAVES-----';
const TEXT_MAX = 200e6; // more than a browser likes to hold as one text: stays a zip
async function zipToText(zip) {
	const h = new DataView(await zip.slice(0, 30).arrayBuffer()), at = 30 + h.getUint16(26, true);
	const lines = (await zip.slice(at, at + h.getUint32(22, true)).text()).split('\n');
	const value = word => (lines.find(l => l.startsWith(word + ' ')) || '').slice(word.length + 1);
	const names = lines.slice(lines.findIndex(l => l.startsWith('saves ')) + 1, lines.lastIndexOf('end')).map(l => l.split(' ').slice(3).join(' '));
	const out = [TEXT + '1\n\nA backup of saved games. To put them back: File transfer on the handheld, More, Restore saves.\n' +
		'Please change nothing in this file, or it can\'t be used any more.\n\nMade: ' + value('made').split(' ').slice(1).join(' ') + '\nHandheld: ' + value('model') +
		'\nFiles:\n' + names.map(n => '  ' + n + '\n').join('') + '\n' + BEGIN + '\n'];
	const step = 57 * 9000; // 57 bytes make a line of 76 characters
	for (let from = 0; from < zip.size; from += step) {
		const bytes = new Uint8Array(await zip.slice(from, from + step).arrayBuffer());
		let text = '';
		for (let i = 0; i < bytes.length; i += 57) text += btoa(String.fromCharCode(...bytes.subarray(i, i + 57))) + '\n';
		out.push(text);
	}
	out.push(END + '\n');
	return new Blob(out, { type: 'text/plain' });
}
// the zip in a text backup, or the file itself when it is not one. Fails with the word of a message
async function textToZip(file) {
	const first = await file.slice(0, 40).text();
	if (!first.startsWith(TEXT)) return file;
	if (!/^1\r?\n/.test(first.slice(TEXT.length))) throw { error: 'newer' };
	try {
		const text = await file.text(), from = text.indexOf('\n' + BEGIN), to = text.indexOf('\n' + END, from);
		if (from < 0 || to < 0) throw 0;
		const body = text.slice(from + 1 + BEGIN.length, to).replace(/\s+/g, ''), out = [];
		if (!body || body.length % 4) throw 0;
		for (let i = 0; i < body.length; i += 262144) {
			const part = atob(body.slice(i, i + 262144)), bytes = new Uint8Array(part.length);
			for (let j = 0; j < part.length; j++) bytes[j] = part.charCodeAt(j);
			out.push(bytes);
		}
		return new Blob(out);
	} catch (e) { throw { error: 'damaged' }; }
}
// end of the text backup

// saved games: all of them as one file to keep, and back from such a file
$('more').addEventListener('click', async () => {
	const what = await ask('Saved games', b => b.append(el('p', 'Keep a copy of all saved games here, or put them back from one.')),
		[['Back up saves', 'backup', 'main'], ['Restore saves', () => { $('pickbackup').click(); return null; }], ['Cancel', null]]);
	if (what === 'backup') backUp();
});
const two = n => String(n).padStart(2, '0');
async function backUp() {
	const title = 'Back up saves', d = new Date();
	const suggested = ['KidsUI saves', model === 'unknown' ? '' : model.toUpperCase(), d.getFullYear() + '-' + two(d.getMonth() + 1) + '-' + two(d.getDate())];
	let name = await askName(title, suggested.filter(Boolean).join(' '), 'Download');
	if (name === null) return;
	name = name.replace(/\.(txt|zip)$/i, '');
	let r, data;
	try {
		r = await fetch('/api/backup?name=' + enc(name));
		data = r.ok ? await r.blob() : await r.json();
	} catch (e) { closed(); return; }
	if (r.status === 401) return signedOut();
	if (!r.ok) return say(title, explain(data));
	const asText = data.size <= TEXT_MAX;
	if (asText) data = await zipToText(data);
	const a = el('a');
	a.href = URL.createObjectURL(data);
	a.download = name + (asText ? '.txt' : '.zip');
	document.body.append(a);
	a.click();
	a.remove();
	setTimeout(() => URL.revokeObjectURL(a.href), 60000);
}
$('pickbackup').addEventListener('change', e => {
	const file = e.target.files[0];
	e.target.value = '';
	if (file) restoreFrom(file);
});
async function restoreFrom(file) {
	const title = 'Restore saves', xhr = new XMLHttpRequest();
	let answer = null, zip;
	try { zip = await textToZip(file); } catch (e) { return say(title, explain(e)); }
	const stopped = await ask(title, (body, end) => {
		const bar = el('progress');
		bar.max = 1;
		bar.value = 0;
		body.append(el('p', 'Sending ' + file.name), bar);
		xhr.open('PUT', '/api/restore');
		xhr.setRequestHeader('X-KidsUI', '1');
		xhr.upload.onprogress = e => { bar.value = e.loaded / e.total; };
		const done = () => {
			try { answer = JSON.parse(xhr.responseText); } catch (e) { answer = {}; }
			answer.status = xhr.status;
			end(false);
		};
		xhr.onload = xhr.onerror = done;
		xhr.send(zip);
	}, [['Cancel', true]]);
	if (stopped !== false) return xhr.abort();
	if (answer.status === 401) return signedOut();
	if (answer.status !== 200) return say(title, answer.status ? explain(answer) : 'The upload broke off.');
	const boxes = [], notes = { new: 'not on the handheld', older: 'older on the handheld', newer: 'newer on the handheld', blocked: 'can\'t be put back' };
	const go = await ask(title, body => {
		body.append(el('p', 'Backup of ' + answer.date + ', ' + plural(answer.count, 'saved game') + '.'));
		if (!answer.files.length) body.append(el('p', 'Everything is the same. There is nothing to restore.'));
		else if (answer.same) body.append(el('p', answer.same + ' the same as on the handheld.', 'dim'));
		const list = el('ul');
		for (const f of answer.files) {
			const li = el('li'), label = el('label', undefined, 'pick'), box = el('input');
			box.type = 'checkbox';
			box.value = f.n;
			box.checked = f.state === 'new' || f.state === 'older';
			box.disabled = f.state === 'blocked';
			boxes.push(box);
			label.append(box, el('span', f.name, 'what'), el('span', notes[f.state], f.state === 'newer' ? 'warn' : 'dim'));
			li.append(label);
			list.append(li);
		}
		body.append(list);
	}, answer.files.length ? [['Cancel', false], ['Restore', true, 'main']] : [['OK', false, 'main']]);
	const chosen = boxes.filter(b => b.checked).map(b => b.value);
	if (!go || !chosen.length) {
		try { await api('DELETE', 'restore?id=' + answer.id); } catch (e) {}
		if (go) say(title, 'Nothing was chosen, so nothing was changed.');
		return;
	}
	try {
		const done = await api('POST', 'restore?id=' + answer.id, chosen.join(','));
		await say(title, plural(done.restored, 'saved game') + (done.restored === 1 ? ' is' : ' are') + ' back.' + (done.kept ? ' The saves from before are kept as a backup.' : ''));
	} catch (e) { await say(title, explain(e)); }
	reload();
}

// start: the QR code carries the PIN after the #
const fromCode = /^#(\d{4})$/.exec(location.hash);
if (location.hash) history.replaceState(null, '', location.pathname);
if (fromCode) signIn(fromCode[1]);
else start();
