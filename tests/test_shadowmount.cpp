// SPDX-License-Identifier: AGPL-3.0-or-later
//
// ShadowMountPlus's API as this app uses it, against made-up answers of
// 1.7 and 1.7beta1 (tests/fixtures/shadowmount): which actions each game
// offers, what is never sent, the settings file read in memory, and a move
// followed through a reboot, a lost reply or another job.

#include "fake_ftp_server.h"
#include "fake_http_server.h"
#include "test_support.h"

#include "orbislink/common/log.h"
#include "orbislink/ftp/ftp_client.h"
#include "orbislink/shadowmount/smp_client.h"

#include <fstream>
#include <iostream>
#include <sstream>
#include <utility>
#include <vector>

using namespace orbislink;
using namespace orbislink::smp;
using orbislink::test::FakeHttpServer;

namespace {

const std::string kV17 = std::string(SMP_FIXTURES) + "/1.7";
const std::string kBeta1 = std::string(SMP_FIXTURES) + "/1.7beta1";

std::string readFile(const std::string &path)
{
	std::ifstream in(path, std::ios::binary);
	std::stringstream text;
	text << in.rdbuf();
	return text.str();
}

bool has(const std::string &text, const std::string &part) { return text.find(part) != std::string::npos; }

// A server answering as that version does, and a client pinned to it.
struct Console
{
	FakeHttpServer server;
	explicit Console(bool beta1 = false)
	{
		server.serveRoutes(beta1 ? std::vector<std::string> { kV17, kBeta1 } : std::vector<std::string> { kV17 });
		server.start();
	}
	Client client() const { return Client("127.0.0.1", server.port()); }
	Json body(const std::string &route) const { return Json::parse(server.route(route).body); }
};

Version versionOf(const Console &console)
{
	Version version;
	const Result result = console.client().call("/api/v1/version");
	CHECK(result.ok());
	CHECK(parseVersion(result.body, &version));
	return version;
}

const Game *game(const std::vector<Game> &games, const std::string &id)
{
	for(const Game &game : games)
		if(game.titleId == id)
			return &game;
	return nullptr;
}

} // namespace

ORBISLINK_TEST(version_is_read_and_never_compared)
{
	Console v17;
	Version version = versionOf(v17);
	CHECK_EQ(version.apiVersion, 1);
	CHECK_EQ(version.version, std::string("1.7"));
	CHECK(version.has("move_game_source"));
	CHECK_EQ(v17.server.lastMethod(), std::string("POST"));
	CHECK_EQ(v17.server.lastBody(), std::string("{}"));
	CHECK(has(v17.server.lastHeaders(), "Content-Type: application/json"));
	// A build between tags reports `git describe` text: still the same API.
	v17.server.prefer("/api/v1/version#ok_git_describe_version");
	version = versionOf(v17);
	CHECK_EQ(version.version, std::string("1.7beta12-3-gabc123"));
	Game folder;
	folder.titleId = "PPSA00000";
	folder.canUninstall = folder.canManageSource = folder.flagsSent = true;
	CHECK_EQ(whyNot(version, folder, Action::Move, false, true), std::string());

	Console beta1(true);
	version = versionOf(beta1);
	CHECK_EQ(version.version, std::string("1.7beta1"));
	CHECK(!version.has("smb2_smb3"));
}

ORBISLINK_TEST(an_unknown_api_version_turns_every_action_off)
{
	FakeHttpServer server;
	server.setHandler([](const std::string &, const std::string &, const std::string &) {
		FakeHttpServer::Answer answer;
		answer.body = R"({"status":0,"api_version":2,"shadowmount_version":"2.0","capabilities":["mount_game","unmount_game","uninstall_game","move_game_source","storage_job_status"]})";
		return answer;
	});
	server.start();
	Version version;
	CHECK(parseVersion(Client("127.0.0.1", server.port()).call("/api/v1/version").body, &version));
	CHECK_EQ(version.apiVersion, 2);
	Game game;
	game.titleId = "PPSA00000";
	game.canUninstall = game.canManageSource = true;
	for(Action action : { Action::Mount, Action::Unmount, Action::Uninstall, Action::Move })
		CHECK(!whyNot(version, game, action, false, true).empty());
}

ORBISLINK_TEST(actions_follow_its_capabilities_and_per_game_flags)
{
	Console v17;
	Version version = versionOf(v17);
	std::vector<Game> games = parseGames(v17.client().call("/api/v1/games", "{\"include_size\":false}").body);
	CHECK_EQ(games.size(), static_cast<size_t>(3));
	const Game *folder = game(games, "PPSA00000");
	const Game *image = game(games, "PPSA00001");
	const Game *pkg = game(games, "CUSA00000");
	CHECK(folder && image && pkg);
	CHECK_EQ(folder->name, std::string("Jogo de Exemplo"));
	CHECK(image->mounted);
	CHECK(pkg->installedPkg);
	for(Action action : { Action::Mount, Action::Uninstall, Action::Move })
		CHECK_EQ(whyNot(version, *folder, action, false, true), std::string());
	// An installed package: nothing to mount, and never moved, whatever its flag says.
	CHECK(!whyNot(version, *pkg, Action::Mount, false, true).empty());
	CHECK_EQ(whyNot(version, *pkg, Action::Move, false, true),
		std::string("installed as a package: only folders and images can be moved"));
	CHECK_EQ(whyNot(version, *pkg, Action::Uninstall, false, true), std::string());
	// One job at a time: Move and Uninstall wait for it; Mount does not.
	CHECK(!whyNot(version, *folder, Action::Move, true, true).empty());
	CHECK(!whyNot(version, *folder, Action::Uninstall, true, true).empty());
	CHECK_EQ(whyNot(version, *folder, Action::Mount, true, true), std::string());
	CHECK(!whyNot(version, *folder, Action::Move, false, false).empty());

	// 1.7beta1 has no per-game flags: lists, mount and unmount only, and the
	// reason says it did not say (it did not refuse).
	Console beta1(true);
	version = versionOf(beta1);
	games = parseGames(beta1.client().call("/api/v1/games", "{\"include_size\":false}").body);
	CHECK_EQ(games.size(), static_cast<size_t>(2));
	const std::string unsaid = "this version of ShadowMountPlus does not say whether it is allowed (1.7 does)";
	for(const Game &each : games)
	{
		CHECK(!each.flagsSent);
		CHECK_EQ(whyNot(version, each, Action::Uninstall, false, true), unsaid);
		CHECK_EQ(whyNot(version, each, Action::Move, false, true), unsaid);
		CHECK_EQ(whyNot(version, each, Action::Mount, false, true), std::string());
		CHECK_EQ(whyNot(version, each, Action::Unmount, false, true), std::string());
	}
}

ORBISLINK_TEST(smb_shares_are_never_a_destination)
{
	Console v17;
	const Result storage = v17.client().call("/api/v1/storage");
	CHECK(storage.ok());
	CHECK(has(storage.body.dump(), "smb://"));
	const std::vector<Destination> destinations = parseDestinations(storage.body);
	CHECK_EQ(destinations.size(), static_cast<size_t>(1));
	CHECK_EQ(destinations[0].path, std::string("/mnt/usb0/homebrew"));
	CHECK_EQ(destinations[0].filesystem, std::string("exfatfs"));
	for(const Destination &destination : destinations)
	{
		CHECK(!has(destination.path + destination.filesystem, "smb"));
		CHECK(!has(destination.path + destination.filesystem, "192.0.2.10"));
	}
	// Asking about a share by path is refused before anything is sent.
	const int before = v17.server.requests();
	CHECK(v17.client().call("/api/v1/storage", "{\"path\":\"smb://NAS\"}").kind == Result::Kind::Refused);
	CHECK(moveBody("PPSA00000", "smb://NAS").empty());
	CHECK_EQ(v17.server.requests(), before);

	Console beta1(true);
	CHECK(parseDestinations(beta1.client().call("/api/v1/storage").body).empty());
}

// A share flagged remote under a local-looking path, and paths carrying
// markup or control characters, are never offered.
ORBISLINK_TEST(a_remote_or_marked_up_drive_is_never_a_destination)
{
	const Json storage = Json::parse(R"({"status":0,"destinations":[)"
		R"({"path":"/mnt/usb1/homebrew","filesystem":"exfatfs","remote":true,"source":"smb://192.0.2.10/share"},)"
		R"({"path":"/mnt/usb2/<img src=\"http://192.0.2.10/x.png\">","filesystem":"exfatfs"},)"
		R"({"path":"/mnt/usb3/a\nb","filesystem":"exfatfs"},)"
		R"({"path":"/mnt/usb4/x>y","filesystem":"exfatfs"},)"
		R"({"path":"/mnt/usb0/homebrew","filesystem":"exfatfs"}]})");
	const std::vector<Destination> destinations = parseDestinations(storage);
	CHECK_EQ(destinations.size(), static_cast<size_t>(1));
	if(!destinations.empty())
		CHECK_EQ(destinations[0].path, std::string("/mnt/usb0/homebrew"));
}

ORBISLINK_TEST(routes_that_delete_or_reach_shares_are_never_sent)
{
	Console v17;
	for(const char *route : { "/api/v1/games/delete", "/api/v1/smb", "/api/v1/settings/update", "/api/v1/sources/delete",
			"/api/v1/backports/install", "/api/v1/packages/install", "/api/v1/games/version", "/" })
	{
		const Result result = v17.client().call(route, "{}");
		CHECK(result.kind == Result::Kind::Refused);
		CHECK(!Client::routeAllowed(route));
	}
	// A body over its 4096-byte limit is not sent either.
	CHECK(v17.client().call("/api/v1/scan", "{\"x\":\"" + std::string(5000, 'a') + "\"}").kind == Result::Kind::Refused);
	CHECK_EQ(v17.server.connections(), 0);
}

ORBISLINK_TEST(only_the_consoles_ipv4_address_and_a_safe_port_are_asked)
{
	Console v17;
	for(const char *address : { "localhost", "console.local", "127.0.0.1.example", "::1", "" })
	{
		const Client client(address, v17.server.port());
		CHECK(!client.refusal().empty());
		CHECK(client.call("/api/v1/version").kind == Result::Kind::Refused);
	}
	// One port of each kind another console service uses, then the edges.
	const std::pair<const char *, std::vector<uint16_t>> kinds[] = {
		{ "payload loader", { 9020, 9021, 9025, 9026, 9090, 50000 } },
		{ "command IPC", { 9028, 9030 } },
		{ "shell or debugger", { 2323, 2159 } },
		{ "kernel log", { 3232, 9081 } },
		{ "FTP", { 21, 1337, 2121 } },
		{ "web server, RPC or package installer", { 8080, 8000, 12800 } },
		{ "below 1024", { 0, 1, 80, 443, 1023 } },
	};
	for(const auto &kind : kinds)
		for(uint16_t port : kind.second)
		{
			if(Client("127.0.0.1", port).refusal().empty())
				std::cout << "        not refused: " << kind.first << " " << port << std::endl;
			CHECK(!Client("127.0.0.1", port).refusal().empty());
		}
	for(uint16_t port : { kDefaultPort, uint16_t(1024), uint16_t(10102), uint16_t(65535) })
		CHECK_EQ(Client("127.0.0.1", port).refusal(), std::string());
	CHECK_EQ(v17.server.connections(), 0);
}

ORBISLINK_TEST(a_config_port_on_the_elf_loader_gets_no_connection)
{
	std::string ini = readFile(std::string(SMP_FIXTURES) + "/config/config-loader-port.ini");
	const ApiConfig config = readApiConfig(ini);
	CHECK_EQ(config.port, static_cast<uint16_t>(9021));
	FakeHttpServer loader;
	loader.setHandler([](const std::string &, const std::string &, const std::string &) { return FakeHttpServer::Answer(); });
	if(!loader.start(config.port))
	{
		std::cout << "        (port 9021 is taken here: checked without a listener)" << std::endl;
		CHECK(Client("127.0.0.1", config.port).call("/api/v1/version").kind == Result::Kind::Refused);
		return;
	}
	CHECK(Client("127.0.0.1", config.port).call("/api/v1/version").kind == Result::Kind::Refused);
	loader.stop();
	CHECK_EQ(loader.connections(), 0);
}

// A config.ini that names the port of etaHEN's kernel log, a shell or a
// package installer: nothing reaches a listener there.
ORBISLINK_TEST(a_config_port_on_a_log_shell_or_installer_gets_no_connection)
{
	for(const char *port : { "9081", "2323", "12800" })
	{
		std::string ini = std::string("[api]\nenabled = on\nport = ") + port + "\n";
		const ApiConfig config = readApiConfig(ini);
		CHECK_EQ(std::to_string(config.port), std::string(port));
		FakeHttpServer listener;
		listener.setHandler([](const std::string &, const std::string &, const std::string &) {
			return FakeHttpServer::Answer();
		});
		const bool listening = listener.start(config.port);
		CHECK(Client("127.0.0.1", config.port).call("/api/v1/version").kind == Result::Kind::Refused);
		if(listening)
			CHECK_EQ(listener.connections(), 0);
		else
			std::cout << "        (port " << port << " is taken here: checked without a listener)" << std::endl;
	}
}

ORBISLINK_TEST(its_config_is_read_in_memory_and_passwords_never_kept)
{
	Logger::instance().setLevel(LogLevel::Debug);
	for(const char *name : { "config-1.7.ini", "config-1.7beta1.ini" })
	{
		std::string ini = readFile(std::string(SMP_FIXTURES) + "/config/" + name);
		CHECK(has(ini, "CANARY-not-a-password"));
		const ApiConfig config = readApiConfig(ini);
		CHECK(ini.empty());
		CHECK(config.enabled);
		CHECK_EQ(config.port, static_cast<uint16_t>(10101));
		CHECK(!has(config.bindAddress, "CANARY"));
		if(std::string(name) == "config-1.7.ini")
			CHECK_EQ(config.bindAddress, std::string("0.0.0.0"));
		else
			CHECK_EQ(config.bindAddress, std::string("127.0.0.1"));
	}
	std::string off = "[api]\nenabled = off\n";
	CHECK(!readApiConfig(off).enabled);
	std::string flatOff = "api_enabled=0\napi_port=12345\n[smb:x]\nport=9028\n";
	const ApiConfig flat = readApiConfig(flatOff);
	CHECK(!flat.enabled);
	CHECK_EQ(flat.port, static_cast<uint16_t>(12345));
	std::string unset = "[api]\n";
	CHECK(readApiConfig(unset).bindAddress.empty());
	for(const std::string &line : Logger::instance().recent())
		CHECK(!has(line, "CANARY"));
	Logger::instance().setLevel(LogLevel::Off);
}

ORBISLINK_TEST(replies_that_are_not_its_api_are_named_so)
{
	std::string reply;
	int status = 200;
	FakeHttpServer server;
	server.setHandler([&reply, &status](const std::string &, const std::string &, const std::string &) {
		FakeHttpServer::Answer answer;
		answer.status = status;
		answer.body = reply;
		return answer;
	});
	server.start();
	const Client client("127.0.0.1", server.port());
	for(const char *text : { "<html>hello</html>", "[]", "{\"status\":\"0\"}", "{}", "" })
	{
		reply = text;
		CHECK(client.call("/api/v1/version").kind == Result::Kind::NotApi);
	}
	// No content type is required: a JSON object with a numeric status is enough.
	reply = R"({"status":0,"api_version":1,"shadowmount_version":"1.7","capabilities":[],"extra":{"x":1}})";
	CHECK(client.call("/api/v1/version").ok());
	// Past the route's cap.
	reply = "{\"status\":0,\"pad\":\"" + std::string(20000, 'a') + "\"}";
	CHECK(client.call("/api/v1/version").kind == Result::Kind::TooLarge);
	// Its own refusal.
	status = 409;
	reply = R"({"status":16,"error":"Device busy","error_reason":"game_active"})";
	const Result busy = client.call("/api/v1/games/unmount", titleBody("PPSA00001"));
	CHECK(busy.kind == Result::Kind::Failed);
	CHECK_EQ(busy.reason, std::string("game_active"));
	CHECK(!refusalText(busy.httpStatus, busy.reason).empty());
	CHECK(Client("127.0.0.1", test::closedPort()).call("/api/v1/version").kind == Result::Kind::Unreachable);
}

ORBISLINK_TEST(request_bodies_carry_only_checked_values)
{
	CHECK_EQ(titleBody("PPSA00000"), std::string("{\"title_id\":\"PPSA00000\"}"));
	for(const char *bad : { "PPSA0000", "ppsa00000", "PPSA00000\"", "PPSA00000\",\"confirm\":true", "../PPSA0", "" })
		CHECK(titleBody(bad).empty());
	CHECK(moveBody("PPSA00000", "/mnt/usb1/games") == "{\"title_id\":\"PPSA00000\",\"destination_dir\":\"/mnt/usb1/games\"}");
	for(const char *bad : { "smb://NAS", "/mnt/usb1/../../system", "games", "/system/x", "" })
		CHECK(moveBody("PPSA00000", bad).empty());
	CHECK(has(moveBody("PPSA00000", "/mnt/usb1/a\"b"), "a\\\"b"));
	CHECK_EQ(jobBody(7), std::string("{\"job_id\":7}"));
	CHECK_EQ(jobBody(0), std::string("{}"));
	CHECK_EQ(scanBody(), std::string("{\"reset_attempts\":true}"));
	CHECK(isImageName("Jogo.FFPKG") && isImageName("a.exfat") && !isImageName("a.ffpkg.orbislink-part") && !isImageName(".ffpkg"));
}

ORBISLINK_TEST(answers_of_both_versions_parse)
{
	Console v17;
	Settings settings = parseSettings(v17.client().call("/api/v1/settings").body);
	CHECK(settings.lanAccess && settings.apiEnabled);
	CHECK_EQ(settings.scanPaths.size(), static_cast<size_t>(1));
	CHECK_EQ(settings.autoRemoveDelaySeconds, static_cast<int64_t>(300));
	const Result scan = v17.client().call("/api/v1/scan", scanBody());
	CHECK(scan.ok());
	CHECK_EQ(v17.server.lastBodyTo("/api/v1/scan"), std::string("{\"reset_attempts\":true}"));
	const std::vector<std::string> images = parseImagePaths(v17.client().call("/api/v1/images").body);
	CHECK_EQ(images.size(), static_cast<size_t>(1));
	CHECK_EQ(images[0], std::string("/mnt/usb0/games/PPSA00001.ffpkg"));

	Console beta1(true);
	settings = parseSettings(beta1.client().call("/api/v1/settings").body);
	CHECK(!settings.lanAccess);
	CHECK(settings.scanPaths.empty());
	CHECK(beta1.client().call("/api/v1/scan", scanBody()).ok());
	const Result uninstall = beta1.client().call("/api/v1/games/uninstall", titleBody("PPSA00000"));
	CHECK(uninstall.ok());
	beta1.server.prefer("/api/v1/games/uninstall#busy");
	const Result busy = beta1.client().call("/api/v1/games/uninstall", titleBody("PPSA00000"));
	CHECK(busy.kind == Result::Kind::Failed);
	CHECK(busy.reason.empty()); // 1.7beta1 has no error_reason
	CHECK(!refusalText(busy.httpStatus, busy.reason).empty());
	Job job;
	CHECK(parseJob(beta1.client().call("/api/v1/games/storage/status", jobBody(7)).body, &job));
	CHECK_EQ(job.state, std::string("transferring"));
	CHECK(job.titleName.empty());
}

ORBISLINK_TEST(a_move_is_followed_by_its_id_to_the_end)
{
	Console v17;
	SavedMove saved;
	const MoveStart start = startMove(v17.client(), "PPSA00000", "/mnt/usb0/games/PPSA00000", "/mnt/usb1/games", &saved);
	CHECK(start.kind == MoveStart::Kind::Started);
	CHECK_EQ(saved.jobId, static_cast<int64_t>(7));
	CHECK_EQ(saved.lastState, std::string("preparing"));
	CHECK_EQ(saved.address, std::string("127.0.0.1"));
	for(const char *poll : { "poll_1_measuring", "poll_2_transferring", "poll_3_finalizing" })
	{
		v17.server.prefer(std::string("/api/v1/games/storage/status#") + poll);
		const MoveCheck check = checkMove(v17.client(), saved);
		CHECK(check.kind == MoveCheck::Kind::Running);
		CHECK_EQ(v17.server.lastBodyTo("/api/v1/games/storage/status"), std::string("{\"job_id\":7}"));
	}
	CHECK_EQ(saved.lastState, std::string("finalizing"));
	v17.server.prefer("/api/v1/games/storage/status#poll_4_completed");
	CHECK(checkMove(v17.client(), saved).kind == MoveCheck::Kind::Completed);
	v17.server.prefer("/api/v1/games/storage/status#poll_failed");
	const MoveCheck failed = checkMove(v17.client(), saved);
	CHECK(failed.kind == MoveCheck::Kind::Failed);
	CHECK_EQ(failed.job.resultReason, std::string("game_active"));
	// Nothing was ever cancelled or sent again by itself.
	CHECK_EQ(v17.server.hits("/api/v1/games/storage/cancel"), 0);
	CHECK_EQ(v17.server.hits("/api/v1/games/move"), 1);
}

ORBISLINK_TEST(a_move_lost_before_deleting_keeps_the_original)
{
	Console v17;
	SavedMove saved;
	CHECK(startMove(v17.client(), "PPSA00000", "/mnt/usb0/games/PPSA00000", "/mnt/usb1/games", &saved).kind
		== MoveStart::Kind::Started);
	v17.server.prefer("/api/v1/games/storage/status#poll_2_transferring");
	CHECK(checkMove(v17.client(), saved).kind == MoveCheck::Kind::Running);
	// The console restarted: only the last job is kept, ours answers 404.
	v17.server.prefer("/api/v1/games/storage/status#old_job_id");
	const MoveCheck lost = checkMove(v17.client(), saved);
	CHECK(lost.kind == MoveCheck::Kind::Lost);
	CHECK(!lost.deleting);
	CHECK_EQ(saved.lastState, std::string("transferring"));
}

ORBISLINK_TEST(a_move_lost_while_deleting_points_to_the_copy)
{
	Console v17;
	SavedMove saved;
	startMove(v17.client(), "PPSA00000", "/mnt/usb0/games/PPSA00000", "/mnt/usb1/games", &saved);
	v17.server.prefer("/api/v1/games/storage/status#poll_3_finalizing");
	checkMove(v17.client(), saved);
	v17.server.prefer("/api/v1/games/storage/status#old_job_id");
	const MoveCheck lost = checkMove(v17.client(), saved);
	CHECK(lost.kind == MoveCheck::Kind::Lost);
	CHECK(lost.deleting);
}

ORBISLINK_TEST(a_move_that_fails_while_deleting_points_to_the_copy)
{
	Console v17;
	SavedMove saved;
	startMove(v17.client(), "PPSA00000", "/mnt/usb0/games/PPSA00000", "/mnt/usb1/games", &saved);
	v17.server.prefer("/api/v1/games/storage/status#poll_2_transferring");
	checkMove(v17.client(), saved);
	v17.server.prefer("/api/v1/games/storage/status#poll_failed");
	const MoveCheck early = checkMove(v17.client(), saved);
	CHECK(early.kind == MoveCheck::Kind::Failed);
	CHECK(!early.deleting);
	CHECK_EQ(early.job.resultReason, std::string("game_active"));

	SavedMove late;
	startMove(v17.client(), "PPSA00000", "/mnt/usb0/games/PPSA00000", "/mnt/usb1/games", &late);
	v17.server.prefer("/api/v1/games/storage/status#poll_3_finalizing");
	checkMove(v17.client(), late);
	v17.server.prefer("/api/v1/games/storage/status#poll_failed");
	CHECK(checkMove(v17.client(), late).deleting);
}

ORBISLINK_TEST(a_look_for_it_names_what_answered)
{
	Console v17;
	Probe found = probe("127.0.0.1", nullptr, v17.server.port());
	CHECK(found.state == Probe::State::Answered);
	CHECK_EQ(found.version.apiVersion, 1);

	std::string reply = R"({"status":0,"api_version":2})";
	FakeHttpServer other;
	other.setHandler([&reply](const std::string &, const std::string &, const std::string &) {
		FakeHttpServer::Answer answer;
		answer.body = reply;
		return answer;
	});
	other.start();
	CHECK(probe("127.0.0.1", nullptr, other.port()).state == Probe::State::OtherApi);
	reply = "<html>router</html>";
	CHECK(probe("127.0.0.1", nullptr, other.port()).state == Probe::State::NotApi);
	// Silent, and no FTP to read its settings with: it can't tell.
	CHECK(probe("127.0.0.1", nullptr, test::closedPort()).state == Probe::State::NoFtp);
	// A loader's port is never asked, whoever listens there.
	const int before = other.connections();
	CHECK(probe("127.0.0.1", nullptr, 9021).state == Probe::State::Refused);
	CHECK(probe("192.0.2.10.example", nullptr, other.port()).state == Probe::State::Refused);
	CHECK_EQ(other.connections(), before);
}

// Its settings read over FTP, then its API asked: each state the console
// environment check can end in, against a server with and without SIZE.
ORBISLINK_TEST(a_look_through_ftp_tells_off_silent_absent_and_unknown_apart)
{
	for(const bool noSize : { false, true })
	{
		test::FakeFtpServer ftpServer;
		ftpServer.start();
		test::FakeFtpServer::Faults faults;
		faults.noSize = noSize;
		ftpServer.setFaults(faults);
		FtpClient::Config config;
		config.host = "127.0.0.1";
		config.port = ftpServer.port();
		config.maxRetries = 1;
		FtpClient ftp(config);
		const uint16_t silent = test::closedPort();

		// No settings file, no folder for it: not installed.
		CHECK(probe("127.0.0.1", &ftp, silent).state == Probe::State::Absent);

		ftpServer.makeFolder("/data/shadowmount");
		ftpServer.putFile(kConfigPath, "[api]\nenabled = off\nport = 10101\n");
		CHECK(probe("127.0.0.1", &ftp, silent).state == Probe::State::Off);

		// Its own file (1.7): on, on every address, and silent all the same.
		ftpServer.putFile(kConfigPath, readFile(std::string(SMP_FIXTURES) + "/config/config-1.7.ini"));
		Probe found = probe("127.0.0.1", &ftp, silent);
		CHECK(found.state == Probe::State::Silent);
		CHECK_EQ(found.api.bindAddress, std::string("0.0.0.0"));
		// 1.7beta1's flat file, its API for the console itself only.
		ftpServer.putFile(kConfigPath, readFile(std::string(SMP_FIXTURES) + "/config/config-1.7beta1.ini"));
		found = probe("127.0.0.1", &ftp, silent);
		CHECK(found.state == Probe::State::Silent);
		CHECK_EQ(found.api.bindAddress, std::string("127.0.0.1"));

		// The file is there, and reading it fails: unknown, not absent.
		faults.brokenRead = true;
		ftpServer.setFaults(faults);
		CHECK(probe("127.0.0.1", &ftp, silent).state == Probe::State::Unknown);
		faults.brokenRead = false;
		ftpServer.setFaults(faults);

		// Read, then asked on the port its file names.
		Console v17;
		ftpServer.putFile(kConfigPath, "[api]\nenabled = on\nport = " + std::to_string(v17.server.port()) + "\n");
		found = probe("127.0.0.1", &ftp);
		CHECK(found.state == Probe::State::Answered);
		CHECK_EQ(found.api.port, v17.server.port());
		// A loader's port named there is never asked.
		ftpServer.putFile(kConfigPath, readFile(std::string(SMP_FIXTURES) + "/config/config-loader-port.ini"));
		CHECK(probe("127.0.0.1", &ftp).state == Probe::State::Refused);
	}
}

ORBISLINK_TEST(uploads_fit_the_drive_they_go_to)
{
	Destination fat32;
	fat32.path = "/mnt/usb0/homebrew";
	fat32.filesystem = "msdosfs";
	Destination exfat = fat32;
	exfat.filesystem = "exfatfs";
	const int64_t largest = (int64_t(4) << 30) - 1;
	CHECK(uploadRefusal(fat32, "jogo-exemplo.ffpkg", largest) == UploadRefusal::None);
	CHECK(uploadRefusal(fat32, "jogo-exemplo.ffpkg", largest + 1) == UploadRefusal::TooLargeForFat32);
	CHECK(uploadRefusal(exfat, "jogo-exemplo.ffpkg", largest + 1) == UploadRefusal::None);
	// 255 bytes counts the suffix an image goes up under; other files go as they are.
	const std::string image = std::string(240 - 6, 'a') + ".ffpkg"; // 240 + 15 = 255
	CHECK(uploadRefusal(exfat, image, 1) == UploadRefusal::None);
	CHECK(uploadRefusal(exfat, "a" + image, 1) == UploadRefusal::NameTooLong);
	CHECK(uploadRefusal(exfat, std::string(255, 'b'), 1) == UploadRefusal::None);
	CHECK(uploadRefusal(exfat, std::string(256, 'b'), 1) == UploadRefusal::NameTooLong);
}

ORBISLINK_TEST(a_console_that_stops_answering_is_asked_again_never_cancelled)
{
	SavedMove saved;
	saved.address = "127.0.0.1";
	saved.jobId = 7;
	saved.titleId = "PPSA00000";
	saved.lastState = "transferring";
	const uint16_t port = test::closedPort();
	const MoveCheck check = checkMove(Client("127.0.0.1", port), saved);
	CHECK(check.kind == MoveCheck::Kind::NoAnswer);
	CHECK_EQ(saved.lastState, std::string("transferring"));
}

ORBISLINK_TEST(another_job_or_an_idle_slot_means_ours_is_gone)
{
	std::string reply;
	FakeHttpServer server;
	server.setHandler([&reply](const std::string &, const std::string &, const std::string &) {
		FakeHttpServer::Answer answer;
		answer.body = reply;
		return answer;
	});
	server.start();
	SavedMove saved;
	saved.jobId = 7;
	saved.titleId = "PPSA00000";
	saved.lastState = "transferring";
	reply = R"({"status":0,"job_id":8,"operation":"copy","state":"transferring","active":true,"title_id":"PPSA00001"})";
	CHECK(checkMove(Client("127.0.0.1", server.port()), saved).kind == MoveCheck::Kind::Lost);
	reply = R"({"status":0,"job_id":0,"state":"idle","active":false})";
	CHECK(checkMove(Client("127.0.0.1", server.port()), saved).kind == MoveCheck::Kind::Lost);
	// Ids start again at 1 after a reboot: the same id for another title, or
	// for a delete started from its web page, is not our move.
	for(const char *other : { R"({"status":0,"job_id":7,"operation":"delete","state":"completed","title_id":"PPSA00009"})",
			R"({"status":0,"job_id":7,"operation":"move","state":"completed","title_id":"PPSA00009"})",
			R"({"status":0,"job_id":7,"operation":"delete","state":"completed","title_id":"PPSA00000"})",
			R"({"status":0,"job_id":7,"operation":"move","state":"completed"})" })
	{
		reply = other;
		CHECK(checkMove(Client("127.0.0.1", server.port()), saved).kind == MoveCheck::Kind::Lost);
	}
	CHECK_EQ(saved.lastState, std::string("transferring"));
	reply = R"({"status":0,"job_id":7,"operation":"move","state":"completed","title_id":"PPSA00000"})";
	CHECK(checkMove(Client("127.0.0.1", server.port()), saved).kind == MoveCheck::Kind::Completed);
}

// A move that answers but never ends is asked about for as long as it runs,
// more slowly once nothing moves; it is never given up, cancelled or retried.
ORBISLINK_TEST(a_move_that_never_ends_is_followed_more_slowly_never_given_up)
{
	Follow follow;
	MoveCheck running;
	running.kind = MoveCheck::Kind::Running;
	running.job.state = "transferring";
	running.job.processedBytes = 1000;
	int64_t now = 0;
	CHECK_EQ(follow.next(running, now), 1000);
	for(now = 1000; now < 59000; now += 1000)
		CHECK_EQ(follow.next(running, now), 1000);
	CHECK(!follow.quiet);
	for(now = 60000; now < 3600000; now += 5000)
		CHECK_EQ(follow.next(running, now), 5000);
	CHECK(follow.quiet);
	CHECK(!follow.stalled());
	// Progress again: back to every second.
	running.job.processedBytes = 2000;
	CHECK_EQ(follow.next(running, now), 1000);
	CHECK(!follow.quiet);
	// Three missed answers: every 5 s, and an answer resets it.
	MoveCheck silent;
	silent.kind = MoveCheck::Kind::NoAnswer;
	CHECK_EQ(follow.next(silent, now), 1000);
	CHECK_EQ(follow.next(silent, now), 1000);
	CHECK_EQ(follow.next(silent, now), 5000);
	CHECK(follow.stalled());
	for(int i = 0; i < 1000; ++i)
		CHECK_EQ(follow.next(silent, now), 5000);
	CHECK_EQ(follow.next(running, now), 1000);
	CHECK(!follow.stalled());
}

// Mount, unmount and cancel against both versions' answers: what is sent,
// and the sentence each refusal gets (1.7beta1 gives no error_reason).
ORBISLINK_TEST(mount_unmount_and_cancel_answer_on_both_versions)
{
	for(bool beta1 : { false, true })
	{
		Console console(beta1);
		const Version version = versionOf(console);
		CHECK(version.has("mount_game") && version.has("unmount_game") && version.has("storage_job_cancel"));
		CHECK(console.client().call("/api/v1/games/mount", titleBody("PPSA00001")).ok());
		CHECK_EQ(console.server.lastBodyTo("/api/v1/games/mount"), std::string("{\"title_id\":\"PPSA00001\"}"));
		CHECK(console.client().call("/api/v1/games/unmount", titleBody("PPSA00001")).ok());
		CHECK(console.client().call("/api/v1/games/storage/cancel", jobBody(7)).ok());
		CHECK_EQ(console.server.lastBodyTo("/api/v1/games/storage/cancel"), std::string("{\"job_id\":7}"));

		console.server.prefer("/api/v1/games/mount#busy_game_active");
		Result busy = console.client().call("/api/v1/games/mount", titleBody("PPSA00001"));
		CHECK(busy.kind == Result::Kind::Failed);
		CHECK_EQ(refusalText(busy.httpStatus, busy.reason),
			std::string(beta1 ? "ShadowMountPlus is busy: try again in a moment."
							  : "A game is running: close it fully (not just go to the home screen) and try again."));
		console.server.prefer("/api/v1/games/mount#no_mount_tracker");
		busy = console.client().call("/api/v1/games/mount", titleBody("PPSA00001"));
		CHECK_EQ(refusalText(busy.httpStatus, busy.reason),
			std::string("ShadowMountPlus no longer has that game or job: refresh the list."));
		console.server.prefer("/api/v1/games/mount#mode_not_supported");
		busy = console.client().call("/api/v1/games/mount", titleBody("PPSA00001"));
		CHECK_EQ(refusalText(busy.httpStatus, busy.reason),
			std::string("ShadowMountPlus does not support this on that game."));
		console.server.prefer("/api/v1/games/unmount#busy_game_active");
		CHECK(console.client().call("/api/v1/games/unmount", titleBody("PPSA00001")).kind == Result::Kind::Failed);
		console.server.prefer("/api/v1/games/storage/cancel#not_cancellable");
		const Result late = console.client().call("/api/v1/games/storage/cancel", jobBody(7));
		CHECK(late.kind == Result::Kind::Failed);
		CHECK_EQ(late.error, std::string("Job is no longer cancellable"));
		// Never "rw": its own default mode only.
		CHECK(console.server.lastBodyTo("/api/v1/games/mount").find("mode") == std::string::npos);
	}
}

ORBISLINK_TEST(a_move_without_a_job_id_or_a_reply_is_checked_before_anything_else)
{
	std::string moveReply, current;
	bool drop = false;
	FakeHttpServer server;
	server.setHandler([&](const std::string &, const std::string &path, const std::string &) {
		FakeHttpServer::Answer answer;
		if(path == "/api/v1/games/move")
		{
			answer.status = 202;
			answer.body = moveReply;
			answer.close = drop;
		}
		else
			answer.body = current;
		return answer;
	});
	server.start();
	const Client client("127.0.0.1", server.port());
	// 202 without a job id, and a job for that title running: it is followed.
	moveReply = R"({"status":0,"operation":"move","state":"preparing","active":true})";
	current = R"({"status":0,"job_id":9,"operation":"move","state":"measuring","active":true,"title_id":"PPSA00000"})";
	SavedMove saved;
	MoveStart start = startMove(client, "PPSA00000", "/mnt/usb0/games/PPSA00000", "/mnt/usb1/games", &saved);
	CHECK(start.kind == MoveStart::Kind::Started);
	CHECK_EQ(saved.jobId, static_cast<int64_t>(9));
	CHECK_EQ(server.lastBodyTo("/api/v1/games/storage/status"), std::string("{}"));
	// The reply was lost and nothing runs for that title: unknown, not retried.
	drop = true;
	current = R"({"status":0,"job_id":0,"state":"idle","active":false})";
	SavedMove none;
	start = startMove(client, "PPSA00000", "/mnt/usb0/games/PPSA00000", "/mnt/usb1/games", &none);
	CHECK(start.kind == MoveStart::Kind::Unknown);
	CHECK_EQ(none.jobId, static_cast<int64_t>(0));
	CHECK_EQ(server.hits("/api/v1/games/move"), 2);
	// Another title's job is not ours.
	current = R"({"status":0,"job_id":4,"operation":"move","state":"transferring","active":true,"title_id":"PPSA00001"})";
	start = startMove(client, "PPSA00000", "/mnt/usb0/games/PPSA00000", "/mnt/usb1/games", &none);
	CHECK(start.kind == MoveStart::Kind::Unknown);
}

ORBISLINK_TEST(a_refused_move_says_why_and_saves_nothing)
{
	Console v17;
	for(const char *name : { "another_job_active", "installed_pkg", "unknown_title", "no_space" })
	{
		v17.server.prefer(std::string("/api/v1/games/move#") + name);
		SavedMove saved;
		const MoveStart start = startMove(v17.client(), "PPSA00000", "/mnt/usb0/games/PPSA00000", "/mnt/usb1/games", &saved);
		CHECK(start.kind == MoveStart::Kind::Refused);
		CHECK_EQ(saved.jobId, static_cast<int64_t>(0));
		CHECK(!refusalText(start.result.httpStatus, start.result.reason).empty());
	}
	CHECK_EQ(v17.server.hits("/api/v1/games/storage/status"), 0);
}

ORBISLINK_TEST(the_log_names_routes_only)
{
	Logger::instance().setLevel(LogLevel::Debug);
	Console v17;
	v17.client().call("/api/v1/games", "{\"include_size\":false}");
	bool named = false;
	for(const std::string &line : Logger::instance().recent(20))
	{
		named = named || has(line, "POST /api/v1/games -> 200");
		CHECK(!has(line, "127.0.0.1"));
		CHECK(!has(line, "Jogo de Exemplo"));
		CHECK(!has(line, "include_size"));
	}
	CHECK(named);
	Logger::instance().setLevel(LogLevel::Off);
}

TEST_MAIN()
