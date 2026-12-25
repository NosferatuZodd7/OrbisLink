// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Reading what a console has over its FTP: a "no" of the server is an answer,
// silence and a dropped connection are not, and the reading can be ended at any
// moment, also while the server says nothing.
#include "fake_ftp_server.h"
#include "orbislink/ftp/ftp_client.h"
#include "orbislink/library/installed_titles.h"
#include "orbislink/library/shelf.h"
#include "test_support.h"

#include <atomic>
#include <chrono>
#include <thread>

using namespace orbislink;
using namespace orbislink::library;

namespace {

struct Rig
{
	test::FakeFtpServer server;
	test::FakeFtpServer::Faults faults;

	Rig()
	{
		server.start();
		server.makeFolder("/user/app/CUSA00001");
	}
	FtpClient::Config config() const
	{
		FtpClient::Config config;
		config.host = "127.0.0.1";
		config.port = server.port();
		config.maxRetries = 1;
		return config;
	}
};

bool lists(const std::string &line) { return line.rfind("LIST", 0) == 0 || line.rfind("MLSD", 0) == 0; }

} // namespace

ORBISLINK_TEST(a_no_is_an_answer_and_a_dropped_connection_is_not)
{
	Rig rig;
	FtpClient ftp(rig.config());
	FtpSource source(ftp);
	std::vector<ShelfEntry> entries;
	CHECK(source.list("/user/app", &entries, nullptr) && entries.size() == 1 && !source.lost());
	CHECK(!source.list("/user/patch", &entries, nullptr));
	CHECK(!source.lost());
	// Entered, and then refused by LIST: a no as well. One that may be otherwise in a moment is not.
	rig.faults.instead = [](const std::string &line) { return lists(line) ? "550 Permission denied" : ""; };
	rig.server.setFaults(rig.faults);
	CHECK(!source.list("/user/app", &entries, nullptr) && !source.lost());
	{
		FtpSource busy(ftp);
		rig.faults.instead = [](const std::string &line) { return lists(line) ? "425 try later" : ""; };
		rig.server.setFaults(rig.faults);
		CHECK(!busy.list("/user/app", &entries, nullptr) && busy.lost());
	}
	rig.faults.instead = [](const std::string &line) { return lists(line) ? "close" : ""; };
	rig.server.setFaults(rig.faults);
	CHECK(!source.list("/user/app", &entries, nullptr));
	CHECK(source.lost());
}

ORBISLINK_TEST(a_stopped_client_does_not_wait_for_a_silent_server)
{
	Rig rig;
	std::atomic<bool> asked { false }, over { false };
	rig.faults.instead = [&](const std::string &line) -> std::string {
		if(!lists(line))
			return "";
		asked.store(true);
		while(!over.load())
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
		return "close";
	};
	rig.server.setFaults(rig.faults);
	FtpClient ftp(rig.config());
	FtpResult result;
	std::thread reading([&]() { result = ftp.list("/user/app", nullptr); });
	while(!asked.load())
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	const auto start = std::chrono::steady_clock::now();
	ftp.stop();
	reading.join();
	const auto next = ftp.list("/user/app", nullptr); // and nothing more is begun
	const auto took = std::chrono::steady_clock::now() - start;
	over.store(true);
	CHECK(!result.ok && result.cancelled && !next.ok && next.cancelled);
	CHECK(took < std::chrono::seconds(5));
}

ORBISLINK_TEST(a_folder_of_one_game_that_is_refused_is_said_to_be_unread)
{
	Rig rig;
	for(const char *folder : { "/user/app/CUSA00002", "/user/addcont/CUSA00001/EXTRA1", "/user/addcont/CUSA00002/EXTRA2", "/user/patch/CUSA00001" })
		rig.server.makeFolder(folder);
	rig.server.putFile("/user/app/CUSA00001/app.pkg", "xxxx");
	rig.server.putFile("/user/app/CUSA00002/app.pkg", "xxxx");
	rig.server.putFile("/user/addcont/CUSA00001/EXTRA1/ac.pkg", "xx");
	rig.server.putFile("/user/addcont/CUSA00002/EXTRA2/ac.pkg", "xx");
	std::string at, refused;
	rig.faults.instead = [&](const std::string &line) -> std::string {
		if(line.rfind("USER", 0) == 0)
			at.clear(); // another connection
		if(line.rfind("CWD ", 0) == 0)
			at = line[4] == '/' ? line.substr(4) : at + "/" + line.substr(4);
		while(!at.empty() && at.back() == '/')
			at.pop_back();
		return lists(line) && at == refused ? "550 Permission denied" : "";
	};
	rig.server.setFaults(rig.faults);
	for(const char *folder : { "none", "/user/addcont/CUSA00001", "/user/addcont/CUSA00001/EXTRA1", "/user/patch/CUSA00001" })
	{
		refused = folder;
		FtpClient ftp(rig.config());
		FtpSource source(ftp);
		const std::vector<InstalledTitle> titles = readInstalled(source);
		CHECK_EQ(titles.size(), size_t(2));
		CHECK(!source.lost());
		const std::string dir = "/user/addcont/CUSA00001";
		CHECK(titles[0].unread == (refused == "none" ? std::set<std::string>()
				: std::set<std::string> { refused == dir ? "addon" : refused == dir + "/EXTRA1" ? "addon/EXTRA1" : "patch" }));
		CHECK_EQ(titles[0].parts.size(), size_t(refused == "none" || refused == "/user/patch/CUSA00001" ? 2 : 1));
		CHECK(titles[1].unread.empty() && titles[1].parts.size() == 2);
	}
}

TEST_MAIN()
