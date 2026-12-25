// node queue.mjs <the page in one file>: the queue as a person uses it. A game is one entry with its parts named; taking a part
// out, cancelling (asked first), on one console or on all, pausing, trying again; the round buttons do what their sign says.
import { createRequire } from 'node:module'; import fs from 'node:fs'; import path from 'node:path'; import { pathToFileURL } from 'node:url';
const { chromium } = createRequire('/opt/')('playwright'); const file = path.resolve(process.argv[2]), held = path.join(path.dirname(file), '.queue-' + process.pid + '.html');
fs.writeFileSync(held, '<!doctype html><html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1"><style>body{margin:0;background:#fff;color:#000}</style></head><body>' + fs.readFileSync(file, 'utf8') + '</body></html>');
const browser = await chromium.launch(), context = await browser.newContext({ viewport: { width: 390, height: 740 }, isMobile: true, hasTouch: true, locale: 'pt-PT', reducedMotion: 'reduce' }); let faults = 0;
const check = (what, fine, got = '') => { if (!fine) { ++faults; console.log('FAULT', what, got); } };
const run = async (scene, steps) => { const p = await context.newPage(); p.setDefaultTimeout(4000); p.on('pageerror', (e) => check(scene + ' error', false, e.message)); await p.goto(pathToFileURL(held) + '#' + scene); await p.waitForTimeout(900); try { await steps(p, (ms = 1300) => p.waitForTimeout(ms)); } catch (e) { check(scene + ' stopped', false, e.message.split('\n')[0]); } await p.close(); };
const jobs = (p) => p.evaluate(() => demoSim.api('GET', '/api/state').data.app.queue.map((t) => t.title + '@' + (t.console || '')));
await Promise.all([
	run('busy', async (p, wait) => {
		check('one entry for the game', await p.locator('#queue .row').count() === 2, await p.innerText('#queue')); check('the bar counts entries', await p.innerText('#queue-count') === '2');
		await p.locator('#queue .row').first().tap(); await wait(600); const parts = await p.innerText('#job-parts'); check('its parts are named', /Jogo[\s\S]*Atualização 1\.08/.test(parts), parts);
		await p.locator('#job-deeds .pause').tap(); await wait(); check('paused', /Em pausa/.test(await p.innerText('#job-parts')) && await p.locator('#job-deeds .resume').isVisible()); check('the head says so too', await p.locator('#pause.resume').count() === 1);
		await p.locator('#job-deeds .resume').tap(); await wait(); check('going on', await p.locator('#job-deeds .pause').isVisible());
		await p.locator('#job-parts .deed.cancel').tap(); await wait(); check('the update taken out alone', (await jobs(p)).filter((t) => /Jogo/.test(t)).length === 1 && await p.locator('#job').isVisible(), (await jobs(p)).join());
		await p.locator('#job-deeds .cancel').tap(); await wait(300); check('asked first', (await jobs(p)).some((t) => /Jogo/.test(t)) && /Cancelar o envio\?/.test(await p.innerText('#job'))); await p.locator('#job-deeds button', { hasText: 'Voltar' }).tap(); await wait(800); check('went back', await p.locator('#job-deeds .cancel').isVisible());
		await p.locator('#job-deeds .cancel').tap(); await wait(800); await p.locator('#job-deeds .end').tap(); await wait(); check('cancelled', !(await jobs(p)).some((t) => /Jogo/.test(t)) && !(await p.locator('#job').isVisible()), (await jobs(p)).join());
		await p.locator('#history .row', { hasText: 'Jogo de Exemplo' }).first().tap(); await wait(600); await p.locator('#job-deeds .retry').tap(); await wait(); check('tried again, all of it', (await jobs(p)).filter((t) => /Jogo/.test(t)).length === 2, (await jobs(p)).join());
	}),
	run('several', async (p, wait) => {
		await p.locator('#tab-0').tap(); await wait(500); await p.locator('#games button', { hasText: 'Relojoeiro' }).tap(); await wait(600); await p.locator('#game-several').tap(); await wait(600);
		for (const end of ['.10', '.11']) await p.locator('#where-list .choice', { hasText: '192.0.2' + end }).tap(); await p.locator('#where-go').tap(); await wait();
		const rows = p.locator('#queue .row', { hasText: 'Relojoeiro' }); check('one entry for each console', await rows.count() === 2, await rows.count());
		await rows.first().tap(); await wait(600); await p.locator('#job-deeds .cancel').tap(); await wait(400); check('one or all', await p.locator('#job-deeds .end').count() === 2); await p.locator('#job-deeds .end').first().tap(); await wait();
		check('only on that one', (await jobs(p)).filter((t) => /Relojoeiro/.test(t)).every((t) => t.endsWith('@c2')) && await rows.count() === 1, (await jobs(p)).join());
	}),
	run('other', async (p, wait) => { await p.locator('#others-now .row').first().tap(); await wait(600); check('of another device: nothing to press', !(await p.locator('#job-deeds').isVisible()) && /Só para ver/.test(await p.innerText('#job'))); }),
	run('convert', async (p) => { check('a disc says so', /Disco|Converter|A converter/.test(await p.innerText('#queue'))); }),
]);
console.log(faults ? faults + ' faults' : 'the queue is as it should be'); await browser.close(); fs.unlinkSync(held); process.exit(faults ? 1 : 0);
