// The text backup of the File transfer page (src/files/app.js): what goes in comes out, byte for byte, and anything
// cut off or changed is noticed. usage: node test/test_page.mjs
import fs from 'fs';
import { createHash, randomBytes } from 'crypto';
const source = fs.readFileSync(new URL('../src/files/app.js', import.meta.url), 'utf8').replace(/\r\n/g, '\n');
const part = source.slice(source.indexOf('// text backup'), source.indexOf('// end of the text backup'));
const { zipToText, textToZip } = new Function(part + 'return { zipToText, textToZip };')();
let failed = 0;
const check = (name, good) => { console.log(good ? 'PASS' : 'FAIL', name); failed += !good; };
const sum = async b => createHash('sha256').update(Buffer.from(await b.arrayBuffer())).digest('hex');
const fails = async b => { try { await textToZip(b); return null; } catch (e) { return e.error; } };
function backup(data) { // enough of a zip for the page: the first entry, then anything
	const text = 'KidsUI saves 1\nmade 1790000000 2026-09-21 14:13\nmodel rg40xxv\nsaves 2\n' + '0'.repeat(64) + ' 5 1790000000 GB/Ünï  two spaces.gb.sav\n' + '0'.repeat(64) + ' 5 1790000000 GBA/Star.sav\nend\n';
	const name = Buffer.from('KidsUI backup.txt'), body = Buffer.from(text), h = Buffer.alloc(30);
	h.write('PK\x03\x04', 'latin1'); h.writeUInt32LE(body.length, 22); h.writeUInt16LE(name.length, 26);
	return new Blob([h, name, body, data]);
}
const every = Buffer.from(Array.from({ length: 256 }, (_, i) => i));
let bad = [];
for (const data of [every, Buffer.alloc(0), ...Array.from({ length: 120 }, (_, i) => randomBytes(i)), ...[-2, -1, 0, 1, 2].map(i => randomBytes(57 * 9000 * 2 + i)), randomBytes(20e6)]) {
	const zip = backup(data), back = await textToZip(await zipToText(zip));
	if (back.size !== zip.size || await sum(back) !== await sum(zip)) bad.push(data.length);
}
check('128 backups up to 20 MB come back byte for byte ' + bad, !bad.length);
const zip = backup(every), text = await (await zipToText(zip)).text(), want = await sum(zip);
check('it is plain text that says what is in it', text.startsWith('KidsUI saves as text 1\n') && text.includes('Made: 2026-09-21 14:13\nHandheld: rg40xxv\n') && text.includes('\n  GB/Ünï  two spaces.gb.sav\n  GBA/Star.sav\n') && !/[^\x20-\x7e\n]/.test(text.replace(/[Üï]/g, '')));
check('Windows line ends change nothing', await sum(await textToZip(new Blob([text.replace(/\n/g, '\r\n')]))) === want);
check('a zip goes through as it is', await textToZip(zip) === zip);
bad = [];
for (let n = 23; n < text.trimEnd().length - 2; n += 7) if (await fails(new Blob([text.slice(0, n)])) !== 'damaged') bad.push(n);
check('cut off anywhere: damaged ' + bad.slice(0, 5), !bad.length);
check('a sign that does not belong there: damaged', await fails(new Blob([text.replace(/(SAVES-----\n.{10})./, '$1*')])) === 'damaged');
const other = await textToZip(new Blob([text.replace(/(SAVES-----\n.{100})(.)/s, (_, a, b) => a + (b === 'A' ? 'B' : 'A'))]));
check('another letter: other bytes, which the check on the handheld refuses', await sum(other) !== want);
check('a later kind of text is named as newer', await fails(new Blob([text.replace('text 1', 'text 2')])) === 'newer');
console.log(failed ? 'FAILED' : 'All passed');
process.exit(failed ? 1 : 0);
