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
		['Jardim de Corda: Estufa', 'CUSA00029', 'addon', '', 310 * M, 'ilha', { tone: 40 }],
		['Jardim de Corda: Lago', 'CUSA00029', 'addon', '', 280 * M, 'ilha', { tone: 70 }],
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
	const job = (id, console, title, op, state, percent, from, message) => ({ titleId: (SHELF.find((r) => r[0] === title) || [])[1], id, console, title, op, state, percent, from, message });
	const OTHERS = {
		other: () => ({ older: true, jobs: [job('o1', 'c1', 'Ilha de Papelão', 'install', 'running', 64, 'Tv'), job('o2', 'c1', 'Última Carruagem', 'send', 'silent', 31, 'PhoneTv'), job('o3', 'c1', 'Torneio de Berlindes', 'install', 'done', 100, 'OtherPc'), job('o4', 'c1', 'Sopro de Granito', 'install', 'error', 88, 'PhoneTv', 'The console did not answer. Check that it is on.')] }),
		several: () => ({ noFtp: ['c3'], jobs: [job('o1', 'c2', 'Torneio de Berlindes', 'install', 'running', 64, 'Tv'), job('o2', 'c1', 'Última Carruagem', 'send', 'silent', 31, 'PhoneTv'), job('o3', 'c4', 'Ilha de Papelão', 'install', 'done', 100, 'OtherPc'), job('o4', 'c1', 'Sopro de Granito', 'uninstall', 'done', 100, 'Tv')] }),
	};
	const RANKS = { game: 0, ps1: 0, ps2: 0, update: 1, addon: 2 };
	function list(place, scene, ps5) {
		const away = (type) => type === 'archive' || type === 'parts';
		let rows = place === 'pc' ? SHELF : ps5 ? THERE : ON_PS4;
		if (scene === 'lib-1000' && place === 'pc') rows = Array.from({ length: 1000 }, (_, i) => { const r = SHELF[i % 20], n = Math.floor(i / 20) + 1; return [r[0] + (n > 1 ? ' ' + n : ''), r[1].slice(0, 4) + String(10000 + i), ...r.slice(2, 6), { ...r[6], tone: n > 1 ? n * 47 % 360 : (r[6] || {}).tone }]; });
		if (/empty/.test(scene) && place === 'pc') rows = [];
		return rows.map(([title, titleId, type, version, bytes, cover, more = {}], i) => ({ id: place + i, title, titleId, type, version, bytes: Math.round(bytes), cover: cover ? cover + '~' + (more.tone || 0) : '', installed: !!more.installed, format: more.format, count: more.count,
			needs: more.ps5 ? 'ps5' : '', way: away(type) ? 'app' : place === 'console' && !ps5 ? '' : more.ps5 && !ps5 ? '' : type === 'ps1' || type === 'ps2' ? 'convert' : 'install', why: more.ps5 && !ps5 ? 'onlyPs5' : '' }))
			.sort((a, b) => a.title.split(':')[0].localeCompare(b.title.split(':')[0], 'pt', { numeric: true }) || (RANKS[a.type] || 0) - (RANKS[b.type] || 0));
	}
	// What each console has, by title ID and what it is: one truth for both lists, the sheet and what is refused.
	const HAS = {
		c1: ['CUSA00011/game', 'CUSA00014/game', 'CUSA00017/game', 'SLES00018/ps2', 'CUSA00022/game', 'CUSA00020/game', 'CUSA00020/update1.03', 'CUSA00025/game'],
		c2: ['PPSA00000/game', 'CUSA00025/game', 'PPSA00023/game'], c3: [], c4: ['CUSA00000/game', 'CUSA00000/update1.08', 'CUSA00013/game'], c5: [],
	};
	const keyOf = (x) => x.key || x.titleId + '/' + (x.type === 'archive' || x.type === 'parts' ? 'game' : x.type) + (x.type === 'update' ? x.version : x.type === 'addon' ? x.title : '');
	// The consoles of set 2: two with the same name, one without a name, one that is off.
	const UNITS = [
		{ id: 'c1', type: 'ps4', name: 'Sala PS4', address: '192.0.2.10', on: true, firmware: '9.00', free: 212 * G, picked: true },
		{ id: 'c2', type: 'ps5', name: 'Quarto PS5', address: '192.0.2.11', on: true, firmware: '7.61', picked: true },
		{ id: 'c3', type: 'ps4', name: 'Sala PS4', address: '192.0.2.12', on: true, firmware: '9.00', free: 29 * G },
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
		let queue = [], history = [], uploads = [], can = ['library'];
		const GB = 1073741824, MB = 1048576;
		// The console the page shows, those on pause, what others did that was cleared, what was installed since, and discs converted before.
		let unitId = 'c1', held = new Set(), cleared = false, there = new Set(), used = {}, converted = new Set();
		const isOn = (u) => u.on && !(scene === 'offline' && u.id === 'c1');
		const on = (id) => [...(HAS[id] || []), ...[...there].filter((k) => k.startsWith(id + '/')).map((k) => k.slice(id.length + 1))], coming = (id) => queue.filter((t) => t.key && t.console === id).map((t) => t.key);
		const has = (id, x) => on(id).includes(keyOf(x)), waits = (id, x) => coming(id).includes(keyOf(x));
		const newer = (id, x) => x.type === 'update' && [...on(id), ...coming(id)].some((k) => k.startsWith(x.titleId + '/update') && k.split('/update')[1].localeCompare(x.version, undefined, { numeric: true }) > 0);
		const gameIs = (id, x) => on(id).includes(x.titleId + '/game') ? 'installed' : coming(id).includes(x.titleId + '/game') ? 'queued' : '';
		const room = (u) => u.free === undefined ? undefined : u.free - (used[u.id] || 0) - queue.filter((t) => t.console === u.id && t.install).reduce((sum, t) => sum + (t.disc || t.total), 0);
		// Why this does not go to that console, whoever asks and by whichever door: from the library, received, or tried again.
		const no = (id, x, along = []) => { const u = UNITS.find((one) => one.id === id); return has(id, x) ? 'installed' : waits(id, x) ? 'queued' : newer(id, x) ? 'old' : x.needs === 'ps5' && u.type !== 'ps5' ? 'type' : ['update', 'addon'].includes(x.type) && !gameIs(id, x) && !along.some((one) => one.titleId === x.titleId && one.type === 'game') ? 'nogame' : ''; };
		// What of it goes to one console, or why nothing does.
		const fits = (id, asked) => {
			const u = UNITS.find((one) => one.id === id), left = asked.filter((x) => !no(id, x, asked)), size = left.reduce((sum, x) => sum + x.bytes, 0), all = asked.map((x) => no(id, x, asked)), free = room(u);
			const why = !isOn(u) ? 'off' : left.length ? free !== undefined && size > free ? 'space' : '' : all.every((one) => one === 'installed') ? 'installed' : all.find((one) => one !== 'installed') || 'installed';
			return { left, why, short: why === 'space' ? size - free : 0, part: !why && left.length < asked.length };
		};
		const SAID = { off: 'The console is off or not on the network.', space: 'Not enough space on the console', installed: 'already installed on that console', queued: 'already in the queue', old: 'that console has a newer version', type: 'only for PS5', nogame: 'the game is not on that console' };
		// As the PC says it: what a thing is, what is done with it, and why it does not go to the console in sight.
		const wire = ({ type, way, why, bytes, installed, queued, old, gameIs, needs, key, ...x }) => ({ ...x, kind: type === 'ps1' || type === 'ps2' ? 'disc' : type, platform: needs || (/^ps[12]$/.test(type) ? type : 'ps4'), action: why === 'onlyPs5' ? 'install' : way, size: bytes,
			refusal: why === 'onlyPs5' ? 'type' : installed ? 'installed' : queued ? 'queued' : old ? 'old' : '', game: gameIs });
		const mark = (x) => ({ ...x, installed: has(unitId, x), queued: waits(unitId, x), old: !has(unitId, x) && !waits(unitId, x) && newer(unitId, x), gameIs: gameIs(unitId, x) });
		const busyThere = (x) => !!OTHERS[scene] && x.type !== 'addon' && x.type !== 'update' && OTHERS[scene]().jobs.some((j) => j.state === 'running' && j.op !== 'uninstall' && j.console === unitId && j.titleId === x.titleId);
		const look = (place) => list(place, scene, here().type === 'ps5').map((x) => ({ ...mark(x), elsewhere: busyThere(x) }));
		const here = () => { const u = UNITS.find((one) => one.id === unitId); return u ? { ...u, on: isOn(u), free: room(u) } : { name: '', address: '' }; };
		// Without its game an update or a DLC is of no use: when the game does not get there, they do not go either.
		function end(t, state, message) {
			queue.splice(queue.indexOf(t), 1); t.state = state; if (message) t.message = message; history.unshift(t);
			if (t.kind === 'game' && state !== 'completed' && !on(t.console).includes(t.key)) for (const x of queue.filter((one) => one.console === t.console && one.titleId === t.titleId && ['update', 'addon'].includes(one.kind))) { x.order = t.order; end(x, 'cancelled', 'The game was not installed.'); }
		}
		const labels = { pending: 'Pending', sending: 'Sending', installing: 'Installing', completed: 'Done', error: 'Error', cancelled: 'Cancelled' };
		const task = (title, titleId, state, total, done, install, message) => ({ id: 't' + (++seq), title, titleId, state, total, done, install, message: message || '', at: now() });
		// What the PC knows of a job besides its name: the game it is of, which part, its picture.
		const label = (t, x) => { const of = x || (t.key ? SHELF.map((r) => ({ title: r[0], titleId: r[1], type: r[2], version: r[3], cover: r[5] ? r[5] + '~' + ((r[6] || {}).tone || 0) : '' })).find((r) => keyOf(r) === t.key) : null); if (!of) return; const lead = [...SHELF, ...THERE, ...ON_PS4].find((r) => r[1] === of.titleId); Object.assign(t, { kind: of.type, version: of.version, game: lead[0].split(':')[0], cover: of.cover ? { id: 'x', cover: of.cover } : null }); };
		const up = (name, bytes, hasPkg, files, more) => ({ id: 'u' + (++seq), name, title: name.replace(/\.pkg$/i, ''), titleId: '', type: hasPkg ? 'game' : '', key: more ? '' : 'file/' + name, folder: !!files, bytes, files: files || 1, hasPkg, ...more });
		function set(name, ask) {
			scene = name; unitId = ask && !/^(cap|tv|offline|login)/.test(name) ? '' : /ps5|^tv/.test(name) ? 'c2' : 'c1'; held = new Set(/several/.test(name) ? ['c3'] : []); cleared = false; there = new Set(); used = {}; converted = new Set(name === 'convert' ? [] : ['SLES00012/ps2']); t0 = now(); wrong = 0; queue = []; history = []; uploads = [];
			paired = !/^login/.test(name);
			if (name === 'busy' || name === 'paused' || name === 'full') {
				queue = [task('Jogo de Exemplo', 'CUSA00000', 'sending', 38.4 * GB, 14.2 * GB, true), task('Jogo de Exemplo — Update 1.08', 'CUSA00000', 'pending', 2.1 * GB, 0, true), task('capturas-de-exemplo.zip', '', 'pending', 312 * MB, 0, false)];
				if (name === 'paused') held.add('c1');
			}
			const for_ = (id, t, more) => Object.assign(t, { console: id }, more);
			if (/^other/.test(name)) queue = [for_('c1', task('Jogo de Exemplo', 'CUSA00000', 'installing', 38.4 * GB, 14.2 * GB, true))];
			if (/^several/.test(name)) queue = [for_('c1', task('Jogo de Exemplo', 'CUSA00000', 'sending', 38.4 * GB, 14.2 * GB, true), { set: 's1' }), for_('c2', task('Jogo de Exemplo', 'CUSA00000', 'installing', 38.4 * GB, 31.1 * GB, true), { set: 's1' }), for_('c3', task('Vale dos Relógios', 'CUSA00022', 'pending', 25.1 * GB, 0, true))];
			if (/^tv-send|^tv-lost/.test(name)) queue = [Object.assign(task('Jogo de Exemplo.pkg', '', 'sending', 4.7 * GB, 2.16 * GB, true), { fromPhone: true })];
			if (name === 'convert') queue = [Object.assign(task('Cartas ao Farol', 'SLES00012', 'converting', 2.9 * GB, 1.68 * GB, true), { convert: true }), Object.assign(task('Névoa Baixa', 'SLES00015', 'pending', 612 * MB, 0, true), { convert: true })];
			const NAMES = { 'Jogo de Exemplo': 'CUSA00000/game', 'Jogo de Exemplo — Update 1.08': 'CUSA00000/update1.08', 'Vale dos Relógios': 'CUSA00022/game', 'Cartas ao Farol': 'SLES00012/ps2', 'Névoa Baixa': 'SLES00015/ps1' }; for (const t of queue) { t.key = NAMES[t.title]; label(t); if (t.key) t.order = 'r0'; }
			if (name === 'convert') history = [task('Torneio de Berlindes', 'CUSA00020', 'completed', 3.4 * GB, 3.4 * GB, true)];
			if (name === 'fetching') queue = [Object.assign(task('Cartas ao Farol', 'SLES00012', 'fetching', 109 * MB, 14 * MB, true), { convert: true, disc: 2.9 * GB })];
			if (name === 'installing') queue = [task('Outro Jogo de Exemplo', 'CUSA99997', 'installing', 61 * GB, 40 * GB, true)];
			if (name === 'busy' || name === 'received' || name === 'full') uploads = [up('Jogo de Exemplo.pkg', 4.7 * GB, true, 0, { titleId: 'CUSA00000', title: 'Jogo de Exemplo' }), up('Um nome de ficheiro mesmo muito comprido para ver como a linha se porta num ecra pequeno.pkg', 812 * MB, true), up('capturas-de-exemplo', 96 * MB, false, 42)];
			if (name === 'busy' || name === 'finished' || name === 'full') history = [task('Homebrew de Exemplo', 'CUSA99999', 'completed', 48 * MB, 48 * MB, true), task('Tema de Exemplo', '', 'error', 12 * MB, 3 * MB, false, 'The console did not answer. Check that it is on.'), task('Pacote de Exemplo', 'CUSA99998', 'cancelled', 1.2 * GB, 0.3 * GB, true)];
			for (const t of [...queue, ...history]) t.console = t.console || (/^tv/.test(name) ? 'c2' : 'c1'); // every job says which console it is for
		}
		const size = (n) => n >= GB ? (n / GB).toFixed(1) + ' GB' : n >= MB ? (n / MB).toFixed(1) + ' MB' : Math.round(n / 1024) + ' KB';
		function step() {
			// A pause stops what is being sent; what the console or a conversion is already doing goes on to its end.
			const goes = (x) => isOn(UNITS.find((u) => u.id === x.console)) && !(held.has(x.console) && ['pending', 'sending'].includes(x.state));
			const active = queue.find((x) => ['sending', 'fetching', 'converting', 'installing'].includes(x.state) && goes(x));
			const next = queue.find((x) => x.state === 'pending' && goes(x)); const u = next && UNITS.find((one) => one.id === next.console);
			if (!active && next && next.install && u.free !== undefined && (next.disc || next.total) > u.free - (used[u.id] || 0)) end(next, 'error', SAID.space);
			else if (!active && next) { next.state = next.convert ? 'converting' : 'sending'; next.at = now(); }
			for (const t of queue) if (t !== active && goes(t) && t.state === 'installing') t.done = Math.min(t.total * .97, t.done + 30 * MB);
			if (active) {
				const s = (now() - active.at) / 1000; active.at = now(); active.speed = active.state === 'installing' ? 0 : active.state !== 'sending' ? (active.state === 'fetching' ? 9 : 38) * MB + 4 * MB * Math.sin(now() / 1700) : active.fromPhone ? 21 * MB + 2 * MB * Math.sin(now() / 1700) : 92 * MB + 14 * MB * Math.sin(now() / 1700);
				active.done = Math.min(active.total, active.done + s * (active.state === 'installing' ? 300 * MB : active.state !== 'sending' ? active.speed : active.speed));
				if (active.done >= active.total && active.state === 'fetching') { Object.assign(active, { state: 'converting', total: active.disc, done: 0 }); }
				else if (active.done >= active.total && active.install && active.state !== 'installing') { if (active.state === 'converting') converted.add(active.key); active.state = active.state === 'converting' ? 'sending' : 'installing'; active.done = 0; }
				else if (active.done >= active.total) { if (active.install) { used[active.console] = (used[active.console] || 0) + (active.disc || active.total); if (active.key) there.add(active.console + '/' + active.key); } end(active, 'completed'); }
			}
		}
		const asItem = (t) => ({ key: t.key, titleId: t.titleId, type: t.kind, version: t.version, title: t.title, bytes: t.disc || t.total, needs: /^PPSA/.test(t.titleId) ? 'ps5' : '' });
		function row(x) {
			const stopped = held.has(x.console) && ['pending', 'sending'].includes(x.state), working = ['sending', 'fetching', 'converting'].includes(x.state) && !stopped, left = x.speed ? Math.max(1, Math.round((x.total - x.done) / x.speed)) : 0;
			return { id: x.id, title: x.title, titleId: x.titleId, state: x.state, stateLabel: labels[x.state], percent: x.state === 'pending' ? 0 : 100 * x.done / x.total,
				kind: x.kind, version: x.version, game: x.game, cover: x.cover, order: x.order, bytes: Math.round(x.disc || x.total), convert: !!x.convert, console: x.console, set: x.set, paused: stopped, again: !['error', 'cancelled'].includes(x.state) || !x.key ? undefined : !no(x.console, asItem(x), history.filter((t) => t.order === x.order && t.console === x.console).map(asItem)), fromPhone: x.fromPhone,
				sizeText: ['sending', 'fetching', 'converting'].includes(x.state) ? size(x.done) + ' / ' + size(x.total) : size(x.total), speedText: working && x.speed ? size(x.speed) + '/s' : '', etaSeconds: working ? left : 0, message: x.message, install: x.install, active: ['sending', 'fetching', 'converting', 'installing'].includes(x.state) };
		}
		function state() {
			step();
			const on = scene !== 'none' && here().on;
			const svc = scene === 'none' ? ['unknown', 'unknown', 'unknown'] : scene === 'checking' ? ['checking', 'checking', 'checking'] : on ? ['available', 'available', scene === 'received' ? 'unavailable' : 'available'] : ['unavailable', 'unavailable', 'unavailable'];
			return { app: { console: scene === 'none' ? { name: '', address: '' } : { ...here() },
				services: { remotePlay: { state: svc[0], hint: '' }, ftp: { state: svc[1], hint: '' }, installer: { state: svc[2], hint: svc[2] === 'unavailable' ? 'The installer does not answer' : '' } },
				consoles: /^login|none/.test(scene) ? [] : UNITS.map((one) => ({ ...one, on: isOn(one), free: room(one), paused: held.has(one.id) })), canUseFtp: on, queuePaused: false, pauseReason: held.size ? 'Paused from this phone' : '', waitingForInstaller: false, uploadDirectory: '/data/pkg/', statusMessage: '', queue: queue.map(row), history: history.map(row) },
				server: { kind: /^tv/.test(scene) ? 'tv' : 'pc' }, captures: { allowed: !/caps?-off/.test(scene), device: 'Telemóvel da sala', rev: 1 }, others: OTHERS[scene] && { ...OTHERS[scene](), jobs: OTHERS[scene]().jobs.filter((job) => !cleared || ['running', 'silent'].includes(job.state)) },
				library: { folders: /empty/.test(scene) ? 0 : 2, rev: { pc: [...there, ...queue.map((t) => t.console + t.key)].join(), console: [...there, ...queue.map((t) => t.console + t.key)].join() }, emulator: !/first|fetching/.test(scene), counts: { pc: list('pc', scene, here().type === 'ps5').length, console: list('console', scene, here().type === 'ps5').length } },
				can,
				uploads: uploads.map((u) => ({ ...wire(mark(u)), bytes: u.bytes })), maxUploadBytes: 64 * GB, expiresIn: 3600 };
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
			if ((p === '/api/library' && /place=console/.test(path) || p === '/api/captures') && !here().on) return { status: 503, data: { error: 'FTP is not running on the console' } };
			if (p === '/api/library') return { status: 200, data: { items: look(new URLSearchParams(path.split('?')[1]).get('place')).map(wire) } };
			if (p === '/api/captures') return { status: 200, data: { items: captures(scene, here().type === 'ps5').filter((_, i) => ['c1', 'c2'].includes(unitId) || i % 3 === (unitId === 'c3' ? 0 : 1)) } };
			if (p === '/api/library/check') {
				const picked = ['pc', 'console'].flatMap((place) => list(place, scene, here().type === 'ps5')).filter((x) => body.items.includes(x.id));
				return { status: 200, data: { consoles: UNITS.map((u) => { const { why, short, part } = fits(u.id, picked); return { ...u, on: isOn(u), free: room(u), why, short, part }; }) } };
			}
			if (p === '/api/library/install' && !body.answers.same) {
				const its = look(body.place).filter((x) => body.items.includes(x.id)), busy = OTHERS[scene] ? OTHERS[scene]().jobs.filter((j) => j.state === 'running' && (body.consoles || [unitId]).includes(j.console)) : [], both = busy.find((j) => its.some((x) => x.title === j.title));
				if (both) return { status: 409, data: { ask: { id: 'same', kind: 'other', item: its.find((x) => x.title === both.title).id, other: both } } };
			}
			if (p === '/api/library/install' && scene === 'other-same' && !body.answers.same) { const it = look(body.place).find((x) => x.id === body.items[0]); return { status: 409, data: { ask: { id: 'same', kind: 'other', item: it.id, other: { id: 'x', console: 'c1', title: it.title, op: 'install', state: 'running', percent: 64, from: 'Tv' } } } }; }
			if (p === '/api/library/install') {
				const all = look(body.place), asked = body.items.map((id) => all.find((x) => x.id === id)).filter(Boolean);
				// Whatever the page offers: what a console has, or has coming, is not sent to it again.
				const to = body.consoles && body.consoles.length ? body.consoles : [body.console];
				if (body.place === 'console' && (to.length > 1 || to[0] !== unitId || asked.some((x) => x.way !== 'install'))) return { status: 409, data: { error: 'that file is on the disk of one console' } };
				if (asked.some((x) => x.way === 'app')) return { status: 409, data: { error: 'installed in the PC app' } };
				const each = to.map((id) => [id, fits(id, asked)]), goes = each.filter(([, one]) => !one.why).map(([id, one]) => [id, one.left]), refused = each.filter(([, one]) => one.why).map(([id, one]) => ({ console: id, why: one.why, short: one.short }));
				if (!goes.length) return { status: 409, data: { error: SAID[refused[0].why] } };
				const picked = goes.flatMap(([, left]) => left), made = picked.find((x) => x.type.startsWith('ps') && converted.has(keyOf(x)));
				if (made && !body.answers['converted:' + made.id]) return { status: 409, data: { ask: { id: 'converted:' + made.id, kind: 'converted', item: made.id, first: 'reuse' } } };
				const set = goes.length > 1 ? 's' + (++seq) : undefined;
				const order = 'r' + (++seq);
				for (const [id, left] of goes) [...left].sort((a, b) => (RANKS[a.type] || 0) - (RANKS[b.type] || 0)).forEach((x) => queue.push(Object.assign(task(x.title, x.titleId, body.place === 'console' ? 'installing' : 'pending', x.bytes, 0, true), { convert: x.way === 'convert' && body.answers['converted:' + x.id] !== 'reuse', console: id, set, order, key: keyOf(x) }))); for (const t of queue) if (t.order === order) { const x = picked.find((one) => keyOf(one) === t.key); label(t, x); }
				return { status: 202, data: { queued: picked.length, refused } };
			}
			if (p === '/api/console') { unitId = body.id; return { status: 200, data: {} }; }
			if (p === '/api/others') { cleared = true; return { status: 200, data: {} }; }
			if (p === '/api/queue' && ['pause', 'resume'].includes(body.action)) { for (const u of UNITS) if (!body.console || u.id === body.console) { if (body.action === 'pause') held.add(u.id); else held.delete(u.id); } queue.forEach((x) => { x.at = now(); }); return { status: 200, data: {} }; }
			if ((p === '/api/send' || p === '/api/queue' && body.action === 'retry') && !UNITS.some((u) => u.id === body.console)) return { status: 400, data: { error: 'which console is missing or malformed' } };
			if (p === '/api/queue' && body.action === 'clear') { history = []; return { status: 200, data: {} }; }
			if (p === '/api/queue' && body.set) { for (const x of queue.filter((one) => one.set === body.set)) if (queue.includes(x)) end(x, 'cancelled'); return { status: 200, data: {} }; }
			if (p === '/api/queue') {
				const ids = body.ids || [body.id];
				if (body.action === 'cancel') for (const id of ids) { const x = queue.find((one) => one.id === id); if (x) end(x, 'cancelled'); }
				if (body.action === 'retry') {
					const asked = history.filter((x) => ids.includes(x.id)).sort((a, b) => (RANKS[a.kind] || 0) - (RANKS[b.kind] || 0)), left = asked.filter((x) => !x.key || !no(x.console, asItem(x), asked.map(asItem)));
					if (asked.length && !left.length) return { status: 409, data: { error: SAID[no(asked[0].console, asItem(asked[0]), asked.map(asItem))] } };
					for (const x of left) { history.splice(history.indexOf(x), 1); Object.assign(x, { state: 'pending', message: '', done: 0 }); queue.push(x); }
				}
				return { status: 200, data: {} };
			}
			if (p === '/api/send') {
				const picked = uploads.filter((u) => body.ids.includes(u.id));
				const id = body.console || unitId, install = body.target === 'install', one = install ? fits(id, picked) : { left: picked, why: isOn(UNITS.find((u) => u.id === id)) ? '' : 'off' };
				if (one.why) return { status: 409, data: { error: SAID[one.why] } };
				one.left.forEach((u) => { const t = task(u.title, u.titleId, 'pending', u.bytes, 0, install); if (install) { label(t, u.titleId ? { ...u, cover: 'exemplo~0' } : null); Object.assign(t, { key: keyOf(u), order: 'r' + (++seq) }); } queue.push(Object.assign(t, { console: id })); });
				return { status: 202, data: { queued: one.left.length } };
			}
			if (p === '/api/upload') {
				const q = new URLSearchParams(path.split('?')[1]), name = q.get('path').split('/')[0];
				if (/^tv/.test(scene)) { queue.push(Object.assign(task(name, '', 'pending', body.size, 0, true), { fromPhone: true, console: unitId })); return { status: 201, data: { name, bytes: body.size, renamed: false } }; }
				const batch = q.get('batch'), same = batch && uploads.find((u) => u.batch === batch);
				if (same) { same.files += 1; same.bytes += body.size; return { status: 201, data: { name, bytes: body.size, renamed: false } }; }
				if (batch) { uploads.unshift(Object.assign(up(name, body.size, false, 1), { batch, folder: true })); return { status: 201, data: { name, bytes: body.size, renamed: false } }; }
				uploads.unshift(up(name, body.size, /\.pkg$/i.test(q.get('path')))); return { status: 201, data: { name, bytes: body.size, renamed: false } };
			}
			return { status: 404, data: { error: 'not found' } };
		}
		set('busy');
		return { set, api, lets: (what) => { can = what; }, scene: () => scene, fail: (id, message) => { const x = queue.find((one) => one.id === id); if (x) end(x, 'error', message); } };
	};
})(typeof window === 'undefined' ? globalThis : window);
