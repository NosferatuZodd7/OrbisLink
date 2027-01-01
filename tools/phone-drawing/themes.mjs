// node themes.mjs <the page in one file> [theme]: the page as a person sees it in every theme. Every text in sight has the contrast
// of WCAG AA on what is behind it (4.5, or 3 when it is large), and the focus ring and the edges of what is pressed have 3; nothing is wider than
// the screen; each sheet has a close button in sight; the scene is there only where the theme has one, and it covers no text.
import { open as openBrowser } from './browser.mjs'; import fs from 'node:fs'; import path from 'node:path'; import { pathToFileURL } from 'node:url';
const file = path.resolve(process.argv[2]), held = path.join(path.dirname(file), '.themes-' + process.pid + '.html'), themes = process.argv[3] ? [process.argv[3]] : ['glass', 'tactical', 'ember', 'bloom'];
fs.writeFileSync(held, '<!doctype html><html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover"></head><body>' + fs.readFileSync(file, 'utf8') + '</body></html>');
const faults = new Set(), worst = new Map(); let texts = 0;
// In the page: every text in sight that fails, and the lowest contrast there is.
const read = () => {
	const parse = (text) => [...text.matchAll(/rgba?\(([^)]+)\)/g)].map((m) => { const n = m[1].split(/[ ,/]+/).map(Number); return [n[0], n[1], n[2], n[3] === undefined ? 1 : n[3]]; });
	const over = (top, under) => [0, 1, 2].map((i) => under[i] + (top[i] - under[i]) * top[3]).concat(1);
	const light = (c) => { const [r, g, b] = c.map((v) => { v /= 255; return v <= 0.03928 ? v / 12.92 : ((v + 0.055) / 1.055) ** 2.4; }); return 0.2126 * r + 0.7152 * g + 0.0722 * b; };
	const ratio = (a, b) => { const [x, y] = [light(a), light(b)]; return (Math.max(x, y) + 0.05) / (Math.min(x, y) + 0.05); };
	// What may be behind a node, as solid colours: a gradient counts with each of its colours.
	const behind = (node) => {
		const layers = []; let solid = false;
		for (let n = node; n && !solid; n = n.parentElement) { const s = getComputedStyle(n), image = s.backgroundImage.includes('gradient') ? parse(s.backgroundImage) : [], flat = parse(s.backgroundColor)[0]; layers.push([image, flat]); solid = flat && flat[3] === 1 || image.length && image.every((c) => c[3] === 1); }
		let all = [parse(getComputedStyle(document.body).backgroundColor)[0]];
		for (const [image, flat] of layers.reverse()) { all = all.map((one) => over(flat, one)); if (image.length) all = image.every((c) => c[3] === 1) ? image : all.concat(all.flatMap((one) => image.map((c) => over(c, one)))); }
		return all;
	};
	const top = [...document.querySelectorAll('dialog[open]')].pop() || document.body, out = [], walk = document.createTreeWalker(top, NodeFilter.SHOW_TEXT); let least = 99, count = 0;
	for (let t; (t = walk.nextNode());) {
		const node = t.parentElement; if (!t.data.trim() || ['SCRIPT', 'STYLE', 'TITLE'].includes(node.tagName) || !node.checkVisibility({ opacityProperty: true }) || node.closest('#demo, .unseen, :disabled, .not-now, .elsewhere, .lost .panel, .lost .services') || top === document.body && node.closest('dialog')) continue;
		const s = getComputedStyle(node), size = parseFloat(s.fontSize), large = size >= 24 || size >= 18.66 && +s.fontWeight >= 700, got = Math.min(...behind(node).map((b) => ratio(over(parse(s.fill !== 'rgb(0, 0, 0)' && node.closest('svg') ? s.fill : s.color)[0], b), b)));
		++count; least = Math.min(least, got / (large ? 3 : 4.5) * 4.5); if (got < (large ? 3 : 4.5)) out.push(`"${t.data.trim().slice(0, 30)}" ${got.toFixed(2)} ${s.color} ${node.id || node.className}`);
	}
	const css = getComputedStyle(document.documentElement), hex = (name) => { const probe = document.createElement('i'); probe.style.color = css.getPropertyValue(name); document.body.append(probe); const c = parse(getComputedStyle(probe).color)[0]; probe.remove(); return c; };
	for (const edge of ['--focus', '--violet', '--edge', '--ok', '--warn', '--bad', '--cyan', '--end']) for (const on of ['--room', '--ask', '--box', '--bar', '--dock-fill']) { const got = ratio(hex(edge), hex(on)); if (got < 3) out.push(`${edge} on ${on} ${got.toFixed(2)}`); }
	if (document.documentElement.scrollWidth > innerWidth) out.push('wider than the screen by ' + (document.documentElement.scrollWidth - innerWidth));
	const leave = top.querySelector && top.querySelector('.leave:not([hidden])'); if (leave && leave.checkVisibility()) { const r = leave.getBoundingClientRect(); if (r.bottom > innerHeight + 1 || r.top < 0) out.push('the button that closes the sheet is out of sight'); }
	const scene = document.getElementById('scene'), own = ['ember', 'bloom'].includes(document.documentElement.dataset.theme);
	if (scene.checkVisibility() !== (own && !document.getElementById('app').hidden)) out.push('the scene is ' + (own ? 'not there' : 'in a theme without one'));
	if (scene.checkVisibility()) { const a = scene.getBoundingClientRect(); for (const id of ['console-name', 'console-address', 'linked', 'services', 'status', 'pause', 'list-title']) { const n = document.getElementById(id), b = n.getBoundingClientRect(); if (n.checkVisibility() && b.height && scrollY === 0 && a.left < b.right - 1 && b.left < a.right - 1 && a.top < b.bottom - 1 && b.top < a.bottom - 1) out.push('the scene is over #' + id); } }
	return { out, least, count };
};
const tap = (selector, text) => async (p) => { await p.locator(selector, text ? { hasText: text } : {}).first().tap(); await p.waitForTimeout(700); };
const PARTS = [
	['busy'], ['busy', tap('#queue .row')], ['busy', tap('#queue .row'), tap('#job-deeds .cancel')], ['busy', tap('#tab-0')], ['busy', tap('#tab-0'), tap('#games button', 'Relojoeiro')], ['busy', tap('#tab-0'), tap('#choose'), tap('#games button', 'Cartas')], ['busy', tap('#tab-2')], ['busy', tap('#pause')], ['busy', tap('#tab-2'), tap('#uploads input')],
	['busy', tap('#look-open')], ['several', tap('#tab-0'), tap('#games button', 'Relojoeiro'), tap('#game-several'), tap('#where-list .choice')], ['several', tap('#console-name')], ['other'], ['convert'], ['cap'], ['cap', tap('.shot')], ['offline'], ['empty'], ['tv'], ['login'],
];
const browser = await openBrowser();
for (const theme of themes) for (const width of [360, 412]) {
	const context = await browser.newContext({ viewport: { width, height: 740 }, isMobile: true, hasTouch: true, locale: 'pt-PT', reducedMotion: 'reduce' }), list = [...PARTS.entries()];
	await context.addInitScript((name) => { try { localStorage.setItem('orbislink-theme', name); } catch { /* as it comes */ } }, theme);
	await Promise.all(Array.from({ length: 4 }, async () => { for (let one; (one = list.shift());) {
		const [n, [scene, ...steps]] = one, where = `${theme} ${width} ${scene} ${n}: `, p = await context.newPage(); p.setDefaultTimeout(10000); p.on('pageerror', (e) => faults.add(where + e.message));
		try {
			await p.goto(pathToFileURL(held) + '#' + scene); await p.waitForTimeout(900); for (const step of steps) await step(p);
			if (await p.evaluate(() => document.documentElement.dataset.theme || 'glass') !== theme) faults.add(where + 'the theme is not worn');
			const { out, least, count } = await p.evaluate(read); texts += count; for (const fault of out) faults.add(where + fault); worst.set(theme, Math.min(worst.get(theme) || 99, least));
		} catch (e) { faults.add(where + e.message.split('\n')[0]); }
		await p.close();
	} }));
	await context.close();
}
for (const fault of faults) console.log(fault);
console.log(texts + ' texts seen, ' + faults.size + ' faults; the lowest contrast, as of a small text: ' + [...worst].map(([theme, least]) => theme + ' ' + least.toFixed(2)).join(', ')); await browser.close(); fs.unlinkSync(held); process.exit(faults.size ? 1 : 0);
