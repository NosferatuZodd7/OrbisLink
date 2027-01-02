// node queue.mjs <the page in one file>: the queue as a person uses it. A game is one entry with its parts named; taking a part
// out, cancelling (asked first), on one console or on all, pausing, trying again; the round buttons do what their sign says.
import { open as openBrowser, tooWide } from './browser.mjs'; import fs from 'node:fs'; import path from 'node:path'; import { pathToFileURL } from 'node:url';
const file = path.resolve(process.argv[2]), held = path.join(path.dirname(file), '.queue-' + process.pid + '.html');
fs.writeFileSync(held, '<!doctype html><html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1"><style>body{margin:0;background:#fff;color:#000}</style></head><body>' + fs.readFileSync(file, 'utf8') + '</body></html>');
const browser = await openBrowser(), context = await browser.newContext({ viewport: { width: 390, height: 740 }, isMobile: true, hasTouch: true, locale: 'pt-PT', reducedMotion: 'reduce' }); let faults = 0;
const check = (what, fine, got = '') => { if (!fine) { ++faults; console.log('FAULT', what, got); } };
// Four at a time: with all of them at once a slow computer took longer to answer a tap than the tap waits.
let free = 4; const line = [];
const run = async (scene, steps) => { if (free) --free; else await new Promise((go) => line.push(go)); const p = await context.newPage(); p.setDefaultTimeout(20000); p.on('pageerror', (e) => check(scene + ' error', false, e.message)); await p.goto(pathToFileURL(held) + '#' + scene); await p.waitForTimeout(900); try { await steps(p, async (ms = 1300) => { await p.waitForTimeout(ms); const wide = await tooWide(p); check(scene + ' wider than the screen', !wide, wide); }); } catch (e) { check(scene + ' stopped', false, e.message.split('\n').slice(0, 3).join(' ')); } await p.close(); if (line.length) line.shift()(); else ++free; };
const jobs = (p) => p.evaluate(() => demoSim.api('GET', '/api/state').data.app.queue.map((t) => t.title + '@' + (t.console || '')));
await Promise.all([
	run('busy', async (p, wait) => {
		check('one entry for the game', await p.locator('#queue .row').count() === 2, await p.innerText('#queue')); check('the bar counts entries', await p.innerText('#queue-count') === '2');
		await p.locator('#queue .row').first().tap(); await wait(600); const parts = await p.innerText('#job-parts'); check('its parts are named', /Jogo[\s\S]*Atualização 1\.08/.test(parts), parts);
		await p.locator('#job-deeds .pause').tap(); await wait(); check('paused', /Em pausa/.test(await p.innerText('#job-parts')) && await p.locator('#job-deeds .resume').isVisible()); check('the head says so too', await p.locator('#pause.resume').count() === 1);
		await p.locator('#job-deeds .resume').tap(); await wait(); check('going on', await p.locator('#job-deeds .pause').isVisible());
		await p.locator('#job-parts .deed.cancel').tap(); await wait(400); check('a part is asked for too', (await jobs(p)).filter((t) => /Jogo/.test(t)).length === 2 && /Tirar da fila\?[\s\S]*1\.08/.test(await p.innerText('#job'))); await p.locator('#job-deeds .end').tap(); await wait(); check('the update taken out alone', (await jobs(p)).filter((t) => /Jogo/.test(t)).length === 1 && await p.locator('#job').isVisible(), (await jobs(p)).join());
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
	// One pause, of one console; a job of another console is said with its name; what goes on to its end is not said to be paused.
	run('several', async (p, wait) => {
		check('two consoles, both named', /Sala PS4 \.10[\s\S]*Quarto PS5/.test(await p.innerText('#queue')), await p.innerText('#queue'));
		const row = (console) => p.locator('#queue .row', { hasText: console }), head = () => p.innerText('.now');
		await row('Quarto PS5').tap(); await wait(600); await p.locator('#job-deeds .pause').tap(); await wait(); const text = await p.innerText('#job'); check('installing goes on, and it says so', !/Em pausa/.test(text) && /para quando isto acabar/.test(text) && await p.locator('#job-deeds .resume').isVisible(), text);
		check('the other is not touched', /A enviar/.test(await head()) && await p.locator('#pause.pause').count() === 1, await head()); await p.locator('#job-close').tap(); await wait(300);
		await p.locator('#pause').tap(); await wait(); check('the head pauses its own console, and gives it back', await p.locator('#pause.resume').count() === 1 && /\.10/.test(await head()), await head()); await p.locator('#pause').tap(); await wait(); check('resumed', await p.evaluate(() => demoSim.api('GET', '/api/state').data.app.consoles.filter((u) => u.paused).map((u) => u.id).join()) === 'c2,c3'); await p.locator('#pause').tap(); await wait(); check('only that one', await p.evaluate(() => demoSim.api('GET', '/api/state').data.app.consoles.filter((u) => u.paused).map((u) => u.id).join()) === 'c1,c2,c3'); check('the row and the head agree', /Em pausa/.test(await row('.10').innerText()));
	}),
	run('busy', async (p, wait) => { // seen from another console
		await p.evaluate(() => demoSim.api('POST', '/api/console', { id: 'c2' })); await wait(); check('whose job it is', /Sala PS4/.test(await p.innerText('.now')) && /Sala PS4/.test(await p.innerText('#queue')), await p.innerText('.now')); check('its number is not beside this one', !/%/.test(await p.innerText('#mini-now')));
		await p.locator('#list-name').tap(); await wait(600); await p.locator('#which-list .choice').last().tap(); await wait(); check('only this one: nothing, and it says so', await p.locator('#queue .row, #history .row').count() === 0 && await p.locator('#queue-empty').isVisible());
	}),
	run('busy', async (p, wait) => {
		await p.locator('#queue .row', { hasText: 'capturas' }).tap(); await wait(600); check('what only waits has no pause', await p.locator('#job-deeds .pause').count() === 0); await p.locator('#job-deeds .cancel').tap(); await wait(400); check('nothing was sent, nothing is lost', !/não se aproveita/.test(await p.innerText('#job'))); await p.locator('#job-deeds button', { hasText: 'Voltar' }).tap(); await p.locator('#job-close').tap(); await wait(400);
		await p.locator('#queue .row').first().tap(); await wait(600); await p.locator('#job-deeds .cancel').tap(); await wait(300); await p.evaluate(() => demoSim.fail(demoSim.api('GET', '/api/state').data.app.queue[0].id, 'The console did not answer. Check that it is on.')); await wait();
		const text = await p.innerText('#job'); check('a question does not outlive its job', !/Cancelar o envio\?/.test(text) && await p.locator('#job-deeds .retry').isVisible(), text); const fell = await p.evaluate(() => { const { queue, history } = demoSim.api('GET', '/api/state').data.app; return queue.filter((t) => /Jogo/.test(t.title)).concat(history.filter((t) => /capturas/.test(t.title) && t.state !== 'completed')).map((t) => t.title).join(); }); // the file may have been sent by now
		check('the game failed: its update went with it, and nothing else', !fell && /Falhou/.test(text), fell);
		await p.locator('#job-deeds .retry').tap(); await wait(); check('both come back, the game first', (await jobs(p)).filter((t) => /Jogo/.test(t)).join() === 'Jogo de Exemplo@c1,Jogo de Exemplo — Update 1.08@c1', (await jobs(p)).join());
	}),
	run('busy', async (p, wait) => { // cancelled, then installed another way: not tried again
		const api = (path, body) => p.evaluate(([u, b]) => demoSim.api('POST', u, b), [path, body]), find = (t) => p.evaluate((title) => demoSim.api('GET', '/api/library?place=pc').data.items.find((x) => x.title === title).id, t);
		const id = await find('Xadrez do Vento'), go = () => api('/api/library/install', { place: 'pc', console: 'c1', items: [id], answers: {} }); await go(); const first = await p.evaluate(() => demoSim.api('GET', '/api/state').data.app.queue.find((t) => /Xadrez/.test(t.title)).id);
		await api('/api/queue', { action: 'cancel', ids: [first] }); await go(); await wait(); check('the PC does not try again what is queued', (await api('/api/queue', { action: 'retry', console: 'c1', ids: [first] })).status === 409); await p.locator('#history .row', { hasText: 'Xadrez' }).tap(); await wait(600); check('nor does the page offer it', await p.locator('#job-deeds .retry').count() === 0);
	}),
	run('other', async (p, wait) => { // our queue is empty and another device works
		await p.evaluate(() => { for (const t of demoSim.api('GET', '/api/state').data.app.queue) demoSim.api('POST', '/api/queue', { action: 'cancel', ids: [t.id] }); }); await wait(); check('the head tells of the other device', /Outro aparelho/.test(await p.innerText('.now')), await p.innerText('.now')); check('not empty', !await p.locator('#queue-empty').isVisible());
		await p.locator('#tab-0').tap(); await wait(600); check('the game says so in the library', /Noutro aparelho/.test(await p.locator('#games button', { hasText: 'Ilha' }).innerText()));
	}),
	run('busy', async (p, wait) => { // received files obey the same rules
		const send = (console) => p.evaluate((id) => { const s = demoSim.api('GET', '/api/state').data; return demoSim.api('POST', '/api/send', { target: 'install', console: id, ids: [s.uploads.find((u) => u.hasPkg && u.titleId).id] }).status; }, console); check('received, and already in the queue', await send('c1') === 409); check('received, on another console', await send('c2') === 202 && await send('c2') === 409); check('off', await send('c5') === 409);
		await p.locator('#tab-2').tap(); await wait(600); await p.locator('#uploads label').first().tap(); await wait(400); check('the button knows', await p.locator('#send-install').isDisabled() && /Na fila/.test(await p.innerText('#send-box')), await p.innerText('#send-box'));
	}),
	run('several', async (p, wait) => { // room: what is queued takes it
		const got = await p.evaluate(() => { const items = demoSim.api('GET', '/api/library?place=pc').data.items; let sum = 0; for (const x of items.filter((one) => one.kind === 'game' && !(one.platform === 'ps5') && !(one.refusal === 'installed'))) if (demoSim.api('POST', '/api/library/install', { place: 'pc', console: 'c4', consoles: ['c4'], items: [x.id], answers: { same: 'go' } }).status === 202) sum += x.size; return sum / 1073741824; }); check('no more than fits', got > 0 && got <= 96, got);
		await p.evaluate(() => { demoSim.api('POST', '/api/logout'); }); await p.locator('#queue .row').first().tap().catch(() => {}); await wait(1800); check('no sheet over the pairing', await p.locator('dialog[open]').count() === 0 && await p.locator('#login').isVisible());
	}),
	run('several', async (p, wait) => { // what one console lacks is not what another lacks
		await p.locator('#tab-0').tap(); await wait(500); await p.evaluate(() => scrollTo(0, 9e4)); await wait(400); await p.locator('#games button', { hasText: 'Vale dos' }).tap(); await wait(600); await p.locator('#game-several').tap(); await wait(600); await p.locator('#where-list .choice', { hasText: '192.0.2.11' }).tap(); await p.locator('#where-go').tap(); await wait(); check('the whole game goes where there is none', (await jobs(p)).filter((t) => /Vale.*@c2/.test(t)).length === 2, (await jobs(p)).join());
	}),
	run('several', async (p, wait) => { // sent elsewhere while only this console is shown: it is seen all the same
		await p.locator('#list-name').tap(); await wait(600); await p.locator('#which-list .choice').last().tap(); await wait(); check('the badge counts all that waits', await p.innerText('#queue-count') === '3', await p.innerText('#queue-count'));
		await p.locator('#tab-0').tap(); await wait(500); await p.locator('#games button', { hasText: 'Relojoeiro' }).tap(); await wait(700); await p.locator('#game-several').tap(); await wait(600); await p.locator('#where-list .choice', { hasText: '192.0.2.13' }).tap(); await p.locator('#where-go').tap(); await wait(); check('what was sent elsewhere is in sight', await p.locator('#queue .row', { hasText: 'Relojoeiro' }).count() === 1);
	}),
	run('busy', async (p, wait) => { // the DLC came later: it falls with its game, in one entry that says why
		await p.evaluate(() => { const items = demoSim.api('GET', '/api/library?place=pc').data.items.filter((x) => x.titleId === 'CUSA00000' && x.kind === 'addon'); demoSim.api('POST', '/api/library/install', { place: 'pc', console: 'c1', items: items.map((x) => x.id), answers: {} }); }); await wait(); await p.locator('#queue .row').first().tap(); await wait(600); check('all in one', await p.locator('#job-parts .part').count() === 4);
		await p.evaluate(() => demoSim.fail(demoSim.api('GET', '/api/state').data.app.queue[0].id, 'Not enough space on the console')); await wait(); check('the reason stays, and all of it can be tried again', /Não há espaço/.test(await p.innerText('#job')) && await p.locator('#job-parts .part').count() === 4 && await p.locator('#job-deeds .retry').isVisible(), await p.innerText('#job'));
	}),
	run('several', async (p, wait) => { // no room: it does not start
		await p.evaluate(() => { demoSim.api('POST', '/api/console', { id: 'c3' }); const x = demoSim.api('GET', '/api/library?place=pc').data.items.find((one) => one.title === 'Xadrez do Vento'); demoSim.api('POST', '/api/library/install', { place: 'pc', console: 'c3', items: [x.id], answers: {} }); }); const free = await p.evaluate(() => demoSim.api('GET', '/api/state').data.app.console.free / 1073741824); check('what is queued takes room', Math.abs(free - 2) < .1, free);
		const short = await p.evaluate(() => { const x = demoSim.api('GET', '/api/library?place=pc').data.items.find((one) => one.title === 'Ilha de Papelão'); return demoSim.api('POST', '/api/library/check', { items: [x.id] }).data.consoles.find((c) => c.id === 'c3').short / 1073741824; }); check('how much it lacks', Math.abs(short - 9.6) < .1, short);
	}),
	run('other', async (p, wait) => { // paused with nothing of ours: the other device is told of
		await p.evaluate(() => { demoSim.api('POST', '/api/queue', { action: 'pause', console: 'c1' }); for (const t of demoSim.api('GET', '/api/state').data.app.queue) demoSim.api('POST', '/api/queue', { action: 'cancel', ids: [t.id] }); }); await wait(); check('a paused empty queue does not hide the other device', /Outro aparelho/.test(await p.innerText('.now')), await p.innerText('.now'));
	}),
	run('busy', async (p, wait) => { // paired again: nothing is still chosen
		await p.locator('#tab-0').tap(); await wait(500); await p.locator('#choose').tap(); await wait(300); await p.locator('#games button', { hasText: 'Ilha' }).tap(); await wait(400); check('the bar is there', await p.locator('#install').isVisible()); await p.evaluate(() => { demoSim.api('POST', '/api/logout'); }); await wait(1600);
		await p.fill('#code', '123456'); await p.locator('#pair').tap(); await wait(1800); check('a new session starts clean', !await p.locator('#install').isVisible() && await p.locator('#tabs').isVisible());
	}),
	run('busy', async (p, wait) => { // no button that leads nowhere
		await p.locator('#tab-0').tap(); await wait(500); await p.evaluate(() => scrollTo(0, 400)); await wait(300); for (const name of ['Ponte de Vidro']) { await p.locator('#games button', { hasText: name }).tap(); await wait(700); check('no other console can take it: not offered', !await p.locator('#game-other').isVisible() && !await p.locator('#game-several').isVisible(), name); }
	}),
	run('busy', async (p, wait) => { // what has ended goes, what is under way stays
		const going = await jobs(p); check('there is something to clear', await p.locator('#history .row').count() > 0); await p.locator('#history-clear').tap(); await wait();
		check('cleared, the rest as it was', await p.locator('#history .row').count() === 0 && !await p.locator('#history-title').isVisible() && await p.locator('#queue .row').count() === 2 && (await jobs(p)).length === going.length);
	}),
	run('busy', async (p, wait) => { // the PC lets it look and no more: no button that would be refused
		await p.evaluate(() => demoSim.lets([])); await wait();
		check('nothing to press', !await p.locator('#pause').isVisible() && !await p.locator('#history-clear').isVisible()); await p.locator('#queue .row').first().tap(); await wait(600); check('nor in a job', await p.locator('#job .deed:visible').count() === 0); await p.locator('#job-close').tap(); await wait(400);
		await p.locator('#tab-2').tap(); await wait(500); check('no files to send', !await p.locator('#files-label').isVisible() && !await p.locator('#pickers').isVisible());
	}),
	// With the keyboard, on a narrow and on a wide phone: the focus comes back to the row that opened a sheet, also when the row was made again under it.
	...[360, 412].map((width) => run('busy', async (p, wait) => {
		await p.setViewportSize({ width, height: 740 }); const at = () => p.evaluate(() => (document.activeElement.matches('button') && document.activeElement.querySelector('.title') || {}).textContent || document.activeElement.tagName);
		// Waited for, not timed: a whole browser slows the pages that are not in front.
		const soon = async (test) => { for (let k = 0; k < 40; ++k) { if (await test()) return true; await wait(150); } return false; };
		const open = async (row) => { await row.focus(); await p.keyboard.press('Enter'); await wait(600); };
		await open(p.locator('#queue .row').first()); await p.evaluate(() => demoSim.fail(demoSim.api('GET', '/api/state').data.app.queue[0].id, 'The console did not answer. Check that it is on.')); await wait(1600); await p.keyboard.press('Escape'); await wait(300); check(width + ': back to the job, now in the history', await soon(async () => await at() === 'Jogo de Exemplo' && await p.evaluate(() => !!document.activeElement.closest('#history'))), await at());
		await p.locator('#tab-0').tap(); await wait(600); const game = p.locator('#games button', { hasText: 'Ilha de Papelão' }); await open(game); await game.evaluate((row) => { window.before = row; });
		// Something new in the queue changes the library whatever the time: what was there may have ended by itself.
		await p.evaluate(() => { const x = demoSim.api('GET', '/api/library?place=pc').data.items.find((one) => one.title === 'Xadrez do Vento'); demoSim.api('POST', '/api/library/install', { place: 'pc', console: 'c1', items: [x.id], answers: {} }); }); await wait(1600); check(width + ': the row was made again', await soon(() => p.evaluate(() => !window.before.isConnected && document.getElementById('game').open)));
		await p.keyboard.press('Escape'); await wait(300); check(width + ': back to the same game', await soon(async () => await at() === 'Ilha de Papelão'), await at());
		await game.tap(); await wait(600); await p.locator('#game-close').tap(); await wait(400); check(width + ': by touch too', await at() === 'Ilha de Papelão', await at());
	})),
	...[360, 412].map((width) => run('busy', async (p, wait) => { // discs that are there and cannot be used are told of, beside the games and when there are none
		await p.setViewportSize({ width, height: 740 }); const answer = (none) => p.evaluate((empty) => { const api = window.was || (window.was = demoSim.api), stamp = Math.random(); demoSim.api = (method, url, body) => { const a = api(method, url, body); if (url === '/api/state') a.data.library.rev.pc += stamp; if (url === '/api/library?place=pc') { a.data.unusable = ['A', 'B', 'C'].map((n) => ({ name: n + '_Ilha_de_Papelao_Aventura_Completa_(Europe)_(Disc_1)_[SLES_00000].cue', folder: 'discos', why: 'falta um ficheiro' })); if (empty) a.data.items = []; } return a; }; }, none);
		await p.locator('#tab-0').tap(); await answer(false); await wait(1800); const said = await p.innerText('#games-say'); check(width + ': told beside the games', /^discos › A_Ilha\S+\.cue não se pode converter: falta um ficheiro\. \+2$/.test(said) && await p.locator('#games .game').count() > 0, said);
		await answer(true); await wait(1800); const empty = await p.innerText('#games-empty'); check(width + ': not «no games»', /não se pode instalar/.test(empty) && await p.locator('#games-say').isVisible(), empty);
	})),
	run('convert', async (p) => { check('a disc says so', /Disco|Converter|A converter/.test(await p.innerText('#queue'))); }),
]);
console.log(faults ? faults + ' faults' : 'the queue is as it should be'); await browser.close(); fs.unlinkSync(held); process.exit(faults ? 1 : 0);
