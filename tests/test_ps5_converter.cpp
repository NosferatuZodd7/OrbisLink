// SPDX-License-Identifier: AGPL-3.0-or-later
//
// ps5upload's converter downloaded from its author's release: only the file
// whose SHA-256 is written in the source ever gets its name, whatever the
// server or the connection does. Everything here is made up, on 127.0.0.1.
#include "orbislink/pkg/ps5_converter.h"
#include "orbislink/update/sha256.h"
#include "stepped_server.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <limits>
#include <set>
#include <thread>

#ifdef __linux__
#include <sys/resource.h>
#endif

using namespace orbislink;
using namespace orbislink_test;
namespace fs = std::filesystem;

namespace {

const std::string kProgram = std::string(200000, 'p') + "the converter, made up";

struct Rig
{
	fs::path dir = fs::temp_directory_path()
		/ ("orbislink-converter-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	std::string error;

	~Rig()
	{
		std::error_code ec;
		fs::remove_all(dir, ec);
	}
	static ConverterRelease release(const std::string &url)
	{
		return { "2.0", url, sha256Hex(kProgram), static_cast<int64_t>(kProgram.size()) };
	}
	bool fetch(const std::string &url, const std::function<bool(int64_t, int64_t)> &progress = nullptr)
	{
		error.clear();
		return fetchConverter(dir.u8string(), release(url), progress, &error, 2);
	}
	// Every file there, from the converter's folder.
	std::set<std::string> files() const
	{
		std::set<std::string> names;
		for(const auto &file : fs::recursive_directory_iterator(dir))
			if(file.is_regular_file())
				names.insert(fs::relative(file.path(), dir).generic_u8string());
		return names;
	}
	void write(const std::string &name, const std::string &text) const
	{
		fs::create_directories((dir / name).parent_path());
		std::ofstream(dir / name, std::ios::binary) << text;
	}
};

using Files = std::set<std::string>;
#ifdef _WIN32
const std::string kPlace = "2.0/ps5upload-engine.exe";
#else
const std::string kPlace = "2.0/ps5upload-engine";
#endif

} // namespace

// The addresses are GitHub's over https and nothing is offered without its sum.
ORBISLINK_TEST(each_release_is_pinned)
{
	for(const ConverterRelease &release : converterReleases())
	{
		CHECK(release.url.rfind("https://github.com/phantomptr/ps5upload/releases/download/v" + release.version + "/", 0) == 0);
		CHECK_EQ(release.sha256.size(), size_t(64));
		CHECK(release.size > 100'000'000);
	}
}

ORBISLINK_TEST(the_right_file_gets_its_place_and_the_version_before_goes)
{
	Rig rig;
	rig.write("1.0/ps5upload-engine", "the version before");
	Server server({ whole(kProgram) });
	int64_t last = 0, of = 0;
	CHECK(rig.fetch(server.address, [&](int64_t done, int64_t total) { last = done; of = total; return true; }));
	CHECK_EQ(rig.error, std::string());
	CHECK_EQ(of, static_cast<int64_t>(kProgram.size()));
	CHECK(last <= of);
	CHECK(rig.files() == Files({ kPlace }));
	const std::string place = converterPath(rig.dir.u8string(), Rig::release({}));
	CHECK(converterFile(place, Rig::release({})) == ConverterFile::Right);
#ifndef _WIN32
	CHECK((fs::status(place).permissions() & fs::perms::owner_exec) != fs::perms::none);
#endif
	// There already: nothing is asked.
	CHECK(rig.fetch("http://127.0.0.1:1/"));
	// Changed by anyone since: not it any more, though as long as before.
	rig.write(kPlace, std::string(kProgram.size(), 'x'));
	CHECK(converterFile(place, Rig::release({})) == ConverterFile::Other);
}

ORBISLINK_TEST(another_file_is_never_used)
{
	Rig rig;
	rig.write("1.0/ps5upload-engine", "the version before");
	const Files before { "1.0/ps5upload-engine" };
	std::string changed = kProgram;
	changed[1000] = 'q';
	Server server({ whole(changed), whole(kProgram.substr(1)), whole(kProgram + "and more"),
		[](socket_t client, const std::string &) { say(client, head(3, "404 Not Found") + "no."); } });
	for(const char *why : { "what came is not", "what came is not", "what came is not", "the server answered 404" })
	{
		CHECK(!rig.fetch(server.address));
		CHECK(rig.error.find(why) != std::string::npos);
		CHECK(rig.files() == before);
	}
}

ORBISLINK_TEST(a_redirect_out_of_https_is_not_followed)
{
	Rig rig;
	Server elsewhere({ whole(kProgram) });
	Server server({ [&](socket_t client, const std::string &) {
		say(client, head(0, "302 Found", "Location: " + elsewhere.address + "\r\n"));
	} });
	CHECK(!rig.fetch(server.address));
	CHECK(!rig.error.empty());
	server.end();
	CHECK(elsewhere.asked.empty());
	CHECK_EQ(rig.files().count(kPlace), size_t(0));
	CHECK(Rig().fetch(elsewhere.address)); // it would have had it
}

ORBISLINK_TEST(a_download_cut_short_goes_on_from_there)
{
	Rig rig;
	Server server({ cut(kProgram, 90000), rest(kProgram) });
	CHECK(!rig.fetch(server.address));
	CHECK(!rig.error.empty());
	CHECK(rig.files() == Files({ kPlace + ".part" }));
	CHECK(rig.fetch(server.address));
	CHECK(server.asked[1].find("Range: bytes=90000-") != std::string::npos);
	CHECK(rig.files() == Files({ kPlace }));
}

ORBISLINK_TEST(a_slow_server_is_waited_for_and_a_silent_one_is_not)
{
	Rig rig;
	Server server({ [](socket_t client, const std::string &) {
						say(client, head(kProgram.size()) + kProgram.substr(0, kProgram.size() - 8));
						for(size_t i = kProgram.size() - 8; i < kProgram.size(); ++i)
						{
							std::this_thread::sleep_for(std::chrono::milliseconds(400));
							say(client, kProgram.substr(i, 1));
						}
					},
		[](socket_t client, const std::string &) {
			untilGone(client);
		} });
	CHECK(rig.fetch(server.address));
	const auto start = std::chrono::steady_clock::now();
	CHECK(!Rig().fetch(server.address));
	CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(10));
}

ORBISLINK_TEST(a_cancel_keeps_what_came_for_the_next_time)
{
	Rig rig;
	Server server({ held(kProgram, 90000) });
	CHECK(!rig.fetch(server.address, [](int64_t done, int64_t) { return done < 50000; }));
	CHECK_EQ(rig.error, std::string("cancelled"));
	CHECK(rig.files() == Files({ kPlace + ".part" }));
}

ORBISLINK_TEST(a_disk_without_room_is_said_before_anything_is_asked)
{
	Rig rig;
	ConverterRelease big = Rig::release("http://127.0.0.1:1/");
	big.size = std::numeric_limits<int64_t>::max() / 2;
	CHECK(!fetchConverter(rig.dir.u8string(), big, nullptr, &rig.error, 2));
	CHECK(rig.error.find("not enough free space") != std::string::npos);
	// One that cannot be written to.
	fs::create_directories(rig.dir / (kPlace + ".part"));
	CHECK(!rig.fetch("http://127.0.0.1:1/"));
	CHECK(rig.error.find("it could not be written on this PC; is the disk full? (") != std::string::npos);
}

// More than it can be: not taken until the disk is full.
ORBISLINK_TEST(a_download_longer_than_it_can_be_is_stopped)
{
	Rig rig;
	size_t sent = 0;
	Server server({ [&sent](socket_t client, const std::string &) {
		say(client, "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n");
		for(const std::string more(1 << 20, 'x'); sent < 256u << 20; sent += more.size())
			if(say(client, more) < 0)
				break;
	} });
	CHECK(!rig.fetch(server.address));
	CHECK(rig.error.find("what came is not the file") != std::string::npos);
	server.end();
	CHECK(sent < 64u << 20);
	CHECK(rig.files().empty());
}

#ifdef __linux__
// An antivirus took it, or it is not there for any other reason: not "another file". (Windows lets nobody delete a file being written.)
ORBISLINK_TEST(a_file_that_goes_as_it_comes_is_said_so)
{
	Rig rig;
	Server server({ whole(kProgram) });
	CHECK(!rig.fetch(server.address, [&rig](int64_t done, int64_t total) {
		if(done == total)
			fs::remove(rig.dir / (kPlace + ".part"));
		return true;
	}));
	CHECK_EQ(rig.error, std::string(kConverterTaken));
}

// What cannot be read for now is neither deleted nor downloaded again.
ORBISLINK_TEST(a_file_another_program_holds_is_waited_for_and_left)
{
	Rig rig;
	rig.write(kPlace, kProgram);
	const std::string place = converterPath(rig.dir.u8string(), Rig::release({}));
	rlimit files {};
	::getrlimit(RLIMIT_NOFILE, &files);
	const auto openable = [&files](rlim_t count) {
		const rlimit now { count, files.rlim_max };
		::setrlimit(RLIMIT_NOFILE, &now);
	};
	openable(0);
	const ConverterFile seen = converterFile(place, Rig::release({}));
	const bool fetched = rig.fetch("http://127.0.0.1:1/");
	const std::string why = rig.error;
	// For a moment only: it is the right one after all.
	std::thread later([&]() { std::this_thread::sleep_for(std::chrono::milliseconds(600)); openable(files.rlim_cur); });
	const ConverterFile after = converterFile(place, Rig::release({}));
	later.join();
	CHECK(seen == ConverterFile::Unread);
	CHECK(!fetched);
	CHECK_EQ(why, std::string(kConverterInUse));
	CHECK(after == ConverterFile::Right);
	CHECK(rig.files() == Files({ kPlace }));
}
#endif

int main()
{
	return orbislink_test::runAll();
}
