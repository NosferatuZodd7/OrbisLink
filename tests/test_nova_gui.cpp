// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The whole window with a made-up console on 127.0.0.1: an FTP server and, on
// NOVA's own port, the SDK's mock Bridge. A file really sent puts one fixed
// sentence on its screen, with no name in it.
#include "test_support.h"

#include "fake_ftp_server.h"
#include "fake_http_server.h"
#include "orbislink/nova/nova_credentials.h"
#include "orbislink/nova/nova_link.h"
#include "orbislink/providers/nova_probe.h"
#include "orbislink/settings/settings_store.h"

#include <nova/mock_bridge.hpp>

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>

#include <chrono>
#include <mutex>
#include <thread>

using namespace orbislink;

namespace {

struct Console
{
	std::mutex mutex;
	std::vector<std::string> shown;
	std::string log;
	test::FakeFtpServer ftp;
	std::unique_ptr<nova::mock::MockBridge> bridge;
	QTemporaryDir home;
	Settings settings;

	explicit Console(bool codeOnScreen = false)
	{
		nova::mock::MockBridgeConfig config;
		if(codeOnScreen)
		{
			config.output_closed = true;
			config.on_screen_code = [](const std::string &, const std::string &, const std::vector<std::string> &) {};
		}
		config.fixtures_dir = NOVA_SDK_FIXTURES;
		config.rate_limits = false; // the pages are measured twice in a minute
		config.on_notice = [this](const std::string &text) {
			std::lock_guard<std::mutex> lock(mutex);
			shown.push_back(text);
		};
		config.log = [this](const std::string &line) {
			std::lock_guard<std::mutex> lock(mutex);
			log += line + "\n";
		};
		bridge = std::make_unique<nova::mock::MockBridge>(config);
		if(!bridge->listen("127.0.0.1", kNovaBridgePort))
			orbislink_test::failCheck("NOVA's port is free on 127.0.0.1", __FILE__, __LINE__, "");
		nova::ScopeSet scopes = nova::protocol::default_scopes(nova::ClientKind::Desktop);
		scopes.add(nova::Scope::NotifyConsole);
		const nova::DeviceCredentials made = bridge->add_device("OrbisLink", nova::ClientKind::Desktop, scopes);
		NovaDeviceCredential credential;
		credential.address = "127.0.0.1";
		credential.deviceId = made.device_id;
		credential.deviceSecret = made.device_secret;
		credential.clientName = "OrbisLink";
		credential.grantedScopes = scopes.to_strings();
		const QString folder = home.filePath("config/orbislink");
		CHECK(QDir().mkpath(folder));
		CHECK(NovaCredentialStore((folder + "/nova-devices.json").toStdString()).save(credential));

		ftp.makeFolder("/data/GoldHEN");
		ftp.makeFolder("/data/pkg");
		CHECK(ftp.start());
		ConsoleEntry console;
		console.name = "Sala PS4";
		console.address = "127.0.0.1";
		console.type = "ps4";
		console.novaNotices = true;
		settings.consoles = { console };
		settings.consoleAddress = console.address;
		settings.consoleName = console.name;
		settings.ftpPort = ftp.port();
		settings.firstRunDone = true;
		settings.checkForUpdates = false;
	}

	void start(QProcess &app, const QStringList &arguments)
	{
		QFile file(home.filePath("config/orbislink/settings.json"));
		CHECK(file.open(QIODevice::WriteOnly) && file.write(settings.toJson().c_str()) > 0);
		file.close();
		QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
		environment.insert("HOME", home.path());
		environment.insert("XDG_CONFIG_HOME", home.filePath("config"));
		environment.insert("QT_QPA_PLATFORM", "offscreen");
		app.setProcessEnvironment(environment);
		app.setProcessChannelMode(QProcess::MergedChannels);
		app.start(ORBISLINK_GUI, QStringList { "--software" } + arguments);
	}
	// The app with these arguments; what it printed.
	QByteArray run(const QStringList &arguments, const std::function<bool()> &done, int timeoutMs)
	{
		QProcess app;
		start(app, arguments);
		QByteArray said;
		for(int waited = 0; waited < timeoutMs && !done() && !app.waitForFinished(100); waited += 100)
			said += app.readAll();
		// The rest of what it would send, had it more to say.
		if(app.state() != QProcess::NotRunning && !app.waitForFinished(1500))
		{
			app.kill();
			app.waitForFinished();
		}
		return said + app.readAll();
	}
	// The window is asked this, again and again, until it answers that; its last answer.
	QByteArray asks(const QByteArray &expression, const QByteArray &answer, int timeoutMs)
	{
		QProcess app;
		start(app, { "--selftest-ask" });
		QByteArray said, last;
		QElapsedTimer waited;
		for(waited.start(); waited.elapsed() < timeoutMs && last != answer && app.state() != QProcess::NotRunning;)
		{
			app.write(expression + "\n");
			app.waitForReadyRead(500);
			std::this_thread::sleep_for(std::chrono::milliseconds(200));
			for(said += app.readAll(); said.contains('\n'); said.remove(0, said.indexOf('\n') + 1))
				if(said.startsWith('['))
					last = said.left(said.indexOf('\n')).trimmed();
		}
		app.kill();
		app.waitForFinished();
		return last;
	}
	std::vector<std::string> notices()
	{
		std::lock_guard<std::mutex> lock(mutex);
		return shown;
	}
};

} // namespace

ORBISLINK_TEST(a_sent_file_puts_one_fixed_sentence_on_the_screen_and_no_name)
{
	Console console;
	console.settings.streamAccountId = "ExampleAccount=";
	console.settings.language = "pt_PT";
	const QString file = console.home.filePath("Jogo de Exemplo CUSA00001.pkg");
	QFile game(file);
	CHECK(game.open(QIODevice::WriteOnly) && game.write(QByteArray(4096, 'x')) == 4096);
	game.close();

	const QByteArray said = console.run({ "--enqueue-ftp", file }, [&]() { return !console.notices().empty(); }, 60000);
	if(console.notices().empty())
		std::printf("%s\n", said.constData());
	const std::vector<std::string> files = console.ftp.under("/data/pkg");
	CHECK_EQ(files.size(), size_t(1));
	CHECK(files[0].find("CUSA00001") != std::string::npos);
	CHECK(console.notices() == std::vector<std::string>({ "NOVA (OrbisLink): Transferência terminada." }));
	std::lock_guard<std::mutex> lock(console.mutex);
	// Nor in anything else the Bridge knows of this PC (its own address is in its first line).
	for(const char *name : { "Jogo", "CUSA00001", ".pkg", "Sala", "ExampleAccount" })
		CHECK(console.log.find(name) == std::string::npos);
}

// NOVA's page in the real window: logged in by itself, connected, with the disks the Bridge says.
ORBISLINK_TEST(the_page_shows_the_nova_that_answers)
{
	Console console;
	const QByteArray said = console.run({ "--selftest-layout", "size=1280x800,win:nova-live,size=900x480,win:nova-live" },
		[]() { return false; }, 60000);
	if(!said.contains("Layout: every page measured") || said.contains("fault(s)"))
		std::printf("%s\n", said.constData());
	CHECK(said.contains("Layout win:nova-live 1280x800: clean") && said.contains("Layout win:nova-live 900x480: clean"));
	std::lock_guard<std::mutex> lock(console.mutex);
	CHECK(console.log.find("login ok") != std::string::npos);
}

// Only GoldHEN's folder is there, left from before; NOVA sees what runs.
ORBISLINK_TEST(the_window_names_the_jailbreak_nova_sees_and_warns_of_two)
{
	Console console;
	const QByteArray asked = "[app.jailbreaks[app.consoleAddress], app.jailbreakNotes[app.consoleAddress]]";
	QByteArray wanted = "[[\"nexHEN\",\"\"]]";
	CHECK_EQ(console.asks(asked, wanted, 60000).toStdString(), wanted.toStdString());
	console.bridge->set_enablers({ { "running", { { "nexhen", "yes" }, { "etahen", "yes" } } } });
	wanted = "[[\"HEN\",\"Running at the same time: etaHEN, nexHEN. They can get in each other's way: restart the console and start only one.\"]]";
	CHECK_EQ(console.asks(asked, wanted, 60000).toStdString(), wanted.toStdString());
	// With its FTP off too, where nothing else says it.
	console.settings.ftpPort = orbislink::test::closedPort();
	CHECK_EQ(console.asks(asked, wanted, 60000).toStdString(), wanted.toStdString());
}

// nexHEN over another enabler may lock the console up, and one with its FTP and its installer off answers nowhere.
ORBISLINK_TEST(nexhen_is_not_sent_over_what_only_nova_sees)
{
	Console console;
	console.settings.consoles.front().type = "ps5";
	console.settings.ftpPort = orbislink::test::closedPort();
	console.bridge->set_enablers({ { "running", { { "nexhen", "no" }, { "etahen", "yes" } } } });
	const QString file = console.home.filePath("nexHEN-PS5_v1.50.elf");
	QFile payload(file);
	CHECK(payload.open(QIODevice::WriteOnly) && payload.write("\x7f" "ELF nexHEN") > 0);
	payload.close();
	const QByteArray once = "payloads.busy || payloads.output.length > 0 || payloads.sendFromPc('" + file.toUtf8() + "', 1)";
	const QByteArray asked = "[app.jailbreaks[app.consoleAddress] === 'etaHEN' && ((" + once + "), "
		"payloads.output.join(' ').indexOf('etaHEN already runs on this console') > 0)]";
	CHECK_EQ(console.asks(asked, "[[true]]", 60000).toStdString(), std::string("[[true]]"));
}

// A NOVA this PC is not paired with: "Pair" asks for its code, on the console's screen or in another tool's output.
ORBISLINK_TEST(the_window_where_the_code_is_typed_fits)
{
	for(const bool onScreen : { true, false })
		for(const char *language : { "en", "pt_PT" })
		{
			Console console(onScreen);
			console.settings.language = language;
			CHECK(QFile::remove(console.home.filePath("config/orbislink/nova-devices.json")));
			const QByteArray said = console.run({ "--selftest-layout", "size=1280x800,win:nova-code,size=900x480,win:nova-code" },
				[]() { return false; }, 60000);
			if(!said.contains("Layout: every page measured") || said.contains("fault(s)"))
				std::printf("%s\n", said.constData());
			CHECK(said.contains("Layout win:nova-code 1280x800: clean") && said.contains("Layout win:nova-code 900x480: clean"));
		}
}

int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	return orbislink_test::runAll();
}
