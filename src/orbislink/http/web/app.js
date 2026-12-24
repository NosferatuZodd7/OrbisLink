// SPDX-License-Identifier: AGPL-3.0-or-later
// The OrbisLink phone page: pairing, the queue every second, uploads.
// Everything the server says is put in with textContent, never as HTML.
'use strict';

(function () {
	let csrf = '';
	let timer = 0;
	let lastState = null;
	let ftpDirTouched = false;
	let noticeTimer = 0;
	const chosen = new Set();
	const $ = (id) => document.getElementById(id);

	function el(tag, cls, text) {
		const node = document.createElement(tag);
		if (cls) node.className = cls;
		if (text !== undefined) node.textContent = text;
		return node;
	}

	function bytes(n) {
		const units = ['B', 'KB', 'MB', 'GB', 'TB'];
		let i = 0;
		while (n >= 1024 && i < units.length - 1) { n /= 1024; ++i; }
		return (i ? n.toFixed(1) : n) + ' ' + units[i];
	}

	// The PC takes only a few connections at once. When that is why it said no:
	// what to do about it, in the phone's language. Otherwise empty.
	function busy(status, data) {
		if (status !== 503 || data.error !== 'too many connections') return '';
		return /^pt/i.test(navigator.language)
			? 'Há outros envios a decorrer. Tenta de novo quando acabarem.'
			: 'Other uploads are under way. Try again when they are done.';
	}

	async function api(path, body) {
		const options = { credentials: 'same-origin', headers: {} };
		if (body !== undefined) {
			options.method = 'POST';
			options.headers['Content-Type'] = 'application/json';
			options.headers['X-OrbisLink-CSRF'] = csrf;
			options.body = JSON.stringify(body);
		}
		const response = await fetch(path, options);
		let data = {};
		try { data = await response.json(); } catch (e) { /* empty body */ }
		if (response.status === 401 && path !== '/api/login') showLogin();
		return { status: response.status, data };
	}

	// A line over the page for a few seconds, wherever it is scrolled to.
	function tell(message) {
		clearTimeout(noticeTimer);
		$('notice').textContent = message;
		$('notice').hidden = !message;
		if (message) noticeTimer = setTimeout(() => tell(''), 6000);
	}

	// A tap that the PC refused never passes in silence.
	async function act(path, body) {
		const { status, data } = await api(path, body).catch(() => ({ status: 0, data: {} }));
		const done = status >= 200 && status < 300;
		tell(done || status === 401 ? '' : busy(status, data) || data.error || 'The PC did not answer.');
		return done;
	}

	function showLogin(message) {
		clearInterval(timer);
		timer = 0;
		csrf = '';
		$('app').hidden = true;
		$('login').hidden = false;
		tell('');
		$('login-error').textContent = message || '';
		$('code').focus();
	}

	function showApp() {
		$('login').hidden = true;
		$('app').hidden = false;
		if (!timer) timer = setInterval(refresh, 1000);
		refresh();
	}

	async function start() {
		const { status, data } = await api('/api/session');
		if (status === 200) {
			csrf = data.csrf;
			showApp();
		} else {
			showLogin(busy(status, data));
		}
	}

	$('login-form').addEventListener('submit', async (event) => {
		event.preventDefault();
		const code = $('code').value.trim();
		const response = await fetch('/api/login', {
			method: 'POST', credentials: 'same-origin',
			headers: { 'Content-Type': 'application/json', 'X-OrbisLink-Request': '1' },
			body: JSON.stringify({ code }),
		});
		let data = {};
		try { data = await response.json(); } catch (e) { /* empty */ }
		if (response.status === 200) {
			csrf = data.csrf;
			$('code').value = '';
			showApp();
		} else if (response.status === 429) {
			$('login-error').textContent = 'Too many wrong codes. Try again in ' + (data.retryAfter || 30) + ' s.';
		} else if (response.status === 401) {
			$('login-error').textContent = 'Wrong code' + (data.attemptsLeft ? ' (' + data.attemptsLeft + ' tries left before a pause).' : '.');
		} else {
			$('login-error').textContent = busy(response.status, data) || data.error || 'Pairing failed.';
		}
	});

	$('logout').addEventListener('click', async () => {
		// Refused, this device is still paired: the page stays.
		if (await act('/api/logout', {})) showLogin();
	});

	$('pause').addEventListener('click', async () => {
		const paused = lastState && lastState.app && lastState.app.queuePaused;
		await act('/api/queue', { action: paused ? 'resume' : 'pause' });
		refresh();
	});

	function taskItem(task, finished) {
		const li = el('li', 'task state-' + task.state);
		const head = el('div', 'task-head');
		const words = el('div');
		words.appendChild(el('div', 'task-title', task.title || task.id));
		const meta = [task.stateLabel || task.state];
		if (!finished) {
			if (task.percent > 0) meta.push(Math.round(task.percent) + '%');
			if (task.speedText) meta.push(task.speedText);
			if (task.etaText) meta.push(task.etaText);
		}
		if (task.sizeText) meta.push(task.sizeText);
		words.appendChild(el('div', 'task-meta', meta.join(' · ')));
		if (task.message) words.appendChild(el('div', 'task-meta', task.message));
		head.appendChild(words);
		const actions = el('div', 'task-actions');
		actions.appendChild(el('span', 'tag', task.install ? 'install' : 'FTP'));
		if (!finished) {
			const cancel = el('button', 'ghost small', 'Cancel');
			cancel.addEventListener('click', () => act('/api/queue', { action: 'cancel', id: task.id }).then(refresh));
			actions.appendChild(cancel);
		} else if (task.state === 'error' || task.state === 'cancelled') {
			const retry = el('button', 'ghost small', 'Retry');
			retry.addEventListener('click', () => act('/api/queue', { action: 'retry', id: task.id }).then(refresh));
			actions.appendChild(retry);
		}
		head.appendChild(actions);
		li.appendChild(head);
		if (!finished) {
			const bar = el('div', 'bar');
			const fill = el('div');
			fill.style.width = Math.max(0, Math.min(100, task.percent || 0)) + '%';
			bar.appendChild(fill);
			li.appendChild(bar);
		}
		return li;
	}

	function fillList(list, empty, items, render) {
		list.replaceChildren(...items.map(render));
		empty.hidden = items.length > 0;
	}

	function render(state) {
		const app = state.app || {};
		const console = app.console || {};
		$('console-name').textContent = console.name || 'No console chosen';
		$('console-address').textContent = console.address || '';
		const services = app.services || {};
		for (const key of ['remotePlay', 'ftp', 'installer']) {
			const node = $('svc-' + key);
			const service = services[key] || {};
			node.className = 'service ' + (service.state || 'unknown');
			node.title = service.hint || '';
		}
		$('pause').textContent = app.queuePaused ? 'Resume' : 'Pause';
		$('pause-reason').hidden = !app.queuePaused && !app.waitingForInstaller;
		// While it waits, how to turn the installer on says more than the queue's own reason, and often the same.
		const installer = services.installer || {};
		$('pause-reason').textContent = (app.waitingForInstaller && installer.state !== 'available' && installer.hint) || app.pauseReason || '';
		fillList($('queue'), $('queue-empty'), app.queue || [], (t) => taskItem(t, false));
		fillList($('history'), $('history-empty'), app.history || [], (t) => taskItem(t, true));

		$('limit').textContent = 'Largest file: ' + bytes(state.maxUploadBytes || 0);
		if (!ftpDirTouched && app.uploadDirectory) $('ftp-dir').value = app.uploadDirectory;
		$('send-ftp').disabled = !app.canUseFtp;

		const uploads = state.uploads || [];
		for (const id of [...chosen]) if (!uploads.some((u) => u.id === id)) chosen.delete(id);
		fillList($('uploads'), $('uploads-empty'), uploads, (upload) => {
			const li = el('li');
			const label = el('label', 'pick');
			const box = el('input');
			box.type = 'checkbox';
			box.checked = chosen.has(upload.id);
			box.addEventListener('change', () => {
				if (box.checked) chosen.add(upload.id); else chosen.delete(upload.id);
				updateSendBox();
			});
			label.appendChild(box);
			label.appendChild(el('span', 'task-title', (upload.folder ? '📁 ' : '') + upload.name));
			label.appendChild(el('span', 'task-meta', (upload.folder ? upload.files + ' files · ' : '') + bytes(upload.bytes)));
			if (upload.hasPkg) label.appendChild(el('span', 'tag', 'pkg'));
			li.appendChild(label);
			return li;
		});
		updateSendBox();
	}

	function updateSendBox() {
		const uploads = (lastState && lastState.uploads) || [];
		const picked = uploads.filter((u) => chosen.has(u.id));
		$('send-box').hidden = picked.length === 0;
		$('send-install').disabled = picked.length === 0 || !picked.every((u) => u.hasPkg);
	}

	async function refresh() {
		const { status, data } = await api('/api/state').catch(() => ({ status: 0 }));
		if (status !== 200) return;
		lastState = data;
		render(data);
	}

	async function send(target) {
		const body = { ids: [...chosen], target };
		if (target === 'ftp') body.directory = $('ftp-dir').value.trim();
		const { status, data } = await api('/api/send', body);
		$('send-result').textContent = status === 202
			? data.queued + ' sent to the queue on the PC.'
			: (busy(status, data) || data.error || 'Could not send.');
		if (status === 202) chosen.clear();
		refresh();
	}
	$('send-install').addEventListener('click', () => send('install'));
	$('send-ftp').addEventListener('click', () => send('ftp'));
	$('ftp-dir').addEventListener('input', () => { ftpDirTouched = true; });

	// One file at a time, straight from the phone's storage: no copy in memory.
	function uploadOne(file, relative, batch, row) {
		return new Promise((resolve) => {
			const xhr = new XMLHttpRequest();
			const query = '?path=' + encodeURIComponent(relative) + (batch ? '&batch=' + batch : '');
			xhr.open('POST', '/api/upload' + query);
			xhr.setRequestHeader('Content-Type', 'application/octet-stream');
			xhr.setRequestHeader('X-OrbisLink-CSRF', csrf);
			xhr.upload.onprogress = (event) => {
				if (event.lengthComputable) row.fill.style.width = (100 * event.loaded / event.total) + '%';
			};
			xhr.onload = () => {
				let data = {};
				try { data = JSON.parse(xhr.responseText); } catch (e) { /* empty */ }
				const ok = xhr.status === 201;
				row.meta.textContent = ok
					? 'On the PC' + (data.renamed ? ' as ' + data.name : '') + ' · ' + bytes(data.bytes)
					: busy(xhr.status, data) || 'Failed: ' + (data.error || xhr.status);
				if (!ok) row.li.classList.add('failed');
				row.fill.style.width = ok ? '100%' : row.fill.style.width;
				if (xhr.status === 401) showLogin();
				resolve(ok);
			};
			xhr.onerror = () => { row.meta.textContent = 'Failed: connection lost'; row.li.classList.add('failed'); resolve(false); };
			xhr.send(file);
		});
	}

	function transferRow(name, size) {
		const li = el('li', 'task');
		li.appendChild(el('div', 'task-title', name));
		const meta = el('div', 'task-meta', 'Waiting · ' + bytes(size));
		li.appendChild(meta);
		const bar = el('div', 'bar');
		const fill = el('div');
		bar.appendChild(fill);
		li.appendChild(bar);
		$('transfers').prepend(li);
		return { li, meta, fill };
	}

	async function uploadAll(files, folder) {
		const limit = (lastState && lastState.maxUploadBytes) || Infinity;
		const batch = folder ? Math.random().toString(36).slice(2, 12) : '';
		for (const file of files) {
			const relative = folder && file.webkitRelativePath ? file.webkitRelativePath : file.name;
			const row = transferRow(relative, file.size);
			if (file.size > limit) {
				row.meta.textContent = 'Too large for the limit set on the PC';
				row.li.classList.add('failed');
				continue;
			}
			row.meta.textContent = 'Sending · ' + bytes(file.size);
			await uploadOne(file, relative, batch, row);
		}
		refresh();
	}

	$('pick-files').addEventListener('change', (event) => {
		uploadAll([...event.target.files], false);
		event.target.value = '';
	});
	$('pick-folder').addEventListener('change', (event) => {
		uploadAll([...event.target.files], true);
		event.target.value = '';
	});
	// Folder picking where the browser has it (not iOS Safari).
	if (!('webkitdirectory' in document.createElement('input'))) $('folder-label').hidden = true;

	start();
})();
