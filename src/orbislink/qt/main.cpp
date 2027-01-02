// SPDX-License-Identifier: AGPL-3.0-or-later
//
// orbislink-gui — OrbisLink's main window (Qt 6 / QML).

#include "orbislink/common/log.h"
#include "orbislink/qt/app_controller.h"
#include "orbislink/qt/ascii_item.h"
#include "orbislink/qt/captures_controller.h"
#include "orbislink/qt/leftovers_controller.h"
#include "orbislink/qt/klog_controller.h"
#include "orbislink/qt/trophies_controller.h"
#include "orbislink/net/net_utils.h"
#include "orbislink/qt/nova_console_controller.h"
#include "orbislink/qt/nova_controller.h"
#include "orbislink/qt/web_remote_controller.h"
#include "orbislink/qt/cheats_controller.h"
#include "orbislink/qt/cover_provider.h"
#include "orbislink/qt/games_controller.h"
#include "orbislink/qt/saves_controller.h"
#include "orbislink/qt/library_controller.h"
#include "orbislink/qt/shelf_controller.h"
#include "orbislink/qt/stay_awake.h"
#include "orbislink/qt/payloads_controller.h"
#include "orbislink/qt/prepare_host.h"
#ifdef ORBISLINK_HAS_STORE
#include "orbislink/qt/store_controller.h"
#endif
#ifdef ORBISLINK_HAS_TRANSFER
#include "orbislink/qt/transfer_controller.h"
#endif
#ifdef ORBISLINK_HAS_SHADOWMOUNT
#include "orbislink/qt/shadowmount_controller.h"
#include "orbislink/qt/shadowmount_selftest.h"
#endif
#include "orbislink/settings/settings_store.h"
#include "orbislink/qt/ftp_model.h"
#include "orbislink/qt/queue_model.h"
#include "orbislink/qt/diagnostics.h"
#include "orbislink/qt/dragselftest.h"
#include "orbislink/qt/one_window.h"
#include "orbislink/qt/sibling_tip_selftest.h"
#include "orbislink/qt/forget_selftest.h"
#include "orbislink/qt/confirm_selftest.h"
#include "orbislink/qt/consoles_selftest.h"
#include "orbislink/qt/design_selftest.h"
#include "orbislink/qt/layout_report.h"
#include "orbislink/qt/notifier.h"
#ifdef ORBISLINK_HAS_STREAM
#include "orbislink/qt/stream_controller.h"
#include "orbislink/qt/video_bridge.h"
#include "orbislink/stream/discovery.h"
#endif
#include "orbislink/qt/startup.h"
#include "orbislink/qt/window_chrome.h"

#include <QPointer>
#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QLibraryInfo>
#include <QLocale>
#include <QTranslator>
#include <QIcon>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlExpression>
#include <QQuickStyle>
#include <QAtomicInt>
#include <QQuickWindow>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <memory>
#include <iostream>
#include <thread>
#include <QSGRendererInterface>
#include <QTimer>
#include <QJsonArray>
#include <QMetaProperty>
#include <QQmlComponent>
#include <cstdio>
#ifndef _WIN32
#include <QSocketNotifier>
#include <csignal>
#include <unistd.h>
#endif

using namespace orbislink;

namespace {

// Ended by itself (an update, the session's end) the window closes without asking about what still runs: only closing the
// window asks. On a Mac the same event is also the person's Quit, which does ask.
struct Application : QGuiApplication
{
	using QGuiApplication::QGuiApplication;
	std::function<void()> ending;
	bool event(QEvent *event) override
	{
#ifndef Q_OS_MACOS
		if(event->type() == QEvent::Quit && ending)
			ending();
#endif
		return QGuiApplication::event(event);
	}
};

#ifndef _WIN32
// The signal handler only writes a byte here; the application reads it and
// closes, outside the handler.
int quitPipe[2] = { -1, -1 };

void onQuitSignal(int)
{
	const char byte = 1;
	const ssize_t written = ::write(quitPipe[1], &byte, 1);
	(void)written;
}
#endif

} // namespace

// --dump-theme '[{"theme": "light", "custom": {"accent": "#000000"}}, …]':
// every token of each theme after Theme.apply() (the custom colours of
// Settings → Appearance included), as a JSON array on stdout, for
// scripts/check-contrast.py. Colours are #AARRGGBB.
static int dumpTheme(const QString &cases)
{
	QQmlEngine engine;
	QQmlComponent component(&engine);
	component.setData("import QtQuick\nimport \"qrc:/qml\"\n"
		"QtObject { function run(n, c) { Theme.apply(n, c); return Theme } }\n", QUrl());
	std::unique_ptr<QObject> runner(component.create());
	if(!runner)
	{
		fprintf(stderr, "%s\n", qPrintable(component.errorString()));
		return 1;
	}
	QJsonArray out;
	for(const QJsonValue &one : QJsonDocument::fromJson(cases.toUtf8()).array())
	{
		QVariant result;
		QMetaObject::invokeMethod(runner.get(), "run", Q_RETURN_ARG(QVariant, result),
			Q_ARG(QVariant, one[QStringLiteral("theme")].toString()),
			Q_ARG(QVariant, one[QStringLiteral("custom")].toObject().toVariantMap()));
		const QObject *theme = result.value<QObject *>();
		if(!theme)
			return 1;
		QJsonObject tokens;
		const QMetaObject *meta = theme->metaObject();
		for(int i = meta->propertyOffset(); i < meta->propertyCount(); ++i)
		{
			const QVariant value = meta->property(i).read(theme);
			if(value.metaType().id() == QMetaType::QColor)
				tokens[QLatin1String(meta->property(i).name())] = value.value<QColor>().name(QColor::HexArgb).toUpper();
			else if(value.metaType().id() == QMetaType::Double || value.metaType().id() == QMetaType::Int
					|| value.metaType().id() == QMetaType::QString)
				tokens[QLatin1String(meta->property(i).name())] = QJsonValue::fromVariant(value);
		}
		out.append(tokens);
	}
	fputs(QJsonDocument(out).toJson(QJsonDocument::Compact).constData(), stdout);
	return 0;
}

int main(int argc, char **argv)
{
	QCoreApplication::setApplicationName(QStringLiteral("OrbisLink"));
	QCoreApplication::setOrganizationName(QStringLiteral("OrbisLink"));
	// The version comes from the git tag ("v1.2.3"), and the "v" belongs to
	// the tag, not the version. Without stripping it here, the status bar —
	// which writes "v" + version — would show "vv1.2.3". It is stripped once,
	// at the place everyone reads from.
	QString version = QStringLiteral(ORBISLINK_VERSION_STRING);
	if(version.startsWith(QLatin1Char('v')) || version.startsWith(QLatin1Char('V')))
		version.remove(0, 1);
	QCoreApplication::setApplicationVersion(version);

	// A tool for the tests: no log file, no window, nothing of the user's touched.
	for(int i = 1; i + 1 < argc; ++i)
	{
		if(qstrcmp(argv[i], "--dump-theme") == 0)
		{
			QGuiApplication app(argc, argv);
			return dumpTheme(QString::fromLocal8Bit(argv[i + 1]));
		}
	}

	startup::installFileLogger();

	// Software rendering: required where there is no GPU (Windows Sandbox,
	// virtual machines, remote desktop). Enabled by option, by environment
	// variable, or by itself when the previous startup never got to draw.
	bool forceSoftware = qEnvironmentVariableIsSet("ORBISLINK_SOFTWARE");
	for(int i = 1; i < argc; ++i)
	{
		if(qstrcmp(argv[i], "--software") == 0)
			forceSoftware = true;
	}
	const bool recovering = startup::previousLaunchFailed();
	if(recovering && !forceSoftware)
	{
		forceSoftware = true;
		qWarning("The previous start never drew anything; trying software rendering.");
	}
	if(forceSoftware)
	{
		QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
		// Also in case Qt falls back to an accelerated backend.
		qputenv("QSG_RHI_PREFER_SOFTWARE_RENDERER", "1");
		qInfo("Rendering mode: software.");
	}

	Application app(argc, argv);
#ifndef _WIN32
	// Logging out or shutting down sends SIGTERM, Ctrl+C in a terminal
	// SIGINT: the application closes as it does from its window, so the
	// queue and the copies and conversions not finished are kept for the
	// next time.
	if(::pipe(quitPipe) == 0)
	{
		auto *quitNotifier = new QSocketNotifier(quitPipe[0], QSocketNotifier::Read, &app);
		QObject::connect(quitNotifier, &QSocketNotifier::activated, &app, []() {
			char byte = 0;
			const ssize_t got = ::read(quitPipe[0], &byte, 1);
			(void)got;
			QCoreApplication::exit(0); // not quit(): the window would ask about what still runs, and nobody may be there
		});
		struct sigaction action {};
		action.sa_handler = onQuitSignal;
		sigemptyset(&action.sa_mask);
		action.sa_flags = SA_RESTART;
		sigaction(SIGTERM, &action, nullptr);
		sigaction(SIGINT, &action, nullptr);
	}
#endif
	// The window and taskbar icon. On Windows the file's own icon comes
	// from the .rc resource; this is the one the running application shows.
	// Every size it is drawn at has its own native render, so the taskbar's
	// 16-32 px get the hinted drawings instead of a shrunken 512.
	QIcon windowIcon;
	for(int size : {16, 24, 32, 48, 64, 128})
		windowIcon.addFile(QStringLiteral(":/icons/app/%1.png").arg(size), QSize(size, size));
	windowIcon.addFile(QStringLiteral(":/icons/logo.png"), QSize(256, 256));
	windowIcon.addFile(QStringLiteral(":/icons/mark.png"), QSize(512, 512));
	app.setWindowIcon(windowIcon);
	QQuickStyle::setStyle(QStringLiteral("Basic"));
	// Figtree is shipped with the app, so the interface looks the same on every
	// system instead of taking whatever font each one has.
	for(const char *weight : {"Regular", "Medium", "SemiBold", "Bold"})
		QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/Figtree-%1.ttf").arg(QLatin1String(weight)));
	// Technical values (addresses, ports, sizes, paths) use the monospace.
	for(const char *weight : {"Regular", "Medium"})
		QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/JetBrainsMono-%1.ttf").arg(QLatin1String(weight)));
	// What the Tactical and Ember themes are set in.
	for(const char *file : {"BarlowCondensed-Medium", "BarlowCondensed-SemiBold", "BarlowCondensed-Bold",
			"ShareTechMono-Regular", "EBGaramond-SemiBold", "ShipporiMinchoB1-Marks"})
		QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/%1.ttf").arg(QLatin1String(file)));
	qmlRegisterType<orbislink::qt::AsciiItem>("OrbisLink", 1, 0, "AsciiItem");
	{
		QFont uiFont(QStringLiteral("Figtree"));
		uiFont.setPixelSize(13);
		uiFont.setHintingPreference(QFont::PreferNoHinting);
		app.setFont(uiFont);
	}
	qInfo("OrbisLink %s starting.", ORBISLINK_VERSION_STRING);
	// Files from different versions in the same folder are a likely cause of
	// crashes: it happens when installing over the top with the application
	// open and the locked files are skipped.
	if(qstrcmp(qVersion(), QT_VERSION_STR) != 0)
	{
		startup::reportFatal(QStringLiteral("OrbisLink — inconsistent installation"),
			QStringLiteral("This copy was built with Qt %1 but found Qt %2 next to the "
						   "executable.\n\nDelete the app folder and install again, with "
						   "OrbisLink closed.")
				.arg(QLatin1String(QT_VERSION_STR), QLatin1String(qVersion())));
		return 1;
	}
	qInfo("Qt %s (built with %s), platform \"%s\"", qVersion(), QT_VERSION_STR,
		qPrintable(app.platformName()));

	// Development options: capture the screen and quit, for documentation
	// and so CI can prove the window opens.
	QString screenshotPath;
	int screenshotDelayMs = 1200;
	bool demoOverlay = false;
	bool demoStream = false;
	int demoTab = 0;
	bool demoSettings = false;
	// With --demo-settings: the section opened (7 is About), for the screenshots.
	int demoSettingsSection = 0;
	bool demoMenu = false;
	bool demoRegister = false;
	bool demoKeys = false;
	bool demoLog = false;
	bool demoFullscreen = false;
	bool demoWizard = false;
	bool demoUpdate = false;
	QString demoSiblingTip;
	bool demoGames = false;
	// A page opened at start: "games", "store", "store-local", "saves",
	// "payloads", "payloads-library".
	QString demoView;
	// A page opened over the stage as it is over a Remote Play session
	// (SectionOverlay): "games", "store", "saves", "payloads".
	QString demoSection;
	QString demoTheme;
	bool printDiagnostics = false;
	bool selfTestDrag = false;
	bool selfTestSiblingTip = false;
	bool selfTestForget = false;
	bool selfTestConfirm = false;
	// --selftest-focus, --selftest-themes: design_selftest.h.
	bool selfTestFocus = false;
	bool selfTestThemes = false;
	// --selftest-layout <pages>: layout_report.h; --layout-report <file>: the
	// same check written next to a screenshot.
	QStringList selfTestLayout;
	bool selfTestLayoutRules = false;
	QString layoutReportPath;
	bool selfTestShadowMount = false;
	bool selfTestJailbreak = false;
	bool selfTestConsoles = false;
	bool selfTestAsk = false;
	QStringList enqueuePaths;
	QStringList uploadPaths;
	QString ftpFolder;
	const QStringList arguments = app.arguments();
	for(int i = 1; i < arguments.size(); ++i)
	{
		const QString &argument = arguments[i];
		if(argument == QStringLiteral("--screenshot") && i + 1 < arguments.size())
			screenshotPath = arguments[++i];
		else if(argument == QStringLiteral("--screenshot-delay") && i + 1 < arguments.size())
			screenshotDelayMs = arguments[++i].toInt();
		else if(argument == QStringLiteral("--demo-overlay"))
			demoOverlay = true;
		else if(argument == QStringLiteral("--demo-stream"))
			demoStream = true;
		else if(argument == QStringLiteral("--demo-tab") && i + 1 < arguments.size())
			demoTab = arguments[++i].toInt();
		else if(argument == QStringLiteral("--demo-settings"))
			demoSettings = true;
		else if(argument == QStringLiteral("--demo-settings-section") && i + 1 < arguments.size())
		{
			demoSettings = true;
			demoSettingsSection = arguments[++i].toInt();
		}
		else if(argument == QStringLiteral("--demo-menu"))
			demoMenu = true;
		else if(argument == QStringLiteral("--demo-register"))
			demoRegister = true;
		else if(argument == QStringLiteral("--demo-keys"))
			demoKeys = true;
		else if(argument == QStringLiteral("--demo-log"))
			demoLog = true;
		else if(argument == QStringLiteral("--demo-fullscreen"))
			demoFullscreen = true;
		else if(argument == QStringLiteral("--demo-wizard"))
			demoWizard = true;
		else if(argument == QStringLiteral("--demo-update"))
			demoUpdate = true;
		else if(argument == QStringLiteral("--demo-sibling-tip") && i + 1 < arguments.size())
			demoSiblingTip = arguments[++i];
		else if(argument == QStringLiteral("--demo-games"))
			demoGames = true;
		else if(argument == QStringLiteral("--demo-view") && i + 1 < arguments.size())
			demoView = arguments[++i];
		else if(argument == QStringLiteral("--demo-section") && i + 1 < arguments.size())
			demoSection = arguments[++i];
		else if(argument == QStringLiteral("--demo-theme") && i + 1 < arguments.size())
			demoTheme = arguments[++i];
		else if(argument == QStringLiteral("--print-diagnostics"))
			printDiagnostics = true;
		else if(argument == QStringLiteral("--selftest-drag"))
			selfTestDrag = true;
		else if(argument == QStringLiteral("--selftest-sibling-tip"))
			selfTestSiblingTip = true;
		else if(argument == QStringLiteral("--selftest-forget"))
			selfTestForget = true;
		else if(argument == QStringLiteral("--selftest-confirm"))
			selfTestConfirm = true;
		else if(argument == QStringLiteral("--selftest-focus"))
			selfTestFocus = true;
		else if(argument == QStringLiteral("--selftest-themes"))
			selfTestThemes = true;
		else if(argument == QStringLiteral("--selftest-layout") && i + 1 < arguments.size())
			selfTestLayout = arguments[++i].split(QLatin1Char(','), Qt::SkipEmptyParts);
		else if(argument == QStringLiteral("--selftest-layout-rules"))
			selfTestLayoutRules = true;
		else if(argument == QStringLiteral("--layout-report") && i + 1 < arguments.size())
			layoutReportPath = arguments[++i];
		else if(argument == QStringLiteral("--selftest-shadowmount"))
			selfTestShadowMount = true;
		else if(argument == QStringLiteral("--selftest-jailbreak"))
			selfTestJailbreak = true;
		else if(argument == QStringLiteral("--selftest-consoles"))
			selfTestConsoles = true;
		else if(argument == QStringLiteral("--selftest-ask"))
			selfTestAsk = true;
		else if(argument == QStringLiteral("--enqueue") && i + 1 < arguments.size())
			enqueuePaths << arguments[++i];
		else if(argument == QStringLiteral("--enqueue-ftp") && i + 1 < arguments.size())
			uploadPaths << arguments[++i];
		else if(argument == QStringLiteral("--ftp-folder") && i + 1 < arguments.size())
			ftpFolder = arguments[++i];
	}

	// Translations. The source language is English; Portuguese is chosen in
	// the settings.
	QTranslator translator;
	{
		Settings settings;
		SettingsStore(SettingsStore::defaultSettingsPath()).load(&settings);
		const QString file = settings.language == "pt_PT"
			? QStringLiteral(":/i18n/orbislink_pt_PT.qm")
			: QStringLiteral(":/i18n/orbislink_en.qm");
		if(translator.load(file))
		{
			app.installTranslator(&translator);
			qInfo("Language: %s", qPrintable(file));
		}
		else
		{
			qWarning("Could not load %s; the app stays in English.", qPrintable(file));
		}
	}

	qmlRegisterUncreatableType<QueueModel>("OrbisLink", 1, 0, "QueueModel",
		QStringLiteral("Provided by the controller."));
#ifdef ORBISLINK_HAS_STREAM
	qmlRegisterUncreatableType<VideoBridge>("OrbisLink", 1, 0, "VideoBridge",
		QStringLiteral("Provided by the controller."));
	qmlRegisterUncreatableType<StreamCapture>("OrbisLink", 1, 0, "StreamCapture",
		QStringLiteral("Provided by the controller."));
#endif
	qmlRegisterUncreatableType<FtpModel>("OrbisLink", 1, 0, "FtpModel",
		QStringLiteral("Provided by the controller."));
	qmlRegisterUncreatableType<KlogModel>("OrbisLink", 1, 0, "KlogModel",
		QStringLiteral("Provided by the controller."));

	// Before anything reads the saved queues. The checks and the pictures
	// (any option but --software) open as many as they need.
	OneWindow oneWindow;
	if(std::all_of(arguments.begin() + 1, arguments.end(), [](const QString &option) { return option == QLatin1String("--software"); }))
		switch(oneWindow.start(QString::fromStdString(SettingsStore::defaultDirectory())))
		{
			case OneWindow::Start::First: break;
			case OneWindow::Start::Shown:
				qInfo("OrbisLink is already open: that window was brought to the front.");
				return 0;
			case OneWindow::Start::Silent:
				startup::reportFatal(QCoreApplication::translate("main", "OrbisLink could not start"),
					QCoreApplication::translate("main", "OrbisLink is already open, but it does not answer. Close it, and open it again."));
				return 1;
		}
	QObject::connect(&app, &QCoreApplication::aboutToQuit, &oneWindow, &OneWindow::close);

	// An exception here would kill the process without a trace, and the
	// application would look installed but would not open.
	std::unique_ptr<AppController> controller;
#ifdef ORBISLINK_HAS_STREAM
	AppController::askWho = [](const std::string &address) { return StreamDiscovery::peek(address, 1000).id; };
	provider::setAskConsoleKind([](const std::string &address) {
		const HostInfo info = StreamDiscovery::peek(address, 1000);
		return std::string(!info.found ? "" : info.ps5 ? "ps5" : "ps4");
	});
#endif
	if(selfTestConsoles || selfTestAsk)
		AppController::askWho = consolesselftest::whoAnswers;
	try
	{
		controller = std::make_unique<AppController>();
	}
	catch(const std::exception &error)
	{
		startup::reportFatal(QCoreApplication::translate("main", "OrbisLink could not start"),
			QCoreApplication::translate("main", "Setting up the services failed:\n%1")
				.arg(QString::fromUtf8(error.what())));
		return 1;
	}
	catch(...)
	{
		startup::reportFatal(QCoreApplication::translate("main", "OrbisLink could not start"),
			QCoreApplication::translate("main", "Setting up the services failed (unknown error)."));
		return 1;
	}
	if(!enqueuePaths.isEmpty())
		controller->addPaths(enqueuePaths, 0);
	// The Files tab opened on a folder (--ftp-folder), as if browsed to.
	if(!ftpFolder.isEmpty())
		controller->ftpNavigate(ftpFolder);
	// The same as dropping on "Send over FTP" — into the folder the Files tab
	// has open — after the window is up (the question about names already
	// taken needs it).
	if(!uploadPaths.isEmpty())
		QTimer::singleShot(1500, controller.get(),
			[&controller, uploadPaths]() { controller->addPaths(uploadPaths, 1, controller->ftpPath()); });

	// A long job's end also goes to the system, so it arrives with the
	// window in the background (in front, the window's own notice is
	// enough). Where there are no notifications, the window flashes.
	Notifier notifier;
	QObject::connect(controller.get(), &AppController::jobFinished, &notifier,
		[&notifier](const QString &title, const QString &message, bool error) {
			if(QGuiApplication::applicationState() != Qt::ApplicationActive)
				notifier.show(title, message, error);
		});

	startup::markLaunchStarted();

	// PS1/PS2 discs: found, sent or converted. Made before the engine, so it
	// outlives the interface that reads it when the application closes.
	auto games = std::make_unique<GamesController>(controller.get());
	controller->setSendsPending([games = games.get()](const std::string &console) { return games->willSendTo(console); });
	// The save vault, the same way.
	auto saves = std::make_unique<SavesController>(controller.get());
	// The payloads and plugins of a jailbroken console, the same way.
	auto payloads = std::make_unique<PayloadsController>(controller.get());
	// What is in the console's OrbisLinkFPKG folders, the same way.
	auto consoleLibrary = std::make_unique<LibraryController>(controller.get(), games.get());
	// The games page's library: the console's places and this PC's, as covers.
	auto shelf = std::make_unique<ShelfController>(controller.get(), games.get(), consoleLibrary.get(),
		payloads.get());
	// Cheats and game patches for the games the console has, the same way.
	auto cheats = std::make_unique<CheatsController>(controller.get());
	// The console's screenshots and video clips, the same way.
	auto captures = std::make_unique<CapturesController>(controller.get());
	auto leftovers = std::make_unique<LeftoversController>(controller.get());
	// The console's trophies, the same way.
	auto trophies = std::make_unique<TrophiesController>(controller.get());
	// The console's kernel log, live, for the log window.
	auto klog = std::make_unique<KlogController>(controller.get());
#ifdef ORBISLINK_HAS_STORE
	// The PS5 homebrew store, the same way.
	auto store = std::make_unique<StoreController>(controller.get());
	QObject::connect(store.get(), &StoreController::stateChanged, leftovers.get(),
		[from = store.get(), to = leftovers.get()]() { to->setStoreBusy(!from->working().isEmpty()); });
	controller->setSendsPending([games = games.get(), store = store.get()](const std::string &console) { return games->willSendTo(console) || store->willSendTo(console); });
#endif
	// The phone page (off until turned on in Settings): the queue from a
	// phone on the same network.
	auto webRemote = std::make_unique<WebRemoteController>(controller.get(), games.get(), consoleLibrary.get());
	webRemote->setCoverFinder([shelf = shelf.get()](const std::string &platform, const std::string &titleId,
		const std::atomic<bool> *cancel, std::string *file) { return shelf->coverFile(platform, titleId, cancel, file); });
	// What the window's close asks about, and the PC does not sleep through.
	controller->setOtherWork([&]() {
		QStringList work;
		if(games->converting())
			work << AppController::tr("Converting or unpacking a game");
		for(const QVariant &job : consoleLibrary->jobs())
			if(job.toMap().value(QStringLiteral("state")).toString() == QLatin1String("working"))
				work << AppController::tr("Work on %1").arg(job.toMap().value(QStringLiteral("name")).toString());
		if(saves->working())
			work << AppController::tr("Work on the saves");
		if(captures->working())
			work << AppController::tr("Work on the screenshots and videos");
#ifdef ORBISLINK_HAS_STORE
		if(!store->working().isEmpty())
			work << AppController::tr("Installing an app");
#endif
		if(webRemote->receiving())
			work << AppController::tr("Receiving files from a phone");
		return work;
	});
	StayAwake awake;
	QTimer awakeCheck;
	QObject::connect(&awakeCheck, &QTimer::timeout, controller.get(),
		[&awake, app = controller.get()]() { awake.keep(!app->underWay().isEmpty()); });
	awakeCheck.start(2000);
	app.ending = [app = controller.get()]() { app->endsByItself(); };
#ifndef QT_NO_SESSIONMANAGER
	// The session ends: nothing is asked, and what is unfinished is saved now, as there may be no time after it.
	QObject::connect(&app, &QGuiApplication::commitDataRequest, controller.get(), [&](QSessionManager &) {
		controller->endsByItself();
		games->saveUnfinished(false);
		consoleLibrary->saveUnfinishedCopies(false);
		controller->saveForNextTime();
	}, Qt::DirectConnection);
#endif
	shelf->setRecord(webRemote.get());
	auto nova = std::make_unique<NovaController>(NovaController::Host {
		[app = controller.get()]() -> const Settings & { return app->settings(); },
		[app = controller.get()](const std::function<void(Settings &)> &change) { app->updateSettings(change); },
		nullptr, nullptr, [app = controller.get()](const std::string &address) { return app->mayChangeAt(address); },
		[payloads = payloads.get()](bool take) { return payloads->hold(take); },
		[app = controller.get()](const QString &address) { return app->streamingAddresses().contains(address); } });
#ifdef ORBISLINK_HAS_NOVA
	QObject::connect(controller.get(), &AppController::consoleJobEnded, nova.get(),
		[nova = nova.get()](const QString &address, bool install) { nova->jobEnded(address, install); });
	QObject::connect(nova.get(), &NovaController::setupEnded, controller.get(), &AppController::askNovaAgain);
#endif
	// Filled in once the two Remote Play are there.
	const auto endStreams = std::make_shared<std::function<void(const QString &)>>([](const QString &) {});
	NovaConsoleController::Host consoleHost;
	consoleHost.identity = [nova = nova.get()](const QString &id, const QString &address) { return nova->identityOf(id, address); };
	consoleHost.endStreams = [endStreams](const QString &address) { (*endStreams)(address); };
	consoleHost.atWork = [app = controller.get()](const QString &address, QString *installing) { return app->atWorkAt(address, installing); };
	consoleHost.state = [](const std::string &address) {
#ifdef ORBISLINK_HAS_STREAM
		const HostInfo info = StreamDiscovery::peek(address, 1500);
		return info.state == HostState::Ready ? QStringLiteral("ready") : info.state == HostState::Standby ? QStringLiteral("standby") : QString();
#else
		Q_UNUSED(address)
		return QString();
#endif
	};
	consoleHost.answers = [](const std::string &address, int port) { return tcpProbe(address, static_cast<uint16_t>(port), 1500); };
	auto novaConsole = std::make_unique<NovaConsoleController>(consoleHost);
#ifdef ORBISLINK_HAS_TRANSFER
	// Sending a Remote Play registration to OrbisLinkTV (orbislink-transfer/1).
	auto transfer = std::make_unique<TransferController>(controller.get());
#endif
#ifdef ORBISLINK_HAS_SHADOWMOUNT
	// ShadowMountPlus's page (ORBISLINK_WITH_SHADOWMOUNT, experimental).
	auto shadowMount = std::make_unique<ShadowMountController>(controller.get());
#endif

	std::unique_ptr<PrepareController> prepare; // before the engine: its bindings read it to the end
	QQmlApplicationEngine engine;
	QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
		[](const QUrl &url) {
			startup::reportFatal(QStringLiteral("OrbisLink"),
				QCoreApplication::translate("main", "Could not load the interface (%1).").arg(url.toString()));
			QCoreApplication::exit(1);
		});
	// Game pictures made at the screen's own pixels (CoverArt.qml).
	engine.addImageProvider(QStringLiteral("cover"), new CoverImageProvider);
	// Icon.qml paints instead of using Shape there (its software renderer can crash).
	engine.rootContext()->setContextProperty(QStringLiteral("softwareRendering"),
		QQuickWindow::sceneGraphBackend() == QLatin1String("software")
			|| qEnvironmentVariable("QT_QUICK_BACKEND") == QLatin1String("software"));
	// The Qt the app runs on (OrbitBackground.qml: the soft filter needs 6.5).
	engine.rootContext()->setContextProperty(QStringLiteral("qtRuntimeVersion"), QString::fromLatin1(qVersion()));
	engine.rootContext()->setContextProperty(QStringLiteral("app"), controller.get());
	engine.rootContext()->setContextProperty(QStringLiteral("games"), games.get());
	engine.rootContext()->setContextProperty(QStringLiteral("saves"), saves.get());
	engine.rootContext()->setContextProperty(QStringLiteral("payloads"), payloads.get());
	engine.rootContext()->setContextProperty(QStringLiteral("consoleLibrary"), consoleLibrary.get());
	engine.rootContext()->setContextProperty(QStringLiteral("shelf"), shelf.get());
	engine.rootContext()->setContextProperty(QStringLiteral("cheats"), cheats.get());
	engine.rootContext()->setContextProperty(QStringLiteral("captures"), captures.get());
	engine.rootContext()->setContextProperty(QStringLiteral("leftovers"), leftovers.get());
	engine.rootContext()->setContextProperty(QStringLiteral("trophies"), trophies.get());
	engine.rootContext()->setContextProperty(QStringLiteral("klog"), klog.get());
	engine.rootContext()->setContextProperty(QStringLiteral("webRemote"), webRemote.get());
	engine.rootContext()->setContextProperty(QStringLiteral("nova"), nova.get());
	engine.rootContext()->setContextProperty(QStringLiteral("novaConsole"), novaConsole.get());
#ifdef ORBISLINK_HAS_TRANSFER
	engine.rootContext()->setContextProperty(QStringLiteral("transfer"), transfer.get());
#else
	engine.rootContext()->setContextProperty(QStringLiteral("transfer"), QVariant());
#endif
#ifdef ORBISLINK_HAS_STORE
	engine.rootContext()->setContextProperty(QStringLiteral("store"), store.get());
#else
	engine.rootContext()->setContextProperty(QStringLiteral("store"), QVariant());
#endif
#ifdef ORBISLINK_HAS_SHADOWMOUNT
	engine.rootContext()->setContextProperty(QStringLiteral("shadowMount"), shadowMount.get());
#else
	engine.rootContext()->setContextProperty(QStringLiteral("shadowMount"), QVariant());
#endif

#ifdef ORBISLINK_HAS_STREAM
	// Remote Play is a separate controller. It follows the console in use,
	// except while a session holds its console: then another console can be
	// in use (FTP, the installer and every page move to it) and the picture
	// stays where it is. Once the session lets go, it follows again.
	auto stream = std::make_unique<StreamController>();
	stream->setDemo(demoStream);
	// A second session at once, on another registered console (picked on the
	// stream bar). It never follows the console in use: it is pointed at its
	// console when it connects (connectTo), and stays there.
	auto stream2 = std::make_unique<StreamController>();
	stream2->setDemo(demoStream);
	stream2->applySettings(controller->settings());
	stream2->setDirectConsoles(controller->directConsoles());
	*endStreams = [streams = QList<QPointer<StreamController>> { stream.get(), stream2.get() }](const QString &address) {
		for(const QPointer<StreamController> &one : streams)
			if(one && one->sessionAddress() == address)
				one->stopStream();
	};
	// The consoles the sessions are on, whether any streams (the network
	// work that waits), for the rest of the app.
	// Guarded: on the way out the second controller goes first, and the first
	// can still report.
	auto reportSessions = [&controller, &stream, second = QPointer<StreamController>(stream2.get())]() {
		QStringList held;
		for(StreamController *one : { stream.get(), second.data() })
			if(one && !one->sessionAddress().isEmpty())
				held << one->sessionAddress();
		controller->setStreamingAddresses(held);
		const bool any = stream->streaming() || (second && second->streaming());
		controller->setStreaming(any);
		controller->setStreamBusy(any);
	};
	auto followConsoleInUse = [&controller, &stream]() {
		stream->setConsoleInUse(controller->consoleAddress());
		if(!stream->holdsConsole())
			stream->setAddress(controller->consoleAddress());
		// Held: the indicator in the top bar says what Remote Play knows of
		// the console in use — nothing of another, its own when it is the
		// session's.
		else if(stream->address() != controller->consoleAddress())
			controller->reportRemotePlayState(QStringLiteral("unknown"), QString());
		else
			controller->reportRemotePlayState(
				stream->directReachable() ? QStringLiteral("direct") : stream->consoleState(), stream->runningApp());
		stream->applySettings(controller->settings());
		stream->setDirectConsoles(controller->directConsoles());
	};
	followConsoleInUse();
	QObject::connect(controller.get(), &AppController::settingsChanged, stream.get(), followConsoleInUse);
	QObject::connect(controller.get(), &AppController::settingsChanged, stream2.get(), [&controller, &stream2]() {
		stream2->applySettings(controller->settings());
		stream2->setDirectConsoles(controller->directConsoles());
	});
	// Queued: the hold can lapse for a moment in the middle of a step (the
	// one-click connect clears its stage just before it starts the session);
	// by the time this runs that step is over, and only a real end of the
	// hold moves Remote Play back to the console in use.
	QObject::connect(stream.get(), &StreamController::sessionAddressChanged, stream.get(),
		[&controller, &stream, followConsoleInUse, reportSessions]() {
			reportSessions();
			if(!stream->holdsConsole() && stream->address() != controller->consoleAddress())
				followConsoleInUse();
		},
		Qt::QueuedConnection);
	QObject::connect(stream2.get(), &StreamController::sessionAddressChanged, stream2.get(), reportSessions,
		Qt::QueuedConnection);
	QObject::connect(stream2.get(), &StreamController::sessionChanged, stream2.get(), reportSessions);
	QObject::connect(stream2.get(), &StreamController::directConnectionWorked, controller.get(),
		&AppController::rememberDirectConsole);
	QObject::connect(stream2.get(), &StreamController::notify, controller.get(), &AppController::notify);
	QObject::connect(stream2.get(), &StreamController::consoleIdentified, controller.get(),
		&AppController::rememberConsoleType);
	QObject::connect(stream2.get(), &StreamController::accountIdAccepted, controller.get(),
		&AppController::rememberAccountId);
	// What its console answers is kept with that console, as for the first.
	QObject::connect(stream2.get(), &StreamController::consoleChanged, controller.get(), [&controller, &stream2]() {
		controller->reportConsoleFirmware(stream2->hostAddress(), stream2->systemVersion());
		const QString state = stream2->consoleState();
		if(state == QLatin1String("ready") || state == QLatin1String("standby"))
			controller->rememberConsoleType(stream2->address(), stream2->consolePs5(), stream2->hostId());
	});
	// A console that never answers the search but took a direct connection
	// is remembered as such: its card and the top bar stop calling it
	// "not responding".
	QObject::connect(stream.get(), &StreamController::directConnectionWorked, controller.get(),
		&AppController::rememberDirectConsole);
	// The keys edited in the map window are kept in the settings; the new
	// map comes back to the stream through settingsChanged above.
	QObject::connect(stream.get(), &StreamController::keyBindingsEdited, controller.get(),
		[&controller](const std::map<std::string, int> &bindings) {
			controller->saveKeyBindings(bindings);
		});
	QObject::connect(stream.get(), &StreamController::padBindingsEdited, controller.get(),
		[&controller](const std::map<std::string, std::string> &bindings) {
			controller->savePadBindings(bindings);
		});
	// The "Remote Play" indicator in the top bar shows what the console
	// answered to discovery, instead of staying grey forever.
	// Only for the console in use: while a session holds another, what
	// Remote Play hears is that one's.
	QObject::connect(stream.get(), &StreamController::consoleChanged, controller.get(),
		[&controller, &stream]() {
			if(stream->address() == controller->consoleAddress())
				controller->reportRemotePlayState(
					stream->directReachable() ? QStringLiteral("direct") : stream->consoleState(), stream->runningApp());
			controller->reportConsoleFirmware(stream->hostAddress(), stream->systemVersion());
		});
	// Whether a session is on, for the work that waits for it to end.
	QObject::connect(stream.get(), &StreamController::sessionChanged, controller.get(), reportSessions);
	// Stream notifications appear in the same bar as the others.
	QObject::connect(stream.get(), &StreamController::notify, controller.get(),
		&AppController::notify);
	// Following a console the router gave another address: Remote Play's
	// search of the network says which consoles answer where (host-ids);
	// one-click connect asks for it when the console does not answer; and
	// nothing is searched while a session streams.
	controller->setNetworkSearch([]() {
		std::vector<Sighting> sightings;
		for(const HostInfo &host : StreamDiscovery::scan(2400))
			sightings.push_back({ host.address, host.id });
		return sightings;
	});
	stream->setLocator([ptr = controller.get()](const QString &address,
		std::function<void(const QString &)> done) {
		ptr->findMovedConsoles({ address }, true,
			[done](const QString &, const QString &newAddress) { done(newAddress); });
	});
	// A console registered without ever answering discovery: its kind and
	// host-id are kept, so its registration is found again.
	QObject::connect(stream.get(), &StreamController::consoleIdentified, controller.get(),
		&AppController::rememberConsoleType);
	// The Account ID the console accepted is kept in the settings.
	QObject::connect(stream.get(), &StreamController::accountIdAccepted, controller.get(),
		&AppController::rememberAccountId);
	// Diagnostics can now answer "the sound dies here" instead of leaving
	// the question open.
	controller->setAudioProbe([ptr = stream.get()]() { return ptr->audioPipeline(); });
	controller->setVideoProbe([ptr = stream.get()]() { return ptr->videoSummary(); });
	prepare = std::make_unique<PrepareController>(prepareHost(controller.get(), nova.get(), stream.get()));
	QObject::connect(stream.get(), &StreamController::registrationEnded, prepare.get(), &PrepareController::registrationEnded);
	QObject::connect(stream.get(), &StreamController::registrationChanged, prepare.get(), &PrepareController::refresh);
	QObject::connect(stream.get(), &StreamController::consoleChanged, prepare.get(), &PrepareController::refresh);
	engine.rootContext()->setContextProperty(QStringLiteral("stream"), stream.get());
	engine.rootContext()->setContextProperty(QStringLiteral("stream2"), stream2.get());
	engine.rootContext()->setContextProperty(QStringLiteral("streamBuiltIn"), true);
#else
	prepare = std::make_unique<PrepareController>(prepareHost(controller.get(), nova.get(), nullptr));
	engine.rootContext()->setContextProperty(QStringLiteral("stream"), QVariant());
	engine.rootContext()->setContextProperty(QStringLiteral("stream2"), QVariant());
	engine.rootContext()->setContextProperty(QStringLiteral("streamBuiltIn"), false);
#endif
	for(const auto what : { &AppController::settingsChanged, &AppController::statusChanged, &AppController::ftpReachableChanged,
			&AppController::consoleFirmwareChanged })
		QObject::connect(controller.get(), what, prepare.get(), &PrepareController::refresh);
	QObject::connect(nova.get(), &NovaController::changed, prepare.get(), &PrepareController::refresh);
	engine.rootContext()->setContextProperty(QStringLiteral("prepare"), prepare.get());
	engine.rootContext()->setContextProperty(QStringLiteral("demoOverlay"), demoOverlay);
	engine.rootContext()->setContextProperty(QStringLiteral("demoTab"), demoTab);
	engine.rootContext()->setContextProperty(QStringLiteral("demoGames"), demoGames);
	engine.rootContext()->setContextProperty(QStringLiteral("demoView"), demoView);
	engine.rootContext()->setContextProperty(QStringLiteral("demoSection"), demoSection);
	engine.rootContext()->setContextProperty(QStringLiteral("demoSettings"), demoSettings);
	engine.rootContext()->setContextProperty(QStringLiteral("demoSettingsSection"), demoSettingsSection);
	engine.rootContext()->setContextProperty(QStringLiteral("demoMenu"), demoMenu);
	engine.rootContext()->setContextProperty(QStringLiteral("demoRegister"), demoRegister);
	engine.rootContext()->setContextProperty(QStringLiteral("demoKeys"), demoKeys);
	engine.rootContext()->setContextProperty(QStringLiteral("demoLog"), demoLog);
	engine.rootContext()->setContextProperty(QStringLiteral("demoFullscreen"), demoFullscreen);
	engine.rootContext()->setContextProperty(QStringLiteral("demoWizard"), demoWizard);
	engine.rootContext()->setContextProperty(QStringLiteral("demoUpdate"), demoUpdate);
	engine.rootContext()->setContextProperty(QStringLiteral("demoSiblingTip"), demoSiblingTip);
	engine.rootContext()->setContextProperty(QStringLiteral("demoTheme"), demoTheme);
	// For working on the interface: ORBISLINK_QML_DIR (the qml/orbislink
	// folder) loads it from there instead of the copy built into the program,
	// so a change shows on the next start without building again.
	const QString qmlDir = qEnvironmentVariable("ORBISLINK_QML_DIR");
	engine.load(qmlDir.isEmpty() ? QUrl(QStringLiteral("qrc:/qml/Main.qml"))
	                             : QUrl::fromLocalFile(qmlDir + QStringLiteral("/Main.qml")));
	if(engine.rootObjects().isEmpty())
	{
		startup::reportFatal(QStringLiteral("OrbisLink"),
			QCoreApplication::translate("main", "The interface was never created."));
		return 1;
	}

	auto *drawn = new QAtomicInt(0);
	bool withoutWindow = false; // it was said that it could not open
	auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
	if(window)
	{
		notifier.setWindow(window);
		// The title bar belongs to the system. Without this, on Windows, a
		// white strip appears on top of a dark application. QML calls this
		// when the theme changes.
		auto *chrome = new WindowChrome(window, window);
		engine.rootContext()->setContextProperty(QStringLiteral("chrome"), chrome);
		QMetaObject::invokeMethod(window, "applyTheme", Qt::QueuedConnection);
		// When the first frame appears, startup went well (once: the frames
		// after it, sixty a second, have nothing to mark).
		QObject::connect(window, &QQuickWindow::frameSwapped, &app, [drawn]() {
			if(drawn->fetchAndStoreRelaxed(1) != 0)
				return;
			startup::markLaunchSucceeded();
		});

		oneWindow.setOnAsked([window, drawn, &withoutWindow]() {
			if(drawn->loadRelaxed() == 0)
			{
				// Still opening: asked again in a moment. If it could not, it makes room for the next one, which may be the
				// compatibility mode it told of.
				if(withoutWindow)
				{
					qInfo("Opened again: this one never had a window, and closes.");
					QCoreApplication::quit();
				}
				return false;
			}
			qInfo("Opened again: this window comes to the front.");
			window->setWindowStates(window->windowStates() & ~Qt::WindowMinimized);
			window->show();
			window->raise();
			window->requestActivate();
			return true;
		});

		// Running elevated kills drag and drop, and Windows tells nobody.
		// Better for the application to say so than for the person to think
		// the feature disappeared.
		const QString elevationNotice = WindowChrome::elevationWarning();
		if(!elevationNotice.isEmpty())
		{
			logWarning("Running with administrator privileges: drag and drop will not "
					   "work.");
			QTimer::singleShot(1200, controller.get(), [ptr = controller.get(), elevationNotice]() {
				emit ptr->notify(QCoreApplication::translate("main", "Drag and drop"),
					elevationNotice, true);
			});
		}

		// If the rendering engine fails, say why instead of dying silently.
		QObject::connect(window, &QQuickWindow::sceneGraphError, &app,
			[forceSoftware, &withoutWindow](QQuickWindow::SceneGraphError, const QString &message) {
				withoutWindow = true;
				const QString hint = forceSoftware
					? QCoreApplication::translate("main", "It was already in software mode.")
					: QCoreApplication::translate("main",
						  "Try the \"OrbisLink (compatibility mode)\" shortcut, or run it "
						  "with the --software option.");
				startup::reportFatal(QCoreApplication::translate("main", "OrbisLink — graphics error"),
					message + QStringLiteral("\n\n") + hint, false);
			});
	}

	// If after a few seconds nothing was drawn, say why and where to
	// find the log.
	if(screenshotPath.isEmpty())
	{
		QTimer::singleShot(9000, &app, [drawn, forceSoftware, &withoutWindow]() {
			if(drawn->loadRelaxed() != 0 || withoutWindow)
				return;
			withoutWindow = true;
			QString reason = startup::windowCreationFailed()
				? QCoreApplication::translate("main", "Windows refused to create the window.")
				: QCoreApplication::translate("main", "The window was created but nothing was ever drawn.");
			if(!forceSoftware)
				reason += QStringLiteral("\n\n") + QCoreApplication::translate("main",
					"Try the \"OrbisLink (compatibility mode)\" shortcut, or run it with the "
					"--software option.");
			startup::reportFatal(QCoreApplication::translate("main", "OrbisLink could not open"), reason, false);
		});
	}

	// Update check at startup, when enabled in the settings. Silent when
	// there is nothing new: it only interrupts to say there is a new
	// version. Waits a few seconds so as not to compete with the window
	// startup or the first service check.
	if(controller->settings().checkForUpdates && screenshotPath.isEmpty() && !printDiagnostics
		&& !selfTestDrag && !selfTestSiblingTip && !selfTestForget && !selfTestConfirm && selfTestLayout.isEmpty()
		&& !selfTestLayoutRules
		&& !selfTestFocus && !selfTestThemes)
	{
		QTimer::singleShot(6000, &app, [&controller]() {
			controller->checkForUpdatesNow(true);
		});
	}

	// Writes the diagnostics to standard output and quits. Useful to get
	// the report without exporting it through the window.
	if(printDiagnostics)
	{
		QTimer::singleShot(2500, &app, [&controller, &engine]() {
			const QString report = Diagnostics::report(controller.get());
			fputs(report.toUtf8().constData(), stdout);
			// Whether the window offers "Send the registration to a TV…"
			// (ORBISLINK_WITH_TRANSFER); tests/CMakeLists.txt checks this line.
			int items = 0;
			bool offered = false;
			for(QObject *root : engine.rootObjects())
				for(QObject *item : root->findChildren<QObject *>(QStringLiteral("sendToTvItem")))
				{
					++items;
					offered = offered || item->property("offered").toBool();
				}
			fputs(items == 0 ? "Send the registration to a TV: menu item missing\n"
				  : offered  ? "Send the registration to a TV: offered\n"
							 : "Send the registration to a TV: not in this build\n",
				stdout);
			// Connect NOVA (ORBISLINK_WITH_NOVA, experimental); tests/CMakeLists.txt checks this line.
			fputs(NovaController::built() ? "Connect NOVA: offered\n" : "Connect NOVA: not in this build\n", stdout);
			// The console's environment in "Health and safety" (ORBISLINK_WITH_CONSOLE_ENV).
			fputs(AppController::consoleEnvBuilt() ? "Console environment: offered\n"
												   : "Console environment: not in this build\n",
				stdout);
			// ShadowMountPlus's page (ORBISLINK_WITH_SHADOWMOUNT, experimental).
#ifdef ORBISLINK_HAS_SHADOWMOUNT
			fputs("ShadowMountPlus page: offered\n", stdout);
#else
			fputs("ShadowMountPlus page: not in this build\n", stdout);
#endif
			// Titan Core, the kstuffs, etaHEN and nexHEN from their authors' releases (ORBISLINK_WITH_PAYLOAD_FETCH).
#ifdef ORBISLINK_HAS_PAYLOAD_FETCH
			QStringList tools;
			for(const payloads::OfficialTool *tool : payloads::kOfficialTools)
				tools << QString::fromLatin1(tool->name);
			fprintf(stdout, "Payloads from their authors' releases: offered (%s)\n", qUtf8Printable(tools.join(QStringLiteral(", "))));
#else
			fputs("Payloads from their authors' releases: not in this build\n", stdout);
#endif
			// The console picker opened: no item may be cut short
			// (tests/CMakeLists.txt checks this line, in English and Portuguese).
			QObject *picker = nullptr;
			for(QObject *root : engine.rootObjects())
				if(!picker)
					picker = root->findChild<QObject *>(QStringLiteral("consolePicker"));
			if(!picker)
			{
				fputs("Console menu: missing\n", stdout);
				QCoreApplication::quit();
				return;
			}
			QMetaObject::invokeMethod(picker, "open");
			QTimer::singleShot(500, picker, [picker]() {
				QStringList cut;
				for(QObject *item : picker->findChildren<QObject *>())
					if(item->property("truncated").toBool() && item->property("visible").toBool())
						cut << item->property("text").toString();
				cut.removeDuplicates();
				const QString line = cut.isEmpty() ? QStringLiteral("Console menu: every item whole\n")
					: QStringLiteral("Console menu: cut: %1\n").arg(cut.join(QStringLiteral(" | ")));
				fputs(line.toUtf8().constData(), stdout);
				QCoreApplication::quit();
			});
		});
	}

	// The main screens checked for controls that outgrow their cards, cut
	// text and odd sizes (layout_report.h).
	if(!selfTestLayout.isEmpty())
	{
		QTimer::singleShot(3000, &app, [&engine, selfTestLayout]() {
			const int faults = layoutreport::run(engine, selfTestLayout);
			QCoreApplication::exit(faults > 0 ? 1 : 0);
		});
	}

	// Each rule of the layout check against a broken and a correct fixture.
	if(selfTestLayoutRules)
	{
		QTimer::singleShot(1000, &app, [&engine]() {
			QCoreApplication::exit(layoutreport::selfTestRules(engine) > 0 ? 1 : 0);
		});
	}

	// The keyboard alone, and the five themes switched live (design_selftest.h).
	if(selfTestFocus || selfTestThemes)
	{
		QTimer::singleShot(3000, &app, [&engine, selfTestFocus]() {
			const int faults = selfTestFocus ? designselftest::focus(engine) : designselftest::themes(engine);
			QCoreApplication::exit(faults > 0 ? 1 : 0);
		});
	}

	// The question before a removal, clicked through (confirm_selftest.h).
	if(selfTestConfirm)
	{
		QTimer::singleShot(2500, &app, [&engine]() {
			confirmselftest::run(engine);
			QCoreApplication::quit();
		});
	}

#ifdef ORBISLINK_HAS_SHADOWMOUNT
	// ShadowMountPlus's page against a made-up console (shadowmount_selftest.h).
	if(selfTestShadowMount)
	{
		QTimer::singleShot(2500, &app, [&engine, &shadowMount]() {
			shadowmountselftest::run(engine, *shadowMount);
			QCoreApplication::quit();
		});
	}
#else
	if(selfTestShadowMount)
	{
		fputs("ShadowMountPlus page: not in this build\n", stdout);
		return 1;
	}
#endif

	// What the pages read about the consoles' jailbreaks, a JSON line each
	// time it changes, until it is ended (tests/integration/run_jailbreak.py).
	if(selfTestConsoles)
	{
		controller->setNetworkSearch(consolesselftest::everyoneWhoAnswers);
		consolesselftest::run(*controller, *consoleLibrary, *store);
	}
	// Each line of stdin is an expression as a page would write it ("payloads.refresh()", with `window` for the window);
	// its value comes back as a line of JSON (tests/integration/run_enablers.py).
	if(selfTestAsk)
	{
		const auto said = [](const QString &message, bool error) {
			puts(QJsonDocument(QJsonObject { { QStringLiteral("said"), message }, { QStringLiteral("error"), error } })
					 .toJson(QJsonDocument::Compact).constData());
			fflush(stdout);
		};
		QObject::connect(payloads.get(), &PayloadsController::finished, &app, said);
		QObject::connect(cheats.get(), &CheatsController::finished, &app, said);
		QObject::connect(shelf.get(), &ShelfController::notice, &app, said);
		std::thread([&engine, &app]() {
			for(std::string line; std::getline(std::cin, line);)
				QMetaObject::invokeMethod(&app, [&engine, text = QString::fromStdString(line)]() {
					engine.rootContext()->setContextProperty(QStringLiteral("window"), engine.rootObjects().value(0));
					QQmlExpression asked(engine.rootContext(), nullptr, QStringLiteral("JSON.stringify([") + text + QStringLiteral("])"));
					const QByteArray answer = asked.evaluate().toString().toUtf8();
					puts(asked.hasError() ? qPrintable(asked.error().toString()) : answer.constData());
					fflush(stdout);
				}, Qt::QueuedConnection);
			QMetaObject::invokeMethod(&app, []() { QCoreApplication::exit(0); }, Qt::QueuedConnection);
		}).detach();
	}
	if(selfTestJailbreak)
	{
		const auto print = [&controller, &engine, last = QByteArray()]() mutable {
			// Closed, the queue's panel has no height, and its text is not the one shown.
			if(!engine.rootObjects().isEmpty())
				engine.rootObjects().constFirst()->setProperty("panelVisible", true);
			QJsonObject klog;
			const QVariantMap details = controller->consoleStatusDetails();
			for(const QVariant &entry : details.value(QStringLiteral("providers")).toList())
			{
				const QVariantMap provider = entry.toMap();
				for(const QVariant &item : provider.value(QStringLiteral("capabilities")).toList())
					if(provider.value(QStringLiteral("present")).toBool()
						&& item.toMap().value(QStringLiteral("id")) == QLatin1String("klog"))
						klog[provider.value(QStringLiteral("id")).toString()]
							= item.toMap().value(QStringLiteral("support")).toString();
			}
			const auto shown = [&engine](const QString &name) {
				const QObject *text = engine.rootObjects().isEmpty() ? nullptr
					: engine.rootObjects().constFirst()->findChild<QObject *>(name);
				return text ? text->property("text").toString() : QString();
			};
			const QJsonObject state { { QStringLiteral("ftp"), QJsonObject::fromVariantMap(controller->ftpReachable()) },
				{ QStringLiteral("jailbreaks"), QJsonObject::fromVariantMap(controller->jailbreaks()) },
				{ QStringLiteral("versions"), QJsonObject::fromVariantMap(controller->henVersions()) },
				{ QStringLiteral("notes"), QJsonObject::fromVariantMap(controller->jailbreakNotes()) },
				{ QStringLiteral("installer"), details.value(QStringLiteral("installVia")).toMap().value(QStringLiteral("id")).toString() },
				{ QStringLiteral("ways"), controller->installerWays() },
				{ QStringLiteral("hint"), controller->installerHint() },
				{ QStringLiteral("queue"), shown(QStringLiteral("queueNotice")) },
				{ QStringLiteral("probe"), shown(QStringLiteral("probeText")) },
				{ QStringLiteral("klog"), klog } };
			const QByteArray line = QJsonDocument(state).toJson(QJsonDocument::Compact);
			if(line == last)
				return;
			last = line;
			puts(line.constData());
			fflush(stdout);
		};
		auto *watch = new QTimer(&app);
		QObject::connect(watch, &QTimer::timeout, &app, print);
		watch->start(250);
	}

	// The card about OrbisLink TV, clicked through (sibling_tip_selftest.h).
	if(selfTestSiblingTip)
	{
		QTimer::singleShot(2500, &app, [&engine]() {
			siblingtipselftest::run(engine);
			QCoreApplication::quit();
		});
	}

	// Forgetting a console from its card, with Undo (forget_selftest.h).
	if(selfTestForget)
	{
		QTimer::singleShot(2500, &app, [&engine]() {
			forgetselftest::run(engine);
			QCoreApplication::quit();
		});
	}

	// Automatic drag test: the window opens, a fake file is dragged over
	// it and the overlay is checked not to flicker.
	if(selfTestDrag && window)
	{
		QTimer::singleShot(1500, &app, [window]() {
			dragselftest::run(window, [](int closedMidway, const QString &report) {
				if(closedMidway == 0)
				{
					qInfo("selftest-drag: PASSED — %s", qPrintable(report));
					QCoreApplication::exit(0);
				}
				else
				{
					qWarning("selftest-drag: FAILED — the overlay closed %d time(s) during the "
							 "drag: %s", closedMidway, qPrintable(report));
					QCoreApplication::exit(1);
				}
			});
		});
	}

	if(!screenshotPath.isEmpty())
	{
		QTimer::singleShot(screenshotDelayMs, &app, [&engine, screenshotPath, layoutReportPath]() {
			auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
			if(window)
			{
				const QImage image = window->grabWindow();
				if(!image.isNull() && image.save(screenshotPath))
					qInfo("Screenshot saved to %s", qPrintable(screenshotPath));
				else
					qWarning("Could not save the screenshot.");
				if(!layoutReportPath.isEmpty() && !layoutreport::write(window, layoutReportPath))
					qWarning("Could not write the layout report.");
			}
			QCoreApplication::quit();
		});
	}

	int code = 1;
	try
	{
		code = app.exec();
	}
	catch(const std::exception &error)
	{
		startup::reportFatal(QCoreApplication::translate("main", "OrbisLink ended with an error"),
			QString::fromUtf8(error.what()));
	}
	// What is under way is put in order on each console before this process ends, and one that no longer answers would keep it,
	// without a window, and with it the next start (OneWindow), for minutes: all is saved first, and it has ten seconds.
	games->saveUnfinished();
	consoleLibrary->saveUnfinishedCopies();
	controller->saveForNextTime();
	std::thread([code]() {
		std::this_thread::sleep_for(std::chrono::seconds(10)); // less than the next start waits
		std::_Exit(code);
	}).detach();
	return code;
}
