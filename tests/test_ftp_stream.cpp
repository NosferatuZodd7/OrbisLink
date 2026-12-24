// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A file of the console read bit by bit over one transfer, against an FTP
// server in memory that counts the logins, the RETRs and the bytes it sent.
#include "fake_ftp_server.h"
#include "orbislink/ftp/ftp_stream.h"
#include "test_support.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <random>
#include <thread>

using namespace orbislink;

namespace {

constexpr int64_t kMiB = 1024 * 1024;
const std::string kVideo = "/user/av_contents/video/CUSA00000/clip.mp4";

std::string noise(int64_t size)
{
	std::mt19937 random(7);
	std::string bytes(static_cast<size_t>(size), '\0');
	for(char &byte : bytes)
		byte = static_cast<char>(random());
	return bytes;
}

struct Rig
{
	test::FakeFtpServer server;
	test::FakeFtpServer::Faults faults;
	FtpClient::Config config;
	std::string video;
	std::unique_ptr<FtpStream> stream; // gone before the server

	explicit Rig(int64_t size) : video(noise(size))
	{
		CHECK(server.start());
		put(kVideo, video);
		config.host = "127.0.0.1";
		config.port = server.port();
		open();
	}
	void put(const std::string &path, const std::string &bytes)
	{
		server.makeFolder(path.substr(0, path.find_last_of('/')));
		server.putFile(path, bytes);
	}
	void open() { stream = std::make_unique<FtpStream>(config, kVideo, static_cast<int64_t>(video.size())); }
	// `count` bytes from `from` are the file's, asked for 64 KiB at a time.
	void checkRead(int64_t from, int64_t count)
	{
		std::vector<uint8_t> bytes;
		for(int64_t at = from; at < from + count;)
		{
			const size_t want = static_cast<size_t>(std::min<int64_t>(from + count - at, 64 * 1024));
			if(!stream->read(at, want, &bytes))
				orbislink_test::failCheck("read", __FILE__, __LINE__, "at " + std::to_string(at) + ": " + stream->error());
			CHECK(!bytes.empty() && bytes.size() <= want);
			CHECK(std::equal(bytes.begin(), bytes.end(), reinterpret_cast<const uint8_t *>(video.data()) + at));
			at += static_cast<int64_t>(bytes.size());
		}
	}
	// What the server has sent, once it stops sending.
	int64_t sentWhenHeldBack() const
	{
		int64_t before = -1;
		while(before != server.sent())
		{
			before = server.sent();
			std::this_thread::sleep_for(std::chrono::milliseconds(200));
		}
		return before;
	}
};

// RETR gets no answer until `release`.
std::function<std::string(const std::string &)> silentRetr(std::shared_ptr<std::atomic<bool>> release)
{
	return [release](const std::string &line) -> std::string {
		while(line.rfind("RETR", 0) == 0 && !release->load())
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		return "";
	};
}

int64_t millisSince(std::chrono::steady_clock::time_point start)
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
}

} // namespace

ORBISLINK_TEST(a_file_read_through_is_one_login_and_one_transfer)
{
	Rig rig(9 * kMiB + 12345);
	rig.checkRead(0, 9 * kMiB + 12345);
	CHECK_EQ(rig.server.count("USER"), 1);
	CHECK_EQ(rig.server.count("RETR"), 1);
	CHECK_EQ(rig.server.count("REST"), 0);

	// The end is no failure: no bytes, and nothing to say.
	std::vector<uint8_t> bytes { 1 };
	CHECK(!rig.stream->read(9 * kMiB + 12345, 10, &bytes));
	CHECK(bytes.empty());
	CHECK_EQ(rig.stream->error(), std::string());

	// A transfer that got to the end leaves the login for the next. Many times:
	// whether its end came along with its last bytes is chance.
	for(int64_t back = 1; back <= 40; ++back)
		rig.checkRead(7 * kMiB - back, 2 * kMiB + 12345 + back);
	CHECK_EQ(rig.server.count("USER"), 1);
	CHECK_EQ(rig.server.count("RETR"), 41);
}

ORBISLINK_TEST(a_jump_starts_another_transfer_there)
{
	Rig rig(24 * kMiB);
	rig.checkRead(0, kMiB);
	rig.checkRead(20 * kMiB + 3, kMiB); // forwards
	CHECK_EQ(rig.server.count("REST " + std::to_string(20 * kMiB + 3)), 1);
	rig.checkRead(5 * kMiB + 1, 3 * kMiB); // backwards
	CHECK_EQ(rig.server.count("REST " + std::to_string(5 * kMiB + 1)), 1);
	CHECK_EQ(rig.server.count("RETR"), 3);
	rig.checkRead(24 * kMiB - 7, 7);
	CHECK_EQ(rig.server.count("RETR"), 4);
}

ORBISLINK_TEST(a_paused_video_holds_the_console_back)
{
	Rig rig(64 * kMiB);
	rig.config.idleTimeoutSeconds = 1; // the pause is longer: it is not the console that is idle
	rig.open();
	rig.checkRead(0, 3 * kMiB);
	// Past what was read: this side's 1.5 MiB, up to 1 in its socket, and what
	// the server's own socket holds (up to 4 MiB on Linux).
	CHECK(rig.sentWhenHeldBack() < 10 * kMiB);
	std::this_thread::sleep_for(std::chrono::milliseconds(2500));
	CHECK(rig.server.sent() < 10 * kMiB); // Windows lets a little more through by and by

	// Megabytes are waiting: no read takes more than the buffer holds.
	std::vector<uint8_t> bytes;
	for(int64_t at = 3 * kMiB; at < 10 * kMiB; at += static_cast<int64_t>(bytes.size()))
	{
		CHECK(rig.stream->read(at, 64 * kMiB, &bytes));
		CHECK(static_cast<int64_t>(bytes.size()) <= kMiB);
	}
	CHECK_EQ(rig.server.count("RETR"), 1);
}

ORBISLINK_TEST(a_transfer_that_broke_off_goes_on_where_it_was)
{
	// Right behind its bytes, while a read waits for more, and in a pause.
	for(const auto &[stallMs, pauseMs] : { std::pair(0, 0), std::pair(300, 0), std::pair(300, 600) })
	{
		Rig rig(4 * kMiB);
		rig.faults.readStopsAt = 2 * kMiB + 77;
		rig.faults.readStallMs = stallMs;
		rig.server.setFaults(rig.faults);
		rig.checkRead(0, 2 * kMiB + 77);
		std::this_thread::sleep_for(std::chrono::milliseconds(pauseMs));
		rig.checkRead(2 * kMiB + 77, 2 * kMiB - 77);
		CHECK_EQ(rig.server.count("RETR"), 2);
		CHECK_EQ(rig.server.count("REST " + std::to_string(2 * kMiB + 77)), 1);
	}
}

ORBISLINK_TEST(a_second_failure_in_a_row_is_said)
{
	for(const int stallMs : { 0, 300 })
	{
		Rig rig(4 * kMiB);
		rig.faults.readStopsAt = 2 * kMiB;
		rig.faults.readStallMs = stallMs;
		auto transfers = std::make_shared<std::atomic<int>>(0);
		rig.faults.instead = [transfers](const std::string &line) {
			return line.rfind("RETR", 0) == 0 && ++*transfers > 1 ? "425 no data connection" : "";
		};
		rig.server.setFaults(rig.faults);
		rig.checkRead(0, 2 * kMiB);
		std::vector<uint8_t> bytes { 1 };
		CHECK(!rig.stream->read(2 * kMiB, 100, &bytes));
		CHECK(bytes.empty());
		CHECK(!rig.stream->error().empty());
		CHECK_EQ(rig.server.count("RETR"), 2);

		// The console back: so is the video.
		rig.server.setFaults({});
		rig.checkRead(2 * kMiB, 2 * kMiB);
	}
}

ORBISLINK_TEST(a_cancel_ends_a_read_that_waits)
{
	// For bytes, then for the answer to RETR.
	for(const bool answered : { true, false })
	{
		Rig rig(4 * kMiB);
		auto release = std::make_shared<std::atomic<bool>>(false);
		if(answered)
		{
			rig.faults.readStopsAt = 1000;
			rig.faults.readStallMs = 60000;
		}
		else
			rig.faults.instead = silentRetr(release);
		rig.server.setFaults(rig.faults);
		if(answered)
			rig.checkRead(0, 1000);
		std::atomic<int64_t> cancelledAt { 0 };
		const auto start = std::chrono::steady_clock::now();
		std::thread other([&]() {
			std::this_thread::sleep_for(std::chrono::milliseconds(300));
			cancelledAt.store(millisSince(start));
			rig.stream->cancel();
		});
		std::vector<uint8_t> bytes;
		const bool read = rig.stream->read(answered ? 1000 : 0, 100, &bytes);
		const int64_t returned = millisSince(start);
		other.join();
		release->store(true);
		CHECK(!read);
		CHECK_EQ(rig.stream->error(), std::string("Operation cancelled."));
		CHECK(cancelledAt.load() >= 300 && returned - cancelledAt.load() < 300);
		CHECK(!rig.stream->read(0, 100, &bytes)); // for good
	}
}

ORBISLINK_TEST(closing_never_waits_for_the_console)
{
	// Halfway, the console silent.
	Rig rig(4 * kMiB);
	rig.faults.readStopsAt = 1000;
	rig.faults.readStallMs = 60000;
	rig.server.setFaults(rig.faults);
	rig.checkRead(0, 1000);
	auto start = std::chrono::steady_clock::now();
	rig.stream.reset();
	CHECK(millisSince(start) < 500);

	// Halfway, the console held back in the middle of sending.
	rig.server.setFaults({});
	rig.open();
	rig.checkRead(0, 1000);
	start = std::chrono::steady_clock::now();
	rig.stream.reset();
	CHECK(millisSince(start) < 500);

	// At the end of the file, the connection at rest: a QUIT is not answered.
	rig.faults = {};
	rig.faults.instead = [](const std::string &line) -> std::string {
		if(line == "QUIT")
			std::this_thread::sleep_for(std::chrono::seconds(3));
		return "";
	};
	rig.server.setFaults(rig.faults);
	rig.open();
	rig.checkRead(0, 4 * kMiB);
	start = std::chrono::steady_clock::now();
	rig.stream.reset();
	CHECK(millisSince(start) < 500);
}

ORBISLINK_TEST(a_last_word_that_never_comes_holds_nothing)
{
	// Every byte is here, the "226" is not: the end of a video is not kept back for it.
	for(const bool cancelled : { false, true })
	{
		Rig rig(3000);
		rig.faults.lastWordMs = 60000;
		rig.server.setFaults(rig.faults);
		std::thread other;
		if(cancelled)
			other = std::thread([&rig]() {
				std::this_thread::sleep_for(std::chrono::milliseconds(200));
				rig.stream->cancel();
			});
		std::vector<uint8_t> bytes;
		auto start = std::chrono::steady_clock::now();
		const bool read = rig.stream->read(0, 3000, &bytes);
		CHECK(millisSince(start) < 4000);
		if(other.joinable())
			other.join();
		CHECK(cancelled || (read && bytes.size() == 3000));
		start = std::chrono::steady_clock::now();
		rig.stream.reset();
		CHECK(millisSince(start) < 500);
	}
}

ORBISLINK_TEST(a_console_gone_silent_is_given_up)
{
	// In the middle of the bytes, or before the answer to RETR.
	for(const int64_t from : { 1000, 0 })
	{
		Rig rig(4 * kMiB);
		rig.config.idleTimeoutSeconds = 1;
		rig.open();
		auto release = std::make_shared<std::atomic<bool>>(false);
		rig.faults.readStopsAt = from;
		rig.faults.readStallMs = 60000;
		if(from == 0)
			rig.faults.instead = silentRetr(release);
		rig.server.setFaults(rig.faults);
		rig.checkRead(0, from);
		std::vector<uint8_t> bytes;
		const auto start = std::chrono::steady_clock::now();
		const bool read = rig.stream->read(from, 100, &bytes);
		const int64_t took = millisSince(start);
		release->store(true);
		CHECK(!read);
		CHECK(took >= 900 && took < 12000);
		CHECK(!rig.stream->error().empty());
		CHECK_EQ(rig.server.count("RETR"), 1); // not waited for again
	}
}

ORBISLINK_TEST(a_server_without_rest_reads_from_the_start_only)
{
	Rig rig(4 * kMiB);
	rig.faults.instead = [](const std::string &line) { return line.rfind("REST", 0) == 0 ? "502 not implemented" : ""; };
	rig.server.setFaults(rig.faults);
	rig.checkRead(0, 2 * kMiB);
	std::vector<uint8_t> bytes;
	CHECK(!rig.stream->read(10, 100, &bytes));
	CHECK(bytes.empty());
	CHECK_EQ(rig.stream->error(), std::string("The console's FTP server cannot start in the middle of a file."));
	CHECK_EQ(rig.server.count("REST"), 1); // its answer: not asked again
	rig.checkRead(0, 4 * kMiB);
}

ORBISLINK_TEST(a_file_of_another_size_is_never_passed_off_as_the_one_listed)
{
	std::vector<uint8_t> bytes;
	for(const bool noSize : { false, true })
		for(const int64_t size : { int64_t(0), 2 * kMiB - 1, 2 * kMiB + 1 })
		{
			Rig rig(2 * kMiB);
			rig.faults.noSize = noSize;
			rig.server.setFaults(rig.faults);
			rig.put(kVideo, noise(size));
			int64_t at = 0;
			while(rig.stream->read(at, kMiB, &bytes))
				at += static_cast<int64_t>(bytes.size());
			// Found out at once from a server that says the size, else at the end.
			CHECK(noSize || at == 0);
			CHECK(at < 2 * kMiB);
			CHECK(rig.stream->error().find("changed") != std::string::npos);
		}

	// Changed while it was watched, and seen at the next jump.
	Rig rig(8 * kMiB);
	rig.checkRead(0, 100);
	rig.put(kVideo, noise(3 * kMiB));
	for(const int64_t offset : { 2 * kMiB, 3 * kMiB, 6 * kMiB })
	{
		CHECK(!rig.stream->read(offset, 100, &bytes));
		CHECK(rig.stream->error().find("changed") != std::string::npos);
	}
	CHECK(!rig.stream->read(-1, 100, &bytes));
}

ORBISLINK_TEST(a_name_is_asked_for_as_it_is)
{
	Rig rig(3000);
	const std::string bytes = rig.video;
	for(const char *name : { "a b.mp4", "ação é.mp4", "50%.mp4", "#1 100%25.mp4", "a+b?c;type=a.mp4" })
	{
		const std::string path = std::string("/user/av_contents/video/Jogo #1 é 5%/") + name;
		rig.put(path, bytes);
		rig.stream = std::make_unique<FtpStream>(rig.config, path, 3000);
		rig.checkRead(0, 1000);
		rig.checkRead(2000, 1000);
	}
	rig.stream = std::make_unique<FtpStream>(rig.config, "/user/av_contents/none.mp4", 3000);
	std::vector<uint8_t> none;
	CHECK(!rig.stream->read(0, 100, &none));
	CHECK(!rig.stream->error().empty());
	CHECK_EQ(rig.server.count("RETR none.mp4"), 0); // SIZE said it already
}

TEST_MAIN()
