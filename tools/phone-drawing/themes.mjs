// node themes.mjs <the page in one file> [theme]: the page as a person sees it in every theme. Every text in sight has the contrast
// of WCAG AA on what is behind it (4.5, or 3 when it is large), and the focus ring and the edges of what is pressed have 3; nothing is wider than
// the screen; each sheet has a close button in sight; the scene is there only where the theme has one, and it covers no text. No word of the page
// is cut at any width, in both languages, on the PC's page and on the TV's; what a person named is never in capitals; what is chosen is kept.
// The three themes that are shared with the other apps have their colours, and no text is in a type that is not the theme's.
import { open as openBrowser } from './browser.mjs'; import fs from 'node:fs'; import path from 'node:path'; import { pathToFileURL } from 'node:url';
const file = path.resolve(process.argv[2]), [held, english, ...wide] = ['', '-en', '-wide', '-wide-en', '-widest', '-widest-en'].map((end) => path.join(path.dirname(file), '.themes-' + process.pid + end + '.html')), themes = process.argv[3] ? [process.argv[3]] : ['glass', 'tactical', 'ember', 'bloom'];
// Most phones come with a condensed type, and the computer of the checks may have none: one as wide, for Tactical, out of what there is.
// A phone without one has the type of its system there, as wide as an ordinary one or wider.
const standIn = (width) => `<style>@font-face { font-family: "Barlow Condensed"; src: local("Liberation Sans"), local("DejaVu Sans"), local("Inter"); size-adjust: ${width}%; }</style>`;
const write = (to, page, width = 80) => fs.writeFileSync(to, '<!doctype html><html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover">' + standIn(width) + '</head><body>' + page + '</body></html>');
const source = fs.readFileSync(file, 'utf8'); const inEnglish = source.replace('const portuguese = true;', 'const portuguese = false;'); write(held, source); write(english, inEnglish); wide.forEach((to, i) => write(to, i % 2 ? inEnglish : source, i < 2 ? 100 : 115));
// The colours every app has in these themes, by what they are for.
const TABLE = {
	tactical: { '--room': '#060405', '--sheet': '#0F0809', '--lift': '#0B0607', '--sunk': '#060405', '--text': '#F4E8DC', '--soft': '#B9ADA3', '--violet': '#F08724', '--accent-word': '#F59A3E', '--ink': '#060405', '--go': 'linear-gradient(#F08724, #F08724)', '--chosen': '#2B1607', '--chosen-edge': '#F08724', '--focus': '#FFF3E4', '--edge': '#B86A22', '--ok': '#5EE39B', '--warn': '#F2C230', '--bad': '#F0382E', '--bad-word': '#FF7A70', '--end-fill': '#E3352B', '--end-word': '#0A0102' },
	ember: { '--room': '#0B0A09', '--sheet': '#181614', '--lift': '#2A2622', '--sunk': '#0D0B0A', '--text': '#E8E2D8', '--soft': '#AAA39A', '--violet': '#FF9B38', '--accent-word': '#F0A457', '--ink': '#160C04', '--go': 'linear-gradient(#D88A32, #D88A32)', '--chosen': '#291E14', '--chosen-edge': '#D88A32', '--focus': '#FFD9A0', '--edge': '#85766A', '--ok': '#7DBB87', '--warn': '#E6CB5A', '--bad': '#DE7466', '--bad-word': '#EDA79B', '--end-fill': '#C2402B', '--end-word': '#FFF4F0' },
	bloom: { '--room': '#0B090B', '--sheet': '#181417', '--lift': '#282126', '--sunk': '#0C0A0C', '--text': '#EFE4E8', '--soft': '#B3A4AB', '--violet': '#F2789F', '--accent-word': '#F48FB0', '--ink': '#1D060E', '--go': 'linear-gradient(#E8729A, #E8729A)', '--chosen': '#2B1720', '--chosen-edge': '#E0668E', '--focus': '#FFD3E1', '--edge': '#96768A', '--ok': '#7FBF88', '--warn': '#E6CB5A', '--bad': '#F0564A', '--bad-word': '#FF9A8F', '--end-fill': '#C73A24', '--end-word': '#FFF4F0' },
};
const faults = new Set(), worst = new Map(); let texts = 0;
// In the page: every text in sight that fails, and the lowest contrast there is.
const read = (failed) => {
	const parse = (text) => [...text.matchAll(/rgba?\(([^)]+)\)/g)].map((m) => { const n = m[1].split(/[ ,/]+/).map(Number); return [n[0], n[1], n[2], n[3] === undefined ? 1 : n[3]]; });
	const over = (top, under) => [0, 1, 2].map((i) => under[i] + (top[i] - under[i]) * top[3]).concat(1);
	const light = (c) => { const [r, g, b] = c.map((v) => { v /= 255; return v <= 0.03928 ? v / 12.92 : ((v + 0.055) / 1.055) ** 2.4; }); return 0.2126 * r + 0.7152 * g + 0.0722 * b; };
	const ratio = (a, b) => { const [x, y] = [light(a), light(b)]; return (Math.max(x, y) + 0.05) / (Math.min(x, y) + 0.05); };
	// What may be behind a node, as solid colours: a gradient counts with each of its colours.
	const behind = (node) => {
		const layers = []; let solid = false;
		for (let n = node; n && !solid; n = n.parentElement) { const s = getComputedStyle(n), image = s.backgroundImage.includes('gradient') && !/\b[23]px\b/.test(s.backgroundSize) /* a bar beside the text is not behind it */ ? parse(s.backgroundImage) : [], flat = parse(s.backgroundColor)[0]; layers.push([image, flat]); solid = flat && flat[3] === 1 || image.length && image.every((c) => c[3] === 1); }
		let all = [parse(getComputedStyle(document.body).backgroundColor)[0]];
		for (const [image, flat] of layers.reverse()) { all = all.map((one) => over(flat, one)); if (image.length) all = image.every((c) => c[3] === 1) ? image : all.concat(all.flatMap((one) => image.map((c) => over(c, one)))); }
		return all;
	};
	// What a person or a game's maker named, as the pretend PC tells it.
	const named = ['/api/state', '/api/library?place=pc', '/api/library?place=console'].flatMap((from) => { const all = []; JSON.stringify(demoSim.api('GET', from, {}).data, (key, value) => { if (['name', 'title', 'game'].includes(key) && String(value).length > 3) all.push(String(value)); return value; }); return all; });
	const probe = document.body.appendChild(document.createElement('i')), types = ['--type', '--title', '--mono'].map((name) => { probe.style.fontFamily = ''; probe.style.fontFamily = `var(${name})`; return getComputedStyle(probe).fontFamily; }); probe.remove();
	const own = document.documentElement.dataset.theme, accent = document.body.appendChild(document.createElement('i')); accent.style.color = 'var(--accent-word)'; const group = getComputedStyle(accent).color; accent.remove();
	const top = [...document.querySelectorAll('dialog[open]')].pop() || document.body, out = [], walk = document.createTreeWalker(top, NodeFilter.SHOW_TEXT); let least = 99, count = 0;
	for (let t; (t = walk.nextNode());) {
		const node = t.parentElement; if (!t.data.trim() || ['SCRIPT', 'STYLE', 'TITLE'].includes(node.tagName) || !node.checkVisibility({ opacityProperty: true }) || node.closest('#demo, .unseen, :disabled:not(.not-now *), .elsewhere, .lost .panel, .lost .services') || top === document.body && node.closest('dialog')) continue;
		const s = getComputedStyle(node), size = parseFloat(s.fontSize), large = size >= 24 || size >= 18.66 && +s.fontWeight >= 700, dim = node.closest('.not-now');
		const ink = parse(s.fill !== 'rgb(0, 0, 0)' && node.closest('svg') ? s.fill : s.color)[0]; if (dim) ink[3] *= getComputedStyle(dim).opacity;
		const got = Math.min(...behind(node).map((b) => ratio(over(ink, b), b))), need = dim ? 3.3 : large ? 3 : 4.5; // a game that cannot be chosen now: as in Glass, at least
		if (!types.includes(s.fontFamily)) out.push(`"${t.data.trim().slice(0, 30)}" is in no type of the theme: ${s.fontFamily}`);
		if (s.textTransform !== 'none' && node.closest('.tabs, .services, .brand, #status, .choice, p, small, .soft, .title, .task-meta, h2:not(#list-title), div.empty h3, .sure h3')) out.push(`"${t.data.trim().slice(0, 30)}" is not for capitals`);
		if (s.textTransform !== 'none' && named.some((one) => t.data.includes(one))) out.push(`"${t.data.trim().slice(0, 30)}" is a name, in capitals`);
		if (own && (/\d [KMGT]B\b/.test(t.data) && node.closest('.task-meta, .facts, .chosen, .part') || /\.(pkg|zip)$/.test(t.data.trim()) && !node.closest('.say')) && s.fontFamily !== types[2]) out.push(`"${t.data.trim().slice(-30)}" is a size or the name of a file, not in the monospaced type`);
		if (own && node.closest('h3[data-t], .over, #game-list h3, .note-row h3, .day:not(:has(.soft)) h3') && !node.closest('button') && (s.color !== group || own === 'tactical' && s.textTransform !== 'uppercase')) out.push(`"${t.data.trim().slice(0, 30)}" is the name of a group, and is not drawn as one`);
		++count; if (!dim) least = Math.min(least, got / need * 4.5); if (got < need) out.push(`"${t.data.trim().slice(0, 30)}" ${got.toFixed(2)} ${s.color} ${node.id || node.className}`);
	}
	const css = getComputedStyle(document.documentElement), hex = (name) => { const probe = document.createElement('i'); probe.style.color = css.getPropertyValue(name); document.body.append(probe); const c = parse(getComputedStyle(probe).color)[0]; probe.remove(); return c; };
	for (const edge of ['--focus', '--violet', '--edge', '--ok', '--warn', '--bad', '--cyan', '--end']) for (const on of ['--room', '--ask', '--box', '--bar', '--dock-fill']) { const got = ratio(hex(edge), hex(on)); if (got < 3) out.push(`${edge} on ${on} ${got.toFixed(2)}`); }
	if (document.documentElement.scrollWidth > innerWidth) out.push('wider than the screen by ' + (document.documentElement.scrollWidth - innerWidth));
	const leave = top.querySelector && top.querySelector('.leave:not([hidden])'); if (leave && leave.checkVisibility()) { const r = leave.getBoundingClientRect(); if (r.bottom > innerHeight + 1 || r.top < 0) out.push('the button that closes the sheet is out of sight'); }
	const form = top.matches('.ask') && top.firstElementChild, warns = top.id === 'ask' || !!top.querySelector('.sure'); if (form && document.documentElement.dataset.theme === 'tactical' && (getComputedStyle(form).borderImageSource !== 'none') !== warns) out.push('the caution band is ' + (warns ? 'not over a sheet that warns' : 'over a sheet that does not warn'));
	const play = document.querySelector('#play-go svg'); if (play.checkVisibility()) { const got = ratio(parse(getComputedStyle(play).stroke)[0], behind(play.parentElement)[0]); if (got < 3) out.push('the sign of the play button ' + got.toFixed(2)); }
	const scene = document.getElementById('scene'), has = ['ember', 'bloom'].includes(own);
	if (scene.checkVisibility() !== (has && !failed && !document.getElementById('app').hidden)) out.push('the scene is ' + (failed ? 'beside a failure' : has ? 'not there' : 'in a theme without one'));
	if (scene.checkVisibility()) { const a = scene.getBoundingClientRect(); for (const id of ['console-name', 'console-address', 'linked', 'services', 'status', 'pause', 'list-title']) { const n = document.getElementById(id), b = n.getBoundingClientRect(); if (n.checkVisibility() && b.height && scrollY === 0 && a.left < b.right - 1 && b.left < a.right - 1 && a.top < b.bottom - 1 && b.top < a.bottom - 1) out.push('the scene is over #' + id); } }
	return { out, least, count };
};
// In the page: every word of the page's own that is cut, by what clips it, by its button or by the screen. A name may end in dots.
const cut = () => {
	const top = [...document.querySelectorAll('dialog[open]')].pop() || document.body, out = [], walk = document.createTreeWalker(top, NodeFilter.SHOW_TEXT), screen = document.documentElement.clientWidth;
	for (let t; (t = walk.nextNode());) {
		const node = t.parentElement; if (!t.data.trim() || ['SCRIPT', 'STYLE', 'TITLE'].includes(node.tagName) || !node.checkVisibility() || node.closest('#demo, .unseen, .own, .game, .rows, .chosen, .mini') || top === document.body && node.closest('dialog')) continue;
		const range = document.createRange(), slack = parseFloat(getComputedStyle(node).fontSize) * 0.2; range.selectNodeContents(t); // the letters are less tall than their line
		let left = 0, right = screen, high = -1e9, low = 1e9; const button = node.closest('button, .button'); if (button) ({ left, right } = button.getBoundingClientRect());
		for (let n = node; n !== document.documentElement; n = n.parentElement) { const s = getComputedStyle(n), b = n.getBoundingClientRect(); if (/hidden|clip/.test(s.overflowX)) { left = Math.max(left, b.left); right = Math.min(right, b.right); } if (/hidden|clip/.test(s.overflowY)) { high = Math.max(high, b.top); low = Math.min(low, b.bottom); } }
		for (const b of range.getClientRects()) if (b.left < left - 1 || b.right > right + 1 || b.top < high - slack || b.bottom > low + slack) { out.push([t.data.trim().slice(0, 30), getComputedStyle(node).textOverflow === 'ellipsis']); break; }
	}
	return out;
};
const tap = (selector, text) => async (p) => { await p.locator(selector, text ? { hasText: text } : {}).first().tap(); await p.waitForTimeout(700); };
const PARTS = [
	['busy'], ['busy', tap('#queue .row')], ['busy', tap('#queue .row'), tap('#job-deeds .cancel')], ['busy', tap('#tab-0')], ['busy', tap('#tab-0'), tap('#games button', 'Relojoeiro')], ['busy', tap('#tab-0'), tap('#games button', 'Jogo de Exemplo')], ['busy', tap('#tab-0'), tap('#choose'), tap('#games button', 'Cartas')], ['busy', tap('#tab-2')], ['busy', tap('#pause')], ['busy', tap('#tab-2'), tap('#uploads input')],
	['busy', tap('#look-open')], ['several', tap('#tab-0'), tap('#games button', 'Relojoeiro'), tap('#game-several'), tap('#where-list .choice')], ['several', tap('#console-name')], ['other'], ['convert'], ['cap'], ['cap', tap('.shot')], ['cap', tap('.shot:has(svg)')], ['cap-ps5'], ['offline'], ['busy', tap('#tab-0'), async (p) => { await p.evaluate(() => scrollTo(0, 1e5)); await p.waitForTimeout(400); }], ['empty'], ['tv'], ['login'], ['other', tap('#tab-0'), tap('#games button', 'Ilha de Papel'), tap('#game-go')],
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
			const { out, least, count } = await p.evaluate(read, scene === 'offline'); texts += count; for (const fault of out) faults.add(where + fault); worst.set(theme, Math.min(worst.get(theme) || 99, least));
		} catch (e) { faults.add(where + e.message.split('\n')[0]); }
		await p.close();
	} }));
	await context.close();
}
// ---- Cut words: each place once, and the window taken through the sizes. A word that ends in dots in the default theme may do so in the others.
const cuts = [];
const WIDTHS = [[275, 490], [320, 568], [360, 740], [390, 844], [412, 915], [844, 390]], PLACES = [tap('#tab-0'), tap('#tab-1'), tap('#tab-2'), tap('#tab-3'), tap('#look-open')], runs = [...new Set(['glass', ...themes])].flatMap((theme) => ['busy', 'tv'].flatMap((scene) => [[theme, scene, held, 'pt'], [theme, scene, english, 'en']]));
if (themes.includes('tactical')) wide.forEach((page, i) => { for (const scene of ['busy', 'tv']) runs.push(['tactical', scene, page, (i % 2 ? 'en' : 'pt') + (i < 2 ? ', no condensed type' : ', a wide type'), [[320, 568], [360, 740], [375, 812], [390, 844]]]); });
const wearing = (theme) => { try { localStorage.setItem('orbislink-theme', theme); } catch { /* as it comes */ } };
await Promise.all(Array.from({ length: 4 }, async () => { for (let one; (one = runs.shift());) {
	const [theme, scene, page, language, sizes = WIDTHS] = one, context = await browser.newContext({ viewport: { width: 412, height: 915 }, isMobile: true, hasTouch: true, reducedMotion: 'reduce' }); await context.addInitScript(wearing, theme);
	const p = await context.newPage(); p.setDefaultTimeout(10000); await p.goto(pathToFileURL(page) + '#' + scene); await p.waitForTimeout(900);
	await p.evaluate(async (name) => { await document.fonts.load('700 20px "Barlow Condensed"'); document.querySelector(`#look [value=${name}]`).dispatchEvent(new Event('change')); }, theme); // the stand-in is read late; a phone's own type is there from the start
	for (const [n, place] of PLACES.entries()) {
		await p.setViewportSize({ width: 412, height: 915 }); if (n < 4 && !await p.locator('#tab-' + n).isVisible()) continue; await place(p);
		for (const [width, height] of sizes) { await p.setViewportSize({ width, height }); await p.waitForTimeout(120); for (const [text, dots] of await p.evaluate(cut)) cuts.push({ theme, dots, where: `${width} ${scene} ${language} ${n === 4 ? 'look' : 'tab ' + n}: "${text}" is cut` }); }
	}
	await context.close();
} }));
const short = new Set(cuts.filter((one) => one.theme === 'glass' && one.dots).map((one) => one.where)); for (const { theme, dots, where } of cuts) if (!dots || !short.has(where)) faults.add(theme + ' ' + where);
// ---- What is done once in a theme.
const visit = async (scene, prepare, arg, size = [412, 915]) => {
	const context = await browser.newContext({ viewport: { width: size[0], height: size[1] }, isMobile: true, hasTouch: true, reducedMotion: 'reduce' }); await context.addInitScript(prepare, arg);
	const p = await context.newPage(); p.setDefaultTimeout(10000); p.on('pageerror', (e) => faults.add(`${scene} ${arg}: ${e.message}`)); await p.goto(pathToFileURL(held) + '#' + scene); await p.waitForTimeout(900); return p;
};
const worn = (p) => p.evaluate(() => [document.documentElement.dataset.theme || 'glass', document.getElementById('scene').checkVisibility()].join());
for (const theme of themes.filter((one) => TABLE[one])) {
	const p = await visit('busy', wearing, theme), have = await p.evaluate((names) => names.map((name) => getComputedStyle(document.documentElement).getPropertyValue(name).trim()), Object.keys(TABLE[theme])); await p.context().close();
	Object.entries(TABLE[theme]).forEach(([name, want], i) => { if (have[i].toUpperCase() !== want.toUpperCase()) faults.add(`${theme}: ${name} is ${have[i]}, not ${want}`); });
}
if (themes.includes('tactical')) {
	// The signs are only drawn: a screen reader is told none of them.
	for (const [scene, ...steps] of [['busy', tap('#tab-0')], ['busy', tap('#tab-2')], ['busy', tap('#look-open')], ['busy', tap('#queue .row'), tap('#job-deeds .cancel')], ['several', tap('#console-name')], ['login']]) {
		const p = await visit(scene, wearing, 'tactical'); for (const step of steps) await step(p);
		const { nodes } = await (await p.context().newCDPSession(p)).send('Accessibility.getFullAXTree'), read = nodes.filter((n) => !n.ignored && /[\u3040-\u9fff]/.test((n.name || {}).value)); if (read.length) faults.add(`tactical ${scene}: a screen reader says ${read[0].name.value}`); await p.context().close();
	}
}
for (const theme of themes.filter((one) => ['ember', 'bloom'].includes(one))) {
	// Paused at 100: three figures and the sign, whole and with nothing over them. The lights are read before the glass is laid over them.
	for (const size of [[275, 490], [360, 640], [412, 915]]) {
		const p = await visit('busy', (theme) => { localStorage.setItem('orbislink-theme', theme); const put = CanvasRenderingContext2D.prototype.putImageData; CanvasRenderingContext2D.prototype.putImageData = function (image, ...at) { if (image.width > 60) window.lights = image; return put.call(this, image, ...at); }; }, theme, size);
		await p.evaluate(() => { const api = demoSim.api; demoSim.api = (...how) => { const answer = api(...how); if (how[1] === '/api/state') for (const job of answer.data.app.queue) if (job.percent > 0) job.percent = 100; return answer; }; }); await tap('#pause')(p); await p.waitForTimeout(2500);
		const fault = await p.evaluate(() => {
			const { width, height, data } = window.lights, lit = (x, y) => data[(y * width + x) * 4] > 90, rows = Array.from({ length: height }, (_, y) => { const runs = []; for (let x = 0; x < width; ++x) if (lit(x, y)) { if (x && lit(x - 1, y)) ++runs[runs.length - 1][1]; else runs.push([x, x]); } return runs; });
			const top = rows.findIndex((runs) => runs.length), end = rows.findIndex((runs, y) => y > top && !runs.length), half = rows.slice(top + Math.ceil((end - top) * 0.35), top + Math.floor((end - top) * 0.45)) /* under the flag of the 1, over the % */, room = width * (1 - document.getElementById('scene').offsetWidth / document.getElementById('field').clientWidth);
			if (top < 0 || end - top < 8) return 'no figures';
			if (half.some((runs) => runs.length !== 5)) return 'something is drawn over the figures, or beside them: ' + Math.max(...half.map((runs) => runs.length)) + ' strokes, not 5';
			if (rows.slice(top, end).some((runs) => runs.length && runs[runs.length - 1][1] > room - 2)) return 'the figures go under the scene'; return '';
		}); if (fault) faults.add(`${theme} ${size[0]} paused at 100: ${fault}`); await p.context().close();
	}
	// Nothing burns or blooms beside a failure: the PC that no longer answers, a file that is refused. It comes back after it.
	const failing = await visit('busy', wearing, theme), there = () => failing.locator('#scene').isVisible(), until = async (want) => { for (let k = 0; k < 60 && await there() !== want; ++k) await failing.waitForTimeout(150); return await there() === want; };
	const high = () => failing.evaluate(() => document.getElementById('app-stage').offsetHeight), before = await high();
	await failing.evaluate(() => { const api = demoSim.api; demoSim.api = (...how) => { const answer = api(...how); if (how[1] === '/api/state') answer.data.maxUploadBytes = 1; return answer; }; }); await failing.waitForTimeout(1300); await tap('#tab-2')(failing);
	await failing.locator('#pick-files').setInputFiles({ name: 'a.pkg', mimeType: '', buffer: Buffer.alloc(9) }); if (!await until(false)) faults.add(theme + ': the scene is beside a file that was refused'); if (!await until(true)) faults.add(theme + ': the scene does not come back after a refusal');
	await failing.evaluate(() => { window.answers = window.fetch; window.fetch = () => Promise.reject(new TypeError('no')); }); if (!await until(false)) faults.add(theme + ': the scene is beside a PC that does not answer'); if (await high() !== before) faults.add(theme + ': the page jumps when the scene goes');
	await failing.evaluate(() => { window.fetch = window.answers; }); if (!await until(true)) faults.add(theme + ': the scene does not come back with the PC'); await failing.context().close();
	// On its side there is no room for the scene, and nothing to turn on.
	let p = await visit('busy', () => {}, theme, [844, 390]); await tap('#tab-0')(p); await tap('#look-open')(p); await tap(`#look .choice:has([value=${theme}])`)(p);
	if (await p.evaluate(() => { const all = [...document.querySelectorAll('#games .task-meta > span')].filter((one) => /^[\d,.]+ GB$/.test(one.textContent)); return !all.length || all.some((one) => !/mono/i.test(getComputedStyle(one.lastElementChild || one).fontFamily)); })) faults.add(theme + ': put on with the page open, the sizes stay in the type of the text');
	const offered = () => p.locator('#look-scene').isVisible();
	if (await offered()) faults.add(theme + ' on its side: the scene is offered where there is none'); await p.setViewportSize({ width: 390, height: 844 }); await p.waitForTimeout(300); if (!await offered()) faults.add(theme + ' upright again: the scene is not offered');
	// Both are kept: chosen by hand here, for a page that is written to as it opens may lose the rest.
	await tap('#look-scene')(p); await p.reload(); await p.waitForTimeout(900); const after = await worn(p) + ',' + await p.locator('#look-scene input').isChecked(); if (after !== theme + ',false,false') faults.add(theme + ': the theme, or its scene that was turned off, is not kept: ' + after); await p.context().close();
	// A browser that keeps nothing: the theme is worn until the page is closed.
	for (const [how, prepare] of [['read', () => Object.defineProperty(window, 'localStorage', { get() { throw new DOMException('no', 'SecurityError'); } })], ['written', () => { Storage.prototype.setItem = () => { throw new DOMException('no', 'QuotaExceededError'); }; }]]) {
		p = await visit('busy', prepare, how); const first = await worn(p); await tap('#look-open')(p); await tap(`#look .choice:has([value=${theme}])`)(p); if (first !== 'glass,false' || await worn(p) !== theme + ',true') faults.add(`${theme}: with a storage that cannot be ${how}, it is ${first}, then ${await worn(p)}`); await p.context().close();
	}
}
for (const fault of faults) console.log(fault);
console.log(texts + ' texts seen, ' + faults.size + ' faults; the lowest contrast, as of a small text: ' + [...worst].map(([theme, least]) => theme + ' ' + least.toFixed(2)).join(', ')); await browser.close(); for (const one of [held, english, ...wide]) fs.unlinkSync(one); process.exit(faults.size ? 1 : 0);
