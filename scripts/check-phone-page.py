#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Opens the phone page in a real browser and checks its picture of lights.

- A phone that cannot keep up gets a coarser picture by itself, and one that
  keeps up, or that draws 30 a second to save battery, does not.
- With the phone's "reduce motion" on, nothing moves, and what the PC says is
  still drawn.

The browser is Chrome or Chromium without a window. The page's clock and its
frames are given by PAGE below, so a minute takes a moment and a busy computer
changes nothing. No browser is an error: a check that skips itself says nothing.
"""
import http.server
import json
import pathlib
import shutil
import subprocess
import sys
import tempfile
import threading

ROOT = pathlib.Path(__file__).resolve().parent.parent
WEB = ROOT / "src/orbislink/http/web"
FILES = {
    "/app.js": (WEB / "app.js", "text/javascript"),
    "/app.css": (WEB / "app.css", "text/css"),
    "/icon.svg": (ROOT / "branding/logo/orbislink.svg", "image/svg+xml"),
}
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
	const job = (percent) => ({ id: 'a', title: 'Jogo de Exemplo', state: 'sending', stateLabel: 'Sending', percent, sizeText: '4 GB / 10 GB', speedText: '90.0 MB/s', etaText: '60 s', message: '', install: true, active: true });
	const pc = { percent: 40, state: () => ({ app: { console: { name: 'Sala PS4', address: '192.0.2.10' }, services: { remotePlay: { state: 'available' }, ftp: { state: 'available' }, installer: { state: 'available' } }, canUseFtp: true, queue: pc.percent === null ? [] : [job(pc.percent)], history: [] }, uploads: [], maxUploadBytes: 1e9 }) };
	window.fetch = async (path) => ({ status: 200, json: async () => path === '/api/session' ? { csrf: 'example' } : pc.state() });

	const failed = [];
	const check = (what, good, found) => { if (!good) failed.push(what + (found === undefined ? '' : ' (' + found + ')')); };
	const canvas = () => document.getElementById('field');
	const picture = () => { const c = canvas(); return Array.from(c.getContext('2d').getImageData(0, 0, c.width, c.height).data); };
	// The browser itself may round a colour the other way once: two levels of 255 are not a change.
	const same = (a, b) => a.length === b.length && a.every((v, i) => Math.abs(v - b[i]) <= 2);
	// The blue and violet of the scenes: neither the green of the services nor the white of the figures.
	const bright = (p) => { let n = 0; for (let i = 0; i < p.length; i += 4) if (p[i + 2] > 150 && p[i + 2] > p[i] + 60 && p[i + 2] > p[i + 1] + 20) ++n; return n; };
	const tap = () => { const b = canvas().getBoundingClientRect(); document.getElementById('app-stage').dispatchEvent(new PointerEvent('pointerdown', { bubbles: true, clientX: b.left + b.width / 2, clientY: b.top + b.height / 3 })); };

	const CHECKS = {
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
			check('the coarser picture has another place on the page', after.width === box.width && after.height === box.height);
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
	};
	addEventListener('load', async () => {
		const name = location.hash.slice(1);
		try {
			// The browser lays the page out in its own time, and the icon has to be read.
			await document.querySelector('.brand img').decode();
			for (let i = 0; i < 8; ++i) { await new Promise(frameNow); await real(30); await pass(100); }
			check('the page did not open', !document.getElementById('app').hidden && canvas().width > 300, canvas().width);
			if (!failed.length) await CHECKS[name]();
		} catch (error) { failed.push(String(error && error.stack || error)); }
		const out = new XMLHttpRequest(); out.open('POST', '/result'); out.send(JSON.stringify(failed));
	});
})();
"""


def run(browser, name, *flags):
    """What went wrong in one check, as a list of sentences."""
    answer = []
    told = threading.Event()

    class Page(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            if self.path == "/":
                html = (WEB / "index.html").read_text("utf-8")
                body, kind = html.replace("<script ", f"<script>{PAGE}</script>\n<script ", 1).encode(), "text/html"
            elif self.path in FILES:
                path, kind = FILES[self.path]
                body = path.read_bytes()
            else:
                self.send_error(404)
                return
            self.send_response(200)
            self.send_header("Content-Type", kind)
            self.send_header("Content-Length", str(len(body)))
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
            if not told.wait(120):
                answer.append("the browser gave no answer in 120 s")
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
    for name, flags in (("steady", ()), ("slow", ()), ("calm", ("--force-prefers-reduced-motion",))):
        failed = run(browser, name, *flags)
        print(f"{'FAILED' if failed else 'ok':6}  {name}")
        for sentence in failed:
            print("        " + sentence)
        bad += bool(failed)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
