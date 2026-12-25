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
		['Jogo de Exemplo', 'CUSA00000', 'update', '1.05', 1.9 * G, 'exemplo'],
		['Ponte de Vidro', 'CUSA00028', 'update', '1.04', 742 * M, 'andorinha', { tone: 150 }],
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
	const job = (id, console, title, op, state, percent, from, message) => ({ id, console, title, op, state, percent, from, message });
	const OTHERS = {
		other: () => ({ older: true, jobs: [job('o1', 'c1', 'Ilha de Papelão', 'install', 'running', 64, 'Tv'), job('o2', 'c1', 'Última Carruagem', 'send', 'silent', 31, 'PhoneTv'), job('o3', 'c1', 'Torneio de Berlindes', 'install', 'done', 100, 'OtherPc'), job('o4', 'c1', 'Vale dos Relógios', 'install', 'error', 88, 'PhoneTv', 'Not enough space on the console')] }),
		several: () => ({ noFtp: ['c3'], jobs: [job('o1', 'c2', 'Torneio de Berlindes', 'install', 'running', 64, 'Tv'), job('o2', 'c1', 'Última Carruagem', 'send', 'silent', 31, 'PhoneTv'), job('o3', 'c4', 'Ilha de Papelão', 'install', 'done', 100, 'OtherPc'), job('o4', 'c1', 'Vale dos Relógios', 'uninstall', 'done', 100, 'Tv')] }),
	};
	const RANKS = { game: 0, ps1: 0, ps2: 0, update: 1, addon: 2 };
	function list(place, scene, ps5) {
		const away = (type) => type === 'archive' || type === 'parts';
		let rows = place === 'pc' ? SHELF : ps5 ? THERE : ON_PS4;
		if (scene === 'lib-1000' && place === 'pc') rows = Array.from({ length: 1000 }, (_, i) => { const r = SHELF[i % 20], n = Math.floor(i / 20) + 1; return [r[0] + (n > 1 ? ' ' + n : ''), r[1].slice(0, 4) + String(10000 + i), ...r.slice(2, 6), { ...r[6], tone: n > 1 ? n * 47 % 360 : (r[6] || {}).tone }]; });
		if (/empty/.test(scene) && place === 'pc') rows = [];
		return rows.map(([title, titleId, type, version, bytes, cover, more = {}], i) => ({ id: place + i, title, titleId, type, version, bytes: Math.round(bytes), cover: cover ? cover + '~' + (more.tone || 0) : '', installed: !!more.installed, format: more.format, count: more.count,
			way: away(type) ? 'app' : place === 'console' && !ps5 ? '' : more.ps5 && !ps5 ? '' : type === 'ps1' || type === 'ps2' ? 'convert' : 'install', why: more.ps5 && !ps5 ? 'onlyPs5' : '' }))
			.sort((a, b) => a.title.split(':')[0].localeCompare(b.title.split(':')[0], 'pt', { numeric: true }) || (RANKS[a.type] || 0) - (RANKS[b.type] || 0));
	}
	// What each console has, by title ID and what it is: one truth for both lists, the sheet and what is refused.
	const HAS = {
		c1: ['CUSA00011/game', 'CUSA00014/game', 'CUSA00017/game', 'SLES00018/ps2', 'CUSA00022/game', 'CUSA00020/game', 'CUSA00020/update1.03', 'CUSA00025/game'],
		c2: ['PPSA00000/game', 'CUSA00025/game', 'PPSA00023/game'], c3: [], c4: ['CUSA00000/game', 'CUSA00000/update1.08'], c5: [],
	};
	const keyOf = (x) => x.titleId + '/' + x.type + (x.type === 'update' ? x.version : x.type === 'addon' ? x.title : '');
	// The consoles of set 2: two with the same name, one without a name, one that is off.
	const UNITS = [
		{ id: 'c1', type: 'ps4', name: 'Sala PS4', address: '192.0.2.10', on: true, firmware: '9.00', free: 212 * G, picked: true },
		{ id: 'c2', type: 'ps5', name: 'Quarto PS5', address: '192.0.2.11', on: true, firmware: '7.61', picked: true },
		{ id: 'c3', type: 'ps4', name: 'Sala PS4', address: '192.0.2.12', on: true, firmware: '9.00', free: 4 * G },
		{ id: 'c4', type: 'ps4', name: '', address: '192.0.2.13', on: true, firmware: '11.00', free: 96 * G },
		{ id: 'c5', type: 'ps5', name: 'Escritório PS5', address: '192.0.2.14', on: false, firmware: '', why: 'off' },
	];
	// Captures, newest first: day, time, game, place drawn, how many; a v is a video.
	const SHOTS = [
		[0, '21:47', 'Jogo de Exemplo', 'CUSA00000', 'exemplo', 'pv'], [0, '18:20', 'Pista de Néon Frio', 'CUSA00017', 'pista', 'ppp'], [1, '23:05', 'Meia-Volta em Órbita', 'CUSA00014', 'meia', 'ppvp'],
		[1, '20:14', 'Vale dos Relógios', 'CUSA00022', 'vale', 'pp'], [4, '22:31', 'Jogo de Exemplo', 'CUSA00000', 'exemplo', 'pppppp'], [4, '19:02', 'Sopro de Granito', 'CUSA00019', 'granito', 'ppppv'], [9, '16:40', 'Ilha de Papelão', 'CUSA00013', 'ilha', 'ppppp'], [9, '15:10', 'Pista de Néon Frio', 'CUSA00017', 'pista', 'ppv'],
	];
	const MORE = ['meia', 'granito', 'vale', 'ilha', 'exemplo', 'pista'];
	function captures(scene, ps5) {
		const day = (n, t) => { const d = new Date(); d.setHours(...t.split(':'), 0, 0); return +d - n * 864e5; }, all = [];
		SHOTS.forEach(([days, time, game, titleId, art, kinds], g) => [...kinds].forEach((k, i) => { if (!ps5 || k === 'p') all.push({ art: art + '~' + (g * 7 + i + 1), kind: k === 'v' ? 'video' : 'photo', game: ps5 ? '' : game, titleId, bytes: k === 'v' ? 148 * M + i * 9 * M : (1.4 + (g * 5 + i * 3) % 9 / 10) * M, time: day(days, time) - i * 97e3, length: 180, at: 72, read: 128, jump: !/nojump/.test(scene) }); }));
		if (ps5) for (const one of all) one.bytes /= 14;
		for (let i = all.length, d = 14; i < (ps5 ? 48 : 72); ++i) { if (i % 6 === 0) ++d; const art = MORE[d % 6], row = SHELF.find((x) => x[5] === art); all.push({ art: art + '~' + i, kind: i % 13 === 0 && !ps5 ? 'video' : 'photo', game: ps5 ? '' : row[0], titleId: row[1], bytes: 1.7 * M, time: day(d, '21:10') - i % 6 * 80e3, length: 95, at: 0, read: 10 }); }
		return all.map((one, i) => ({ ...one, id: 'k' + i }));
	}
	root.makeSim = function (now) {
		let t0 = now(), scene = 'busy', paired = false, wrong = 0, seq = 0;
		let queue = [], history = [], uploads = [], paused = false, sentAt = 0;
		const GB = 1073741824, MB = 1048576;
		// The console the page shows, those on pause, and what others did that was cleared.
		let unitId = 'c1', held = new Set(), cleared = false, there = new Set();
		const has = (id, x) => (HAS[id] || []).includes(keyOf(x)) || there.has(id + '/' + keyOf(x)), waits = (id, x) => queue.some((t) => t.key === keyOf(x) && (t.console || 'c1') === id);
		const look = (place) => list(place, scene, here().type === 'ps5').map((x) => ({ ...x, installed: has(unitId, x), queued: waits(unitId, x) }));
		const here = () => UNITS.find((one) => one.id === unitId) || { name: '', address: '' };
		const labels = { pending: 'Pending', sending: 'Sending', installing: 'Installing', completed: 'Done', error: 'Error', cancelled: 'Cancelled' };
		const task = (title, titleId, state, total, done, install, message) => ({ id: 't' + (++seq), title, titleId, state, total, done, install, message: message || '', at: now() });
		// What the PC knows of a job besides its name: the game it is of, which part, its picture.
		const label = (t, x) => { const of = x || (t.key ? SHELF.map((r) => ({ title: r[0], titleId: r[1], type: r[2], version: r[3], cover: r[5] ? r[5] + '~' + ((r[6] || {}).tone || 0) : '' })).find((r) => keyOf(r) === t.key) : null); if (!of) return; const lead = [...SHELF, ...THERE, ...ON_PS4].find((r) => r[1] === of.titleId); Object.assign(t, { kind: of.type, version: of.version, game: lead[0].split(':')[0], cover: of.cover ? { id: 'x', cover: of.cover } : null }); };
		const up = (name, bytes, hasPkg, files) => ({ id: 'u' + (++seq), name, folder: !!files, bytes, files: files || 1, hasPkg });
		function set(name, ask) {
			scene = name; unitId = ask && !/^(cap|tv|offline|login)/.test(name) ? '' : /ps5|^tv/.test(name) ? 'c2' : 'c1'; held = new Set(/several/.test(name) ? ['c3'] : []); cleared = false; there = new Set(); t0 = now(); paused = false; wrong = 0; queue = []; history = []; uploads = [];
			paired = !/^login/.test(name);
			if (name === 'busy' || name === 'paused' || name === 'full') {
				queue = [task('Jogo de Exemplo', 'CUSA00000', 'sending', 38.4 * GB, 14.2 * GB, true), task('Jogo de Exemplo — Update 1.08', 'CUSA00000', 'pending', 2.1 * GB, 0, true), task('capturas-de-exemplo.zip', '', 'pending', 312 * MB, 0, false)];
				paused = name === 'paused';
			}
			const for_ = (id, t, more) => Object.assign(t, { console: id }, more);
			if (/^other/.test(name)) queue = [for_('c1', task('Jogo de Exemplo', 'CUSA00000', 'installing', 38.4 * GB, 14.2 * GB, true))];
			if (/^several/.test(name)) queue = [for_('c1', task('Jogo de Exemplo', 'CUSA00000', 'sending', 38.4 * GB, 14.2 * GB, true), { set: 's1' }), for_('c2', task('Jogo de Exemplo', 'CUSA00000', 'installing', 38.4 * GB, 31.1 * GB, true), { set: 's1' }), for_('c3', task('Vale dos Relógios', 'CUSA00022', 'pending', 25.1 * GB, 0, true), { paused: true })];
			if (/^tv-send|^tv-lost/.test(name)) queue = [Object.assign(task('Jogo de Exemplo.pkg', '', 'sending', 4.7 * GB, 2.16 * GB, true), { fromPhone: true })];
			if (name === 'convert') queue = [Object.assign(task('Cartas ao Farol', 'SLES00012', 'converting', 2.9 * GB, 1.68 * GB, true), { convert: true }), Object.assign(task('Névoa Baixa', 'SLES00015', 'pending', 612 * MB, 0, true), { convert: true })];
			const NAMES = { 'Jogo de Exemplo': 'CUSA00000/game', 'Jogo de Exemplo — Update 1.08': 'CUSA00000/update1.08', 'Vale dos Relógios': 'CUSA00022/game', 'Cartas ao Farol': 'SLES00012/ps2', 'Névoa Baixa': 'SLES00015/ps1' }; for (const t of queue) { t.key = NAMES[t.title]; label(t); if (t.key) t.order = 'r0'; }
			if (name === 'convert') history = [task('Torneio de Berlindes', 'CUSA00020', 'completed', 3.4 * GB, 3.4 * GB, true)];
			if (name === 'fetching') queue = [Object.assign(task('Cartas ao Farol', 'SLES00012', 'fetching', 109 * MB, 14 * MB, true), { convert: true, disc: 2.9 * GB })];
			if (name === 'installing') queue = [task('Outro Jogo de Exemplo', 'PPSA00000', 'installing', 61 * GB, 40 * GB, true)];
			if (name === 'busy' || name === 'received' || name === 'full') uploads = [up('Jogo de Exemplo.pkg', 4.7 * GB, true), up('Um nome de ficheiro mesmo muito comprido para ver como a linha se porta num ecra pequeno.pkg', 812 * MB, true), up('capturas-de-exemplo', 96 * MB, false, 42)];
			if (name === 'busy' || name === 'finished' || name === 'full') history = [task('Homebrew de Exemplo', 'PPSA99999', 'completed', 48 * MB, 48 * MB, true), task('Tema de Exemplo', '', 'error', 12 * MB, 3 * MB, false, 'The console did not answer. Check that it is on.'), task('Pacote de Exemplo', 'CUSA00000', 'cancelled', 1.2 * GB, 0.3 * GB, true)];
		}
		const size = (n) => n >= GB ? (n / GB).toFixed(1) + ' GB' : n >= MB ? (n / MB).toFixed(1) + ' MB' : Math.round(n / 1024) + ' KB';
		function step() {
			if (scene === 'offline') return;
			const active = queue.find((x) => !held.has(x.console) && ['sending', 'fetching', 'converting', 'installing'].includes(x.state));
			const next = queue.find((x) => x.state === 'pending' && !held.has(x.console)); if (!paused && !active && next) { next.state = next.convert ? 'converting' : 'sending'; next.at = now(); }
			for (const t of queue) if (t !== active && t.console && !held.has(t.console) && t.state === 'installing') t.done = Math.min(t.total * .97, t.done + 30 * MB);
			if (active && (!paused || ['fetching', 'converting'].includes(active.state))) {
				const s = (now() - active.at) / 1000; active.at = now(); active.speed = active.state === 'installing' ? 0 : active.state !== 'sending' ? (active.state === 'fetching' ? 9 : 38) * MB + 4 * MB * Math.sin(now() / 1700) : active.fromPhone ? 21 * MB + 2 * MB * Math.sin(now() / 1700) : 92 * MB + 14 * MB * Math.sin(now() / 1700);
				active.done = Math.min(active.total, active.done + s * (active.state === 'installing' ? 300 * MB : active.state !== 'sending' ? active.speed : active.speed));
				if (active.done >= active.total && active.state === 'fetching') { Object.assign(active, { state: 'converting', total: active.disc, done: 0 }); }
				else if (active.done >= active.total && active.install && active.state !== 'installing') { active.state = active.state === 'converting' ? 'sending' : 'installing'; active.done = 0; }
				else if (active.done >= active.total) { active.state = 'completed'; if (active.install && active.key) there.add((active.console || 'c1') + '/' + active.key); queue.splice(queue.indexOf(active), 1); history.unshift(active); }
			}
		}
		function row(x) {
			const left = x.speed ? Math.max(1, Math.round((x.total - x.done) / x.speed)) : 0;
			return { id: x.id, title: x.title, titleId: x.titleId, state: x.state, stateLabel: labels[x.state], percent: x.state === 'pending' ? 0 : 100 * x.done / x.total,
				kind: x.kind, version: x.version, game: x.game, cover: x.cover, order: x.order, bytes: Math.round(x.disc || x.total), convert: !!x.convert, console: x.console, set: x.set, paused: held.has(x.console), fromPhone: x.fromPhone,
				sizeText: ['sending', 'fetching', 'converting'].includes(x.state) ? size(x.done) + ' / ' + size(x.total) : size(x.total), speedText: ['sending', 'fetching', 'converting'].includes(x.state) && (!paused || x.state !== 'sending') && !held.has(x.console) && x.speed ? size(x.speed) + '/s' : '',
				etaText: ['sending', 'fetching', 'converting'].includes(x.state) && (!paused || x.state !== 'sending') && left ? (left > 59 ? Math.floor(left / 60) + ' min ' + left % 60 + ' s' : left + ' s') : '', message: x.message, install: x.install, active: ['sending', 'fetching', 'converting', 'installing'].includes(x.state) };
		}
		function state() {
			step();
			const on = scene !== 'offline' && scene !== 'none' && here().on;
			const svc = scene === 'none' ? ['unknown', 'unknown', 'unknown'] : scene === 'checking' ? ['checking', 'checking', 'checking'] : on ? ['available', 'available', scene === 'received' ? 'unavailable' : 'available'] : ['unavailable', 'unavailable', 'unavailable'];
			return { app: { console: scene === 'none' ? { name: '', address: '' } : { ...here() },
				services: { remotePlay: { state: svc[0], hint: '' }, ftp: { state: svc[1], hint: '' }, installer: { state: svc[2], hint: svc[2] === 'unavailable' ? 'The installer does not answer' : '' } },
				consoles: /^login|none/.test(scene) ? [] : UNITS.map((one) => ({ ...one, paused: held.has(one.id) })), canUseFtp: on, queuePaused: paused, pauseReason: paused ? 'Paused from this phone' : '', waitingForInstaller: false, uploadDirectory: '/data/pkg/', statusMessage: '', queue: queue.map(row), history: history.map(row) },
				server: { kind: /^tv/.test(scene) ? 'tv' : 'pc' }, captures: { allowed: !/caps?-off/.test(scene), device: 'Telemóvel da sala', rev: 1 }, others: OTHERS[scene] && { ...OTHERS[scene](), jobs: OTHERS[scene]().jobs.filter((job) => !cleared || ['running', 'silent'].includes(job.state)) },
				library: { folders: /empty/.test(scene) ? 0 : 2, rev: { pc: [...there, ...queue.map((t) => (t.console || 'c1') + t.key)].join(), console: [...there, ...queue.map((t) => (t.console || 'c1') + t.key)].join() }, emulator: !/first|fetching/.test(scene), counts: { pc: list('pc', scene, here().type === 'ps5').length, console: list('console', scene, here().type === 'ps5').length } },
				uploads: uploads.slice(), maxUploadBytes: 64 * GB, expiresIn: 3600 };
		}
		// -> { status, data }
		function api(method, path, body) {
			const p = path.split('?')[0];
			if (p === '/api/login') {
				if (scene === 'login-locked') return { status: 429, data: { error: 'locked', retryAfter: 28 } };
				if (body && /^0+$/.test(body.code)) { ++wrong; return wrong > 4 ? { status: 429, data: { error: 'locked', retryAfter: 30 } } : { status: 401, data: { error: 'wrong code', attemptsLeft: 5 - wrong } }; }
				if (scene === 'login') set('busy'); paired = true; return { status: 200, data: { csrf: 'example' } };
			}
			if (!paired) return { status: 401, data: { error: 'not paired' } };
			// Every connection taken: whatever is tapped or sent is refused, only looking still works.
			if (scene === 'full' && !['/api/session', '/api/state'].includes(p)) return { status: 503, data: { error: 'too many connections' } };
			if (p === '/api/session') return { status: 200, data: { csrf: 'example' } };
			if (p === '/api/logout') { paired = false; return { status: 200, data: {} }; }
			if (p === '/api/state') return { status: 200, data: state() };
			if (p === '/api/library') return { status: 200, data: { items: look(new URLSearchParams(path.split('?')[1]).get('place')) } };
			if (p === '/api/captures') return { status: 200, data: { items: captures(scene, here().type === 'ps5') } };
			if (p === '/api/library/check') {
				const picked = ['pc', 'console'].flatMap((place) => list(place, scene, here().type === 'ps5')).filter((x) => body.ids.includes(x.id));
				return { status: 200, data: { consoles: UNITS.map((u) => {
					const left = picked.filter((x) => !has(u.id, x) && !waits(u.id, x)), size = left.reduce((sum, x) => sum + x.bytes, 0);
					const why = u.why || (picked.some((x) => /^PPSA/.test(x.titleId)) && u.type !== 'ps5' ? 'type' : !left.length ? picked.every((x) => has(u.id, x)) ? 'installed' : 'queued' : u.free && size > u.free ? 'space' : '');
					return { ...u, why, short: why === 'space' ? size - u.free : 0, part: !why && left.length < picked.length, picked: !why && u.id === unitId };
				}) } };
			}
			if (p === '/api/library/install' && !body.answers.same) {
				const its = look(body.place).filter((x) => body.ids.includes(x.id)), busy = OTHERS[scene] ? OTHERS[scene]().jobs.filter((j) => j.state === 'running' && (body.consoles || [unitId]).includes(j.console)) : [], both = busy.find((j) => its.some((x) => x.title === j.title));
				if (both) return { status: 409, data: { ask: { id: 'same', kind: 'other', item: its.find((x) => x.title === both.title).id, other: both } } };
			}
			if (p === '/api/library/install' && scene === 'other-same' && !body.answers.same) { const it = look(body.place).find((x) => x.id === body.ids[0]); return { status: 409, data: { ask: { id: 'same', kind: 'other', item: it.id, other: { id: 'x', console: 'c1', title: it.title, op: 'install', state: 'running', percent: 64, from: 'Tv' } } } }; }
			if (p === '/api/library/install') {
				const all = look(body.place), asked = body.ids.map((id) => all.find((x) => x.id === id)).filter(Boolean);
				// Whatever the page offers: what a console has, or has coming, is not sent to it again.
				const goes = (body.consoles && body.consoles.length ? body.consoles : [body.console]).map((id) => [id, asked.filter((x) => !has(id, x) && !waits(id, x))]).filter(([id, left]) => left.length && UNITS.find((u) => u.id === id).on && scene !== 'offline');
				if (!goes.length) return { status: 409, data: { error: scene === 'offline' || !here().on ? 'The console is off or not on the network.' : asked.some((x) => waits(body.console, x)) ? 'already in the queue' : 'already installed on that console' } };
				const picked = goes.flatMap(([, left]) => left), made = picked.find((x) => x.titleId === 'SLES00012');
				if (made && !body.answers['converted:' + made.id]) return { status: 409, data: { ask: { id: 'converted:' + made.id, kind: 'converted', item: made.id, first: 'reuse' } } };
				const plain = goes.length === 1 && goes[0][0] === 'c1' && !queue.some((x) => x.console), set = goes.length > 1 ? 's' + (++seq) : undefined;
				if (!plain) queue.forEach((x) => { x.console = x.console || 'c1'; });
				const order = 'r' + (++seq);
				for (const [id, left] of goes) [...left].sort((a, b) => (RANKS[a.type] || 0) - (RANKS[b.type] || 0)).forEach((x) => queue.push(Object.assign(task(x.title, x.titleId, body.place === 'console' ? 'installing' : 'pending', x.bytes, 0, true), { convert: x.way === 'convert' && body.answers['converted:' + x.id] !== 'reuse', console: plain ? undefined : id, set, order, key: keyOf(x) }))); for (const t of queue) if (t.order === order) { const x = picked.find((one) => keyOf(one) === t.key); label(t, x); }
				return { status: 202, data: { queued: picked.length } };
			}
			if (p === '/api/console') { unitId = body.id; return { status: 200, data: {} }; }
			if (p === '/api/others') { cleared = true; return { status: 200, data: {} }; }
			if (p === '/api/queue' && body.console) { if (body.action === 'pause') held.add(body.console); else held.delete(body.console); queue.forEach((x) => { x.at = now(); }); return { status: 200, data: {} }; }
			if (p === '/api/queue' && body.set) { for (const x of queue.filter((one) => one.set === body.set)) { queue.splice(queue.indexOf(x), 1); x.state = 'cancelled'; history.unshift(x); } return { status: 200, data: {} }; }
			if (p === '/api/queue') {
				if (body.action === 'pause') paused = true;
				if (body.action === 'resume') { paused = false; queue.forEach((x) => { x.at = now(); }); }
				for (const id of body.ids || [body.id]) {
				const i = queue.findIndex((x) => x.id === id), h = history.findIndex((x) => x.id === id);
				if (body.action === 'cancel' && i >= 0) { const x = queue.splice(i, 1)[0]; x.state = 'cancelled'; history.unshift(x); }
				if (body.action === 'retry' && h >= 0) { const x = history.splice(h, 1)[0]; x.state = 'pending'; x.message = ''; x.done = 0; queue.push(x); }
				}
				return { status: 200, data: {} };
			}
			if (p === '/api/send') {
				const picked = uploads.filter((u) => body.ids.includes(u.id));
				picked.forEach((u) => { queue.push(task(u.name.replace(/\.pkg$/, ''), '', 'pending', u.bytes, 0, body.target === 'install')); });
				return { status: 202, data: { queued: picked.length } };
			}
			if (p === '/api/upload') {
				const q = new URLSearchParams(path.split('?')[1]), name = q.get('path').split('/')[0];
				if (/^tv/.test(scene)) { queue.push(Object.assign(task(name, '', 'pending', body.size, 0, true), { fromPhone: true })); return { status: 201, data: { name, bytes: body.size, renamed: false } }; }
				const batch = q.get('batch'), same = batch && uploads.find((u) => u.batch === batch);
				if (same) { same.files += 1; same.bytes += body.size; return { status: 201, data: { name, bytes: body.size, renamed: false } }; }
				if (batch) { uploads.unshift(Object.assign(up(name, body.size, false, 1), { batch, folder: true })); return { status: 201, data: { name, bytes: body.size, renamed: false } }; }
				uploads.unshift(up(name, body.size, /\.pkg$/i.test(q.get('path')))); return { status: 201, data: { name, bytes: body.size, renamed: false } };
			}
			return { status: 404, data: { error: 'not found' } };
		}
		set('busy');
		return { set, api, scene: () => scene };
	};
})(typeof window === 'undefined' ? globalThis : window);
