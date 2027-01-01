// node coherent.mjs <the page in one file> [situations]: what the page offers agrees with what the PC says. In every situation
// each game is opened: nothing installed, in the queue or older than what is there has a circle or a button; no sheet says that
// it is all there and also offers it; what is installed goes once, and the PC refuses it when asked again.
import { open as openBrowser, tooWide } from './browser.mjs'; import fs from 'node:fs'; import path from 'node:path'; import { pathToFileURL } from 'node:url';
const file = path.resolve(process.argv[2]), held = path.join(path.dirname(file), '.coherent-' + process.pid + '.html');
fs.writeFileSync(held, '<!doctype html><html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover"><style>body{margin:0;background:#fff;color:#000;font:14px/1.5 system-ui}</style></head><body>' + fs.readFileSync(file, 'utf8') + '</body></html>');
// So tall that every row is made: the page makes only the ones near the screen.
const browser = await openBrowser(), context = await browser.newContext({ viewport: { width: 390, height: 1400 }, isMobile: true, hasTouch: true, locale: 'pt-PT', reducedMotion: 'reduce' });
let faults = 0, seen = 0; const fault = (...what) => { ++faults; console.log(...what); };
async function walk(scene, place, unit) {
	const p = await context.newPage(), where = [scene, unit, place].filter(Boolean).join(' '); p.setDefaultTimeout(4000); p.on('pageerror', (e) => fault('error', where, e.message));
	await p.goto(pathToFileURL(held) + '#' + scene); await p.waitForTimeout(500);
	const wait = (ms) => p.waitForTimeout(ms);
	if (unit) { await p.evaluate((id) => demoSim.api('POST', '/api/console', { id }), unit); await wait(1200); }
	await p.evaluate(() => document.getElementById('tab-0').click()); await wait(500);
	const list = await p.evaluate((of) => demoSim.api('GET', '/api/library?place=' + of).data.items || [], place);
	if (place === 'console') { await p.evaluate(() => document.getElementById('list-name').click()); await wait(500); await p.evaluate(() => { const box = [...document.querySelectorAll('#which-list input')].find((b) => b.value === 'console'); if (box) box.click(); }); await wait(700); }
	const names = [...new Set(await p.evaluate(() => [...document.querySelectorAll('#games .title')].map((n) => n.textContent)))]; let gone = 0;
	for (const name of names) {
		++seen; const open = () => p.evaluate((t) => { const row = [...document.querySelectorAll('#games .title')].find((n) => n.textContent === t); if (row) row.closest('button').click(); }, name);
		await open(); await wait(30);
		const sheet = () => p.evaluate(() => { const show = (id) => document.getElementById(id).checkVisibility(); return { open: document.getElementById('game').open, go: show('game-go') && !document.getElementById('game-go').disabled, any: show('game-go'), several: show('game-several'), other: show('game-other'), say: document.getElementById('game-say').textContent, facts: document.getElementById('game-facts').textContent, first: document.getElementById('game-first').textContent, parts: [...document.querySelectorAll('#game-list .part')].map((n) => ({ text: n.textContent, box: !!n.querySelector('input'), on: !!n.querySelector('input:checked') })) }; });
		const wide = await tooWide(p); if (wide) fault('wider than the screen', where, name, wide);
		const now = await sheet(); if (!now.open) { fault('does not open', where, name); continue; }
		for (const part of now.parts) if (part.box && /Instalado|Na fila|mais recente/.test(part.text)) fault('offers what is there', where, name, part.text);
		const mine = list.filter((x) => x.title.split(':')[0] === name), base = mine.some((x) => !['update', 'addon'].includes(x.kind)), reach = mine.some((x) => x.game) || mine.some((x) => x.kind === 'game' && ((x.refusal === 'installed') || (x.refusal === 'queued')));
		if (mine.length && !base && !reach && (now.any || now.parts.some((one) => one.box))) fault('offers an update or DLC of a game that is not there', where, name);
		if (/Instala primeiro o jogo/.test(now.say) && (now.any || reach)) fault('says to install the game first, and it is there or a button works', where, name);
		if (place === 'console' && (now.several || now.other)) fault('a file of one console offered to another', where, name);
		const row = await p.evaluate((t) => { const at = [...document.querySelectorAll('#games .title')].find((n) => n.textContent === t); return at.nextElementSibling.textContent; }, name);
		if (/^Instalado/.test(row) && now.parts.some((one) => one.box && one.on) && !/Falta:/.test(row)) fault('looks whole and something is missing', where, name, row);
		if (/Já está/.test(now.say) && (now.any || /para instalar/.test(now.facts))) fault('says it is there and offers it', where, name, JSON.stringify(now));
		if (!now.parts.length && now.any && list.some((x) => x.title === name && ((x.refusal === 'installed') || (x.refusal === 'queued')))) fault('one alone, there and offered', where, name);
		if (now.go && gone < 3) { // it goes, once
			++gone; await p.evaluate(() => { document.getElementById('game').since = -1e4; document.getElementById('game-go').click(); }); await wait(250);
			for (let i = 0; i < 3 && await p.evaluate(() => document.getElementById('ask').open); ++i) { await p.evaluate(() => { const other = document.getElementById('ask-choices').querySelector('input'); document.getElementById('ask').since = -1e4; document.getElementById(other ? 'ask-go' : 'ask-no').click(); }); await wait(250); }
			await p.evaluate(() => document.getElementById('tab-0').click()); await wait(1300); await open(); await wait(60);
			const then = await sheet(); if (then.open && then.go) fault('can be sent twice', where, name, JSON.stringify(then));
		}
		await p.evaluate(() => { if (document.getElementById('game').open) document.getElementById('game').close(); });
	}
	const twice = await p.evaluate((of) => { // whatever a page may ask
		const api = demoSim.api, all = api('GET', '/api/library?place=' + of).data.items || [], here = api('GET', '/api/state').data.app.console.id, out = [];
		for (const x of all) if ((x.refusal === 'installed') || (x.refusal === 'queued')) { const a = api('POST', '/api/library/install', { place: of, console: here, items: [x.id], answers: { same: 'go', ['converted:' + x.id]: 'again' } }); if (a.status === 202) out.push(x.title + ' ' + x.kind); }
		for (const x of all) if (['update', 'addon'].includes(x.kind) && !x.game && api('POST', '/api/library/install', { place: of, console: here, items: [x.id], answers: { same: 'go' } }).status === 202) out.push(x.title + ' ' + x.kind + ' without its game');
		if (of === 'console') for (const x of all) if (api('POST', '/api/library/install', { place: of, console: here, consoles: ['c1', 'c2', 'c4'].filter((id) => id !== here).slice(0, 1), items: [x.id], answers: { same: 'go' } }).status === 202) out.push(x.title + ' from the disk of another console');
		return out; }, place);
	if (twice.length) fault('the PC takes it again', where, twice.join(', ')); await p.close();
}
// With several consoles nobody chooses for the person: not the one to connect to, nor the ones to install on.
{
	const p = await context.newPage(); p.setDefaultTimeout(4000); p.on('pageerror', (e) => fault('error', 'choosing', e.message)); const wait = (ms) => p.waitForTimeout(ms);
	await p.goto(pathToFileURL(held).href); await wait(500); await p.locator('#demo button[value=several]').tap(); await wait(1500);
	const first = await p.evaluate(() => ({ join: document.getElementById('join').checkVisibility(), on: document.querySelectorAll('#join-list :checked').length, rest: ['tabs', 'head', 'status', 'pause'].filter((id) => document.getElementById(id).checkVisibility()), off: [...document.querySelectorAll('#join-list .choice')].some((n) => /Desligada/.test(n.textContent) && n.querySelector('input')) }));
	if (!first.join || first.on || first.rest.length || first.off) fault('a console before it is chosen', JSON.stringify(first));
	await p.locator('#join-list .choice', { hasText: '192.0.2.11' }).tap(); await wait(1500);
	if (await p.innerText('#console-name') !== 'Quarto PS5') fault('not the one chosen');
	await p.locator('#tab-0').tap(); await wait(600); await p.locator('#games button', { hasText: 'Ilha' }).tap(); await wait(700); await p.locator('#game-several').tap(); await wait(800);
	const pick = await p.evaluate(() => ({ on: document.querySelectorAll('#where-list :checked').length, go: !document.getElementById('where-go').disabled, here: [...document.querySelectorAll('#where-list .choice')].filter((n) => /Ligado agora/.test(n.textContent)).map((n) => n.querySelector('.title').textContent), stays: document.getElementById('where-stays').textContent }));
	if (pick.on || pick.go || pick.here.join() !== 'Quarto PS5' || !pick.stays.includes('Quarto PS5')) fault('ticked beforehand, or the wrong one said to be connected', JSON.stringify(pick));
	await p.locator('#where-list .choice', { hasText: '192.0.2.10' }).tap(); await p.locator('#where-go').tap(); await wait(1300);
	if (await p.innerText('#console-name') !== 'Quarto PS5') fault('installing elsewhere changed the connection'); await p.close();
}
const jobs = (process.argv[3] || 'busy,convert,several,other,cap-ps5,tv,offline').split(',').flatMap((s) => s === 'tv' ? [[s, 'console']] : [[s, 'pc'], [s, 'console']]).concat(process.argv[3] ? [] : [['busy', 'pc', 'c2'], ['busy', 'pc', 'c4'], ['several', 'pc', 'c3'], ['several', 'pc', 'c5']]);
await Promise.all(Array.from({ length: 5 }, async () => { for (let one; (one = jobs.shift());) await walk(...one).catch((e) => fault('stopped', one.join(' '), e.message.split('\n')[0])); }));
console.log(seen + ' games opened, ' + faults + ' faults'); await browser.close(); fs.unlinkSync(held); process.exit(faults ? 1 : 0);
