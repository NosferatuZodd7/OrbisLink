#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Opens the phone page in a real browser and checks what no other test sees.

- A phone that cannot keep up gets a coarser picture by itself, and one that
  keeps up, or that draws 30 a second to save battery, does not.
- With the phone's "reduce motion" on, nothing moves, and what the PC says is
  still drawn.
- Out of sight, it draws nothing and asks nothing. A PC that stops answering is
  told in seconds, and so is its return.
- What the PC says is never HTML, never widens the page, and a folder's row
  follows the folder as it grows.
- Sets of files go one after the other, many files without motion for each, and
  a refusal is told in the phone's language.
- A PC that goes silent during an upload is told too, and does not hold up the
  next file for good; one that is only busy is not called lost. A fault of the
  page itself does not hold up the next set.
- A phone that opens the page while the PC is silent gets in when it answers.
- On its side, a phone shows the state above the buttons; zooming in is not
  taken for the keyboard.
- A theme is worn at once and kept, and a name that is not one of them is the
  default. The scene of a theme draws 20 pictures a second at most, of 48 x 40
  letters at most, and stands still on a slow phone, with reduced motion, out of
  sight, under a sheet, when nobody touches the page and when it is turned off.
- Every text is there in both languages, and nothing breaks the PC's own
  Content-Security-Policy, which also refuses any request to somewhere else.

The browser is Chrome or Chromium without a window. The page's clock and its
frames are given by PAGE below, so a minute takes a moment and a busy computer
changes nothing. No browser is an error: a check that skips itself says nothing.
"""
import concurrent.futures
import http.server
import json
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
WEB = ROOT / "src/orbislink/http/web"
FILES = {
    "/app.js": (WEB / "app.js", "text/javascript"),
    "/app.css": (WEB / "app.css", "text/css"),
    "/icon.svg": (ROOT / "branding/logo/orbislink.svg", "image/svg+xml"),
}
SERVER = ROOT / "src/orbislink/http/web_remote_server.cpp"
BROWSERS = ("google-chrome", "google-chrome-stable", "chromium", "chromium-browser")

# Runs before app.js. The time of the page only goes on in pass().
PAGE = r"""
(() => {
	const frameNow = window.requestAnimationFrame.bind(window), later = window.setTimeout.bind(window);
	const real = (ms) => new Promise((done) => later(done, ms));
	let now = 1000, seq = 0, gap = 1000 / 60, asked = [], drawn = 0;
	const timers = new Map(), epoch = Date.UTC(2030, 0, 1, 12);
	performance.now = () => now;
	Date.now = () => epoch + now;
	window.setTimeout = (f, ms) => { timers.set(++seq, { f, at: now + Math.max(0, ms || 0) }); return seq; };
	window.setInterval = (f, ms) => { timers.set(++seq, { f, at: now + ms, every: ms }); return seq; };
	window.clearTimeout = window.clearInterval = (id) => { timers.delete(id); };
	window.requestAnimationFrame = (f) => { asked.push(f); return asked.length; };
	// The phone's screen: a frame every gap ms.
	async function pass(ms) {
		const end = now + ms;
		while (now < end) {
			const next = Math.min(end, now + gap);
			for (;;) {
				let first = null;
				for (const [id, t] of timers) if (t.at <= next && (!first || t.at < first.t.at)) first = { id, t };
				if (!first) break;
				now = Math.max(now, first.t.at);
				if (first.t.every) first.t.at += first.t.every; else timers.delete(first.id);
				first.t.f();
				for (let i = 0; i < 12; ++i) await null; // what the PC answers is taken in
			}
			now = next;
			const run = asked; asked = [];
			for (const f of run) { ++drawn; f(now); }
		}
	}
	const job = (percent) => ({ id: 'a', title: pc.title, state: 'sending', stateLabel: 'Sending', percent, sizeText: '4 GB / 10 GB', speedText: '90.0 MB/s', etaText: '60 s', message: pc.message, install: true, active: true });
	const name = location.hash.slice(1);
	localStorage.setItem('orbislink-theme', { themes: 'no such theme', scene: 'ember', 'scene-slow': 'bloom', 'scene-heavy': 'ember', 'scene-rest': 'ember', 'scene-calm': 'bloom' }[name] || '');
	const pc = { status: 200, paired: true, stuck: false, percent: 40, title: 'Jogo de Exemplo', message: '', uploads: [], mute: name === 'login', fault: false, asked: 0, refuse: '', state: () => ({ app: { console: { name: 'Sala PS4', address: '192.0.2.10' }, services: { remotePlay: { state: 'available' }, ftp: { state: 'available' }, installer: { state: 'available' } }, canUseFtp: true, queue: pc.percent === null ? [] : [job(pc.percent)], history: [] }, uploads: pc.uploads, maxUploadBytes: 1e9 }) };
	window.fetch = async (path, options) => {
		++pc.asked;
		if (!/^\/[^/]/.test(path)) failed.push('it asks something outside the PC: ' + path);
		if (pc.mute) await new Promise((_, stop) => options.signal && options.signal.addEventListener('abort', () => stop(new Error('no answer'))));
		if (!pc.paired) return { status: 401, json: async () => ({}) };
		if (pc.status !== 200) return { status: pc.status, json: async () => ({ error: 'too many connections' }) };
		return { status: 200, json: async () => path === '/api/session' ? { csrf: 'example' } : pc.state() };
	};
	Object.defineProperty(navigator, 'language', { get: () => 'pt-PT' });
	// An upload takes a second and a half, and stands still while the PC is silent. The real one tells the result.
	const Real = window.XMLHttpRequest, sent = { now: 0, most: 0, done: 0 };
	window.XMLHttpRequest = class {
		upload = {};
		open() {} setRequestHeader() {}
		send(file) {
			sent.most = Math.max(sent.most, ++sent.now);
			const step = (i) => { this.next = setTimeout(() => {
				if (pc.mute || pc.stuck) { step(i); return; }
				if (i < 6) { this.upload.onprogress({ lengthComputable: true, loaded: i, total: 5 }); step(i + 1); return; }
				--sent.now; ++sent.done;
				this.status = pc.refuse ? 507 : 201;
				this.responseText = JSON.stringify(pc.refuse ? { error: pc.refuse } : { id: file.name, name: file.name, renamed: false, bytes: file.size });
				try { this.onload(); } catch (error) { if (!pc.fault) throw error; } // a browser goes on after a fault in it
			}, 250); };
			step(1);
		}
		abort() { clearTimeout(this.next); --sent.now; this.onabort(); }
	};
	// The files chosen on the phone.
	const choose = (...names) => { const set = new DataTransfer(), input = document.getElementById('pick-files'); for (const name of names) set.items.add(new File(['x'], name)); input.files = set.files; input.dispatchEvent(new Event('change')); };
	const text = (id) => document.getElementById(id).textContent;

	const failed = [];
	addEventListener('securitypolicyviolation', (event) => failed.push(`the PC's Content-Security-Policy stops ${event.blockedURI} (${event.effectiveDirective})`));
	const check = (what, good, found) => { if (!good) failed.push(what + (found === undefined ? '' : ' (' + found + ')')); };
	const canvas = () => document.getElementById('field');
	const picture = () => { const c = canvas(); return Array.from(c.getContext('2d').getImageData(0, 0, c.width, c.height).data); };
	// The browser itself may round a colour the other way once: two levels of 255 are not a change.
	const same = (a, b) => a.length === b.length && a.every((v, i) => Math.abs(v - b[i]) <= 2);
	// The blue and violet of the scenes: neither the green of the services nor the white of the figures.
	const bright = (p) => { let n = 0; for (let i = 0; i < p.length; i += 4) if (p[i + 2] > 150 && p[i + 2] > p[i] + 60 && p[i + 2] > p[i + 1] + 20) ++n; return n; };
	const tap = () => { const b = canvas().getBoundingClientRect(); document.getElementById('app-stage').dispatchEvent(new PointerEvent('pointerdown', { bubbles: true, clientX: b.left + b.width / 2, clientY: b.top + b.height / 3 })); };

	// The scene: its letters as they are, and how many times they change while the time goes on.
	const letters = () => { const c = document.querySelector('#scene canvas'); return c.width ? Array.from(c.getContext('2d').getImageData(0, 0, c.width, c.height).data) : []; };
	const lit = (p) => { let n = 0; for (let i = 0; i < p.length; i += 4) if (p[i] > 150 && p[i + 3] > 150) ++n; return n; };
	const changes = async (ms) => { let n = 0, was = letters(); for (let t = 0; t < ms; t += 20) { await pass(20); const now = letters(); if (now.length !== was.length || now.some((v, i) => v !== was[i])) ++n; was = now; } return n; };

	const CHECKS = {
		async themes() {
			const root = document.documentElement, ground = () => document.querySelector('meta[name=theme-color]').content, scene = document.getElementById('scene');
			check('a name that is not a theme is not the default', !root.dataset.theme && ground() === '#06050D', root.dataset.theme + ' ' + ground());
			check('the default theme has a scene', !scene.checkVisibility());
			document.getElementById('look-open').click(); await pass(1000);
			const boxes = [...document.querySelectorAll('#look [type=radio]')], drawing = document.getElementById('look-scene');
			check('not every theme is offered', boxes.map((box) => box.value).join() === 'glass,tactical,ember,bloom', boxes.map((box) => box.value).join());
			check('the theme that is worn is not the one marked', boxes[0].checked);
			const before = picture();
			for (const [box, colour] of [[boxes[1], '#060405'], [boxes[2], '#0B0A09'], [boxes[3], '#0B090B']]) {
				box.click(); await pass(1500);
				check(box.value + ' is not worn, or not kept', root.dataset.theme === box.value && localStorage.getItem('orbislink-theme') === box.value, root.dataset.theme);
				check(box.value + ' does not change the colour of the bars of the browser', ground() === colour, ground());
				check(box.value + ' has the glass of the default', !same(before, picture()));
				check(box.value + ': the scene, or its switch, where it should not be', (box.value !== 'tactical') === scene.checkVisibility() && (box.value !== 'tactical') === drawing.checkVisibility());
			}
			boxes[0].click(); await pass(1500);
			check('the default does not come back', !root.dataset.theme && ground() === '#06050D' && !scene.checkVisibility(), root.dataset.theme);
			check('the signs of a theme are in the text', !/[\u3040-\u9fff]/.test(document.body.innerText));
		},
		async scene() {
			const box = document.getElementById('scene'), canvas = box.querySelector('canvas');
			check('the theme chosen before is not worn', document.documentElement.dataset.theme === 'ember', document.documentElement.dataset.theme);
			check('the scene is read, pressed or reached with the keyboard', box.getAttribute('aria-hidden') === 'true' && getComputedStyle(box).pointerEvents === 'none' && !box.querySelector('[tabindex], button, a, input') && !box.textContent.trim());
			check('the scene has no letters', lit(letters()) > 300, lit(letters()));
			check('more letters than the phone should draw', canvas.cells[0] <= 48 && canvas.cells[1] <= 40 && canvas.cells[0] > 20 && canvas.cells[1] > 12, canvas.cells);
			const many = await changes(3000); check('not 20 pictures a second, at most', many > 40 && many <= 61, many / 3);
			let hidden = true; Object.defineProperty(document, 'hidden', { configurable: true, get: () => hidden }); document.dispatchEvent(new Event('visibilitychange')); await pass(500);
			check('it is drawn with the page out of sight', await changes(2000) === 0); hidden = false; document.dispatchEvent(new Event('visibilitychange'));
			check('it does not go on when the page is back', await changes(1000) > 10);
			document.body.style.paddingBottom = '3000px'; scrollTo(0, 2000); dispatchEvent(new Event('scroll')); await real(100); await pass(300);
			check('it is drawn under the list', await changes(2000) === 0); scrollTo(0, 0); dispatchEvent(new Event('scroll')); await real(100);
			check('it does not go on at the top', await changes(1000) > 10);
			for (const id of ['look', 'viewer']) {
				const sheet = document.getElementById(id); sheet.showModal(); await pass(100); check('it is drawn under a sheet: ' + id, await changes(1500) === 0);
				sheet.close(); await real(100); check('it does not go on when the sheet is closed: ' + id, await changes(1000) > 10);
			}
			const still = document.querySelector('#look-scene input'); document.getElementById('look-open').click(); await pass(600); still.click(); await pass(600);
			check('it is not turned off, or that is not kept', !box.checkVisibility() && localStorage.getItem('orbislink-scene') === 'off');
			document.getElementById('look').close(); await real(100); check('it is drawn when turned off', await changes(1000) === 0);
			still.click(); await pass(600); check('it does not come back', box.checkVisibility() && await changes(1000) > 10 && localStorage.getItem('orbislink-scene') !== 'off');
			document.querySelector('#look [value=tactical]').click(); await pass(600); check('a theme without a scene draws one', await changes(1000) === 0 && !box.checkVisibility());
		},
		async 'scene-slow'() {
			check('it does not start on a slow phone', await changes(500) > 5);
			gap = 120; await pass(12000);
			check('a slow phone is not left with a still picture', await changes(3000) === 0 && lit(letters()) > 300, lit(letters()));
		},
		// Every frame comes in time, but each picture takes 20 ms: more than a third of its 50.
		async 'scene-heavy'() {
			const clear = CanvasRenderingContext2D.prototype.clearRect; let took = 0;
			CanvasRenderingContext2D.prototype.clearRect = function (...box) { if (this.canvas.closest('#scene')) { ++took; now += 20; } return clear.apply(this, box); };
			await pass(8000); check('a phone that takes more than a third of the time of each picture goes on drawing', took > 10 && await changes(2000) === 0, took);
		},
		async 'scene-rest'() {
			gap = 50; await pass(250000); check('it rests while there is work', await changes(1000) > 10);
			pc.percent = null; await pass(200000); check('it rests too soon', await changes(1000) > 10);
			await pass(60000); check('it never rests on a page that nobody touches', await changes(3000) === 0);
			tap(); check('a tap does not wake it', await changes(1000) > 10);
		},
		async 'scene-calm'() {
			check('it moves with reduced motion', await changes(5000) === 0);
			check('nothing is drawn with reduced motion', lit(letters()) > 300, lit(letters()));
		},
		async steady() {
			const sharp = canvas().width;
			await pass(20000);
			check('a phone that keeps up lost resolution', canvas().width === sharp, sharp + ' to ' + canvas().width);
			gap = 1000 / 30;
			await pass(20000);
			check('a phone that saves battery lost resolution', canvas().width === sharp, sharp + ' to ' + canvas().width);
			const a = picture(); await pass(500);
			check('the picture of a job under way stands still', !same(a, picture()));
		},
		async slow() {
			const box = canvas().getBoundingClientRect(), sizes = [canvas().width];
			gap = 120;
			for (let s = 0; s < 40; ++s) { await pass(1000); if (canvas().width !== sizes[sizes.length - 1]) sizes.push(canvas().width); }
			check('a slow phone does not get a coarser picture in two steps', sizes.length === 3 && sizes[2] < sizes[1] && sizes[1] < sizes[0], sizes);
			const after = canvas().getBoundingClientRect();
			check('the coarser picture has another place on the page', Math.abs(after.width - box.width) < 1 && Math.abs(after.height - box.height) < 1, `${box.width}x${box.height}, then ${after.width}x${after.height}`);
			check('the coarser picture is dark', bright(picture()) > 200, bright(picture()));
			check('the page no longer follows the job', document.getElementById('status').textContent.length > 3 && document.getElementById('queue').children.length === 1);
			// The last step asks the screen for fewer frames, even when it could give them again.
			gap = 1000 / 60; drawn = 0; await pass(5000);
			check('a slow phone is still asked for every frame', drawn < 5 * 35, drawn / 5 + ' a second');
			check('the resolution went up again', canvas().width === sizes[sizes.length - 1]);
		},
		async calm() {
			check('the browser does not say that motion is reduced', matchMedia('(prefers-reduced-motion: reduce)').matches);
			for (const [name, percent] of [['a job', 40], ['the spiral', null]]) {
				pc.percent = percent; await pass(3000);
				const a = picture(); drawn = 0;
				check(name + ' is not drawn', bright(a) > 200, bright(a));
				await pass(30000);
				check(name + ' moves', same(a, picture()));
				check(name + ' keeps the screen busy', drawn < 5, drawn + ' frames in 30 s');
			}
			const quiet = picture(); tap(); await pass(300);
			check('a tap sends a wave', same(quiet, picture()));
			pc.percent = 40; await pass(3000); const before = picture();
			pc.percent = 70; await pass(3000);
			check('a change of the job is not drawn', !same(before, picture()));
			check('something else on the page is animated', document.getAnimations().length === 0, document.getAnimations().length);
		},
		async unseen() {
			let hidden = true;
			Object.defineProperty(document, 'hidden', { get: () => hidden });
			document.dispatchEvent(new Event('visibilitychange')); await pass(500);
			drawn = pc.asked = 0; await pass(20000);
			check('out of sight, it still draws', drawn === 0, drawn + ' frames in 20 s');
			check('out of sight, it still asks the PC', pc.asked === 0, pc.asked + ' times in 20 s');
			hidden = false; document.dispatchEvent(new Event('visibilitychange')); await pass(3000);
			check('back in sight, it stands still', drawn > 60 && pc.asked > 1, drawn + ' frames, asked ' + pc.asked + ' times');
			const viewer = document.getElementById('viewer'); viewer.showModal(); await pass(500); drawn = 0; await pass(5000);
			check('it draws behind a capture', drawn === 0, drawn + ' frames in 5 s');
			viewer.close(); await real(100); await pass(1000); check('it stands still when the capture is closed', drawn > 20, drawn);
		},
		async silent() {
			pc.mute = true; await pass(12000);
			check('a PC that says nothing is not told in 12 s', text('status') === 'Sem ligação ao PC', text('status'));
			pc.mute = false; await pass(5000);
			check('the return of the PC is not seen in 5 s', text('status') === 'A enviar para a consola', text('status'));
			pc.status = 503; await pass(5000);
			check('a PC that is busy is called lost', text('status') === 'A enviar para a consola', text('status'));
			pc.status = 200;
			// An upload under way: a short silence is waited out, a long one gives the next file its turn.
			choose('a.pkg'); await pass(600); pc.mute = true; await pass(14000);
			check('a PC that goes silent during an upload is not told in 14 s', text('status') === 'Sem ligação ao PC', text('status'));
			pc.mute = false; await pass(6000);
			check('an upload is cut by a short silence', sent.done === 1, text('transfers'));
			choose('b.pkg'); await pass(600); pc.stuck = true; await pass(60000);
			check('an upload is cut while the PC answers', sent.now === 1 && text('status') === 'A enviar para o PC', text('status'));
			choose('c.pkg'); await pass(300); pc.stuck = false; pc.mute = true; await pass(14000);
			const seen = new Set(); for (let i = 0; i < 36; ++i) { await pass(1000); seen.add(text('status')); }
			check('an upload with no PC is never given up', text('transfers').includes('Falhou: perdeu-se a ligação'), text('transfers'));
			check('the next file hides that there is no PC', seen.has('Sem ligação ao PC') && !seen.has('A enviar para o PC'), [...seen]);
			pc.mute = false; await pass(8000);
			check('the next file does not go when the PC is back', sent.done === 2 && sent.now === 0, sent.done);
		},
		async login() {
			const at = (id) => !document.getElementById(id).hidden, error = () => text('login-error');
			await pass(6000);
			check('a PC that is silent from the start is not told', at('login') && error() === 'Sem ligação ao PC.', error());
			const form = document.getElementById('login-form'), code = document.getElementById('code');
			code.value = '12'; pc.mute = false; pc.paired = false; await pass(8000);
			check('the PC answers and the page still says that it does not', at('login') && error() === '', error());
			check('a code being typed is lost', code.value === '12', code.value);
			pc.mute = true; code.value = '123456'; form.requestSubmit(); await pass(11000);
			check('nothing is said when the PC does not take the code', error() === 'Sem ligação ao PC.', error());
			pc.mute = false; pc.paired = true; await pass(8000);
			check('a paired phone stays out after the PC is back', at('app') && !at('login'));
		},
		async words() {
			const html = '<b class="planted">x</b>', wide = 'palavra'.repeat(40);
			pc.title = html; pc.message = wide; pc.uploads = [{ id: 'f', name: html, folder: true, files: 0, bytes: 0, hasPkg: false }];
			await pass(2000);
			check('what the PC says is put in as HTML', !document.querySelector('.planted') && text('queue').includes(html) && text('uploads').includes(html));
			const page = document.documentElement;
			check('a long word widens the page', page.scrollWidth <= page.clientWidth, page.scrollWidth + ' of ' + page.clientWidth);
			// Turned upright, the phone lays the page out with the columns it had on its side: were it wider for that moment, the
			// phone would zoom out, tell a wrong height, and the job under way would stay behind the buttons.
			const services = document.querySelector('.services'); services.style.setProperty('--col', page.clientWidth / 2 + 'px');
			check('columns too wide for the phone widen the page', page.scrollWidth <= page.clientWidth && services.scrollWidth <= services.clientWidth, page.scrollWidth + ' of ' + page.clientWidth);
			pc.uploads = [{ ...pc.uploads[0], files: 42, bytes: 5e8, hasPkg: true }]; await pass(2000);
			check('the row of a folder does not follow it', /42 ficheiros.*476,8 MB/.test(text('uploads')), text('uploads'));
			// Two fingers make what is seen smaller, as the keyboard does.
			let scale = 2;
			Object.defineProperty(visualViewport, 'scale', { get: () => scale });
			Object.defineProperty(visualViewport, 'height', { get: () => 380 });
			const typing = () => { visualViewport.dispatchEvent(new Event('resize')); return document.getElementById('login').classList.contains('typing'); };
			check('zooming in is taken for the keyboard', !typing()); scale = 1;
			check('the keyboard is not seen', typing());
			let width = 390, high = 430;
			Object.defineProperty(page, 'clientWidth', { get: () => width });
			Object.defineProperty(window, 'innerHeight', { get: () => high });
			const shape = (h) => { high = h; dispatchEvent(new Event('resize')); return ['short', 'tiny'].filter((c) => page.classList.contains(c)).join(' '); };
			check('a split screen is not taken for a short one', shape(430) === 'short tiny');
			check("the page jumps with the browser's bars", shape(530) === 'short tiny');
			check('the small layout stays after the split screen', shape(800) === '');
		},
		async uploads() {
			const animate = Element.prototype.animate, seen = new Set(); let moved = 0;
			Element.prototype.animate = function (...how) { if (this.closest('#panel-2 .rows')) ++moved; return animate.apply(this, how); };
			choose('a.pkg', 'b.pkg'); await pass(1000); choose('c.pkg');
			check('nothing says that the second set waits', text('send-result').length > 3);
			check('nothing tells how many files wait', text('status-more') === 'a.pkg, mais 2 à espera', text('status-more'));
			for (let i = 0; i < 30 && sent.done < 3; ++i) { await pass(200); if (sent.done < 3) seen.add(text('status')); }
			check('the second set does not wait for the first', sent.most === 1 && sent.done === 3, sent.most + ' at once, ' + sent.done + ' done');
			check('it says that all arrived before the last one', !seen.has('Chegou ao PC') && !seen.has('A enviar para a consola'), [...seen]);
			check('it does not say that all arrived', text('status') === 'Chegou ao PC', text('status'));
			check('the rows of a few files do not move', moved > 0);
			await pass(5000); moved = 0; sent.done = 0;
			choose(...Array.from({ length: 20 }, (_, i) => i + '.jpg')); await pass(1000); drawn = 0; await pass(10000);
			check('an upload asks for every frame', drawn < 10 * 35, drawn / 10 + ' a second');
			await pass(25000);
			check('not all of the many files went', sent.done === 20, sent.done);
			check('each of many files moves its row', moved === 0, moved);
			for (const [said, shown] of [['not enough free space on this PC', 'não há espaço livre suficiente no PC'], ['pairing needed', 'é preciso emparelhar outra vez'], ['no incoming folder set', 'o PC não tem pasta para receber ficheiros']]) {
				pc.refuse = said; choose('d.pkg'); await pass(2000);
				check('a refusal is not in the language of the phone', text('transfers').includes('Falhou: ' + shown), text('transfers'));
			}
			// A fault of the page itself, before a file goes and while the answer is drawn: the sets after it still go.
			pc.refuse = ''; await pass(9000);
			for (const [how, spoil] of [['starts', (fault) => { XMLHttpRequest.prototype.setRequestHeader = fault; }], ['ends', (fault) => { JSON.parse = fault; }]]) {
				const head = XMLHttpRequest.prototype.setRequestHeader, read = JSON.parse; let faults = 0;
				sent.done = 0; pc.fault = true; spoil(() => { ++faults; XMLHttpRequest.prototype.setRequestHeader = head; JSON.parse = read; return how === 'ends' ? null : undefined.planted; });
				choose(...Array.from({ length: 9 }, (_, i) => i + '.pkg')); choose('b.pkg', 'c.pkg'); await pass(20000);
				pc.fault = false;
				check('a fault as a set ' + how + ' was not planted', faults === 1, faults);
				check('a set that breaks as it ' + how + ' stops the next one', sent.done === (how === 'ends' ? 11 : 2) && sent.now === 0, sent.done + ' done');
				check('a set that broke is still told as under way', text('status') === 'Tudo pronto' || text('status') === 'Chegou ao PC' || text('status') === 'A enviar para a consola', text('status') + ', ' + text('status-more'));
				choose('d.pkg'); await pass(1000);
				check('the files of a set that broke are still counted', text('status-more') === 'd.pkg', text('status-more')); await pass(8000);
			}
			const there = (n) => { pc.uploads = Array.from({ length: n }, (_, i) => ({ id: 'n' + n + '-' + i, name: i + '.jpg', folder: false, files: 1, bytes: 1, hasPkg: false })); return pass(1500); };
			await there(40); moved = 0; await there(41);
			check('each row of a long list moves', moved === 0, moved);
			// The session ended while the files were being chosen: none is sent, and the page says why.
			sent.done = 0; pc.paired = false; choose('e.pkg', 'f.pkg'); await pass(3000);
			check('files go to a PC that no longer knows this phone', sent.done === 0 && sent.now === 0, sent.done);
			check('a session that ended is not told', !document.getElementById('login').hidden && text('login-error') === 'Este telemóvel já não está emparelhado.', text('login-error'));
		},
		async low() {
			const state = document.getElementById('status').getBoundingClientRect(), dock = document.getElementById('dock').getBoundingClientRect();
			check('the window is not a phone on its side', innerHeight > 300 && innerHeight <= 430, innerWidth + 'x' + innerHeight);
			check('the state is behind the buttons', state.height > 0 && state.bottom <= dock.top, state.bottom + ' of ' + dock.top);
			pc.uploads = [{ id: 'f', name: 'a.pkg', folder: false, files: 1, bytes: 1, hasPkg: true }]; document.getElementById('tab-2').click(); await pass(2000);
			document.querySelector('#uploads input').click(); await pass(1000);
			const node = document.getElementById('send-box'); for (const spring of node.getAnimations()) spring.finish(); // it runs in the browser's own time
			const box = node.getBoundingClientRect();
			check('the buttons for a chosen file cover the page', box.height > 0 && box.height < innerHeight / 3, box.height + ' of ' + innerHeight);
			check('the buttons for a chosen file do not fit', [...document.querySelectorAll('#send-box .pair button')].every((b) => { const r = b.getBoundingClientRect(); return r.width >= 90 && r.left >= box.left && r.right <= box.right && r.bottom <= innerHeight; }));
		},
	};
	addEventListener('load', async () => {
		try {
			// The browser lays the page out in its own time, and the icon has to be read.
			await document.querySelector('.brand img').decode();
			for (let i = 0; i < 8; ++i) { await new Promise(frameNow); await real(30); await pass(100); }
			check('the page did not open', name === 'login' || !document.getElementById('app').hidden && canvas().width > 300, canvas().width);
			if (!failed.length) await CHECKS[name]();
		} catch (error) { failed.push(String(error && error.stack || error)); }
		await real(50); // a refusal of the Content-Security-Policy is told a little later
		const out = new Real(); out.open('POST', '/result'); out.send(JSON.stringify(failed));
	});
})();
"""


def policy():
    """The Content-Security-Policy the PC sends, with a pass for PAGE."""
    source = re.search(r'"Content-Security-Policy: ((?:[^"]|"\s*")*?)\\r\\n"', SERVER.read_text("utf-8"))
    return re.sub(r'"\s*"', "", source[1]).replace("script-src 'self'", "script-src 'self' 'nonce-check'")


def languages():
    """What is wrong with the table of texts, as a list of sentences."""
    source = (WEB / "app.js").read_text("utf-8")
    table = source.split("const WORDS = {", 1)[1].split("\n\t};", 1)[0]
    words, bad = {}, []
    for key, texts in re.findall(r"([\w'-]+): \[(.*?)\](?=,|$)", table, re.M):
        words[key.strip("'")] = re.findall(r"'((?:[^'\\]|\\.)*)'", texts)
    for key, texts in words.items():
        if len(texts) != 2 or not all(texts):
            bad.append(f"{key} is not in both languages")
        elif len({tuple(sorted(re.findall(r"\{\w+\}", text))) for text in texts}) != 1:
            bad.append(f"{key} does not tell the same in both languages")
    used = re.findall(r"\bsay\('([\w-]+)'[,)]", source) + re.findall(r'data-t="([\w-]+)"', (WEB / "index.html").read_text("utf-8"))
    return bad + [f"{key} has no text" for key in sorted(set(used) - set(words))]


def run(browser, name, *flags):
    """What went wrong in one check, as a list of sentences."""
    answer = []
    csp = policy()
    told = threading.Event()

    class Page(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            if self.path == "/":
                html = (WEB / "index.html").read_text("utf-8")
                body, kind = html.replace("<script ", f"<script nonce=\"check\">{PAGE}</script>\n<script ", 1).encode(), "text/html"
            elif self.path in FILES:
                path, kind = FILES[self.path]
                body = path.read_bytes()
            else:
                self.send_error(404)
                return
            self.send_response(200)
            self.send_header("Content-Type", kind)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Content-Security-Policy", csp)
            self.end_headers()
            self.wfile.write(body)

        def do_POST(self):
            answer.extend(json.loads(self.rfile.read(int(self.headers["Content-Length"]))))
            self.send_response(204)
            self.end_headers()
            told.set()

        def log_message(self, *args):
            pass

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Page)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as profile:
        window = subprocess.Popen(
            [browser, "--headless=new", "--no-sandbox", "--disable-gpu", "--disable-dev-shm-usage", "--no-first-run",
             "--no-proxy-server", "--window-size=500,900", "--force-device-scale-factor=2", f"--user-data-dir={profile}",
             *flags, f"http://127.0.0.1:{server.server_address[1]}/#{name}"],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            end = time.monotonic() + 120
            while not told.wait(0.5):
                if window.poll() is not None:
                    answer.append(f"the browser ended by itself, with code {window.returncode}")
                    break
                if time.monotonic() > end:
                    answer.append("the browser gave no answer in 120 s")
                    break
        finally:
            window.kill()
            window.wait()
            server.shutdown()
    return answer


def main():
    browser = next(filter(None, map(shutil.which, BROWSERS)), None)
    if not browser:
        sys.exit("No Chrome or Chromium to open the phone page with.")
    bad = 0

    def tell(name, failed):
        nonlocal bad
        print(f"{'FAILED' if failed else 'ok':6}  {name}")
        for sentence in failed:
            print("        " + sentence)
        bad += bool(failed)

    tell("languages", languages())
    checks = (("steady",), ("slow",), ("calm", "--force-prefers-reduced-motion"), ("unseen",), ("silent",), ("login",),
              ("words",), ("uploads",), ("low", "--window-size=667,560"), ("themes",), ("scene",), ("scene-slow",), ("scene-heavy",), ("scene-rest",),
              ("scene-calm", "--force-prefers-reduced-motion"))
    with concurrent.futures.ThreadPoolExecutor(3) as several:  # each in a browser of its own, with its own clock
        for (name, *_), failed in zip(checks, several.map(lambda one: run(browser, *one), checks)):
            tell(name, failed)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
