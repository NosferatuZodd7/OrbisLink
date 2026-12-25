// What the PC would answer, with example data that moves. Used by mock.mjs (Node) and inside the previews (browser).
(function (root) {
	const G = 1073741824, M = 1048576;
	// title, title ID, what it is, version, size, cover, more
	const SHELF = [
		['Andorinha de Lata', 'CUSA00011', 'game', '', 6.8 * G, 'andorinha', { installed: true }],
		['Cartas ao Farol', 'SLES00012', 'ps2', '', 2.9 * G, 'cartas'],
		['Ilha de Papelão', 'CUSA00013', 'game', '', 11.6 * G, 'ilha'],
		['Jogo de Exemplo', 'CUSA00000', 'game', '', 38.4 * G, 'exemplo'],
		['Jogo de Exemplo', 'CUSA00000', 'update', '1.08', 2.1 * G, 'exemplo'],
		['Jogo de Exemplo: Montanhas do Norte', 'CUSA00000', 'addon', '', 1.3 * G, 'exemplo', { tone: -24 }],
		['Jogo de Exemplo: Trajes de Inverno', 'CUSA00000', 'addon', '', 640 * M, 'exemplo', { tone: -60 }],
		['Meia-Volta em Órbita', 'CUSA00014', 'game', '', 21.7 * G, 'meia', { installed: true }],
		['Névoa Baixa', 'SLES00015', 'ps1', '', 612 * M, ''],
		['O Relojoeiro de Sal', 'CUSA00016', 'game', '', 14.2 * G, 'relogio'],
		['O Relojoeiro de Sal', 'CUSA00016', 'update', '1.02', 486 * M, 'relogio'],
		['Pista de Néon Frio', 'CUSA00017', 'game', '', 29.3 * G, 'pista', { installed: true }],
		['Rali das Dunas Azuis', 'SLES00018', 'ps2', '', 3.6 * G, 'rali', { installed: true }],
		['Sopro de Granito', 'CUSA00019', 'game', '', 47.9 * G, 'granito'],
		['Torneio de Berlindes', 'CUSA00020', 'game', '', 3.4 * G, 'torneio'],
		['Última Carruagem', 'CUSA00021', 'game', '', 18.5 * G, 'carruagem'],
		['Vale dos Relógios', 'CUSA00022', 'game', '', 25.1 * G, 'vale', { installed: true }],
		['Vale dos Relógios', 'CUSA00022', 'update', '1.11', 3.2 * G, 'vale'],
		['Vale sem Nome', 'PPSA00023', 'game', '', 62.4 * G, 'nevoa', { ps5: true }],
		['Xadrez do Vento', 'CUSA00024', 'game', '', 1.9 * G, 'xadrez'],
		['Bairro Suspenso', 'CUSA00025', 'archive', '', 33.8 * G, 'bairro', { format: '.rar' }],
		['Dunas em Verso', 'CUSA00026', 'archive', '', 8.7 * G, 'rali', { format: '.zip', tone: 160 }],
		['Sal e Poeira', 'CUSA00027', 'parts', '', 41.3 * G, 'granito', { count: 6, tone: 90 }],
	];
	const ON_PS4 = [
		['Bairro Suspenso', 'CUSA00025', 'game', '', 33.8 * G, 'bairro', { installed: true }],
		['Ilha de Papelão', 'CUSA00013', 'game', '', 11.6 * G, 'ilha'],
		['Torneio de Berlindes', 'CUSA00020', 'game', '', 3.4 * G, 'torneio', { installed: true }],
		['Torneio de Berlindes', 'CUSA00020', 'update', '1.03', 214 * M, 'torneio', { installed: true }],
		['Última Carruagem', 'CUSA00021', 'addon', '', 920 * M, 'carruagem', { tone: -18 }],
		['Vale sem Nome', 'PPSA00023', 'game', '', 62.4 * G, 'nevoa', { ps5: true }],
	];
	const THERE = [
		['Bairro Suspenso', 'CUSA00025', 'game', '', 33.8 * G, 'bairro', { installed: true }],
		['Jogo de Exemplo', 'PPSA00000', 'game', '', 52.6 * G, 'exemplo', { ps5: true, installed: true }],
		['Jogo de Exemplo', 'PPSA00000', 'update', '1.004', 4.8 * G, 'exemplo', { ps5: true }],
		['Torneio de Berlindes', 'CUSA00020', 'game', '', 3.4 * G, 'torneio'],
		['Última Carruagem', 'CUSA00021', 'addon', '', 920 * M, 'carruagem', { tone: -18 }],
		['Vale sem Nome', 'PPSA00023', 'game', '', 62.4 * G, 'nevoa', { ps5: true, installed: true }],
	];
	const RANKS = { game: 0, ps1: 0, ps2: 0, update: 1, addon: 2 };
	function list(place, scene) {
		const ps5 = scene.includes('ps5'), away = (type) => type === 'archive' || type === 'parts';
		let rows = place === 'pc' ? SHELF : ps5 ? THERE : ON_PS4;
		if (scene === 'lib-1000' && place === 'pc') rows = Array.from({ length: 1000 }, (_, i) => { const r = SHELF[i % 20], n = Math.floor(i / 20) + 1; return [r[0] + (n > 1 ? ' ' + n : ''), r[1].slice(0, 4) + String(10000 + i), ...r.slice(2, 6), { ...r[6], tone: n > 1 ? n * 47 % 360 : (r[6] || {}).tone }]; });
		if (/empty/.test(scene) && place === 'pc') rows = [];
		return rows.map(([title, titleId, type, version, bytes, cover, more = {}], i) => ({ id: place + i, title, titleId, type, version, bytes: Math.round(bytes), cover: cover ? cover + '~' + (more.tone || 0) : '', installed: !!more.installed, format: more.format, count: more.count,
			way: away(type) ? 'app' : place === 'console' && !ps5 ? '' : more.ps5 && !ps5 ? '' : type === 'ps1' || type === 'ps2' ? 'convert' : 'install', why: more.ps5 && !ps5 ? 'onlyPs5' : '' }))
			.sort((a, b) => a.title.split(':')[0].localeCompare(b.title.split(':')[0], 'pt', { numeric: true }) || (RANKS[a.type] || 0) - (RANKS[b.type] || 0));
	}
	root.makeSim = function (now) {
		let t0 = now(), scene = 'busy', paired = false, wrong = 0, seq = 0;
		let queue = [], history = [], uploads = [], paused = false, sentAt = 0;
		const GB = 1073741824, MB = 1048576;
		const labels = { pending: 'Pending', sending: 'Sending', installing: 'Installing', completed: 'Done', error: 'Error', cancelled: 'Cancelled' };
		const task = (title, titleId, state, total, done, install, message) => ({ id: 't' + (++seq), title, titleId, state, total, done, install, message: message || '', at: now() });
		const up = (name, bytes, hasPkg, files) => ({ id: 'u' + (++seq), name, folder: !!files, bytes, files: files || 1, hasPkg });
		function set(name) {
			scene = name; t0 = now(); paused = false; wrong = 0; queue = []; history = []; uploads = [];
			paired = !/^login/.test(name);
			if (name === 'busy' || name === 'paused' || name === 'full') {
				queue = [task('Jogo de Exemplo', 'CUSA00000', 'sending', 38.4 * GB, 14.2 * GB, true), task('Jogo de Exemplo — Update 1.08', 'CUSA00000', 'pending', 2.1 * GB, 0, true), task('capturas-de-exemplo.zip', '', 'pending', 312 * MB, 0, false)];
				paused = name === 'paused';
			}
			if (name === 'convert') queue = [Object.assign(task('Cartas ao Farol', 'SLES00012', 'converting', 2.9 * GB, 1.68 * GB, true), { convert: true }), Object.assign(task('Névoa Baixa', 'SLES00015', 'pending', 612 * MB, 0, true), { convert: true })];
			if (name === 'convert') history = [task('Torneio de Berlindes', 'CUSA00020', 'completed', 3.4 * GB, 3.4 * GB, true)];
			if (name === 'fetching') queue = [Object.assign(task('Cartas ao Farol', 'SLES00012', 'fetching', 109 * MB, 14 * MB, true), { convert: true, disc: 2.9 * GB })];
			if (name === 'installing') queue = [task('Outro Jogo de Exemplo', 'PPSA00000', 'installing', 61 * GB, 40 * GB, true)];
			if (name === 'busy' || name === 'received' || name === 'full') uploads = [up('Jogo de Exemplo.pkg', 4.7 * GB, true), up('Um nome de ficheiro mesmo muito comprido para ver como a linha se porta num ecra pequeno.pkg', 812 * MB, true), up('capturas-de-exemplo', 96 * MB, false, 42)];
			if (name === 'busy' || name === 'finished' || name === 'full') history = [task('Homebrew de Exemplo', 'PPSA99999', 'completed', 48 * MB, 48 * MB, true), task('Tema de Exemplo', '', 'error', 12 * MB, 3 * MB, false, 'The console did not answer. Check that it is on.'), task('Pacote de Exemplo', 'CUSA00000', 'cancelled', 1.2 * GB, 0.3 * GB, true)];
		}
		const size = (n) => n >= GB ? (n / GB).toFixed(1) + ' GB' : n >= MB ? (n / MB).toFixed(1) + ' MB' : Math.round(n / 1024) + ' KB';
		function step() {
			const active = queue.find((x) => ['sending', 'fetching', 'converting', 'installing'].includes(x.state));
			if (!paused && !active && queue.length) { queue[0].state = queue[0].convert ? 'converting' : 'sending'; queue[0].at = now(); }
			if (active && (!paused || ['fetching', 'converting'].includes(active.state))) {
				const s = (now() - active.at) / 1000; active.at = now(); active.speed = active.state === 'installing' ? 0 : active.state !== 'sending' ? (active.state === 'fetching' ? 9 : 38) * MB + 4 * MB * Math.sin(now() / 1700) : 92 * MB + 14 * MB * Math.sin(now() / 1700);
				active.done = Math.min(active.total, active.done + s * (active.state === 'installing' ? 300 * MB : active.state !== 'sending' ? active.speed : active.speed * 6));
				if (active.done >= active.total && active.state === 'fetching') { Object.assign(active, { state: 'converting', total: active.disc, done: 0 }); }
				else if (active.done >= active.total && active.convert && active.state !== 'installing') { active.state = active.state === 'converting' ? 'sending' : 'installing'; active.done = 0; }
				else if (active.done >= active.total) { active.state = 'completed'; queue.splice(queue.indexOf(active), 1); history.unshift(active); }
			}
		}
		function row(x) {
			const left = x.speed ? Math.max(1, Math.round((x.total - x.done) / (x.speed * (x.state === 'sending' ? 6 : 1)))) : 0;
			return { id: x.id, title: x.title, titleId: x.titleId, state: x.state, stateLabel: labels[x.state], percent: x.state === 'pending' ? 0 : 100 * x.done / x.total,
				convert: !!x.convert,
				sizeText: ['sending', 'fetching', 'converting'].includes(x.state) ? size(x.done) + ' / ' + size(x.total) : size(x.total), speedText: ['sending', 'fetching', 'converting'].includes(x.state) && (!paused || x.state !== 'sending') && x.speed ? size(x.speed) + '/s' : '',
				etaText: ['sending', 'fetching', 'converting'].includes(x.state) && (!paused || x.state !== 'sending') && left ? (left > 59 ? Math.floor(left / 60) + ' min ' + left % 60 + ' s' : left + ' s') : '', message: x.message, install: x.install, active: ['sending', 'fetching', 'converting', 'installing'].includes(x.state) };
		}
		function state() {
			step();
			const on = scene !== 'offline' && scene !== 'none';
			const svc = scene === 'none' ? ['unknown', 'unknown', 'unknown'] : scene === 'checking' ? ['checking', 'checking', 'checking'] : on ? ['available', 'available', scene === 'received' ? 'unavailable' : 'available'] : ['unavailable', 'unavailable', 'unavailable'];
			return { app: { console: scene === 'none' ? { name: '', address: '' } : scene.includes('ps5') ? { id: 'c2', type: 'ps5', name: 'Quarto PS5', address: '192.0.2.11' } : { id: 'c1', type: 'ps4', name: 'Sala PS4', address: '192.0.2.10' },
				services: { remotePlay: { state: svc[0], hint: '' }, ftp: { state: svc[1], hint: '' }, installer: { state: svc[2], hint: svc[2] === 'unavailable' ? 'The installer does not answer' : '' } },
				canUseFtp: on, queuePaused: paused, pauseReason: paused ? 'Paused from this phone' : '', waitingForInstaller: false, uploadDirectory: '/data/pkg/', statusMessage: '', queue: queue.map(row), history: history.map(row) },
				library: { folders: /empty/.test(scene) ? 0 : 2, rev: { pc: 1, console: 1 }, emulator: !/first|fetching/.test(scene), counts: { pc: list('pc', scene).length, console: list('console', scene).length } },
				uploads: uploads.slice(), maxUploadBytes: 64 * GB, expiresIn: 3600 };
		}
		// -> { status, data }
		function api(method, path, body) {
			const p = path.split('?')[0];
			if (p === '/api/login') {
				if (scene === 'login-locked') return { status: 429, data: { error: 'locked', retryAfter: 28 } };
				if (body && /^0+$/.test(body.code)) { ++wrong; return wrong > 4 ? { status: 429, data: { error: 'locked', retryAfter: 30 } } : { status: 401, data: { error: 'wrong code', attemptsLeft: 5 - wrong } }; }
				if (/^login/.test(scene)) set('busy'); paired = true; return { status: 200, data: { csrf: 'example' } };
			}
			if (!paired) return { status: 401, data: { error: 'not paired' } };
			// Every connection taken: whatever is tapped or sent is refused, only looking still works.
			if (scene === 'full' && !['/api/session', '/api/state'].includes(p)) return { status: 503, data: { error: 'too many connections' } };
			if (p === '/api/session') return { status: 200, data: { csrf: 'example' } };
			if (p === '/api/logout') { set('login'); return { status: 200, data: {} }; }
			if (p === '/api/state') return { status: 200, data: state() };
			if (p === '/api/library') return { status: 200, data: { items: list(new URLSearchParams(path.split('?')[1]).get('place'), scene) } };
			if (p === '/api/library/install') {
				const all = list(body.place, scene), picked = body.ids.map((id) => all.find((x) => x.id === id)).filter(Boolean), made = picked.find((x) => x.titleId === 'SLES00012');
				if (made && !body.answers['converted:' + made.id]) return { status: 409, data: { ask: { id: 'converted:' + made.id, kind: 'converted', item: made.id, first: 'reuse' } } };
				picked.forEach((x) => queue.push(Object.assign(task(x.title, x.titleId, 'pending', x.bytes, 0, true), { convert: x.way === 'convert' && body.answers['converted:' + x.id] !== 'reuse' })));
				return { status: 202, data: { queued: picked.length } };
			}
			if (p === '/api/queue') {
				if (body.action === 'pause') paused = true;
				if (body.action === 'resume') { paused = false; queue.forEach((x) => { x.at = now(); }); }
				const i = queue.findIndex((x) => x.id === body.id), h = history.findIndex((x) => x.id === body.id);
				if (body.action === 'cancel' && i >= 0) { const x = queue.splice(i, 1)[0]; x.state = 'cancelled'; history.unshift(x); }
				if (body.action === 'retry' && h >= 0) { const x = history.splice(h, 1)[0]; x.state = 'pending'; x.message = ''; x.done = 0; queue.push(x); }
				return { status: 200, data: {} };
			}
			if (p === '/api/send') {
				const picked = uploads.filter((u) => body.ids.includes(u.id));
				picked.forEach((u) => { queue.push(task(u.name.replace(/\.pkg$/, ''), '', 'pending', u.bytes, 0, body.target === 'install')); });
				return { status: 202, data: { queued: picked.length } };
			}
			if (p === '/api/upload') {
				const q = new URLSearchParams(path.split('?')[1]), name = q.get('path').split('/')[0];
				uploads.unshift(up(name, body.size, /\.pkg$/i.test(q.get('path')))); return { status: 201, data: { name, bytes: body.size, renamed: false } };
			}
			return { status: 404, data: { error: 'not found' } };
		}
		set('busy');
		return { set, api, scene: () => scene };
	};
})(typeof window === 'undefined' ? globalThis : window);
