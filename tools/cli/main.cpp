// SPDX-License-Identifier: AGPL-3.0-or-later
//
// orbislink-cli — access to the OrbisLink core without a graphical interface.
// Used for development, diagnostics and the integration tests against the
// mock console (tools/mock-console).

#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/console/activator_safety.h"
#include "orbislink/console/console_manager.h"
#include "orbislink/ftp/ftp_client.h"
#include "orbislink/ftp/remote_move.h"
#include "orbislink/http/local_http_server.h"
#include "orbislink/net/net_utils.h"
#ifdef ORBISLINK_HAS_NOVA
#include "orbislink/nova/nova_link.h"
#endif
#include "orbislink/pkg/pkg_inspector.h"
#include "orbislink/pkg/pkg_parts.h"
#include "orbislink/providers/provider_router.h"
#include "orbislink/queue/install_queue.h"
#include "orbislink/settings/settings_store.h"

#include <chrono>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

using namespace orbislink;

namespace {

struct Options
{
	std::map<std::string, std::string> values;
	std::vector<std::string> positional;

	std::string get(const std::string &key, const std::string &fallback = std::string()) const
	{
		auto it = values.find(key);
		return it == values.end() ? fallback : it->second;
	}
	bool has(const std::string &key) const { return values.find(key) != values.end(); }
	int getInt(const std::string &key, int fallback) const
	{
		auto it = values.find(key);
		if(it == values.end())
			return fallback;
		try { return std::stoi(it->second); }
		catch(...) { return fallback; }
	}
};

Options parseOptions(int argc, char **argv, int from)
{
	// Switches: never followed by a value, so what comes after them is not
	// taken for one ("ftp-rm --recursive /data/pkg/old").
	static const std::set<std::string> switches { "debug", "advanced", "ftp", "install-after-upload",
		"delete-after-install", "recursive", "ps5" };
	Options options;
	for(int i = from; i < argc; ++i)
	{
		std::string argument = argv[i];
		if(startsWith(argument, "--"))
		{
			const size_t equals = argument.find('=');
			std::string key = argument.substr(2, equals == std::string::npos ? std::string::npos : equals - 2);
			if(equals != std::string::npos)
				options.values[key] = argument.substr(equals + 1);
			else if(i + 1 < argc && !startsWith(argv[i + 1], "--") && !switches.count(key))
				options.values[key] = argv[++i];
			else
				options.values[key] = "1";
		}
		else
			options.positional.push_back(argument);
	}
	return options;
}

void printUsage()
{
	std::cout << R"(OrbisLink CLI

Usage: orbislink-cli <command> [options]

Commands:
  inspect <file.pkg...>                Shows the pkg metadata.
  join <name_0.pkg> [--output <file>]  Joins a package split into parts (name_0.pkg,
                                       name_1.pkg…) into one: checked against its
                                       header first, written as <file>.part and named
                                       only once complete (default: name.pkg beside them).
  services --host <ip>                 Checks FTP (2121), the installer (12800) and the
                                       NOVA Bridge (7710), and lists what each console
                                       provider offers (docs/PROVIDERS.md).
  safety --host <ip>                   Reads nexHEN's config.ini over FTP (read only) and lists
                                       the services it leaves open, flagging the risky ones.
  serve --host <ip> <file.pkg>         Serves a pkg and prints the URL (does not install); also answers this same PC.
  install --host <ip> <file...>        Direct install: serves and installs through the queue.
                                       With --ftp it uploads over FTP instead of installing;
                                       add --install-after-upload to do both.
  nova-pair --host <ip>                Pairs this PC with the console's NOVA Bridge: type
                                       here (stdin) the 6-digit code on the console's
                                       screen, or in the output of the tool that loaded it.
  nova-status --host <ip>              Logs in to the NOVA Bridge with the stored pairing
                                       and lists its capabilities.
                                       (Both only in builds with ORBISLINK_WITH_NOVA.)
  ftp-ls --host <ip> [path]            Lists a folder on the console.
  ftp-put --host <ip> <local> [remote] Uploads a file over FTP.
  ftp-get --host <ip> <remote> <local> Downloads a file over FTP.
  ftp-rm --host <ip> <remote>          Deletes a file on the console (--recursive: a folder
                                       with everything in it).
  ftp-mkdir --host <ip> <remote>       Creates a folder on the console.
  ftp-mv --host <ip> <from> <to>      Moves a file or folder on the console
                                      (between disks, through this PC).

Common options:
  --ftp-port <n>        (default 2121)
  --installer-port <n>  (default 12800)
  --ps5                 The console is a PS5 (etaHEN and Prospero Manager are looked for
                        only on a PS5; ftp-get and ftp-mv have its programs sent as they
                        are on its disk)
  --provider <id>       For "services" and "install": auto (default) tries each console
                        provider in turn; nova, goldhen, nexhen, etahen, prospero or
                        generic uses that one only
  --nova-port <n>       NOVA Bridge (default 7710)
  --nova-store <file>   Where the NOVA pairing is kept (default: the app's data folder)
  --http-port <n>       (default 8765)
  --bind <ip>           Local HTTP server interface (default: the one facing the console)
  --remote-dir <path>   Destination folder on FTP (default /data/pkg/)
  --timeout <seconds>   Maximum wait for the installation (default 600)
  --debug               Detailed log
  --advanced            Allows writing to the protected system areas
  --ftp                 For "install": upload over FTP instead of installing
  --install-after-upload  After the FTP upload, install from the PC
  --delete-after-install  And delete the uploaded copy from the console
)";
}

std::string progressBar(double percent)
{
	const int width = 24;
	const int filled = static_cast<int>(percent / 100.0 * width);
	std::string bar(static_cast<size_t>(width), '.');
	for(int i = 0; i < filled && i < width; ++i)
		bar[static_cast<size_t>(i)] = '#';
	std::ostringstream os;
	os << "[" << bar << "] " << std::fixed << std::setprecision(1) << percent << "%";
	return os.str();
}

Settings settingsFromOptions(const Options &options)
{
	Settings settings;
	settings.consoleAddress = options.get("host");
	settings.ftpPort = static_cast<uint16_t>(options.getInt("ftp-port", 2121));
	settings.installerPort = static_cast<uint16_t>(options.getInt("installer-port", 12800));
	settings.httpPort = static_cast<uint16_t>(options.getInt("http-port", 8765));
	settings.ftpUploadDirectory = options.get("remote-dir", "/data/pkg/");
	settings.ftpAdvancedMode = options.has("advanced");
	settings.checkAlreadyInstalled = !options.has("no-exists-check");
	settings.installAfterUpload = options.has("install-after-upload");
	settings.deleteFromConsoleAfterInstall = options.has("delete-after-install");
	// The console: its kind and the provider chosen for it (checked in main).
	if(!settings.consoleAddress.empty())
	{
		ConsoleEntry console;
		console.address = settings.consoleAddress;
		console.type = options.has("ps5") ? "ps5" : "";
		const std::string chosen = options.get("provider", "auto");
		console.provider = chosen == "auto" ? std::string() : chosen;
		settings.consoles.push_back(console);
	}
	return settings;
}

// --provider: "auto" or a provider's id.
bool providerOptionOk(const Options &options)
{
	const std::string chosen = options.get("provider", "auto");
	std::string known = "auto";
	bool ok = chosen == "auto";
	for(const provider::ProviderListing &listing : provider::listConsoleProviders())
	{
		ok = ok || chosen == listing.id;
		known += ", " + listing.id;
	}
	if(!ok)
		std::cerr << "Unknown provider: " << chosen << " (one of: " << known << ").\n";
	return ok;
}

FtpClient::Config ftpConfigFrom(const Settings &settings)
{
	FtpClient::Config config;
	config.host = settings.consoleAddress;
	config.port = settings.ftpPort;
	config.advancedMode = settings.ftpAdvancedMode;
	return config;
}

int commandJoin(const Options &options)
{
	if(options.positional.size() != 1)
	{
		std::cerr << "Give the first part of the package (name_0.pkg).\n";
		return 2;
	}
	const PkgPartSet set = planPkgParts(options.positional[0]);
	if(!set.ok)
	{
		std::cerr << "ERROR: " << set.error << "\n";
		return 1;
	}
	std::cout << set.parts.size() << " parts, " << humanBytes(set.totalSize) << " (the header says "
			  << humanBytes(static_cast<int64_t>(set.declaredSize)) << ")\n";
	const std::string output = options.get("output").empty() ? joinPath(set.folder, joinedPkgName(set))
															   : options.get("output");
	int lastShown = -1;
	std::string error;
	const bool ok = joinPkgParts(set, output, [&lastShown](uint64_t done, uint64_t total) {
		const int percent = total ? static_cast<int>(done * 100 / total) : 100;
		if(percent != lastShown)
		{
			lastShown = percent;
			std::cout << "\r  " << percent << "%" << std::flush;
		}
		return true;
	}, &error);
	std::cout << "\n";
	if(!ok)
	{
		std::cerr << "ERROR: " << error << "\n";
		return 1;
	}
	std::cout << "Joined into " << output << "\n";
	return 0;
}

int commandInspect(const Options &options)
{
	if(options.positional.empty())
	{
		std::cerr << "Give at least one .pkg file.\n";
		return 2;
	}
	PkgInspector inspector;
	int failures = 0;
	for(const std::string &path : options.positional)
	{
		const PkgInfo info = inspector.inspect(path);
		std::cout << baseName(path) << "\n";
		if(!info.valid)
		{
			std::cout << "  ERROR: " << info.error << "\n";
			++failures;
			continue;
		}
		std::cout << "  Title       : " << info.displayTitle() << "\n"
				  << "  TITLE_ID    : " << (info.titleId.empty() ? "(unknown)" : info.titleId) << "\n"
				  << "  CONTENT_ID  : " << info.contentId << "\n"
				  << "  Type        : " << pkgCategoryLabel(info.kind) << " ("
				  << (info.category.empty() ? pkgCategoryCode(info.kind) : info.category) << ")\n"
				  << "  Version     : " << (info.appVersion.empty() ? "-" : info.appVersion) << "\n"
				  << "  Console     : " << (info.ps5 ? (info.backport ? "PS5 (backport)" : "PS5") : "PS4") << "\n"
				  << "  Package     : " << (info.official ? "official (store)" : "fake (fpkg)") << "\n"
				  << "  Firmware    : " << (info.requiredFirmware ? firmwareText(info.requiredFirmware) + " or newer" : "-") << "\n"
				  << "  Size        : " << humanBytes(info.fileSize) << "\n"
				  << "  Icon        : " << (info.iconPng.empty() ? "no" : humanBytes(static_cast<int64_t>(info.iconPng.size())))
				  << "\n";
	}
	return failures == 0 ? 0 : 1;
}

int commandServices(const Options &options)
{
	const Settings settings = settingsFromOptions(options);
	if(settings.consoleAddress.empty())
	{
		std::cerr << "Missing --host.\n";
		return 2;
	}
	ConsoleManager manager(settings);
	manager.setNovaPort(static_cast<uint16_t>(options.getInt("nova-port", kNovaBridgePort)));
	const ConsoleStatus status = manager.checkNow();
	std::cout << serviceStateSymbol(status.ftp.state) << " FTP " << settings.ftpPort << " — "
			  << (status.ftp.detail.empty() ? status.ftp.hint : status.ftp.detail) << "\n"
			  << serviceStateSymbol(status.installer.state) << " Installer "
			  << settings.installerPort << " — "
			  << (status.installer.detail.empty() ? status.installer.hint : status.installer.detail)
			  << "\n";
	if(activeProviderChoice(settings) != "auto")
		std::cout << "Provider chosen: " << activeProviderChoice(settings) << " (only this one is used)\n";
	// The console providers, from what answered (no folder listing here).
	std::cout << "Providers:\n";
	for(const provider::ProviderReport &report : status.providers)
	{
		std::cout << "  [" << report.id << "] " << report.name << (report.version.empty() ? "" : " " + report.version)
				  << " — " << (report.present ? report.detectedBy : std::string("not found")) << "\n";
		if(!report.present)
			continue;
		if(!report.capabilitiesUnknown.empty())
			std::cout << "    " << report.capabilitiesUnknown << "\n";
		for(provider::Capability capability : provider::kAllCapabilities)
		{
			const provider::CapabilityInfo &item = report.info(capability);
			if(item.support == provider::Support::Unsupported && item.note.empty())
				continue;
			std::cout << "    " << provider::toString(capability) << ": " << provider::toString(item.support)
					  << (item.reach == provider::Reach::NotChecked ? "" : std::string(", ") + provider::toString(item.reach))
					  << (item.port ? " (port " + std::to_string(item.port) + ")" : std::string())
					  << (item.note.empty() ? std::string() : " — " + item.note) << "\n";
		}
	}
#ifdef ORBISLINK_HAS_NOVA
	std::cout << "NOVA pairing: this build pairs with the Bridge\n";
#else
	std::cout << "NOVA pairing: this build has no NOVA support\n";
#endif
	return (status.canUseFtp() || status.canInstallDirectly()) ? 0 : 1;
}

#ifdef ORBISLINK_HAS_NOVA
NovaCredentialStore novaStore(const Options &options)
{
	return NovaCredentialStore(options.get("nova-store", NovaCredentialStore::defaultPath()));
}

int commandNovaPair(const Options &options)
{
	const std::string host = options.get("host");
	if(host.empty())
	{
		std::cerr << "Missing --host.\n";
		return 2;
	}
	const uint16_t port = static_cast<uint16_t>(options.getInt("nova-port", kNovaBridgePort));
	NovaLink link;
	const NovaLinkResult begun = link.beginPairing(host, port, "OrbisLink CLI");
	if(!begun.ok)
	{
		std::cerr << "Pairing could not start: " << begun.code << ": " << begun.message << "\n";
		return 1;
	}
	// The console may allow a few tries with the same pairing.
	for(int attempt = 0; attempt < 3; ++attempt)
	{
		std::cout << "Enter the 6-digit code "
				  << (link.codeOnScreen() ? "on the console's screen: " : "in the output of the tool you used to load NOVA: ") << std::flush;
		std::string code;
		if(!std::getline(std::cin, code))
			return 1;
		NovaDeviceCredential credential;
		const NovaLinkResult paired = link.completePairing(trim(code), &credential);
		if(paired.ok)
		{
			if(!novaStore(options).save(credential))
			{
				std::cerr << "Paired, but the pairing could not be stored.\n";
				return 1;
			}
			std::cout << "Paired as device " << credential.deviceId << "; granted:";
			for(const std::string &scope : credential.grantedScopes)
				std::cout << " " << scope;
			std::cout << "\n";
			return 0;
		}
		std::cerr << "Not paired: " << paired.code << ": " << paired.message << "\n";
		if(!link.pairing())
			return 1;
	}
	return 1;
}

int commandNovaStatus(const Options &options)
{
	const std::string host = options.get("host");
	// No console list here: the console is its address (the app adds its host-id).
	const NovaDeviceCredential credential = novaStore(options).load(std::string(), host);
	if(!credential.valid())
	{
		std::cerr << "This PC is not paired with the NOVA Bridge on " << host << " (nova-pair first).\n";
		return 1;
	}
	NovaLink link;
	NovaSessionInfo session;
	const NovaLinkResult result = link.login(host,
		static_cast<uint16_t>(options.getInt("nova-port", kNovaBridgePort)), credential, &session);
	if(!result.ok)
	{
		std::cerr << "Login refused: " << result.code << ": " << result.message << "\n";
		return 1;
	}
	std::cout << "NOVA Bridge " << session.bridgeVersion << " (" << session.identity.helloProvider << "); granted:";
	for(const std::string &scope : session.grantedScopes)
		std::cout << " " << scope;
	std::cout << "\n";
	for(const NovaCapability &capability : session.capabilities)
		std::cout << "  " << capability.id << ": "
				  << (capability.usable() ? "usable"
						 : !capability.supported ? "unsupported"
						 : !capability.available ? "unavailable"
												 : "not granted (" + capability.permission + ")")
				  << "\n";
	return 0;
}
#endif

std::string bindAddressFor(const Options &options, const std::string &consoleAddress)
{
	if(options.has("bind"))
		return options.get("bind");
	if(consoleAddress == "127.0.0.1" || consoleAddress == "localhost")
		return "127.0.0.1";
	const std::string local = localAddressForConsole(consoleAddress);
	return local.empty() ? "127.0.0.1" : local;
}

int commandSafety(const Options &options)
{
	const Settings settings = settingsFromOptions(options);
	FtpClient ftp(ftpConfigFrom(settings));
	int64_t size = -1;
	std::vector<uint8_t> bytes;
	const bool read = ftp.remoteSize(kNexHenConfigPath, &size).ok && size > 0
		&& ftp.read(kNexHenConfigPath, 0, static_cast<size_t>(std::min<int64_t>(size, 64 * 1024)), &bytes).ok;
	std::cout << (read ? std::string("Read ") : std::string("Not read (its defaults): ")) << kNexHenConfigPath << "\n";
	for(const ActivatorService &service : nexHenServices(std::string(bytes.begin(), bytes.end()), options.has("ps5")))
		std::cout << (service.warn ? "  WARNING " : "  ") << service.name << " " << service.port << ": "
				  << (service.alwaysOn ? "always on" : service.enabled ? "on" : "off")
				  << (service.fromDefault ? " (default)" : "") << " — " << service.what << "\n";
	return read ? 0 : 1;
}

int commandServe(const Options &options)
{
	const Settings settings = settingsFromOptions(options);
	if(options.positional.empty())
	{
		std::cerr << "Give the file to serve.\n";
		return 2;
	}
	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = bindAddressFor(options, settings.consoleAddress);
	config.port = settings.httpPort;
	config.allowLoopback = true;
	std::string error;
	if(!server.start(config, &error))
	{
		std::cerr << "Could not start the HTTP server: " << error << "\n";
		return 1;
	}
	for(const std::string &path : options.positional)
	{
		const std::string token = server.registerFile(path, baseName(path),
			settings.restrictToConsoleIp ? settings.consoleAddress : std::string());
		if(token.empty())
		{
			std::cerr << "File not accessible: " << path << "\n";
			continue;
		}
		std::cout << server.urlForToken(token) << "\n";
	}
	std::cout << "Ctrl+C to stop.\n";
	const int seconds = options.getInt("timeout", 3600);
	std::this_thread::sleep_for(std::chrono::seconds(seconds));
	server.stop();
	return 0;
}

int commandInstall(const Options &options)
{
	const Settings settings = settingsFromOptions(options);
	if(settings.consoleAddress.empty() || options.positional.empty())
	{
		std::cerr << "Usage: orbislink-cli install --host <ip> <file.pkg...>\n";
		return 2;
	}

	LocalHttpServer server;
	LocalHttpServer::Config httpConfig;
	httpConfig.bindAddress = bindAddressFor(options, settings.consoleAddress);
	httpConfig.port = settings.httpPort;
	std::string error;
	if(!server.start(httpConfig, &error))
	{
		std::cerr << "Could not start the local HTTP server: " << error << "\n";
		return 1;
	}

	provider::ProviderTarget target;
	target.host = settings.consoleAddress;
	target.ps5 = options.has("ps5");
	target.installerPort = settings.installerPort;
	provider::ProviderRouter installer(target, activeProviderChoice(settings));

	FtpClient ftp(ftpConfigFrom(settings));
	const bool byFtp = options.has("ftp");

	// An FTP-only upload does not need the installer; with
	// --install-after-upload it does, because it installs afterwards.
	if(!byFtp || settings.installAfterUpload)
	{
		std::string detail;
		if(!installer.probe(&detail))
		{
			std::cerr << detail << "\n";
			server.stop();
			return 1;
		}
		std::cout << "Installing through " << detail << "\n";
	}

	InstallQueue::Dependencies deps;
	deps.httpServer = &server;
	deps.installer = &installer;
	if(byFtp)
		deps.ftp = &ftp;
	InstallQueue queue(deps, settings);

	std::vector<std::string> rejected;
	const auto ids = queue.enqueue(options.positional,
		byFtp ? TransferMode::FtpUpload : TransferMode::DirectInstall, &rejected);
	for(const std::string &reason : rejected)
		std::cerr << "Rejected — " << reason << "\n";
	if(ids.empty())
	{
		server.stop();
		return 1;
	}

	queue.setListener([](const QueueTask &task) {
		std::cout << "\r" << std::left << std::setw(28)
				  << (task.title.size() > 26 ? task.title.substr(0, 26) : task.title) << " "
				  << std::setw(12) << taskStateLabel(task.state) << " " << progressBar(task.percent())
				  << "      " << std::flush;
		if(task.isTerminal())
			std::cout << "\n" << (task.message.empty() ? "" : "  " + task.message + "\n") << std::flush;
	});
	queue.start();

	const auto deadline =
		std::chrono::steady_clock::now() + std::chrono::seconds(options.getInt("timeout", 600));
	// An install the console took but has not asked for yet still needs this
	// server: the wait goes on until it was served whole.
	const auto stillAwaited = [&]() {
		for(const QueueTask &task : queue.history())
		{
			ServedFileStats stats;
			if(!task.httpToken.empty()
				&& (!server.statsForToken(task.httpToken, &stats) || stats.bytesCovered < task.totalBytes))
				return true;
		}
		return false;
	};
	bool timedOut = false;
	for(;;)
	{
		if(queue.tasks().empty() && !stillAwaited())
			break;
		if(std::chrono::steady_clock::now() > deadline)
		{
			timedOut = true;
			break;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(200));
	}
	queue.stop();
	server.stop();

	int failures = 0;
	for(const QueueTask &task : queue.history())
	{
		// One that still has its address was served whole after its card ended.
		if(task.state != TaskState::Completed && task.httpToken.empty())
			++failures;
	}
	if(timedOut)
	{
		std::cerr << "Timed out waiting for the installation.\n";
		return 1;
	}
	return failures == 0 ? 0 : 1;
}

int commandFtp(const std::string &command, const Options &options)
{
	const Settings settings = settingsFromOptions(options);
	if(settings.consoleAddress.empty())
	{
		std::cerr << "Missing --host.\n";
		return 2;
	}
	FtpClient client(ftpConfigFrom(settings));
	// What copies files out of it: a PS5's as they are on its disk.
	FtpClient::Config copies = client.config();
	copies.asStored = options.has("ps5");
	FtpClient stored(copies);

	if(command == "ftp-ls")
	{
		const std::string path = options.positional.empty() ? "/" : options.positional[0];
		std::vector<FtpEntry> entries;
		const FtpResult result = client.list(path, &entries);
		if(!result.ok)
		{
			std::cerr << "FTP: " << result.message << "\n";
			return 1;
		}
		for(const FtpEntry &entry : entries)
		{
			std::cout << (entry.isDirectory ? "d " : "- ") << std::setw(12) << std::right
					  << (entry.isDirectory ? std::string("-") : humanBytes(entry.size)) << "  "
					  << entry.name << "\n";
		}
		return 0;
	}

	if(command == "ftp-put")
	{
		if(options.positional.empty())
		{
			std::cerr << "Usage: ftp-put --host <ip> <local> [remote]\n";
			return 2;
		}
		const std::string local = options.positional[0];
		const std::string remote = options.positional.size() > 1
			? options.positional[1]
			: normalizeRemotePath(settings.ftpUploadDirectory + "/" + baseName(local));
		const FtpResult result = client.upload(local, remote, [](int64_t done, int64_t total) {
			if(total > 0)
			{
				std::cout << "\r" << progressBar(100.0 * static_cast<double>(done) / static_cast<double>(total))
						  << " " << humanBytes(done) << std::flush;
			}
			return true;
		});
		std::cout << "\n";
		if(!result.ok)
		{
			std::cerr << "FTP: " << result.message << "\n";
			return 1;
		}
		std::cout << "Uploaded to " << remote << "\n";
		return 0;
	}

	if(command == "ftp-get")
	{
		if(options.positional.size() < 2)
		{
			std::cerr << "Usage: ftp-get --host <ip> <remote> <local>\n";
			return 2;
		}
		const FtpResult result = stored.download(options.positional[0], options.positional[1],
			[](int64_t done, int64_t total) {
				if(total > 0)
					std::cout << "\r" << progressBar(100.0 * static_cast<double>(done) / static_cast<double>(total)) << std::flush;
				return true;
			});
		std::cout << "\n";
		if(!result.ok)
		{
			std::cerr << "FTP: " << result.message << "\n";
			return 1;
		}
		return 0;
	}

	if(command == "ftp-mv")
	{
		if(options.positional.size() < 2)
		{
			std::cerr << "Give the path to move and its new path.\n";
			return 2;
		}
		bool throughPc = false;
		const std::string scratch = (std::filesystem::temp_directory_path() / "orbislink-cli-move").u8string();
		const FtpResult result = moveOnConsole(client, options.positional[0], options.positional[1], scratch,
			nullptr, &throughPc, options.has("ps5") ? &stored : nullptr);
		if(!result.ok)
		{
			std::cerr << "FTP: " << result.message << "\n";
			return 1;
		}
		std::cout << (throughPc ? "Moved through this PC.\n" : "Moved.\n");
		return 0;
	}

	if(command == "ftp-rm" || command == "ftp-mkdir")
	{
		if(options.positional.empty())
		{
			std::cerr << "Give the remote path.\n";
			return 2;
		}
		const FtpResult result = command == "ftp-mkdir" ? client.makeDirectory(options.positional[0])
			: options.has("recursive") ? removeOnConsole(client, options.positional[0], true)
									   : client.removeFile(options.positional[0]);
		if(!result.ok)
		{
			std::cerr << "FTP: " << result.message << "\n";
			return 1;
		}
		return 0;
	}

	printUsage();
	return 2;
}

} // namespace

int main(int argc, char **argv)
{
#ifdef _WIN32
	// Every path in the app is UTF-8; main()'s arguments are in the ANSI code page.
	std::vector<std::string> utf8;
	std::vector<char *> arguments;
	if(wchar_t **wide = CommandLineToArgvW(GetCommandLineW(), &argc))
	{
		for(int i = 0; i < argc; ++i)
			utf8.push_back(std::filesystem::path(wide[i]).u8string());
		LocalFree(wide);
		for(std::string &argument : utf8)
			arguments.push_back(argument.data());
		argv = arguments.data();
	}
#endif
	if(argc < 2)
	{
		printUsage();
		return 2;
	}

	const std::string command = argv[1];
	const Options options = parseOptions(argc, argv, 2);
	if(!providerOptionOk(options))
		return 2;
	Logger::instance().setLevel(options.has("debug") ? LogLevel::Debug : LogLevel::Warning);

	if(command == "inspect")
		return commandInspect(options);
	if(command == "join")
		return commandJoin(options);
	if(command == "services")
		return commandServices(options);
	if(command == "safety")
		return commandSafety(options);
	if(command == "serve")
		return commandServe(options);
	if(command == "install")
		return commandInstall(options);
	if(startsWith(command, "ftp-"))
		return commandFtp(command, options);
	if(command == "nova-pair" || command == "nova-status")
	{
#ifdef ORBISLINK_HAS_NOVA
		return command == "nova-pair" ? commandNovaPair(options) : commandNovaStatus(options);
#else
		std::cerr << "This build has no NOVA Bridge support (configure with -DORBISLINK_WITH_NOVA=ON).\n";
		return 2;
#endif
	}
	if(command == "--help" || command == "-h" || command == "help")
	{
		printUsage();
		return 0;
	}

	std::cerr << "Unknown command: " << command << "\n";
	printUsage();
	return 2;
}
