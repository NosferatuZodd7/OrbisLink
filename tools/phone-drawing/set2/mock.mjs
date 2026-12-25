// node mock.mjs <web dir>: the page with the real server's headers and a pretend PC. GET /__scene?name=<scene> changes what it shows.
import http from 'node:http'; import fs from 'node:fs'; import path from 'node:path'; import './sim.js'; import './covers.js'; import './scenes.js';
export function serve(dir) {
	const sim = makeSim(() => Date.now()); const slow = { ms: 0 };
	const types = { '.html': 'text/html; charset=utf-8', '.js': 'text/javascript; charset=utf-8', '.css': 'text/css; charset=utf-8', '.svg': 'image/svg+xml' };
	const server = http.createServer((q, r) => {
		const head = { 'Cache-Control': 'no-store', 'X-Content-Type-Options': 'nosniff', 'Connection': 'close', 'Content-Security-Policy': "default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self' data:; connect-src 'self'; form-action 'none'; frame-ancestors 'none'; base-uri 'none'" };
		const u = new URL(q.url, 'http://x');
		if (u.pathname === '/__scene') { sim.set(u.searchParams.get('name')); slow.ms = +(u.searchParams.get('slow') || 0); r.end('ok'); return; }
		if (u.pathname === '/api/library/cover') { const [art, tone] = u.searchParams.get('v').split('~'); slow.covers = (slow.covers || 0) + 1; r.writeHead(200, { ...head, 'Cache-Control': 'private, max-age=31536000, immutable', 'Content-Type': 'image/svg+xml' }); r.end(cover(art, +tone)); return; }
		if (slow.gone) { q.socket.destroy(); return; }
		if (/^\/api\/captures\/(small|file)$/.test(u.pathname)) { const n = +u.searchParams.get('id').slice(1), one = sim.api('GET', '/api/captures').data.items[n], [kind, v] = one.art.split('~'); slow.shots = (slow.shots || 0) + 1; if (u.pathname.endsWith('small') && n >= (slow.hold ?? 1e9)) return; r.writeHead(200, { ...head, 'Content-Type': 'image/svg+xml' }); r.end(scene(kind, v)); return; }
		if (u.pathname.startsWith('/api/')) {
			let size = 0; const chunks = []; q.on('data', (c) => { size += c.length; if (size < 65536) chunks.push(c); });
			q.on('end', () => { let body = {}; if (u.pathname === '/api/upload') body = { size }; else try { body = JSON.parse(Buffer.concat(chunks)); } catch { /* none */ }
				const a = sim.api(q.method, q.url, body); setTimeout(() => { r.writeHead(a.status, { ...head, 'Content-Type': 'application/json' }); r.end(JSON.stringify(a.data)); }, u.pathname === '/api/upload' ? slow.ms : 0); });
			return;
		}
		const f = path.join(dir, u.pathname === '/' ? 'index.html' : path.basename(u.pathname));
		if (!fs.existsSync(f)) { r.writeHead(404, head); r.end(); return; }
		r.writeHead(200, { ...head, 'Content-Type': types[path.extname(f)] || 'application/octet-stream' }); r.end(fs.readFileSync(f));
	});
	return new Promise((ok) => server.listen(0, '127.0.0.1', () => ok({ port: server.address().port, sim, slow, close: () => server.close() })));
}
if (process.argv[1].endsWith('mock.mjs')) { const s = await serve(process.argv[2]); console.log('http://127.0.0.1:' + s.port + '/'); }
