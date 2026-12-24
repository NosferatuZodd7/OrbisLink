// SPDX-License-Identifier: AGPL-3.0-or-later
// The OrbisLink phone page: pairing, the queue every second, uploads.
// Everything the server says is put in with textContent, never as HTML.
'use strict';

(function () {
	const $ = (id) => document.getElementById(id);
	const portuguese = /^pt/i.test(navigator.language);
	const calm = matchMedia('(prefers-reduced-motion: reduce)');

	// ---- Words -----------------------------------------------------------
	const WORDS = {
		pairTitle: ['Emparelha com o PC', 'Pair with the PC'],
		pairHelp: ['Escreve o código que está no PC, em Definições, Telemóvel e TV.', 'Enter the code shown on the PC, in Settings, Phone and TV.'],
		pair: ['Emparelhar', 'Pair'],
		code: ['Código de emparelhamento', 'Pairing code'],
		staysPaired: ['Fica emparelhado até saíres, a sessão acabar ou o PC o desligar.', 'It stays paired until you sign out, the session ends or the PC disconnects it.'],
		wrong: ['Código errado.', 'Wrong code.'],
		triesLeft: ['Código errado. Tens mais {n} tentativas.', 'Wrong code. {n} tries left.'],
		lastTry: ['Código errado. Tens mais uma tentativa.', 'Wrong code. One try left.'],
		locked: ['Códigos errados a mais. Espera {n} s.', 'Too many wrong codes. Wait {n} s.'],
		unlocked: ['Já podes tentar outra vez.', 'You can try again now.'],
		pairFailed: ['Não foi possível emparelhar.', 'Pairing failed.'],
		signOut: ['Sair', 'Sign out'],
		installer: ['Instalador', 'Installer'],
		noConsole: ['Sem consola', 'No console'],
		available: ['Pronto', 'Ready'], checking: ['A verificar', 'Checking'], unavailable: ['Não responde', 'No answer'], unknown: ['Desconhecido', 'Unknown'], 'not-applicable': ['Não se aplica', 'Not used'],
		sayReady: ['Tudo pronto', 'All ready'], sayPartly: ['Falta um serviço', 'A service is missing'], sayChecking: ['A procurar a consola', 'Looking for the console'],
		sayOff: ['A consola não responde', 'The console does not answer'], sayOffMore: ['Confirma que está ligada e na mesma rede.', 'Check that it is on, on the same network.'],
		sayNone: ['Escolhe uma consola no PC', 'Choose a console on the PC'],
		sayLost: ['Sem ligação ao PC', 'No connection to the PC'], sayLostMore: ['Confirma que o OrbisLink está aberto e que estás na rede de casa.', 'Check that OrbisLink is open and that you are on the home network.'],
		sayUpload: ['A enviar para o PC', 'Sending to the PC'], saySaving: ['A guardar no PC', 'Saving on the PC'], sayRefused: ['O ficheiro não chegou', 'The file did not arrive'],
		saySending: ['A enviar para a consola', 'Sending to the console'], sayInstalling: ['A instalar na consola', 'Installing on the console'], sayValidating: ['A verificar o ficheiro', 'Checking the file'],
		sayPending: ['À espera na fila', 'Waiting in the queue'], sayPaused: ['Fila em pausa', 'Queue paused'], sayInstaller: ['À espera do instalador', 'Waiting for the installer'], sayDone: ['Concluído', 'Done'],
		pause: ['Pausar', 'Pause'], resume: ['Retomar', 'Resume'], pauseSends: ['Pausar envios', 'Pause sending'], resumeSends: ['Retomar envios', 'Resume sending'], sendsWait: ['Os envios esperam; a\u00a0conversão continua.', 'Sending waits; the conversion goes on.'], cancel: ['Cancelar', 'Cancel'], retry: ['Repetir', 'Retry'],
		queue: ['Fila', 'Queue'], received: ['Recebidos', 'Received'], finished: ['Terminados', 'Finished'],
		queueEmpty: ['Nada à espera nem a decorrer.', 'Nothing waiting or under way.'],
		uploadsEmpty: ['Ainda não chegou nada deste telemóvel. O que enviares aparece aqui.', 'Nothing received from this phone yet. What you send appears here.'],
		historyEmpty: ['Ainda não acabou nenhum envio.', 'No finished jobs.'],
		pending: ['À espera', 'Waiting'], validating: ['A verificar', 'Checking'], sending: ['A enviar', 'Sending'], installing: ['A instalar', 'Installing'], completed: ['Concluído', 'Done'], error: ['Falhou', 'Failed'], cancelled: ['Cancelado', 'Cancelled'],
		toInstall: ['Instalação', 'Install'], overFtp: ['FTP', 'FTP'], left: ['faltam {n}', '{n} left'],
		sendFiles: ['Enviar ficheiros', 'Send files'], folder: ['Pasta', 'Folder'], sendFolder: ['Enviar uma pasta', 'Send a folder'],
		limit: ['Vão primeiro para o PC. Até {n} por ficheiro.', 'They go to the PC first. Up to {n} per file.'],
		files: ['{n} ficheiros', '{n} files'], inFolder: ['Pasta', 'Folder'],
		chosen: ['{n} escolhidos, {size}', '{n} chosen, {size}'], chosenOne: ['1 escolhido, {size}', '1 chosen, {size}'],
		install: ['Instalar na consola', 'Install on the console'], ftpDir: ['Pasta na consola', 'Folder on the console'], sendFtp: ['Enviar por FTP', 'Send over FTP'],
		onlyPkg: ['Só se instalam ficheiros pkg.', 'Only pkg files can be installed.'], noFtp: ['O FTP da consola não responde.', 'FTP on the console does not answer.'],
		queued: ['{n} na fila do PC', '{n} in the queue on the PC'], notSent: ['Não foi possível enviar.', 'Could not send.'],
		noAnswer: ['O PC não respondeu.', 'The PC did not answer.'],
		waiting: ['À espera', 'Waiting'], arrived: ['Chegou ao PC', 'On the PC'], arrivedAs: ['Chegou ao PC como {n}', 'On the PC as {n}'], goesNext: ['Vai a seguir ao envio que está a decorrer.', 'It goes after the upload under way.'], andMore: ['{name}, mais {n} à espera', '{name}, {n} more waiting'],
		library: ['Biblioteca', 'Library'], onThisPc: ['No PC', 'On the PC'], onConsole: ['Na consola', 'On the console'],
		search: ['Procurar', 'Search'], closeSearch: ['Fechar', 'Close'], searchPc: ['Procurar neste PC', 'Search this PC'], searchConsole: ['Procurar na consola', 'Search the console'],
		game: ['Jogo', 'Game'], update: ['Atualização', 'Update'], addon: ['Extra', 'Add-on'], ps1: ['Disco PS1', 'PS1 disc'], ps2: ['Disco PS2', 'PS2 disc'],
		archive: ['Arquivo {n}', '{n} archive'], volumes: ['{n} volumes', '{n} volumes'], parts: ['Pacote em {n} partes', 'Package in {n} parts'], folderPs5: ['Pasta de jogo PS5', 'PS5 game folder'],
		installed: ['Instalado', 'Installed'], onlyPs5: ['Só PS5', 'PS5 only'], unreadable: ['Não se consegue ler', 'Cannot be read'],
		inTheApp: ['Instalam-se na app do PC', 'Installed in the PC app'], inTheAppMore: ['Arquivos, pacotes em partes e pastas de PS5.', 'Archives, packages in parts and PS5 folders.'],
		goesTo: ['O que escolheres vai para a {n}.', 'What you choose goes to {n}.'], alreadyThere: ['Instalam-se na {n}, sem enviar nada.', 'They install on {n}, with nothing to send.'],
		installOn: ['Instalar na {n}', 'Install on {n}'], convertInstall: ['Converter e instalar', 'Convert and install'], sendInstall: ['Enviar e instalar', 'Send and install'], clear: ['Limpar', 'Clear'],
		orderAll: ['Por esta ordem: jogo, atualização, extras.', 'In this order: game, update, add-ons.'],
		orderHere: ['Já lá estão: o PC não envia nada.', 'Already there: the PC sends nothing.'],
		orderOne: ['O PC envia e instala. Vês o progresso na fila.', 'The PC sends and installs. The queue shows how far it is.'],
		orderDisc: ['O PC converte o disco e instala-o na {n}. Pode demorar; a fila mostra em que ponto está.', 'The PC converts the disc and installs it on {n}. It can take a while; the queue shows how far it is.'],
		orderFirst: ['O PC converte o disco e instala-o na {n}. A primeira conversão também descarrega os ficheiros do emulador (cerca de 109 MB, só uma vez).', 'The PC converts the disc and installs it on {n}. The first conversion also downloads the emulator files (about 109 MB, only once).'],
		noFolders: ['Escolhe no PC as pastas dos jogos', 'Choose your game folders on the PC'],
		noFoldersMore: ['Em Definições, Telemóvel e TV, carrega em Adicionar pasta. Os jogos aparecem aqui logo a seguir.', 'In Settings, Phone and TV, press Add folder. The games appear here right away.'],
		noGames: ['Não há jogos nessas pastas', 'No games in those folders'], noGamesMore: ['Aparecem aqui os pacotes .pkg e os discos de PS1 e PS2 que lá puseres.', 'The .pkg packages and PS1 and PS2 discs you put there appear here.'],
		noneOnConsole: ['Não há pacotes na consola', 'No packages on the console'], noneOnConsoleMore: ['Aparecem aqui os ficheiros .pkg da memória e dos discos USB da consola.', 'The .pkg files in the memory and on the USB drives of the console appear here.'],
		reading: ['A ler os jogos', 'Reading the games'], nothingFound: ['Nada com «{n}»', 'Nothing with “{n}”'], nothingFoundMore: ['Procura por outra parte do nome.', 'Try another part of the name.'],
		ps4Here: ['Numa PS4, instalam-se na própria consola: Definições de depuração, Package Installer.', 'On a PS4 these are installed on the console itself: Debug Settings, Package Installer.'],
		askConverted: ['Este jogo já foi convertido', 'This game was converted before'], askConvertedMore: ['O que queres enviar para a {n}?', 'What do you want to send to {n}?'],
		askReuse: ['Usar o pacote existente', 'Use the existing package'], askReuseMore: ['Só envia e instala.', 'Only sends and installs.'], askAgain: ['Converter de novo', 'Convert again'], askAgainMore: ['O PC repete tudo. Demora mais.', 'The PC starts over. Slower.'],
		sayConverting: ['A converter no PC', 'Converting on the PC'], sayFetching: ['A descarregar o emulador', 'Downloading the emulator'], converting: ['A converter', 'Converting'], stepConvert: ['Converter', 'Convert'], stepSend: ['Enviar', 'Send'], stepInstall: ['Instalar', 'Install'],
		toConvert: ['Conversão', 'Conversion'],
		// Said instead, when it is the TV that serves this page.
		sayLostTv: ['A TV deixou de responder', 'The TV stopped answering'], sayLostMoreTv: ['Abre a app OrbisLink na TV: esta página volta a ligar-se sozinha.', 'Open the OrbisLink app on the TV: this page connects again by itself.'],
		sayUploadTv: ['A enviar pela TV', 'Sending through the TV'], passing: ['Deixa abertas a app da TV e esta página até acabar.', 'Leave the TV app and this page open until it ends.'],
		sendFilesTv: ['Enviar um .pkg', 'Send a .pkg'], limitTv: ['Vai pela TV para a consola. A TV não guarda cópia.', 'It goes through the TV to the console. The TV keeps no copy.'],
		orderHereTv: ['Já lá estão: a TV não envia nada.', 'Already there: the TV sends nothing.'], noAnswerTv: ['A TV não respondeu.', 'The TV did not answer.'], queuedTv: ['{n} na fila da TV', '{n} in the queue on the TV'],
		needsPc: ['As pastas do PC e a conversão de discos estão na página do PC, com ele ligado.', 'The folders on the PC and converting discs are in the page of the PC, while it is on.'],
		stopped: ['O envio parou e nada foi instalado. Quando a TV voltar, envia o ficheiro outra vez.', 'Sending stopped and nothing was installed. When the TV is back, send the file again.'],
		linkedPc: ['Ligado ao PC', 'Linked to the PC'], linkedTv: ['Ligado à TV', 'Linked to the TV'], unlinkedPc: ['PC sem resposta', 'PC not answering'], unlinkedTv: ['TV sem resposta', 'TV not answering'],
		noName: ['Consola sem nome', 'Unnamed console'], whichTitle: ['Que consola queres ver?', 'Which console do you want to see?'], whichMore: ['Mudar de consola não mexe no que já está na fila.', 'Changing console leaves the queue as it is.'],
		answers: ['Responde', 'Answers'], isOff: ['Desligada', 'Off'], jobs: ['{n} na fila', '{n} in the queue'],
		captures: ['Capturas', 'Captures'], everything: ['Tudo', 'All'], photos: ['Imagens', 'Pictures'], videos: ['Vídeos', 'Videos'], reread: ['Ler a consola outra vez', 'Read the console again'],
		today: ['Hoje', 'Today'], yesterday: ['Ontem', 'Yesterday'], noGame: ['Outras', 'Others'], photo: ['Imagem', 'Picture'], video: ['Vídeo', 'Video'],
		capturesHere: ['Estão na consola. O PC não guarda cópia.', 'They are on the console. The PC keeps no copy.'], capturesHereTv: ['Estão na consola. A TV não guarda cópia.', 'They are on the console. The TV keeps no copy.'],
		ps5Captures: ['A PS5 cifra os originais. O que se consegue ver são as imagens pequenas que ela própria faz.', 'A PS5 encrypts the originals. What can be seen are the small pictures it makes itself.'],
		ps5Originals: ['Para teres os originais, copia-os na consola para uma pen USB, na Galeria multimédia.', 'To have the originals, copy them to a USB drive on the console, in Media Gallery.'],
		capturesOff: ['Liga as Capturas no PC', 'Turn on Captures on the PC'], capturesOffMore: ['No OrbisLink do PC, em Definições, Telemóvel e TV, abre as Permissões de «{n}» e liga Capturas.', 'In OrbisLink on the PC, in Settings, Phone and TV, open the Permissions of “{n}” and turn on Captures.'],
		capturesOffTv: ['Liga as Capturas na TV', 'Turn on Captures on the TV'], capturesOffMoreTv: ['Na app da TV, em Definições, Página para o telemóvel, abre as Permissões de «{n}» e liga Capturas. Aparecem aqui logo a seguir.', 'In the TV app, in Settings, Phone page, open the Permissions of “{n}” and turn on Captures. They appear here right away.'],
		prev: ['Anterior', 'Previous'], next: ['Seguinte', 'Next'], placeOf: ['{n} de {of}', '{n} of {of}'], saveHere: ['Guardar no telemóvel', 'Save on the phone'], savesHere: ['Na consola fica como está.', 'On the console it stays as it is.'],
		playPause: ['Pausa', 'Pause'], playGo: ['Reproduzir', 'Play'], playBack: ['Recuar 10 segundos', 'Back 10 seconds'], playOn: ['Avançar 10 segundos', 'Forward 10 seconds'], playTime: ['Tempo do vídeo', 'Time in the video'], playStart: ['Voltar ao início', 'Back to the start'],
		noCaptures: ['Ainda não há capturas', 'No captures yet'], noCapturesMore: ['As imagens e os vídeos que gravares na consola aparecem aqui.', 'The pictures and videos you save on the console appear here.'], readingCaptures: ['A ler as capturas', 'Reading the captures'], capturesFailed: ['Não foi possível ler as capturas', 'The captures could not be read'], capturesFailedMore: ['Confirma que a consola está ligada, com o FTP a funcionar.', 'Check that the console is on, with FTP running.'], gamesFailed: ['Não foi possível ler os jogos', 'The games could not be read'],
		askSameOther: ['Outro aparelho já está a instalar este jogo', 'Another device is already installing this game'], letItEndOther: ['Deixar acabar', 'Let it finish'], codeShort: ['O código tem 6 a 8 algarismos.', 'The code has 6 to 8 digits.'],
		saved: ['A guardar. Procura-a nas transferências do telemóvel.', 'Saving. Look in the phone\'s downloads.'], cannotPlay: ['Não foi possível reproduzir este vídeo.', 'This video could not be played.'], refused: ['O PC não aceitou o pedido.', 'The PC did not accept that.'],
		noJump: ['O FTP desta consola não deixa saltar: o vídeo vê-se desde o início.', 'FTP on this console cannot jump: the video plays from the start.'],
		allConsoles: ['Todas as consolas', 'All consoles'], onlyOne: ['Só a {n}', 'Only {n}'], pauseHere: ['Pausar', 'Pause'], inSeveral: ['Em {n} consolas', 'On {n} consoles'], cancelAll: ['Cancelar em todas', 'Cancel on all'],
		elsewhere: ['Noutro aparelho', 'On another device'], elsewhereMore: ['Só para ver. Pausa ou cancela onde começou.', 'View only. Pause or cancel it where it started.'],
		lastOnes: ['Últimos', 'Latest'], clearHistory: ['Limpar histórico', 'Clear history'],
		fromPc: ['Começou no PC', 'Started on the PC'], fromOtherPc: ['Começou noutro PC', 'Started on another PC'], fromTv: ['Começou na TV', 'Started on the TV'], fromPhonePc: ['Telemóvel, pelo PC', 'Phone, through the PC'], fromPhoneTv: ['Telemóvel, pela TV', 'Phone, through the TV'],
		silentPc: ['Sem notícias do PC', 'No news from the PC'], silentOtherPc: ['Sem notícias do outro PC', 'No news from the other PC'], silentTv: ['Sem notícias da TV', 'No news from the TV'], silentPhonePc: ['Sem notícias do PC', 'No news from the PC'], silentPhoneTv: ['Sem notícias da TV', 'No news from the TV'],
		doing_install: ['A instalar', 'Installing'], doing_send: ['A enviar', 'Sending'], doing_uninstall: ['A desinstalar', 'Uninstalling'], did_install: ['Instalado', 'Installed'], did_send: ['Enviado', 'Sent'], did_uninstall: ['Desinstalado', 'Uninstalled'], stoppedAt: ['Ficou em {n}%', 'It was at {n}%'],
		unsureOld: ['Um PC ou uma TV com uma versão antiga do OrbisLink pode estar a trabalhar sem aparecer aqui.', 'A PC or a TV with an older version of OrbisLink may be working and not appear here.'],
		unsureFtp: ['{n}: o FTP não responde, não se sabe o que outros aparelhos lá fazem.', '{n}: FTP does not answer, so what other devices do there is not known.'],
		askSameTv: ['A TV já está a instalar este jogo', 'The TV is already installing this game'], askSameMore: ['Na {n}. Se o instalares também daqui, um dos dois pode falhar.', 'On {n}. If you install it from here too, one of the two may fail.'],
		letItEnd: ['Deixar a TV acabar', 'Let the TV finish'], anyway: ['Instalar na mesma', 'Install anyway'],
		chooseConsoles: ['Escolher consolas', 'Choose consoles'], whereTitle: ['Instalar em que consolas?', 'Install on which consoles?'], installOnN: ['Instalar em {n} consolas', 'Install on {n} consoles'], packages: ['{n} pacotes', '{n} packages'], firmware: ['firmware {n}', 'firmware {n}'],
		free: ['{n} livres', '{n} free'], freeUnknown: ['Espaço: não se sabe', 'Space: not known'], installerReady: ['Instalador pronto', 'Installer ready'], lacks: ['Não cabe: faltam {n}', 'It does not fit: {n} short'], installerNo: ['O instalador não responde', 'The installer does not answer'], gameThere: ['Instalado: pode ter de ser apagado', 'Installed: may have to be deleted'], inPause: ['Em pausa', 'Paused'],
		failed: ['Falhou: {n}', 'Failed: {n}'], connectionLost: ['Falhou: perdeu-se a ligação', 'Failed: connection lost'], tooLarge: ['Maior do que o limite do PC ({n})', 'Larger than the limit on the PC ({n})'],
	};
	// What the PC is known to say, in its own language: the page says it in the phone's. The rest is shown as it comes.
	const KNOWN = [
		['Pausada neste telemóvel', 'Paused from this phone'],
		['Pausada por ti', 'Paused by you', 'Pausado pelo utilizador'],
		['A consola está desligada ou fora da rede.', 'The console is off or not on the network.'],
		['A consola não respondeu. Confirma que está ligada.', 'The console did not answer. Check that it is on.'],
		['O instalador não responde', 'The installer does not answer'],
		['não há espaço', 'no space', 'Not enough space on the console'],
		// The refusals of the page's own server, which are always in English.
		['não há espaço livre suficiente no PC', 'not enough free space on this PC'],
		['maior do que o limite do PC', 'larger than the limit on the PC', 'file larger than the limit'],
		['o PC não aceita este nome de ficheiro', 'the PC does not take this file name', 'bad file name'],
		['o envio parou a meio', 'the upload stalled', 'upload stalled'],
		['há um ficheiro no lugar dessa pasta', 'a file is in the way of that folder'],
		['já existe um ficheiro com esse nome', 'a file with that name is there already', 'a file with that name appeared meanwhile', 'no free name'],
		['o PC não conseguiu guardar o ficheiro', 'the PC could not save the file', 'the incoming folder cannot be made', 'cannot write to the incoming folder', 'the file could not be written whole', 'the file could not be put in place'],
		['é preciso emparelhar outra vez', 'this phone has to be paired again', 'pairing needed'],
		['o PC não tem pasta para receber ficheiros', 'the PC has no folder to receive files', 'no incoming folder set'],
		['Essa pasta na consola não é válida.', 'That folder on the console is not valid.', 'bad folder on the console'],
		['O FTP da consola não responde.', 'FTP on the console does not answer.', 'FTP is not running on the console'],
	];
	const bare = (text) => text.trim().replace(/\.$/, '');
	const own = (text) => { const known = KNOWN.find((all) => all.some((one) => bare(one) === bare(text || ''))); return known ? known[portuguese ? 0 : 1] : text || ''; };
	// Why the PC refused: in the page's language, or only that it did.
	const wrong = (data, or) => { const text = own(data.error); return !text ? say(or) : portuguese && text === data.error && !KNOWN.some((all) => all.includes(text)) ? say('refused') : text; };
	const byTv = () => ((typeof lastState !== 'undefined' && lastState || {}).server || {}).kind === 'tv';
	const say = (key, values) => (byTv() && WORDS[key + 'Tv'] || WORDS[key] || [key, key])[portuguese ? 0 : 1].replace(/\{(\w+)\}/g, (_, k) => values[k]);
	const figure = (text) => !text || text === '—' ? '' : text; // the PC's dash is a figure it does not have
	const number = (text) => portuguese ? String(text).replace(/(\d)\.(\d)/g, '$1,$2') : String(text);
	document.documentElement.lang = portuguese ? 'pt-PT' : 'en';
	const translate = () => { for (const node of document.querySelectorAll('[data-t]')) node.textContent = say(node.dataset.t); };
	let lastState = null; translate();
	$('code').setAttribute('aria-label', say('code'));
	$('pick-folder').setAttribute('aria-label', say('sendFolder'));
	$('search-open').setAttribute('aria-label', say('search'));
	for (const [id, key] of [['reread', 'reread'], ['play-back', 'playBack'], ['play-on', 'playOn'], ['play-go', 'playPause'], ['play-track', 'playTime']]) $(id).setAttribute('aria-label', say(key));

	// A short screen is told once for each width: the browser's bars come and go while scrolling, and the page must not jump with them.
	// Growing by more than those bars is another window: a split screen that was left.
	let told = 0, high = 0, short = false;
	function shape() {
		const root = document.documentElement;
		if (root.clientWidth === told && innerHeight <= high + 150) return;
		told = root.clientWidth; high = innerHeight; short = innerHeight <= 760;
		root.classList.toggle('short', short); root.classList.toggle('tiny', innerHeight <= 600);
	}
	shape();
	addEventListener('resize', shape);

	function bytes(n) {
		const units = ['B', 'KB', 'MB', 'GB', 'TB'];
		let i = 0;
		while (n >= 1024 && i < units.length - 1) { n /= 1024; ++i; }
		return number((i ? n.toFixed(1).replace('.0', '') : n) + ' ' + units[i]);
	}

	// ---- The field: a matrix of lights that draws what the PC is doing ------
	// A scene is one small function of the time t: it asks for lights with light(x, y, level, colour), in dots from the
	// top left, and PLAY says which scenes a state shows. To add one: write the function, name it in PLAY.
	// Every light then moves towards what was asked, fast up and slowly down like phosphor, green first and blue last,
	// so shapes glide between dots and leave a violet trail. The loop stops when nothing moves.
	const field = (() => {
		const canvas = $('field'), g = canvas.getContext('2d', { alpha: false });
		// Under the glow they come out as the colours of the sheet: --ok, --warn, --bad.
		const COLOURS = { white: [0.93, 0.94, 1], violet: [0.61, 0.53, 1], cyan: [0.35, 0.84, 1], ok: [0.24, 0.73, 0.52], warn: [0.79, 0.59, 0.18], bad: [0.8, 0.36, 0.38], dim: [0.54, 0.53, 0.75] };
		const { white: WHITE, violet: VIOLET, cyan: CYAN, ok: OK, warn: WARN, bad: BAD, dim: DIM } = COLOURS;
		const { min, max, abs, sin, cos, exp, sqrt, floor, round, PI } = Math;
		const layer = (w, h) => { const c = document.createElement('canvas'); c.width = max(1, w); c.height = max(1, h); return c.getContext('2d'); };
		const grain = Float32Array.from({ length: 4096 }, Math.random), rough = (n) => grain[n & 4095];

		// The grid: P real pixels for each dot, u dots for each unit the scenes are measured in (5.5 px on a phone).
		let cols = 0, rows = 0, P = 0, pitch = 0, u = 1, offX = 0, offY = 0;
		let goal = [], lit = [], slip = [], image = null, dots = null, halo = null, glass = null;
		let mid = 0, base = 0, side = 3, lampY = 0, lampStep = 0, middle = 0, covered = 0;
		let view = { kind: 'dark', lamps: [], text: '' }, clock = 0, wall = 0, pace = 0, since = 0, found = 0, percent = 0, glide = 0, speed = 0.4, last = 0, frame = 0;
		let turn = 0, coming = 0, turned = 0, band = -1, clipTop = 0, clipEnd = 0, firmTop = 0, firmEnd = 0, gain = 1, wrote = 0, disc = null;
		// When it was last touched or changed, until when the picture moves, the pause between two frames (in ms), and how far a slow phone made it give way.
		let stirred = 0, until = 0, nap = 0, asked = 0, level = 0;
		const ripples = [], written = [], masks = new Map(), mix = [0, 0, 0];

		function resize(again) {
			const box = canvas.getBoundingClientRect(), dpr = min(3, devicePixelRatio || 1);
			if (box.width < 100 || box.height < 60) return;
			const unit = max(5.5, min(9, box.width / 78, box.height / 40)), full = max(3, round(unit / (level > 1 ? 1.15 : 2.4) * dpr));
			pitch = full / dpr; P = max(3, round(full * [1, 0.67, 0.45, 0.45][level])); u = unit / pitch;
			// An odd number of columns, so that one stands exactly in the middle; whole dots counted from the bottom.
			const w = round(box.width * P / pitch), h = round(box.height * P / pitch), c = floor(box.width / pitch / 2 - 0.5) * 2 + 1, r = floor(box.height / pitch), other = again || w !== canvas.width || h !== canvas.height;
			if (c !== cols || r !== rows) {
				cols = c; rows = r;
				goal = new Float32Array(c * r * 3); lit = new Float32Array(c * r * 3); slip = new Float32Array(r);
				dots = layer(c, r); image = dots.createImageData(c, r); for (let i = 3; i < image.data.length; i += 4) image.data[i] = 255; halo = layer(c >> 1, r >> 1);
				// What is written stays written, in the new size.
				masks.clear(); for (const w of written) if (w) { w.at = -9; w.was = null; }
			}
			mid = (c - 1) / 2;
			// The names stand on the grid too: each column is a whole number of dots, its light is over its centre.
			const services = $('services'), room = services.clientWidth;
			lampStep = 0; side = round(3 * u); base = rows - round(3 * u); lampY = rows;
			if (room) {
				const pad = parseFloat(getComputedStyle(services).paddingLeft);
				lampStep = floor((room - 2 * pad) / 3 / pitch); side = round(pad / pitch);
				services.style.setProperty('--col', lampStep * pitch + 'px');
				lampY = rows - round(3.6 * u); base = rows - round(8.6 * u);
			}
			const code = $('code').getBoundingClientRect(); middle = code.height ? round((code.top + code.height / 2 - box.top) / pitch) : base / 2;
			covered = max(0, canvas.closest('.view').querySelector('.sheet').offsetTop - canvas.parentNode.offsetTop - 1);
			if (!other) return;
			canvas.width = w; canvas.height = h; offX = round((w - c * P) / 2); offY = h - r * P;
			// The glass: the colour of the page (--room) with a round hole for each dot, painted once.
			const tile = layer(P, P), hole = tile.createRadialGradient(P / 2, P / 2, 0, P / 2, P / 2, P / 2);
			tile.fillStyle = '#06050D'; tile.fillRect(0, 0, P, P); hole.addColorStop(0.56, '#000'); hole.addColorStop(0.94, '#0000');
			tile.globalCompositeOperation = 'destination-out'; tile.fillStyle = hole; tile.fillRect(0, 0, P, P);
			glass = layer(w, h); glass.translate(offX, offY); glass.fillStyle = glass.createPattern(tile.canvas, 'repeat'); glass.fillRect(-P, -P, w + 2 * P, h + 2 * P);
			// Sizing a canvas empties it: the picture is put back before anyone sees it dark.
			picture(); settle(true); paint(); wake();
		}

		// ---- What a scene draws with. The brightest asker wins, colour by colour.
		function light(x, y, level, c) {
			if (x < 0 || x >= cols || y < clipTop || y >= clipEnd) return;
			const i = (y * cols + x) * 3; level *= gain;
			if (level * c[0] > goal[i]) goal[i] = level * c[0];
			if (level * c[1] > goal[i + 1]) goal[i + 1] = level * c[1];
			if (level * c[2] > goal[i + 2]) goal[i + 2] = level * c[2];
		}
		// A point of light that may stand between dots.
		function point(x, y, level, c) {
			const X = floor(x), Y = floor(y), a = x - X, b = y - Y;
			light(X, Y, level * (1 - a) * (1 - b), c); light(X + 1, Y, level * a * (1 - b), c); light(X, Y + 1, level * (1 - a) * b, c); light(X + 1, Y + 1, level * a * b, c);
		}
		function stroke(ax, ay, bx, by, w, c, level) {
			const lx = bx - ax, ly = by - ay, n = lx * lx + ly * ly || 1, x1 = max(ax, bx) + w + 1, y1 = max(ay, by) + w + 1;
			for (let y = floor(min(ay, by) - w); y < y1; ++y) for (let x = floor(min(ax, bx) - w); x < x1; ++x) {
				const t = max(0, min(1, ((x - ax) * lx + (y - ay) * ly) / n)), dx = x - ax - t * lx, dy = y - ay - t * ly, a = w + 0.5 - sqrt(dx * dx + dy * dy);
				if (a > 0) light(x, y, min(1, a) * level, c);
			}
		}
		function dome(cx, cy, r, c, level) {
			for (let y = floor(cy - r); y <= cy + r + 1; ++y) for (let x = floor(cx - r); x <= cx + r + 1; ++x) { const d = sqrt((x - cx) ** 2 + (y - cy) ** 2), a = r + 0.5 - d; if (a > 0) light(x, y, min(1, a) * level * (1 - 0.3 * d / r), c); }
		}
		// A ring: whole, 'dash', 'sweep' (drawn as far as a, 0 to 1 from the top) or 'comet' (its light is at a).
		function ring(cx, cy, r, w, c, level, how, a) {
			for (let y = floor(cy - r - w); y <= cy + r + w + 1; ++y) for (let x = floor(cx - r - w); x <= cx + r + w + 1; ++x) {
				const k = w + 0.5 - abs(sqrt((x - cx) ** 2 + (y - cy) ** 2) - r); if (k <= 0) continue;
				let part = 1;
				if (how) {
					const at = (Math.atan2(x - cx, cy - y) / PI / 2 + 1) % 1;
					if (how === 'dash') part = max(0, min(1, 1.6 * sin((at * 6 - a) * 2 * PI) + 0.5));
					if (how === 'sweep') part = at <= a ? 1 : 0;
					if (how === 'comet') part = 0.35 + 0.65 * exp(-5 * (((a - at) % 1 + 1) % 1));
				}
				light(x, y, min(1, k) * level * part, c);
			}
		}
		// Letters in the phone's own type, one light for each pixel, with a small delay of its own in each.
		function mask(text, size) {
			const key = text + '/' + size;
			if (!masks.has(key)) {
				const t = layer(Math.ceil(size * text.length) + 4, Math.ceil(size * 1.3)), wide = t.canvas.width; t.font = `600 ${size}px system-ui, -apple-system, "Segoe UI", Roboto, sans-serif`; t.fillStyle = '#fff'; t.fillText(text, 1, size);
				const d = t.getImageData(0, 0, wide, t.canvas.height).data, dots = [];
				for (let i = 3; i < d.length; i += 4) if (d[i] > 40) { const p = (i - 3) / 4, y = floor(p / wide); dots.push([p % wide - 1, y - size, min(1, d[i] / 215), 0.16 * rough(p % wide * 7 + y * 131) + 0.14 * y / size]); }
				if (masks.size > 60) masks.clear();
				masks.set(key, { dots, width: t.measureText(text).width });
			}
			return masks.get(key);
		}
		// Written as an old display does it: from the top, dot by dot, the old letter gives way to the new, each light a little too bright before it settles.
		function glyph(place, text, x, y, size, c, level) {
			const m = mask(text, size), w = written[place] || (written[place] = { text: '', m: null, x: 0, was: null, wasX: 0, at: 0 });
			x = round(x); y = round(y);
			// The old letter dies where it stood: letters differ in width.
			if (w.text !== text) { w.was = w.text && w.m; w.wasX = w.x; w.text = text; w.at = wrote = wall; }
			w.m = m; w.x = x;
			const age = calm.matches ? 9 : wall - w.at;
			for (const d of m.dots) if (age > d[3]) light(x + d[0], y + d[1], d[2] * level * (1 + 0.5 * exp((d[3] - age) * 7)), c);
			if (w.was && age < 0.3) for (const d of w.was.dots) if (age <= d[3]) light(w.wasX + d[0], y + d[1], d[2] * level, c);
			return m.width;
		}

		// ---- The scenes
		// Rings leave the middle: of the code, or of the lights of the services.
		function rings(t) {
			const code = view.kind === 'code', from = code ? middle : lampY;
			for (let y = clipTop; y < min(code ? rows : base, clipEnd); ++y) for (let x = 0; x < cols; ++x) {
				const dx = x - mid, dy = (y - from) * 1.25, v = cos(sqrt(dx * dx + dy * dy) * 0.42 / u - t * 2);
				if (v > 0) light(x, y, v * v * (code ? 0.34 * min(1, abs(y - middle) / 14 / u) : 0.2 + 0.6 * y / base), VIOLET);
			}
		}
		// Everything answers: the app's own spiral, sampled from the icon, seen from the front and turning.
		function spiral(t) {
			const high = lampStep ? base : middle - 9 * u, R = min(high * 0.47, cols * 0.43), cy = high * 0.5;
			if (!disc || R < 9 * u) { rings(t); return; }
			if (!lampStep) { clipTop = max(clipTop, middle); rings(t); clipTop = 0; }
			const a = t * 0.42, ac = cos(a), as = sin(a), S = disc.size;
			for (let y = max(clipTop, floor(cy - R)); y < min(clipEnd, cy + R + 1); ++y) for (let x = max(0, floor(mid - R)); x < min(cols, mid + R + 1); ++x) {
				const X = (x - mid) / R, Y = (y - cy) / R, d = X * X + Y * Y;
				if (d > 1) continue;
				const fx = ((X * ac + Y * as) * 0.5 + 0.5) * (S - 1.01), fy = ((Y * ac - X * as) * 0.5 + 0.5) * (S - 1.01), ix = floor(fx), iy = floor(fy), ax = fx - ix, ay = fy - iy, i = (iy * S + ix) * 3;
				for (let q = 0; q < 3; ++q) mix[q] = (disc.rgb[i + q] * (1 - ax) + disc.rgb[i + 3 + q] * ax) * (1 - ay) + (disc.rgb[i + S * 3 + q] * (1 - ax) + disc.rgb[i + S * 3 + 3 + q] * ax) * ay;
				light(x, y, min(1, (1 - d) * 5), mix);
			}
			// A little dust keeps the same turn, further out.
			for (let i = 0; i < 18; ++i) { const far = R * (1.08 + 0.9 * rough(i)), b = i * 2.4 + t * 0.42 * R / far; point(mid + cos(b) * far, cy + sin(b) * far, 0.3 + 0.3 * rough(i + 60), i % 3 ? VIOLET : CYAN); }
		}
		// The hour, as a recorder on standby shows it, over a floor that comes slowly nearer.
		const SEGMENTS = [119, 36, 93, 109, 46, 107, 123, 37, 127, 111], PLACES = [0, 0, 1, 0, 0, 0, 0, 1, 1, 0, 1, 1, 0, 1, 1, 1, 0, 1, 0, 2, 1, 1, 1, 2, 0, 2, 1, 2];
		const today = new Date();
		function hour(t) {
			const sky = floor(base * 0.66), H = min(base * 0.42, cols * 0.27), W = H * 0.5, gap = W * 0.5, wide = 4 * W + 4.2 * gap, top = (sky - H) / 2 + u, w = 0.95 * u;
			today.setTime(Date.now()); const n = today.getHours() * 100 + today.getMinutes();
			for (let q = 0; q < 4; ++q) {
				const on = SEGMENTS[floor(n / [1000, 100, 10, 1][q]) % 10], x = mid - wide / 2 + q * (W + gap) + (q > 1 ? gap * 1.2 : 0) - H * 0.05;
				for (let s = 0; s < 7; ++s) { const p = s * 4, x0 = PLACES[p] * W, y0 = PLACES[p + 1] * H / 2, x1 = PLACES[p + 2] * W, y1 = PLACES[p + 3] * H / 2, flat = y0 === y1, e = 1.35 * u; stroke(x + x0 + (flat ? e : 0) + (H - y0) * 0.1, top + y0 + (flat ? 0 : e), x + x1 - (flat ? e : 0) + (H - y1) * 0.1, top + y1 - (flat ? 0 : e), w, CYAN, on >> s & 1 ? 0.92 : 0.1); }
			}
			for (const at of [0.3, 0.7]) dome(mid + H * (0.5 - at) * 0.1, top + H * at, 1.1 * u, CYAN, 0.6 + 0.3 * sin(t * 3));
			for (let y = max(sky, clipTop); y <= min(base, clipEnd); ++y) {
				// z is the distance; a line is as wide as one dot sees of it, and lines too close to tell apart melt away.
				const d = y - sky + 1, z = 14 * u / d, far = z + t * 0.45, step = z / d, near = min(1, d / (base - sky) + 0.15), flat = max(0, 1 - abs(far - round(far)) / step / 0.9) * min(1, 0.4 / step), wide = z / 15 / u;
				for (let x = 0; x < cols; ++x) { const X = (x - mid) * wide, slope = sqrt(wide * wide + (X / d) ** 2), across = max(0, 1 - abs(X - round(X)) / slope / 0.9) * min(1, 0.4 / slope); light(x, y, max(flat, across, d === 1 ? 0.5 : 0.34 * exp(-d / 2.5 / u)) * near * (d === 1 ? 5 : 1) * 0.8, VIOLET); }
			}
		}
		// Looking for the console: a needle goes over the scale, as on an old set.
		function search(t) {
			rings(t);
			const x = mid - cos(t * 0.9) * (mid - side);
			for (let i = side; i <= cols - side; i += round(3 * u)) stroke(i, base, i, base - (round((i - side) / round(3 * u)) % 4 ? 2 : 4) * u, 0, DIM, 0.45 + 0.5 * exp(-(((i - x) / 6 / u) ** 2)));
			stroke(x, 3 * u, x, base, 0.35 * u, CYAN, 0.95);
		}
		function ground(from) { for (let x = max(0, floor(from)); x < cols; ++x) light(x, base, 0.35, DIM); }
		// On a low glass the number gives way, so that what moves under it keeps 10 units.
		const figure = () => floor(max(base * 0.5, min(base * 0.78, (base - 13 * u) / 0.73, cols * 0.38))), under = () => round(figure() * 0.73 + 3 * u);
		// On its way to the console: as high as the speed, as far as the job. What has left the crest flies on to the console, at the right edge.
		function wave(t) {
			const high = base - under() - 3 * u, front = percent / 100 * (cols - 1), one = high < 10 * u, lift = high * ((one ? 0.36 : 0.2) + 0.26 * speed);
			ground(front);
			for (let x = 0; x <= front; ++x) {
				const near = front - x, rise = min(1, 0.35 + near / 7 / u), X = x / u;
				const h = max(1, (lift + sin(X * 0.24 - t * 3) * high * 0.11 + sin(X * 0.11 - t * 1.7) * high * 0.07) * rise), flow = max(0, sin(X * 0.3 - t * 5)) * 0.2;
				for (let y = 0; y <= h + 1; ++y) { const crest = 1.2 - abs(h - y) / 0.9 / u; if (y < h) light(x, base - y, 0.16 + flow + 0.2 * y / h + 0.22 * exp(-near / 5 / u), VIOLET); if (crest > 0) light(x, base - y, min(0.9, crest), CYAN); }
				// Two ridges behind it, always a little higher than what is in front of them.
				for (let j = 1, over = h; j <= (one ? 1 : 2); ++j) { over = max(over + 2 * u, (lift + high * 0.2 * j + sin(X * (0.2 - 0.04 * j) - t * (2.6 - 0.7 * j) + j * 2) * high * (0.16 - 0.09 * speed)) * rise); point(x, base - over, (j > 1 ? 0.55 : 0.75) * min(1, near / 12 / u), j > 1 ? DIM : VIOLET); }
			}
			stroke(front, base, front, base - max(1, lift * 0.35), 0.3 * u, CYAN, 1);
			for (let i = 0; i < 30; ++i) {
				const deep = rough(i), p = (rough(i + 50) + t * (0.1 + 0.16 * deep)) % 1, y0 = lift * (0.2 + 0.7 * rough(i + 90)), y1 = high * 0.5;
				for (let tail = 0; tail < 4; ++tail) { const q = p - tail * 0.012; if (q > 0) point(front + q * (cols - front), base - y0 - (y1 - y0) * q * q - sin(q * PI) * high * (0.75 * rough(i + 130) - 0.3), (0.35 + 0.6 * deep) * min(1, q * 8) * (1 - tail * 0.24), deep > 0.55 ? CYAN : VIOLET); }
			}
			for (let y = 0; y < high; ++y) light(cols - 1, base - y, 0.1 + 0.7 * exp(-(((y - high * 0.5) / 5 / u) ** 2)), CYAN);
		}
		// Installing: the block fills between two reels, and the tape goes from one to the other as the job does.
		function reels(t) {
			const high = base - under() - u, R = floor(min(high * 0.5, cols * 0.12)), tall = min(high * 0.8, R * 1.6), done = percent / 100, start = floor(side * 0.6) + 2 * R + 3, end = cols - 1 - start, front = start + done * (end - start);
			for (let x = start; x <= end; ++x) { const near = front - x; light(x, base, near < 0 ? 0.35 : 0.6, near < 0 ? DIM : VIOLET); for (let y = 1; y < tall && near >= 0; ++y) light(x, base - y, min(1, tall - y) * min(1, near) * (0.2 + 0.4 * max(0, sin(y / u * 0.9 + t * 3)) + 0.2 * exp(-near / 5 / u)), VIOLET); }
			stroke(front, base, front, base - tall + 1, 0.3 * u, CYAN, 1);
			for (let i = 0; i < 2; ++i) {
				const x = i ? cols - 1 - start + R + 3 : start - R - 3, y = base - R, r = R * sqrt(0.22 + 0.78 * (i ? done : 1 - done)), hub = R * 0.36, a = t * 14 / r;
				ring(x, y, R, 0.1, DIM, 0.55);
				ring(x, y, (r + hub) / 2, (r - hub) / 2, VIOLET, 0.5);
				ring(x, y, hub, 0.5, WHITE, 0.9);
				for (let s = 0; s < 3; ++s) { const b = a + s * 2 * PI / 3; if (R > 7 * u) stroke(x + cos(b) * hub * 0.4, y + sin(b) * hub * 0.4, x + cos(b) * hub, y + sin(b) * hub, 0.4, WHITE, 0.95); stroke(x + cos(b) * (hub + 2), y + sin(b) * (hub + 2), x + cos(b) * (r - 1), y + sin(b) * (r - 1), 0.5, CYAN, 0.8); }
			}
		}
		// Converting: the disc is read from its hub out, as discs are, and what is read builds the package beside it, light by light.
		function press(t) {
			const high = base - under() - u, R = floor(min(high * 0.5, cols * 0.16)), x = side + R, y = base - R, hub = R * 0.3, done = percent / 100, head = hub + 1 + (R - hub - 1) * done, a = t * 1.1;
			ring(x, y, (head + hub) / 2, (head - hub) / 2, VIOLET, 0.62, 'comet', a % 1);
			ring(x, y, R, 0.1, DIM, 0.6); ring(x, y, hub, 0.45, WHITE, 0.9); ring(x, y, head, 0.25, CYAN, 1);
			for (let r = head + 2.4 * u; r < R; r += 2.4 * u) ring(x, y, r, 0, DIM, 0.3);
			// The package: whole cells of three dots, filled from its foot.
			const cell = max(3, round(2.6 * u)), tall = floor(2 * R / cell), wide = floor(min(cols * 0.34, 2.6 * R) / cell), right = cols - 1 - side, left = right - wide * cell + 1, full = done * tall * wide;
			for (let i = 0; i < tall * wide; ++i) {
				const row = floor(i / wide), c = row % 2 ? wide - 1 - i % wide : i % wide, near = full - i, on = near >= 1 ? 1 : max(0, near);
				for (let q = 0; q < cell - 1; ++q) for (let k = 0; k < cell - 1; ++k) light(left + c * cell + k, base - row * cell - q, on ? (0.42 + 0.14 * sin(row * 0.7 + t * 2) + 0.4 * exp(-near / 3)) * on : 0.13, near < 2 && on ? CYAN : VIOLET);
			}
			const at = floor(min(full, tall * wide - 1) / wide), to = base - at * cell - cell / 2, from = y - head * 0.7, x0 = x + head * 0.8, lift = max(2, min(from, to) - (base - high) - u);
			for (let i = 0; i < 16; ++i) { const p = (rough(i) * 0.4 + i / 16 + t * 0.32) % 1; for (let tail = 0; tail < 4; ++tail) { const q = p - tail * 0.018; if (q > 0) point(x0 + (left - 2 - x0) * q, (from + (0.2 + rough(i + 60)) * head) * (1 - q) + to * q - sin(q * PI) * lift * rough(i + 30), min(1, q * 7) * min(1, (1 - q) * 7) * (0.95 - 0.22 * tail), i % 3 ? CYAN : WHITE); } }
			ground(0);
		}
		function halt(t) {
			const high = (base - under() - u) * 0.3, front = percent / 100 * (cols - 1), b = figure();
			ground(front);
			for (let x = 0; x <= front; ++x) { const h = max(1, high * min(1, 0.35 + (front - x) / 7 / u)); for (let y = 0; y < h; ++y) light(x, base - y, front - x < 1 ? 1 : h - y < 1.3 ? 0.8 : 0.26, WARN); }
			for (const x of [cols - side - 6 * u, cols - side - u]) stroke(x, under() - b * 0.7 + 0.8 * u, x, under() - b * 0.32, 0.8 * u, WARN, 0.85 + 0.12 * sin(t * 2));
		}
		// From this phone to the PC: it rises from the bottom edge, and light goes up through it.
		function tide(t) {
			const surface = base + 1 - percent / 100 * base;
			for (let x = 0; x < cols; ++x) {
				const X = x / u, s = surface + (sin(X * 0.17 + t * 2.2) * 1.3 + sin(X * 0.07 - t * 1.4) * 1.2) * u, back = surface - 2.5 * u + (sin(X * 0.13 - t * 1.6) * 1.6 + sin(X * 0.05 + t)) * u;
				if (percent < 99) point(x, back, 0.5, VIOLET);
				for (let y = max(0, floor(s)); y <= base; ++y) { const deep = (y - s) / u; light(x, y, max(1 - deep / 1.2, 0.15 + 0.16 * max(0, sin(y / u * 0.55 + t * 5 + sin(X * 0.17))) + 0.25 * exp(-deep / 2)) * 0.88, CYAN); }
			}
			for (let i = 0; i < 26; ++i) { const p = (rough(i) + t * (0.12 + 0.2 * rough(i + 40))) % 1, y = base - p * (base - surface + 10 * u); for (let tail = 0; tail < 3; ++tail) point(rough(i + 80) * cols + sin(t + i) * 2, y + tail * 1.4, (0.9 - 0.28 * tail) * min(1, 5 - 5 * p), y < surface ? VIOLET : WHITE); }
		}
		// No signal: the last picture tears and goes, snow comes over the glass and thins out until only a few lights are left.
		function snow(t) {
			const gone = calm.matches ? 9 : since, thin = 0.36 + 0.64 * exp(-gone / 2.6);
			if (gone < 2.4) { gain = 1 - gone / 2.4; spiral(t); gain = 1; }
			for (let y = clipTop; y < min(base, clipEnd); ++y) {
				const Y = y - t * 5, Y0 = floor(Y), f = Y - Y0, swell = max(0, sin(y / u * 0.14 - t * 0.9)) ** 4 * 0.14;
				for (let x = 0; x < cols; ++x) { const n = rough(x * 7 + Y0 * 389) * (1 - f) + rough(x * 7 + (Y0 + 1) * 389) * f - 1 + thin * 0.55 + swell; if (n > 0) light(x, y, min(0.6, n * 2.4), DIM); }
			}
			ground(0);
		}
		const seat = () => ({ y: round(base * 0.5), r: round(min(base * 0.31, cols * 0.15)) });
		function cross(t) {
			const bad = view.kind === 'refused', { y, r } = seat(), q = r * 0.72, a = calm.matches ? 9 : since * 5, x = mid + (bad && a < 9 ? sin(since * 30) * 3 * exp(-since * 6) : 0), c = bad ? BAD : DIM;
			const one = min(1, a) * 2 * q, two = max(0, min(1, a - 1.2)) * 2 * q;
			stroke(x - q, y - q, x - q + one, y - q + one, 1.1 * u, c, bad ? 1 : 0.85); if (two) stroke(x + q, y - q, x + q - two, y - q + two, 1.1 * u, c, bad ? 1 : 0.85);
		}
		// An empty place: no console chosen, or no PC to ask.
		function vacant(t) { const { y, r } = seat(); ring(mid, y, r, 0.9 * u, DIM, 0.9, 'dash', t * 0.25); if (view.kind === 'none') { ring(mid, y, r * 1.45, 0, VIOLET, 0.5, 'dash', -t * 0.18); ground(0); } }
		function wait(t) { const { y, r } = seat(); ring(mid, y, r, 0.9 * u, VIOLET, 0.95, 'comet', t * 0.22 % 1); ground(0); }
		function tick(t) {
			const { y, r } = seat(), a = calm.matches ? 9 : since, one = max(0, min(1, (a - 0.4) * 6)), two = max(0, min(1, (a - 0.56) * 5)), ax = mid - r * 0.42, ay = y + r * 0.05, bx = mid - r * 0.1, by = y + r * 0.38;
			ring(mid, y, r, 1.1 * u, OK, 1, 'sweep', a * 2.2);
			if (one) stroke(ax, ay, ax + (bx - ax) * one, ay + (by - ay) * one, 1.1 * u, OK, 1);
			if (two) stroke(bx, by, bx + r * 0.55 * two, by - r * 0.7 * two, 1.1 * u, OK, 1);
			const k = min(1, (a - 0.5) / 1.6); if (k > 0 && k < 1) for (let i = 0; i < 40; ++i) { const b = i * 2.4, far = r * (1.1 + (0.6 + 2.2 * rough(i)) * (1 - (1 - k) ** 3)); point(mid + cos(b) * far * 1.25, y + sin(b) * far + 6 * u * k * k, (1 - k) * 0.95, i % 3 ? OK : WHITE); }
		}
		// Over the scene, never touched by its changes: how far it is, or the code.
		function figures() {
			const tone = view.kind === 'paused' ? WARN : WHITE, size = round(figure() * (view.figure.length > 2 ? 0.84 : 1)), y = under(), wide = mask('0', size).width; let x = side;
			for (let i = 0; i < view.figure.length; ++i) { const w = mask(view.figure[i], size).width; glyph(i, view.figure[i], x + (wide - w) / 2, y, size, tone, 1); x += wide; }
			glyph(9 + view.figure.length, '%', x + 1.5 * u, y, round(size * 0.5), tone, 0.9);
			firmEnd = y + 2;
		}
		function typed() {
			const n = max(6, view.text.length), slot = min(12 * u, (cols - 4 * u) / n, (middle - 5.5 * u) / 0.504), size = floor(slot * 1.4), start = (cols - slot * n) / 2, y = round(middle + size * 0.36);
			const shake = view.tone === BAD && !calm.matches ? sin(since * 38) * 3 * u * exp(-since * 6) : 0;
			let fresh = 0;
			for (let i = 0; i < n; ++i) {
				const x = start + slot * i, char = view.text[i], here = view.caret === i;
				if (char) { if ((written[i] || {}).text !== char) fresh = x + slot / 2; glyph(i, char, x + (slot - mask(char, size).width) / 2 + shake, y, size, view.tone || WHITE, 1); } else if (written[i]) written[i].text = '';
				stroke(x + u, y + 4 * u, x + slot - 2 * u, y + 4 * u, here ? 0.6 : 0.3, here ? CYAN : char ? view.tone || VIOLET : DIM, here ? 0.8 + 0.2 * cos(wall * 3) : 0.8);
			}
			if (fresh && !calm.matches && ripples.length < 2) ripples.push({ x: fresh, y: middle, c: VIOLET, age: 0, soft: 0.5 });
			firmTop = y - size; firmEnd = y + 6 * u;
		}
		function count() {
			const text = String(view.seconds), size = floor(min(middle * 0.9, 30 * u)), wide = mask('0', size).width, x = mid + 0.5 - wide * text.length / 2, r = size * 0.95;
			for (let i = 0; i < text.length; ++i) glyph(i, text[i], x + i * wide + (wide - mask(text[i], size).width) / 2, middle + size * 0.36, size, WARN, 1);
			if (r < middle - 2) { ring(mid, middle, r, 0.1, DIM, 0.4); ring(mid, middle, r, 0.5 * u, WARN, 0.8, 'sweep', view.seconds / view.of); }
			firmTop = middle - size; firmEnd = middle + size;
		}
		function lamps(t) {
			for (let i = 0; i < 3; ++i) {
				const x = mid + (i - 1) * lampStep, state = view.lamps[i], r = 2.3 * u, q = r * 0.75, c = view.kind === 'off' ? DIM : WARN;
				if (state === 'available') dome(x, lampY, r, OK, 1.05);
				else if (state === 'unavailable') { stroke(x - q, lampY - q, x + q, lampY + q, 0.33 * u, c, 1); stroke(x - q, lampY + q, x + q, lampY - q, 0.33 * u, c, 1); }
				else ring(x, lampY, r - 0.2 * u, 0.27 * u, state === 'checking' ? CYAN : DIM, state === 'checking' ? calm.matches ? 0.95 : 0.65 + 0.35 * sin(t * 4 - i) : 0.85);
			}
		}

		// What each state shows. More than one scene: they take turns, and the line that rolls down brings the next.
		const PLAY = { dark: [], code: [rings, spiral], count: [], ready: [spiral, rings, hour], partly: [rings, hour], search: [search], sending: [wave], converting: [press], installing: [reels], paused: [halt], upload: [tide], off: [snow], lost: [snow], none: [vacant], waiting: [wait], done: [tick], refused: [cross] };
		const OVER = { code: typed, count, sending: figures, converting: figures, installing: figures, paused: figures, upload: figures, off: cross, lost: vacant };
		const FIGURES = ['sending', 'converting', 'installing', 'upload', 'paused'], BUSY = ['sending', 'converting', 'installing', 'upload'], TURN = 17, ROLL = 2.6;
		// Work never rests. Any other picture that nobody touches moves for a while, then stands still, and so does the phone.
		// Where scenes take turns, the next one still comes every 40 s and moves for a moment; after 4 minutes nothing does.
		const LASTS = { ready: 45, partly: 45, code: 45, search: 240 }, STILL = 40, END = 240;

		function picture() {
			const t = calm.matches ? 2.4 : clock, scenes = PLAY[view.kind], over = OVER[view.kind], cut = band < 0 ? 0 : max(0, min(rows, floor(band)));
			// Nothing of a scene or of what passes over it reaches the lights of the services.
			const end = lampStep ? base + 2 : rows;
			goal.fill(0);
			if (scenes.length) { clipTop = cut; clipEnd = end; scenes[turn](t); if (cut) { clipTop = 0; clipEnd = min(cut, end); scenes[coming](t); } }
			clipTop = 0; clipEnd = rows; firmTop = firmEnd = 0;
			if (over) over(t);
			for (const p of ripples) { const far = p.age * 46 * u; for (let y = 0; y < end; ++y) for (let x = 0; x < cols; ++x) { const dx = x - p.x, dy = y - p.y, d = (sqrt(dx * dx + dy * dy) - far) / u; if (d > -2.5 && d < 1.2) light(x, y, (1 - p.age / 1.3) * p.soft * 0.8 * (d > 0 ? 1 - d / 1.2 : 1 + d / 2.5), p.c); } }
			// The tape: a band that rolls down now and then, and a picture that takes a moment to find its place when the state changes. Figures move by one dot at most.
			const jump = calm.matches ? 0 : exp(-found * (view.kind === 'off' || view.kind === 'lost' ? 2 : 6));
			for (let y = 0; y < rows; ++y) {
				const d = band < 0 ? 9 : abs(y - band) / 2.4 / u;
				slip[y] = y >= end ? 0 : (jump > 0.03 ? (sin(y * 0.31 / u + found * 9) + sin(y * 1.27 / u)) * 2.4 * u * jump : 0) + (d < 1 ? sin(y * 1.1 + wall * 5) * 2.2 * (1 - d) : 0);
				if (y >= firmTop && y < firmEnd) slip[y] = max(-1, min(1, slip[y]));
				if (d < 1 && y < end) for (let x = 0; x < cols; ++x) light(x, y, (1 - d) * (0.2 + 0.4 * rough((x >> 1) + (y * 3 + floor(band)) * 37)), DIM);
			}
			if (lampStep) lamps(t);
		}

		function step(time) {
			frame = 0;
			if (!cols) return;
			// Too soon: a screen of 120 a second gets every second one.
			if (last && time - last < asked - 7) { hold(asked - time + last); return; }
			// Here and not in the listener below: a frame may come before it, and would be the last one.
			if (calm.matches) { pace = turn = ripples.length = 0; band = -1; }
			const began = performance.now(), still = calm.matches, work = BUSY.includes(view.kind), scenes = PLAY[view.kind], quiet = (time - stirred) / 1000;
			const dt = last ? min(0.1, (time - last) / 1000) : 1 / 60, drag = (k) => 1 - exp(-dt * k);
			if (last && !still) keepUp(time - last); last = time;
			since += dt; found += dt; wall += dt;
			if (!still && !work && band < 0 && scenes.length > 1) {
				if (time < until) { if (wall - turned > TURN) roll((turn + 1) % scenes.length); }
				// The first scene is the one that is left standing: the clock would soon be wrong.
				else if (quiet > END) { if (turn) roll(0); }
				else if (time > until + STILL * 1000) { until = time + (ROLL + 3) * 1000; roll((turn + 1) % scenes.length); }
			}
			const want = still || !work && time > until ? 0 : view.kind === 'sending' ? 0.55 + 0.45 * speed : work || view.kind === 'search' ? 1 : 0.6;
			pace += (want - pace) * drag(3.5); if (abs(want - pace) < 0.005) pace = want;
			clock += dt * pace;
			speed += ((view.speed || 0.4) - speed) * drag(2.5);
			const target = view.percent || 0; percent = still ? target : glide > 0 ? min(target, percent + glide * dt) : max(target, percent + glide * dt);
			for (let i = ripples.length; i--;) if ((ripples[i].age += dt) > 1.3 || still) ripples.splice(i, 1);
			if (band >= 0 && (band += dt * rows / ROLL) > rows + 6) { band = -1; turn = coming; turned = wall; }
			picture();
			const moving = settle(still, drag(26), drag(10), drag(14), drag(6.5));
			paint();
			script += performance.now() - began;
			if (still) last = 0;
			// 30 a second while this phone sends a file: the next file is started from here too.
			else if (moving || pace || ripples.length || band >= 0 || percent !== target || since < 2.5 || wall - wrote < 0.6) ask([0, 33, 66, 66][(work || since < 1.5 || ripples.length ? 0 : quiet < 15 ? 1 : 2) + (level > 2 || view.kind === 'upload')], began);
			else { last = 0; if (scenes.length > 1 && quiet < END) ask(min(until + STILL * 1000 - time, scenes[turn] === hour ? 60000 - Date.now() % 60000 : 1e9) + 20); }
		}
		function roll(to) { coming = to; band = 0; }
		// The next frame: at once, or after a pause in which nothing is asked of the screen. None while nobody can see it.
		function ask(ms, from) {
			asked = max(view.kind === 'upload' ? 33 : 16.7, ms); // here too: each file's progress wakes it
			if (document.hidden || scrollY > covered || $('viewer').open) { clearTimeout(nap); last = 0; } else hold(ms - (from ? performance.now() - from : 0));
		}
		function hold(ms) { clearTimeout(nap); if (ms > 20) nap = setTimeout(go, ms - 6); else go(); }
		function go() { if (!frame) frame = requestAnimationFrame(step); }
		function wake() { ask(0); }
		function stir() { stirred = performance.now(); until = stirred + (LASTS[view.kind] || 15) * 1000; wake(); }
		// Every light goes towards what was asked, read through the slip of its row and the ripples that pass, and becomes one pixel of the small picture.
		function settle(still, up, red, green, blue) {
			const px = image.data, right = cols - 1; let moving = false;
			for (let y = 0, i = 0, o = 0; y < rows; ++y) {
				const n = lampStep && y > base ? 0 : ripples.length, shift = round(slip[y]), fringe = abs(slip[y]) > 0.4 ? 1 : 0, dim = min(1, 0.1 + y / 9 / u, (rows - y) / 4 / u);
				for (let x = 0; x < cols; ++x, i += 3, o += 4) {
					let sx = x - shift, sy = y, boost = 1;
					for (let q = 0; q < n; ++q) {
						const p = ripples[q], dx = x - p.x, dy = y - p.y, d = sqrt(dx * dx + dy * dy) + 0.01, near = 1 - abs(d - p.age * 46 * u) / 6 / u;
						if (near > 0) { const push = near * (1 - p.age / 1.3) * p.soft; sx -= round(dx / d * push * 4 * u); sy -= round(dy / d * push * 4 * u); boost += push * 0.6; }
					}
					if (sx < 1 || sx >= right || sy < 0 || sy >= rows) { sx = x; sy = y; if (shift) boost = 0; }
					const at = (sy * cols + sx) * 3, r = goal[fringe && sx < right ? at + 3 : at] * boost, gr = goal[at + 1] * boost, b = goal[fringe && sx ? at - 1 : at + 2] * boost;
					if (still) { lit[i] = r; lit[i + 1] = gr; lit[i + 2] = b; } else {
						const a = r - lit[i], c = gr - lit[i + 1], e = b - lit[i + 2];
						lit[i] += a * (a > 0 ? up : red); lit[i + 1] += c * (c > 0 ? up : green); lit[i + 2] += e * (e > 0 ? up : blue);
						if (a > 0.01 || a < -0.01 || c > 0.01 || c < -0.01 || e > 0.01 || e < -0.01) moving = true;
					}
					// The strongest go towards white, as far as their colour is pale; the unlit ones keep the faint violet of the matrix, less at the edges.
					const R = lit[i], G = lit[i + 1], B = lit[i + 2], peak = R > G ? R > B ? R : B : G > B ? G : B, k = 255 * (0.86 + 0.14 * peak), hot = peak > 0.7 ? (peak - 0.7) * 200 * min(R, G, B) / peak : 0, off = dim * max(0, 1 - peak);
					px[o] = 15 * off + R * k + hot; px[o + 1] = 13 * off + G * k + hot; px[o + 2] = 32 * off + B * k + hot;
				}
			}
			return moving;
		}
		// The small picture made large twice: as sharp squares under the glass, and soft over it for the glow.
		function paint() {
			const w = cols * P, h = rows * P;
			dots.putImageData(image, 0, 0); halo.drawImage(dots.canvas, 0, 0, halo.canvas.width, halo.canvas.height);
			g.globalCompositeOperation = 'source-over'; g.globalAlpha = 1; g.imageSmoothingEnabled = false; g.drawImage(dots.canvas, offX, offY, w, h); g.drawImage(glass.canvas, 0, 0);
			g.globalCompositeOperation = 'lighter'; g.globalAlpha = 0.34; g.imageSmoothingEnabled = true; g.drawImage(halo.canvas, offX, offY, w, h);
		}
		// Where more than half of the frames come late for a second, the picture gets coarser, then its dots larger, then the rate lower. It never goes back
		// up in the same visit. 30 a second, steadily and with little work, is only a phone that saves battery. What has kept up is given three seconds of doubt.
		let frames = 0, late = 0, even = 0, spent = 0, script = 0, doubt = 0;
		function keepUp(ms) {
			if (since < 0.6) return;
			++frames; spent += min(250, ms); if (ms > asked * 1.28) ++late; if (abs(ms - 33.3) < 5) ++even;
			if (frames < 24 && spent < 1000) return;
			doubt = late > frames / 2 && (even < frames * 0.8 || script > frames * 8) ? doubt + 1 : 0;
			frames = late = even = spent = script = 0;
			if (doubt > 2 && level < 3) { doubt = 2; ++level; resize(); }
		}

		function show(next) {
			const lamps = next.lamps || view.lamps, other = next.kind !== view.kind, changed = other || next.text !== view.text || next.tone !== view.tone;
			// The same job goes on: its number stays where it is and only changes colour.
			const goes = FIGURES.includes(next.kind) && FIGURES.includes(view.kind) && next.id === view.id;
			const same = !changed && String(lamps) === String(view.lamps) && next.id === view.id && next.percent === view.percent && next.speed === view.speed && next.seconds === view.seconds && next.caret === view.caret;
			if (next.id !== view.id) percent = 0;
			// The PC tells once a second: the light goes the way in that second. An upload is told more often.
			glide = ((next.percent || 0) - percent) / (next.kind === 'upload' ? 0.3 : 1);
			if (changed) since = 0;
			if (other) { found = turn = frames = late = even = spent = script = 0; doubt = 0; turned = wall; band = -1; if (!goes) written.length = 0; }
			view = { ...next, lamps, figure: String(round(next.percent || 0)) };
			if (changed) stir(); else if (!same) wake();
		}
		function ripple(x, y, hue, soft) { if (!calm.matches && cols && ripples.length < 4) ripples.push({ x: x * cols, y: y * rows, c: COLOURS[hue], age: 0, soft: soft || 1 }); stir(); }
		// The spiral is the icon itself, read once: what is darker than its night stays unlit.
		const icon = document.querySelector('.brand img');
		icon.decode().then(() => {
			const size = 128, c = layer(size, size); c.drawImage(icon, 0, 0, size, size);
			const d = c.getImageData(0, 0, size, size).data, rgb = new Float32Array(size * size * 3);
			for (let i = 0; i < size * size; ++i) { const r = d[i * 4] / 255, v = d[i * 4 + 1] / 255, b = d[i * 4 + 2] / 255, k = max(0, min(1, (max(r, v, b) - 0.4) * 2)) * d[i * 4 + 3] / 255; rgb[i * 3] = r * k; rgb[i * 3 + 1] = v * k; rgb[i * 3 + 2] = b * k; }
			disc = { size, rgb }; wake();
		}).catch(() => { /* the other scenes take its turn */ });
		for (const id of ['login-stage', 'app-stage']) $(id).addEventListener('pointerdown', (event) => { const b = canvas.getBoundingClientRect(); ripple((event.clientX - b.left) / b.width, (event.clientY - b.top) / b.height, 'violet', 0.7); });
		// The names under the lights too: they fill in later and push the sheet down.
		const sizes = new ResizeObserver(() => resize()); sizes.observe(canvas); sizes.observe($('services'));
		// A phone may throw painted canvases away while the page is out of sight.
		const back = () => { if (document.hidden) wake(); else { resize(true); stir(); } };
		document.addEventListener('visibilitychange', back);
		addEventListener('pageshow', back);
		addEventListener('scroll', wake, { passive: true });
		calm.addEventListener('change', stir);
		return { show, ripple, canvas, resize, wake, BAD };
	})();

	// ---- Motion: one spring, only on transform and opacity ------------------
	const SPRING = Array.from({ length: 30 }, (_, i) => { const t = i / 29; return t === 1 ? 0 : Math.exp(-6.4 * t) * (Math.cos(7.2 * t) + 0.89 * Math.sin(7.2 * t)); });
	function move(node, from, ms, origin) {
		if (calm.matches || !node.animate) return null;
		const { x = 0, y = 0, scale = 1, fade = 1 } = from;
		return node.animate(SPRING.map((p, i) => ({ transform: `translate(${x * p}px, ${y * p}px) scale(${1 + (scale - 1) * p})`, opacity: Math.min(1, fade + (1 - fade) * i / 8), transformOrigin: origin || '50% 50%' })), { duration: ms || 560 });
	}
	const put = (node, text) => { if (node.textContent !== text) node.textContent = text; };
	function el(tag, cls, text) {
		const node = document.createElement(tag);
		if (cls) node.className = cls;
		if (text !== undefined) node.textContent = text;
		return node;
	}

	// Rows are updated in place by id. The ones that stay slide to their new place, new ones arrive, old ones leave.
	function fillList(list, empty, items, make, update) {
		const rows = list.rows || (list.rows = new Map());
		const ids = items.map((item) => item.id), same = ids.length === rows.size && [...rows.keys()].every((id, i) => id === ids[i]);
		const lively = !same && !crowd && items.length <= 30 && list.offsetParent && list.filled, before = new Map();
		if (lively) for (const [id, row] of rows) before.set(id, row.offsetTop);
		if (!same) {
			for (const [id, row] of [...rows]) if (!ids.includes(id)) {
				rows.delete(id);
				if (!lively || calm.matches) { row.remove(); continue; }
				row.inert = true; row.style.cssText = `position:absolute;left:0;right:0;top:${before.get(id)}px`;
				row.animate([{ opacity: 1, transform: 'none' }, { opacity: 0, transform: 'translateX(-28px)' }], { duration: 240, easing: 'ease-in', fill: 'forwards' }).onfinish = () => row.remove();
			}
			const next = new Map();
			items.forEach((item) => { const row = rows.get(item.id) || make(item); next.set(item.id, row); });
			let at = null; for (const row of [...next.values()].reverse()) { if (row.parentNode !== list || row.nextSibling !== at) list.insertBefore(row, at); at = row; }
			list.rows = next;
		}
		items.forEach((item) => update(list.rows.get(item.id), item));
		if (lively) for (const [id, row] of list.rows) { const was = before.get(id); if (was === undefined) move(row, { y: -26, fade: 0 }); else if (was !== row.offsetTop) move(row, { y: was - row.offsetTop }); }
		if (empty) empty.hidden = items.length > 0;
		list.filled = true;
	}

	// ---- Talking to the PC ---------------------------------------------------
	let csrf = '', timer = 0, countdown = 0, locked = null, misses = 0, heard = 0, loading = false, ftpDirTouched = false, bestSpeed = 0, noticeTimer = 0;
	// Looking for a PC that does not answer when the page opens: the timer of the next try, and which try counts.
	let again = 0, attempt = 0;
	// A set of many files: its rows come and go without motion, which would hold up the files themselves.
	let crowd = false, sets = Promise.resolve();
	const STILL = 5000; // an upload that has not moved for this long has stopped, if the PC says nothing either
	let upload = null, flash = null, flashTimer = 0, underWay = null, soon = 0, touched = { x: innerWidth / 2, y: innerHeight };
	const chosen = new Set();
	addEventListener('pointerdown', (event) => { touched = { x: event.clientX, y: event.clientY }; }, { passive: true });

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
		// A PC that left the network says nothing for minutes. An order is not cut short: it may have been taken.
		const stop = new AbortController(), limit = body === undefined ? setTimeout(() => stop.abort(), 4000) : 0;
		options.signal = stop.signal;
		let response, data = {};
		try {
			response = await fetch(path, options);
			try { data = await response.json(); } catch (e) { if (response.status === 200) throw e; /* else an empty body */ }
		} finally { clearTimeout(limit); }
		if (response.status === 401 && path !== '/api/session') showLogin(); // start() sees to that one
		return { status: response.status, data };
	}
	// A line over the page for a few seconds, wherever it is scrolled to.
	function tell(message) {
		clearTimeout(noticeTimer);
		const node = $('notice'), fresh = message && node.hidden;
		node.textContent = message;
		node.hidden = !message;
		if (fresh) move(node, { y: 36, scale: 0.94, fade: 0 }, 520);
		if (message) noticeTimer = setTimeout(() => tell(''), 6000);
	}
	// A tap that the PC refused never passes in silence.
	async function act(path, body) {
		const { status, data } = await api(path, body).catch(() => ({ status: 0, data: {} }));
		const done = status >= 200 && status < 300;
		tell(done || status === 401 ? '' : busy(status, data) || wrong(data, 'noAnswer'));
		return done;
	}
	const order = (body) => act('/api/queue', body).then(refresh);

	// ---- Pairing ---------------------------------------------------------------
	function showLogin(message) {
		clearInterval(timer);
		timer = 0;
		csrf = '';
		$('app').hidden = true;
		$('login').hidden = false;
		tell('');
		field.show({ kind: 'dark' });
		$('login-stage').prepend(field.canvas);
		$('login-error').textContent = message || '';
		$('code').focus({ preventScroll: true });
		field.resize();
		drawCode();
	}
	function drawCode(tone) {
		const input = $('code');
		if (locked && !input.value) return;
		field.show({ kind: 'code', text: input.value.slice(0, 8), caret: document.activeElement === input && !tone ? input.selectionStart : -1, tone });
	}
	for (const name of ['input', 'focus', 'blur', 'keyup', 'click']) $('code').addEventListener(name, (event) => { if (!$('login').hidden && (name === 'input' || !$('login-error').textContent)) { if (name === 'input') $('login-error').textContent = ''; drawCode(); } });
	// The keyboard takes half of the screen: the glass gives way so that the button stays in sight.
	if (window.visualViewport) visualViewport.addEventListener('resize', () => { const high = visualViewport.height * visualViewport.scale, keys = innerHeight - high > 120; $('login').style.minHeight = keys ? high + 'px' : ''; $('login').classList.toggle('typing', keys && high < 450); });

	function lock(seconds) {
		locked = { until: Date.now() + seconds * 1000, of: seconds };
		$('login-error').textContent = say('locked', { n: seconds });
		$('code').value = '';
		$('pair').disabled = true;
		count();
	}
	function count() {
		clearTimeout(countdown);
		const rest = locked.until - Date.now();
		if (rest > 0) {
			if (!$('login').hidden && !$('code').value) field.show({ kind: 'count', seconds: Math.ceil(rest / 1000), of: locked.of });
			$('login-error').textContent = say('locked', { n: Math.ceil(rest / 1000) });
			countdown = setTimeout(count, rest % 1000 + 10);
			return;
		}
		locked = null; $('pair').disabled = false;
		if (!$('login').hidden) { $('login-error').textContent = say('unlocked'); drawCode(); }
	}

	$('login-form').addEventListener('submit', (event) => { event.preventDefault(); pair(); });
	$('pair').addEventListener('click', () => pair());
	$('code').addEventListener('keydown', (event) => { if (event.key === 'Enter') { event.preventDefault(); pair(); } });
	async function pair() {
		const code = $('code').value.trim();
		if (locked) return;
		if (!/^\d{6,8}$/.test(code)) { $('login-error').textContent = say('codeShort'); $('code').focus(); return; }
		clearTimeout(again); again = 0; ++attempt; // what an earlier try finds no longer counts
		const stop = new AbortController(), limit = setTimeout(() => stop.abort(), 10000);
		let response, data = {};
		try {
			response = await fetch('/api/login', {
				method: 'POST', credentials: 'same-origin',
				headers: { 'Content-Type': 'application/json', 'X-OrbisLink-Request': '1' },
				body: JSON.stringify({ code }), signal: stop.signal,
			});
			try { data = await response.json(); } catch (e) { if (response.status === 200) throw e; /* else an empty body */ }
		} catch (e) { $('login-error').textContent = say('sayLost') + '.'; startLater(); return; } finally { clearTimeout(limit); }
		if (response.status === 200) {
			csrf = data.csrf;
			$('code').value = '';
			clearTimeout(countdown); locked = null; $('pair').disabled = false;
			showApp();
			field.ripple(0.5, 0.5, 'ok');
			return;
		}
		if (response.status === 429) { lock(data.retryAfter || 30); return; }
		$('login-error').textContent = response.status === 401
			? (data.attemptsLeft === 1 ? say('lastTry') : data.attemptsLeft ? say('triesLeft', { n: data.attemptsLeft }) : say('wrong'))
			: busy(response.status, data) || wrong(data, 'pairFailed');
		$('code').select();
		drawCode(field.BAD);
	}

	$('logout').addEventListener('click', async () => {
		// Refused, this phone is still paired: the page stays.
		if (await act('/api/logout', {})) showLogin();
	});

	// ---- The page ----------------------------------------------------------------
	function showApp() {
		const from = $('login').hidden ? null : document.querySelector('#login .sheet').getBoundingClientRect().top;
		document.activeElement.blur();
		$('login').hidden = true;
		$('app').hidden = false;
		field.show({ kind: 'dark', lamps: [] });
		$('app-stage').append(field.canvas);
		field.resize();
		scrollTo(0, 0);
		const sheet = document.querySelector('#app .sheet');
		move(sheet, { y: from === null ? 90 : from - sheet.getBoundingClientRect().top }, 760);
		move($('dock'), { y: 120 }, 760);
		if (!timer) timer = setInterval(refresh, 1000);
		refresh();
	}

	async function start() {
		clearTimeout(again); again = 0;
		const mine = ++attempt, { status, data } = await api('/api/session').catch(() => ({ status: 0, data: {} }));
		if (mine !== attempt) return;
		if (status === 200) { csrf = data.csrf; $('code').value = ''; showApp(); return; }
		const message = status === 401 ? '' : status ? busy(status, data) : say('sayLost') + '.';
		// Shown once: a code being typed is left alone.
		if ($('login').hidden) showLogin(message); else put($('login-error'), message);
		if (status !== 401) startLater();
	}
	// This phone may be paired: the PC is asked again until it says.
	document.addEventListener('touchstart', () => {}, { passive: true }); // Safari shows a button pressed only on a page that listens
	function startLater() { again = setTimeout(() => { if (!document.hidden) start(); }, 2000); }

	const tabs = [0, 1, 2, 3].map((i) => $('tab-' + i)); // 3, the captures, stands second
	// The mark under the open tab is as wide as its word: the words are not of one length, the room between them is.
	function placeThumb() { const at = tabs[Math.max(0, tab)], bar = $('tabs'); bar.style.setProperty('--tabs', tabs.filter((b) => !b.hidden).length); bar.style.setProperty('--wide', at.offsetWidth + 'px'); document.querySelector('.thumb').style.transform = `translateX(${at.offsetLeft}px)`; }
	let tab = -1;
	function openTab(n, focus) {
		if (n === tab) return;
		const from = tab; tab = n;
		tabs.forEach((button, i) => { button.setAttribute('aria-selected', i === n); button.tabIndex = i === n ? 0 : -1; $('panel-' + i).hidden = i !== n; });
		const sheet = document.querySelector('#app .sheet'), was = sheet.offsetTop;
		$('app').classList.toggle('library', n === 0 || n === 3); $('places').hidden = n !== 0; $('kinds').hidden = n !== 3; $('scope').hidden = n !== 1 || !apart();
		if (!roomy() !== !$('app').classList.contains('roomy')) $('app').classList.toggle('roomy');
		if (from >= 0 && was !== sheet.offsetTop) { scrollTo(0, 0); move(sheet, { y: was - sheet.offsetTop }, 620); }
		placeThumb();
		if (from >= 0) move($('panel-' + n), { x: n > from ? 44 : -44, fade: 0 }, 520);
		if (focus) tabs[n].focus();
		showLibrary(); showCaptures(); stuck();
	}
	tabs.forEach((button, i) => {
		button.addEventListener('click', () => openTab(i));
		button.addEventListener('keydown', (event) => { const by = { ArrowRight: 1, ArrowLeft: -1 }[event.key]; if (by) { event.preventDefault(); const seen = [...$('tabs').querySelectorAll('[role=tab]:not([hidden])')]; openTab(tabs.indexOf(seen[(seen.indexOf(tabs[i]) + by + seen.length) % seen.length]), true); } });
	});

	// Something that has just happened holds the glass for a moment, then the work goes on.
	function hold(kind) {
		flash = kind;
		clearTimeout(flashTimer);
		flashTimer = setTimeout(() => { flash = null; now(); }, 2800);
		now();
	}
	const UNIT = { B: 1, KB: 1024, MB: 1048576, GB: 1073741824 };
	function speedOf(text) { const m = /([\d.,]+)\s*([KMG]?B)/.exec(text || ''); return m ? parseFloat(m[1].replace(',', '.')) * UNIT[m[2]] : 0; }

	// For how long the upload under way has not moved, in ms.
	let linkedAs = '';
	const still = () => upload ? performance.now() - upload.moved : 0;

	// What is happening now: said in the heading, drawn in the lights. The same facts for both.
	function now() {
		if ($('app').hidden || !lastState && !misses) return;
		const app = (lastState && lastState.app) || {}, queue = app.queue || [], active = queue.find((t) => t.active) || queue.find((t) => t.percent > 0);
		const lamps = ['remotePlay', 'ftp', 'installer'].map((key) => ((app.services || {})[key] || {}).state || 'unknown');
		const lost = misses > 1, none = !(app.console || {}).name && !(app.console || {}).address;
		const working = queue.filter((t) => t.active), converting = working.length > 0 && working.every((t) => t.convert && ['fetching', 'converting'].includes(t.state));
		let key, view, more = '';
		if (upload && !(lost && still() >= STILL)) { key = upload.percent < 100 || crowd ? 'sayUpload' : 'saySaving'; view = { kind: 'upload', percent: upload.percent, id: upload }; more = soon ? say('andMore', { name: upload.name, n: soon }) : upload.name; }
		else if (flash === 'refused') { key = 'sayRefused'; view = { kind: 'refused' }; }
		else if (flash === 'arrived') { key = 'arrived'; view = { kind: 'done' }; }
		else if (lost) { key = 'sayLost'; more = say('sayLostMore'); view = { kind: 'lost' }; }
		else if (app.queuePaused && !converting) { key = 'sayPaused'; view = active ? { kind: 'paused', percent: active.percent, id: active.id } : { kind: 'waiting' }; }
		else if (active) {
			const pace = speedOf(active.speedText); bestSpeed = Math.max(bestSpeed, pace);
			if (active.fromPhone && active.state === 'sending') more = say('passing');
			key = active.fromPhone && active.state === 'sending' ? 'sayUpload' : { installing: 'sayInstalling', validating: 'sayValidating', converting: 'sayConverting', fetching: 'sayFetching' }[active.state] || 'saySending';
			view = { kind: ['installing', 'converting'].includes(active.state) ? active.state : active.state === 'fetching' || active.fromPhone ? 'upload' : 'sending', percent: active.percent, id: active.id, speed: pace ? pace / bestSpeed : 0.1 };
		}
		else if (flash === 'done') { key = 'sayDone'; view = { kind: 'done' }; }
		else if (app.waitingForInstaller) { key = 'sayInstaller'; view = { kind: 'waiting' }; }
		else if (queue.length) { key = 'sayPending'; view = { kind: 'waiting' }; }
		else if (none) { key = 'sayNone'; view = { kind: 'none' }; }
		else if (lamps.includes('checking')) { key = 'sayChecking'; view = { kind: 'search' }; }
		else if (!lamps.includes('available')) { key = 'sayOff'; more = say('sayOffMore'); view = { kind: 'off' }; }
		else { const partly = lamps.includes('unavailable'); key = partly ? 'sayPartly' : 'sayReady'; view = { kind: partly ? 'partly' : 'ready' }; }
		field.show({ ...view, lamps: lost ? ['unknown', 'unknown', 'unknown'] : lamps });

		if (!more && ['sayPartly', 'sayOff'].includes(key)) more = [...new Set(['remotePlay', 'ftp', 'installer'].map((k) => (app.services || {})[k]).filter((s) => s && s.state === 'unavailable' && s.hint).map((s) => own(s.hint)))].join(' ');
		if ($('status').textContent !== say(key)) {
			$('status').textContent = say(key);
			if ($('status').said) move($('status'), { y: 14, fade: 0 }, 480);
			$('status').said = true;
			// Spoken once for each change, never for the figures.
			$('live').textContent = say(key) + (upload && view.id === upload ? ': ' + upload.name : active && !lost ? ': ' + active.title : '');
		}
		put($('status-more'), more); $('status-more').hidden = !more;
		// While it waits, how to turn the installer on says more than the queue's own reason, and often the same.
		const installer = (app.services || {}).installer || {}, reason = app.waitingForInstaller && installer.state !== 'available' && installer.hint || (converting && app.queuePaused ? say('sendsWait') : app.pauseReason);
		put($('pause-reason'), own(reason)); $('pause-reason').hidden = !reason || !app.queuePaused && !app.waitingForInstaller || !!upload;
		put($('pause'), say((app.queuePaused ? 'resume' : 'pause') + (converting ? 'Sends' : '')));
		$('pause').classList.toggle('plain', !app.queuePaused && (!queue.length || converting)); // a conversion is not paused, only what is sent after it: the button says so
		$('pause').classList.toggle('sends', converting);
		$('app').classList.toggle('lost', lost);
		if (lost && !linkedAs) { linkedAs = 'un'; } else if (!lost) linkedAs = '';
		for (const node of document.querySelectorAll('.linked')) put(node, say(linkedAs + 'linked' + (byTv() ? 'Tv' : 'Pc')));
		$('pause').hidden = lost && byTv(); if (byTv() && tab === 1) $('pickers').hidden = lost; // nothing to press until it is back
		if (lost) for (const li of $('services').children) { li.className = 'unknown'; put(li.lastElementChild, say('unknown')); }
	}

	$('pause').addEventListener('click', () => order({ action: lastState && lastState.app && lastState.app.queuePaused ? 'resume' : 'pause' }));

	function bar() {
		const node = el('div', 'bar'), fill = el('span');
		node.setAttribute('role', 'progressbar'); node.setAttribute('aria-valuemin', 0); node.setAttribute('aria-valuemax', 100);
		node.append(fill);
		node.set = (percent, name) => { const p = Math.max(0, Math.min(100, percent || 0)); node.setAttribute('aria-valuenow', Math.round(p)); node.setAttribute('aria-label', name); fill.style.transform = `scaleX(${p / 100})`; };
		return node;
	}
	let ordered = 0; // when a row goes, the next slides under the finger: a second tap at once is not for it
	function makeTask(task) {
		const li = el('li'), words = el('div'), meta = el('div', 'task-meta'), button = el('button', 'button plain');
		li.parts = { lamp: el('span', 'lamp'), title: el('div', 'title'), state: el('span', 'state'), size: el('span'), way: el('span'), speed: el('span'), eta: el('span'), message: el('div', 'task-meta message'), button, progress: el('div', 'progress'), bar: bar(), percent: el('b') };
		const p = li.parts;
		const pace = el('span', 'pace'); pace.append(p.speed, p.eta);
		meta.append(p.state, p.way, p.size, pace);
		words.append(p.title, meta, p.message);
		p.progress.append(p.bar, p.percent);
		p.steps = el('div', 'steps'); p.steps.append(...(task.fromPhone ? ['stepSend', 'stepInstall'] : ['stepConvert', 'stepSend', 'stepInstall']).map((key) => el('span', '', say(key))));
		li.append(p.lamp, words, button, p.progress, p.steps);
		button.addEventListener('click', () => { if (performance.now() - ordered < 700) return; ordered = performance.now(); button.disabled = true; order({ action: button.action, id: task.id }).then(() => { button.disabled = false; }); });
		return li;
	}
	function updateTask(li, task) {
		const p = li.parts, paused = (lastState.app.queuePaused || task.paused) && !['fetching', 'converting'].includes(task.state), finished = ['completed', 'error', 'cancelled'].includes(task.state), moving = task.active && !paused;
		li.className = `task state-${task.state}${task.active ? ' active' : ''}${moving ? ' moving' : ''}${task.active && paused ? ' is-paused' : ''}`;
		p.lamp.className = 'lamp' + (task.active || task.state === 'completed' ? ' on' : task.state === 'error' || task.state === 'cancelled' ? ' no' : '');
		put(p.title, task.title || task.id);
		put(p.state, say(paused && !finished && (task.paused || task.active) ? 'inPause' : task.state)); p.state.hidden = task.convert && task.active; // its steps say it
		put(p.way, ['installing', 'fetching', 'converting'].includes(task.state) ? '' : say(task.convert ? 'toConvert' : task.install ? 'toInstall' : 'overFtp'));
		put(p.size, number((task.sizeText || '').replace(/\b(\d+)\.0(?= \w+$)/, '$1')));
		const gone = finished || misses > 1; // what was under way when it was last heard
		put(p.speed, gone ? '' : number(figure(task.speedText)));
		put(p.eta, gone || !figure(task.etaText) ? '' : say('left', { n: task.etaText }));
		for (const name of ['way', 'size', 'speed', 'eta']) p[name].hidden = !p[name].textContent;
		if (task.fromPhone && misses > 1) { li.className = 'task state-error failed active'; p.lamp.className = 'lamp no'; put(p.state, say('error')); put(p.message, say('stopped')); p.steps.hidden = true; p.button.hidden = true; put(p.speed, ''); put(p.eta, ''); p.speed.hidden = p.eta.hidden = true; return; }
		put(p.message, !$('pause-reason').hidden && $('pause-reason').textContent === own(task.message) ? '' : own(task.message)); // said once
		const at = task.fromPhone && task.active ? ['sending', 'installing'].indexOf(task.state) : task.convert ? ['converting', 'sending', 'installing'].indexOf(task.state === 'fetching' ? 'converting' : task.state) : -1;
		p.steps.hidden = at < 0;
		[...p.steps.children].forEach((node, i) => { node.className = i < at ? 'past' : i === at ? 'now-step' : ''; if (i === at) node.setAttribute('aria-current', 'step'); else node.removeAttribute('aria-current'); });
		p.progress.hidden = finished || !(task.active || task.percent > 0);
		p.bar.set(task.percent, task.title);
		put(p.percent, Math.round(task.percent || 0) + '%');
		p.button.hidden = task.state === 'completed';
		p.button.action = finished ? 'retry' : 'cancel';
		put(p.button, say(p.button.action));
		p.button.setAttribute('aria-label', say(p.button.action) + ' ' + (task.title || ''));
	}
	function makeUpload(item) {
		const li = el('li'), label = el('label', 'pick'), box = el('input'), words = el('span'), meta = el('span', 'task-meta');
		box.type = 'checkbox';
		box.addEventListener('change', () => { if (box.checked) chosen.add(item.id); else chosen.delete(item.id); updateSendBox(); });
		words.append(el('span', 'title', item.name), meta);
		label.append(box, words);
		li.append(label);
		li.box = box; li.meta = meta;
		return li;
	}
	// A folder is in the list from its first file and grows with the others.
	function updateUpload(li, item) {
		li.box.checked = chosen.has(item.id);
		const facts = [...(item.folder ? [say('inFolder'), say('files', { n: item.files })] : []), bytes(item.bytes), ...(item.hasPkg ? ['pkg'] : [])];
		if (li.meta.textContent !== facts.join('')) li.meta.replaceChildren(...facts.map((fact) => el('span', '', fact)));
	}

	// Short lists leave room under them: the glass takes it. A file that has arrived is in the list already, one about to be sent counts before it shows.
	function roomy() {
		const { app = {}, uploads = [] } = lastState || {};
		if ((app.queue || []).some((t) => t.fromPhone && t.active) && misses < 2) return false;
		if (tab === 3) return !allowed() || !!album.read && !album.items.length;
		if (tab === 0) return !searching && (!shelf.read ? !(((lastState || {}).library || {}).folders) : !shelf.items.length);
		return Math.max((app.queue || []).length + (app.history || []).length + ((app.queue || []).some((t) => t.convert && t.active) ? 1 : 0), uploads.length + $('transfers').querySelectorAll('li:not(.state-completed)').length + soon) < (short ? 1 : 2);
	}
	function fit() {
		const sheet = document.querySelector('#app .sheet'), was = sheet.offsetTop, wide = roomy();
		if (wide === $('app').classList.contains('roomy')) return;
		$('app').classList.toggle('roomy', wide);
		if (tab >= 0) move(sheet, { y: was - sheet.offsetTop }, 620);
	}
	function render(state) {
		const app = state.app || {}, unit = app.console || {}, services = app.services || {}, uploads = state.uploads || [], queue = app.queue || [], history = app.history || [];
		put($('console-name'), unit.name || unit.address || say('noConsole'));
		const facts = [unitType(unit), unit.name ? unit.address || '' : ''].filter(Boolean);
		if ($('console-address').dataset.of !== facts.join()) { $('console-address').dataset.of = facts.join(); $('console-address').replaceChildren(...facts.map((fact) => el('span', '', fact))); }
		put($('mini').querySelector('b'), unit.name || unit.address || say('noConsole')); put($('mini').querySelector('.soft'), unit.name ? unit.address : '');
		if (state.server && $('app').dataset.by !== state.server.kind) { $('app').dataset.by = state.server.kind; translate(); }
		$('tab-2').hidden = byTv(); $('place-pc').hidden = searching || byTv(); if (byTv() && shelf.place === 'pc') shelf.place = 'console';
		$('folder-label').hidden = byTv() || $('folder-label').hidden;
		for (const key of ['remotePlay', 'ftp', 'installer']) {
			const node = $('svc-' + key), service = services[key] || {};
			node.className = service.state || 'unknown';
			node.title = own(service.hint);
			put(node.lastElementChild, say(service.state in WORDS ? service.state : 'unknown'));
		}
		for (const button of document.querySelectorAll('.which')) { button.disabled = units().length < 2; button.lastElementChild.style.display = button.disabled ? 'none' : ''; }
		fit();
		if (tab < 0) openTab(queue.length ? 1 : 0);
		readShelf();
		const placed = queue.filter((t) => units().some((one) => one.id === t.console));
		fillList($('queue'), $('queue-empty'), queue.filter((t) => !placed.includes(t)), makeTask, updateTask);
		drawGroups(placed); drawOthers(state.others); readCaptures(); showCaptures(); placeThumb();
		fillList($('history'), null, history, makeTask, updateTask);
		$('history-title').hidden = !history.length;
		$('queue-empty').hidden = queue.length > 0 || history.length > 0 && !queue.length;

		$('scope').hidden = tab !== 1 || !apart();
		put($('limit'), say('limit', { n: bytes(state.maxUploadBytes || 0) }));
		if (!ftpDirTouched && app.uploadDirectory) $('ftp-dir').value = app.uploadDirectory;
		for (const id of [...chosen]) if (!uploads.some((u) => u.id === id)) chosen.delete(id);
		fillList($('uploads'), $('uploads-empty'), uploads, makeUpload, updateUpload);
		$('uploads-empty').hidden = uploads.length > 0 || $('transfers').children.length > 0;
		for (const [id, n] of [['queue-count', queue.length], ['uploads-count', uploads.length]]) {
			const text = n ? String(n) : '';
			if ($(id).textContent !== text) { const first = $(id).seen === undefined; $(id).textContent = text; $(id).seen = true; placeThumb(); if (text && !first) move($(id), { scale: 1.7 }, 600); }
		}
		updateSendBox();

		// The job that was under way has ended well: say so on the glass.
		const running = queue.find((t) => t.active);
		if (underWay && history.some((t) => t.id === underWay && t.state === 'completed')) { field.ripple(0.98, 0.7, 'ok'); hold('done'); }
		underWay = running ? running.id : null;
		now();
	}

	// ---- The library -------------------------------------------------------------
	// The list comes once and again only when its number (rev) in the state changes. Of a thousand rows only the ones near the
	// window exist; every row is --row high, so the place of each is known without drawing it. Search never asks the PC.
	const shelf = { place: 'pc', items: [], shown: [], drawn: new Map(), read: '', reading: false, picked: new Map() };
	let searching = false;
	const plain = (text) => text.normalize('NFD').replace(/[\u0300-\u036f]/g, '').toLowerCase();
	const RANK = { game: 0, ps1: 0, ps2: 0, update: 1, addon: 2 };
	const unit = () => ((lastState || {}).app || {}).console || {};
	// A long name of a console would not fit in the button: there it is only the console, and the line under it has the name.
	const unitName = (most) => { const one = unit(), twin = one.name && units().filter((u) => u.name === one.name).length > 1, name = (one.name || one.address || '') + (twin ? ' ' + one.address.slice(one.address.lastIndexOf('.')) : ''); /* two of the same name: the end of the address too */ return most && name.length > most ? portuguese ? 'consola' : 'the console' : name; };

	async function readShelf(again) {
		const { rev = {}, folders = 0 } = (lastState || {}).library || {}, place = shelf.place, key = unit().id + '/' + place + '/' + rev[place] + '/' + folders;
		if (tab !== 0 || shelf.reading || !again && shelf.read === key) return;
		shelf.reading = true;
		const { status, data } = await api('/api/library?place=' + place).catch(() => ({ status: 0, data: {} }));
		shelf.reading = false;
		if (place !== shelf.place) { readShelf(); return; }
		shelf.failed = status !== 200;
		if (status !== 200) { showLibrary(); return; } // the next state asks again
		shelf.read = key;
		shelf.items = data.items.map((item) => ({ ...item, find: plain(item.title + ' ' + (item.titleId || '')) }));
		const ids = new Set(shelf.items.map((item) => item.id));
		for (const id of [...shelf.picked.keys()]) if (!ids.has(id)) shelf.picked.delete(id);
		showLibrary();
	}
	// What can be chosen here first, by name, a game with its update and add-ons after it; then what only the PC app installs.
	function sift() {
		const words = searching ? plain($('search').value).split(/\s+/).filter(Boolean) : [];
		const found = shelf.items.filter((item) => words.every((word) => item.find.includes(word)));
		const away = found.filter((item) => item.way === 'app');
		shelf.shown = found.filter((item) => item.way !== 'app');
		if (away.length) shelf.shown.push({ id: 'away', head: say('inTheApp'), more: say('inTheAppMore') }, ...away);
	}
	function makeGame(item) {
		const li = el('li');
		if (item.head) { const box = el('div', 'note-row'); box.append(el('h3', '', item.head), el('p', 'soft', item.more)); li.append(box); return li; }
		const can = item.way === 'install' || item.way === 'convert', row = el(can ? 'label' : 'div', 'game' + (can ? '' : ' elsewhere')), words = el('span', 'words' + (item.type === 'update' && item.installed ? ' tight' : '')), meta = el('span', 'task-meta'), cover = el('span', 'cover' + (/^ps[12]$/.test(item.type) && !item.cover ? ' disc' : ''));
		const kind = item.type === 'archive' ? say('archive', { n: item.format }) : item.type === 'parts' ? say('parts', { n: item.count }) : say(item.type) + (item.type === 'update' && item.version ? ' ' + item.version : '');
		meta.append(el('span', '', kind), el('span', '', bytes(item.bytes)));
		if (item.installed) meta.append(el('span', 'yes', say('installed')));
		if (item.why) meta.append(el('span', '', say(item.why)));
		words.append(el('span', 'title', item.title), meta);
		row.append(cover, words);
		if (item.cover) li.want = { cover, url: '/api/library/cover?id=' + encodeURIComponent(item.id) + '&v=' + item.cover };
		if (can) {
			const box = li.box = el('input', 'tick'); box.type = 'checkbox';
			box.addEventListener('change', () => { if (box.checked) shelf.picked.set(item.id, item); else shelf.picked.delete(item.id); li.classList.toggle('chosen-row', box.checked); updateInstallBox(); });
			row.append(box);
		}
		li.append(row);
		return li;
	}
	const ROW = 80, PEEK = 8; // over the cover of the row that comes next
	function drawGames() {
		if (tab !== 0 || $('app').hidden) return;
		const list = $('games'), wide = list.clientWidth >= 620 ? 2 : 1, n = shelf.shown.length, top = list.getBoundingClientRect().top;
		list.style.height = Math.ceil(n / wide) * ROW + 'px';
		const from = Math.max(0, (Math.floor(-top / ROW) - 4) * wide), to = Math.min(n, (Math.ceil((innerHeight - top) / ROW) + 4) * wide), keep = new Map();
		for (let i = from; i < to; ++i) {
			const item = shelf.shown[i], li = shelf.drawn.get(item.id) || makeGame(item);
			li.style.cssText = `top:${Math.floor(i / wide) * ROW}px;left:${i % wide * 100 / wide}%;width:calc(${100 / wide}% - ${wide > 1 ? 16 : 0}px)${i % wide ? ';margin-left:16px' : ''}`;
			li.classList.toggle('start', i < wide);
			li.setAttribute('aria-setsize', n); li.setAttribute('aria-posinset', i + 1);
			if (li.box) { li.box.checked = shelf.picked.has(item.id); li.classList.toggle('chosen-row', li.box.checked); }
			keep.set(item.id, li);
		}
		for (const [id, li] of shelf.drawn) if (keep.get(id) !== li) li.remove();
		let at = null; for (const li of [...keep.values()].reverse()) { if (li.parentNode !== list || li.nextSibling !== at) list.insertBefore(li, at); at = li; }
		shelf.drawn = keep;
		clearTimeout(coversSoon); coversSoon = setTimeout(feed, 80); // not while a finger throws the list
	}
	// The PC takes four connections from one phone, and the queue and an upload need theirs: two covers at a time.
	let coversSoon = 0, covering = 0;
	function feed() {
		for (const li of shelf.drawn.values()) {
			if (covering >= 2) return;
			if (!li.want) continue;
			const { cover, url } = li.want, img = el('img'); li.want = null; ++covering;
			img.alt = ''; img.decoding = 'async';
			img.onload = () => { --covering; cover.append(img); move(img, { fade: 0 }, 300); feed(); };
			img.onerror = () => { --covering; feed(); };
			img.src = url;
		}
	}
	let library = ''; // what the lists are of: when it changes, the rows are made again
	function showLibrary() {
		if (tab !== 0) { for (const id of ['goes', 'install-box']) $(id).hidden = true; $('pickers').hidden = tab === 2 && chosen.size > 0 || tab === 3; $('app').style.removeProperty('--dock'); updateSendBox(); return; }
		$('app').style.setProperty('--dock', $('dock').offsetHeight + 'px');
		const counts = ((lastState || {}).library || {}).counts || {}, folders = ((lastState || {}).library || {}).folders, pc = shelf.place === 'pc';
		put($('pc-count'), counts.pc ? String(counts.pc) : ''); put($('console-count'), counts.console ? String(counts.console) : '');
		for (const place of ['pc', 'console']) { $('place-' + place).setAttribute('aria-pressed', place === shelf.place); $('place-' + place).hidden = searching || place === 'pc' && byTv(); }
		$('search').hidden = $('search-close').hidden = !searching;
		$('search-open').hidden = searching || !shelf.items.length;
		$('search').placeholder = say(pc ? 'searchPc' : 'searchConsole'); $('search').setAttribute('aria-label', $('search').placeholder);
		$('app').classList.toggle('searching', searching);
		const now = shelf.read + '/' + shelf.place;
		if (library !== now) { library = now; for (const li of shelf.drawn.values()) li.remove(); shelf.drawn = new Map(); }
		sift(); drawGames();
		// Why there is nothing, and the one thing to do.
		const ps4 = !pc && unit().type === 'ps4' && !byTv(), key = shelf.shown.length ? '' : searching && $('search').value.trim() ? 'nothingFound' : !shelf.read ? shelf.failed ? 'gamesFailed' : 'reading' : pc ? folders ? 'noGames' : 'noFolders' : !((lastState || {}).app || {}).canUseFtp ? 'noFtp' : 'noneOnConsole';
		const box = $('games-empty'); box.hidden = !key;
		if (key) { put(box.firstElementChild, say(key, { n: $('search').value.trim() })); put(box.lastElementChild, key + 'More' in WORDS ? say(key + 'More') : ''); }
		put($('goes'), byTv() ? say('needsPc') : key || !unitName() ? '' : ps4 ? say('ps4Here') : say(pc ? 'goesTo' : 'alreadyThere', { n: unitName() }));
		updateInstallBox(); fit(); spare();
	}
	// The first screen ends between two rows, never through a name: the glass takes what is over.
	function spare() {
		const list = $('games'), app = $('app'), had = parseFloat(app.style.getPropertyValue('--spare')) || 0;
		if (scrollY > 0 || shelf.picked.size || searching || innerWidth >= 1000 || !shelf.shown.length) return;
		let top = 0; for (let node = list; node; node = node.offsetParent) top += node.offsetTop; // where it will rest, whatever is still moving
		const room = document.documentElement.clientHeight - $('dock').offsetHeight - top + had, over = Math.round((room - PEEK + ROW) % ROW);
		if (over !== had) { app.style.setProperty('--spare', over + 'px'); drawGames(); }
	}
	function updateInstallBox() {
		if (tab !== 0) return;
		const picked = [...shelf.picked.values()], open = picked.length > 0, box = $('install-box');
		$('pickers').hidden = $('send-box').hidden = true;
		$('goes').hidden = open || !$('goes').textContent;
		if (box.hidden === open) { box.hidden = !open; if (open) { const r = box.getBoundingClientRect(); move(box, { y: 70, scale: 0.86, fade: 0 }, 620, `${touched.x - r.left}px 100%`); } }
		if (open) {
			const discs = picked.some((item) => item.way === 'convert'), kinds = new Set(picked.map((item) => RANK[item.type])), here = shelf.place === 'console';
			put($('picked'), say(picked.length === 1 ? 'chosenOne' : 'chosen', { n: picked.length, size: bytes(picked.reduce((sum, item) => sum + item.bytes, 0)) }));
			$('several').hidden = units().length < 2;
			put($('install'), say(discs ? 'convertInstall' : 'installOn', { n: unitName(15) }));
			put($('first'), say(discs ? ((lastState || {}).library || {}).emulator === false ? 'orderFirst' : 'orderDisc' : kinds.size > 1 ? 'orderAll' : here ? 'orderHere' : 'orderOne', { n: unitName() }));
		}
	}
	// The last row ends above whatever the dock holds.
	new ResizeObserver(() => { if (tab === 0) $('app').style.setProperty('--dock', $('dock').offsetHeight + 'px'); }).observe($('dock'));
	function stuck() { const on = !$('app').hidden && scrollY > 0 && $('head').getBoundingClientRect().top <= $('mini').offsetHeight + 1; $('head').classList.toggle('stuck', on); $('mini').classList.toggle('on', on); }
	addEventListener('scroll', () => { stuck(); drawGames(); }, { passive: true });
	addEventListener('resize', () => { placeThumb(); stuck(); drawGames(); updateInstallBox(); if (tab === 0) spare(); });
	document.querySelector('#app .sheet').addEventListener('scroll', drawGames, { passive: true }); // a wide window scrolls the sheet
	for (const place of ['pc', 'console']) $('place-' + place).addEventListener('click', () => {
		if (shelf.place === place) return;
		const side = place === 'pc' ? -44 : 44;
		Object.assign(shelf, { place, items: [], read: '' }); shelf.picked.clear();
		scrollTo(0, Math.min(scrollY, $('head').offsetTop + document.querySelector('#app .sheet').offsetTop));
		showLibrary(); readShelf(true); move($('panel-0'), { x: side, fade: 0 }, 520);
	});
	function search(on) { searching = on; $('search').value = ''; showLibrary(); if (on) $('search').focus({ preventScroll: true }); else $('search-open').focus({ preventScroll: true }); }
	$('search-open').addEventListener('click', () => search(true));
	$('search-close').addEventListener('click', () => search(false));
	$('search').addEventListener('input', showLibrary);
	$('search').addEventListener('keydown', (event) => { if (event.key === 'Escape') search(false); if (event.key === 'Enter') $('search').blur(); });
	// With the keyboard up the field goes to the top: what is found is seen over the keys.
	if (window.visualViewport) visualViewport.addEventListener('resize', () => { if (searching && innerHeight - visualViewport.height * visualViewport.scale > 120) $('head').scrollIntoView(); });
	for (const box of document.querySelectorAll('dialog.ask')) box.addEventListener('click', (event) => { if (event.target === box || event.target.matches('.leave')) box.close(); }); // beside the sheet, or its own button: not by sending the form, which a page inside another may not do
	$('unpick').addEventListener('click', () => { shelf.picked.clear(); showLibrary(); });

	// The page sends what was chosen and the console it showed. Where the PC app would ask, the PC answers with the question
	// instead of doing anything; the page asks it and sends the same again with what was said.
	async function install(answers, consoles) {
		const picked = [...shelf.picked.values()].sort((a, b) => RANK[a.type] - RANK[b.type]);
		$('install').disabled = true;
		const { status, data } = await api('/api/library/install', { place: shelf.place, console: unit().id, consoles, ids: picked.map((item) => item.id), answers }).catch(() => ({ status: 0, data: {} }));
		$('install').disabled = false;
		if (status === 409 && data.ask) { ask(data.ask, answers, consoles); return; }
		if (status !== 202) { tell(busy(status, data) || wrong(data, 'noAnswer')); return; }
		shelf.picked.clear(); if (searching) search(false); openTab(1); fly($('dock')); result(say('queued', { n: data.queued }));
		refresh();
	}
	$('install').addEventListener('click', () => install({}));
	const QUESTIONS = { other: { title: 'askSameTv', more: 'askSameMore', choices: [] }, converted: { title: 'askConverted', more: 'askConvertedMore', choices: [['reuse', 'askReuse', 'askReuseMore', 'sendInstall'], ['again', 'askAgain', 'askAgainMore', 'convertInstall']] } };
	function ask(question, answers, consoles) {
		const item = shelf.items.find((one) => one.id === question.item), asked = QUESTIONS[question.kind];
		if (!item || !asked) { tell(say('notSent')); return; }
		const cover = document.querySelector('#ask .cover'); cover.replaceChildren();
		cover.classList.toggle('disc', !item.cover);
		if (item.cover) { const img = el('img'); img.alt = ''; img.src = '/api/library/cover?id=' + encodeURIComponent(item.id) + '&v=' + item.cover; cover.append(img); }
		put($('ask-game'), item.title); $('ask-facts').replaceChildren(el('span', '', say(item.type)), el('span', '', bytes(item.bytes)));
		$('ask-no').textContent = say(asked.choices.length ? 'cancel' : 'anyway'); $('ask-no').onclick = null;
		put($('ask-title'), say(asked.title)); put($('ask-more'), say(asked.more, { n: unitName() }));
		const name = (choice) => put($('ask-go'), say(choice[3]));
		$('ask-choices').replaceChildren(...asked.choices.map((choice) => {
			const row = el('label', 'choice'), words = el('span'), box = el('input', 'tick'); box.type = 'radio'; box.name = 'answer'; box.value = choice[0]; box.checked = choice[0] === question.first;
			words.append(el('span', 'title', say(choice[1])), el('small', '', say(choice[2]))); row.append(words, box);
			if (box.checked) name(choice);
			box.addEventListener('change', () => name(choice));
			return row;
		}));
		// Another device is at the same game: what it does, then the two ways on. A warning, not a lock.
		if (question.other) { const list = el('ul'), li = makeOther(question.other); updateOther(li, { ...question.other, title: say('doing_' + question.other.op) }); li.parts.meta.remove(); li.parts.more.remove(); list.append(li); $('ask-choices').append(list); if (!/Tv$/.test(question.other.from)) put($('ask-title'), say('askSameOther')); put($('ask-go'), say(/Tv$/.test(question.other.from) ? 'letItEnd' : 'letItEndOther')); put($('ask-more'), say(asked.more, { n: (unit().name || say('noName')) + ' (' + unit().address + ')' })); $('ask-no').onclick = () => install({ ...answers, [question.id]: 'go' }, consoles); }
		$('ask-go').onclick = () => {
			if (question.other) { $('ask').close(); return; } const said = document.querySelector('#ask-choices :checked').value; $('ask').close(); install({ ...answers, [question.id]: said }, consoles); };
		$('ask').showModal(); move($('ask-form'), { y: 80, fade: 0 }, 560);
	}

	// ---- Several consoles ----------------------------------------------------------
	const units = () => ((lastState || {}).app || {}).consoles || [];
	const unitType = (one) => ({ ps4: 'PS4', ps5: 'PS5' })[one.type] || '';
	// Two can have the same name: the address is said with it, always.
	const known = (one) => [unitType(one), one.address];
	const spans = (list, cls) => list.filter(Boolean).map((text) => el('span', cls || '', text));

	let scope = 'all';
	// Work on more than one console, of this device or of another: only then is there something to choose between.
	const apart = () => scope === 'one' || new Set([...(((lastState || {}).app || {}).queue || []), ...(((lastState || {}).others || {}).jobs || [])].map((t) => t.console).filter(Boolean)).size > 1;
	function drawGroups(queue) {
		const here = unit().id, all = scope === 'all' || units().length < 2, shown = all ? queue : queue.filter((t) => t.console === here);
		for (const name of ['all', 'one']) $('scope-' + name).setAttribute('aria-pressed', scope === name);
		put($('scope-one').firstElementChild, say('onlyOne', { n: unitName(18) || say('noConsole') }));
		// One choice on several consoles: a line over the groups, with the one way to stop them all.
		const sets = new Map(); for (const t of all ? queue : []) if (t.set) sets.set(t.set, [...(sets.get(t.set) || []), t]);
		fillList($('batches'), null, [...sets].filter(([, list]) => list.length > 1).map(([id, list]) => ({ id, title: list[0].title, n: list.length })), (one) => {
			const li = el('li', 'batch'), words = el('div'), button = el('button', 'button plain', say('cancelAll'));
			words.append(el('div', 'title', one.title), li.meta = el('div', 'task-meta')); button.addEventListener('click', () => order({ action: 'cancel', set: one.id })); li.append(words, button); return li;
		}, (li, one) => put(li.meta, say('inSeveral', { n: one.n })));
		const box = $('groups');
		for (const group of [...box.children]) if (!units().some((one) => one.id === group.dataset.of)) group.remove();
		for (const one of units()) {
			let group = box.querySelector(`[data-of="${one.id}"]`); const mine = shown.filter((t) => t.console === one.id);
			if (!group && !mine.length) continue;
			if (!group) {
				group = el('div'); group.dataset.of = one.id;
				const head = el('div', 'unit'), words = el('div'), button = el('button', 'button plain');
				button.addEventListener('click', () => order({ action: (units().find((u) => u.id === one.id) || {}).paused ? 'resume' : 'pause', console: one.id }));
				words.append(el('h3', '', one.name || say('noName')), ...spans(known(one), 'soft')); head.append(words, button); group.append(head, el('ul', 'rows')); box.append(group);
			}
			group.hidden = !mine.length; group.firstChild.hidden = !all; put(group.querySelector('.unit .button'), say(one.paused ? 'resume' : 'pause'));
			fillList(group.lastChild, null, mine, makeTask, updateTask);
		}
	}
	for (const name of ['all', 'one']) $('scope-' + name).addEventListener('click', () => { scope = name; if (lastState) render(lastState); });

	// What other devices do on the console, as each wrote it there: read, never commanded. Its text is only ever text.
	function makeOther(job) {
		const li = el('li'), words = el('div'), p = li.parts = { lamp: el('span', 'lamp'), title: el('div', 'title'), meta: el('div', 'task-meta'), more: el('div', 'task-meta'), progress: el('div', 'progress'), bar: bar(), percent: el('b') };
		words.append(p.title, p.meta, p.more); p.progress.append(p.bar, p.percent); li.append(p.lamp, words, p.progress); return li;
	}
	function updateOther(li, job) {
		const p = li.parts, one = units().find((u) => u.id === job.console), many = scope === 'all' && apart() && tab === 1;
		li.className = `task state-${job.state}${job.state === 'running' ? ' moving' : job.state === 'error' ? ' failed' : ''}`;
		p.lamp.className = 'lamp' + (['running', 'done'].includes(job.state) ? ' on' : job.state === 'error' ? ' no' : '');
		put(p.title, job.title);
		const what = job.state === 'running' ? say('doing_' + job.op) : job.state === 'silent' ? say('silent' + job.from) : job.state === 'done' ? say('did_' + job.op) : say('failed', { n: own(job.message) });
		const state = el('span', 'state', what), more = [...(many && one ? [one.name || say('noName'), ...known(one)] : []), job.state === 'silent' ? say('stoppedAt', { n: job.percent }) : ''];
		p.meta.replaceChildren(state, ...spans([say('from' + job.from)])); p.more.replaceChildren(...spans(more));
		p.progress.hidden = job.state !== 'running'; p.bar.set(job.percent, job.title); put(p.percent, Math.round(job.percent) + '%');
	}
	function drawOthers(others) {
		const jobs = ((others || {}).jobs || []).filter((job) => scope === 'all' || job.console === unit().id), now = jobs.filter((job) => ['running', 'silent'].includes(job.state)), past = jobs.filter((job) => !now.includes(job));
		const unsure = [...((others || {}).noFtp || []).map((id) => units().find((u) => u.id === id)).filter((one) => one && (scope === 'all' || one.id === unit().id)).map((one) => say('unsureFtp', { n: (one.name || say('noName')) + ' ' + one.address })), ...((others || {}).older ? [say('unsureOld')] : [])];
		$('others').hidden = !jobs.length && !unsure.length;
		fillList($('others-now'), null, now, makeOther, updateOther); fillList($('others-past'), null, past, makeOther, updateOther);
		$('others-last').hidden = !past.length; put($('others-unsure'), unsure.join(' ')); $('others-unsure').hidden = !unsure.length;
	}

	$('others-clear').addEventListener('click', () => act('/api/others', { action: 'clear' }).then(refresh));

	// The rows of both sheets: the console, what is known of it, and a circle only where it can be chosen.
	function consoleRow(one, kind, facts, why, on) {
		const row = el(why && kind === 'checkbox' ? 'div' : 'label', 'choice' + (why && kind === 'checkbox' ? ' no' : '')), words = el('span'), meta = el('span', 'task-meta'), more = el('span', 'task-meta');
		const name = el('span', 'named'); name.append(el('b', 'title', one.name || say('noName')), el('span', 'soft', one.address));
		if (kind === 'radio') meta.append(...spans([unitType(one)]), ...facts, ...spans([why], 'why'));
		else { meta.append(...spans([unitType(one) + (one.firmware ? ' ' + say('firmware', { n: one.firmware }) : ''), one.free && !why ? say('free', { n: bytes(one.free) }) : ''])); more.append(...facts, ...spans([why], 'why')); }
		words.append(name, meta, more); row.append(words);
		if (!why || kind === 'radio') { const box = row.box = el('input', 'tick'); box.type = kind; box.name = kind; box.value = one.id; box.checked = on; row.append(box); }
		return row;
	}
	for (const button of document.querySelectorAll('.which')) button.addEventListener('click', () => {
		$('which-list').replaceChildren(...units().map((one) => {
			const row = consoleRow(one, 'radio', one.on ? spans([say('answers')], 'yes') : [], one.on ? '' : say('isOff'), one.id === unit().id);
			row.box.addEventListener('click', () => { $('which').close(); if (one.id !== unit().id) act('/api/console', { id: one.id }).then(refresh); }); return row;
		}));
		$('which').showModal(); move($('which').firstElementChild, { y: 80, fade: 0 }, 560);
	});
	$('several').addEventListener('click', async () => {
		const picked = [...shelf.picked.values()], first = picked[0], { status, data } = await api('/api/library/check', { ids: picked.map((item) => item.id) }).catch(() => ({ status: 0, data: {} }));
		if (status !== 200) { tell(busy(status, data) || wrong(data, 'noAnswer')); return; }
		const art = document.querySelector('#where .cover'); art.replaceChildren(); art.classList.toggle('disc', !first.cover);
		if (first.cover) { const img = el('img'); img.alt = ''; img.src = '/api/library/cover?id=' + encodeURIComponent(first.id) + '&v=' + first.cover; art.append(img); }
		put($('where-game'), first.title); $('where-facts').replaceChildren(...spans([picked.length > 1 ? say('packages', { n: picked.length }) : say(first.type), bytes(picked.reduce((sum, item) => sum + item.bytes, 0))]));
		const go = () => { const n = $('where').querySelectorAll('input:checked').length, only = data.consoles.find((c) => c.id === ($('where').querySelector('input:checked') || {}).value); $('where-go').disabled = !n; put($('where-go'), n === 1 ? say('installOn', { n: only.name || say('noName') }) : say('installOnN', { n })); };
		$('where-list').replaceChildren(...data.consoles.map((one) => {
			const why = one.why === 'space' ? say('lacks', { n: bytes(one.short) }) : one.why === 'off' ? say('isOff') : one.why === 'type' ? say('onlyPs5') : one.why === 'installer' ? say('installerNo') : '';
			const facts = why ? [] : one.installed ? spans([say('gameThere')], 'why') : spans([say(one.free ? 'installerReady' : 'freeUnknown')]);
			const row = consoleRow(one, 'checkbox', facts, why, one.picked); if (row.box) row.box.addEventListener('change', go); return row;
		}));
		$('where-go').onclick = () => { const to = [...$('where').querySelectorAll('input:checked')].map((box) => box.value); $('where').close(); install({}, to); };
		go(); $('where').showModal(); move($('where').firstElementChild, { y: 80, fade: 0 }, 560);
	});

	// ---- Captures ------------------------------------------------------------------
	// The list comes once, newest first. A small picture is asked for only when its place comes on the screen, two at a time.
	const album = { items: [], shown: [], read: '', kind: 'all', drawn: '' }, seen = new Set();
	const allowed = () => ((lastState || {}).captures || {}).allowed !== false;
	const eye = new IntersectionObserver((all) => { for (const { target, isIntersecting } of all) if (isIntersecting) seen.add(target); else seen.delete(target); look(); });
	let looking = 0;
	function look() {
		for (const node of seen) {
			if (looking >= 2) return;
			if (!node.want) { seen.delete(node); continue; }
			const img = el('img'); ++looking; img.alt = '';
			const url = node.want; node.want = '';
			img.onload = () => { --looking; node.prepend(img); move(img, { fade: 0 }, 300); look(); }; img.onerror = () => { --looking; look(); }; img.src = url;
		}
	}
	const clock = (time) => new Date(time).toLocaleTimeString(portuguese ? 'pt-PT' : 'en-GB', { hour: '2-digit', minute: '2-digit' });
	function dayOf(time) {
		const day = new Date(time), today = new Date(), far = Math.round((new Date(today.toDateString()) - new Date(day.toDateString())) / 864e5);
		return far === 0 ? say('today') : far === 1 ? say('yesterday') : day.toLocaleDateString(portuguese ? 'pt-PT' : 'en-GB', { day: 'numeric', month: 'long' });
	}
	async function readCaptures() {
		const key = unit().id + '/' + ((lastState.captures || {}).rev || 0);
		if (tab !== 3 || !allowed() || album.read === key || album.reading) return;
		if (album.of !== unit().id) { Object.assign(album, { of: unit().id, items: [], read: '', drawn: '', failed: false }); showCaptures(); } // another console's are not shown under this one's name
		album.reading = true; const { status, data } = await api('/api/captures?console=' + unit().id).catch(() => ({ status: 0, data: {} })); album.reading = false;
		if (status !== 200) { album.failed = true; album.items = []; album.drawn = ''; showCaptures(); return; }
		album.failed = false; album.read = key; album.items = data.items; album.drawn = ''; showCaptures();
	}
	const PLAY = '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M9.2 7.2v9.6l8-4.8z"/></svg>';
	function showCaptures() {
		if (tab !== 3) return;
		const ps5 = unit().type === 'ps5', off = !allowed(), count = (kind) => album.items.filter((one) => one.kind === kind).length;
		if (ps5) album.kind = 'all';
		const key = off ? 'capturesOff' : album.read ? album.items.length ? '' : 'noCaptures' : album.failed ? 'capturesFailed' : 'readingCaptures';
		$('app').style.setProperty('--dock', $('dock').offsetHeight + 'px');
		$('kinds').hidden = off; for (const kind of ['all', 'photo', 'video']) { const node = $('kind-' + kind); node.setAttribute('aria-pressed', album.kind === kind); node.hidden = ps5; put(node.lastElementChild, String(kind === 'all' ? album.items.length : count(kind))); }
		if (ps5) { $('kind-photo').hidden = false; $('kind-photo').setAttribute('aria-pressed', true); } // nothing else to choose from there
		$('captures-empty').hidden = !key; if (key) { put($('captures-empty').firstElementChild, say(key)); put($('captures-empty').lastElementChild, !(key + 'More' in WORDS) ? '' : say(key + 'More', { n: (lastState.captures || {}).device || '' })); }
		$('captures-say').hidden = !ps5 || off; put($('captures-say'), say('ps5Captures'));
		$('goes').hidden = off; put($('goes'), say(ps5 ? 'ps5Originals' : 'capturesHere'));
		const now = off ? 'off' : album.read + album.kind; if (album.drawn === now) { fit(); return; } album.drawn = now;
		album.shown = off ? [] : album.items.filter((one) => album.kind === 'all' || one.kind === album.kind);
		// Under its game and its day, newest first: the same game on another day is another heading.
		const days = new Map(); for (const one of album.shown) { const day = dayOf(one.time), at = day + '/' + (one.game || ''); if (!days.has(at)) days.set(at, { day, game: one.game, list: [] }); days.get(at).list.push(one); }
		const nodes = []; seen.clear(); eye.disconnect();
		for (const { day, game, list } of days.values()) {
			const head = el('div', 'day'), grid = el('div', 'shots'); head.append(el('h3', '', game || (ps5 ? day : say('noGame')))); if (!ps5) head.append(el('span', 'soft', day));
			grid.append(...list.map((one) => {
				const node = el('button', 'shot'); node.type = 'button'; node.setAttribute('aria-label', [say(one.kind), one.game, day, clock(one.time)].filter(Boolean).join(', '));
				if (one.kind === 'video') { node.insertAdjacentHTML('beforeend', PLAY); node.append(el('span', '', say('video'))); } else { node.want = '/api/captures/small?id=' + encodeURIComponent(one.id); eye.observe(node); }
				node.addEventListener('click', () => view(album.shown.indexOf(one))); return node;
			}));
			nodes.push(head, grid);
		}
		$('captures').replaceChildren(...nodes); fit(); $('app').style.setProperty('--spare', '0px'); setTimeout(evenOut, 0);
	}
	// The first screen ends under a row of pictures: the glass takes what is over.
	function evenOut() {
		if (tab !== 3 || scrollY > 0 || !album.shown.length) return;
		const top = $('captures').offsetTop + document.querySelector('#panel-3').offsetTop + document.querySelector('#app .sheet').offsetTop - (parseFloat($('app').style.getPropertyValue('--spare')) || 0), end = document.documentElement.clientHeight - $('dock').offsetHeight;
		const ends = [...document.querySelectorAll('.shot')].slice(0, 12).map((node) => top + node.offsetTop - $('captures').offsetTop + node.offsetHeight + 9).filter((y) => y <= end); $('app').style.setProperty('--spare', (ends.length ? end - Math.max(...ends) : 0) + 'px');
	}
	for (const kind of ['all', 'photo', 'video']) $('kind-' + kind).addEventListener('click', () => { album.kind = kind; showCaptures(); });
	$('reread').addEventListener('click', () => { album.read = ''; readCaptures(); });

	// One, whole. The lights around it are the picture itself: the small one stands there while the whole one comes.
	let at = 0;
	function glow(img) {
		const canvas = document.querySelector('.picture canvas'), box = canvas.getBoundingClientRect(), dpr = Math.min(3, devicePixelRatio || 1), pitch = 5.5, cols = Math.ceil(box.width / pitch), rows = Math.ceil(box.height / pitch), small = document.createElement('canvas'), s = small.getContext('2d'), g = canvas.getContext('2d');
		small.width = cols; small.height = rows; canvas.width = box.width * dpr; canvas.height = box.height * dpr;
		const high = cols * 9 / 16, top = (rows - high) / 2; s.filter = 'blur(3px) saturate(1.2)';
		for (const [y, turn] of [[top, 1], [top, -1], [top + 2 * high, -1]]) { s.save(); s.translate(0, y); s.scale(1, turn); s.drawImage(img, -3, 0, cols + 6, high); s.restore(); }
		s.filter = 'none'; s.globalCompositeOperation = 'destination-in'; const fade = s.createLinearGradient(0, 0, 0, rows), edge = top / rows; for (const [o, a] of [[0, 0], [Math.max(0, edge - 0.02), 0.6], [Math.min(1, 1 - edge + 0.02), 0.6], [1, 0]]) fade.addColorStop(o, `rgba(0,0,0,${a})`); s.fillStyle = fade; s.fillRect(0, 0, cols, rows);
		g.imageSmoothingEnabled = false; g.drawImage(small, 0, 0, cols * pitch * dpr, rows * pitch * dpr); g.globalCompositeOperation = 'destination-in'; g.fillStyle = '#000'; g.beginPath(); const r = pitch * dpr * 0.36;
		for (let y = 0; y < rows; ++y) for (let x = 0; x < cols; ++x) { const X = (x + 0.5) * pitch * dpr, Y = (y + 0.5) * pitch * dpr; g.moveTo(X + r, Y); g.arc(X, Y, r, 0, 7); } g.fill();
	}
	const minutes = (s) => Math.floor(s / 60) + ':' + String(Math.floor(s % 60)).padStart(2, '0');
	function view(n) {
		const one = album.shown[at = Math.max(0, Math.min(album.shown.length - 1, n))], img = document.querySelector('.picture img'), video = one.kind === 'video';
		if (!$('viewer').open) $('viewer').showModal();
		put($('viewer-game'), one.game || say(one.kind)); $('viewer-facts').replaceChildren(...spans([dayOf(one.time) + ', ' + clock(one.time), bytes(one.bytes)]));
		put($('viewer-prev'), say('prev')); put($('viewer-next'), say('next')); $('viewer-prev').disabled = at === 0; $('viewer-next').disabled = at === album.shown.length - 1; put($('viewer-at'), say('placeOf', { n: at + 1, of: album.shown.length }));
		put($('viewer-save'), say('saveHere')); put($('viewer-note'), say('savesHere'));
		$('play').hidden = !video; $('viewer').classList.toggle('is-video', video);
		const url = '/api/captures/file?id=' + encodeURIComponent(one.id), canvas = document.querySelector('.picture canvas'); canvas.width = canvas.width;
		$('viewer-save').href = url + '&save=1'; $('viewer-save').download = one.name || '';
		film.pause(); film.hidden = !video; img.hidden = video; img.removeAttribute('src');
		if (video) { film.jump = one.jump !== false; film.long = one.length || 0; put($('play-note'), film.jump ? '' : say('noJump')); $('play-note').hidden = film.jump; $('play-back').hidden = $('play-on').hidden = !film.jump; film.src = url; film.play().catch(() => {}); playing(); return; }
		film.removeAttribute('src');
		img.onload = () => glow(img); img.src = url;
	}
	// The browser plays it as it comes; the keys and the line are ours, to be the same on every phone.
	const film = $('film'), track = $('play-track'), ends = () => Number.isFinite(film.duration) ? film.duration : film.long || 0;
	function playing() {
		const all = ends(), now = Math.min(film.currentTime || 0, all), part = all ? 100 * now / all : 0, ready = film.buffered.length && all ? 100 * film.buffered.end(film.buffered.length - 1) / all : 0;
		put($('play-at'), minutes(now)); put($('play-of'), minutes(all));
		track.querySelector('.read').style.width = Math.max(part, ready) + '%'; track.querySelector('.gone').style.width = part + '%'; track.querySelector('.knob').style.left = part + '%'; track.querySelector('.knob').hidden = !film.jump;
		for (const [name, value] of [['min', 0], ['max', Math.round(all)], ['now', Math.round(now)], ['text', minutes(now)]]) track.setAttribute('aria-value' + name, value);
		const still = film.paused; $('play-go').setAttribute('aria-label', say(still ? 'playGo' : 'playPause')); $('play-go').firstElementChild.classList.toggle('solid', still); $('play-go').firstElementChild.firstElementChild.setAttribute('d', still ? 'M8.5 5.5v13l10-6.5z' : 'M8.5 5.5v13M15.5 5.5v13');
	}
	for (const name of ['timeupdate', 'durationchange', 'progress', 'play', 'pause', 'ended', 'seeked']) film.addEventListener(name, playing);
	film.addEventListener('error', () => { if (film.getAttribute('src')) { put($('play-note'), say('cannotPlay')); $('play-note').hidden = false; } });
	const jumpTo = (time) => { if (film.jump && ends()) { film.currentTime = Math.max(0, Math.min(ends() - 0.1, time)); playing(); } };
	$('play-go').addEventListener('click', () => { if (film.paused) film.play().catch(() => {}); else film.pause(); });
	$('play-back').addEventListener('click', () => jumpTo(film.currentTime - 10)); $('play-on').addEventListener('click', () => jumpTo(film.currentTime + 10));
	const drag = (event) => { const box = track.getBoundingClientRect(); jumpTo(ends() * (event.clientX - box.left) / box.width); };
	track.addEventListener('pointerdown', (event) => { track.setPointerCapture(event.pointerId); drag(event); });
	track.addEventListener('pointermove', (event) => { if (track.hasPointerCapture(event.pointerId)) drag(event); });
	track.addEventListener('keydown', (event) => { const by = { ArrowRight: 5, ArrowLeft: -5 }[event.key]; if (by) { event.preventDefault(); jumpTo(film.currentTime + by); } });
	$('viewer').addEventListener('close', () => { field.wake(); film.pause(); film.removeAttribute('src'); film.load(); });
	// Sideways to the next one, down to close, as in the phone's own gallery.
	const picture = document.querySelector('.picture'); let began = null;
	picture.addEventListener('pointerdown', (event) => { began = event.isPrimary ? { x: event.clientX, y: event.clientY } : null; });
	picture.addEventListener('pointercancel', () => { began = null; });
	picture.addEventListener('pointerup', (event) => { if (!began) return; const x = event.clientX - began.x, y = event.clientY - began.y; began = null; if (Math.abs(x) > 50 && Math.abs(x) > 1.5 * Math.abs(y)) { if (x < 0 ? at < album.shown.length - 1 : at > 0) view(at + (x < 0 ? 1 : -1)); } else if (y > 80) $('viewer').close(); });
	$('viewer-save').addEventListener('click', () => put($('viewer-note'), say('saved')));
	$('viewer-prev').addEventListener('click', () => view(at - 1)); $('viewer-next').addEventListener('click', () => view(at + 1)); $('viewer-close').addEventListener('click', () => $('viewer').close());

	function updateSendBox() {
		if (tab !== 2) { $('send-box').hidden = true; $('app').classList.remove('choosing'); return; }
		const picked = ((lastState && lastState.uploads) || []).filter((u) => chosen.has(u.id)), open = picked.length > 0, box = $('send-box'), app = (lastState && lastState.app) || {};
		if (box.hidden === open) {
			box.hidden = !open;
			$('pickers').hidden = open;
			$('app').classList.toggle('choosing', open);
			if (open) { $('send-result').textContent = ''; const r = box.getBoundingClientRect(); move(box, { y: 70, scale: 0.86, fade: 0 }, 620, `${touched.x - r.left}px 100%`); }
			else move($('pickers'), { y: 30, scale: 0.94, fade: 0 }, 520);
		}
		if (!open) return;
		const size = bytes(picked.reduce((sum, u) => sum + u.bytes, 0)), can = picked.every((u) => u.hasPkg);
		put($('chosen'), say(picked.length === 1 ? 'chosenOne' : 'chosen', { n: picked.length, size }));
		$('send-install').disabled = !can;
		$('send-ftp').disabled = !app.canUseFtp;
		const why = [can ? '' : say('onlyPkg'), app.canUseFtp ? '' : say('noFtp')].filter(Boolean).join(' ');
		put($('why-not'), why); $('why-not').hidden = !why;
	}

	async function refresh() {
		if (loading) return;
		loading = true;
		const { status, data } = await api('/api/state').catch(() => ({ status: 0 }));
		loading = false;
		if ($('app').hidden) return;
		// A refusal is an answer: the PC is there, and what it last said stays.
		if (status) { misses = 0; heard = performance.now(); } else if (++misses === 2 && lastState) render(lastState); // what was under way says that it stopped
		if (status !== 200) {
			if (!lastState) { put($('status-more'), busy(status, data)); $('status-more').hidden = !$('status-more').textContent; }
			// Neither the PC nor the upload has given a sign for longer than the PC itself waits (30 s): the next file has its turn.
			if (upload && Math.min(still(), performance.now() - heard) > 35000) upload.xhr.abort();
			now();
			return;
		}
		lastState = data;
		render(data);
	}

	let resultTimer = 0;
	function result(text, bad) {
		const node = $('send-result');
		clearTimeout(resultTimer);
		node.textContent = text;
		node.className = bad ? 'bad' : '';
		move(node, { y: 40, scale: 0.8, fade: 0 }, 560);
		resultTimer = setTimeout(() => { node.textContent = ''; }, bad ? 12000 : 6000);
	}
	let sendingOff = false; // a second tap is not a second order
	async function send(target) {
		const body = { ids: [...chosen], target };
		if (target === 'ftp') body.directory = $('ftp-dir').value.trim();
		if (sendingOff) return;
		sendingOff = true;
		const { status, data } = await api('/api/send', body).catch(() => ({ status: 0, data: { error: say('sayLost') } }));
		sendingOff = false;
		if (status === 202) { chosen.clear(); updateSendBox(); openTab(1); fly($('dock')); }
		result(status === 202 ? say('queued', { n: data.queued }) : (busy(status, data) || wrong(data, 'notSent')), status !== 202);
		refresh();
	}
	$('send-install').addEventListener('click', () => send('install'));
	$('send-ftp').addEventListener('click', () => send('ftp'));
	$('ftp-dir').addEventListener('input', () => { ftpDirTouched = true; });

	// ---- Sending from this phone -------------------------------------------------
	// A light leaves the button that was touched and enters the glass, where the wave begins.
	function fly(button) {
		const a = button.getBoundingClientRect(), b = field.canvas.getBoundingClientRect();
		if (calm.matches || b.bottom < 40) return;
		const dot = el('span', 'spark'), x = Math.max(a.left, Math.min(a.right, touched.x)), y = a.top + a.height / 2, end = b.top + b.height * 0.8;
		dot.style.left = x + 'px'; dot.style.top = y + 'px';
		document.body.append(dot);
		dot.animate([{ transform: 'scale(.2)', opacity: 0 }, { transform: 'translateY(-14px) scale(1.2)', opacity: 1, offset: 0.2 }, { transform: `translateY(${end - y}px) scale(.6)`, opacity: 1 }], { duration: 520, easing: 'cubic-bezier(.5, 0, .3, 1)' }).onfinish = () => { dot.remove(); field.ripple((x - b.left) / b.width, 0.8, 'cyan'); };
	}

	// One file at a time, straight from the phone's storage: no copy in memory.
	function uploadOne(file, relative, batch, row) {
		return new Promise((resolve) => {
			const xhr = new XMLHttpRequest(), many = crowd;
			const query = '?path=' + encodeURIComponent(relative) + (batch ? '&batch=' + batch : '');
			const fail = (text) => { resolve(false); fell(row, text); upload = null; field.ripple(0.5, 0.1, 'bad'); hold('refused'); };
			upload.xhr = xhr;
			xhr.open('POST', '/api/upload' + query);
			xhr.setRequestHeader('Content-Type', 'application/octet-stream');
			xhr.setRequestHeader('X-OrbisLink-CSRF', csrf);
			xhr.upload.onprogress = (event) => {
				if (!event.lengthComputable) return;
				const percent = event.total ? 100 * event.loaded / event.total : 100;
				row.set(percent);
				put(row.meta, percent < 100 ? say('sending') + ', ' + bytes(file.size) : say('saySaving'));
				if (upload) { upload.percent = percent; upload.moved = performance.now(); now(); }
			};
			xhr.onload = () => {
				resolve(xhr.status === 201); // before what is drawn, which must never hold up the next file
				let data = {};
				try { data = JSON.parse(xhr.responseText); } catch (e) { /* empty */ }
				if (xhr.status === 401) showLogin();
				if (xhr.status !== 201) { fail(busy(xhr.status, data) || say('failed', { n: own(data.error) || xhr.status })); return; }
				row.li.className = 'task quick state-completed';
				row.meta.textContent = (data.renamed ? say('arrivedAs', { n: data.name }) : say('arrived')) + ', ' + bytes(data.bytes);
				row.progress.hidden = true;
				if (!many) field.ripple(0.5, 0, 'ok');
				// It is in the list below by now: the row has said what it had to.
				setTimeout(() => { if (many) { row.li.remove(); return; } const gone = () => { row.li.remove(); if (lastState) render(lastState); }; const out = !calm.matches && row.li.offsetParent && row.li.animate([{ opacity: 1 }, { opacity: 0 }], { duration: 260, fill: 'forwards' }); if (out) out.onfinish = gone; else gone(); }, data.renamed ? 8000 : 2600);
			};
			xhr.onerror = xhr.onabort = () => fail(say('connectionLost'));
			xhr.send(file);
		});
	}
	function fell(row, text) { row.progress.hidden = true; row.meta.textContent = text; row.li.className = 'task quick failed'; row.lamp.className = 'lamp no'; }

	function transferRow(name, size) {
		const li = el('li', 'task quick'), words = el('div'), progress = el('div', 'progress'), line = bar(), lamp = el('span', 'lamp'), meta = el('div', 'task-meta', say('waiting') + ', ' + bytes(size)), percent = el('b', '', '0%');
		words.append(el('div', 'title', name), meta);
		progress.append(line, percent);
		li.append(lamp, words, progress);
		line.set(0, name);
		$('transfers').prepend(li);
		$('uploads-empty').hidden = true;
		if (!crowd) move(li, { y: 60, fade: 0 });
		return { li, meta, lamp, progress, set: (p) => { line.set(p, name); percent.textContent = Math.round(p) + '%'; } };
	}

	async function uploadAll(files, folder) {
		const limit = (lastState && lastState.maxUploadBytes) || Infinity;
		const batch = folder ? Math.random().toString(36).slice(2, 12) : '';
		let ok = true, left = files.length, row = null;
		crowd = left > 8;
		try {
			for (const file of files) {
				const relative = folder && file.webkitRelativePath ? file.webkitRelativePath : file.name;
				--left; --soon; row = null;
				row = transferRow(relative, file.size);
				if (file.size > limit) { fell(row, say('tooLarge', { n: bytes(limit) })); ok = false; hold('refused'); continue; }
				row.meta.textContent = say('sending') + ', ' + bytes(file.size);
				row.li.className = 'task quick state-sending moving';
				row.lamp.className = 'lamp on';
				upload = { name: relative, percent: 0, moved: performance.now() - (misses > 1 ? STILL : 0) };
				now();
				ok = await uploadOne(file, relative, batch, row) && ok;
			}
		} catch (error) { // a fault of this page: the set ends here, and the next one still goes
			ok = false; soon -= left;
			if (row) fell(row, say('notSent'));
			result(say('notSent'), true);
		}
		if (soon) return; // the next set follows at once
		upload = null;
		crowd = false;
		if (ok) hold('arrived'); else now();
		refresh();
	}
	for (const [id, folder] of [['pick-files', false], ['pick-folder', true]]) $(id).addEventListener('change', (event) => {
		const files = [...event.target.files];
		event.target.value = '';
		if (!files.length) return;
		if (upload || soon) result(say('goesNext'));
		openTab(byTv() ? 1 : 2);
		soon += files.length;
		fit();
		now();
		fly(event.target.parentNode);
		// One set after the other: the glass tells of one file, and the PC has few places.
		sets = sets.then(() => uploadAll(files, folder)).catch(() => { upload = null; });
	});
	// Folder picking where the browser has it (not iOS Safari).
	if (!('webkitdirectory' in document.createElement('input'))) $('folder-label').hidden = true;

	// Nothing runs while nobody is looking; the first thing on coming back is the truth.
	document.addEventListener('visibilitychange', () => {
		clearTimeout(countdown);
		if (locked && !document.hidden) count();
		if (upload) upload.moved = performance.now(); // out of sight nobody measured
		if ($('app').hidden) { if (again && !document.hidden) start(); return; }
		clearInterval(timer);
		timer = document.hidden ? 0 : setInterval(refresh, 1000);
		if (!document.hidden) refresh();
	});

	start();
})();
