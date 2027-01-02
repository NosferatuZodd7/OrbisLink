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
		notPaired: ['Este telemóvel já não está emparelhado.', 'This phone is no longer paired.'],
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
		sayOff: ['A consola não responde', 'The console does not answer'], sayOffMore: ['Vê se está ligada e na mesma rede.', 'Check that it is on, on the same network.'],
		sayNone: ['Escolhe uma consola no PC', 'Choose a console on the PC'],
		sayLost: ['Sem ligação ao PC', 'No connection to the PC'], sayLostMore: ['Confirma que o OrbisLink está aberto e que estás na rede de casa.', 'Check that OrbisLink is open and that you are on the home network.'],
		sayUpload: ['A enviar para o PC', 'Sending to the PC'], saySaving: ['A guardar no PC', 'Saving on the PC'], sayRefused: ['O ficheiro não chegou', 'The file did not arrive'],
		saySending: ['A enviar para a consola', 'Sending to the console'], sayInstalling: ['A instalar na consola', 'Installing on the console'], sayValidating: ['A verificar o ficheiro', 'Checking the file'],
		sayPending: ['À espera na fila', 'Waiting in the queue'], sayPaused: ['Fila em pausa', 'Queue paused'], sayInstaller: ['À espera do instalador', 'Waiting for the installer'], sayDone: ['Concluído', 'Done'], sayTheirs: ['Outro aparelho está a usar a consola', 'Another device is using the console'],
		pause: ['Pausar a fila', 'Pause the queue'], resume: ['Retomar a fila', 'Resume the queue'], pauseNext: ['A fila para quando isto acabar.', 'The queue stops when this is done.'], pauseConvert: ['Converte até ao fim e depois para.', 'It converts to the end, then stops.'], nowhere: ['Nenhuma consola pode receber isto agora', 'No console can take this now'], cancel: ['Cancelar', 'Cancel'], retry: ['Repetir', 'Retry'],
		queue: ['Fila', 'Queue'], received: ['Recebidos', 'Received'], finished: ['Terminados', 'Finished'],
		queueEmpty: ['Nada à espera nem a decorrer.', 'Nothing waiting or under way.'],
		uploadsEmpty: ['O que enviares deste telemóvel fica no PC. Depois, aqui, escolhes o que vai para a consola.', 'What you send from this phone stays on the PC. Then, here, you choose what goes to the console.'],
		historyEmpty: ['Ainda não acabou nenhum envio.', 'No finished jobs.'],
		pending: ['À espera', 'Waiting'], validating: ['A verificar', 'Checking'], sending: ['A enviar', 'Sending'], installing: ['A instalar', 'Installing'], completed: ['Concluído', 'Done'], error: ['Falhou', 'Failed'], cancelled: ['Cancelado', 'Cancelled'],
		toInstall: ['Instalação', 'Install'], overFtp: ['FTP', 'FTP'], left: ['faltam {n}', '{n} left'], leftOne: ['falta {n}', '{n} left'],
		sendFiles: ['Enviar para o PC', 'Send to the PC'], folder: ['Pasta', 'Folder'], sendFolder: ['Enviar uma pasta para o PC', 'Send a folder to the PC'],
		limit: ['Até {n} por ficheiro.', 'Up to {n} per file.'], staysOnPc: ['Estão no PC. Escolhe o que vai para a consola.', 'They are on the PC. Choose what goes to the console.'],
		files: ['{n} ficheiros', '{n} files'], oneFile: ['1 ficheiro', '1 file'],
		chosen: ['{n} escolhidos, {size}', '{n} chosen, {size}'],
		install: ['Instalar na consola', 'Install on the console'], ftpDir: ['Pasta na consola', 'Folder on the console'], sendFtp: ['Copiar para uma pasta da consola', 'Copy to a folder on the console'],
		onlyPkg: ['Só se instalam ficheiros pkg.', 'Only pkg files can be installed.'], noFtp: ['O FTP da consola não responde.', 'FTP on the console does not answer.'],
		queued: ['{n} na fila do PC', '{n} in the queue on the PC'], notSent: ['Não foi possível enviar.', 'Could not send.'],
		noAnswer: ['O PC não respondeu.', 'The PC did not answer.'],
		waiting: ['À espera', 'Waiting'], arrived: ['Chegou ao PC', 'On the PC'], arrivedAs: ['Chegou ao PC como {n}', 'On the PC as {n}'], goesNext: ['Vai a seguir ao envio que está a decorrer.', 'It goes after the upload under way.'], andMore: ['{name}, mais {n} à espera', '{name}, {n} more waiting'],
		allCaptures: ['Todas as capturas', 'All captures'],
		and: ['e', 'and'], olderOnes: ['Versões anteriores', 'Earlier versions'], every: ['Todos', 'All'], none: ['Nenhum', 'None'], pick: ['Escolher', 'Choose'],
		toGo: ['{n} para instalar', '{n} to install'], nothingPicked: ['Nada escolhido', 'Nothing chosen'], allThere: ['Já está tudo nesta consola.', 'It is all on this console.'], allQueued: ['Já está na fila.', 'Already in the queue.'], queuedNow: ['Na fila', 'In the queue'], finishing: ['A acabar na consola', 'Finishing on the console'], newerThere: ['A consola tem uma mais recente', 'The console has a newer one'], pickOne: ['Escolhe as consolas', 'Choose the consoles'], onAnother: ['Instalar noutra consola', 'Install on another console'], onlyMissing: ['Envia só o que falta', 'Sends only what is missing'], thereAlready: ['Já instalado', 'Already installed'],
		gameNotOnPc: ['O jogo não está nas pastas do PC.', 'The game is not in the folders on the PC.'], gameNotOnConsole: ['O pacote do jogo não está na consola.', 'The package of the game is not on the console.'], gameFirst: ['Instala primeiro o jogo.', 'Install the game first.'],
		whatToSee: ['O que queres ver?', 'What do you want to see?'], byFtp: ['Copiar', 'Copy'],
		library: ['Biblioteca', 'Library'], onThisPc: ['No PC', 'On the PC'], onConsole: ['Ficheiros na consola', 'Files on the console'],
		search: ['Procurar', 'Search'], closeSearch: ['Fechar', 'Close'], searchPc: ['Procurar neste PC', 'Search this PC'], searchConsole: ['Procurar na consola', 'Search the console'],
		game: ['Jogo', 'Game'], update: ['Atualização', 'Update'], addon: ['DLC', 'DLC'], ps1: ['Disco PS1', 'PS1 disc'], ps2: ['Disco PS2', 'PS2 disc'],
		archive: ['Arquivo {n}', '{n} archive'], volumes: ['{n} volumes', '{n} volumes'], parts: ['Pacote em {n} partes', 'Package in {n} parts'], folderPs5: ['Pasta de jogo PS5', 'PS5 game folder'],
		installed: ['Instalado', 'Installed'], stillTo: ['Falta: {n}', 'Missing: {n}'], onItsWay: ['Na fila: {n}', 'In the queue: {n}'], doingElsewhere: ['Noutro aparelho', 'On another device'], doingElsewhereMore: ['Outro aparelho está a instalar este jogo.', 'Another device is installing this game.'], lackGame: ['Falta o jogo', 'The game is missing'], onlyPs5: ['Só PS5', 'PS5 only'], unreadable: ['Não se consegue ler', 'Cannot be read'],
		inTheApp: ['Instalam-se na app do PC', 'Installed in the PC app'], inTheAppMore: ['Arquivos, pacotes em partes e pastas de PS5.', 'Archives, packages in parts and PS5 folders.'],
		installOn: ['Instalar na {n}', 'Install on {n}'], convertInstall: ['Converter e instalar', 'Convert and install'], sendInstall: ['Enviar e instalar', 'Send and install'], clear: ['Limpar', 'Clear'],

		orderDisc: ['Vai para a {n}. Converter pode demorar.', 'It goes to {n}. Converting can take a while.'],
		orderFirst: ['O PC converte o disco e instala-o na {n}. A primeira conversão também descarrega os ficheiros do emulador (cerca de 109 MB, só uma vez).', 'The PC converts the disc and installs it on {n}. The first conversion also downloads the emulator files (about 109 MB, only once).'],
		noFolders: ['Escolhe no PC as pastas dos jogos', 'Choose your game folders on the PC'],
		noFoldersMore: ['Em Definições, Telemóvel e TV, carrega em Adicionar pasta. Os jogos aparecem aqui logo a seguir.', 'In Settings, Phone and TV, press Add folder. The games appear here right away.'],
		noGames: ['Não há jogos nessas pastas', 'No games in those folders'], noGamesMore: ['Aparecem aqui os pacotes .pkg e os discos de PS1 e PS2 que lá puseres.', 'The .pkg packages and PS1 and PS2 discs you put there appear here.'],
		unusable: ['{n} não se pode converter: {why}.', '{n} cannot be converted: {why}.'], noneUsable: ['O que há nessas pastas não se pode instalar', 'What is in those folders cannot be installed'],
		unreadable: ['O PC não conseguiu ler uma das pastas', 'The PC could not read one of the folders'], unreadableMore: ['Vê no PC se o disco dela está ligado e se a pasta ainda lá está.', 'On the PC, see that its drive is connected and the folder is still there.'],
		noneOnConsole: ['Não há pacotes na consola', 'No packages on the console'], noneOnConsoleMore: ['Aparecem aqui os ficheiros .pkg da memória e dos discos USB da consola.', 'The .pkg files in the memory and on the USB drives of the console appear here.'],
		reading: ['A ler os jogos', 'Reading the games'], nothingFound: ['Nada com «{n}»', 'Nothing with “{n}”'], nothingFoundMore: ['Procura por outra parte do nome.', 'Try another part of the name.'],
		ps4Here: ['Numa PS4, instalam-se na própria consola: Definições de depuração, Package Installer.', 'On a PS4 these are installed on the console itself: Debug Settings, Package Installer.'],
		askConverted: ['Este jogo já foi convertido', 'This game was converted before'], askConvertedMore: ['O que queres enviar?', 'What do you want to send?'],
		askReuse: ['Usar o pacote existente', 'Use the existing package'], askReuseMore: ['Só envia e instala.', 'Only sends and installs.'], askAgain: ['Converter de novo', 'Convert again'], askAgainMore: ['O PC repete tudo. Demora mais.', 'The PC starts over. Slower.'],
		sayConverting: ['A converter no PC', 'Converting on the PC'], sayFetching: ['A descarregar o emulador', 'Downloading the emulator'], converting: ['A converter', 'Converting'], stepConvert: ['Converter', 'Convert'], stepSend: ['Enviar', 'Send'], stepInstall: ['Instalar', 'Install'],
		toConvert: ['Conversão', 'Conversion'],
		// Said instead, when it is the TV that serves this page.
		sayLostTv: ['A TV deixou de responder', 'The TV stopped answering'], sayLostMoreTv: ['Abre a app OrbisLink na TV: esta página volta a ligar-se sozinha.', 'Open the OrbisLink app on the TV: this page connects again by itself.'],
		sayUploadTv: ['A enviar pela TV', 'Sending through the TV'], passing: ['Deixa abertas a app da TV e esta página até acabar.', 'Leave the TV app and this page open until it ends.'],
		sendFilesTv: ['Enviar um .pkg', 'Send a .pkg'], limitTv: ['Vai pela TV para a consola. A TV não guarda cópia.', 'It goes through the TV to the console. The TV keeps no copy.'],
 noAnswerTv: ['A TV não respondeu.', 'The TV did not answer.'], queuedTv: ['{n} na fila da TV', '{n} in the queue on the TV'],
		needsPc: ['As pastas do PC e a conversão de discos estão na página do PC, com ele ligado.', 'The folders on the PC and converting discs are in the page of the PC, while it is on.'],
		stopped: ['O envio parou e nada foi instalado. Quando a TV voltar, envia o ficheiro outra vez.', 'Sending stopped and nothing was installed. When the TV is back, send the file again.'],
		linkedPc: ['Ligado ao PC', 'Linked to the PC'], linkedTv: ['Ligado à TV', 'Linked to the TV'], unlinkedPc: ['PC sem resposta', 'PC not answering'], unlinkedTv: ['TV sem resposta', 'TV not answering'],
		noName: ['Consola sem nome', 'Unnamed console'], whichTitle: ['A que consola te queres ligar?', 'Which console do you want to connect to?'], whichLater: ['Podes mudar depois, tocando no nome dela.', 'You can change later: tap its name.'], linkedHere: ['Ligado agora', 'Connected now'], notNow: ['Agora não dá', 'Not possible now'], whichMore: ['Mudar de consola não mexe no que já está na fila.', 'Changing console leaves the queue as it is.'],
		answers: ['Responde', 'Answers'], isOff: ['Desligada', 'Off'], jobs: ['{n} na fila', '{n} in the queue'],
		captures: ['Capturas', 'Captures'], everything: ['Tudo', 'All'], photos: ['Imagens', 'Pictures'], videos: ['Vídeos', 'Videos'], reread: ['Ler a consola outra vez', 'Read the console again'],
		today: ['Hoje', 'Today'], yesterday: ['Ontem', 'Yesterday'], noGame: ['Outras', 'Others'], photo: ['Imagem', 'Picture'], video: ['Vídeo', 'Video'],
		ps5Captures: ['A PS5 cifra os originais. O que se consegue ver são as imagens pequenas que ela própria faz.', 'A PS5 encrypts the originals. What can be seen are the small pictures it makes itself.'],
		ps5Originals: ['Para teres os originais, copia-os na consola para uma pen USB, na Galeria multimédia.', 'To have the originals, copy them to a USB drive on the console, in Media Gallery.'],
		libraryOff: ['Liga a Biblioteca no PC', 'Turn on the Library on the PC'], libraryOffMore: ['No OrbisLink do PC, em Definições, Página para o telemóvel, liga Ver e instalar.', 'In OrbisLink on the PC, in Settings, Phone page, turn on See and install.'], noConsoleYet: ['Escolhe uma consola no PC.', 'Choose a console on the PC.'],
		capturesOff: ['Liga as Capturas no PC', 'Turn on Captures on the PC'], capturesOffMore: ['No OrbisLink do PC, em Definições, Telemóvel e TV, abre as Permissões de «{n}» e liga Capturas.', 'In OrbisLink on the PC, in Settings, Phone and TV, open the Permissions of “{n}” and turn on Captures.'],
		capturesOffTv: ['Liga as Capturas na TV', 'Turn on Captures on the TV'], capturesOffMoreTv: ['Na app da TV, em Definições, Página para o telemóvel, abre as Permissões de «{n}» e liga Capturas. Aparecem aqui logo a seguir.', 'In the TV app, in Settings, Phone page, open the Permissions of “{n}” and turn on Captures. They appear here right away.'],
		prev: ['Anterior', 'Previous'], next: ['Seguinte', 'Next'], placeOf: ['{n} de {of}', '{n} of {of}'], saveHere: ['Guardar no telemóvel', 'Save on the phone'], savesHere: ['Na consola fica como está.', 'On the console it stays as it is.'],
		playPause: ['Pausa', 'Pause'], playGo: ['Reproduzir', 'Play'], playBack: ['Recuar 10 segundos', 'Back 10 seconds'], playOn: ['Avançar 10 segundos', 'Forward 10 seconds'], playTime: ['Tempo do vídeo', 'Time in the video'], playStart: ['Voltar ao início', 'Back to the start'],
		noCaptures: ['Ainda não há capturas', 'No captures yet'], noCapturesMore: ['As imagens e os vídeos que gravares na consola aparecem aqui.', 'The pictures and videos you save on the console appear here.'], readingCaptures: ['A ler as capturas', 'Reading the captures'], capturesFailed: ['Não foi possível ler as capturas', 'The captures could not be read'], capturesFailedMore: ['Confirma que a consola está ligada, com o FTP a funcionar.', 'Check that the console is on, with FTP running.'], gamesFailed: ['Não foi possível ler os jogos', 'The games could not be read'],
		askSameOther: ['Outro aparelho já está a instalar este jogo', 'Another device is already installing this game'], letItEndOther: ['Deixar acabar', 'Let it finish'], codeShort: ['O código tem 6 a 8 algarismos.', 'The code has 6 to 8 digits.'],
		saved: ['A guardar. Procura-a nas transferências do telemóvel.', 'Saving. Look in the phone\'s downloads.'], cannotPlay: ['Não foi possível reproduzir este vídeo.', 'This video could not be played.'], refused: ['O PC não aceitou o pedido.', 'The PC did not accept that.'],
		noJump: ['O FTP desta consola não deixa saltar: o vídeo vê-se desde o início.', 'FTP on this console cannot jump: the video plays from the start.'],
		allConsoles: ['Todas as consolas', 'All consoles'], onlyOne: ['Só a {n}', 'Only {n}'], pauseHere: ['Pausar', 'Pause'], inSeveral: ['Em {n} consolas', 'On {n} consoles'], cancelAsk: ['Cancelar o envio?', 'Cancel this?'], cancelMore: ['O que já foi enviado não se aproveita.', 'What was already sent is lost.'], takeOutAsk: ['Tirar da fila?', 'Take it out of the queue?'], takeOutIt: ['Tirar da fila', 'Take it out'], cancelIt: ['Cancelar o envio', 'Cancel it'], cancelOne: ['Só na {n}', 'Only on {n}'], cancelBoth: ['Em todas as {n} consolas', 'On all {n} consoles'], goBack: ['Voltar', 'Back'], takeOut: ['Tirar da fila', 'Take out of the queue'], nth: ['{n} de {of}', '{n} of {of}'], partDone: ['Só uma parte', 'Only a part'], aFile: ['Ficheiro', 'File'],
		elsewhere: ['Noutro aparelho', 'On another device'], elsewhereMore: ['Só para ver. Pausa ou cancela onde começou.', 'View only. Pause or cancel it where it started.'],
		lastOnes: ['Últimos', 'Latest'], clearHistory: ['Limpar histórico', 'Clear history'],
		fromPc: ['Começou no PC', 'Started on the PC'], fromOtherPc: ['Começou noutro PC', 'Started on another PC'], fromTv: ['Começou na TV', 'Started on the TV'], fromPhonePc: ['Telemóvel, pelo PC', 'Phone, through the PC'], fromPhoneTv: ['Telemóvel, pela TV', 'Phone, through the TV'],
		silentPc: ['Sem notícias do PC', 'No news from the PC'], silentOtherPc: ['Sem notícias do outro PC', 'No news from the other PC'], silentTv: ['Sem notícias da TV', 'No news from the TV'], silentPhonePc: ['Sem notícias do PC', 'No news from the PC'], silentPhoneTv: ['Sem notícias da TV', 'No news from the TV'],
		doing_install: ['A instalar', 'Installing'], doing_send: ['A enviar', 'Sending'], doing_uninstall: ['A desinstalar', 'Uninstalling'], did_install: ['Instalado', 'Installed'], did_send: ['Enviado', 'Sent'], did_uninstall: ['Desinstalado', 'Uninstalled'], stoppedAt: ['Ficou em {n}%', 'It was at {n}%'],
		unsureOld: ['Um PC ou uma TV com uma versão antiga do OrbisLink pode estar a trabalhar sem aparecer aqui.', 'A PC or a TV with an older version of OrbisLink may be working and not appear here.'],
		unsureFtp: ['{n}: o FTP não responde, não se sabe o que outros aparelhos lá fazem.', '{n}: FTP does not answer, so what other devices do there is not known.'],
		askSameTv: ['A TV já está a instalar este jogo', 'The TV is already installing this game'], askSameMore: ['Na {n}. Se o instalares também daqui, um dos dois pode falhar.', 'On {n}. If you install it from here too, one of the two may fail.'],
		letItEnd: ['Deixar a TV acabar', 'Let the TV finish'], anyway: ['Instalar na mesma', 'Install anyway'],
		chooseConsoles: ['Instalar em várias consolas', 'Install on several consoles'], whereStays: ['Continuas ligado à {n}.', 'You stay connected to {n}.'], whereTitle: ['Instalar em que consolas?', 'Install on which consoles?'], installOnN: ['Instalar em {n} consolas', 'Install on {n} consoles'], packages: ['{n} pacotes', '{n} packages'], firmware: ['firmware {n}', 'firmware {n}'],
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
		['Não há espaço na consola.', 'Not enough space on the console.'],
		['Já está instalado nessa consola.', 'Already installed on that console.', 'already installed on that console'],
		['Já não está nas pastas escolhidas.', 'It is no longer in the chosen folders.', 'This is no longer shared.', 'The file is no longer in its folder.', 'The file has changed: look in the folders again.'],
		['Não é um pacote que se possa instalar.', 'It is not a package that can be installed.', 'not a package that can be installed'],
		['Já está na fila.', 'Already in the queue.', 'already in the queue'],
		['Essa consola tem uma versão mais recente.', 'That console has a newer version.', 'that console has a newer version'],
		['Só para PS5.', 'Only for PS5.', 'only for PS5'],
		['O jogo não está nessa consola.', 'The game is not on that console.', 'the game is not on that console'],
		['Esse ficheiro está no disco de uma só consola.', 'That file is on the disk of one console.', 'that file is on the disk of one console'],
		['Instala-se na app do PC.', 'Installed in the PC app.', 'installed in the PC app'],
		['Uma consola de cada vez.', 'One console at a time.', 'one console at a time'],
		['O PC está ligado a outra consola.', 'The PC is connected to another console.', 'the PC is connected to another console'],
		['O jogo não foi instalado.', 'The game was not installed.', 'Not sent: its game did not install.'],
		['Cancelado por ti.', 'Cancelled by you.', 'Cancelled by the user.'],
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
	$('search-open').setAttribute('aria-label', say('search'));
	for (const [id, key] of [['reread', 'reread'], ['several', 'chooseConsoles'], ['play-back', 'playBack'], ['play-on', 'playOn'], ['play-go', 'playPause'], ['play-track', 'playTime']]) $(id).setAttribute('aria-label', say(key));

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
		if (response.status === 401 && path !== '/api/session') sessionOver(); // start() sees to that one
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
	let had = null; // the entries there were when more was asked for: the first new one is brought into sight
	const order = (body) => act('/api/queue', body).then(refresh);

	// ---- Pairing ---------------------------------------------------------------
	function showLogin(message) {
		clearInterval(timer);
		timer = 0;
		csrf = '';
		for (const box of document.querySelectorAll('dialog[open]')) box.close(); // nothing of the page stays over the pairing, nor is still chosen after it
		shelf.picked.clear(); chosen.clear(); choosing = searching = false; shownJob = null; basket = [];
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
	// The PC does not know this phone (any more): said once, when it was paired before.
	function sessionOver() { if ($('login').hidden) showLogin(csrf && say('notPaired')); }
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
		showLibrary(); updateSendBox(); // the bar is of this session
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

	const tabs = [0, 1, 2, 3].map((i) => $('tab-' + i)), ORDER = [0, 3, 1, 2]; // 3, the captures, stands second
	// Drawn in lights, like the glass: # is a light.
	// Drawn in dots, as the glass is: nine across.
	const dotted = (rows) => { const lines = rows.split(' '), top = (9 - lines.length) / 2 + 0.5; return lines.flatMap((line, y) => [...line].map((dot, x) => dot === '#' ? `M${x + 0.5} ${y + top}h.001` : '')).join(''); };
	// A round button's sign is a small glass of its own: fine dots, the edge fading into them, light around it, and one sign gives
	// way to the next dot by dot, from the top. Gold waits, green goes on, red ends, blue tries again. It stands still in between.
	const DEEDS = {
		pause: [[245, 184, 61], (g) => { g.lineWidth = 0.24; g.moveTo(0.27, 0.16); g.lineTo(0.27, 0.84); g.moveTo(0.73, 0.16); g.lineTo(0.73, 0.84); }],
		resume: [[74, 219, 160], (g) => { g.lineWidth = 0.14; g.moveTo(0.24, 0.13); g.lineTo(0.88, 0.5); g.lineTo(0.24, 0.87); g.closePath(); g.fill(); }],
		cancel: [[255, 96, 114], (g) => { g.lineWidth = 0.21; g.moveTo(0.16, 0.16); g.lineTo(0.84, 0.84); g.moveTo(0.84, 0.16); g.lineTo(0.16, 0.84); }],
		retry: [[90, 215, 255], (g) => { g.lineWidth = 0.13; g.arc(0.47, 0.55, 0.36, 0.35, 5.0); g.stroke(); g.beginPath(); g.lineWidth = 0.05; g.moveTo(0.53, -0.02); g.lineTo(0.94, 0.27); g.lineTo(0.5, 0.45); g.closePath(); g.fill(); }],
	};
	const PITCH = 2.75, shapes = new Map(), chance = (x, y) => { const v = Math.sin(x * 127.1 + y * 311.7) * 43758.5453; return v - Math.floor(v); };
	// How much of each dot the sign covers, 0 to 1.
	function shapeOf(deed, cells, size) {
		const key = deed + cells; if (shapes.has(key)) return shapes.get(key);
		const fine = 8, big = document.createElement('canvas'), small = document.createElement('canvas'), g = big.getContext('2d'), s = small.getContext('2d', { willReadFrequently: true });
		big.width = big.height = cells * fine; small.width = small.height = cells; const wide = size * (size < 40 ? 0.5 : 0.46) / PITCH * fine, off = (cells * fine - wide) / 2;
		g.translate(off, off); g.scale(wide, wide); g.lineCap = g.lineJoin = 'round'; g.beginPath(); DEEDS[deed][1](g); g.stroke();
		s.imageSmoothingQuality = 'high'; s.drawImage(big, 0, 0, cells, cells); const data = s.getImageData(0, 0, cells, cells).data, out = new Float32Array(cells * cells); for (let i = 0; i < out.length; ++i) out[i] = data[i * 4 + 3] / 255;
		shapes.set(key, out); return out;
	}
	function makeSign(size) {
		const canvas = el('canvas'), g = canvas.getContext('2d'), dpr = Math.min(3, devicePixelRatio || 1), cells = Math.floor(size / PITCH) | 1, off = (size - cells * PITCH) / 2, glow = document.createElement('canvas'), h = glow.getContext('2d');
		canvas.setAttribute('aria-hidden', 'true'); canvas.width = canvas.height = Math.round(size * dpr); canvas.style.width = canvas.style.height = size + 'px'; glow.width = glow.height = cells;
		let was = new Float32Array(cells * cells), old = [138, 134, 192], frame = 0;
		canvas.show = (deed, again, still = calm.matches) => {
			if (canvas.deed === deed && !again) return; const to = shapeOf(deed, cells, size), hue = DEEDS[deed][0], from = again ? to.map((v) => v * 0.12) : was, begun = performance.now(), tint = again ? hue : old; canvas.deed = deed;
			cancelAnimationFrame(frame);
			const draw = () => {
				const t = still ? 2 : (performance.now() - begun) / 460, light = h.createImageData(cells, cells), now = new Float32Array(cells * cells);
				g.setTransform(dpr, 0, 0, dpr, 0, 0); g.clearRect(0, 0, size, size); g.fillStyle = 'rgba(150, 146, 214, .15)'; g.beginPath();
				for (let y = 0; y < cells; ++y) for (let x = 0; x < cells; ++x) if (Math.hypot(x + 0.5 - cells / 2, y + 0.5 - cells / 2) < cells / 2 - 1.6) { const X = off + (x + 0.5) * PITCH, Y = off + (y + 0.5) * PITCH; g.moveTo(X + 0.62, Y); g.arc(X, Y, 0.62, 0, 7); }
				g.fill();
				const dots = [];
				for (let y = 0, i = 0; y < cells; ++y) for (let x = 0; x < cells; ++x, ++i) {
					const k = Math.max(0, Math.min(1, (t - y / cells * 0.55 - chance(x, y) * 0.32) / 0.13)), v = from[i] + (to[i] - from[i]) * k, hot = k > 0 && k < 1 ? 0.6 * Math.max(from[i], to[i]) : 0; now[i] = v;
					if (v + hot < 0.04) continue; const c = k < 0.5 ? tint : hue, white = 0.5 * v * v + hot * 0.5, rgb = c.map((one) => Math.round(one + (255 - one) * Math.min(0.85, white)));
					dots.push([x, y, v, rgb, hot]); light.data.set([...c, Math.min(255, 255 * (v * 0.85 + hot * 0.4))], i * 4);
				}
				h.putImageData(light, 0, 0); g.globalCompositeOperation = 'lighter'; g.imageSmoothingEnabled = true; g.imageSmoothingQuality = 'high';
				for (const [spread, alpha] of [[0, 0.34], [1.2, 0.16], [2.6, 0.1]]) { g.globalAlpha = alpha; for (const [dx, dy] of spread ? [[1, 0], [-1, 0], [0, 1], [0, -1]] : [[0, 0]]) g.drawImage(glow, off + dx * spread, off + dy * spread, cells * PITCH, cells * PITCH); }
				g.globalAlpha = 1; g.globalCompositeOperation = 'source-over';
				for (const [x, y, v, rgb, hot] of dots) { g.fillStyle = `rgba(${rgb}, ${Math.min(1, 0.22 + 0.78 * v + hot)})`; g.beginPath(); g.arc(off + (x + 0.5) * PITCH, off + (y + 0.5) * PITCH, PITCH * (0.24 + 0.15 * v), 0, 7); g.fill(); }
				was = now; if (t < 1.05) frame = requestAnimationFrame(draw); else old = hue;
			};
			draw();
		};
		return canvas;
	}
	const ICONS = [
		'####.#### ####.#### ####.#### ####.#### ......... ####.#### ####.#### ####.#### ####.####',
		'##.###### ##.###### ......... ##.###### ##.###### ......... ##.###### ##.######',
		'....#.... ....#.... ....#.... ..#.#.#.. ...###... #...#...# #.......# #########',
		'..#####.. ######### #.......# #..###..# #..#.#..# #..###..# #.......# #########'];
	tabs.forEach((button, i) => {
		button.querySelector('path').setAttribute('d', dotted(ICONS[i]));
	});
	let tab = -1;
	const places = [0, 0, 0, 0]; // where each list was left
	function openTab(n, focus) {
		if (n !== tab && choosing) choosing = false;
		if (n === tab) { scrollTo({ top: 0, behavior: calm.matches ? 'auto' : 'smooth' }); return; }
		const from = tab; if (from >= 0) places[from] = scrollY; tab = n;
		tabs.forEach((button, i) => { button.setAttribute('aria-selected', i === n); button.tabIndex = i === n ? 0 : -1; $('panel-' + i).hidden = i !== n; });
		showLibrary(); showCaptures(); updateSendBox(); drawHead();
		scrollTo(0, places[n]);
		if (from >= 0) for (const node of [$('panel-' + n), $('list-title')]) move(node, { x: ORDER.indexOf(n) > ORDER.indexOf(from) ? 32 : -32, fade: 0 }, 480);
		if (focus) tabs[n].focus();
		stuck(); if (lastState) { readShelf(); readCaptures(); }
	}
	tabs.forEach((button, i) => {
		button.addEventListener('click', () => openTab(i));
		button.addEventListener('keydown', (event) => { const by = { ArrowRight: 1, ArrowLeft: -1 }[event.key], all = ORDER.filter((one) => !tabs[one].hidden); if (by) { event.preventDefault(); openTab(all[(all.indexOf(i) + by + all.length) % all.length], true); } });
	});

	// The line over the list. Its name says which part is shown; where there are others, a tap on it offers them.
	const parts = () => [
		byTv() ? [] : ['pc', 'console'].filter((value) => value in (((lastState || {}).library || {}).rev || {})).map((value) => ({ value, name: say(value === 'pc' ? 'onThisPc' : 'onConsole'), on: shelf.place === value })),
		apart() ? ['all', 'one'].map((value) => ({ value, name: say(value === 'all' ? 'allConsoles' : 'onlyOne', { n: unitName() }), on: scope === value })) : [],
		[],
		allowed() && unit().type !== 'ps5' ? [['all', 'everything'], ['photo', 'photos'], ['video', 'videos']].map(([value, key]) => ({ value, name: say(key), n: value === 'all' ? album.items.length : album.items.filter((one) => one.kind === value).length, on: album.kind === value })) : [],
	][tab];
	function drawHead() {
		if (tab < 0) return;
		const finding = tab === 0 && searching, sends = tab === 2 || tab === 1 && byTv() && misses < 2;
		const name = [shelf.place === 'pc' ? 'onThisPc' : 'onConsole', !apart() ? 'queue' : scope === 'all' ? 'allConsoles' : 'onlyOne', 'received', unit().type === 'ps5' ? 'photos' : { all: 'allCaptures', photo: 'photos', video: 'videos' }[album.kind]][tab];
		for (const node of [$('list-plain'), $('list-name').firstElementChild]) put(node, say(name, { n: unitName() }));
		$('list-name').hidden = parts().length < 2; $('list-plain').hidden = !$('list-name').hidden;
		$('list-title').hidden = finding; $('search').hidden = $('search-close').hidden = !finding;
		$('choose').hidden = tab !== 0 || finding || !shelf.games.some((game) => game.lacks.length); put($('choose'), say(choosing ? 'cancel' : 'pick'));
		$('search-open').hidden = tab !== 0 || finding || !shelf.items.length;
		$('reread').hidden = tab !== 3 || !allowed();
		$('files-label').hidden = !sends || !$('send-box').hidden; $('pickers').hidden = !sends;
	}
	$('list-name').addEventListener('click', () => choose(say('whatToSee'), '', parts().map((one) => {
		const row = el('label', 'choice'), words = el('span', 'named'), box = row.box = el('input', 'tick');
		words.append(el('b', 'title', one.name), ...spans([one.n], 'soft')); box.type = 'radio'; box.name = 'part'; box.value = one.value; box.checked = one.on; row.append(words, box); return row;
	}), (value) => {
		if (tab === 0) setPlace(value); else if (tab === 1) { scope = value; render(lastState); } else { album.kind = value; showCaptures(); drawHead(); }
	}));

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

	// The one job whose number is on the glass: no row repeats it. This console comes first, with what moves before what is paused: the button beside it is then of the same queue before and after a tap.
	const here = (task) => !task.console || task.console === unit().id;
	const leading = (queue) => { for (const all of [queue.filter(here), queue]) for (const is of [(t) => t.active && !t.paused, (t) => t.active, (t) => t.percent > 0]) { const one = all.find(is); if (one) return one; } };
	// There is one pause, of the queue of one console. A job says itself whether it stopped: some go on to their end.
	const halted = (id) => !!(lastState.app.queuePaused || (whereIs(id) || {}).paused);
	const onGlass = (task) => !upload && task === leading(lastState.app.queue);
	// What is happening now: said in the heading, drawn in the lights. The same facts for both.
	function now() {
		if ($('app').hidden || !lastState && !misses) return;
		const app = (lastState && lastState.app) || {}, queue = app.queue || [], active = leading(queue);
		const lamps = ['remotePlay', 'ftp', 'installer'].map((key) => ((app.services || {})[key] || {}).state || 'unknown');
		const lost = misses > 1, none = !(app.console || {}).name && !(app.console || {}).address;
		const target = (active || queue.find(here) || queue[0] || { console: unit().id }).console, stops = !!lastState && halted(target), silent = !lamps.includes('available') && !lamps.includes('checking');
		const theirs = (((lastState || {}).others || {}).jobs || []).find((job) => job.state === 'running' && job.console === unit().id);
		let key, view, more = '';
		if ($('app').classList.contains('unchosen') && !lost) { key = 'whichTitle'; view = { kind: 'none' }; } // nothing is told of a console before one is chosen
		else if (upload && !(lost && still() >= STILL)) { key = upload.percent < 100 || crowd ? 'sayUpload' : 'saySaving'; view = { kind: 'upload', percent: upload.percent, id: upload }; more = soon ? say('andMore', { name: upload.name, n: soon }) : upload.name; }
		else if (flash === 'refused') { key = 'sayRefused'; view = { kind: 'refused' }; }
		else if (flash === 'arrived') { key = 'arrived'; view = { kind: 'done' }; }
		else if (lost) { key = 'sayLost'; more = say('sayLostMore'); view = { kind: 'lost' }; }
		else if (active ? active.paused : stops && (queue.length || !theirs)) { key = 'sayPaused'; view = active ? { kind: 'paused', percent: active.percent, id: active.id } : { kind: 'waiting' }; }
		else if (active) {
			const pace = speedOf(active.speedText); bestSpeed = Math.max(bestSpeed, pace);
			if (active.fromPhone && active.state === 'sending') more = say('passing');
			key = active.fromPhone && active.state === 'sending' ? 'sayUpload' : { installing: 'sayInstalling', validating: 'sayValidating', converting: 'sayConverting', fetching: 'sayFetching' }[active.state] || 'saySending';
			view = { kind: ['installing', 'converting'].includes(active.state) ? active.state : active.state === 'fetching' || active.fromPhone ? 'upload' : 'sending', percent: active.percent, id: active.id, speed: pace ? pace / bestSpeed : 0.1 };
		}
		else if (flash === 'done') { key = 'sayDone'; view = { kind: 'done' }; }
		else if (app.waitingForInstaller) { key = 'sayInstaller'; view = { kind: 'waiting' }; }
		else if (queue.length && !(silent && target === unit().id)) { key = 'sayPending'; view = { kind: 'waiting' }; }
		else if (none) { key = 'sayNone'; view = { kind: 'none' }; }
		else if (lamps.includes('checking')) { key = 'sayChecking'; view = { kind: 'search' }; }
		else if (theirs) { key = 'sayTheirs'; more = theirWord(theirs) + ' ' + theirs.title; view = { kind: 'installing', percent: theirs.percent, id: theirs.id, theirs }; }
		else if (silent) { key = 'sayOff'; more = say('sayOffMore'); view = { kind: 'off' }; }
		else { const partly = lamps.includes('unavailable'); key = partly ? 'sayPartly' : 'sayReady'; view = { kind: partly ? 'partly' : 'ready' }; }
		// The lamps say which one is missing. All alike, the sentence under the glass says it.
		$('services').hidden = lost || new Set(lamps.filter((one) => one !== 'not-applicable')).size < 2;
		field.show({ ...view, lamps: lost ? ['unknown', 'unknown', 'unknown'] : lamps });

		if (!more && ['sayPartly', 'sayOff'].includes(key)) more = [...new Set(['remotePlay', 'ftp', 'installer'].map((k) => (app.services || {})[k]).filter((s) => s && s.state === 'unavailable' && s.hint).map((s) => own(s.hint)))].join(' ');
		const installer = (app.services || {}).installer || {}, reason = app.waitingForInstaller && installer.state !== 'available' && installer.hint || (stops && active && !active.paused ? say(nextPause(active)) : app.pauseReason), why = reason && (stops || app.waitingForInstaller) && !upload && !lost;
		if (!more && !upload && !lost && (view.id && active && view.id === active.id || ['sayPaused', 'sayPending'].includes(key))) more = [apart() ? unitName(whereIs(target)) : '', active && !why ? left(active) : ''].filter(Boolean).join(', ');
		if ($('status').textContent !== say(key)) {
			$('status').textContent = say(key);
			if ($('status').said) move($('status'), { y: 14, fade: 0 }, 480);
			$('status').said = true;
			// Spoken once for each change, never for the figures.
			$('live').textContent = say(key) + (upload && view.id === upload ? ': ' + upload.name : view.id && active && view.id === active.id && !lost ? ': ' + active.title : '');
		}
		put($('status-more'), more); $('status-more').hidden = !more;
		// While it waits, how to turn the installer on says more than the queue's own reason, and often the same.
		put($('pause-reason'), own(reason)); $('pause-reason').hidden = !why;
		put($('percent'), view.percent === undefined ? '' : Math.round(view.percent) + '%');
		const deed = stops ? 'resume' : 'pause', does = say(deed) + (apart() ? ': ' + unitName(whereIs(target)) : ''); $('pause').of = target;
		$('pause').setAttribute('aria-label', does); $('pause').title = does;
		if ($('pause').deed !== deed) { $('pause').deed = deed; $('pause').className = 'deed ' + deed; if (!$('pause').sign) $('pause').replaceChildren($('pause').sign = makeSign(52)); $('pause').sign.show(deed); }
		$('app').classList.toggle('lost', lost);
		if (lost && !linkedAs) { linkedAs = 'un'; } else if (!lost) linkedAs = '';
		for (const node of document.querySelectorAll('.linked')) put(node, say(linkedAs + 'linked' + (byTv() ? 'Tv' : 'Pc')));
		$('pause').hidden = lost && byTv() || !stops && !queue.length; // nothing to press
		// Over the list the glass is out of sight: there its number is said small.
		const small = view.percent !== undefined && (upload || view.theirs || active && here(active)); // the console is named beside it: another's number is not for there
		put($('mini-now'), small ? Math.round(view.percent) + '%' : $('linked').textContent); $('mini-now').classList.toggle('linked', !small);
		$('uploads-busy').hidden = !upload; drawHead();
		if (lost) for (const li of $('services').children) { li.className = 'unknown'; put(li.lastElementChild, say('unknown')); }
	}

	$('pause').addEventListener('click', () => order({ action: $('pause').deed, console: $('pause').of }));

	// ---- The queue: a game is one entry here too -------------------------------------
	const ENDED = ['completed', 'error', 'cancelled'], ended = (task) => ENDED.includes(task.state);
	const CHEVRON = '<svg class="chev" viewBox="0 0 24 24" aria-hidden="true"><path d="m9.5 6 6 6-6 6"/></svg>';
	// The seconds only when they are all there is.
	const left = (task) => {
		const s = Math.round(task.etaSeconds || 0), min = Math.round(s / 60), text = s < 60 ? s + ' s' : min < 60 ? min + ' min' : Math.floor(min / 60) + ' h' + (min % 60 ? ' ' + min % 60 + ' min' : '');
		return s > 0 ? say(/^1 \S+$/.test(text) ? 'leftOne' : 'left', { n: text }) : '';
	};
	const nextPause = (task) => ['fetching', 'converting'].includes(task.state) ? 'pauseConvert' : 'pauseNext';
	const whereIs = (id) => units().find((u) => u.id === id);
	const nameOf = (task) => task.game || task.title || task.id;
	// Which of the game's packages it is. The PC says it; a name alone does not tell a game from its update.
	const partOf = (task) => task.kind === 'game' ? say('game') : task.kind === 'update' ? say('update') + (task.version ? ' ' + plainly(task.version) : '') : task.kind === 'addon' ? 'DLC ' + (task.title.startsWith(task.game) ? task.title.slice(task.game.length).replace(/^[\s:–—-]+/, '') : task.title) : /^ps[12]$/.test(task.kind) ? say(task.kind) : task.titleId ? say('game') : say('aFile');
	const gist = (parts) => { const dlc = parts.filter((t) => t.kind === 'addon'), all = [...parts.filter((t) => t.kind !== 'addon').map(partOf), ...(dlc.length > 1 ? [dlc.length + ' DLC'] : dlc.map(partOf))]; return all.length > 1 ? all.slice(0, -1).join(', ') + ' ' + say('and') + ' ' + all[all.length - 1] : all[0] || ''; };
	// Together: what goes to one console of one game. What ended of it stays with it until the rest does.
	function entries(queue, history) {
		const open = new Map(), past = new Map();
		const put = (all, key, task) => { if (!all.has(key)) all.set(key, { id: key, console: task.console, parts: [] }); all.get(key).parts.push(task); };
		for (const task of queue) put(open, 'q' + [task.console, task.titleId || task.id].join('/'), task);
		const orders = new Map(); for (const [key, one] of open) for (const task of one.parts) if (task.order) orders.set([task.order, task.console].join('/'), key);
		for (const task of history) { const key = orders.get([task.order, task.console].join('/')); const one = open.get(key); if (one && task.titleId === one.parts[0].titleId) { if (!one.parts.some((t) => !ended(t) && partOf(t) === partOf(task))) one.parts.push(task); } else put(past, 'h' + [task.order || task.id, task.console, task.titleId || task.id].join('/'), task); }
		for (const one of [...open.values(), ...past.values()]) one.parts.sort((a, b) => (RANK[a.kind] || 0) - (RANK[b.kind] || 0));
		return [[...open.values()], [...past.values()]];
	}
	function makeRow(id, open) {
		const li = el('li'), row = el('button', 'row'), words = el('span'), p = li.parts = { row, cover: el('span', 'cover'), title: el('span', 'title'), facts: el('span', 'task-meta') };
		row.type = 'button'; row.dataset.key = id; row.setAttribute('aria-haspopup', 'dialog'); words.append(p.title, p.facts); row.append(p.cover, words); row.insertAdjacentHTML('beforeend', CHEVRON); li.append(row);
		row.addEventListener('click', () => open(li)); return li;
	}
	// What a row says is put in again only when it changed: a finger may be on it.
	function sayFacts(node, list) { const text = list.filter(Boolean); if (node.said !== text.join('|')) { node.said = text.join('|'); node.replaceChildren(...spans(text)); } node.hidden = !text.length; }
	function dress(node, task) {
		const art = task.cover ? coverOf(task.cover) : '', key = art || task.kind || (task.titleId ? 'game' : 'file'); if (node.wears === key) return; node.wears = key; node.replaceChildren();
		node.classList.toggle('disc', !art && /^ps[12]$/.test(task.kind)); node.classList.toggle('file', !art && !task.titleId);
		if (art) { const img = el('img'); img.alt = ''; img.src = art; node.append(img); }
	}
	// How the whole of it stands, in one word.
	function standing(parts) {
		const now = parts.find((t) => t.active) || parts.find((t) => !ended(t)), paused = !!now && !!now.paused;
		if (now) return { now, paused, moving: now.active && !paused, stopped: now.fromPhone && misses > 1, key: now.fromPhone && misses > 1 ? 'error' : paused ? 'inPause' : now.state };
		const failed = parts.some((t) => t.state === 'error'), done = parts.filter((t) => t.state === 'completed').length;
		return { key: failed ? 'error' : done === parts.length ? 'completed' : done ? 'partDone' : 'cancelled' };
	}
	const partWord = (task) => say(task.paused && !ended(task) ? 'inPause' : task.state) + (task.active ? ' ' + Math.round(task.percent) + '%' : '');
	const makeEntry = (one) => makeRow(one.id, (li) => openJob(li.entry));
	function updateEntry(li, one) {
		li.entry = one; const { parts } = one, p = li.parts, { now, paused, moving, stopped, key } = standing(parts), where = whereIs(one.console), glass = now && onGlass(now), whole = parts.some((t) => t.kind !== 'update' && t.kind !== 'addon'), still = parts.filter((t) => !['error', 'cancelled'].includes(t.state));
		li.className = `task state-${key === 'inPause' ? now.state : key}${moving ? ' moving' : ''}${paused ? ' is-paused' : ''}`;
		put(p.title, nameOf(parts[0])); dress(p.cover, parts.find((t) => t.cover) || parts[0]);
		sayFacts(p.facts, [where && apart() && scope === 'all' ? unitName(where) : '', moving && !glass && !stopped ? say(key) + ' ' + Math.round(now.percent) + '%' : say(key), !whole ? gist(parts) : now && now.active && still.length > 1 ? say('nth', { n: still.indexOf(now) + 1, of: still.length }) : !where || !apart() ? gist(parts) : '']); // without the game it always says what it is
		p.facts.firstElementChild && p.facts.classList.toggle('bad', key === 'error');
	}

	// Its sheet, as the one the game has in the library: what goes, part by part, and the round buttons.
	let shownJob = null, sure = false;
	function openJob(one) { shownJob = one; sure = false; $('job').key = ''; drawJob(); pop($('job')); $('job-close').focus({ preventScroll: true }); }
	const setOf = (one) => { const set = (one.parts.find((t) => t.set && !ended(t)) || {}).set; return set ? lastState.app.queue.filter((t) => t.set === set) : []; };
	function deedButton(deed, word, does, small, before) {
		const button = el('button', 'deed ' + deed + (small ? ' small' : '')); button.type = 'button'; const mark = makeSign(small ? 34 : 62); button.append(mark); if (before) mark.show(before, false, true); mark.show(deed);
		button.addEventListener('pointerdown', () => mark.show(deed, true));
		if (small) button.setAttribute('aria-label', word); else button.append(el('span', '', word));
		button.addEventListener('click', () => { if (performance.now() - ordered < 700) return; ordered = performance.now(); does(); }); return button;
	}
	let ordered = 0; // when something goes, the next slides under the finger: a second tap at once is not for it
	function drawJob() {
		const one = shownJob; if (!one) return;
		if (one.job) { drawTheirs(one.job); return; }
		const { parts } = one, { now, paused, stopped, key } = standing(parts), where = whereIs(one.console), many = [...new Set(setOf(one).map((t) => t.console))], held = halted(one.console), waiting = parts.filter((t) => !ended(t));
		if (!waiting.length || sure && sure.id && !waiting.some((t) => t.id === sure.id)) sure = false; // it ended while it was asked
		const sent = waiting.some((t) => t.percent > 0 && !['fetching', 'converting'].includes(t.state));
		put($('job-name'), nameOf(parts[0])); dress($('job-cover'), parts.find((t) => t.cover) || parts[0]);
		sayFacts($('job-facts'), [where ? unitName(where) : '', say(key)]);
		const message = stopped ? say('stopped') : own((parts.find((t) => t.message) || {}).message) || (held && now && now.active && !paused ? say(nextPause(now)) : ''); put($('job-say'), message); $('job-say').hidden = !message || sure;
		sayFacts($('job-pace'), now && now.active && !stopped ? [number(figure(now.speedText)), left(now)] : []); if (sure) $('job-pace').hidden = true;
		const shape = JSON.stringify([sure && (sure.id || 1), key, many.length, held, sent, parts.map((t) => [t.id, t.state, t.paused])]);
		for (const task of parts) { const row = $('job').lines && $('job').lines.get(task.id); if (row) put(row.word, partWord(task)); }
		if ($('job').key === shape) return; const drawn = $('job').key && !sure && $('job-deeds').className === 'deeds'; $('job').key = shape; $('job').lines = new Map(); // only a sign that changes is written again
		const bad = parts.filter((t) => ['error', 'cancelled'].includes(t.state) && t.again !== false); // what got there since, by another way, is not tried again
		$('job-parts').replaceChildren(...parts.map((task) => {
			const row = el('div', 'part state-' + (partWord(task).startsWith(say('inPause')) ? 'paused' : task.state)), words = el('span'); row.word = el('span', 'task-meta', partWord(task)); words.append(el('span', 'title', partOf(task)), row.word);
			row.append(words, el('span', 'soft', bytes(task.bytes || 0))); $('job').lines.set(task.id, row);
			// Only what the game does not need can be taken out by itself.
			if (waiting.length > 1 && !ended(task) && !task.active && ['update', 'addon'].includes(task.kind)) row.append(deedButton('cancel', say('takeOut') + ': ' + partOf(task), () => { sure = task; drawJob(); }, true, drawn && 'cancel'));
			return row;
		}));
		$('job-parts').hidden = !!sure; const box = $('job-deeds'), ids = waiting.map((t) => t.id);
		if (sure) { // asked before what was sent is thrown away
			const part = sure.id && sure, choice = (cls, word, body) => { const button = el('button', 'button ' + cls, word); button.type = 'button'; button.addEventListener('click', () => { if (part) { sure = false; drawJob(); } else $('job').close(); order(body); }); return button; }, back = el('button', 'button', say('goBack'));
			back.type = 'button'; back.addEventListener('click', () => { sure = false; drawJob(); });
			box.className = 'sure'; box.replaceChildren(el('h3', '', say(part ? 'takeOutAsk' : 'cancelAsk')), ...(part ? [el('p', 'soft', partOf(part))] : sent ? [el('p', 'soft', say('cancelMore'))] : []), ...(part ? [choice('end', say('takeOutIt'), { action: 'cancel', ids: [part.id] })] : many.length > 1 ? [choice('end', say('cancelOne', { n: unitName(where) }), { action: 'cancel', ids }), choice('end', say('cancelBoth', { n: many.length }), { action: 'cancel', set: parts.find((t) => t.set).set })] : [choice('end', say('cancelIt'), { action: 'cancel', ids })]), back);
			$('job-close').hidden = true; return;
		}
		$('job-close').hidden = false; box.className = 'deeds';
		box.replaceChildren(...(stopped ? [] : [
			waiting.length && (held || now.active) && deedButton(held ? 'resume' : 'pause', say(held ? 'resume' : 'pause'), () => order({ action: held ? 'resume' : 'pause', console: one.console }), false, drawn && ($('job').sign || '')),
			waiting.length && deedButton('cancel', say('cancel'), () => { sure = true; drawJob(); }, false, drawn && 'cancel'),
			!waiting.length && bad.length && deedButton('retry', say('retry'), () => { $('job').close(); order({ action: 'retry', console: one.console || unit().id, ids: bad.map((t) => t.id) }); })].filter(Boolean)));
		box.hidden = !box.children.length; $('job').sign = held ? 'resume' : 'pause';
	}
	// The queue moved under an open sheet: the same game is found again, or the sheet goes.
	function followJob(open, past) {
		if (!$('job').open || !shownJob) return;
		if (!shownJob.job) { const ids = new Set(shownJob.parts.map((t) => t.id)), all = [...open, ...past].filter((one) => one.parts.some((t) => ids.has(t.id))), now = all.find((one) => one.parts.some((t) => ids.has(t.id) && !['update', 'addon'].includes(t.kind))) || all[0]; if (!now) { $('job').close(); return; } shownJob = now; }
		drawJob();
	}
	function makeUpload(item) {
		const li = el('li'), label = el('label', 'pick'), box = el('input'), words = el('span'), meta = el('span', 'task-meta');
		box.type = 'checkbox';
		box.addEventListener('change', () => { if (box.checked) chosen.add(item.id); else chosen.delete(item.id); updateSendBox(); if (box.checked) li.scrollIntoView({ block: 'nearest', behavior: calm.matches ? 'auto' : 'smooth' }); });
		words.append(el('span', 'title', item.name), meta);
		label.append(box, words);
		li.append(label);
		li.box = box; li.meta = meta;
		return li;
	}
	// A folder is in the list from its first file and grows with the others.
	function updateUpload(li, item) {
		li.box.checked = chosen.has(item.id);
		const facts = [...(item.folder ? [item.files === 1 ? say('oneFile') : say('files', { n: item.files })] : []), bytes(item.bytes), item.hasPkg && held(item) ? say(held(item)) : ''].filter(Boolean);
		if (li.meta.textContent !== facts.join('')) li.meta.replaceChildren(...facts.map((fact) => el('span', '', fact)));
	}

	function render(state) {
		const app = state.app || {}, unit = app.console || {}, services = app.services || {}, uploads = state.uploads || [], queue = app.queue || [], history = app.history || [];
		put($('console-name'), unit.name || say(unit.address ? 'noName' : 'noConsole'));
		const facts = [unitType(unit), unit.address].filter(Boolean);
		if ($('console-address').dataset.of !== facts.join()) { $('console-address').dataset.of = facts.join(); $('console-address').replaceChildren(...facts.map((fact) => el('span', '', fact))); }
		put($('mini').querySelector('b'), unitName(unit) || say('noConsole'));
		if (state.server && $('app').dataset.by !== state.server.kind) { $('app').dataset.by = state.server.kind; translate(); }
		document.body.classList.toggle('looking', !mayInstall()); // may only look: no button that would be refused
		$('tab-3').hidden = !state.captures; // a PC that does not read them has no tab for them
		$('tab-2').hidden = byTv(); if (byTv() && shelf.place === 'pc') shelf.place = 'console';
		$('folder-label').hidden = byTv() || $('folder-label').hidden;
		for (const key of ['remotePlay', 'ftp', 'installer']) {
			const node = $('svc-' + key), service = services[key] || {};
			node.className = service.state || 'unknown';
			node.title = own(service.hint);
			put(node.lastElementChild, say(service.state in WORDS ? service.state : 'unknown'));
		}
		// Several consoles and none chosen: that comes first, and nobody chooses for the person.
		const join = units().length > 1 && !unit.id; $('join').hidden = !join; $('app').classList.toggle('unchosen', join);
		if (join) { drawJoin(); now(); return; }
		if (tab < 0) openTab(queue.length ? 1 : 0);
		for (const button of document.querySelectorAll('.which')) { button.disabled = units().length < 2 || !unit.id; button.lastElementChild.style.display = button.disabled ? 'none' : ''; }
		readShelf();
		const [open, past] = entries(queue, history), mine = (one) => scope === 'all' || !one.console || one.console === unit.id, going = open.filter(mine), gone = past.filter(mine);
		fillList($('queue'), null, going, makeEntry, updateEntry);
		if (had && tab === 1 && open.some((one) => !had.has(one.id))) { const at = going.findIndex((one) => !had.has(one.id)); had = null; const row = $('queue').children[at]; if (row) row.scrollIntoView({ block: 'nearest', behavior: calm.matches ? 'auto' : 'smooth' }); }
		drawOthers(state.others); readCaptures(); showCaptures();
		fillList($('history'), null, gone, makeEntry, updateEntry); followJob(open, past);
		$('history-title').hidden = !gone.length;
		$('queue-empty').hidden = going.length > 0 || gone.length > 0 || $('others-now').children.length > 0;

		put($('limit'), say('limit', { n: bytes(state.maxUploadBytes || 0) }));
		if (!ftpDirTouched && app.uploadDirectory) $('ftp-dir').value = app.uploadDirectory;
		for (const id of [...chosen]) if (!uploads.some((u) => u.id === id)) chosen.delete(id);
		fillList($('uploads'), $('uploads-empty'), uploads, makeUpload, updateUpload);
		$('uploads-say').hidden = !uploads.length; $('uploads-empty').hidden = uploads.length > 0 || $('transfers').children.length > 0;
		const waits = open.length ? String(open.length) : '', count = $('queue-count');
		if (count.textContent !== waits) { const first = count.seen === undefined; put(count, waits); count.seen = true; if (waits && !first) move(count, { scale: 1.7 }, 600); }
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
	const shelf = { place: 'pc', items: [], games: [], shown: [], drawn: new Map(), worn: new Map(), read: '', reading: false, picked: new Map() };
	let searching = false;
	const plain = (text) => text.normalize('NFD').replace(/[\u0300-\u036f]/g, '').toLowerCase();
	const RANK = { game: 0, ps1: 0, ps2: 0, update: 1, addon: 2 };
	// What this PC lets a phone do; one that does not say it lets it.
	const mayInstall = () => { const { can } = lastState || {}; return !can || can.includes('library'); };
	const unit = () => ((lastState || {}).app || {}).console || {};
	const unitName = (one = unit()) => { if (!one || !one.name && !one.address) return ''; const twin = units().filter((u) => u.name === one.name).length > 1; return (one.name || say('noName')) + (twin ? ' ' + one.address.slice(one.address.lastIndexOf('.')) : ''); }; // two of the same name: the end of the address too

	async function readShelf(again) {
		const { rev = {}, folders = 0, reading } = (lastState || {}).library || {}, place = shelf.place, key = unit().id + '/' + place + '/' + rev[place] + '/' + folders + '/' + !!reading;
		if (tab !== 0 || !mayInstall() || shelf.reading || !again && shelf.read === key) return;
		shelf.reading = true;
		const { status, data } = await api('/api/library?place=' + place).catch(() => ({ status: 0, data: {} }));
		shelf.reading = false;
		if (place !== shelf.place) { readShelf(); return; }
		shelf.failed = status !== 200;
		if (status !== 200) { showLibrary(); return; } // the next state asks again
		shelf.read = key;
		shelf.items = data.items.map(fromPc); shelf.unusable = data.unusable || []; shelf.unread = (data.notWhole || []).some((one) => one.why === 'unreadable'); shelf.games = gather(shelf.items);
		for (const [id] of [...shelf.picked]) { const game = shelf.games.find((one) => one.id === id); if (game && game.lacks.length) shelf.picked.set(id, game); else shelf.picked.delete(id); }
		if ($('game').open) { const now = shelf.games.find((one) => one.id === $('game').of.id); if (!now) $('game').close(); else if (keyOf(now) !== $('game').key) openGame(now); else if (now.art && coverOf(now.art) !== $('game').wears) dressSheet(now); }
		showLibrary();
	}
	// What the PC says of a thing, in the words of this page: a disc by its console, why it does not go there, how its game stands.
	const plainly = (version) => String(version || '').replace(/^0+(?=\d)/, ''); // 1.08, not 01.08
	const fromPc = (one) => ({ ...one, type: one.kind === 'disc' ? one.platform : one.kind, bytes: one.size, way: one.refusal === 'type' ? '' : one.action, why: one.refusal === 'type' ? 'onlyPs5' : '', needs: one.platform === 'ps5' ? 'ps5' : '', installed: one.refusal === 'installed', queued: one.refusal === 'queued' || one.refusal === 'arriving', arriving: one.refusal === 'arriving', version: plainly(one.version), old: one.refusal === 'old', gameIs: one.game });
	// A game is one entry: with it go its updates, the newest first, and its DLC. A disc, or what only the PC app installs, stands alone.
	const can = (item) => item.way === 'install' || item.way === 'convert', isDisc = (item) => /^ps[12]$/.test(item.type);
	// Why something is not sent to the console in sight: it is there, on its way, or older than what is there. Nothing of the
	// page offers it then: no circle, no button. Every list, sheet and count asks here.
	const held = (item) => item.installed ? 'installed' : item.arriving ? 'finishing' : item.queued ? 'queuedNow' : item.old ? 'newerThere' : '', free = (item) => can(item) && !held(item);
	function gather(items) {
		const all = new Map();
		for (const item of items) { const key = item.way === 'app' || !item.titleId ? item.id : item.titleId + (isDisc(item) ? item.type : ''); if (all.has(key)) all.get(key).push(item); else all.set(key, [item]); }
		return [...all].map(([id, list]) => {
			const updates = list.filter((one) => one.type === 'update').sort((a, b) => String(b.version).localeCompare(String(a.version), undefined, { numeric: true })), dlc = list.filter((one) => one.type === 'addon'), games = list.filter((one) => !updates.includes(one) && !dlc.includes(one));
			for (const one of updates) one.old = one.old || !one.installed && !one.queued && updates.some((other) => (other.installed || other.queued) && updates.indexOf(other) < updates.indexOf(one));
			// The game itself: on the console, or on its way there before the rest. The PC says it, for its package may be in no folder.
			const lead = games[0] || updates[0] || dlc[0], there = games[0] ? games[0].installed : list.some((one) => one.installed || one.gameIs === 'installed'), reach = there || (games[0] ? games[0].queued : list.some((one) => one.gameIs === 'queued' || one.gameIs === 'unknown')), wants = [games[0], updates[0], ...dlc].filter(Boolean);
			return { id, lead, games, updates, dlc, there, reach, wants, title: lead === dlc[0] ? lead.title.split(':')[0] : lead.title, art: list.find((one) => one.cover), away: lead.way === 'app', any: list.some(can), full: wants.every(held),
				// What the console lacks. Without the game, there or here, nothing of it is of use.
				lacks: reach || games[0] && free(games[0]) ? wants.filter(free) : [], all: wants.filter((one) => can(one) || one.why === 'onlyPs5'), elsewhere: list.some((one) => one.elsewhere), find: plain(list.map((one) => one.title + ' ' + (one.titleId || '')).join(' ')) };
		});
	}
	const brief = (list) => { const dlc = list.filter((one) => one.type === 'addon').length; return [...list.filter((one) => one.type !== 'addon').map(kindOf), dlc ? dlc + ' DLC' : ''].filter(Boolean).join(' ' + say('and') + ' '); };
	function kindOf(item) { return item.type === 'archive' ? say('archive', { n: item.format }) : item.type === 'parts' ? say('parts', { n: item.count }) : say(item.type) + (item.type === 'update' && item.version ? ' ' + item.version : ''); }
	// What can be installed from here first, by name; then what only the PC app installs.
	function sift() {
		const words = searching ? plain($('search').value).split(/\s+/).filter(Boolean) : [];
		const found = shelf.games.filter((game) => words.every((word) => game.find.includes(word))), away = found.filter((game) => game.away);
		shelf.shown = found.filter((game) => !game.away);
		if (away.length) shelf.shown.push({ id: 'away', head: say('inTheApp'), more: say('inTheAppMore') }, ...away);
	}
	const coverOf = (item) => '/api/library/cover?id=' + encodeURIComponent(item.id) + '&v=' + item.cover;
	function makeGame(game) {
		const li = el('li');
		if (game.head) { const box = el('div', 'note-row'); box.append(el('h3', '', game.head), el('p', 'soft', game.more)); li.append(box); return li; }
		const { lead } = game, row = li.row = el('button', 'game' + (game.any ? '' : ' elsewhere')), words = el('span', 'words'), meta = el('span', 'task-meta'), cover = el('span', 'cover' + (isDisc(lead) && !game.art ? ' disc' : ''));
		// Two facts at most: how it stands there, and what is still missing, on its way or there. A game alone has only its size.
		const { there, lacks, wants } = game, state = game.elsewhere ? 'doingElsewhere' : there ? 'installed' : held(lead), rest = (list) => brief(list.filter((one) => one !== game.games[0])), coming = rest(wants.filter((one) => one.queued));
		const more = !there && !held(lead) ? game.games[0] ? rest(wants) : brief(wants) : lacks.length ? say('stillTo', { n: brief(lacks) }) : there && coming ? say('onItsWay', { n: coming }) : rest(wants.filter(held));
		meta.append(...[[(game.away || isDisc(lead)) && kindOf(lead)], [lead.why && say(lead.why)], [state && say(state), state === 'installed' ? 'yes' : ''], [more || bytes(lead.bytes)]].filter(([text]) => text).slice(0, 2).map(([text, cls]) => el('span', cls || '', text)));
		words.append(el('span', 'title', game.title), meta); row.type = 'button'; row.dataset.key = game.id; row.append(cover, words);
		if (game.lacks.length) { li.tick = el('span', 'tick'); li.tick.hidden = true; row.append(li.tick); }
		// The same picture as before the list was made again is put back, not loaded nor faded in once more.
		if (game.art) { const url = li.art = coverOf(game.art); if (shelf.worn.has(url)) cover.append(li.img = shelf.worn.get(url)); else li.want = { cover, url }; }
		row.addEventListener('click', () => {
			if (!choosing) { openGame(game); return; }
			if (!game.lacks.length) return;
			if (!shelf.picked.delete(game.id)) shelf.picked.set(game.id, game);
			drawGames(); updateInstallBox(); if (shelf.picked.has(game.id)) li.scrollIntoView({ block: 'nearest', behavior: calm.matches ? 'auto' : 'smooth' });
		});
		li.append(row);
		return li;
	}
	// Several at once: a circle on each game that lacks something there, and of each goes what it lacks.
	let choosing = false;
	function chooseGames(on) { choosing = on; shelf.picked.clear(); showLibrary(); }
	$('choose').addEventListener('click', () => chooseGames(!choosing));

	// The game's own sheet: what there is of it, ticked what the console lacks.
	let basket = []; // what goes when the button is pressed, there or in the bar
	const boxes = new Map();
	function dressSheet(game) {
		const cover = document.querySelector('#game .cover'); cover.replaceChildren(); cover.classList.toggle('disc', isDisc(game.lead) && !game.art); $('game').wears = game.art ? coverOf(game.art) : '';
		if (game.art) { const img = el('img'); img.alt = ''; img.src = $('game').wears; cover.append(img); }
	}
	function openGame(game) {
		const { lead, games, updates, dlc, reach } = game, alone = games.length + updates.length + dlc.length === 1, plainly = alone && free(lead) && lead === games[0], choice = reach || games.length ? dlc.filter(free) : [];
		dressSheet(game);
		put($('game-name'), game.title); boxes.clear();
		// An update or a DLC is of no use without the game: they are chosen with it, and left with it.
		const tie = (item, on) => { if (reach || !boxes.has(games[0])) return; if (item === games[0]) { if (!on) for (const box of boxes.values()) box.checked = false; } else if (on) boxes.get(games[0]).checked = true; };
		const line = (item, name) => {
			const goes = free(item) && (reach || games.length > 0), row = el(goes ? 'label' : 'div', 'part'), words = el('span'); words.append(el('span', 'title', name));
			if (held(item)) { const meta = el('span', 'task-meta'); meta.append(el('span', item.installed ? 'yes' : '', say(held(item)))); words.append(meta); }
			row.append(words, el('span', 'soft', bytes(item.bytes)));
			if (goes) {
				const box = el('input', 'tick'); box.type = 'checkbox'; box.checked = game.lacks.includes(item); boxes.set(item, box); row.append(box);
				box.addEventListener('change', () => { if (box.checked && item.type === 'update') for (const one of updates) if (one !== item && boxes.has(one)) boxes.get(one).checked = false; tie(item, box.checked); tally(); }); // one update is enough
			}
			return row;
		};
		const nodes = [...games.map((item) => line(item, kindOf(item))), ...updates.slice(0, 1).map((item) => line(item, kindOf(item)))];
		if (updates.length > 1) { const more = el('details', 'older'); more.append(el('summary', '', say('olderOnes')), ...updates.slice(1).map((item) => line(item, kindOf(item)))); nodes.push(more); }
		if (dlc.length) {
			const head = el('div', 'told'), all = $('game').all = el('button', 'button plain'); all.type = 'button'; head.append(el('h3', '', say('addon')));
			if (choice.length > 1) head.append(all); else $('game').all = null;
			all.addEventListener('click', () => { const on = !choice.every((item) => boxes.get(item).checked); for (const item of choice) boxes.get(item).checked = on; if (on) tie(dlc[0], true); tally(); });
			nodes.push(head, ...dlc.map((item) => line(item, item.title.startsWith(game.title) ? item.title.slice(game.title.length).replace(/^[\s:–—-]+/, '') || item.title : item.title)));
		} else $('game').all = null;
		$('game-list').replaceChildren(...(plainly || game.away ? [] : nodes)); $('game-list').hidden = plainly || game.away;
		const pc = shelf.place === 'pc', missing = !games.length && !reach && !game.away;
		const word = [game.away && say('inTheApp') + '.', lead.why && say(lead.why) + '.', missing && say(pc ? 'gameNotOnPc' : 'gameNotOnConsole'), missing && say('gameFirst'), !game.away && !game.any && !lead.why && say('ps4Here'), game.any && game.full && say(game.all.some((one) => one.queued) ? 'allQueued' : 'allThere'), game.elsewhere && say('doingElsewhereMore')].filter(Boolean).join(' ');
		put($('game-say'), word); $('game-say').hidden = !word;
		// Nothing left for this console: another may still lack it.
		const open = plainly || boxes.size > 0; $('game-go').parentNode.hidden = !open; const afar = pc && game.all.length > 0 && units().some((u) => u.id !== unit().id && u.on !== false && (u.type === 'ps5' || !game.all.some((one) => one.needs === 'ps5'))); $('game-other').hidden = open || !afar || !game.afar;
		if (afar && game.afar === undefined) { // only when another can take some of it: the PC knows what each one has
			game.afar = false;
			api('/api/library/check', { items: game.all.map((one) => one.id) }).then(({ status, data }) => { game.afar = status !== 200 || data.consoles.some((one) => !one.why && one.id !== unit().id); if ($('game').open && $('game').of === game && game.afar) { $('game-other').hidden = open; $('game-several').hidden = false; } }).catch(() => {});
		}
		// Another console may lack what this one has: all of the game is asked for there, but what was left out here by hand.
		game.others = () => { const other = basket.find((one) => one.type === 'update'); return [...new Set([...game.all.filter((one) => one.type === 'update' && other ? one === other : !boxes.has(one) || boxes.get(one).checked), ...(other ? [other] : [])])]; };
		$('game').of = game; $('game').key = keyOf(game);
		function tally() {
			basket = plainly ? [lead] : [...boxes].filter(([, box]) => box.checked).map(([item]) => item);
			const disc = basket.some((item) => item.way === 'convert'), total = basket.reduce((sum, item) => sum + item.bytes, 0), size = bytes(total), stop = open ? blocked(total) : '';
			$('game-facts').replaceChildren(...spans([(game.away || isDisc(lead)) && kindOf(lead), !open || plainly ? bytes(game.all.reduce((sum, item) => sum + item.bytes, 0) || lead.bytes) : basket.length ? say('toGo', { n: size }) : say('nothingPicked')]));
			if ($('game').all) put($('game').all, say(choice.every((item) => boxes.get(item).checked) ? 'none' : 'every'));
			$('game-go').disabled = !basket.length || !!stop; $('game-several').disabled = !game.others().length; $('game-several').hidden = !afar || !game.afar;
			put($('game-go'), say(disc ? 'convertInstall' : 'installOn', { n: unitName() }));
			$('game-first').hidden = !disc && !stop; if (stop) put($('game-first'), stop); else if (disc) put($('game-first'), say(((lastState || {}).library || {}).emulator === false ? 'orderFirst' : 'orderDisc', { n: unitName() }));
		}
		tally(); if ($('game').open) return;
		pop($('game')); $('game-close').focus({ preventScroll: true }); $('game-list').scrollTop = 0;
	}
	const keyOf = (game) => JSON.stringify([...game.games, ...game.updates, ...game.dlc].map((one) => [one.id, held(one), one.gameIs, one.elsewhere]));
	// Why nothing at all goes to the console in sight now.
	function blocked(size) {
		const { console: one = {}, services = {} } = (lastState || {}).app || {}, all = ['remotePlay', 'ftp', 'installer'].map((key) => (services[key] || {}).state);
		return !mayInstall() ? say('libraryOffMore') : !one.id ? say('noConsoleYet') : one.on === false || all.every((state) => state === 'unavailable') ? say('sayOff') + '.' : Number.isFinite(one.free) && size > one.free ? say('lacks', { n: bytes(size - one.free) }) + '.' : '';
	}
	$('game-other').addEventListener('click', () => { const { all } = $('game').of; $('game').close(); where(all); });
	$('game-go').addEventListener('click', () => { $('game').close(); install({}); });
	$('game-several').addEventListener('click', () => { const all = $('game').of.others(); $('game').close(); where(all); });
	function drawGames() {
		if (tab !== 0 || $('app').hidden) return;
		const list = $('games'), wide = list.clientWidth >= 620 ? 2 : 1, n = shelf.shown.length, top = list.getBoundingClientRect().top;
		const ROW = parseFloat(getComputedStyle(list).getPropertyValue('--row')); // taller on a narrow screen
		list.style.height = Math.ceil(n / wide) * ROW + 'px';
		const from = Math.max(0, (Math.floor(-top / ROW) - 4) * wide), to = Math.min(n, (Math.ceil((innerHeight - top) / ROW) + 4) * wide), keep = new Map();
		for (let i = from; i < to; ++i) {
			const item = shelf.shown[i], li = shelf.drawn.get(item.id) || makeGame(item);
			li.style.cssText = `top:${Math.floor(i / wide) * ROW}px;left:${i % wide * 100 / wide}%;width:calc(${100 / wide}% - ${wide > 1 ? 16 : 0}px)${i % wide ? ';margin-left:16px' : ''}`;
			li.classList.toggle('start', i < wide);
			li.setAttribute('aria-setsize', n); li.setAttribute('aria-posinset', i + 1);
			if (li.row) {
				const on = choosing && shelf.picked.has(item.id); li.classList.toggle('chosen-row', on); li.classList.toggle('not-now', choosing && !li.tick);
				if (li.tick) li.tick.hidden = !choosing;
				if (choosing && li.tick) li.row.setAttribute('aria-pressed', on); else li.row.removeAttribute('aria-pressed');
				li.row.disabled = choosing && !li.tick;
			}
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
			img.onload = () => { --covering; cover.append(li.img = img); move(img, { fade: 0 }, 300); feed(); };
			img.onerror = () => { --covering; feed(); };
			img.src = url;
		}
	}
	let library = ''; // what the lists are of: when it changes, the rows are made again
	function showLibrary() {
		if (tab !== 0) return;
		const { folders, reading } = (lastState || {}).library || {}, pc = shelf.place === 'pc';
		drawHead();
		$('search').placeholder = say(pc ? 'searchPc' : 'searchConsole'); $('search').setAttribute('aria-label', $('search').placeholder);
		$('app').classList.toggle('searching', searching);
		const now = shelf.read + '/' + shelf.place, focused = library !== now && ([...shelf.drawn].find(([, li]) => li.contains(document.activeElement)) || [])[0];
		if (library !== now) { library = now; shelf.worn = new Map([...shelf.drawn.values()].filter((li) => li.img).map((li) => [li.art, li.img])); for (const li of shelf.drawn.values()) li.remove(); shelf.drawn = new Map(); }
		const ps4 = !pc && unit().type === 'ps4' && !byTv() && shelf.items.length; const unusable = pc && shelf.read && shelf.unusable || [], told = ps4 ? say('ps4Here') : byTv() ? say('needsPc') : unusable.slice(0, 1).map((one) => say('unusable', { n: (one.folder ? one.folder + ' › ' : '') + one.name, why: own(one.why) })).join('') + (unusable.length > 1 ? ' +' + (unusable.length - 1) : '');
		$('games-say').hidden = !told || searching; put($('games-say'), told);
		sift(); drawGames();
		const again = focused && shelf.drawn.get(focused); if (again && again.row) again.row.focus({ preventScroll: true });
		// Why there is nothing, and the one thing to do.
		const key = shelf.shown.length ? '' : searching && $('search').value.trim() ? 'nothingFound' : !mayInstall() ? 'libraryOff' : !pc && !((lastState || {}).app || {}).canUseFtp ? 'noFtp' : !shelf.read ? 'reading' : pc ? !folders ? 'noFolders' : reading ? 'reading' : shelf.unread ? 'unreadable' : unusable.length ? 'noneUsable' : 'noGames' : 'noneOnConsole';
		const box = $('games-empty'); box.hidden = !key;
		if (key) { put(box.firstElementChild, say(key, { n: $('search').value.trim() })); put(box.lastElementChild, key + 'More' in WORDS ? say(key + 'More') : ''); }
		updateInstallBox();
	}
	// The bar at the thumb: where to go, or what to do with what was chosen. The last row ends above it.
	// When the bar turns into something else, a second quick tap was meant for what stood there before.
	let turned = -1e4;
	$('dock').addEventListener('click', (event) => { if (performance.now() - turned < 450) { event.preventDefault(); event.stopPropagation(); } }, true);
	function drawDock(box, open) {
		const nav = $('tabs'), away = nav.hidden, shown = !box.hidden;
		for (const one of [$('install-box'), $('send-box')]) one.hidden = !open || one !== box;
		nav.hidden = open;
		if (nav.hidden !== away || open && !shown) turned = performance.now();
		if (open && !shown) { $('send-result').textContent = ''; move(box, { y: 60, fade: 0 }, 520); } else if (!open && away) move(nav, { y: 24, fade: 0 }, 480);
		document.documentElement.style.setProperty('--dock', $('dock').offsetHeight + 'px');
	}
	function updateInstallBox() {
		if (tab !== 0) return;
		const picked = [...shelf.picked.values()], open = picked.length > 0;
		if (open) {
			basket = picked.flatMap((game) => game.lacks);
			const discs = basket.some((item) => item.way === 'convert'), total = basket.reduce((sum, item) => sum + item.bytes, 0), size = bytes(total), stop = blocked(total);
			put($('picked'), picked.length === 1 ? picked[0].title + ', ' + size : say('chosen', { n: picked.length, size }));
			$('several').hidden = units().length < 2 || shelf.place !== 'pc';
			put($('install'), say(discs ? 'convertInstall' : 'installOn', { n: unitName() }));
			$('install').disabled = !!stop; $('first').hidden = !discs && !stop; if (stop) put($('first'), stop); else if (discs) put($('first'), say(((lastState || {}).library || {}).emulator === false ? 'orderFirst' : 'orderDisc', { n: unitName() }));
		}
		drawDock($('install-box'), open);
	}
	new ResizeObserver(() => document.documentElement.style.setProperty('--dock', $('dock').offsetHeight + 'px')).observe($('dock'));
	function stuck() { const on = !$('app').hidden && scrollY > 0 && $('head').getBoundingClientRect().top <= 45; $('head').classList.toggle('stuck', on); $('mini').classList.toggle('on', on); }
	addEventListener('scroll', () => { stuck(); drawGames(); }, { passive: true });
	addEventListener('resize', () => { if (searching) seekTop(); stuck(); drawGames(); });
	document.querySelector('#app .sheet').addEventListener('scroll', drawGames, { passive: true }); // a wide window scrolls the sheet
	function setPlace(place) {
		if (shelf.place === place) return;
		Object.assign(shelf, { place, items: [], games: [], read: '' }); shelf.picked.clear(); choosing = false;
		scrollTo(0, 0); showLibrary(); readShelf(true); move($('panel-0'), { x: place === 'pc' ? -32 : 32, fade: 0 }, 480);
	}
	// The field goes to the top: what is found is seen over the keyboard.
	const seekTop = () => scrollTo(0, document.querySelector('#app .sheet').offsetTop - 40);
	function search(on) { searching = on; $('search').value = ''; showLibrary(); if (on) seekTop(); else scrollTo(0, 0); if (on) $('search').focus({ preventScroll: true }); else $('search-open').focus({ preventScroll: true }); }
	$('search-open').addEventListener('click', () => search(true));
	$('search-close').addEventListener('click', () => search(false));
	$('search').addEventListener('input', showLibrary);
	$('search').addEventListener('keydown', (event) => { if (event.key === 'Escape') search(false); if (event.key === 'Enter') $('search').blur(); });
	$('unpick').addEventListener('click', () => { shelf.picked.clear(); showLibrary(); });

	// The page sends what was chosen and the console it showed. Where the PC app would ask, the PC answers with the question
	// instead of doing anything; the page asks it and sends the same again with what was said.
	async function install(answers, consoles) {
		const picked = [...basket].sort((a, b) => RANK[a.type] - RANK[b.type]);
		$('install').disabled = true;
		const { status, data } = await api('/api/library/install', { place: shelf.place, console: consoles ? consoles[0] : unit().id, consoles, items: picked.map((item) => item.id), answers }).catch(() => ({ status: 0, data: {} }));
		updateInstallBox(); // it says whether it can be pressed again
		if (status === 409 && data.ask) { ask(data.ask, answers, consoles); return; }
		if (status !== 202) { tell(busy(status, data) || wrong(data, 'noAnswer')); return; }
		if (data.refused && data.refused.length) tell(data.refused.map((one) => unitName(whereIs(one.console)) + ': ' + whyNot(one)).join('. ') + '.'); // a console that was left out is said by name
		had = new Set(entries(lastState.app.queue, [])[0].map((one) => one.id)); shelf.picked.clear(); choosing = searching = false; if (consoles && consoles.some((id) => id !== unit().id)) scope = 'all'; /* what was sent elsewhere is seen too */ updateInstallBox(); openTab(1); fly($('dock')); put($('live'), say('queued', { n: data.queued })); // the row that arrives shows it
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
		if (question.other) { const line = el('div', 'part'), words = el('span'); words.append(el('span', 'title', theirWord(question.other)), el('span', 'task-meta', say('from' + question.other.from))); line.append(words, el('span', 'soft', Math.round(question.other.percent) + '%')); $('ask-choices').append(line); if (!/Tv$/.test(question.other.from)) put($('ask-title'), say('askSameOther')); put($('ask-go'), say(/Tv$/.test(question.other.from) ? 'letItEnd' : 'letItEndOther')); put($('ask-more'), say(asked.more, { n: unitName(whereIs(question.other.console)) })); $('ask-no').onclick = () => install({ ...answers, [question.id]: 'go' }, consoles); }
		$('ask-go').onclick = () => {
			if (question.other) { $('ask').close(); return; } const said = document.querySelector('#ask-choices :checked').value; $('ask').close(); install({ ...answers, [question.id]: said }, consoles); };
		pop($('ask'));
	}

	// ---- Several consoles ----------------------------------------------------------
	const units = () => ((lastState || {}).app || {}).consoles || [];
	const unitType = (one) => ({ ps4: 'PS4', ps5: 'PS5' })[one.type] || '';
	const spans = (list, cls) => list.filter(Boolean).map((text) => el('span', cls || '', text));

	let scope = 'all';
	// Work on a console other than the one in sight, of this device or of another: then each is said with its console.
	const apart = () => units().length > 1 && (scope === 'one' || [...(((lastState || {}).app || {}).queue || []), ...(((lastState || {}).app || {}).history || []), ...(((lastState || {}).others || {}).jobs || [])].some((t) => !here(t)));
	// What other devices do on the console, as each wrote it there: read, never commanded. Its text is only ever text.
	const theirWord = (job) => job.state === 'running' ? say('doing_' + job.op) : job.state === 'silent' ? say('silent' + job.from) : job.state === 'done' ? say('did_' + job.op) : say('error');
	const makeOther = (job) => makeRow(job.id, (li) => openJob({ job: li.job }));
	function updateOther(li, job) {
		li.job = job; if (shownJob && shownJob.job && shownJob.job.id === job.id) shownJob = { job };
		li.className = `task state-${job.state === 'done' ? 'completed' : job.state === 'running' ? 'installing moving' : job.state}`; put(li.parts.title, job.title); dress(li.parts.cover, { ...job, titleId: job.titleId || 'x' });
		sayFacts(li.parts.facts, [theirWord(job) + (job.state === 'running' ? ' ' + Math.round(job.percent) + '%' : ''), say('from' + job.from)]);
	}
	function drawTheirs(job) {
		const one = whereIs(job.console), now = ['running', 'silent'].includes(job.state);
		put($('job-name'), job.title); dress($('job-cover'), { ...job, titleId: job.titleId || 'x' }); sayFacts($('job-facts'), [one ? unitName(one) : '', theirWord(job) + (job.state === 'running' ? ' ' + Math.round(job.percent) + '%' : '')]);
		const message = [say('from' + job.from) + '.', job.state === 'silent' ? say('stoppedAt', { n: job.percent }) + '.' : '', own(job.message || ''), now ? say('elsewhereMore') : ''].filter(Boolean).join(' ');
		put($('job-say'), message); $('job-say').hidden = false; $('job-pace').hidden = $('job-parts').hidden = $('job-deeds').hidden = true; $('job-close').hidden = false; $('job').key = '';
	}
	function drawOthers(others) {
		const jobs = ((others || {}).jobs || []).filter((job) => scope === 'all' || job.console === unit().id), now = jobs.filter((job) => ['running', 'silent'].includes(job.state)), past = jobs.filter((job) => !now.includes(job));
		const unsure = [...((others || {}).noFtp || []).map((id) => units().find((u) => u.id === id)).filter((one) => one && (scope === 'all' || one.id === unit().id)).map((one) => say('unsureFtp', { n: unitName(one) })), ...((others || {}).older ? [say('unsureOld')] : [])];
		$('others').hidden = !jobs.length && !unsure.length;
		fillList($('others-now'), null, now, makeOther, updateOther); fillList($('others-past'), null, past, makeOther, updateOther);
		$('others-last').hidden = !past.length; put($('others-unsure'), unsure.join(' ')); $('others-unsure').hidden = !unsure.length;
	}

	// A sheet comes up under the finger: a second quick tap was meant for what was there before. A tap beside it closes it.
	function pop(node) { node.since = performance.now(); node.from = document.activeElement.dataset.key; node.showModal(); move(node.firstElementChild, { y: 80, fade: 0 }, 560); }
	for (const node of document.querySelectorAll('dialog.ask')) node.addEventListener('click', (event) => { if (performance.now() - node.since < 450) { event.preventDefault(); event.stopPropagation(); } else if (event.target === node || event.target.matches('.leave')) node.close(); }, true); // or its own button: not by sending the form, which a page inside another may not do
	// The browser gives the focus back to the row that opened the sheet; one made again meanwhile is found by its key.
	for (const node of document.querySelectorAll('dialog.ask')) node.addEventListener('close', () => {
		const now = document.activeElement; if (!node.from || now !== document.body && !node.contains(now) || document.querySelector('dialog[open]')) return; // it went back by itself
		const key = node.id === 'job' && shownJob && shownJob.id || node.from, row = [...document.querySelectorAll('#app [data-key]')].find((one) => one.dataset.key === key); // a job that ended is in the other list, by another key
		if (row) row.focus({ preventScroll: true });
	});
	function choose(title, more, rows, then) {
		put($('which-title'), title); put($('which-more'), more); $('which-more').hidden = !more;
		for (const row of rows) if (row.box) row.box.addEventListener('click', () => { $('which').close(); then(row.box.value); });
		$('which-list').replaceChildren(...rows); pop($('which'));
	}
	// The rows of both sheets: the console, what is known of it, and a circle only where it can be chosen.
	function consoleRow(one, kind, facts, why, on) {
		const row = el(why && kind === 'checkbox' ? 'div' : 'label', 'choice' + (why && kind === 'checkbox' ? ' no' : '')), words = el('span'), meta = el('span', 'task-meta'), more = el('span', 'task-meta');
		const name = el('span', 'named'); name.append(el('b', 'title', one.name || say('noName')), el('span', 'soft', one.address));
		if (kind === 'radio') meta.append(...spans([unitType(one)]), ...facts, ...spans([why], 'why'));
		else { meta.append(...spans([unitType(one), !why && Number.isFinite(one.free) ? say('free', { n: bytes(Math.max(0, one.free)) }) : '']), ...facts, ...spans([why], 'why')); }
		words.append(name, meta, more); row.append(words);
		if (!why || kind === 'radio') { const box = row.box = el('input', 'tick'); box.type = kind; box.name = kind; box.value = one.id; box.checked = on; row.append(box); }
		return row;
	}
	// The console this phone is connected to: what it shows, and where one tap sends. One that is off cannot be chosen.
	const linkRow = (one) => { const off = !one.on && one.id !== unit().id; return consoleRow(one, off ? 'checkbox' : 'radio', one.on ? spans([say('answers')], 'yes') : [], one.on ? '' : say('isOff'), one.id === unit().id); };
	const link = (id) => { if (id !== unit().id) act('/api/console', { id }).then(refresh); };
	for (const button of document.querySelectorAll('.which:not(#list-name)')) button.addEventListener('click', () => choose(say('whichTitle'), say('whichMore'), units().map(linkRow), link));
	function drawJoin() {
		const key = JSON.stringify(units().map((one) => [one.id, one.name, one.on])); if ($('join-list').key === key) return; $('join-list').key = key;
		$('join-list').replaceChildren(...units().map((one) => { const row = linkRow(one); if (row.box) { row.box.name = 'join'; row.box.addEventListener('click', () => link(one.id)); } return row; }));
	}
	// Where else it goes: apart from the console one is connected to, which does not change. Nothing is ticked beforehand.
	const whyNot = (one) => one.why === 'space' ? say('lacks', { n: bytes(one.short) }) : { off: say('isOff'), type: say('onlyPs5'), installer: say('installerNo'), installed: say('thereAlready'), queued: say('queuedNow'), old: say('newerThere'), nogame: say('lackGame') }[one.why] || '';
	async function where(picked) {
		const first = picked[0], { status, data } = await api('/api/library/check', { items: picked.map((item) => item.id) }).catch(() => ({ status: 0, data: {} }));
		if (status !== 200) { tell(busy(status, data) || wrong(data, 'noAnswer')); return; }
		const art = document.querySelector('#where .cover'); art.replaceChildren(); art.classList.toggle('disc', !first.cover);
		if (first.cover) { const img = el('img'); img.alt = ''; img.src = coverOf(first); art.append(img); }
		put($('where-game'), first.title); $('where-facts').replaceChildren(...spans([picked.length > 1 ? say('packages', { n: picked.length }) : say(first.type), bytes(picked.reduce((sum, item) => sum + item.bytes, 0))]));
		const ticked = () => [...$('where').querySelectorAll('input:checked')].map((box) => data.consoles.find((c) => c.id === box.value));
		const go = () => { const to = ticked(); $('where-go').disabled = !to.length; put($('where-go'), !to.length ? say('pickOne') : to.length === 1 ? say('installOn', { n: unitName(to[0]) }) : say('installOnN', { n: to.length })); };
		const rows = (list) => list.map((one) => {
			const why = whyNot(one), row = consoleRow(one, 'checkbox', one.id === unit().id && !why ? spans([say('linkedHere')], 'yes') : one.part ? spans([say('onlyMissing')]) : [], why, false);
			if (row.box) row.box.addEventListener('change', go); return row;
		});
		const able = data.consoles.filter((one) => !one.why), not = data.consoles.filter((one) => one.why);
		$('where-list').replaceChildren(...rows(able), ...(not.length ? [el('h3', 'over', say('notNow'))] : []), ...rows(not)); $('where-list').scrollTop = 0; put($('where-title'), say(able.length ? 'whereTitle' : 'nowhere'));
		put($('where-stays'), say('whereStays', { n: unitName() })); $('where-go').hidden = !able.length;
		$('where-go').onclick = () => { const to = ticked().map((one) => one.id); $('where').close(); basket = picked; install({}, to); };
		go(); pop($('where'));
	}
	$('several').addEventListener('click', () => where([...shelf.picked.values()].flatMap((game) => game.all)));
	$('history-clear').addEventListener('click', () => order({ action: 'clear' }));
	$('others-clear').addEventListener('click', () => act('/api/others', { action: 'clear' }).then(refresh));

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
		const ps5 = unit().type === 'ps5', off = !allowed();
		if (ps5) album.kind = 'all';
		const key = off ? 'capturesOff' : album.read ? album.items.length ? '' : 'noCaptures' : album.failed ? 'capturesFailed' : 'readingCaptures';
		$('captures-empty').hidden = !key; if (key) { put($('captures-empty').firstElementChild, say(key)); put($('captures-empty').lastElementChild, !(key + 'More' in WORDS) ? '' : say(key + 'More', { n: (lastState.captures || {}).device || '' })); }
		$('captures-say').hidden = !ps5 || off; put($('captures-say'), say('ps5Captures'));
		const now = off ? 'off' : album.read + album.kind; if (album.drawn === now) return; album.drawn = now;
		album.shown = off ? [] : album.items.filter((one) => album.kind === 'all' || one.kind === album.kind);
		// Under its game and its day, newest first: the same game on another day is another heading.
		const days = new Map(); for (const one of album.shown) { const day = dayOf(one.time), at = day + '/' + (one.game || ''); if (!days.has(at)) days.set(at, { day, game: one.game, list: [] }); days.get(at).list.push(one); }
		const nodes = []; seen.clear(); eye.disconnect();
		for (const { day, game, list } of days.values()) {
			const head = el('div', 'day'), grid = el('div', 'shots'); head.append(el('h3', '', game || (ps5 ? day : say('noGame')))); if (!ps5) head.append(el('span', 'soft', day));
			grid.append(...list.map((one) => {
				const node = el('button', 'shot'); node.type = 'button'; node.setAttribute('aria-label', [say(one.kind), one.game, day, clock(one.time)].filter(Boolean).join(', '));
				if (one.kind === 'video') { node.insertAdjacentHTML('beforeend', PLAY); } else { node.want = '/api/captures/small?id=' + encodeURIComponent(one.id); eye.observe(node); }
				node.addEventListener('click', () => view(album.shown.indexOf(one))); return node;
			}));
			nodes.push(head, grid);
		}
		$('captures').replaceChildren(...nodes); drawHead();
	}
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
		put($('viewer-save'), say('saveHere')); put($('viewer-note'), say(unit().type === 'ps5' ? 'ps5Originals' : 'savesHere'));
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
		if (tab === 0) return; // the dock is the library's
		const picked = tab !== (byTv() ? 1 : 2) ? [] : ((lastState && lastState.uploads) || []).filter((u) => chosen.has(u.id)), open = picked.length > 0, app = (lastState && lastState.app) || {};
		drawDock($('send-box'), open); drawHead();
		if (!open) return;
		const size = bytes(picked.reduce((sum, u) => sum + u.bytes, 0)), can = picked.every((u) => u.hasPkg), there = picked.map((u) => u.hasPkg && (held(u) ? say(held(u)) + '.' : ['update', 'addon'].includes(u.type) && !u.gameIs ? say('gameFirst') : '')).find(Boolean) || '', stop = there || blocked(picked.reduce((sum, u) => sum + u.bytes, 0));
		put($('chosen'), picked.length === 1 ? picked[0].name : say('chosen', { n: picked.length, size }));
		put($('send-install'), say('installOn', { n: unitName() })); $('send-install').disabled = !can || !!stop;
		$('by-ftp').disabled = !app.canUseFtp;
		const why = [can ? stop : say('onlyPkg'), app.canUseFtp ? '' : say('noFtp')].filter(Boolean).join(' ');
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
		data.uploads = (data.uploads || []).map((one) => ({ ...fromPc({ ...one, size: one.bytes }), files: one.files }));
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
		const body = { ids: [...chosen], target, console: unit().id };
		if (target === 'ftp') body.directory = $('ftp-dir').value.trim();
		if (sendingOff) return;
		sendingOff = true;
		const { status, data } = await api('/api/send', body).catch(() => ({ status: 0, data: { error: say('sayLost') } }));
		sendingOff = false;
		if (status === 202) { had = new Set(entries(lastState.app.queue, [])[0].map((one) => one.id)); chosen.clear(); updateSendBox(); openTab(1); fly($('dock')); }
		if (status === 202) put($('live'), say('queued', { n: data.queued })); else result((busy(status, data) || wrong(data, 'notSent')), true);
		refresh();
	}
	$('send-install').addEventListener('click', () => send('install'));
	$('ftp').addEventListener('close', () => { if ($('ftp').returnValue === 'go') send('ftp'); });
	$('by-ftp').addEventListener('click', () => { $('ftp').returnValue = ''; pop($('ftp')); });
	$('unchoose').addEventListener('click', () => { chosen.clear(); render(lastState); });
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
				const percent = 100 * event.loaded / event.total;
				put(row.meta, percent < 100 ? say('sending') + ', ' + bytes(file.size) : say('saySaving'));
				if (upload) { upload.percent = percent; upload.moved = performance.now(); now(); }
			};
			xhr.onload = () => {
				resolve(xhr.status === 201); // before what is drawn, which must never hold up the next file
				let data = {};
				try { data = JSON.parse(xhr.responseText); } catch (e) { /* empty */ }
				if (xhr.status === 401) { sessionOver(); fail(say('notPaired')); return; }
				if (xhr.status !== 201) { fail(busy(xhr.status, data) || say('failed', { n: own(data.error) || xhr.status })); return; }
				row.li.className = 'task quick state-completed';
				row.meta.textContent = (data.renamed ? say('arrivedAs', { n: data.name }) : say('arrived')) + ', ' + bytes(data.bytes);
				if (!many) field.ripple(0.5, 0, 'ok');
				// It is in the list below by now: the row has said what it had to.
				setTimeout(() => { if (many) { row.li.remove(); return; } const gone = () => { row.li.remove(); if (lastState) render(lastState); }; const out = !calm.matches && row.li.offsetParent && row.li.animate([{ opacity: 1 }, { opacity: 0 }], { duration: 260, fill: 'forwards' }); if (out) out.onfinish = gone; else gone(); }, data.renamed ? 8000 : 2600);
			};
			xhr.onerror = xhr.onabort = () => fail(say('connectionLost'));
			xhr.send(file);
		});
	}
	function fell(row, text) { row.meta.textContent = text; row.li.className = 'task quick failed'; row.lamp.className = 'lamp no'; }

	function transferRow(name, size) {
		const li = el('li', 'task quick'), words = el('div'), lamp = el('span', 'lamp'), meta = el('div', 'task-meta', say('waiting') + ', ' + bytes(size));
		words.append(el('div', 'title', name), meta);
		li.append(lamp, words);
		$('transfers').prepend(li);
		$('uploads-empty').hidden = true;
		if (!crowd) move(li, { y: 60, fade: 0 });
		return { li, meta, lamp };
	}

	async function uploadAll(files, folder) {
		// The session may have ended while the files were being chosen: nothing is sent before this is known.
		const asked = api('/api/session').then(({ status }) => { if (status === 401) sessionOver(); }).catch(() => 0);
		const batch = folder ? Math.random().toString(36).slice(2, 12) : '';
		let ok = true, left = files.length, row = null;
		crowd = left > 8;
		try {
			for (const file of files) {
				const relative = folder && file.webkitRelativePath ? file.webkitRelativePath : file.name;
				--left; --soon; row = null;
				row = transferRow(relative, file.size);
				await asked;
				if (!csrf) { fell(row, say('notPaired')); ok = false; continue; }
				const limit = (lastState && lastState.maxUploadBytes) || Infinity;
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
		if (tab !== (byTv() ? 1 : 2)) openTab(byTv() ? 1 : 2);
		soon += files.length;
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
