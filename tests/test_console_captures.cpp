// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Which of the console's files are its captures, against an FTP server in
// memory with a PS4's folders and a PS5's.
#include "fake_ftp_server.h"
#include "orbislink/captures/console_captures.h"
#include "test_support.h"

#include <algorithm>
#include <cstdlib>
#include <ctime>

using namespace orbislink;

namespace {

struct Rig
{
	test::FakeFtpServer server;
	std::string error;
	std::atomic<bool> stop { false };

	Rig()
	{
		CHECK(server.start());
		server.makeFolder("/user/home");
	}
	void put(const std::string &path)
	{
		server.makeFolder(path.substr(0, path.find_last_of('/')));
		server.putFile(path, "picture");
	}
	std::vector<Capture> list(bool ps5)
	{
		FtpClient::Config config;
		config.host = "127.0.0.1";
		config.port = server.port();
		config.maxRetries = 1;
		FtpClient ftp(config);
		error.clear();
		return listCaptures(ftp, ps5, &error, stop);
	}
};

// "kind game name" of each, in order of path.
std::string told(std::vector<Capture> captures)
{
	std::sort(captures.begin(), captures.end(), [](const Capture &a, const Capture &b) { return a.path < b.path; });
	std::string out;
	for(const Capture &capture : captures)
	{
		CHECK_EQ(capture.path.substr(capture.path.find_last_of('/') + 1), capture.name);
		CHECK_EQ(capture.size, static_cast<int64_t>(7));
		out += capture.kind + " " + (capture.game.empty() ? "-" : capture.game) + " " + capture.name + "\n";
	}
	return out;
}

} // namespace

ORBISLINK_TEST(a_ps4_has_photos_and_videos_by_game)
{
	Rig rig;
	rig.put("/user/av_contents/loose.png");
	rig.put("/user/av_contents/photo/CUSA00000/one.jpg");
	rig.put("/user/av_contents/photo/NPXS00000/share.jpg"); // on a PS4 the folder is the game, whatever it is
	rig.put("/user/av_contents/photo/loose.jpg");
	rig.put("/user/av_contents/photo/CUSA00000/.hidden.jpg");
	rig.put("/user/av_contents/photo/thumbnail/CUSA00000/small.jpg");
	rig.put("/user/av_contents/Thumbnails/CUSA00000/small.jpg");
	rig.put("/user/av_contents/video/CUSA00001/two.mp4");
	rig.put("/user/av_contents/video/a/b/c/fourth.mp4");
	rig.put("/user/av_contents/video/a/b/c/d/fifth.mp4"); // too deep
	CHECK_EQ(told(rig.list(false)), std::string("photo - loose.png\n"
		"photo CUSA00000 one.jpg\n"
		"photo NPXS00000 share.jpg\n"
		"photo - loose.jpg\n"
		"video CUSA00001 two.mp4\n"
		"video c fourth.mp4\n"));
	CHECK_EQ(rig.error, std::string());
}

ORBISLINK_TEST(only_pictures_and_videos_are_captures)
{
	Rig rig;
	for(const char *name : { "a.jpg", "b.JPEG", "c.png", "d.mp4", "e.webm", "f.MKV", "g.m4v", "h.gif", "i.txt", "jpg",
			"k.mp4.part" })
		rig.put(std::string("/user/av_contents/photo/CUSA00000/") + name);
	CHECK_EQ(told(rig.list(false)), std::string("photo CUSA00000 a.jpg\nphoto CUSA00000 b.JPEG\nphoto CUSA00000 c.png\n"
		"video CUSA00000 d.mp4\nvideo CUSA00000 e.webm\nvideo CUSA00000 f.MKV\nvideo CUSA00000 g.m4v\n"));
}

ORBISLINK_TEST(a_ps5_has_only_its_previews_to_read)
{
	Rig rig;
	const std::string root = "/user/av_contents";
	rig.put(root + "/photo/NPXS40087/NPXS40087/0/20250315_101112_000.dat");
	rig.put(root + "/photo/NPXS40087/NPXS40087/0/20250315_101112_000.meta");
	rig.put(root + "/video/NPXS40087/NPXS40087/0/20250315_101113_000.dat");
	rig.put(root + "/thumbnails/photo/NPXS40087/NPXS40087/0/20250315_101112_000.jpg.jpeg");
	rig.put(root + "/thumbnails/photo/NPXS40087/PPSA00000/20250316_101112_000.jpg.jpeg");
	rig.put("/user/home/10000000/screenshot/other.jpg"); // not looked at: there were some
	const std::vector<Capture> captures = rig.list(true);
	CHECK_EQ(told(captures), std::string("photo - 20250315_101112_000.jpg.jpeg\n"
		"photo PPSA00000 20250316_101112_000.jpg.jpeg\n"));
	CHECK_EQ(captures.front().game, std::string("PPSA00000")); // the newest first
}

ORBISLINK_TEST(a_ps5_without_previews_has_its_users_screenshots)
{
	Rig rig;
	rig.server.makeFolder("/user/av_contents/photo");
	rig.put("/user/home/10000000/screenshot/PPSA00000/one.jpg");
	rig.put("/user/home/10000000/screenshot/a/b/two.png");
	rig.put("/user/home/10000000/screenshot/a/b/c/three.png"); // too deep
	rig.put("/user/home/10000000/elsewhere/four.png");
	rig.put("/user/home/10000001/screenshot/five.dat");
	CHECK_EQ(told(rig.list(true)), std::string("photo PPSA00000 one.jpg\nphoto - two.png\n"));
	CHECK_EQ(rig.error, std::string());
	CHECK(rig.list(false).empty()); // a PS5's place, not a PS4's
}

ORBISLINK_TEST(a_folder_that_cannot_be_read)
{
	// The first one says why, and nothing else is tried in its place.
	Rig rig;
	rig.put("/user/av_contents/photo/CUSA00000/one.jpg");
	rig.put("/user/av_contents/video/CUSA00000/two.mp4");
	rig.put("/user/home/10000000/screenshot/three.jpg");
	test::FakeFtpServer::Faults faults;
	faults.brokenList = "/user/av_contents";
	rig.server.setFaults(faults);
	for(const bool ps5 : { false, true })
	{
		CHECK(rig.list(ps5).empty());
		CHECK(!rig.error.empty());
	}
	// One further in is passed over.
	faults.brokenList = "/user/av_contents/photo/CUSA00000";
	rig.server.setFaults(faults);
	CHECK_EQ(told(rig.list(false)), std::string("video CUSA00000 two.mp4\n"));
	CHECK_EQ(rig.error, std::string());

	rig.stop.store(true);
	CHECK(rig.list(false).empty());
}

// setenv() is POSIX's: without it, the clock the PC is set to is not known here.
#ifndef _WIN32
ORBISLINK_TEST(a_ps5_capture_is_dated_by_its_name)
{
	// What QDateTime::fromString() made of the same names (Qt 6.4.2, this
	// time zone), when it was what read them.
	setenv("TZ", "WET0WEST,M3.5.0/1,M10.5.0", 1);
	tzset();
	const std::pair<const char *, int64_t> names[] = {
		{ "20250315_101112_000.jpg", 1742033472 }, // winter
		{ "20250715_235959.jpg", 1752620399 },     // summer
		{ "20240229_000000.jpg", 1709164800 },
		{ "20250330_020000.jpg", 1743296400 },
		// No such date or time, 01:30 of the night the clocks go forward
		// among them, or no date at all: the listing's.
		{ "20250330_013000.jpg", 0 },
		{ "20250229_000000.jpg", 0 },
		{ "20250015_101112.jpg", 0 },
		{ "20251315_101112.jpg", 0 },
		{ "20250315_240000.jpg", 0 },
		{ "20250315_106000.jpg", 0 },
		{ "20250315_101160.jpg", 0 },
		{ "2025 315_101112.jpg", 0 },
		{ "20250315-101112.jpg", 0 },
		{ "20250315_10.jpg", 0 },
	};
	Rig rig;
	for(const auto &[name, when] : names)
		rig.put(std::string("/user/av_contents/photo/") + name);
	int64_t listed = 0;
	for(const Capture &capture : rig.list(false)) // a PS4's names are not read
	{
		CHECK(listed == 0 || capture.time == listed);
		listed = capture.time;
	}
	CHECK(listed > 0);
	const std::vector<Capture> captures = rig.list(true);
	CHECK_EQ(captures.size(), std::size(names));
	for(const auto &[name, when] : names)
	{
		const auto it = std::find_if(captures.begin(), captures.end(),
			[file = std::string(name)](const Capture &capture) { return capture.name == file; });
		CHECK(it != captures.end());
		CHECK_EQ(it->name + " " + std::to_string(it->time), std::string(name) + " " + std::to_string(when != 0 ? when : listed));
	}
}
#endif

TEST_MAIN()
