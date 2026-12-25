// node alive.mjs <the page in one file> [situations]: taps every control of the page, one at a time in a fresh page, with
// the pretend PC's clock stopped, and says which ones changed nothing and asked for nothing. Also: an error of the page, a request
// the PC does not know, a page wider than the screen. The page needs `demoSim` (the pretend PC) and #<situation>.
import { createRequire } from 'node:module'; import fs from 'node:fs'; import path from 'node:path'; import { pathToFileURL } from 'node:url';
const { chromium } = createRequire('/opt/')('playwright');
const file = path.resolve(process.argv[2]), scenes = (process.argv[3] || 'busy,convert,several,other,cap,cap-ps5,tv,offline,empty,login').split(',');
// As the strictest host does it: its own colours and letters on the body.
const page = '<!doctype html><html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover"><style>body{margin:0;background:#fff;color:#000;font:14px/1.5 system-ui}img{max-width:100%}</style></head><body>' + fs.readFileSync(file, 'utf8') + '</body></html>';
const held = path.join(path.dirname(file), '.alive-' + process.pid + '.html'); fs.writeFileSync(held, page);
const browser = await chromium.launch(), context = await browser.newContext({ viewport: { width: 390, height: 740 }, isMobile: true, hasTouch: true, locale: 'pt-PT', reducedMotion: 'reduce' });
const faults = new Map(), fault = (what, where) => faults.set(what, [...(faults.get(what) || []), where]); let taps = 0;
const seen = () => { // in the page: what can be tapped now, one of each kind
	const box = [...document.querySelectorAll('dialog[open]')].pop() || document, kinds = new Set(), out = [];
	[...document.querySelectorAll('button, a.button, label, [role=slider], select, summary')].forEach((node, i) => {
		const r = node.getBoundingClientRect(); if (!box.contains(node) || node.disabled || !node.checkVisibility({ opacityProperty: true }) || !r.width || node.closest('[inert]')) return;
		const row = node.closest('li, .choice, .shot'), kind = (node.id || node.className + '/' + (row ? row.className.replace(/state-\S+|moving|active|failed/g, '') : node.textContent)) + '/' + (row && !node.id && node.closest('li') ? node.textContent.slice(0, 0) + (node.tagName === 'BUTTON' ? node.textContent : '') : '');
		if (kinds.has(kind)) return; kinds.add(kind); out.push({ i, name: (node.id ? '#' + node.id + ' ' : '') + '"' + (node.getAttribute('aria-label') || node.textContent).trim().replace(/\s+/g, ' ').slice(0, 40) + '"', file: !!node.querySelector('input[type=file]'), chosen: !!node.querySelector('input[type=radio]:checked') || node.getAttribute('aria-pressed') === 'true' || node.getAttribute('aria-selected') === 'true' });
	}); return out;
};
const look = () => JSON.stringify([document.body.innerText, scrollY > 0, [...document.querySelectorAll('[id], [aria-pressed], [aria-selected], input, dialog')].map((n) => [n.checkVisibility(), n.getAttribute('aria-pressed'), n.getAttribute('aria-selected'), n.getAttribute('aria-label'), n.checked, n.value, n.open, n.hidden].join()), demoSim.asked.length, (document.getElementById('film') || {}).currentTime]);
async function at(where) { // a fresh page, taken to `where` (tab, then the taps so far)
	const p = await context.newPage(); p.setDefaultTimeout(4000);
	p.on('pageerror', (e) => fault('error: ' + e.message, where.name));
	await p.addInitScript(() => { let sim; Object.defineProperty(window, 'demoSim', { get: () => sim, set(v) { sim = v; v.asked = []; const api = v.api; v.api = (m, u, b) => { const a = api(m, u, b); if (u !== '/api/state' && !/small|cover/.test(u)) v.asked.push([m, u, a.status]); return a; }; } }); });
	await p.goto(pathToFileURL(held) + '#' + where.scene); await p.waitForTimeout(700);
	await p.evaluate(() => { const now = Date.now(); Date.now = () => now; });
	for (const i of where.taps) { await tap(p, i); await p.waitForTimeout(450); }
	return p;
}
const tap = async (p, i) => { const node = p.locator('button, a.button, label, [role=slider], select, summary').nth(i); await node.scrollIntoViewIfNeeded(); await node.tap(); };
async function tryAll(where, depth) {
	let p; try { p = await at(where); } catch (e) { fault('cannot be reached: ' + e.message.split('\n')[0], where.name); return; }
	const list = await p.evaluate(seen), dialogs = await p.locator('dialog[open]').count(), wide = await p.evaluate(() => document.documentElement.scrollWidth - innerWidth); if (wide > 0) fault('wider than the screen by ' + wide, where.name);
	await p.close(); const next = [];
	await Promise.all(Array.from({ length: 5 }, async () => { for (let one; (one = list.shift());) {
		if (one.file || done.has(where.scene + where.level + one.name)) continue; done.add(where.scene + where.level + one.name); ++taps;
		const name = where.name + ' > ' + one.name, q = await at(where).catch(() => null); if (!q) continue;
		try {
			await q.waitForTimeout(500); const before = await q.evaluate(look), asked = await q.evaluate(() => demoSim.asked.length); await tap(q, one.i); await q.waitForTimeout(700);
			const after = await q.evaluate(look).catch(() => 'left'), bad = await q.evaluate((n) => demoSim.asked.slice(n).filter((a) => a[2] === 404), asked).catch(() => []);
			for (const a of bad) fault('the PC does not know ' + a[0] + ' ' + a[1], name);
			if (before === after && !one.chosen) fault('NOTHING HAPPENS', name);
			if (depth && (await q.locator('dialog[open]').count().catch(() => 0)) > dialogs || depth && /tab-/.test(one.name)) next.push({ ...where, name, level: one.name, taps: [...where.taps, one.i] });
		} catch (e) { fault('cannot be tapped: ' + e.message.split('\n')[0], name); }
		await q.close();
	} }));
	for (const one of next) await tryAll(one, depth - 1);
}
const done = new Set();
await Promise.all(scenes.map((scene) => tryAll({ scene, name: scene, level: '', taps: [] }, 2)));
for (const [what, where] of faults) console.log(what + '\n' + where.map((x) => '    ' + x).join('\n'));
console.log(taps + ' controls tapped, ' + faults.size + ' kinds of fault'); await browser.close(); fs.unlinkSync(held); process.exit(faults.size ? 1 : 0);
