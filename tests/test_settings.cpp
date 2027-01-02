// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/queue/saved_queues.h"
#include "orbislink/settings/settings_store.h"
#include "test_support.h"

#include <algorithm>
#include <chrono>
#include <cmath>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>
#include <thread>
#ifdef _WIN32
#include <share.h>
#else
#include <unistd.h>
#endif

using namespace orbislink;

namespace {

std::string contentOf(const std::string &path)
{
	std::ifstream file(std::filesystem::u8path(path), std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

void put(const std::string &path, const std::string &content)
{
	std::ofstream(std::filesystem::u8path(path), std::ios::binary | std::ios::trunc) << content;
}

std::string settingsAt(const std::string &address)
{
	Settings settings;
	settings.consoleAddress = address;
	return settings.toJson();
}

// A folder of its own, gone at the end.
struct Folder
{
	std::filesystem::path path = std::filesystem::temp_directory_path() / ("orbislink-settings-" + randomToken(6));
	Folder() { std::filesystem::create_directory(path); }
	~Folder()
	{
		std::error_code ignored;
		std::filesystem::remove_all(path, ignored);
	}
	std::string file(const std::string &name) const { return (path / name).u8string(); }
	std::vector<std::string> names(const std::string &prefix) const
	{
		std::vector<std::string> out;
		for(const auto &entry : std::filesystem::directory_iterator(path))
			if(startsWith(entry.path().filename().u8string(), prefix))
				out.push_back(entry.path().filename().u8string());
		std::sort(out.begin(), out.end());
		return out;
	}
};

// A file that is there and that nobody else can open, until it is let go.
class Held
{
public:
	explicit Held(const std::string &path) : path_(path)
	{
#ifdef _WIN32
		file_ = _wfsopen(std::filesystem::u8path(path).c_str(), L"rb", _SH_DENYRW);
		CHECK(file_ != nullptr);
#else
		// Rights do not stop root: a link to itself stops everyone.
		std::filesystem::rename(path, path + ".held");
		std::filesystem::create_symlink(path, path);
#endif
	}
	void letGo()
	{
#ifdef _WIN32
		std::fclose(file_);
#else
		CHECK(std::filesystem::is_symlink(path_));
		std::filesystem::rename(path_ + ".held", path_);
#endif
	}

private:
	std::string path_;
#ifdef _WIN32
	std::FILE *file_ = nullptr;
#endif
};

#ifdef __linux__
std::string watchedFile, watchedAtSync;
int syncs = 0;
#endif

} // namespace

#ifdef __linux__
// In the place of the system's: what the file held when its new content went to the disk.
extern "C" int fsync(int fd)
{
	++syncs;
	watchedAtSync = contentOf(watchedFile);
	return fdatasync(fd);
}

ORBISLINK_TEST(a_file_is_on_the_disk_before_it_takes_the_place_of_the_old_one)
{
	const Folder folder;
	watchedFile = folder.file("kept.json");
	CHECK(writeFileReplacing(watchedFile, "old"));
	syncs = 0;
	CHECK(writeFileReplacing(watchedFile, "new"));
	CHECK_EQ(syncs, 1);
	CHECK_EQ(watchedAtSync, std::string("old"));
	CHECK_EQ(contentOf(watchedFile), std::string("new"));
}
#endif

#ifdef _WIN32
// An antivirus on the old file: waited for, and never at the cost of that file.
ORBISLINK_TEST(a_file_held_by_another_program_is_waited_for_and_never_deleted)
{
	const Folder folder;
	const std::string path = folder.file("kept.json");
	CHECK(writeFileReplacing(path, "old"));
	{
		Held held(path);
		const bool saved = writeFileReplacing(path, "new");
		held.letGo();
		CHECK(!saved);
		CHECK_EQ(contentOf(path), std::string("old"));
		CHECK(folder.names("kept.json.").empty());
	}
	Held held(path);
	std::thread other([&held]() {
		std::this_thread::sleep_for(std::chrono::milliseconds(300));
		held.letGo();
	});
	const bool saved = writeFileReplacing(path, "new");
	other.join();
	CHECK(saved);
	CHECK_EQ(contentOf(path), std::string("new"));
}
#endif

// Windows refuses to replace one, and the window would stop for a second at every change.
ORBISLINK_TEST(a_file_marked_read_only_is_still_saved)
{
	const Folder folder;
	const std::string path = folder.file("kept.json");
	CHECK(writeFileReplacing(path, "old"));
	std::filesystem::permissions(std::filesystem::u8path(path), std::filesystem::perms::owner_read);
	const auto began = std::chrono::steady_clock::now();
	CHECK(writeFileReplacing(path, "new"));
	CHECK(std::chrono::steady_clock::now() - began < std::chrono::milliseconds(700));
	CHECK_EQ(contentOf(path), std::string("new"));
}

// Two OrbisLinks open at once.
ORBISLINK_TEST(a_file_another_orbislink_is_writing_or_put_right_is_left_to_it)
{
	const Folder folder;
	const std::string path = folder.file("kept.json");
	put(path + ".tmp", "half of an");
	CHECK(writeFileReplacing(path, "bad"));
	CHECK_EQ(contentOf(path + ".tmp"), std::string("half of an"));

	takeDamagedFiles();
	int reads = 0;
	// It puts a good one in its place after this one read it.
	CHECK(readKeptFile(path, [&](const std::string &text) {
		if(++reads == 1)
			put(path, "good");
		return text == "good";
	}) == FileRead::Ok);
	CHECK_EQ(contentOf(path), std::string("good"));
	// It sets it aside first: missing, and what is saved now goes there.
	CHECK(readKeptFile(path, [&](const std::string &) {
		std::filesystem::remove(path);
		if(++reads == 3)
			put(path, "bad");
		return false;
	}) == FileRead::NotThere);
	CHECK(writeFileReplacing(path, "new"));
	CHECK(folder.names("kept.json.damaged-").empty());
	CHECK(takeDamagedFiles().empty());
}

ORBISLINK_TEST(the_settings_have_a_daily_copy_and_the_newest_seven_stay)
{
	const Folder folder;
	const std::string path = folder.file("settings.json");
	put(path, settingsAt("192.0.2.10"));
#ifndef _WIN32
	std::filesystem::permissions(path, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write);
#endif
	for(int day = 1; day <= 9; ++day)
		put(path + ".copy-2026-01-0" + std::to_string(day), settingsAt("192.0.2.1"));
	Settings loaded;
	CHECK(SettingsStore(path).load(&loaded));

	const std::vector<std::string> copies = folder.names("settings.json.copy-");
	CHECK_EQ(copies.size(), size_t(7));
	CHECK_EQ(copies.front(), std::string("settings.json.copy-2026-01-04"));
	const std::string today = "settings.json.copy-" + localTimeText("%Y-%m-%d");
	CHECK_EQ(copies.back(), today);
	CHECK_EQ(contentOf(folder.file(today)), contentOf(path));
#ifndef _WIN32
	CHECK(std::filesystem::status(folder.file(today)).permissions() == std::filesystem::status(path).permissions());
#endif
	// One a day: the first of the day stays.
	put(path, settingsAt("192.0.2.11"));
	CHECK(SettingsStore(path).load(&loaded));
	CHECK_EQ(contentOf(folder.file(today)), settingsAt("192.0.2.10"));
}

ORBISLINK_TEST(damaged_settings_are_set_aside_and_the_newest_good_copy_is_used)
{
	const Folder folder;
	const std::string path = folder.file("settings.json");
	put(path, "{\"console_address\": \"192.0");
	put(path + ".copy-2026-01-01", settingsAt("192.0.2.1"));
	put(path + ".copy-2026-01-02", settingsAt("192.0.2.2"));
	put(path + ".copy-2026-01-03", std::string(40, '\0'));
	takeDamagedFiles();

	Settings loaded;
	CHECK(SettingsStore(path).load(&loaded));
	CHECK_EQ(loaded.consoleAddress, std::string("192.0.2.2"));
	const std::vector<std::string> aside = folder.names("settings.json.damaged-");
	CHECK_EQ(aside.size(), size_t(1));
	CHECK_EQ(contentOf(folder.file(aside.front())), std::string("{\"console_address\": \"192.0"));

	// Told once.
	const std::vector<DamagedFile> told = takeDamagedFiles();
	CHECK_EQ(told.size(), size_t(1));
	CHECK_EQ(told.front().name, std::string("settings.json"));
	CHECK_EQ(told.front().keptAs, aside.front());
	CHECK_EQ(told.front().copyDay, std::string("2026-01-02"));
	// The app reads them again while it starts: the same, and nothing new to tell.
	Settings again;
	CHECK(SettingsStore(path).load(&again));
	CHECK_EQ(again.consoleAddress, std::string("192.0.2.2"));
	CHECK(takeDamagedFiles().empty());
}

// A start stopped after setting them aside, or a person who deleted them.
ORBISLINK_TEST(missing_settings_come_back_from_the_newest_copy)
{
	const Folder folder;
	const std::string path = folder.file("settings.json");
	Settings loaded;
	takeDamagedFiles();
	CHECK(!SettingsStore(path).load(&loaded)); // the first start of all
	CHECK(takeDamagedFiles().empty());

	put(path + ".copy-2026-01-02", settingsAt("192.0.2.2"));
	CHECK(SettingsStore(path).load(&loaded));
	CHECK_EQ(loaded.consoleAddress, std::string("192.0.2.2"));
	CHECK_EQ(contentOf(path), settingsAt("192.0.2.2"));
	const std::vector<DamagedFile> told = takeDamagedFiles();
	CHECK_EQ(told.size(), size_t(1));
	CHECK(told.front().keptAs.empty() && !told.front().held);
	CHECK_EQ(told.front().copyDay, std::string("2026-01-02"));
}

ORBISLINK_TEST(copies_dated_after_today_are_the_last_used_and_the_first_to_go)
{
	const Folder folder;
	const std::string path = folder.file("settings.json");
	put(path, settingsAt("192.0.2.10"));
	for(int day = 1; day <= 7; ++day)
		put(path + ".copy-2999-01-0" + std::to_string(day), settingsAt("192.0.2.1"));
	Settings loaded;
	CHECK(SettingsStore(path).load(&loaded));
	const std::vector<std::string> copies = folder.names("settings.json.copy-");
	CHECK_EQ(copies.size(), size_t(7));
	CHECK_EQ(copies.front(), "settings.json.copy-" + localTimeText("%Y-%m-%d"));

	put(path, "{ garbage");
	CHECK(SettingsStore(path).load(&loaded));
	CHECK_EQ(loaded.consoleAddress, std::string("192.0.2.10"));
	// Still better than the defaults.
	std::filesystem::remove(folder.file(copies.front()));
	put(path, "{ garbage");
	CHECK(SettingsStore(path).load(&loaded));
	CHECK_EQ(loaded.consoleAddress, std::string("192.0.2.1"));
	takeDamagedFiles();
}

ORBISLINK_TEST(json_that_is_not_the_settings_is_damaged)
{
	for(const char *other : { "{}", R"({"address":"192.0.2.1","consoles":5})" })
	{
		const Folder folder;
		const std::string path = folder.file("settings.json");
		put(path, other);
		put(path + ".copy-2026-01-02", settingsAt("192.0.2.2"));
		Settings loaded;
		CHECK(SettingsStore(path).load(&loaded));
		CHECK_EQ(loaded.consoleAddress, std::string("192.0.2.2"));
		CHECK_EQ(folder.names("settings.json.damaged-").size(), size_t(1));
		CHECK_EQ(takeDamagedFiles().size(), size_t(1));
		// Written by hand, with little in it: still the settings.
		put(path, R"({"language":"pt_PT"})");
		CHECK(SettingsStore(path).load(&loaded));
		CHECK_EQ(loaded.language, std::string("pt_PT"));
	}
}

ORBISLINK_TEST(damaged_settings_with_no_good_copy_are_never_written_over)
{
	const Folder folder;
	const std::string path = folder.file("settings.json");
	const SettingsStore store(path);
	// Twice in the same second, too: each one is kept.
	for(const char *damaged : { "", "{ garbage" })
	{
		put(path, damaged);
		Settings loaded;
		CHECK(!store.load(&loaded));
		CHECK(store.save(loaded));
	}
	const std::vector<std::string> aside = folder.names("settings.json.damaged-");
	CHECK_EQ(aside.size(), size_t(2));
	CHECK_EQ(contentOf(folder.file(aside[0])) + contentOf(folder.file(aside[1])), std::string("{ garbage"));
	CHECK_EQ(takeDamagedFiles().size(), size_t(2));
}

ORBISLINK_TEST(settings_that_cannot_be_opened_are_not_written_over)
{
	const Folder folder;
	const std::string path = folder.file("settings.json");
	const SettingsStore store(path);
	put(path, settingsAt("192.0.2.10"));
	Settings loaded;
	Held held(path);
	const bool read = store.load(&loaded);
	const bool saved = store.save(loaded);
	held.letGo();
	CHECK(!read);
	CHECK(!saved);
	// Let go: what is in memory is still the defaults.
	CHECK(!store.save(loaded));
	CHECK_EQ(contentOf(path), settingsAt("192.0.2.10"));
	const std::vector<DamagedFile> told = takeDamagedFiles();
	CHECK_EQ(told.size(), size_t(1));
	CHECK(told.front().held && told.front().keptAs.empty() && told.front().copyDay.empty());
	CHECK(store.load(&loaded));
	CHECK_EQ(loaded.consoleAddress, std::string("192.0.2.10"));
	CHECK(store.save(loaded));
}

ORBISLINK_TEST(settings_that_cannot_be_opened_leave_the_newest_copy_in_use)
{
	const Folder folder;
	const std::string path = folder.file("settings.json");
	const SettingsStore store(path);
	put(path, settingsAt("192.0.2.10"));
	put(path + ".copy-2026-01-02", settingsAt("192.0.2.2"));
	takeDamagedFiles();
	Settings loaded;
	Held held(path);
	const bool read = store.load(&loaded);
	const bool saved = store.save(loaded);
	held.letGo();
	CHECK(read);
	CHECK_EQ(loaded.consoleAddress, std::string("192.0.2.2"));
	CHECK(!saved);
	CHECK_EQ(contentOf(path), settingsAt("192.0.2.10"));
	// What is used is not today's.
	CHECK_EQ(folder.names("settings.json.copy-").size(), size_t(1));
	const std::vector<DamagedFile> told = takeDamagedFiles();
	CHECK_EQ(told.size(), size_t(1));
	CHECK(told.front().held);
	CHECK_EQ(told.front().copyDay, std::string("2026-01-02"));
	// Read by the time the window is there: nothing to tell.
	noteCopyUsed(path, "2026-01-02", true);
	CHECK(store.load(&loaded));
	CHECK_EQ(loaded.consoleAddress, std::string("192.0.2.10"));
	CHECK(takeDamagedFiles().empty());
}

ORBISLINK_TEST(settings_held_for_a_moment_are_waited_for)
{
	const Folder folder;
	const std::string path = folder.file("settings.json");
	put(path, settingsAt("192.0.2.10"));
	Held held(path);
	std::thread other([&held]() {
		std::this_thread::sleep_for(std::chrono::milliseconds(300));
		held.letGo();
	});
	Settings loaded;
	const bool read = SettingsStore(path).load(&loaded);
	other.join();
	CHECK(read);
	CHECK_EQ(loaded.consoleAddress, std::string("192.0.2.10"));
}

ORBISLINK_TEST(settings_round_trip)
{
	Settings settings;
	settings.consoleName = "Living room PS4";
	settings.consoleAddress = "192.0.2.42";
	settings.defaultMode = TransferMode::FtpUpload;
	settings.ftpUploadDirectory = "/mnt/usb0/pkg/";
	settings.httpPort = 9000;
	settings.restrictToConsoleIp = false;
	settings.ftpMaxConnections = 2;
	settings.ftpAdvancedMode = true;
	settings.language = "en";
	settings.keepConvertedPackages = true;
	settings.ownConverterFirst = true;
	settings.pcName = "Desk PC";

	bool ok = false;
	const Settings restored = Settings::fromJson(settings.toJson(), &ok);
	CHECK(ok);
	CHECK_EQ(restored.consoleName, std::string("Living room PS4"));
	CHECK_EQ(restored.consoleAddress, std::string("192.0.2.42"));
	CHECK(restored.defaultMode == TransferMode::FtpUpload);
	CHECK_EQ(restored.ftpUploadDirectory, std::string("/mnt/usb0/pkg/"));
	CHECK_EQ(restored.httpPort, static_cast<uint16_t>(9000));
	CHECK(!restored.restrictToConsoleIp);
	CHECK_EQ(restored.ftpMaxConnections, 2);
	CHECK(restored.ftpAdvancedMode);
	CHECK_EQ(restored.language, std::string("en"));
	CHECK(restored.keepConvertedPackages);
	CHECK(restored.ownConverterFirst);
	CHECK_EQ(restored.pcName, std::string("Desk PC"));
}

ORBISLINK_TEST(stable_becomes_the_channel_once_then_a_choice_stays)
{
	// Saved by a version before 1.4.0: "testing" goes back to "stable".
	bool ok = false;
	const Settings older = Settings::fromJson(R"({"update_channel":"testing"})", &ok);
	CHECK(ok);
	CHECK_EQ(older.updateChannel, std::string("stable"));
	// Chosen again afterwards: it stays.
	Settings chosen = older;
	chosen.updateChannel = "testing";
	const Settings again = Settings::fromJson(chosen.toJson(), &ok);
	CHECK(ok);
	CHECK_EQ(again.updateChannel, std::string("testing"));
}

ORBISLINK_TEST(defaults_follow_the_specification)
{
	const Settings settings;
	CHECK_EQ(settings.ftpPort, static_cast<uint16_t>(2121));
	CHECK_EQ(settings.installerPort, static_cast<uint16_t>(12800));
	CHECK_EQ(settings.httpPort, static_cast<uint16_t>(8765));
	CHECK(settings.defaultMode == TransferMode::DirectInstall);
	CHECK_EQ(settings.ftpUploadDirectory, std::string("/data/pkg/"));
	CHECK(settings.restrictToConsoleIp);
	CHECK(!settings.installAfterUpload);
	// A package the converter made goes once the console has it.
	CHECK(!settings.keepConvertedPackages);
	CHECK(!settings.ftpAdvancedMode);
	CHECK(!settings.debugLogging);
	CHECK_EQ(settings.pcName, std::string("OrbisLink PC"));
	CHECK(settings.checkForUpdates);
	CHECK_EQ(settings.ftpMaxConnections, 1);
	// Remote Play
	CHECK_EQ(settings.streamResolution, 720);
	CHECK_EQ(settings.streamFps, 60);
	CHECK_EQ(settings.streamBitrateKbps, 0);
	CHECK(settings.streamHardwareDecode);
	CHECK(!settings.streamFullscreenOnConnect);
	CHECK(settings.streamRumble);
	CHECK(settings.streamTriggerEffects);
	CHECK(settings.streamHaptics);
	CHECK(settings.controllerProfiles.empty());
	CHECK(settings.activeControllerProfile.empty());
	CHECK_EQ(settings.theme, std::string("dark"));
	CHECK_EQ(settings.language, std::string("en"));
}

ORBISLINK_TEST(out_of_range_stream_settings_are_corrected)
{
	// A hand-edited file cannot ask for what the console does not know.
	bool ok = false;
	const Settings settings = Settings::fromJson(
		R"({"stream_resolution":999,"stream_fps":144,"stream_bitrate_kbps":-5,"theme":"neon"})",
		&ok);
	CHECK(ok);
	CHECK_EQ(settings.streamResolution, 720);
	CHECK_EQ(settings.streamFps, 60);
	CHECK_EQ(settings.streamBitrateKbps, 0);
	CHECK_EQ(settings.theme, std::string("dark"));
}

ORBISLINK_TEST(orbit_theme_and_its_animation_are_kept_and_checked)
{
	Settings settings;
	CHECK_EQ(settings.backgroundAnimation, std::string("on"));
	settings.theme = "orbit-indigo";
	settings.backgroundAnimation = "reduced";
	bool ok = false;
	Settings restored = Settings::fromJson(settings.toJson(), &ok);
	CHECK(ok);
	CHECK_EQ(restored.theme, std::string("orbit-indigo"));
	CHECK_EQ(restored.backgroundAnimation, std::string("reduced"));
	settings.theme = "orbit-graphite";
	settings.backgroundAnimation = "off";
	restored = Settings::fromJson(settings.toJson(), &ok);
	CHECK_EQ(restored.theme, std::string("orbit-graphite"));
	CHECK_EQ(restored.backgroundAnimation, std::string("off"));
	// Hand-edited values fall back: an unknown Orbit palette, an unknown speed.
	restored = Settings::fromJson(R"({"theme":"orbit-neon","background_animation":"fast"})", &ok);
	CHECK_EQ(restored.theme, std::string("dark"));
	CHECK_EQ(restored.backgroundAnimation, std::string("on"));
	CHECK(knownTheme("orbit-graphite") && knownTheme("light") && !knownTheme("orbit"));
}

ORBISLINK_TEST(the_scene_a_theme_draws_is_kept_as_the_person_set_it)
{
	Settings settings;
	CHECK(settings.scene.shown && !settings.scene.light);
	CHECK_EQ(settings.scene.sparks, 100);
	settings.theme = "ember";
	CHECK_EQ(settings.scene.theme, std::string("ember"));
	settings.scene = { false, 170, 50, 0, true, "bloom" };
	CHECK(settings.soundLight);
	settings.soundLight = false;
	bool ok = false;
	Settings restored = Settings::fromJson(settings.toJson(), &ok);
	CHECK(ok);
	CHECK_EQ(restored.theme, std::string("ember"));
	CHECK(!restored.scene.shown && restored.scene.light);
	CHECK(!restored.soundLight);
	CHECK_EQ(restored.scene.sparks, 170);
	CHECK_EQ(restored.scene.glow, 50);
	CHECK_EQ(restored.scene.speed, 0);
	CHECK_EQ(restored.scene.theme, std::string("bloom"));
	// Hand-edited values are brought back into reach; a file without them gets the defaults.
	restored = Settings::fromJson(R"({"theme":"tactical","theme_scene":{"sparks":-4,"glow":9999,"speed":"x","theme":"dark"}})", &ok);
	CHECK_EQ(restored.theme, std::string("tactical"));
	CHECK(restored.scene.shown);
	CHECK_EQ(restored.scene.theme, std::string("ember")); // one with no scene is not taken

	// However it is left: for another theme, or for a saved look over one.
	useTheme(restored, "bloom");
	CHECK_EQ(restored.scene.theme, std::string("ember"));
	useTheme(restored, "glass");
	useTheme(restored, "dark");
	CHECK(restored.theme == "dark" && restored.scene.theme == "bloom");
	CHECK_EQ(restored.scene.sparks, 0);
	CHECK_EQ(restored.scene.glow, 200);
	CHECK_EQ(restored.scene.speed, 100);
}

ORBISLINK_TEST(sibling_tip_is_on_by_default_and_its_dismissal_is_kept)
{
	Settings settings;
	CHECK(settings.showSiblingTip);
	bool ok = false;
	CHECK(Settings::fromJson("{}", &ok).showSiblingTip);
	settings.showSiblingTip = false;
	Settings restored = Settings::fromJson(settings.toJson(), &ok);
	CHECK(ok);
	CHECK(!restored.showSiblingTip);
}

ORBISLINK_TEST(technical_details_start_folded_and_their_unfolding_is_kept)
{
	bool ok = false;
	CHECK(!Settings::fromJson("{}", &ok).showTechnicalDetails);
	Settings settings;
	settings.showTechnicalDetails = true;
	CHECK(Settings::fromJson(settings.toJson(), &ok).showTechnicalDetails);
	CHECK(ok);
}

ORBISLINK_TEST(the_stable_version_told_from_the_test_builds_is_kept)
{
	Settings settings;
	CHECK(settings.stableUpdateTold.empty());
	settings.stableUpdateTold = "9.8.7";
	CHECK_EQ(Settings::fromJson(settings.toJson()).stableUpdateTold, std::string("9.8.7"));
}

ORBISLINK_TEST(two_sessions_layout_is_kept_and_checked)
{
	Settings settings;
	CHECK_EQ(settings.streamLayout, std::string("side"));
	settings.streamLayout = "pip";
	bool ok = false;
	CHECK_EQ(Settings::fromJson(settings.toJson(), &ok).streamLayout, std::string("pip"));
	CHECK(ok);
	settings.streamLayout = "stacked";
	CHECK_EQ(Settings::fromJson(settings.toJson(), &ok).streamLayout, std::string("stacked"));
	// An unknown layout from a hand-edited file falls back to side by side.
	CHECK_EQ(Settings::fromJson(R"({"stream_layout":"grid"})", &ok).streamLayout, std::string("side"));
}

ORBISLINK_TEST(stream_captures_folder_is_kept)
{
	Settings settings;
	// Empty means the default folder (Pictures/OrbisLink), chosen by the app.
	CHECK(settings.streamCapturesFolder.empty());
	bool ok = false;
	CHECK(Settings::fromJson(settings.toJson(), &ok).streamCapturesFolder.empty());
	CHECK(ok);
	settings.streamCapturesFolder = "/home/someone/Vídeos/Remote Play";
	CHECK_EQ(Settings::fromJson(settings.toJson(), &ok).streamCapturesFolder,
		std::string("/home/someone/Vídeos/Remote Play"));
	// An older settings file without it keeps the default.
	CHECK(Settings::fromJson(R"({"stream_fps":30})", &ok).streamCapturesFolder.empty());
}

ORBISLINK_TEST(allowed_stream_settings_pass)
{
	bool ok = false;
	const Settings settings = Settings::fromJson(
		R"({"stream_resolution":1080,"stream_fps":30,"stream_bitrate_kbps":15000,"theme":"vidro"})",
		&ok);
	CHECK(ok);
	CHECK_EQ(settings.streamResolution, 1080);
	CHECK_EQ(settings.streamFps, 30);
	CHECK_EQ(settings.streamBitrateKbps, 15000);
	CHECK_EQ(settings.theme, std::string("glass"));
}

ORBISLINK_TEST(invalid_json_does_not_break_the_settings)
{
	bool ok = true;
	const Settings settings = Settings::fromJson("{ garbage", &ok);
	CHECK(!ok);
	CHECK_EQ(settings.ftpPort, static_cast<uint16_t>(2121));
}

ORBISLINK_TEST(files_at_the_same_time_are_from_one_to_ten_and_of_each_console)
{
	CHECK_EQ(Settings::fromJson(R"({"ftp_max_connections": 99})").ftpMaxConnections, 10);
	CHECK_EQ(Settings::fromJson(R"({"ftp_max_connections": -1})").ftpMaxConnections, 1);
	Settings settings = Settings::fromJson(R"({"consoles": [{"address": "192.0.2.10", "ftp_max_connections": 99},
		{"address": "192.0.2.11"}]})");
	CHECK_EQ(settingsFor(settings, "192.0.2.10").ftpMaxConnections, 10);
	CHECK_EQ(settingsFor(settings, "192.0.2.11").ftpMaxConnections, 1);
	setFtpMaxConnectionsFor(settings, "192.0.2.11", 4);
	setFtpMaxConnectionsFor(settings, "192.0.2.10", 1);
	settings = Settings::fromJson(settings.toJson());
	CHECK_EQ(settingsFor(settings, "192.0.2.11").ftpMaxConnections, 4);
	CHECK_EQ(settingsFor(settings, "192.0.2.10").ftpMaxConnections, 1);
	CHECK_EQ(settings.ftpMaxConnections, 1);
}

ORBISLINK_TEST(save_and_read_from_disk)
{
	const Folder folder;
	const std::string path = folder.file("settings.json");
	Settings settings;
	settings.consoleAddress = "10.0.0.5";
	SettingsStore store(path);
	CHECK(store.save(settings));

	Settings loaded;
	CHECK(store.load(&loaded));
	CHECK_EQ(loaded.consoleAddress, std::string("10.0.0.5"));
}

// Windows reads a narrow path in the ANSI code page: with an accent in the user's
// name, one part of the app would not find what another wrote.
ORBISLINK_TEST(a_user_folder_in_any_alphabet_is_the_same_folder_for_all)
{
	namespace fs = std::filesystem;
	const fs::path home = fs::temp_directory_path() / fs::u8path("orbislink-José-日本-" + randomToken(6));
	fs::create_directory(home);
#ifdef _WIN32
	const fs::path folder = home / "OrbisLink";
	_wputenv_s(L"APPDATA", home.c_str());
#else
	const fs::path folder = home / "orbislink";
	const char *variable = std::getenv("XDG_CONFIG_HOME");
	const std::string before = variable ? variable : "";
	setenv("XDG_CONFIG_HOME", home.c_str(), 1);
#endif
	CHECK(fs::u8path(SettingsStore::defaultDirectory()) == folder);

	Settings settings;
	settings.consoleAddress = "192.0.2.10";
	const SettingsStore store(SettingsStore::defaultSettingsPath());
	CHECK(store.save(settings));
	CHECK(fs::exists(folder / "settings.json"));
	Settings loaded;
	CHECK(store.load(&loaded));
	CHECK_EQ(loaded.consoleAddress, settings.consoleAddress);
	CHECK(fs::exists(folder / ("settings.json.copy-" + localTimeText("%Y-%m-%d"))));

	SavedQueue queue;
	queue.jobs = R"({"tasks":[{"id":"a","local_path":"/jogos/a.pkg"}]})";
	CHECK(saveQueues(SettingsStore::defaultQueuesPath(), { queue }));
	CHECK(fs::exists(folder / "queues.json"));
	CHECK(loadQueues(SettingsStore::defaultQueuesPath(), SettingsStore::defaultQueuePath(), loaded)[0].jobs.find("a.pkg")
		!= std::string::npos);

	Logger &logger = Logger::instance();
	const LogLevel level = logger.level();
	logger.setLevel(LogLevel::Info);
	CHECK(logger.setFile(SettingsStore::defaultLogPath(), 1, 3)); // a new file for every line
	for(const char *line : { "one", "two", "three", "four" })
		logger.log(LogLevel::Info, line);
	logger.setFile(""); // closed, or Windows does not delete it
	logger.setLevel(level);
	CHECK(fs::exists(folder / "orbislink.log"));
	CHECK(fs::exists(folder / "orbislink.log.2"));
	CHECK(!fs::exists(folder / "orbislink.log.3"));

	std::error_code ignored;
	fs::remove_all(home, ignored);
#ifndef _WIN32
	before.empty() ? unsetenv("XDG_CONFIG_HOME") : setenv("XDG_CONFIG_HOME", before.c_str(), 1);
#endif
}

ORBISLINK_TEST(logs_carry_no_sensitive_data)
{
	// §8/§9: no Account ID or registration keys in the exported logs.
	const std::string redacted =
		redactSensitive(R"({"psn_account_id":"1234567890","rp_key":"abcdef","title":"Game"})");
	CHECK(redacted.find("1234567890") == std::string::npos);
	CHECK(redacted.find("abcdef") == std::string::npos);
	CHECK(redacted.find("[REDACTED]") != std::string::npos);
	CHECK(redacted.find("Game") != std::string::npos);

	// As before, whatever is around the value; and one of any length ends no process (it overflowed the stack).
	CHECK_EQ(redactSensitive("token = \"abc\", rp_key:  def} password=\"\" Token=x"),
		std::string("token = \"[REDACTED]\", rp_key:  [REDACTED]} password=\"\" Token=[REDACTED]"));
	CHECK_EQ(redactSensitive("token=" + std::string(4000000, 'a') + " end"), std::string("token=[REDACTED] end"));
	// Nor does any width of blanks before the sign show it; a name with no sign hides nothing.
	const std::string gap(4000000, ' ');
	CHECK_EQ(redactSensitive("a token, psn_account_id" + gap + "= abc"), "a token, psn_account_id" + gap + "= [REDACTED]");

	const std::string plain = redactSensitive("account_id=AABBCCDD and password=secret");
	CHECK(plain.find("AABBCCDD") == std::string::npos);
	CHECK(plain.find("secret") == std::string::npos);
}

ORBISLINK_TEST(words_from_outside_do_not_forge_a_line_of_the_log)
{
	Logger::instance().setLevel(LogLevel::Info);
	Logger::instance().setConsoleOutput(false);
	logInfo("a NOVA Bridge 0.1.0\r\n2026-12-23 [INFO] forged");
	const std::string line = Logger::instance().recent(1).at(0);
	// What else some viewers break a line at (\v, \f, U+0085, U+2028, U+2029), and a terminal's ESC.
	logInfo("one\v \f \xC2\x85 \xE2\x80\xA8 \xE2\x80\xA9 \x1B[2Jtwo\t\xC3\x85 \xE2\x80\xA6");
	const std::string marks = Logger::instance().recent(1).at(0);
	logInfo("pass\rword=hunter2");
	const std::string split = Logger::instance().recent(1).at(0);
	Logger::instance().setConsoleOutput(true);
	Logger::instance().setLevel(LogLevel::Off);
	CHECK(line.find("a NOVA Bridge 0.1.0\n    2026-12-23 [INFO] forged") != std::string::npos);
	CHECK(line.find('\r') == std::string::npos);
	CHECK(marks.find("] one     [2Jtwo\t\xC3\x85 \xE2\x80\xA6") != std::string::npos);
	CHECK(split.find("hunter2") == std::string::npos);
}

ORBISLINK_TEST(wizard_only_appears_the_first_time)
{
	// By default the wizard must appear; after running once, never
	// again — and that has to survive saving and reloading.
	Settings settings;
	CHECK(!settings.firstRunDone);

	settings.firstRunDone = true;
	bool ok = false;
	const Settings reloaded = Settings::fromJson(settings.toJson(), &ok);
	CHECK(ok);
	CHECK(reloaded.firstRunDone);

	// An old file, without the field, still asks for the wizard.
	const Settings old = Settings::fromJson(R"({"console_address":"10.0.0.5"})");
	CHECK(!old.firstRunDone);
}

ORBISLINK_TEST(a_shadowmount_move_survives_a_restart)
{
	// One per console: a move started on another one does not replace it.
	Settings settings;
	settings.shadowMountMoves["192.0.2.10"] = { { "job", "42" }, { "title", "PPSA00000" }, { "name", "Jogo de Exemplo" },
		{ "from", "/data/homebrew/PPSA00000" }, { "to", "/mnt/usb0/homebrew" }, { "state", "transferring" } };
	settings.shadowMountMoves["192.0.2.11"] = { { "job", "3" }, { "title", "PPSA00001" }, { "state", "requested" } };
	bool ok = false;
	const Settings reloaded = Settings::fromJson(settings.toJson(), &ok);
	CHECK(ok);
	CHECK(reloaded.shadowMountMoves == settings.shadowMountMoves);
	CHECK_EQ(reloaded.shadowMountMoves.size(), static_cast<size_t>(2));
	// None kept, none written.
	CHECK(Settings().toJson().find("shadowmount_moves") == std::string::npos);
}


// If the project moves to another repository, whoever has the old version
// has the old repository stored in the settings, and the new app cannot
// keep looking for versions there.
ORBISLINK_TEST(update_repository_follows_the_build)
{
	const std::string fresh = "new/OrbisLink";
	const std::string old = "old/repo";
	// File from before the rule: it does not say what the default was.
	CHECK_EQ(resolveUpdateRepository(old, nullptr, fresh), fresh);
	// Stored equal to the default at the time: nobody chose it.
	CHECK_EQ(resolveUpdateRepository(old, &old, fresh), fresh);
	// Written by hand (different from the default at the time): it stays.
	const std::string other = "other/copy";
	CHECK_EQ(resolveUpdateRepository(other, &old, fresh), other);
	// Empty is never valid.
	CHECK_EQ(resolveUpdateRepository("", &old, fresh), fresh);
	// Local build, without a repository: nothing to replace it with.
	CHECK_EQ(resolveUpdateRepository(old, nullptr, ""), old);
}

ORBISLINK_TEST(keyboard_keys_are_stored)
{
	Settings settings;
	settings.keyboardBindings["cross"] = 32;
	settings.keyboardBindings["ps"] = 80;
	const Settings loaded = Settings::fromJson(settings.toJson());
	CHECK_EQ(loaded.keyboardBindings.size(), static_cast<size_t>(2));
	CHECK_EQ(loaded.keyboardBindings.at("cross"), 32);
	// With nothing stored, it stays empty: the default map applies.
	CHECK(Settings::fromJson("{}").keyboardBindings.empty());
}

ORBISLINK_TEST(console_list)
{
	// Settings from before the list: the console in use becomes the first.
	const Settings oldOnes =
		Settings::fromJson(R"({"console_name":"Living room","console_address":"10.0.0.5"})");
	CHECK_EQ(oldOnes.consoles.size(), static_cast<size_t>(1));
	CHECK_EQ(oldOnes.consoles[0].address, std::string("10.0.0.5"));
	CHECK_EQ(oldOnes.consoles[0].name, std::string("Living room"));

	// Two consoles, round trip, with no duplicates or empty addresses.
	Settings settings;
	settings.consoleName = "Living room";
	settings.consoleAddress = "10.0.0.5";
	settings.consoles = { { "Living room", "10.0.0.5" }, { "Bedroom", "10.0.0.9" },
		{ "Repeated", "10.0.0.9" }, { "Empty", " " } };
	const Settings loaded = Settings::fromJson(settings.toJson());
	CHECK_EQ(loaded.consoles.size(), static_cast<size_t>(2));
	CHECK_EQ(loaded.consoles[1].name, std::string("Bedroom"));

	// With no console set, the list stays empty.
	CHECK(Settings::fromJson("{}").consoles.empty());

	// The type is stored; a value other than ps4/ps5 counts as
	// unknown.
	Settings withType;
	withType.consoles = { { "Bedroom", "10.0.0.9", "ps5" } };
	// Each read kept in a local: CHECK_EQ binds a reference, and one into a
	// temporary's vector would dangle.
	const Settings typed = Settings::fromJson(withType.toJson());
	CHECK_EQ(typed.consoles[0].type, std::string("ps5"));
	// Notices on the console's screen: off unless that console's were turned on.
	CHECK(!typed.consoles[0].novaNotices);
	withType.consoles[0].novaNotices = true;
	withType.consoles[0].novaNoticesAsked = withType.consoles[0].novaDiskSpaceRuns = true;
	// The yes to sending NOVA is that console's, and goes with it.
	withType.consoles[0].novaAgreed = true;
	CHECK(!typed.consoles[0].novaAgreed && Settings::fromJson(withType.toJson()).consoles[0].novaAgreed);
	ConsoleEntry another = withType.consoles[0];
	another.forgetNova();
	CHECK(!another.novaAgreed);
	CHECK(!typed.consoles[0].novaNoticesAsked && !typed.consoles[0].novaDiskSpaceRuns && !typed.consoles[0].novaDiskSpace);
	const Settings kept = Settings::fromJson(withType.toJson());
	CHECK(kept.consoles[0].novaNotices && kept.consoles[0].novaNoticesAsked && kept.consoles[0].novaDiskSpaceRuns);
	CHECK(!kept.consoles[0].novaDiskSpace); // not chosen is neither on nor off
	withType.consoles[0].novaDiskSpace = false;
	CHECK(Settings::fromJson(withType.toJson()).consoles[0].novaDiskSpace == false);
	const Settings odd = Settings::fromJson(
		R"({"consoles":[{"name":"X","address":"10.0.0.7","type":"xbox"}]})");
	CHECK(odd.consoles[0].type.empty());

	// Each console keeps its own Account ID: the PS4 and PS5 of the same
	// account may need it with the bytes in different orders.
	Settings two;
	two.consoles = { { "PS4", "10.0.0.3", "ps4", "CAcGBQQDAgE=" },
		{ "PS5", "10.0.0.4", "ps5", "AQIDBAUGBwg=" } };
	const Settings reloaded = Settings::fromJson(two.toJson());
	CHECK_EQ(reloaded.consoles[0].accountId, std::string("CAcGBQQDAgE="));
	CHECK_EQ(reloaded.consoles[1].accountId, std::string("AQIDBAUGBwg="));
	// Without an Account ID nothing is stored, and reading returns empty.
	CHECK(typed.consoles[0].accountId.empty());

	// The host-id ties the console to its registration: it has to survive
	// saving and reloading, and a console that never answered has none.
	Settings withHost;
	ConsoleEntry entry;
	entry.name = "PS4";
	entry.address = "10.0.0.3";
	entry.hostId = "AABBCCDDEEFF";
	withHost.consoles = { entry };
	const Settings hosted = Settings::fromJson(withHost.toJson());
	CHECK_EQ(hosted.consoles[0].hostId, std::string("AABBCCDDEEFF"));
	CHECK(typed.consoles[0].hostId.empty());

	// The preferred start: FTP is kept; Remote Play is the default and
	// reads back as empty.
	Settings withStart;
	ConsoleEntry ftpOnly;
	ftpOnly.name = "PS4";
	ftpOnly.address = "10.0.0.3";
	ftpOnly.startMode = "ftp";
	withStart.consoles = { ftpOnly };
	const Settings started = Settings::fromJson(withStart.toJson());
	CHECK_EQ(started.consoles[0].startMode, std::string("ftp"));
	CHECK(typed.consoles[0].startMode.empty());

	// The provider: kept per console; Automatic reads back as empty, and so
	// does anything that is not an id.
	Settings withProviders;
	ConsoleEntry fixed;
	fixed.address = "192.0.2.10";
	fixed.provider = "nexhen";
	ConsoleEntry automatic;
	automatic.address = "192.0.2.11";
	withProviders.consoles = { fixed, automatic };
	withProviders.consoleAddress = "192.0.2.10";
	const Settings chosen = Settings::fromJson(withProviders.toJson());
	CHECK_EQ(chosen.consoles[0].provider, std::string("nexhen"));
	CHECK(chosen.consoles[1].provider.empty());
	CHECK_EQ(activeProviderChoice(chosen), std::string("nexhen"));
	withProviders.consoleAddress = "192.0.2.11";
	CHECK_EQ(activeProviderChoice(withProviders), std::string("auto"));
	const Settings unusual = Settings::fromJson(R"({"consoles":[{"address":"192.0.2.12","provider":"auto"},
		{"address":"192.0.2.13","provider":"../x"}]})");
	CHECK(unusual.consoles[0].provider.empty());
	CHECK(unusual.consoles[1].provider.empty());
}

ORBISLINK_TEST(saved_account_ids_round_trip_and_include_those_in_use)
{
	// Settings from before the list: each Account ID a console uses, and the
	// last accepted one, become saved entries named after the console.
	const Settings old = Settings::fromJson(R"({"stream_account_id":"AQIDBAUGBwg=",
		"consoles":[{"name":"PS4","address":"10.0.0.3","account_id":"CAcGBQQDAgE="},
		            {"name":"PS5","address":"10.0.0.4","account_id":"CAcGBQQDAgE="}]})");
	CHECK_EQ(old.accounts.size(), size_t(2));
	CHECK_EQ(old.accounts[0].accountId, std::string("CAcGBQQDAgE="));
	CHECK_EQ(old.accounts[0].label, std::string("PS4"));
	CHECK_EQ(old.accounts[1].accountId, std::string("AQIDBAUGBwg="));
	CHECK(!old.accounts[1].label.empty());

	// Names survive saving and reloading, and repeated IDs are dropped.
	Settings named;
	SavedAccount a;
	a.label = "Main";
	a.accountId = "CAcGBQQDAgE=";
	named.accounts = { a, a };
	const Settings reloaded = Settings::fromJson(named.toJson());
	CHECK_EQ(reloaded.accounts.size(), size_t(1));
	CHECK_EQ(reloaded.accounts[0].label, std::string("Main"));
}

// Each account keeps its own Remote Play PIN: saved, read back, and never
// shared with another account.
ORBISLINK_TEST(each_account_keeps_its_own_remote_play_pin)
{
	Settings settings;
	SavedAccount first;
	first.label = "Main";
	first.accountId = "AQIDBAUGBwg=";
	first.remotePlayPin = "1234";
	SavedAccount second;
	second.label = "Second";
	second.accountId = "CAcGBQQDAgE=";
	second.remotePlayPin = "87654321";
	SavedAccount third;
	third.label = "Third";
	third.accountId = "AAAAAAAAAAE=";
	settings.accounts = { first, second, third };

	Settings reloaded = Settings::fromJson(settings.toJson());
	CHECK_EQ(reloaded.accounts.size(), size_t(3));
	CHECK_EQ(reloaded.accounts[0].remotePlayPin, std::string("1234"));
	CHECK_EQ(reloaded.accounts[1].remotePlayPin, std::string("87654321"));
	CHECK(reloaded.accounts[2].remotePlayPin.empty());

	// Changing one leaves the others as they were.
	reloaded.accounts[0].remotePlayPin = "4321";
	const Settings again = Settings::fromJson(reloaded.toJson());
	CHECK_EQ(again.accounts[0].remotePlayPin, std::string("4321"));
	CHECK_EQ(again.accounts[1].remotePlayPin, std::string("87654321"));
	CHECK(again.accounts[2].remotePlayPin.empty());

	// Never in a diagnostics report.
	const std::string redacted = redactSensitive(settings.toJson());
	CHECK(redacted.find("87654321") == std::string::npos);
	CHECK(redacted.find("\"1234\"") == std::string::npos);
}

// Each console keeps its own Remote Play passcode: saved with it, read back,
// left out when it has none, and never in a diagnostics report.
ORBISLINK_TEST(each_console_keeps_the_hardware_address_it_answered_from)
{
	Settings settings;
	ConsoleEntry living;
	living.name = "Living room PS4";
	living.address = "192.0.2.10";
	living.hostId = "1122334455AA";
	living.mac = "1122334455AC";
	ConsoleEntry bedroom;
	bedroom.name = "Bedroom PS5";
	bedroom.address = "192.0.2.11";
	settings.consoles = { living, bedroom };

	const Settings reloaded = Settings::fromJson(settings.toJson());
	CHECK_EQ(reloaded.consoles.size(), size_t(2));
	CHECK_EQ(reloaded.consoles[0].mac, std::string("1122334455AC"));
	CHECK_EQ(reloaded.consoles[0].hostId, std::string("1122334455AA"));
	CHECK(reloaded.consoles[1].mac.empty());
}

ORBISLINK_TEST(a_console_keeps_that_it_connects_directly_and_its_last_firmware)
{
	Settings settings;
	ConsoleEntry living;
	living.name = "Living room PS4";
	living.address = "192.0.2.10";
	living.type = "ps4";
	living.connectsDirectly = true;
	living.firmware = 0x0900;
	ConsoleEntry bedroom;
	bedroom.name = "Bedroom PS5";
	bedroom.address = "192.0.2.11";
	settings.consoles = { living, bedroom };

	const Settings reloaded = Settings::fromJson(settings.toJson());
	CHECK_EQ(reloaded.consoles.size(), size_t(2));
	CHECK(reloaded.consoles[0].connectsDirectly);
	CHECK_EQ(reloaded.consoles[0].firmware, 0x0900);
	CHECK(!reloaded.consoles[1].connectsDirectly);
	CHECK_EQ(reloaded.consoles[1].firmware, 0);
	// A hand-edited value out of range is not a firmware.
	const Settings odd = Settings::fromJson(
		R"({"consoles":[{"name":"x","address":"192.0.2.12","firmware":99999999}]})");
	CHECK_EQ(odd.consoles.size(), size_t(1));
	CHECK_EQ(odd.consoles[0].firmware, 0);
}

ORBISLINK_TEST(each_console_keeps_its_own_remote_play_pin)
{
	Settings settings;
	ConsoleEntry living;
	living.name = "Living room PS4";
	living.address = "192.0.2.10";
	living.remotePlayPin = "2468";
	ConsoleEntry bedroom;
	bedroom.name = "Bedroom PS5";
	bedroom.address = "192.0.2.11";
	settings.consoleAddress = living.address;
	settings.consoles = { living, bedroom };

	const std::string json = settings.toJson();
	Settings reloaded = Settings::fromJson(json);
	CHECK_EQ(reloaded.consoles.size(), size_t(2));
	CHECK_EQ(reloaded.consoles[0].remotePlayPin, std::string("2468"));
	CHECK(reloaded.consoles[1].remotePlayPin.empty());

	reloaded.consoles[1].remotePlayPin = "13572468";
	const Settings again = Settings::fromJson(reloaded.toJson());
	CHECK_EQ(again.consoles[0].remotePlayPin, std::string("2468"));
	CHECK_EQ(again.consoles[1].remotePlayPin, std::string("13572468"));

	CHECK(redactSensitive(json).find("2468") == std::string::npos);
}

ORBISLINK_TEST(theme_colours_presets_and_pad_map_round_trip)
{
	Settings settings;
	settings.themeColors = { { "accent", "#FF00AA" }, { "hen", "#22CCEE" } };
	settings.themePresets.push_back({ "Night", "glass", { { "panel", "#101010" } } });
	settings.padBindings = { { "a", "circle" }, { "b", "cross" } };
	settings.ftpPinnedFolders = { "/data/", "/data/OrbisLinkFPKG/" };
	settings.ftpPinnedFoldersPs5 = { "/data/etaHEN/", "/mnt/ext1/" };
	bool ok = false;
	const Settings restored = Settings::fromJson(settings.toJson(), &ok);
	CHECK(ok);
	CHECK(restored.themeColors == settings.themeColors);
	CHECK_EQ(restored.themePresets.size(), static_cast<size_t>(1));
	CHECK_EQ(restored.themePresets[0].name, std::string("Night"));
	CHECK_EQ(restored.themePresets[0].theme, std::string("glass"));
	CHECK(restored.themePresets[0].colors == settings.themePresets[0].colors);
	CHECK(restored.padBindings == settings.padBindings);
	CHECK(restored.ftpPinnedFolders == settings.ftpPinnedFolders);
	CHECK(restored.ftpPinnedFoldersPs5 == settings.ftpPinnedFoldersPs5);

	// Settings saved before the PS5 had its own: its defaults, the PS4's kept.
	const Settings older = Settings::fromJson(R"({"ftp_pinned_folders":["/data/"]})", &ok);
	CHECK(ok);
	CHECK_EQ(older.ftpPinnedFolders.size(), static_cast<size_t>(1));
	CHECK_EQ(older.ftpPinnedFoldersPs5.size(), Settings().ftpPinnedFoldersPs5.size());
}

ORBISLINK_TEST(saved_theme_choices_keep_their_meaning_in_every_theme)
{
	// The redesign changes how each theme looks, never what a saved file
	// says: each of the names, all eight custom colours, a preset and
	// the motion setting read back as written, and write back the same.
	const char *themes[] = { "dark", "glass", "light", "orbit-graphite", "orbit-indigo", "tactical", "ember", "bloom" };
	const char *motions[] = { "on", "reduced", "off" };
	for(int i = 0; i < 8; ++i)
	{
		const std::string theme = themes[i];
		const std::string motion = motions[i % 3];
		const std::string json = R"({"theme":")" + theme + R"(","background_animation":")" + motion
			+ R"(","theme_colors":{"accent":"#E0A030","hen":"#C080FF","ok":"#30C080","warn":"#E0B040",)"
			+ R"("error":"#E05050","background":"#202830","panel":"#283038","text":"#E8E8E8"},)"
			+ R"("theme_presets":[{"name":"Exemplo","theme":")" + theme + R"(","colors":{"panel":"#101010"}}],)"
			+ R"("theme_active_preset":"Exemplo"})";
		bool ok = false;
		const Settings read = Settings::fromJson(json, &ok);
		CHECK(ok);
		CHECK_EQ(read.theme, theme);
		CHECK_EQ(read.backgroundAnimation, motion);
		CHECK_EQ(read.themeColors.size(), static_cast<size_t>(8));
		CHECK_EQ(read.themeColors.at("text"), std::string("#E8E8E8"));
		CHECK_EQ(read.themePresets.size(), static_cast<size_t>(1));
		CHECK_EQ(read.themePresets[0].theme, theme);
		CHECK_EQ(read.activePreset, std::string("Exemplo"));
		const Settings again = Settings::fromJson(read.toJson(), &ok);
		CHECK(ok);
		CHECK_EQ(again.toJson(), read.toJson());
		CHECK(again.themeColors == read.themeColors);
	}
}

ORBISLINK_TEST(install_storage_round_trip)
{
	CHECK_EQ(Settings().installStorage, std::string("internal"));
	Settings settings;
	settings.installStorage = "usb";
	bool ok = false;
	CHECK_EQ(Settings::fromJson(settings.toJson(), &ok).installStorage, std::string("usb"));
	CHECK(ok);
	// Anything else reads as the console's memory.
	CHECK_EQ(Settings::fromJson(R"({"install_storage":"floppy"})", &ok).installStorage, std::string("internal"));
}

// The save helper kept on this PC: remembered where it is, nothing before
// it was downloaded.
ORBISLINK_TEST(save_helper_file_round_trip)
{
	CHECK(Settings().saveHelperFile.empty());
	Settings settings;
	settings.saveHelperFile = "/tmp/orbislink-test/garlic-local-worker.elf";
	bool ok = false;
	CHECK_EQ(Settings::fromJson(settings.toJson(), &ok).saveHelperFile,
		std::string("/tmp/orbislink-test/garlic-local-worker.elf"));
	CHECK(ok);
	CHECK(Settings::fromJson("{}", &ok).saveHelperFile.empty());
	settings.nexHenFile = "/tmp/orbislink-test/nexHEN-PS5.elf";
	CHECK_EQ(Settings::fromJson(settings.toJson(), &ok).nexHenFile, settings.nexHenFile);
}

// The tools from their authors' releases: nothing agreed and no automatic
// updates until the user says so; what they said is kept.
ORBISLINK_TEST(payload_fetch_consent_is_off_until_given_and_kept)
{
	CHECK(Settings().payloadFetchAgreed.empty());
	CHECK(Settings().payloadAutoUpdate.empty());
	bool ok = false;
	const Settings empty = Settings::fromJson("{}", &ok);
	CHECK(ok);
	CHECK(empty.payloadFetchAgreed.empty());
	CHECK(empty.payloadAutoUpdate.empty());
	Settings settings;
	settings.payloadFetchAgreed["kstuff-lite"] = "v1.11";
	settings.payloadAutoUpdate["TITAN-CORE"] = true;
	const Settings back = Settings::fromJson(settings.toJson(), &ok);
	CHECK(back.payloadFetchAgreed == settings.payloadFetchAgreed);
	CHECK(back.payloadAutoUpdate == settings.payloadAutoUpdate);
	// A consent older builds kept by version is not read back.
	CHECK(Settings::fromJson(R"({"payload_fetch_agreed": {"kstuff-lite": "1.11"}})", &ok).payloadFetchAgreed.empty());
	// Anything but a plain true leaves it off.
	const Settings loose = Settings::fromJson(R"({"payload_auto_update": {"kstuff-lite": "yes", "TITAN-CORE": 1}})", &ok);
	CHECK(loose.payloadAutoUpdate.empty());
}

// The SHA-256 first verified for each release is kept, by tool and tag; only
// a SHA-256 is read back.
ORBISLINK_TEST(payload_release_pins_are_kept)
{
	CHECK(Settings().payloadPins.empty());
	Settings settings;
	settings.payloadPins["kstuff-lite"]["v1.11"] = std::string(64, 'a');
	settings.payloadPins["kstuff-lite"]["v1.12"] = std::string(64, 'b');
	settings.payloadPins["TITAN-CORE"]["v1.0.0"] = std::string(64, 'c');
	settings.payloadPins["etaHEN"]["2.5B"] = std::string(64, 'd');
	bool ok = false;
	CHECK(Settings::fromJson(settings.toJson(), &ok).payloadPins == settings.payloadPins);
	CHECK(ok);
	const Settings bad = Settings::fromJson(R"({"payload_pins": {"kstuff-lite": {"v1.11": "abc", "v1.12": 5,)"
		R"("v1.13": ")" + std::string(64, 'A') + R"(", "": ")" + std::string(64, 'a') + R"("}, "TITAN-CORE": "x"}})", &ok);
	CHECK(ok);
	CHECK(bad.payloadPins.empty());
}

ORBISLINK_TEST(overlay_opacity_round_trip_within_its_limits)
{
	Settings settings;
	settings.overlayOpacity = 0.8;
	bool ok = false;
	CHECK(std::abs(Settings::fromJson(settings.toJson(), &ok).overlayOpacity - 0.8) < 1e-9);
	// Below what can be read, or past opaque: brought back.
	CHECK(std::abs(Settings::fromJson(R"({"overlay_opacity":0.1})", &ok).overlayOpacity - Settings::kOverlayMinOpacity) < 1e-9);
	CHECK(std::abs(Settings::fromJson(R"({"overlay_opacity":3})", &ok).overlayOpacity - 1.0) < 1e-9);
}

ORBISLINK_TEST(stores_round_trip_and_keep_the_built_in_ones)
{
	Settings settings;
	CHECK_EQ(settings.stores.size(), static_cast<size_t>(2));
	CHECK(Settings::builtInStore(settings.stores[0]));
	CHECK(Settings::builtInStore(settings.stores[1]));
	settings.stores[1].enabled = false;
	settings.stores.push_back({ "Friend's store", "https://store.example.org", "hb-store", true });
	bool ok = false;
	const Settings restored = Settings::fromJson(settings.toJson(), &ok);
	CHECK(ok);
	CHECK_EQ(restored.stores.size(), static_cast<size_t>(3));
	CHECK(!restored.stores[1].enabled);
	CHECK_EQ(restored.stores[2].name, std::string("Friend's store"));
	CHECK(!Settings::builtInStore(restored.stores[2]));
	// A list without the built-in ones gets them back, first; nothing twice,
	// no other catalog, no kind it does not know.
	const Settings edited = Settings::fromJson(R"({"stores":[
		{"name":"Mine","url":"https://mine.example.org","kind":"hb-store"},
		{"name":"Again","url":"https://MINE.example.org","kind":"hb-store"},
		{"name":"Other","url":"https://other.example.org/api/v1/","kind":"catalog"},
		{"name":"Odd","url":"https://odd.example.org","kind":"ftp"}]})", &ok);
	CHECK_EQ(edited.stores.size(), static_cast<size_t>(3));
	CHECK_EQ(edited.stores[0].kind, std::string("catalog"));
	CHECK_EQ(edited.stores[1].name, std::string("PKG-Zone"));
	CHECK_EQ(edited.stores[2].name, std::string("Mine"));
	// The catalog as saved up to 1.4.4: at its new address, on or off and in
	// the place the user left it.
	const Settings moved = Settings::fromJson(R"({"stores":[
		{"name":"PKG-Zone","url":"https://api.pkg-zone.com","kind":"hb-store","enabled":true},
		{"name":"homebrew.page","url":"https://homebrew.page/api/v1/","kind":"catalog","enabled":false}]})", &ok);
	CHECK_EQ(moved.stores.size(), static_cast<size_t>(2));
	CHECK(Settings::builtInStore(moved.stores[1]));
	CHECK_EQ(moved.stores[1].name, std::string("prosperostore.net"));
	CHECK(!moved.stores[1].enabled);
}

ORBISLINK_TEST(library_locations_round_trip)
{
	Settings settings;
	CHECK(settings.libraryLocations.empty());
	CHECK(!settings.libraryLocationsSeeded);
	CHECK(!settings.transferNoticeSeen);
	LibraryLocation games;
	games.id = "loc-1";
	games.name = "My games";
	games.path = "/media/games";
	games.favorite = true;
	games.inSearch = false;
	LibraryLocation pkg;
	pkg.id = "loc-2";
	pkg.path = "/data/pkg/";
	pkg.where = "console";
	settings.libraryLocations = { games, pkg };
	settings.libraryLocationsSeeded = true;
	settings.transferNoticeSeen = true;
	bool ok = false;
	const Settings restored = Settings::fromJson(settings.toJson(), &ok);
	CHECK(ok);
	CHECK(restored.libraryLocationsSeeded);
	CHECK(restored.transferNoticeSeen);
	CHECK_EQ(restored.libraryLocations.size(), static_cast<size_t>(2));
	CHECK_EQ(restored.libraryLocations[0].name, std::string("My games"));
	CHECK_EQ(restored.libraryLocations[0].path, std::string("/media/games"));
	CHECK_EQ(restored.libraryLocations[0].where, std::string("pc"));
	CHECK(restored.libraryLocations[0].favorite);
	CHECK(!restored.libraryLocations[0].inSearch);
	CHECK_EQ(restored.libraryLocations[1].where, std::string("console"));
	CHECK(restored.libraryLocations[1].inSearch);
	// One without a path is not a place.
	CHECK(Settings::fromJson(R"({"library_locations":[{"id":"x","path":""}]})", &ok).libraryLocations.empty());
}

ORBISLINK_TEST(hand_edited_theme_colours_are_checked)
{
	bool ok = false;
	const Settings restored = Settings::fromJson(
		R"({"theme_colors":{"accent":"#12AB3F","hen":"gold","ok":"#12345","error":"#GGGGGG"}})", &ok);
	CHECK(ok);
	CHECK_EQ(restored.themeColors.size(), static_cast<size_t>(1));
	CHECK_EQ(restored.themeColors.at("accent"), std::string("#12AB3F"));
}

ORBISLINK_TEST(each_console_has_an_identifier_and_ports_of_its_own)
{
	// Settings from before: no identifiers, and one port for every console of a kind.
	bool ok = false;
	Settings settings = Settings::fromJson(R"({"console_name":"Sala PS4","console_address":"192.0.2.10","ftp_port":2121,
		"ftp_port_ps5":1337,"installer_port":12800,"consoles":[{"name":"Sala PS4","address":"192.0.2.10","type":"ps4"},
		{"name":"Quarto PS5","address":"192.0.2.11","type":"ps5"},{"name":"Outra","address":"192.0.2.12"}]})", &ok);
	CHECK(ok && settings.consoles.size() == 3);
	std::set<std::string> ids;
	for(const ConsoleEntry &console : settings.consoles)
		CHECK(console.id.size() == 8 && ids.insert(console.id).second);
	const auto ports = [&settings](const char *address) {
		const Settings its = settingsFor(settings, address);
		return std::to_string(its.ftpPort) + " " + std::to_string(its.installerPort);
	};
	CHECK_EQ(ports("192.0.2.10"), std::string("2121 12800"));
	CHECK_EQ(ports("192.0.2.11"), std::string("1337 12800"));
	CHECK_EQ(settingsFor(settings, "192.0.2.11").consoleName, std::string("Quarto PS5"));

	// The firmware kept is a PS5's only when the console is known to be one.
	for(ConsoleEntry &console : settings.consoles)
		console.firmware = 0x1442;
	CHECK_EQ(ps5FirmwareOf(settings, "192.0.2.10"), 0);
	CHECK_EQ(ps5FirmwareOf(settings, "192.0.2.11"), 0x1442);
	CHECK_EQ(ps5FirmwareOf(settings, "192.0.2.12"), 0);
	CHECK_EQ(ps5FirmwareOf(settings, "192.0.2.13"), 0);

	// One console's port is nobody else's, and one that is the general one again follows it.
	setPortsFor(settings, "192.0.2.11", 2121, 9090);
	setPortsFor(settings, "192.0.2.10", 2021, 12800);
	CHECK_EQ(ports("192.0.2.10"), std::string("2021 12800"));
	CHECK_EQ(ports("192.0.2.11"), std::string("2121 9090"));
	CHECK_EQ(ports("192.0.2.12"), std::string("2121 12800"));
	const Settings again = Settings::fromJson(settings.toJson(), &ok);
	CHECK(ok && again.consoles.size() == 3);
	for(size_t i = 0; i < 3; ++i)
		CHECK(again.consoles[i].id == settings.consoles[i].id && again.consoles[i].ftpPort == settings.consoles[i].ftpPort
			&& again.consoles[i].installerPort == settings.consoles[i].installerPort);
	setPortsFor(settings, "192.0.2.10", 2121, 12800);
	CHECK_EQ(settings.consoles[0].ftpPort, uint16_t(0));

	// An identifier edited by hand, or twice in the file, is made again; the first keeps its own.
	settings.consoles[1].id = settings.consoles[0].id;
	settings.consoles[2].id = "../../x";
	const std::string kept = settings.consoles[0].id;
	normaliseConsoles(settings);
	CHECK(settings.consoles[0].id == kept && settings.consoles[1].id != kept && settings.consoles[2].id.size() == 8);

	// Typed before there is any console: nowhere else to keep them.
	Settings none;
	setPortsFor(none, "", 2021, 9090);
	CHECK(none.ftpPort == 2021 && none.installerPort == 9090);
}

ORBISLINK_TEST(dualsense_switches_round_trip)
{
	Settings settings;
	settings.streamTriggerEffects = false;
	settings.streamHaptics = false;
	const Settings restored = Settings::fromJson(settings.toJson());
	CHECK(!restored.streamTriggerEffects);
	CHECK(!restored.streamHaptics);
	// Files from before these existed: on.
	const Settings older = Settings::fromJson("{}");
	CHECK(older.streamTriggerEffects);
	CHECK(older.streamHaptics);
}

ORBISLINK_TEST(controller_profiles_create_switch_and_follow_edits)
{
	Settings settings;
	settings.padBindings = { { "a", "circle" }, { "b", "cross" } };
	settings.keyboardBindings = { { "cross", 32 } };

	// A pad-only profile, from the maps in use; it becomes the one in use.
	CHECK(createControllerProfile(settings, "  Racing ", false));
	CHECK_EQ(settings.activeControllerProfile, std::string("Racing"));
	CHECK_EQ(settings.controllerProfiles.size(), static_cast<size_t>(1));
	CHECK(settings.controllerProfiles[0].padBindings == settings.padBindings);
	CHECK(!settings.controllerProfiles[0].withKeyboard);
	CHECK(settings.controllerProfiles[0].keyboardBindings.empty());
	// Empty or taken names (ignoring case) are refused.
	CHECK(!createControllerProfile(settings, "   ", false));
	CHECK(!createControllerProfile(settings, "racing", true));

	// Edits while a profile is in use are kept in it; the keyboard is not,
	// since this profile does not carry it.
	recordPadBindings(settings, { { "x", "triangle" } });
	recordKeyboardBindings(settings, { { "cross", 65 } });
	CHECK(settings.controllerProfiles[0].padBindings == (std::map<std::string, std::string> { { "x", "triangle" } }));
	CHECK(settings.controllerProfiles[0].keyboardBindings.empty());
	CHECK_EQ(settings.keyboardBindings.at("cross"), 65);

	// A second one, with the keyboard.
	CHECK(createControllerProfile(settings, "Menus", true));
	CHECK_EQ(settings.controllerProfiles[1].keyboardBindings.at("cross"), 65);
	recordKeyboardBindings(settings, { { "cross", 66 } });
	CHECK_EQ(settings.controllerProfiles[1].keyboardBindings.at("cross"), 66);

	// Switching to the pad-only one leaves the keyboard as it is.
	CHECK(useControllerProfile(settings, "RACING"));
	CHECK_EQ(settings.activeControllerProfile, std::string("Racing"));
	CHECK(settings.padBindings == (std::map<std::string, std::string> { { "x", "triangle" } }));
	CHECK_EQ(settings.keyboardBindings.at("cross"), 66);
	// Switching to the one with the keyboard brings its keys.
	recordKeyboardBindings(settings, {});
	CHECK(useControllerProfile(settings, "Menus"));
	CHECK_EQ(settings.keyboardBindings.at("cross"), 66);
	CHECK(!useControllerProfile(settings, "Nope"));
	CHECK_EQ(settings.activeControllerProfile, std::string("Menus"));

	// No profile: the maps stay, and edits no longer go into any profile.
	CHECK(useControllerProfile(settings, ""));
	CHECK(settings.activeControllerProfile.empty());
	recordPadBindings(settings, {});
	CHECK(!settings.controllerProfiles[1].padBindings.empty());
}

ORBISLINK_TEST(controller_profiles_rename_delete_and_defaults)
{
	Settings settings;
	settings.padBindings = { { "a", "circle" } };
	settings.keyboardBindings = { { "cross", 32 } };
	CHECK(createControllerProfile(settings, "One", true));
	CHECK(createControllerProfile(settings, "Two", false));

	// Renaming: not to a taken name, but changing only the case is fine.
	CHECK(!renameControllerProfile(settings, "Two", "one"));
	CHECK(!renameControllerProfile(settings, "Two", " "));
	CHECK(!renameControllerProfile(settings, "Three", "Four"));
	CHECK(renameControllerProfile(settings, "Two", "TWO"));
	CHECK(renameControllerProfile(settings, "two", "Driving"));
	// It was in use: still is, under its new name.
	CHECK_EQ(settings.activeControllerProfile, std::string("Driving"));

	// Restoring defaults: the pad map; the keyboard only with a profile that has it.
	restoreControllerDefaults(settings);
	CHECK(settings.padBindings.empty());
	CHECK(settings.controllerProfiles[1].padBindings.empty());
	CHECK_EQ(settings.keyboardBindings.at("cross"), 32);
	CHECK(useControllerProfile(settings, "One"));
	restoreControllerDefaults(settings);
	CHECK(settings.keyboardBindings.empty());
	CHECK(settings.controllerProfiles[0].keyboardBindings.empty());
	CHECK(settings.controllerProfiles[0].withKeyboard);

	// Deleting the one in use leaves none in use, and the maps as they were.
	settings.padBindings = { { "b", "square" } };
	CHECK(deleteControllerProfile(settings, "one"));
	CHECK(settings.activeControllerProfile.empty());
	CHECK_EQ(settings.controllerProfiles.size(), static_cast<size_t>(1));
	CHECK_EQ(settings.controllerProfiles[0].name, std::string("Driving"));
	CHECK_EQ(settings.padBindings.at("b"), std::string("square"));
	CHECK(!deleteControllerProfile(settings, "one"));
}

ORBISLINK_TEST(controller_profiles_round_trip_and_bad_entries)
{
	Settings settings;
	settings.padBindings = { { "a", "circle" } };
	settings.keyboardBindings = { { "cross", 32 } };
	CHECK(createControllerProfile(settings, "Pad only", false));
	CHECK(createControllerProfile(settings, "Everything", true));
	bool ok = false;
	const Settings restored = Settings::fromJson(settings.toJson(), &ok);
	CHECK(ok);
	CHECK_EQ(restored.controllerProfiles.size(), static_cast<size_t>(2));
	CHECK_EQ(restored.activeControllerProfile, std::string("Everything"));
	CHECK(!restored.controllerProfiles[0].withKeyboard);
	CHECK(restored.controllerProfiles[0].padBindings == settings.padBindings);
	CHECK(restored.controllerProfiles[1].withKeyboard);
	CHECK(restored.controllerProfiles[1].keyboardBindings == settings.keyboardBindings);

	// Hand-edited: nameless, repeated, wrong types, and an active one that
	// is not in the list.
	const Settings odd = Settings::fromJson(R"({
		"controller_profiles": [
			{ "name": "", "pad_bindings": { "a": "circle" } },
			{ "name": "Keep", "pad_bindings": { "a": "circle", "b": 3 }, "keyboard_bindings": { "cross": "x", "circle": 70 } },
			{ "name": "keep" },
			"not an object",
			{ "name": "Other", "keyboard_bindings": [] }
		],
		"controller_profile_active": "missing"
	})", &ok);
	CHECK(ok);
	CHECK_EQ(odd.controllerProfiles.size(), static_cast<size_t>(2));
	CHECK_EQ(odd.controllerProfiles[0].name, std::string("Keep"));
	CHECK_EQ(odd.controllerProfiles[0].padBindings.size(), static_cast<size_t>(1));
	CHECK(odd.controllerProfiles[0].withKeyboard);
	CHECK_EQ(odd.controllerProfiles[0].keyboardBindings.size(), static_cast<size_t>(1));
	CHECK(!odd.controllerProfiles[1].withKeyboard);
	CHECK(odd.activeControllerProfile.empty());
	// The active one found ignoring case takes the profile's own spelling.
	const Settings cased = Settings::fromJson(
		R"({"controller_profiles":[{"name":"Keep"}],"controller_profile_active":"KEEP"})");
	CHECK_EQ(cased.activeControllerProfile, std::string("Keep"));
}

TEST_MAIN()
