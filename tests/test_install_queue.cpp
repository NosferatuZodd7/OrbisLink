// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/common/installation.h"
#include "orbislink/common/json.h"
#include "orbislink/common/util.h"
#include "orbislink/http/local_http_server.h"
#include "orbislink/installer/error_codes.h"
#include "orbislink/library/console_leftovers.h"
#include "orbislink/net/http_client.h"
#include "orbislink/queue/install_queue.h"
#include "orbislink/queue/queue_activity.h"
#include "fake_ftp_server.h"
#include "test_fixtures.h"
#include "test_support.h"

#include <algorithm>
#include <atomic>
#include <functional>
#include <mutex>
#include <chrono>
#include <future>
#include <sstream>
#include <thread>
#include <utility>

using namespace orbislink;
using namespace orbislink_test;

namespace {

// Fake installer: implements IInstallerBackend to test the queue without a PS4.
class FakeInstaller : public IInstallerBackend
{
public:
	std::atomic<bool> available { true };
	std::atomic<bool> alreadyInstalled { false };
	// Cannot say what is installed (nexHEN's package server).
	std::atomic<bool> existsUnknown { false };
	std::atomic<int> failWithCode { 0 };
	// The first installs answer "task duplicated", as when an earlier try
	// left its task in the console's downloads.
	std::atomic<int> duplicatedTimes { 0 };
	// What find_task answers (-1: no such task).
	std::atomic<int> staleTask { -1 };
	std::atomic<int> unregisterCalls { 0 };
	std::string foundFor;
	// Like etaHEN's DPI v2: starts installs and says nothing more.
	std::atomic<bool> onlyStarts { false };
	std::atomic<int> task { 42 }; // what an install is given; -1: none
	std::atomic<int> installCalls { 0 };
	std::atomic<int> stopCalls { 0 };
	std::atomic<int64_t> totalBytes { 0 };
	std::atomic<int64_t> transferred { 0 };
	std::atomic<int> stepBytes { 4096 };
	std::vector<std::string> lastUrls;
	// Like nexHEN: an error in words, or only a percentage (set before start).
	std::string errorText;
	std::atomic<bool> percentOnly { false };
	std::atomic<bool> waiting { false }; // its turn has not come: nothing moves
	std::atomic<bool> stopRefused { false };
	std::atomic<int64_t> says { -1 }, saysTotal { -1 }; // what it says it has, and of how much
	std::atomic<int> preparing { 0 };
	std::function<void()> whenAsked;     // as it is asked how an install goes (set before start)
	std::function<void()> cancels;       // cancels the install as it is about to be asked for (set before start)

	// Like a PS5's installer (etaHEN, Prospero Manager).
	std::atomic<bool> ps5 { false };
	// Like nexHEN v1.50 on a PS5: a path is queued, and refused once its turn comes.
	std::atomic<bool> refusesPaths { false };
	std::vector<std::string> asked;    // the address of each install asked for; read once it has begun
	std::function<void()> unanswered; // what happens while the next one is asked for, and gets no answer
	std::atomic<bool> goneFromList { false };
	// Like nexHEN on a PS5: the console goes on by itself; and what it still lists after the app was closed.
	std::atomic<bool> handsOver { false };
	std::string stillLists;
	InstallerResult followAgain(int number, const std::string &uri) override
	{
		return number == task && uri == stillLists ? InstallerResult::success() : InstallerResult::failure("not listed");
	}
	bool installsFromConsole() const override { return ps5.load(); }
	std::string name() const override { return "Test installer"; }
	std::string endpoint() const override { return "http://fake"; }
	bool probe(std::string *detail) override
	{
		if(detail)
			*detail = available.load() ? "ok" : "no reply";
		return available.load();
	}

	InstallerResult installDirect(const std::vector<std::string> &urls, InstallTaskHandle *handle) override
	{
		if(!available.load())
			return InstallerResult::error(provider::ErrorKind::Unreachable, "Remote installer unavailable. Open Remote Package Installer on the console.");
		asked.push_back(urls.empty() ? std::string() : urls.front());
		if(unanswered)
		{
			std::exchange(unanswered, {})();
			return InstallerResult::error(provider::ErrorKind::Unreachable, "timed out");
		}
		if(cancels)
		{
			cancels();
			return InstallerResult::failure("cancelled");
		}
		if(duplicatedTimes.load() > 0)
		{
			--duplicatedTimes;
			InstallerResult result;
			result.errorCode = kBgftTaskDuplicated;
			result.message = describeConsoleError(kBgftTaskDuplicated);
			return result;
		}
		if(failWithCode.load() != 0)
		{
			InstallerResult result;
			result.errorCode = static_cast<uint32_t>(failWithCode.load());
			result.message = "simulated error";
			return result;
		}
		lastUrls = urls;
		++installCalls;
		transferred.store(0);
		if(handle)
		{
			handle->taskId = task.load();
			handle->title = "Console title";
		}
		return InstallerResult::success();
	}

	InstallerResult installFromReferenceJson(const std::string &, InstallTaskHandle *) override
	{
		return InstallerResult::failure("not used");
	}

	InstallerResult isExists(const std::string &, bool *exists, int64_t *size) override
	{
		if(existsUnknown)
			return InstallerResult::failure("cannot say");
		if(exists)
			*exists = alreadyInstalled.load();
		if(size)
			*size = alreadyInstalled.load() ? 1024 : -1;
		return InstallerResult::success();
	}

	InstallerResult taskProgress(int, TaskProgress *progress) override
	{
		if(whenAsked)
			whenAsked();
		if(!available.load())
			return InstallerResult::error(provider::ErrorKind::Unreachable, "Remote installer unavailable. Open Remote Package Installer on the console.");
		if(goneFromList)
			return InstallerResult::failure("no longer listed");
		const int64_t total = totalBytes.load();
		int64_t done = waiting ? 0 : transferred.load() + stepBytes.load();
		if(done > total)
			done = total;
		transferred.store(done);
		if(progress)
		{
			progress->lengthTotal = total;
			progress->transferredTotal = done;
			progress->length = total;
			progress->transferred = done;
			progress->restSecTotal = done >= total ? 0 : 5;
			progress->errorText = errorText;
			progress->waiting = waiting;
			progress->handedOver = handsOver;
			progress->preparingPercent = preparing;
			if(says >= 0)
			{
				progress->transferredTotal = says;
				progress->lengthTotal = saysTotal;
			}
			if(refusesPaths && !lastUrls.empty() && lastUrls.front().front() == '/')
			{
				progress->errorText = "Install failed to start";
				progress->errorResult = static_cast<int>(0x80B2150Fu);
				progress->notStarted = true;
				progress->transferredTotal = progress->transferred = 0;
			}
			if(percentOnly)
			{
				progress->lengthTotal = progress->length = progress->transferredTotal = progress->transferred = 0;
				progress->reportedPercent = total > 0 ? 100.0 * static_cast<double>(done) / static_cast<double>(total) : 0;
			}
		}
		return InstallerResult::success();
	}

	InstallerResult findTask(const std::string &contentId, TaskSubType, int *taskId) override
	{
		if(staleTask.load() < 0)
			return InstallerResult::failure("no such task");
		foundFor = contentId;
		if(taskId)
			*taskId = staleTask.load();
		return InstallerResult::success();
	}
	InstallerResult startTask(int) override { return InstallerResult::success(); }
	InstallerResult stopTask(int) override
	{
		++stopCalls;
		if(stopRefused)
			return InstallerResult::failure("no");
		return available ? InstallerResult::success() : InstallerResult::error(provider::ErrorKind::Unreachable, "silent");
	}
	InstallerResult pauseTask(int) override { return InstallerResult::success(); }
	InstallerResult resumeTask(int) override { return InstallerResult::success(); }
	InstallerResult unregisterTask(int) override { ++unregisterCalls; return InstallerResult::success(); }
	std::atomic<int> uninstallGameCalls { 0 };
	std::atomic<int> uninstallPatchCalls { 0 };
	std::atomic<bool> uninstallFails { false };
	std::atomic<provider::ErrorKind> uninstallKind { provider::ErrorKind::Failed };
	InstallerResult uninstallGame(const std::string &) override
	{
		++uninstallGameCalls;
		return uninstallFails.load() ? InstallerResult::error(uninstallKind.load(), "simulated uninstall error")
									 : InstallerResult::success();
	}
	InstallerResult uninstallPatch(const std::string &) override
	{
		++uninstallPatchCalls;
		return InstallerResult::success();
	}
	InstallerResult uninstallAdditionalContent(const std::string &) override { return InstallerResult::success(); }
	InstallerResult uninstallTheme(const std::string &) override { return InstallerResult::success(); }
	bool followsTasks() const override { return !onlyStarts.load(); }
};

struct PkgFile
{
	std::string path;
	explicit PkgFile(const std::string &name, const PkgOptions &options)
	{
		path = writeTempFile(name, buildPkg(options));
	}
	~PkgFile() { removeTempFile(path); }
};

PkgOptions gameOptions(const std::string &titleId, const std::string &title)
{
	PkgOptions options;
	options.contentId = "UP0001-" + titleId + "_00-ORBISLINKTEST001";
	options.sfoEntries = { { "CATEGORY", "gd" }, { "TITLE", title }, { "TITLE_ID", titleId },
		{ "APP_VER", "01.00" } };
	return options;
}

PkgOptions patchOptions(const std::string &titleId, const std::string &title)
{
	PkgOptions options = gameOptions(titleId, title);
	options.contentFlags = 0x00100000;
	options.sfoEntries[0].second = "gp";
	return options;
}

PkgOptions dlcOptions(const std::string &titleId, const std::string &title)
{
	PkgOptions options = gameOptions(titleId, title);
	options.contentType = 0x1B;
	options.sfoEntries[0].second = "ac";
	return options;
}

bool waitFor(const std::function<bool()> &predicate, int timeoutMs = 8000)
{
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
	while(std::chrono::steady_clock::now() < deadline)
	{
		if(predicate())
			return true;
		std::this_thread::sleep_for(std::chrono::milliseconds(20));
	}
	return predicate();
}

InstallQueue::Tuning fastTuning()
{
	InstallQueue::Tuning tuning;
	tuning.progressPollMs = 20;
	tuning.stallTimeoutMs = 500;
	return tuning;
}

} // namespace

ORBISLINK_TEST(an_installed_title_is_removed_before_its_new_version_and_only_then)
{
	FakeInstaller installer;
	bool removed = true;
	// Not on the console: nothing is removed.
	CHECK(removeInstalledTitle(installer, "CUSA00001", &removed).ok);
	CHECK(!removed);
	CHECK_EQ(installer.uninstallGameCalls.load(), 0);
	// On the console: its update and the app come off.
	installer.alreadyInstalled = true;
	CHECK(removeInstalledTitle(installer, "CUSA00001", &removed).ok);
	CHECK(removed);
	CHECK_EQ(installer.uninstallGameCalls.load(), 1);
	CHECK_EQ(installer.uninstallPatchCalls.load(), 1);
	// The console refuses: the failure is reported, nothing claimed removed.
	installer.uninstallFails = true;
	CHECK(!removeInstalledTitle(installer, "CUSA00001", &removed).ok);
	CHECK(!removed);
	// It cannot say: nothing is tried unless the caller knows it is there,
	// and then the refusal is reported instead of an install that conflicts.
	installer.existsUnknown = true;
	CHECK(removeInstalledTitle(installer, "CUSA00001", &removed).ok);
	CHECK_EQ(installer.uninstallGameCalls.load(), 2);
	CHECK(!removeInstalledTitle(installer, "CUSA00001", &removed, true).ok);
	CHECK_EQ(installer.uninstallGameCalls.load(), 3);
	CHECK(!removed);
	// Nobody there uninstalls (a PS5, nexHEN alone), or nothing answers: the new
	// version goes on, and the console decides.
	for(const provider::ErrorKind kind : { provider::ErrorKind::NotSupported, provider::ErrorKind::Unreachable })
	{
		installer.uninstallKind = kind;
		CHECK(removeInstalledTitle(installer, "CUSA00001", &removed, true).ok);
		CHECK(!removed);
	}
}

ORBISLINK_TEST(orders_game_patch_dlc_of_the_same_title_id)
{
	PkgFile dlc("order-dlc.pkg", dlcOptions("CUSA00001", "Game A"));
	PkgFile patch("order-patch.pkg", patchOptions("CUSA00001", "Game A"));
	PkgFile game("order-game.pkg", gameOptions("CUSA00001", "Game A"));

	InstallQueue queue(InstallQueue::Dependencies {}, Settings {});
	std::vector<std::string> rejected;
	// Dropped out of order, on purpose.
	queue.enqueue({ dlc.path, patch.path, game.path }, TransferMode::DirectInstall, &rejected);
	CHECK(rejected.empty());

	const auto tasks = queue.tasks();
	CHECK_EQ(tasks.size(), static_cast<size_t>(3));
	CHECK(tasks[0].category == PkgCategory::Game);
	CHECK(tasks[1].category == PkgCategory::Patch);
	CHECK(tasks[2].category == PkgCategory::Dlc);
}

ORBISLINK_TEST(orders_a_ps5s_game_update_and_add_on)
{
	PkgFile game("order5-game.pkg", gameOptions("CUSA00001", "Five")), patch("order5-patch.pkg", gameOptions("CUSA00001", "Five")),
		dlc("order5-dlc.pkg", gameOptions("CUSA00001", "Five"));
	writeTempFile("order5-game.pkg", buildPs5Pkg(0x20, 0, "GAME000000000005", "Five", "01.000.000"));
	writeTempFile("order5-patch.pkg", buildPs5Pkg(0x20, 0x00100000, "GAME000000000005", "Five", "01.002.000"));
	writeTempFile("order5-dlc.pkg", buildPs5Pkg(0x21, 0, "EXTRAPACK0000005", "Five Extra", "01.000.000"));
	InstallQueue queue(InstallQueue::Dependencies {}, Settings {});
	queue.enqueue({ dlc.path, patch.path, game.path }, TransferMode::DirectInstall);
	const auto tasks = queue.tasks();
	CHECK_EQ(tasks.size(), static_cast<size_t>(3));
	CHECK(tasks[0].category == PkgCategory::Game);
	CHECK(tasks[1].category == PkgCategory::Patch);
	CHECK(tasks[2].category == PkgCategory::Dlc);
}

ORBISLINK_TEST(keeps_order_across_different_titles)
{
	PkgFile patchB("order2-patchb.pkg", patchOptions("CUSA00002", "Game B"));
	PkgFile gameA("order2-gamea.pkg", gameOptions("CUSA00001", "Game A"));
	PkgFile gameB("order2-gameb.pkg", gameOptions("CUSA00002", "Game B"));

	InstallQueue queue(InstallQueue::Dependencies {}, Settings {});
	queue.enqueue({ patchB.path, gameA.path, gameB.path }, TransferMode::DirectInstall);

	const auto tasks = queue.tasks();
	CHECK_EQ(tasks.size(), static_cast<size_t>(3));
	CHECK_EQ(tasks[0].titleId, std::string("CUSA00002"));
	CHECK(tasks[0].category == PkgCategory::Game); // the game goes ahead of the patch
	CHECK_EQ(tasks[1].titleId, std::string("CUSA00002"));
	CHECK_EQ(tasks[2].titleId, std::string("CUSA00001"));
}

ORBISLINK_TEST(an_install_after_an_upload_goes_before_the_tasks_waiting)
{
	PkgFile first("next-first.pkg", gameOptions("CUSA00003", "First"));
	PkgFile second("next-second.pkg", gameOptions("CUSA00004", "Second"));
	PkgFile sent("next-sent.pkg", gameOptions("CUSA00005", "Sent"));

	InstallQueue queue(InstallQueue::Dependencies {}, Settings {});
	queue.enqueue({ first.path, second.path }, TransferMode::FtpUpload);
	// What an upload queues once it is done: its install, to go next.
	queue.enqueue({ sent.path }, TransferMode::DirectInstall, nullptr, nullptr,
		[](QueueTask &install) { install.next = true; });

	const auto tasks = queue.tasks();
	CHECK_EQ(tasks.size(), static_cast<size_t>(3));
	CHECK_EQ(tasks[0].titleId, std::string("CUSA00005"));
	CHECK(tasks[0].mode == TransferMode::DirectInstall);
	CHECK_EQ(tasks[1].titleId, std::string("CUSA00003"));
	CHECK_EQ(tasks[2].titleId, std::string("CUSA00004"));
}

ORBISLINK_TEST(refuses_invalid_files)
{
	PkgOptions broken;
	broken.validMagic = false;
	const std::string path = writeTempFile("invalid.pkg", buildPkg(broken));

	InstallQueue queue(InstallQueue::Dependencies {}, Settings {});
	std::vector<std::string> rejected;
	const auto ids = queue.enqueue({ path }, TransferMode::DirectInstall, &rejected);
	CHECK(ids.empty());
	CHECK_EQ(rejected.size(), static_cast<size_t>(1));
	CHECK(rejected[0].find("valid PS4 or PS5 package") != std::string::npos);
	removeTempFile(path);
}

ORBISLINK_TEST(a_ps5_package_installs_on_a_ps5_and_not_on_a_ps4)
{
	PkgOptions options;
	options.contentId = "UP9000-PPSA01234_00-ORBISLINKPS50001";
	options.includeSfo = false;
	const std::string path = writeTempFile("ps5-game.pkg", buildPs5Pkg(options, false));

	FakeInstaller installer;
	InstallQueue::Dependencies deps;
	deps.installer = &installer;
	{
		InstallQueue queue(deps, Settings {});
		std::vector<std::string> rejected;
		CHECK(queue.enqueue({ path }, TransferMode::DirectInstall, &rejected).empty());
		CHECK_EQ(rejected.size(), static_cast<size_t>(1));
		CHECK(rejected[0].find("only a PS5 installs it") != std::string::npos);
	}
	installer.ps5.store(true);
	{
		InstallQueue queue(deps, Settings {});
		std::vector<std::string> rejected;
		const auto ids = queue.enqueue({ path }, TransferMode::DirectInstall, &rejected);
		CHECK_EQ(ids.size(), static_cast<size_t>(1));
		CHECK(rejected.empty());
		const auto tasks = queue.tasks();
		CHECK_EQ(tasks.size(), static_cast<size_t>(1));
		CHECK_EQ(tasks[0].titleId, std::string("PPSA01234"));
	}
	removeTempFile(path);
}

ORBISLINK_TEST(copies_any_file_over_ftp_but_installs_only_packages)
{
	const std::string iso = writeTempFile("Some Game (Europe).iso", std::vector<uint8_t>(4096, 0x58));
	// A PS3 package (for RPCS3 on the console): "\x7FPKG", platform 1.
	std::vector<uint8_t> ps3(8192, 0);
	ps3[0] = 0x7F;
	ps3[1] = 'P';
	ps3[2] = 'K';
	ps3[3] = 'G';
	ps3[5] = 1;
	const std::string ps3Pkg = writeTempFile("A PS3 Game.pkg", ps3);

	InstallQueue queue(InstallQueue::Dependencies {}, Settings {});
	std::vector<std::string> rejected;
	// Over FTP both go as they are, a .pkg that is not a PS4 one too.
	const auto ids = queue.enqueue({ iso, ps3Pkg }, TransferMode::FtpUpload, &rejected);
	CHECK_EQ(ids.size(), static_cast<size_t>(2));
	CHECK(rejected.empty());
	const auto tasks = queue.tasks();
	CHECK_EQ(tasks.size(), static_cast<size_t>(2));
	for(const QueueTask &task : tasks)
	{
		CHECK(task.title == baseName(iso) || task.title == baseName(ps3Pkg));
		CHECK(task.category == PkgCategory::Unknown);
		CHECK_EQ(task.totalBytes, task.title == baseName(iso) ? static_cast<int64_t>(4096) : static_cast<int64_t>(8192));
	}
	// And never to be installed directly, saying what it is.
	CHECK(queue.enqueue({ iso }, TransferMode::DirectInstall).empty());
	std::vector<std::string> refused;
	CHECK(queue.enqueue({ ps3Pkg }, TransferMode::DirectInstall, &refused).empty());
	CHECK_EQ(refused.size(), static_cast<size_t>(1));
	CHECK(refused[0].find("A PS3 package, not a PS4 one.") != std::string::npos);
	removeTempFile(iso);
	removeTempFile(ps3Pkg);
}

ORBISLINK_TEST(firmware_library_overrides_are_never_queued)
{
	const std::string library = writeTempFile("libSceAgc.sprx", std::vector<uint8_t>(64, 1));
	InstallQueue queue(InstallQueue::Dependencies {}, Settings {});
	for(const char *directory : { "/data/homebrew/Jogo/fakelib", "/data/homebrew/backports/PPSA00000" })
	{
		std::vector<std::string> rejected;
		const std::string into = directory;
		CHECK(queue.enqueue({ library }, TransferMode::FtpUpload, &rejected, nullptr,
				   [&into](QueueTask &task) { task.remoteDirectory = into; })
				  .empty());
		CHECK_EQ(rejected.size(), static_cast<size_t>(1));
		CHECK(rejected[0].find("Firmware library overrides are not sent by this app.") != std::string::npos);
	}
	// Nor by the folder that uploads go to when none is said.
	Settings intoOverrides;
	intoOverrides.ftpUploadDirectory = "/data/homebrew/Jogo/fakelib";
	CHECK(InstallQueue(InstallQueue::Dependencies {}, intoOverrides).enqueue({ library }, TransferMode::FtpUpload).empty());
	const std::string into = "/data/homebrew/Jogo/sce_module";
	CHECK_EQ(queue.enqueue({ library }, TransferMode::FtpUpload, nullptr, nullptr,
				 [&into](QueueTask &task) { task.remoteDirectory = into; })
				 .size(),
		static_cast<size_t>(1));
	// A package is not a library, whatever its folder is called; only the
	// name it gets on the console counts.
	const std::string package = writeTempFile("update.pkg", std::vector<uint8_t>(64, 1));
	const std::string backports = "/data/pkg/backports";
	const auto intoBackports = [&backports](QueueTask &task) { task.remoteDirectory = backports; };
	CHECK_EQ(queue.enqueue({ package }, TransferMode::FtpUpload, nullptr, nullptr, intoBackports).size(),
		static_cast<size_t>(1));
	const std::vector<std::string> renamed { "libSceAgc.sprx" };
	CHECK(queue.enqueue({ package }, TransferMode::FtpUpload, nullptr, &renamed, intoBackports).empty());
	removeTempFile(package);
	removeTempFile(library);
}

ORBISLINK_TEST(history_keeps_whole_the_folders_that_can_still_be_retried)
{
	const std::string file = writeTempFile("data.bin", std::vector<uint8_t>(8, 1));
	InstallQueue::Tuning tuning;
	tuning.historyLimit = 1;
	tuning.recoverableFolders = 2;
	InstallQueue queue(InstallQueue::Dependencies {}, Settings {}, tuning);
	const auto cancelFolder = [&](const std::string &staged) {
		const auto ids = queue.enqueue({ file, file, file }, TransferMode::FtpUpload, nullptr, nullptr,
			[&staged](QueueTask &task) { task.stagedFolder = staged; });
		for(const std::string &id : ids)
			CHECK(queue.cancel(id));
	};
	const auto kept = [&](const std::string &staged) {
		size_t count = 0;
		for(const QueueTask &task : queue.history())
			count += task.stagedFolder == staged ? 1 : 0;
		return count;
	};
	cancelFolder(""); // not part of any folder: the usual limit
	CHECK_EQ(queue.history().size(), static_cast<size_t>(1));
	for(const char *staged : { "/a", "/b", "/c" })
		cancelFolder(staged);
	// The newest folders, whole; the oldest goes, so the history has an end.
	CHECK_EQ(kept("/a"), static_cast<size_t>(0));
	CHECK_EQ(kept("/b"), static_cast<size_t>(3));
	CHECK_EQ(kept("/c"), static_cast<size_t>(3));
	CHECK_EQ(queue.history(2).size(), static_cast<size_t>(2));

	// Without one of its files a folder cannot be made whole: they go together.
	CHECK(queue.remove(queue.history().front().id));
	CHECK_EQ(kept("/c"), static_cast<size_t>(0));
	CHECK_EQ(kept("/b"), static_cast<size_t>(3));
	removeTempFile(file);
}

ORBISLINK_TEST(direct_install_end_to_end)
{
	PkgFile game("flow-game.pkg", gameOptions("CUSA00010", "Flow Game"));

	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = "127.0.0.1";
	config.port = 0;
	config.autoSelectPort = false;
	std::string error;
	CHECK(server.start(config, &error));

	FakeInstaller installer;
	installer.totalBytes.store(fileSize(game.path));

	InstallQueue::Dependencies deps;
	deps.httpServer = &server;
	deps.installer = &installer;

	Settings settings;
	settings.checkAlreadyInstalled = false;

	InstallQueue queue(deps, settings, fastTuning());
	std::atomic<int> notifications { 0 };
	queue.setListener([&](const QueueTask &) { ++notifications; });

	const std::string id = queue.enqueueOne(game.path, TransferMode::DirectInstall);
	CHECK(!id.empty());
	queue.start();

	CHECK(waitFor([&]() {
		QueueTask task;
		return queue.task(id, &task) && task.state == TaskState::Completed;
	}));
	queue.stop();

	QueueTask task;
	CHECK(queue.task(id, &task));
	CHECK(task.state == TaskState::Completed);
	CHECK_EQ(task.title, std::string("Console title"));
	CHECK(task.installed());
	CHECK_EQ(task.doneBytes, task.totalBytes);
	CHECK(notifications.load() > 0);
	CHECK_EQ(installer.installCalls.load(), 1);
	// The URL sent to the console points at the local server's token.
	CHECK_EQ(installer.lastUrls.size(), static_cast<size_t>(1));
	CHECK(installer.lastUrls[0].find("/f/") != std::string::npos);
	// The token is removed when the task finishes.
	CHECK(server.allStats().empty());
	server.stop();
}

// Dependencies::mayBegin: what another device is at waits, with what is its own; the rest goes on meanwhile.
ORBISLINK_TEST(what_another_device_is_at_waits_and_the_rest_goes_on)
{
	PkgFile game("other-device-a.pkg", gameOptions("CUSA00010", "Held")), other("other-device-b.pkg", gameOptions("CUSA00011", "Free"));
	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = "127.0.0.1";
	config.port = 0;
	config.autoSelectPort = false;
	CHECK(server.start(config, nullptr));

	FakeInstaller installer;
	installer.totalBytes.store(fileSize(game.path));
	std::atomic<bool> busy { true };
	std::atomic<int> asked { 0 };
	std::atomic<InstallQueue *> its { nullptr };
	std::atomic<bool> saysWhy { true }, pressNow { false }, pressed { false };
	InstallQueue::Dependencies deps;
	deps.httpServer = &server;
	deps.installer = &installer;
	deps.mayBegin = [&](const QueueTask &task) {
		if(task.titleId != "CUSA00010" || !busy)
			return HeldByOther();
		// Asked again: until the answer comes it still says why it waits, and can be sent all the same.
		QueueTask now;
		if(++asked > 1 && its.load() && its.load()->task(task.id, &now) && !now.overOther && !(now.heldByOther && now.message == "the TV"))
			saysWhy = false;
		if(pressNow && asked > 1 && !pressed)
			pressed = its.load()->goOverOther(task.id);
		return HeldByOther { 300, "the TV", false };
	};
	Settings settings;
	settings.checkAlreadyInstalled = false;
	enum { EndsByItself, Pressed, PressedWhileAsking };
	for(const int ends : { EndsByItself, Pressed, PressedWhileAsking })
	{
		busy = true;
		asked = 0;
		InstallQueue queue(deps, settings, fastTuning());
		its = &queue;
		const std::string held = queue.enqueueOne(game.path, TransferMode::DirectInstall);
		const std::string free = queue.enqueueOne(other.path, TransferMode::DirectInstall);
		const int before = installer.installCalls.load();
		queue.start();
		QueueTask task;
		CHECK(waitFor([&]() { return queue.task(free, &task) && task.state == TaskState::Completed; }));
		CHECK(queue.task(held, &task) && task.state == TaskState::Pending && task.heldByOther && task.message == "the TV" && task.attempts == 0);
		CHECK_EQ(installer.installCalls.load(), before + 1);
		CHECK(waitFor([&]() { return asked.load() > 2; })); // asked about again by itself
		if(ends == Pressed)
			CHECK(queue.goOverOther(held));
		pressNow = ends == PressedWhileAsking;
		if(ends == EndsByItself)
			busy = false;
		CHECK(waitFor([&]() { return queue.task(held, &task) && task.state == TaskState::Completed; }));
		CHECK(!task.heldByOther && task.attempts == 1);
		CHECK(!queue.goOverOther(held));
		queue.stop();
		its = nullptr;
	}
	CHECK(saysWhy.load() && pressed.load());
	pressNow = false;

	// Cancelled while it waits, and while it is being asked about.
	busy = true;
	InstallQueue queue(deps, settings, fastTuning());
	const std::string id = queue.enqueueOne(game.path, TransferMode::DirectInstall);
	queue.start();
	QueueTask task;
	CHECK(waitFor([&]() { return queue.task(id, &task) && task.heldByOther; }));
	CHECK(queue.cancel(id));
	CHECK(waitFor([&]() { return queue.task(id, &task) && task.state == TaskState::Cancelled; }));
	server.stop();
}

// What the person does while the other device is being asked about counts as if done before or after it.
ORBISLINK_TEST(what_is_done_while_another_device_is_asked_about_counts)
{
	PkgFile game("asked-game.pkg", gameOptions("CUSA00010", "Asked"));
	PkgFile update("asked-update.pkg", patchOptions("CUSA00010", "Asked"));
	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = "127.0.0.1";
	config.port = 0;
	config.autoSelectPort = false;
	CHECK(server.start(config, nullptr));
	test::FakeFtpServer console;
	CHECK(console.start());
	console.makeFolder("/data/pkg");
	FtpClient::Config ftpConfig;
	ftpConfig.host = "127.0.0.1";
	ftpConfig.port = console.port();
	FtpClient ftp(ftpConfig);
	FakeInstaller installer;
	installer.totalBytes.store(fileSize(game.path));
	Settings settings;
	settings.checkAlreadyInstalled = false;
	std::atomic<int> asked { 0 }, standsFrom { 2 }; // the question from which on `during` runs, once
	std::function<void()> during;
	std::mutex duringMutex;
	const auto set = [&](std::function<void()> what) {
		std::lock_guard<std::mutex> lock(duringMutex);
		during = std::move(what);
	};
	HeldByOther answer;
	InstallQueue::Dependencies deps;
	deps.httpServer = &server;
	deps.installer = &installer;
	deps.ftp = &ftp;
	deps.mayBegin = [&](const QueueTask &task) {
		std::function<void()> now;
		if(++asked >= standsFrom)
		{
			std::lock_guard<std::mutex> lock(duringMutex);
			now.swap(during);
		}
		if(now)
			now();
		return task.category == PkgCategory::Game ? answer : HeldByOther { 60000, "the TV", false };
	};
	const HeldByOther held { 50, "the TV", false }, putThere { 50, "the TV", true };
	QueueTask task;
	const auto ends = [&](InstallQueue &queue, const std::string &id, TaskState state) {
		return waitFor([&]() { return queue.task(id, &task) && task.state == state; });
	};

	{ // Sent all the same: that holds when it fails and is tried again.
		answer = held;
		installer.failWithCode = 5;
		InstallQueue queue(deps, settings, fastTuning());
		const std::string id = queue.enqueueOne(game.path, TransferMode::DirectInstall);
		set([&]() { CHECK(queue.goOverOther(id)); });
		queue.start();
		CHECK(ends(queue, id, TaskState::Error));
		installer.failWithCode = 0;
		const int before = asked;
		CHECK(queue.retry(id));
		CHECK(ends(queue, id, TaskState::Completed) && asked == before);
	}
	{ // And for the install that follows the upload.
		asked = 0;
		InstallQueue queue(deps, settings, fastTuning());
		const int before = installer.installCalls;
		const std::string id = queue.enqueueUploadTo(game.path, "/data/pkg", true);
		set([&]() { CHECK(queue.goOverOther(id)); });
		queue.start();
		CHECK(ends(queue, id, TaskState::Completed));
		CHECK(waitFor([&]() { return queue.tasks().empty(); }) && installer.installCalls == before + 1 && asked == 2);
	}
	{ // Paused: it does not begin, and is asked about again once the queue goes on.
		asked = 0;
		answer = HeldByOther();
		standsFrom = 1;
		InstallQueue queue(deps, settings, fastTuning());
		const int before = installer.installCalls;
		const std::string id = queue.enqueueOne(game.path, TransferMode::DirectInstall);
		set([&]() { queue.pause(); });
		queue.start();
		CHECK(waitFor([&]() { return asked == 1 && queue.task(id, &task) && task.attempts == 0; }));
		std::this_thread::sleep_for(std::chrono::milliseconds(700));
		CHECK(installer.installCalls == before && queue.task(id, &task) && task.state == TaskState::Pending);
		queue.resume();
		CHECK(ends(queue, id, TaskState::Completed) && asked == 2 && task.attempts == 1);
	}
	{ // A folder too, of which nothing went yet: the other device began on it meanwhile.
		asked = 0;
		console.makeFolder("/data/homebrew");
		InstallQueue *asking = nullptr;
		InstallQueue::Dependencies folders = deps;
		folders.mayBegin = [&](const QueueTask &) {
			if(++asked > 1)
				return HeldByOther { 60000, "the TV", false };
			asking->pause();
			return HeldByOther();
		};
		InstallQueue queue(folders, settings, fastTuning());
		asking = &queue;
		const std::string id = queue.enqueue({ game.path, update.path }, TransferMode::FtpUpload, nullptr, nullptr, [](QueueTask &file) {
			file.finalFolder = "/data/homebrew/Game";
			file.stagedFolder = file.remoteDirectory = "/data/orbislink/staging/" + installationId() + "/b/Game";
		}).at(0);
		queue.start();
		CHECK(waitFor([&]() { return asked == 1 && queue.task(id, &task) && task.attempts == 0; }));
		queue.resume();
		CHECK(waitFor([&]() { return queue.task(id, &task) && task.heldByOther; }) && asked == 2 && queue.history().empty());
	}
	{ // Cancelled, and the other device had put the game there: its update stays, as when cancelled before.
		asked = 0;
		answer = putThere;
		standsFrom = 3;
		InstallQueue queue(deps, settings, fastTuning());
		const std::vector<std::string> ids = queue.enqueue({ game.path, update.path }, TransferMode::DirectInstall);
		set([&]() { CHECK(queue.cancel(ids.at(0))); });
		queue.start();
		CHECK(ends(queue, ids.at(0), TaskState::Cancelled));
		CHECK(queue.task(ids.at(1), &task) && task.state == TaskState::Pending);
		InstallQueue later(deps, settings, fastTuning()); // and once the app is opened again
		CHECK(later.fromJson(queue.toJson()) && later.task(ids.at(1), &task) && task.state == TaskState::Pending);
		// Tried again: nothing of before is said of it, and it is asked about at once.
		const int before = asked;
		std::atomic<bool> said { true }, looked { false };
		set([&]() {
			QueueTask again;
			said = queue.task(ids.at(0), &again) && (again.heldByOther || !again.message.empty());
			looked = true;
		});
		CHECK(queue.retry(ids.at(0)));
		CHECK(waitFor([&]() { return looked.load(); }) && asked > before && !said);
	}
	// What another device is done with stays until the person says so, also once the app is opened again.
	for(const bool there : { true, false })
	{
		answer = HeldByOther { 60000, "the TV", there, true };
		InstallQueue queue(deps, settings, fastTuning());
		const std::vector<std::string> ids = queue.enqueue({ game.path, update.path }, TransferMode::DirectInstall);
		if(there)
			CHECK(queue.cancel(ids.at(1)));
		queue.start();
		CHECK(waitFor([&]() { return queue.task(ids.at(0), &task) && task.heldByOther; }));
		queue.stop();
		answer = HeldByOther();
		InstallQueue later(deps, settings, fastTuning());
		CHECK(later.fromJson(queue.toJson()));
		later.start();
		CHECK(!waitFor([&]() { return later.task(ids.at(0), &task) && task.state != TaskState::Pending; }, 1500));
		CHECK(task.heldByOther && task.putThereByOther == there && task.message == "the TV");
		if(!there)
			CHECK(later.task(ids.at(1), &task) && task.state == TaskState::Pending && task.heldByOther); // nor its update without it
		CHECK(later.goOverOther(ids.at(0)));
		CHECK(waitFor([&]() { return later.tasks().empty(); }));
	}
	{ // Read back from disk: the game pressed takes its update along, as before.
		answer = HeldByOther { 60000, "the TV", false };
		std::string saved;
		{
			InstallQueue queue(deps, settings, fastTuning());
			const std::vector<std::string> ids = queue.enqueue({ game.path, update.path }, TransferMode::DirectInstall);
			queue.start();
			CHECK(waitFor([&]() { return queue.task(ids.at(1), &task) && task.heldByOther; }));
			queue.stop();
			saved = queue.toJson();
		}
		InstallQueue queue(deps, settings, fastTuning());
		CHECK(queue.fromJson(saved));
		const std::vector<QueueTask> both = queue.tasks();
		CHECK_EQ(both.size(), static_cast<size_t>(2));
		queue.start();
		CHECK(waitFor([&]() { return queue.task(both.at(0).id, &task) && task.heldByOther && queue.task(both.at(1).id, &task) && task.heldByOther; }));
		CHECK(queue.goOverOther(both.at(0).id));
		CHECK(ends(queue, both.at(1).id, TaskState::Completed));
	}
	server.stop();
}

// An update goes after its game, also when the other device ends between one question and the next; and by itself once that one
// put the game there.
ORBISLINK_TEST(an_update_waits_for_its_game_that_another_device_holds)
{
	PkgFile game("held-game.pkg", gameOptions("CUSA00010", "Held"));
	PkgFile update("held-update.pkg", patchOptions("CUSA00010", "Held"));
	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = "127.0.0.1";
	config.port = 0;
	config.autoSelectPort = false;
	CHECK(server.start(config, nullptr));
	FakeInstaller installer;
	installer.totalBytes.store(fileSize(game.path));
	Settings settings;
	settings.checkAlreadyInstalled = false;
	for(const bool putThere : { false, true })
	{
		std::atomic<int> asked { 0 };
		InstallQueue::Dependencies deps;
		deps.httpServer = &server;
		deps.installer = &installer;
		deps.mayBegin = [&](const QueueTask &task) {
			return task.category == PkgCategory::Game && (putThere || ++asked == 1) ? HeldByOther { putThere ? 60000 : 1500, "the TV", putThere } : HeldByOther();
		};
		InstallQueue queue(deps, settings, fastTuning());
		const std::vector<std::string> ids = queue.enqueue({ game.path, update.path }, TransferMode::DirectInstall);
		std::atomic<int> toldAll { 0 }, looked { 0 };
		installer.whenAsked = [&]() { // while the update goes in, the game says the same
			QueueTask held;
			++looked;
			toldAll += queue.task(ids.at(0), &held) && held.putThereByOther && held.message == "the TV";
		};
		queue.start();
		QueueTask task;
		if(putThere)
		{
			CHECK(waitFor([&]() { return queue.task(ids.at(1), &task) && task.state == TaskState::Completed; }));
			CHECK(looked > 0 && toldAll == looked);
			CHECK(queue.task(ids.at(0), &task) && task.heldByOther && task.putThereByOther);
			continue;
		}
		CHECK(waitFor([&]() { return queue.task(ids.at(1), &task) && task.heldByOther; }));
		CHECK_EQ(task.message, std::string("the TV"));
		CHECK(waitFor([&]() { return queue.tasks().empty(); }));
		CHECK_EQ(queue.history().at(1).id, ids.at(0)); // the newest first
		CHECK(queue.history().at(0).state == TaskState::Completed && !queue.history().at(0).heldByOther && queue.history().at(0).message != "the TV");
	}
	installer.whenAsked = nullptr;
	// Given up on, the game that is there by now does not take its update along.
	std::atomic<bool> goOn { false };
	InstallQueue::Dependencies deps;
	deps.httpServer = &server;
	deps.installer = &installer;
	deps.mayBegin = [&](const QueueTask &task) {
		return task.category == PkgCategory::Game ? HeldByOther { 60000, "the TV", true } : goOn ? HeldByOther() : HeldByOther { 200, "the TV", false };
	};
	InstallQueue queue(deps, settings, fastTuning());
	const std::vector<std::string> ids = queue.enqueue({ game.path, update.path }, TransferMode::DirectInstall);
	queue.start();
	QueueTask task;
	CHECK(waitFor([&]() { return queue.task(ids.at(1), &task) && task.heldByOther; }));
	CHECK(queue.cancel(ids.at(0)));
	goOn = true;
	CHECK(waitFor([&]() { return queue.task(ids.at(1), &task) && task.state == TaskState::Completed; }));
	queue.stop();
	server.stop();
}

// A folder is asked about once for all its files, and again when it is sent again.
ORBISLINK_TEST(a_folder_sent_again_is_asked_about_again)
{
	test::FakeFtpServer console;
	CHECK(console.start());
	console.makeFolder("/data/homebrew");
	FtpClient::Config config;
	config.host = "127.0.0.1";
	config.port = console.port();
	FtpClient ftp(config);
	const std::string one = writeTempFile("one.bin", { 1, 2, 3 }), two = writeTempFile("two.bin", { 4, 5 });
	std::atomic<int> asked { 0 };
	InstallQueue::Dependencies deps;
	deps.ftp = &ftp;
	deps.mayBegin = [&](const QueueTask &) {
		++asked;
		return HeldByOther();
	};
	InstallQueue queue(deps, Settings(), fastTuning());
	for(const std::string job : { "a", "b" })
		queue.enqueue({ one, two }, TransferMode::FtpUpload, nullptr, nullptr, [&](QueueTask &task) {
			task.finalFolder = "/data/homebrew/Game";
			task.stagedFolder = task.remoteDirectory = "/data/orbislink/staging/" + installationId() + "/" + job + "/Game";
			task.folderFiles = 2;
			task.folderBytes = 5;
		});
	queue.start();
	CHECK(waitFor([&]() { return queue.tasks().empty(); }));
	CHECK_EQ(asked.load(), 2);
	CHECK(console.hasFile("/data/homebrew/Game/" + baseName(one).substr(1))); // hidden here, not there
	removeTempFile(one);
	removeTempFile(two);
}

// Dependencies::turns: three consoles, two at a time; a queue that stops gives its turn back.
ORBISLINK_TEST(two_consoles_are_sent_to_at_a_time_and_the_third_says_why_it_waits)
{
	PkgFile game("turns.pkg", gameOptions("CUSA00010", "Turns"));
	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = "127.0.0.1";
	config.port = 0;
	config.autoSelectPort = false;
	CHECK(server.start(config, nullptr));

	const auto turns = std::make_shared<SendTurns>(2);
	std::atomic<bool> goOn { false };
	FakeInstaller installers[3];
	std::vector<std::unique_ptr<InstallQueue>> queues;
	std::vector<std::string> ids;
	Settings settings;
	settings.checkAlreadyInstalled = false;
	const auto stateOf = [&](size_t i) {
		QueueTask task;
		return queues[i]->task(ids[i], &task) ? task : QueueTask();
	};
	for(size_t i = 0; i < 3; ++i)
	{
		installers[i].totalBytes.store(fileSize(game.path));
		InstallQueue::Dependencies deps;
		deps.httpServer = &server;
		deps.installer = &installers[i];
		deps.turns = turns;
		deps.mayBegin = [&goOn, i](const QueueTask &) {
			while(!goOn && i < 2)
				std::this_thread::sleep_for(std::chrono::milliseconds(5));
			return HeldByOther();
		};
		queues.push_back(std::make_unique<InstallQueue>(deps, settings, fastTuning()));
		ids.push_back(queues[i]->enqueueOne(game.path, TransferMode::DirectInstall));
		queues[i]->start();
		if(i < 2)
			CHECK(waitFor([&]() { return queues[i]->working(); }));
	}
	CHECK(waitFor([&]() { return startsWith(stateOf(2).message, "It waits its turn"); }));
	CHECK(stateOf(2).state == TaskState::Pending && stateOf(2).attempts == 0);
	CHECK_EQ(installers[2].installCalls.load(), 0);
	goOn = true;
	for(size_t i = 0; i < 3; ++i)
		CHECK(waitFor([&]() { return stateOf(i).state == TaskState::Completed; }));
	CHECK(stateOf(2).attempts == 1 && !startsWith(stateOf(2).message, "It waits its turn"));
	queues.clear();
	CHECK(turns->take(&installers[0]) && turns->take(&installers[1]) && !turns->take(&installers[2]));
	server.stop();
}

// A folder's files each take a turn: the next goes the moment there is room, not at the next look.
ORBISLINK_TEST(a_turn_given_back_is_taken_at_once)
{
	const auto turns = std::make_shared<SendTurns>(2);
	const std::string file = writeTempFile("small.bin", { 1, 2, 3 });
	test::FakeFtpServer consoles[3];
	std::vector<std::unique_ptr<FtpClient>> clients;
	std::vector<std::unique_ptr<InstallQueue>> queues;
	for(test::FakeFtpServer &console : consoles)
	{
		CHECK(console.start());
		FtpClient::Config config;
		config.host = "127.0.0.1";
		config.port = console.port();
		clients.push_back(std::make_unique<FtpClient>(config));
		InstallQueue::Dependencies deps;
		deps.ftp = clients.back().get();
		deps.turns = turns;
		queues.push_back(std::make_unique<InstallQueue>(deps, Settings(), fastTuning()));
		for(int i = 0; i < 30; ++i)
			queues.back()->enqueueOne(file, TransferMode::FtpUpload);
	}
	const int64_t from = monotonicMillis();
	for(const auto &queue : queues)
		queue->start();
	CHECK(waitFor([&]() { return std::all_of(queues.begin(), queues.end(), [](const auto &queue) { return queue->tasks().empty(); }); }, 20000));
	CHECK(monotonicMillis() - from < 7000); // it was half a second for each file
	queues.clear();
	removeTempFile(file);
}

// A console that has all of a package installs it by itself: another is sent to meanwhile.
ORBISLINK_TEST(a_console_that_has_it_all_gives_its_turn)
{
	PkgFile game("turns-all.pkg", gameOptions("CUSA00010", "Turns"));
	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = "127.0.0.1";
	config.port = 0;
	config.autoSelectPort = false;
	CHECK(server.start(config, nullptr));
	Settings settings;
	settings.checkAlreadyInstalled = false;
	const auto turns = std::make_shared<SendTurns>(1);
	FakeInstaller installers[2];
	std::vector<std::unique_ptr<InstallQueue>> queues;
	for(FakeInstaller &installer : installers)
	{
		installer.totalBytes.store(fileSize(game.path));
		installer.stepBytes.store(1);
		InstallQueue::Dependencies deps;
		deps.httpServer = &server;
		deps.installer = &installer;
		deps.turns = turns;
		queues.push_back(std::make_unique<InstallQueue>(deps, settings, fastTuning()));
		queues.back()->enqueueOne(game.path, TransferMode::DirectInstall);
		queues.back()->start();
		if(&installer == installers)
			CHECK(waitFor([&]() { return installer.installCalls > 0; }));
	}
	CHECK(!waitFor([&]() { return installers[1].installCalls > 0; }, 1200));
	CHECK_EQ(HttpClient(4000).get(installers[0].lastUrls.at(0)).status, 200);
	CHECK(waitFor([&]() { return installers[1].installCalls > 0; }));
	CHECK_EQ(queues[0]->tasks().size(), size_t(1)); // still at it
	queues.clear();
	server.stop();
}

ORBISLINK_TEST(turns_are_given_in_the_order_they_were_asked_for)
{
	PkgFile game("turns-order.pkg", gameOptions("CUSA00010", "Turns"));
	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = "127.0.0.1";
	config.port = 0;
	config.autoSelectPort = false;
	CHECK(server.start(config, nullptr));
	Settings settings;
	settings.checkAlreadyInstalled = false;
	// The installs of the first two are under way, or wait in their own console for what it is at already: nothing is sent to those.
	for(const bool waiting : { false, true })
	{
		const auto turns = std::make_shared<SendTurns>(2);
		FakeInstaller installers[3];
		std::vector<std::unique_ptr<InstallQueue>> queues;
		for(size_t i = 0; i < 3; ++i)
		{
			installers[i].totalBytes.store(fileSize(game.path));
			installers[i].waiting = waiting && i < 2;
			InstallQueue::Dependencies deps;
			deps.httpServer = &server;
			deps.installer = &installers[i];
			deps.turns = turns;
			queues.push_back(std::make_unique<InstallQueue>(deps, settings, fastTuning()));
			for(int job = 0; job < (i < 2 ? 8 : 1); ++job)
				queues[i]->enqueueOne(game.path, TransferMode::DirectInstall);
			queues[i]->start();
			if(i < 2)
				CHECK(waitFor([&]() { return installers[i].installCalls > 0; }));
		}
		CHECK(waitFor([&]() { return queues[2]->tasks().empty(); }));
		CHECK(queues[0]->tasks().size() > 2 && queues[1]->tasks().size() > 2);
	}
	server.stop();
}

// "Waiting" is also what a console says just before it begins: its turn is given to another only when that lasts.
ORBISLINK_TEST(a_console_about_to_begin_keeps_its_turn)
{
	PkgFile game("about.pkg", gameOptions("CUSA00010", "About"));
	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = "127.0.0.1";
	config.port = 0;
	config.autoSelectPort = false;
	CHECK(server.start(config, nullptr));
	Settings settings;
	settings.checkAlreadyInstalled = false;
	InstallQueue::Tuning tuning = fastTuning();
	tuning.stallTimeoutMs = 4000;
	const auto turns = std::make_shared<SendTurns>(2);
	FakeInstaller installers[3];
	std::vector<std::unique_ptr<InstallQueue>> queues;
	for(size_t i = 0; i < 3; ++i)
	{
		installers[i].totalBytes.store(fileSize(game.path));
		installers[i].stepBytes.store(1);
		installers[i].waiting = true;
		InstallQueue::Dependencies deps;
		deps.httpServer = &server;
		deps.installer = &installers[i];
		deps.turns = turns;
		queues.push_back(std::make_unique<InstallQueue>(deps, settings, tuning));
		queues[i]->enqueueOne(game.path, TransferMode::DirectInstall);
		queues[i]->start();
		if(i < 2)
			CHECK(waitFor([&]() { return installers[i].installCalls > 0; }));
	}
	std::this_thread::sleep_for(std::chrono::milliseconds(200));
	for(FakeInstaller &installer : installers)
		installer.waiting = false;
	CHECK(!waitFor([&]() { return installers[2].installCalls > 0; }, 2500));
	for(FakeInstaller &installer : installers)
		installer.stepBytes.store(fileSize(game.path));
	CHECK(waitFor([&]() { return queues[2]->tasks().empty(); }));
	queues.clear();
	server.stop();
}

ORBISLINK_TEST(a_cancel_while_the_others_are_asked_about_is_kept)
{
	PkgFile game("other-device-c.pkg", gameOptions("CUSA00010", "Asked"));
	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = "127.0.0.1";
	config.port = 0;
	config.autoSelectPort = false;
	CHECK(server.start(config, nullptr));
	FakeInstaller installer;
	for(const int answer : { 0, 300 })
	{
		std::atomic<bool> asking { false }, goOn { false };
		InstallQueue::Dependencies deps;
		deps.httpServer = &server;
		deps.installer = &installer;
		deps.mayBegin = [&](const QueueTask &) {
			for(asking = true; !goOn; std::this_thread::sleep_for(std::chrono::milliseconds(5))) {}
			return HeldByOther { answer, "", false };
		};
		Settings settings;
		settings.checkAlreadyInstalled = false;
		InstallQueue queue(deps, settings, fastTuning());
		const std::string id = queue.enqueueOne(game.path, TransferMode::DirectInstall);
		queue.start();
		CHECK(waitFor([&]() { return asking.load(); }));
		CHECK(queue.cancel(id));
		goOn = true;
		QueueTask task;
		CHECK(waitFor([&]() { return queue.task(id, &task) && task.state == TaskState::Cancelled; }));
		CHECK_EQ(installer.installCalls.load(), 0);
	}
	server.stop();
}

// What the other devices are told: a folder sent file by file is one job, and how far it is that of all its files.
ORBISLINK_TEST(a_queue_is_told_to_the_others_as_what_a_person_sees)
{
	QueueTask pkg;
	pkg.id = "0123456789abcdef";
	pkg.title = "Jogo de Exemplo";
	pkg.titleId = "CUSA00000";
	pkg.totalBytes = 200;
	pkg.doneBytes = 50;
	pkg.state = TaskState::Installing;
	std::vector<QueueTask> tasks { pkg }, history;
	for(int i = 0; i < 40; ++i)
	{
		QueueTask file;
		file.id = "aaaaaaaaaaaaaa" + std::to_string(10 + i);
		file.mode = TransferMode::FtpUpload;
		file.stagedFolder = "/data/orbislink/staging/x/PPSA00000-app";
		file.finalFolder = "/data/homebrew/PPSA00000-app";
		file.folderFiles = 40;
		file.folderBytes = 4000;
		file.totalBytes = 100;
		file.state = i < 10 ? TaskState::Completed : i == 10 ? TaskState::Sending : TaskState::Pending;
		file.doneBytes = i < 10 ? 100 : i == 10 ? 50 : 0;
		(i < 10 ? history : tasks).push_back(file);
	}
	const library::Activity activity = activityOfQueue(tasks, history, false);
	CHECK_EQ(activity.jobs.size(), size_t(2));
	CHECK(activity.history.empty());
	CHECK_EQ(activity.jobs[0].state, std::string("installing"));
	CHECK_EQ(activity.jobs[0].percent, 25);
	CHECK_EQ(activity.jobs[1].state, std::string("sending"));
	CHECK_EQ(activity.jobs[1].title, std::string("PPSA00000-app"));
	CHECK_EQ(activity.jobs[1].percent, 26); // 1050 of 4000
	CHECK_EQ(activity.more, int64_t(0));

	library::Activity read;
	library::Activity written = activity;
	written.by = "11111111";
	written.run = "22222222";
	CHECK(library::readActivity(library::writeActivity(written), "11111111", &read) == library::ActivityRead::Good);
	CHECK_EQ(read.jobs.size(), size_t(2));
	CHECK_EQ(read.more, int64_t(0));
	// Paused, what waits says so; what is on its way ends first.
	CHECK_EQ(activityOfQueue({ tasks.back() }, {}, true).jobs[0].state, std::string("paused"));
	// Over: done only when every file of it is.
	history.back().state = TaskState::Error;
	CHECK_EQ(activityOfQueue({}, history, false).history.size(), size_t(1));
	CHECK_EQ(activityOfQueue({}, history, false).history[0].state, std::string("failed"));

	// "done" is what another device takes for installed: only what was seen to be.
	QueueTask over = pkg;
	over.state = TaskState::Completed;
	over.message = "Sent: the console finishes installing it (see its notifications).";
	CHECK_EQ(activityJobOf(over, false).state, std::string("unconfirmed"));
	over.message = "Installation complete.";
	CHECK_EQ(activityJobOf(over, false).state, std::string("done"));
	over.mode = TransferMode::FtpUpload;
	over.message = "Sent to the console: /data/pkg/a.pkg";
	over.remotePath = "/data/pkg/a.pkg";
	CHECK_EQ(activityJobOf(over, false).state, std::string("done"));
	over.installAfter = true; // that is a job of its own
	CHECK_EQ(activityJobOf(over, false).state, std::string("unconfirmed"));
	CHECK_EQ(activityJobOf(over, false).paths.size(), size_t(1));
	// The setting to install what is copied says so for it too; not of one that is only to be copied, nor of what is no package.
	over.installAfter = false;
	over.localPath = "/home/a.pkg";
	CHECK_EQ(activityJobOf(over, false, true).op, std::string("install_pkg"));
	over.copyOnly = true;
	CHECK_EQ(activityJobOf(over, false, true).op, std::string("copy_to_console"));
	over.copyOnly = false;
	over.localPath = "/home/a.zip";
	CHECK_EQ(activityJobOf(over, false, true).op, std::string("copy_to_console"));
	// Where a loose file goes is not told.
	over.titleId.clear();
	CHECK(activityJobOf(over, false).paths.empty() && !activityJobOf(over, false).title.empty());
	QueueTask folder = history.back();
	folder.stagedFolder = "/data/orbislink/staging/" + installationId() + "/0123456789abcdef/PPSA00000-app";
	CHECK_EQ(activityJobOf(folder, false).paths.size(), size_t(2));
}

// One that stops asking gives its place to the next at once, and a queue that waits for its turn stops at once.
ORBISLINK_TEST(a_place_in_the_line_is_left_by_who_stops_asking)
{
	SendTurns line(1);
	int first, second, third;
	CHECK(line.take(&first) && !line.take(&second) && !line.take(&third));
	line.give();
	CHECK(!line.take(&third)); // the second is before it
	line.leave(&second);
	CHECK(line.take(&third));

	PkgFile game("turns-left.pkg", gameOptions("CUSA00010", "Left"));
	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = "127.0.0.1";
	config.port = 0;
	config.autoSelectPort = false;
	CHECK(server.start(config, nullptr));
	const auto turns = std::make_shared<SendTurns>(1);
	CHECK(turns->take(&first));
	FakeInstaller installer;
	InstallQueue::Dependencies deps;
	deps.httpServer = &server;
	deps.installer = &installer;
	deps.turns = turns;
	int64_t longest = 0;
	for(const bool pauses : { true, false, false, false })
	{
		InstallQueue queue(deps, Settings(), fastTuning());
		queue.enqueueOne(game.path, TransferMode::DirectInstall);
		queue.start();
		CHECK(waitFor([&]() { return startsWith(queue.tasks().at(0).message, "It waits its turn"); }));
		if(pauses)
		{
			queue.pause();
			turns->give();
			CHECK(waitFor([&]() { return turns->take(&third); }, 1500)); // 5 s before
			continue;
		}
		const int64_t from = monotonicMillis();
		queue.stop();
		longest = std::max(longest, monotonicMillis() - from);
	}
	CHECK(longest < 250);
	server.stop();
}

// Dependencies::mayChange: while another console answers at the address, its jobs wait, and one under way goes back to waiting.
ORBISLINK_TEST(jobs_wait_while_another_console_answers)
{
	PkgFile game("own-console.pkg", gameOptions("CUSA00010", "Own Console"));
	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = "127.0.0.1";
	config.port = 0;
	config.autoSelectPort = false;
	CHECK(server.start(config, nullptr));

	FakeInstaller installer;
	installer.totalBytes.store(fileSize(game.path));
	installer.stepBytes.store(0);
	std::atomic<bool> another { true };
	InstallQueue::Dependencies deps;
	deps.httpServer = &server;
	deps.installer = &installer;
	deps.mayChange = [&another](std::string *why) {
		if(another && why)
			*why = "another one";
		return !another;
	};
	Settings settings;
	settings.checkAlreadyInstalled = false;
	InstallQueue queue(deps, settings, fastTuning());
	std::atomic<int> told { 0 };
	queue.setListener([&](const QueueTask &task) { told += task.message == "another one"; });
	const std::string id = queue.enqueueOne(game.path, TransferMode::DirectInstall);
	queue.start();

	QueueTask task;
	const auto waits = [&]() { return queue.task(id, &task) && task.state == TaskState::Pending && task.message == "another one"; };
	CHECK(waitFor(waits));
	std::this_thread::sleep_for(std::chrono::milliseconds(1200)); // asked again, and told once
	CHECK(waits());
	CHECK_EQ(told.load(), 1);
	CHECK_EQ(installer.installCalls.load(), 0);

	// Its own again: it goes, and does not say any more why it waited. Then another one, half way through.
	another = false;
	CHECK(waitFor([&]() { return installer.installCalls.load() == 1 && queue.task(id, &task) && task.state == TaskState::Installing; }));
	CHECK(task.message.empty());
	another = true;
	CHECK(waitFor(waits)); // the console it had said nothing more to: failed for any other reason
	CHECK_EQ(installer.stopCalls.load(), 0); // the number is not that one's
	CHECK(queue.history().empty() && !queue.paused());

	another = false;
	installer.stepBytes.store(4096);
	CHECK(waitFor([&]() { return queue.task(id, &task) && task.state == TaskState::Completed; }));
	CHECK_EQ(installer.installCalls.load(), 2);
	queue.stop();
	server.stop();

	// An upload too: once it goes, its card no longer says why it waited. One that fails on its own console has failed.
	another = true;
	std::atomic<int> late { 0 };
	InstallQueue uploads(deps, settings, fastTuning());
	uploads.setListener([&](const QueueTask &sent) { late += sent.state != TaskState::Pending && sent.message == "another one"; });
	const std::string upload = uploads.enqueueOne(game.path, TransferMode::FtpUpload);
	uploads.start();
	CHECK(waitFor([&]() { return uploads.task(upload, &task) && task.message == "another one"; }));
	another = false;
	CHECK(waitFor([&]() { return uploads.task(upload, &task) && task.state == TaskState::Error; })); // there is no FTP here
	uploads.stop();
	CHECK_EQ(late.load(), 0);
}

// Asking which console it is takes a second when nobody answers. What the person does in the meantime counts.
ORBISLINK_TEST(paused_stopped_or_cancelled_while_the_console_is_asked)
{
	PkgFile game("asked-console.pkg", gameOptions("CUSA00011", "Asked Console"));
	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = "127.0.0.1";
	config.port = 0;
	config.autoSelectPort = false;
	CHECK(server.start(config, nullptr));

	FakeInstaller installer;
	installer.totalBytes.store(fileSize(game.path));
	installer.stepBytes.store(0);
	std::atomic<bool> slow { true }, another { false };
	std::atomic<int> asking { 0 };
	InstallQueue::Dependencies deps;
	deps.httpServer = &server;
	deps.installer = &installer;
	deps.mayChange = [&](std::string *why) {
		++asking;
		if(slow)
			std::this_thread::sleep_for(std::chrono::milliseconds(400));
		if(another && why)
			*why = "another one";
		return !another;
	};
	Settings settings;
	settings.checkAlreadyInstalled = false;
	QueueTask task;
	for(const bool pauses : { true, false })
	{
		asking = 0;
		InstallQueue queue(deps, settings, fastTuning());
		const std::string id = queue.enqueueOne(game.path, TransferMode::DirectInstall);
		queue.start();
		CHECK(waitFor([&]() { return asking.load() > 0; }));
		if(pauses)
			queue.pause("");
		else
			queue.stop();
		std::this_thread::sleep_for(std::chrono::milliseconds(700));
		CHECK_EQ(installer.installCalls.load(), 0);
		CHECK(queue.task(id, &task) && task.state == TaskState::Pending);
		queue.stop();
	}

	// It fails as another console answers there, and is cancelled before that is known: it does not come back.
	slow = false;
	InstallQueue queue(deps, settings, fastTuning());
	const std::string id = queue.enqueueOne(game.path, TransferMode::DirectInstall);
	queue.start();
	CHECK(waitFor([&]() { return queue.task(id, &task) && task.state == TaskState::Installing; }));
	asking = 0;
	slow = another = true;
	CHECK(waitFor([&]() { return asking.load() > 0; }));
	CHECK(queue.cancel(id));
	CHECK(waitFor([&]() { return queue.task(id, &task) && task.isTerminal(); }));
	CHECK(task.state == TaskState::Cancelled);
	slow = another = false;
	std::this_thread::sleep_for(std::chrono::milliseconds(700));
	CHECK_EQ(installer.installCalls.load(), 1);
	// It was that one that was cancelled, and no other: asked for again, it goes.
	CHECK(queue.retry(id));
	CHECK(waitFor([&]() { return installer.installCalls.load() == 2; }));

	// The console's installer goes away, and the person pauses: its coming back does not take that back.
	installer.available = false;
	CHECK(waitFor([&]() { return queue.waitingForService(); }));
	queue.pause("");
	CHECK(queue.paused() && !queue.waitingForService());
	queue.stop();
	server.stop();
}

ORBISLINK_TEST(detects_that_the_console_cannot_reach_the_pc)
{
	PkgFile game("stalled-game.pkg", gameOptions("CUSA00011", "Stalled Game"));

	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = "127.0.0.1";
	config.port = 0;
	config.autoSelectPort = false;
	CHECK(server.start(config, nullptr));

	FakeInstaller installer;
	installer.totalBytes.store(fileSize(game.path));
	installer.stepBytes.store(0); // the console never downloads anything

	InstallQueue::Dependencies deps;
	deps.httpServer = &server;
	deps.installer = &installer;
	Settings settings;
	settings.checkAlreadyInstalled = false;

	InstallQueue queue(deps, settings, fastTuning());
	const std::string id = queue.enqueueOne(game.path, TransferMode::DirectInstall);
	queue.start();

	CHECK(waitFor([&]() {
		QueueTask task;
		return queue.task(id, &task) && task.state == TaskState::Error;
	}));
	queue.stop();

	QueueTask task;
	CHECK(queue.task(id, &task));
	CHECK(task.message.find("could not download from the PC") != std::string::npos);
	CHECK(installer.stopCalls.load() > 0);
	server.stop();
}

ORBISLINK_TEST(pauses_the_queue_when_the_installer_goes_down)
{
	PkgFile game("outage-game.pkg", gameOptions("CUSA00012", "Outage Game"));

	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = "127.0.0.1";
	config.port = 0;
	config.autoSelectPort = false;
	CHECK(server.start(config, nullptr));

	FakeInstaller installer;
	installer.available.store(false); // console went to sleep
	installer.totalBytes.store(fileSize(game.path));

	InstallQueue::Dependencies deps;
	deps.httpServer = &server;
	deps.installer = &installer;
	Settings settings;
	settings.checkAlreadyInstalled = false;

	InstallQueue queue(deps, settings, fastTuning());
	const std::string id = queue.enqueueOne(game.path, TransferMode::DirectInstall);
	queue.start();

	CHECK(waitFor([&]() { return queue.paused(); }));
	QueueTask task;
	CHECK(queue.task(id, &task));
	// The task goes back to "Pending" and the queue is paused (§6.3).
	CHECK(task.state == TaskState::Pending);
	CHECK(!queue.pauseReason().empty());

	// On a PS5 it names no jailbreak's way: the pages say the one that applies.
	installer.ps5.store(true);
	queue.resume();
	CHECK(waitFor([&]() { return queue.paused() && queue.pauseReason().find("Waiting for an installer") == 0; }));
	CHECK(queue.pauseReason().find("etaHEN") == std::string::npos);
	installer.ps5.store(false);

	// When the service comes back, the queue resumes and the task finishes.
	installer.available.store(true);
	queue.resume();
	CHECK(waitFor([&]() {
		QueueTask current;
		return queue.task(id, &current) && current.state == TaskState::Completed;
	}));
	queue.stop();
	server.stop();
}

namespace {

// A queue whose installs always find a task on the console first.
struct DuplicatedRig
{
	LocalHttpServer server;
	FakeInstaller installer;
	InstallQueue::Dependencies deps;
	Settings settings;
	std::unique_ptr<InstallQueue> queue;

	explicit DuplicatedRig(int64_t bytes)
	{
		LocalHttpServer::Config config;
		config.bindAddress = "127.0.0.1";
		config.port = 0;
		config.autoSelectPort = false;
		CHECK(server.start(config, nullptr));
		installer.totalBytes.store(bytes);
		deps.httpServer = &server;
		deps.installer = &installer;
		settings.checkAlreadyInstalled = false;
		settings.consoleAddress = "192.0.2.10";
		open({});
	}
	~DuplicatedRig()
	{
		queue->stop();
		server.stop();
	}
	// The app closed and opened again, with what was saved.
	void open(const std::string &saved)
	{
		queue = std::make_unique<InstallQueue>(deps, settings, fastTuning());
		CHECK(saved.empty() || queue->fromJson(saved));
		queue->start();
	}
	void reopen()
	{
		const std::string saved = queue->toJson();
		queue->stop();
		open(saved);
	}
	QueueTask ended(const std::string &id)
	{
		QueueTask task;
		CHECK(waitFor([&]() { return queue->task(id, &task) && task.isTerminal(); }));
		return task;
	}
};

} // namespace

ORBISLINK_TEST(clears_the_consoles_task_that_this_app_left)
{
	PkgFile game("duplicated-game.pkg", gameOptions("CUSA00014", "Left Behind"));
	for(const bool reopened : { false, true })
	{
		DuplicatedRig rig(fileSize(game.path));
		rig.installer.task.store(7);
		CHECK(rig.ended(rig.queue->enqueueOne(game.path, TransferMode::DirectInstall)).state == TaskState::Completed);
		const int before = rig.installer.unregisterCalls.load();
		if(reopened)
			rig.reopen();
		rig.installer.duplicatedTimes.store(1);
		rig.installer.staleTask.store(7);
		rig.installer.task.store(8);
		CHECK(rig.ended(rig.queue->enqueueOne(game.path, TransferMode::DirectInstall)).state == TaskState::Completed);
		CHECK_EQ(rig.installer.foundFor, std::string("UP0001-CUSA00014_00-ORBISLINKTEST001"));
		CHECK_EQ(rig.installer.unregisterCalls.load(), before + 1);
		CHECK_EQ(rig.installer.installCalls.load(), 2);
	}
}

ORBISLINK_TEST(a_task_this_app_did_not_start_goes_only_when_the_person_says_so)
{
	PkgFile game("duplicated1-game.pkg", gameOptions("CUSA00016", "Someone Elses"));
	DuplicatedRig rig(fileSize(game.path));
	rig.installer.duplicatedTimes.store(1000);
	rig.installer.staleTask.store(7);
	const std::string id = rig.queue->enqueueOne(game.path, TransferMode::DirectInstall);
	QueueTask task = rig.ended(id);
	CHECK(task.state == TaskState::Error);
	CHECK_EQ(task.foreignTaskId, 7);
	CHECK(task.message.find("this app did not start") != std::string::npos);
	// Trying again is not a yes.
	CHECK(rig.queue->retry(id));
	CHECK_EQ(rig.ended(id).foreignTaskId, 7);
	// Nor is a yes about one task a yes about the one that is there now.
	rig.installer.staleTask.store(9);
	CHECK(rig.queue->retry(id, true));
	CHECK_EQ(rig.ended(id).foreignTaskId, 9);
	CHECK_EQ(rig.installer.stopCalls.load(), 0);
	CHECK_EQ(rig.installer.unregisterCalls.load(), 0);

	rig.installer.duplicatedTimes.store(1);
	CHECK(rig.queue->retry(id, true));
	CHECK(rig.ended(id).state == TaskState::Completed);
	CHECK_EQ(rig.installer.unregisterCalls.load(), 1);
	CHECK_EQ(rig.installer.installCalls.load(), 1);
}

ORBISLINK_TEST(a_task_number_is_this_apps_own_on_one_console_and_for_one_package_only)
{
	PkgFile game("duplicated4-game.pkg", gameOptions("CUSA00018", "Two Consoles"));
	PkgFile other("duplicated5-game.pkg", gameOptions("CUSA00019", "Another Game"));
	DuplicatedRig rig(fileSize(game.path));
	rig.installer.task.store(7);
	CHECK(rig.ended(rig.queue->enqueueOne(game.path, TransferMode::DirectInstall)).state == TaskState::Completed);
	const int before = rig.installer.unregisterCalls.load();
	rig.installer.duplicatedTimes.store(1000);
	rig.installer.staleTask.store(7);
	CHECK_EQ(rig.ended(rig.queue->enqueueOne(other.path, TransferMode::DirectInstall)).foreignTaskId, 7);
	rig.settings.consoleAddress = "192.0.2.11";
	rig.reopen();
	CHECK_EQ(rig.ended(rig.queue->enqueueOne(game.path, TransferMode::DirectInstall)).foreignTaskId, 7);
	CHECK_EQ(rig.installer.unregisterCalls.load(), before);
}

ORBISLINK_TEST(a_task_number_goes_with_the_console_to_its_new_address)
{
	PkgFile game("duplicated6-game.pkg", gameOptions("CUSA00020", "Moved Console"));
	DuplicatedRig rig(fileSize(game.path));
	rig.settings.consoleAddress = "192.0.2.10";
	rig.settings.consoles = { ConsoleEntry() };
	rig.settings.consoles[0].id = "one";
	rig.settings.consoles[0].address = "192.0.2.10";
	rig.reopen();
	rig.installer.task.store(7);
	CHECK(rig.ended(rig.queue->enqueueOne(game.path, TransferMode::DirectInstall)).state == TaskState::Completed);
	rig.settings.consoleAddress = rig.settings.consoles[0].address = "192.0.2.11";
	rig.reopen();
	rig.installer.duplicatedTimes.store(1);
	rig.installer.staleTask.store(7);
	rig.installer.task.store(8);
	CHECK(rig.ended(rig.queue->enqueueOne(game.path, TransferMode::DirectInstall)).state == TaskState::Completed);
}

ORBISLINK_TEST(says_what_to_do_when_the_left_task_cannot_be_found)
{
	PkgFile game("duplicated2-game.pkg", gameOptions("CUSA00015", "Still There"));

	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = "127.0.0.1";
	config.port = 0;
	config.autoSelectPort = false;
	CHECK(server.start(config, nullptr));

	FakeInstaller installer;
	installer.duplicatedTimes.store(5);

	InstallQueue::Dependencies deps;
	deps.httpServer = &server;
	deps.installer = &installer;
	Settings settings;
	settings.checkAlreadyInstalled = false;

	InstallQueue queue(deps, settings, fastTuning());
	const std::string id = queue.enqueueOne(game.path, TransferMode::DirectInstall);
	queue.start();
	CHECK(waitFor([&]() {
		QueueTask task;
		return queue.task(id, &task) && task.isTerminal();
	}));
	queue.stop();

	QueueTask task;
	CHECK(queue.task(id, &task));
	CHECK(task.state == TaskState::Error);
	CHECK_EQ(task.errorCode, kBgftTaskDuplicated);
	CHECK(task.message.find("Downloads list") != std::string::npos);
	CHECK_EQ(installer.unregisterCalls.load(), 0);
	CHECK_EQ(installer.duplicatedTimes.load(), 4);
	server.stop();
}

// A queue saved by a version that let them go on, or cut between the two: the same as if the game had just ended.
ORBISLINK_TEST(a_saved_queue_does_not_send_an_update_without_the_game_that_failed)
{
	PkgFile game("saved-game.pkg", gameOptions("CUSA00021", "Game A")), patch("saved-patch.pkg", patchOptions("CUSA00021", "Game A")),
		dlc("saved-dlc.pkg", dlcOptions("CUSA00021", "Game A")), other("saved-other.pkg", patchOptions("CUSA00022", "Game B"));
	InstallQueue from(InstallQueue::Dependencies(), Settings(), fastTuning());
	const std::vector<std::string> ids = from.enqueue({ game.path, patch.path, dlc.path, other.path }, TransferMode::DirectInstall);
	const Json saved = Json::parse(from.toJson());
	CHECK_EQ(saved["tasks"].items().size(), size_t(4));
	const auto with = [](Json task, const char *id, const char *state, int64_t finished, const char *message = "") {
		task.set("id", Json::fromString(id));
		task.set("state", Json::fromString(state));
		task.set("message", Json::fromString(message));
		task.set("finished_at", Json::fromInt(finished));
		return task;
	};
	const int64_t now = saved["tasks"].items()[0]["created_at"].toInt();
	// What still waits, by the last letter of its name, once the queue is read with these in its history, the newest first.
	const auto waits = [&](const std::vector<Json> &history, bool again = false) {
		Json root = Json::makeObject(), tasks = Json::makeArray(), past = Json::makeArray();
		for(size_t i = again ? 0 : 1; i < 4; ++i)
			tasks.push(saved["tasks"].items()[i]);
		for(const Json &one : history)
			past.push(one);
		root.set("tasks", tasks);
		root.set("history", past);
		InstallQueue queue(InstallQueue::Dependencies(), Settings(), fastTuning());
		CHECK(queue.fromJson(root.dump()));
		std::string said;
		for(const QueueTask &task : queue.tasks())
			said += task.id == ids[0] ? 'g' : task.id == ids[1] ? 'u' : task.id == ids[2] ? 'd' : 'o';
		if(said == "o") // and they go again with it
		{
			CHECK(queue.retry(history.front()["id"].toString()));
			CHECK_EQ(queue.tasks().size(), size_t(4));
		}
		return said;
	};
	const Json &one = saved["tasks"].items()[0];
	const Json failed = with(one, "f", "error", now + 5);
	CHECK_EQ(waits({ failed }), std::string("o"));
	CHECK_EQ(waits({ with(one, "x", "cancelled", now + 5) }), std::string("o"));
	CHECK_EQ(waits({ failed }, true), std::string("gudo")); // sent again
	CHECK_EQ(waits({ with(one, "c", "completed", now + 9), failed }), std::string("udo")); // and went in
	CHECK_EQ(waits({ with(one, "a", "error", now + 5, "This package is already installed on the console, and the console will not install "
		"it over itself (BGFT TASK_DUPLICATED). To reinstall it, delete it on the console first, then install again.") }), std::string("udo"));
	CHECK_EQ(waits({ with(one, "l", "error", now - 5) }), std::string("udo")); // asked for after it, by themselves
}

// The window and two phones at once: whoever asked for the game may be the last to be heard.
ORBISLINK_TEST(a_game_that_comes_in_after_its_update_goes_before_it)
{
	PkgFile game("late-game.pkg", gameOptions("CUSA00021", "Game A")), patch("late-patch.pkg", patchOptions("CUSA00021", "Game A")),
		dlc("late-dlc.pkg", dlcOptions("CUSA00021", "Game A")), other("late-other.pkg", patchOptions("CUSA00022", "Game B"));
	InstallQueue queue(InstallQueue::Dependencies(), Settings(), fastTuning());
	const std::string first = queue.enqueueOne(patch.path, TransferMode::DirectInstall), second = queue.enqueueOne(other.path, TransferMode::DirectInstall);
	const std::vector<std::string> rest = queue.enqueue({ dlc.path, game.path }, TransferMode::DirectInstall);
	const auto now = queue.tasks();
	CHECK_EQ(now.size(), size_t(4));
	CHECK(now[0].id == second && now[1].id == rest[0] && now[2].id == first && now[3].id == rest[1]);
	// A game only copied there brings nothing along.
	const std::string copied = queue.enqueueOne(game.path, TransferMode::FtpUpload);
	CHECK(queue.tasks().back().id == copied && queue.tasks()[2].id == first);
}

// Without its game the console refuses an update and a DLC: they end with it, and go again with it.
ORBISLINK_TEST(a_game_that_does_not_go_in_takes_its_update_and_dlc)
{
	PkgFile game("alone-game.pkg", gameOptions("CUSA00021", "Game A")), patch("alone-patch.pkg", patchOptions("CUSA00021", "Game A")),
		dlc("alone-dlc.pkg", dlcOptions("CUSA00021", "Game A")), other("alone-other.pkg", patchOptions("CUSA00022", "Game B"));
	const std::vector<std::string> all { game.path, patch.path, dlc.path, other.path };
	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = "127.0.0.1";
	config.port = 0;
	config.autoSelectPort = false;
	CHECK(server.start(config, nullptr));
	Settings settings;
	settings.checkAlreadyInstalled = false;
	const auto states = [](const InstallQueue &queue, const std::vector<std::string> &ids) {
		std::string said;
		for(const std::string &id : ids)
		{
			QueueTask task;
			queue.task(id, &task);
			said += task.state == TaskState::Pending ? 'p' : task.state == TaskState::Completed ? 'c' : task.state == TaskState::Error ? 'e'
				: task.state == TaskState::Cancelled ? 'x' : '-';
		}
		return said;
	};
	{
		FakeInstaller installer;
		installer.failWithCode.store(0x80990001);
		installer.totalBytes.store(4096);
		InstallQueue::Dependencies deps;
		deps.httpServer = &server;
		deps.installer = &installer;
		InstallQueue queue(deps, settings, fastTuning());
		const std::vector<std::string> ids = queue.enqueue(all, TransferMode::DirectInstall);
		CHECK_EQ(ids.size(), size_t(4));
		queue.start();
		CHECK(waitFor([&]() { return queue.tasks().empty(); }));
		queue.stop();
		CHECK_EQ(states(queue, ids), std::string("exxe")); // the other game's update went by itself
		QueueTask ended;
		CHECK(queue.task(ids[1], &ended) && ended.message == "Not sent: its game did not install.");
		// Also once the app was closed; an update tried by itself is only that.
		InstallQueue later(deps, settings, fastTuning());
		CHECK(later.fromJson(queue.toJson()));
		CHECK(later.retry(ids[0]));
		CHECK_EQ(states(later, ids), std::string("pppe"));
		const auto again = later.tasks();
		CHECK(again.size() == 3 && again[0].id == ids[0] && again[1].id == ids[1] && again[2].id == ids[2]);
		// Waiting, and cancelled: the same. With another file of the game after it, that one takes them.
		CHECK(later.cancel(ids[0]));
		CHECK_EQ(states(later, ids), std::string("xxxe"));
		CHECK(later.retry(ids[1]));
		CHECK_EQ(states(later, ids), std::string("xpxe"));
		later.enqueueOne(game.path, TransferMode::DirectInstall);
		const std::string twice = later.enqueueOne(game.path, TransferMode::DirectInstall);
		CHECK(later.cancel(twice));
		CHECK_EQ(states(later, ids), std::string("xpxe"));
	}
	{
		// Its update put in again by hand meanwhile: once, and after the game.
		InstallQueue::Dependencies deps;
		deps.httpServer = &server;
		InstallQueue queue(deps, settings, fastTuning());
		const std::vector<std::string> ids = queue.enqueue({ game.path, patch.path, dlc.path }, TransferMode::DirectInstall);
		CHECK(queue.cancel(ids[0]));
		const std::string again = queue.enqueueOne(patch.path, TransferMode::DirectInstall);
		CHECK(queue.retry(ids[0]));
		const auto now = queue.tasks();
		CHECK(now.size() == 3 && now[0].id == ids[0] && now[1].id == again && now[2].id == ids[2]);
		CHECK(queue.history().empty());
	}
	{
		// More of them than the history holds: the game stays, to be tried again with them all.
		InstallQueue::Dependencies deps;
		deps.httpServer = &server;
		InstallQueue::Tuning tuning = fastTuning();
		tuning.historyLimit = 1;
		InstallQueue queue(deps, settings, tuning);
		const std::vector<std::string> ids = queue.enqueue({ game.path, patch.path, dlc.path }, TransferMode::DirectInstall);
		CHECK(queue.cancel(ids[0]));
		CHECK_EQ(states(queue, ids), std::string("xxx"));
		CHECK(queue.retry(ids[0]));
		CHECK_EQ(states(queue, ids), std::string("ppp"));
	}
	{
		// The game was there already: what is for it goes on.
		FakeInstaller installer;
		installer.duplicatedTimes.store(1);
		installer.alreadyInstalled.store(true);
		installer.totalBytes.store(4096);
		InstallQueue::Dependencies deps;
		deps.httpServer = &server;
		deps.installer = &installer;
		InstallQueue queue(deps, settings, fastTuning());
		const std::vector<std::string> ids = queue.enqueue({ game.path, patch.path }, TransferMode::DirectInstall);
		queue.start();
		CHECK(waitFor([&]() { return queue.tasks().empty(); }));
		queue.stop();
		CHECK_EQ(states(queue, ids), std::string("ec"));
	}
	server.stop();
}

ORBISLINK_TEST(a_duplicate_of_an_installed_package_says_to_delete_it_first)
{
	PkgFile game("duplicated3-game.pkg", gameOptions("CUSA00017", "Installed Already"));

	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = "127.0.0.1";
	config.port = 0;
	config.autoSelectPort = false;
	CHECK(server.start(config, nullptr));

	FakeInstaller installer;
	installer.duplicatedTimes.store(5);
	installer.alreadyInstalled.store(true);

	InstallQueue::Dependencies deps;
	deps.httpServer = &server;
	deps.installer = &installer;
	Settings settings;
	settings.checkAlreadyInstalled = true;

	InstallQueue queue(deps, settings, fastTuning());
	const std::string id = queue.enqueueOne(game.path, TransferMode::DirectInstall);
	queue.start();
	CHECK(waitFor([&]() {
		QueueTask task;
		return queue.task(id, &task) && task.isTerminal();
	}));
	queue.stop();

	QueueTask task;
	CHECK(queue.task(id, &task));
	CHECK(task.state == TaskState::Error);
	CHECK_EQ(task.errorCode, kBgftTaskDuplicated);
	CHECK(task.message.find("already installed") != std::string::npos);
	CHECK(task.message.find("0x80990015") != std::string::npos);
	CHECK_EQ(installer.unregisterCalls.load(), 0);
	server.stop();
}

ORBISLINK_TEST(an_install_without_progress_is_followed_by_what_the_pc_serves)
{
	PkgFile game("served-game.pkg", gameOptions("CUSA00016", "Served Game"));

	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = "127.0.0.1";
	config.port = 0;
	config.autoSelectPort = false;
	CHECK(server.start(config, nullptr));

	FakeInstaller installer;
	installer.onlyStarts.store(true);

	InstallQueue::Dependencies deps;
	deps.httpServer = &server;
	deps.installer = &installer;
	Settings settings;
	settings.checkAlreadyInstalled = false;

	InstallQueue queue(deps, settings, fastTuning());
	const std::string id = queue.enqueueOne(game.path, TransferMode::DirectInstall);
	queue.start();
	CHECK(waitFor([&]() { return installer.installCalls.load() == 1; }));
	CHECK(queue.needThisPc().size() == 1 && queue.needThisPc()[0].id == id);
	// The console takes the whole package from the PC.
	const HttpResponse taken = HttpClient(4000).get(installer.lastUrls.at(0));
	CHECK(taken.transportOk);
	CHECK(waitFor([&]() { return queue.needThisPc().empty(); })); // the console has it all: it goes on by itself
	CHECK_EQ(static_cast<int64_t>(taken.body.size()), fileSize(game.path));
	CHECK(waitFor([&]() {
		QueueTask task;
		return queue.task(id, &task) && task.isTerminal();
	}));
	queue.stop();

	QueueTask task;
	CHECK(queue.task(id, &task));
	CHECK(task.state == TaskState::Completed);
	CHECK_EQ(task.doneBytes, task.totalBytes);
	CHECK(task.message.find("notifications") != std::string::npos);
	server.stop();
}

// It may be busy with another package: the firewall is not blamed as if it were
// known, and the package is still there when the console asks for it.
ORBISLINK_TEST(an_install_not_asked_for_yet_keeps_its_address)
{
	PkgFile game("waiting-game.pkg", gameOptions("CUSA00018", "Waiting Game"));

	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = "127.0.0.1";
	config.port = 0;
	config.autoSelectPort = false;
	CHECK(server.start(config, nullptr));

	FakeInstaller installer;
	installer.task.store(-1); // as nexHEN's, when its queue cannot be read after the install
	InstallQueue::Dependencies deps;
	deps.httpServer = &server;
	deps.installer = &installer;
	Settings settings;
	settings.checkAlreadyInstalled = false;

	InstallQueue queue(deps, settings, fastTuning());
	const std::string id = queue.enqueueOne(game.path, TransferMode::DirectInstall);
	queue.start();
	QueueTask task;
	CHECK(waitFor([&]() { return queue.task(id, &task) && task.isTerminal(); }));
	CHECK(task.state == TaskState::Error);
	CHECK_EQ(task.message.find("The console's installer took the package but has not asked"), static_cast<size_t>(0));
	const std::string first = installer.lastUrls.at(0);
	const HttpResponse taken = HttpClient(4000).get(first);
	CHECK_EQ(taken.status, 200);
	CHECK_EQ(static_cast<int64_t>(taken.body.size()), fileSize(game.path));

	// Sent again, or taken off the list, it is no longer offered.
	CHECK(queue.retry(id));
	CHECK(waitFor([&]() { return queue.task(id, &task) && task.isTerminal(); }));
	const std::string second = installer.lastUrls.at(0);
	CHECK(second != first);
	CHECK_EQ(HttpClient(4000).get(first).status, 404);
	CHECK_EQ(HttpClient(4000).get(second).status, 200);
	CHECK(queue.remove(id));
	CHECK_EQ(HttpClient(4000).get(second).status, 404);
	queue.stop();
	server.stop();
}

// nexHEN does one at a time, and its list says which wait: a good install is not
// taken out of it, nor the firewall blamed, because another came first.
ORBISLINK_TEST(an_install_that_waits_its_turn_is_not_cancelled)
{
	PkgFile game("queued-game.pkg", gameOptions("CUSA00019", "Queued Game"));

	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = "127.0.0.1";
	config.port = 0;
	config.autoSelectPort = false;
	CHECK(server.start(config, nullptr));

	FakeInstaller installer;
	installer.waiting = true;
	installer.totalBytes.store(fileSize(game.path));
	InstallQueue::Dependencies deps;
	deps.httpServer = &server;
	deps.installer = &installer;
	Settings settings;
	settings.checkAlreadyInstalled = false;

	InstallQueue queue(deps, settings, fastTuning());
	const std::string id = queue.enqueueOne(game.path, TransferMode::DirectInstall);
	queue.start();
	QueueTask task;
	const auto ended = [&]() { return queue.task(id, &task) && task.isTerminal(); };
	CHECK(waitFor([&]() { return installer.installCalls.load() == 1; }));
	CHECK(!waitFor(ended, 3 * fastTuning().stallTimeoutMs));
	CHECK_EQ(installer.stopCalls.load(), 0);

	// Its turn came: from now on the 20 s count, and it goes on to the end.
	installer.waiting = false;
	CHECK(waitFor(ended));
	CHECK(task.state == TaskState::Completed);
	CHECK_EQ(installer.stopCalls.load(), 0);
	queue.stop();
	server.stop();
}

// A console that stops answering says nothing of the install: it is not over, a cancel meanwhile is not lost, and what it
// took whole is only said to be sent.
ORBISLINK_TEST(a_console_that_stops_answering_did_not_end_the_install)
{
	PkgFile game("silent-game.pkg", gameOptions("CUSA00021", "Silent Console"));
	const PkgInfo info = PkgInspector().inspect(game.path);
	QueueTask task;
	{
		FakeInstaller installer;
		installer.totalBytes.store(info.fileSize);
		installer.stepBytes.store(1);
		InstallQueue::Dependencies deps;
		deps.installer = &installer;
		InstallQueue queue(deps, Settings {}, fastTuning());
		const std::string id = queue.enqueueConsoleInstall("/mnt/usb0/game.pkg", info);
		queue.start();
		CHECK(waitFor([&]() { return installer.transferred.load() > 0; }));
		installer.available = false;
		std::this_thread::sleep_for(std::chrono::milliseconds(300));
		CHECK(queue.task(id, &task) && !task.isTerminal());
		installer.stepBytes.store(1 << 20);
		installer.available = true;
		CHECK(waitFor([&]() { return queue.task(id, &task) && task.isTerminal(); }));
		CHECK(task.state == TaskState::Completed);
		// For as long as an install may take: nobody knows whether it ended.
		installer.stepBytes.store(1);
		const std::string lost = queue.enqueueConsoleInstall("/mnt/usb0/other.pkg", info);
		CHECK(waitFor([&]() { return installer.installCalls.load() == 2 && installer.transferred.load() > 0; }));
		installer.available = false;
		CHECK(waitFor([&]() { return queue.task(lost, &task) && task.isTerminal(); }));
		CHECK(task.state == TaskState::Error);
		CHECK(task.message.find("stopped answering") != std::string::npos);
		queue.stop();
	}

	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = "127.0.0.1";
	config.port = 0;
	config.autoSelectPort = false;
	CHECK(server.start(config, nullptr));
	Settings settings;
	settings.checkAlreadyInstalled = false;
	for(const bool whole : { true, false })
	{
		FakeInstaller installer;
		installer.totalBytes.store(info.fileSize);
		installer.stepBytes.store(0);
		InstallQueue::Dependencies deps;
		deps.httpServer = &server;
		deps.installer = &installer;
		InstallQueue queue(deps, settings, fastTuning());
		const std::string id = queue.enqueueOne(game.path, TransferMode::DirectInstall);
		std::atomic<int> silent { 0 };
		installer.whenAsked = [&]() {
			if(!installer.available && ++silent == 3 && !whole)
				queue.cancel(id);
		};
		queue.start();
		CHECK(waitFor([&]() { return installer.installCalls.load() == 1; }));
		if(whole)
			CHECK_EQ(HttpClient(4000).get(installer.lastUrls.at(0)).status, 200);
		installer.available = false;
		CHECK(waitFor([&]() { return queue.task(id, &task) && task.isTerminal(); }));
		CHECK(task.state == (whole ? TaskState::Completed : TaskState::Cancelled));
		CHECK_EQ(installer.stopCalls.load(), 0); // cancelled, it is not waited for once more
		CHECK(!whole || task.message.rfind("Sent:", 0) == 0);
		queue.stop();
	}
	server.stop();
}

// The settings of the connection wait for the install under way: it ends, and none begins after it until they are used.
ORBISLINK_TEST(installs_held_back_do_not_begin)
{
	PkgFile first("held-one.pkg", gameOptions("CUSA00022", "Held One")), second("held-two.pkg", gameOptions("CUSA00023", "Held Two"));
	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = "127.0.0.1";
	config.port = 0;
	config.autoSelectPort = false;
	CHECK(server.start(config, nullptr));
	Settings settings;
	settings.checkAlreadyInstalled = false;
	FakeInstaller installer;
	installer.totalBytes.store(fileSize(first.path));
	installer.stepBytes.store(0);
	InstallQueue::Dependencies deps;
	deps.httpServer = &server;
	deps.installer = &installer;
	InstallQueue queue(deps, settings, fastTuning());
	const std::string one = queue.enqueueOne(first.path, TransferMode::DirectInstall);
	const std::string two = queue.enqueueOne(second.path, TransferMode::DirectInstall);
	// Without FTP here an upload ends at once: whether each has had its turn is what is seen.
	const auto upload = [&](bool installs) {
		return queue.enqueue({ second.path }, TransferMode::FtpUpload, nullptr, nullptr, [installs](QueueTask &sent) { sent.installAfter = installs; }).front();
	};
	const std::string update = upload(true), copy = upload(false);
	CHECK(!queue.holdInstalls(false) && !queue.atWork());
	queue.start();
	CHECK(waitFor([&]() { return installer.installCalls.load() == 1; }));
	CHECK(queue.holdInstalls(true) && queue.atWork());
	installer.stepBytes.store(1 << 20);
	QueueTask task;
	CHECK(waitFor([&]() { return queue.task(one, &task) && task.state == TaskState::Completed; }));
	std::this_thread::sleep_for(std::chrono::milliseconds(700));
	CHECK(!queue.holdInstalls(true) && !queue.atWork());
	CHECK_EQ(installer.installCalls.load(), 1);
	CHECK(queue.task(two, &task) && task.state == TaskState::Pending && task.message.find("the settings changed") != std::string::npos);
	// What installs once sent waits its turn behind it; what is only copied does not.
	CHECK(queue.task(update, &task) && task.state == TaskState::Pending);
	CHECK(queue.task(copy, &task) && task.state == TaskState::Error);
	CHECK(queue.task(update, &task) && task.message.find("the settings changed") != std::string::npos);
	CHECK(queue.toJson().find("the settings changed") != std::string::npos);
	{
		InstallQueue again({}, {}); // the next time the app opens, nothing is held
		CHECK(again.fromJson(queue.toJson()) && again.task(update, &task) && task.message.empty());
	}
	queue.pause();
	queue.holdInstalls(false);
	CHECK(queue.task(update, &task) && task.message.empty()); // nor said to wait for that once it does not
	queue.resume();
	CHECK(waitFor([&]() { return queue.task(two, &task) && task.state == TaskState::Completed; }));
	CHECK(waitFor([&]() { return queue.task(update, &task) && task.state == TaskState::Error; }));
	queue.stop();
	server.stop();
}

// The queue made anew for the same console: the address offered to it goes along. In what is saved it does not.
ORBISLINK_TEST(an_address_still_offered_goes_with_the_queue)
{
	PkgFile game("offered-game.pkg", gameOptions("CUSA00022", "Offered Game"));
	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = "127.0.0.1";
	config.port = 0;
	config.autoSelectPort = false;
	CHECK(server.start(config, nullptr));
	FakeInstaller installer;
	installer.task.store(-1);
	InstallQueue::Dependencies deps;
	deps.httpServer = &server;
	deps.installer = &installer;
	Settings settings;
	settings.checkAlreadyInstalled = false;
	std::string served, saved, id;
	QueueTask task;
	{
		InstallQueue queue(deps, settings, fastTuning());
		id = queue.enqueueOne(game.path, TransferMode::DirectInstall);
		queue.start();
		CHECK(waitFor([&]() { return queue.task(id, &task) && task.isTerminal(); }));
		CHECK(!task.httpToken.empty());
		queue.stop();
		served = queue.toJson(true);
		saved = queue.toJson();
	}
	CHECK(saved.find(task.httpToken) == std::string::npos);
	const std::string url = installer.lastUrls.at(0);
	InstallQueue again(deps, settings, fastTuning());
	CHECK(again.fromJson(served));
	CHECK_EQ(HttpClient(4000).get(url).status, 200);
	CHECK(again.remove(id));
	CHECK_EQ(HttpClient(4000).get(url).status, 404);
	server.stop();
}

ORBISLINK_TEST(installs_a_package_already_on_the_console)
{
	PkgOptions options = gameOptions("CUSA00017", "On The Console");
	const std::vector<uint8_t> bytes = buildPkg(options);
	const std::string local = writeTempFile("console-game.pkg", bytes);
	const PkgInfo info = PkgInspector().inspect(local);
	CHECK(info.valid);

	FakeInstaller installer;
	installer.totalBytes.store(info.fileSize);
	InstallQueue::Dependencies deps;
	deps.installer = &installer;
	InstallQueue queue(deps, Settings {}, fastTuning());
	const std::string id = queue.enqueueConsoleInstall("/mnt/usb0/OrbisLinkFPKG/game.pkg", info);
	queue.start();
	CHECK(waitFor([&]() {
		QueueTask task;
		return queue.task(id, &task) && task.isTerminal();
	}));
	queue.stop();

	QueueTask task;
	CHECK(queue.task(id, &task));
	CHECK(task.state == TaskState::Completed);
	CHECK(task.mode == TransferMode::ConsoleInstall);
	CHECK_EQ(task.title, std::string("Console title"));
	CHECK_EQ(task.doneBytes, task.totalBytes);
	// The console was given the path, not an address on this PC.
	CHECK_EQ(installer.lastUrls.at(0), std::string("/mnt/usb0/OrbisLinkFPKG/game.pkg"));
	removeTempFile(local);
}

ORBISLINK_TEST(a_console_install_followed_by_a_percentage_or_failing_in_words)
{
	// nexHEN, installing a package by its path: a percentage, no bytes; an
	// error as text, not a code.
	PkgOptions options = gameOptions("CUSA00019", "Percent Install");
	const std::string local = writeTempFile("percent-game.pkg", buildPkg(options));
	const PkgInfo info = PkgInspector().inspect(local);
	for(const bool fails : { false, true })
	{
		FakeInstaller installer;
		installer.totalBytes.store(info.fileSize);
		installer.stepBytes.store(static_cast<int>(info.fileSize / 4 + 1));
		installer.percentOnly.store(true);
		if(fails)
			installer.errorText = "nexHEN could not install the package: example message";
		InstallQueue::Dependencies deps;
		deps.installer = &installer;
		InstallQueue queue(deps, Settings {}, fastTuning());
		const std::string id = queue.enqueueConsoleInstall("/data/pkg/percent.pkg", info);
		queue.start();
		CHECK(waitFor([&]() {
			QueueTask task;
			return queue.task(id, &task) && task.isTerminal();
		}));
		queue.stop();
		QueueTask task;
		CHECK(queue.task(id, &task));
		if(fails)
		{
			CHECK(task.state == TaskState::Error);
			CHECK_EQ(task.message, installer.errorText);
		}
		else
		{
			CHECK(task.state == TaskState::Completed);
			CHECK_EQ(task.doneBytes, task.totalBytes);
			CHECK(task.message.find("notifications") == std::string::npos);
		}
	}
	removeTempFile(local);
}

ORBISLINK_TEST(a_package_sent_to_a_ps5_is_installed_only_once_the_console_says_so)
{
	const std::string local = writeTempFile("sent-game.pkg", buildPkg(gameOptions("CUSA00021", "Sent And Installed")));
	const int64_t size = fileSize(local);
	enum { Installs, RefusesPaths, RefusesAll, TakenOffItsList };
	for(const int how : { Installs, RefusesPaths, RefusesAll, TakenOffItsList })
	{
		FakeInstaller installer;
		installer.ps5.store(true);
		installer.totalBytes.store(size);
		installer.refusesPaths.store(how == RefusesPaths || how == RefusesAll);
		if(how == RefusesAll)
			installer.errorText = "Conflicts with installed title";
		if(how == TakenOffItsList)
			installer.goneFromList.store(true);
		LocalHttpServer server;
		LocalHttpServer::Config config;
		config.bindAddress = "127.0.0.1";
		config.port = 0;
		config.autoSelectPort = false;
		CHECK(server.start(config, nullptr));
		InstallQueue::Dependencies deps;
		deps.installer = &installer;
		deps.httpServer = &server;
		InstallQueue queue(deps, Settings {}, fastTuning());
		const auto ids = queue.enqueue({ local }, TransferMode::ConsoleInstall, nullptr, nullptr, [](QueueTask &task) {
			task.remotePath = "/data/orbislink/staging/game.pkg";
		});
		CHECK_EQ(ids.size(), static_cast<size_t>(1));
		queue.start();
		QueueTask task;
		CHECK(waitFor([&]() { return queue.task(ids[0], &task) && task.isTerminal(); }));
		queue.stop();
		server.stop();
		CHECK_EQ(task.installed(), how == Installs || how == RefusesPaths);
		CHECK(task.state == (task.installed() ? TaskState::Completed : TaskState::Error));
		const bool fromThePc = how == RefusesPaths || how == RefusesAll;
		CHECK_EQ(installer.installCalls.load(), fromThePc ? 2 : 1);
		CHECK_EQ(installer.lastUrls.at(0).find("http://") == 0, fromThePc);
		if(how == RefusesAll)
			CHECK_EQ(task.message, installer.errorText);
		if(how == TakenOffItsList)
			CHECK_EQ(task.message, std::string("no longer listed"));
	}
	removeTempFile(local);
}

ORBISLINK_TEST(a_ps5_that_refused_a_path_is_not_asked_for_another)
{
	enum { Sent, FromItsFiles, AnotherDrive };
	for(const int first : { Sent, FromItsFiles, AnotherDrive })
	{
		FakeInstaller installer;
		installer.ps5 = true;
		installer.refusesPaths = true;
		std::vector<std::string> asked;
		installer.whenAsked = [&]() {
			if(asked.empty() || asked.back() != installer.lastUrls.at(0))
				asked.push_back(installer.lastUrls.at(0));
		};
		LocalHttpServer server;
		LocalHttpServer::Config config;
		config.bindAddress = "127.0.0.1";
		config.port = 0;
		config.autoSelectPort = false;
		CHECK(server.start(config, nullptr));
		test::FakeFtpServer console;
		CHECK(console.start());
		console.makeFolder("/mnt/ext1/pkg");
		FtpClient::Config at;
		at.host = "127.0.0.1";
		at.port = console.port();
		FtpClient ftp(at);
		InstallQueue::Dependencies deps;
		deps.installer = &installer;
		deps.httpServer = &server;
		deps.ftp = &ftp;
		Settings settings;
		settings.consoleAddress = "192.0.2." + std::to_string(20 + first); // it is remembered while the app runs
		size_t before = 0;
		for(const char *title : { "CUSA00031", "CUSA00032" })
		{
			const bool again = std::string(title) == "CUSA00032";
			before = asked.size();
			InstallQueue queue(deps, settings, fastTuning()); // one more, as when another console was in use meanwhile
			queue.start();
			const std::string file = writeTempFile(std::string(title) + ".pkg", buildPkg(gameOptions(title, title)));
			installer.totalBytes = fileSize(file);
			if(!again && first == FromItsFiles)
				queue.enqueueConsoleInstall("/data/pkg/there.pkg", PkgInspector().inspect(file));
			else if(!again && first == AnotherDrive)
			{
				console.putFile("/mnt/ext1/pkg/there.pkg", std::string(static_cast<size_t>(fileSize(file)), 'x'));
				queue.enqueue({ file }, TransferMode::ConsoleInstall, nullptr, nullptr,
					[](QueueTask &task) { task.remotePath = "/mnt/ext1/pkg/there.pkg"; });
			}
			else
				CHECK(!queue.enqueueUploadTo(file, "/data/pkg/", true, nullptr).empty());
			CHECK(waitFor([&]() {
				const auto over = queue.history();
				return !over.empty() && over.front().mode != TransferMode::FtpUpload && over.front().titleId == title;
			}));
			queue.stop();
			removeTempFile(file);
		}
		server.stop();
		CHECK(asked.size() > before && before > 0);
		CHECK_EQ(asked.at(0).front(), '/');
		CHECK_EQ(asked.at(before).front() == '/', first == AnotherDrive); // the second one
		// Once that is known, nothing is copied there only to be deleted.
		CHECK_EQ(console.count("STOR"), first == FromItsFiles ? 0 : 1);
	}
}

namespace {

// A PS5 with a package just sent to it, to be installed from there and then deleted.
struct SentToPs5
{
	const std::string there = "/data/orbislink/staging/own/job/game.pkg";
	std::string local = writeTempFile("ps5-sent.pkg", buildPkg(gameOptions("CUSA00021", "Sent To A PS5")));
	FakeInstaller installer;
	LocalHttpServer server;
	test::FakeFtpServer console;
	std::unique_ptr<FtpClient> ftp;
	std::unique_ptr<InstallQueue> queue;
	std::string address; // one that refused paths is remembered by it
	std::string id;

	explicit SentToPs5(const std::string &consoleAddress = "") : address(consoleAddress)
	{
		installer.ps5 = true;
		installer.totalBytes = fileSize(local);
		LocalHttpServer::Config config;
		config.bindAddress = "127.0.0.1";
		config.port = 0;
		config.autoSelectPort = false;
		CHECK(server.start(config, nullptr));
		CHECK(console.start());
		console.makeFolder("/data/orbislink/staging/own/job");
		console.putFile(there, std::string(static_cast<size_t>(fileSize(local)), 'x'));
		FtpClient::Config at;
		at.host = "127.0.0.1";
		at.port = console.port();
		ftp = std::make_unique<FtpClient>(at);
		open();
		const auto ids = queue->enqueue({ local }, TransferMode::ConsoleInstall, nullptr, nullptr, [this](QueueTask &task) {
			task.remotePath = task.cleanupRemotePath = there;
		});
		CHECK_EQ(ids.size(), static_cast<size_t>(1));
		id = ids.at(0);
	}
	~SentToPs5()
	{
		queue->stop();
		server.stop();
		removeTempFile(local);
	}
	void open()
	{
		InstallQueue::Dependencies deps;
		deps.installer = &installer;
		deps.httpServer = &server;
		deps.ftp = ftp.get();
		Settings settings;
		settings.consoleAddress = address;
		queue = std::make_unique<InstallQueue>(deps, settings, fastTuning());
	}
	QueueTask now() const
	{
		QueueTask task;
		CHECK(queue->task(id, &task));
		return task;
	}
	bool ends() const { return waitFor([this]() { return now().isTerminal(); }); }
	bool copyKept() { return !console.file(there).empty(); }
	library::LeftoverWork::Job leftover() const { return library::leftoverJob(queue->history(), "job"); }
};

const char *const kGoesOn = "The console is installing it: follow it in its notifications.";
using Leftover = library::LeftoverWork::Job;

} // namespace

ORBISLINK_TEST(a_copy_on_a_ps5_goes_only_once_the_console_says_the_install_ended)
{
	enum { Ends, HandedOver, HandedOverFromThePc, GoneFromTheListFromThePc, CopyOfAnEarlierInstall, NothingFollowsIt };
	for(const int how : { Ends, HandedOver, HandedOverFromThePc, GoneFromTheListFromThePc, CopyOfAnEarlierInstall, NothingFollowsIt })
	{
		SentToPs5 ps5;
		const bool fromThePc = how == HandedOverFromThePc || how == GoneFromTheListFromThePc;
		ps5.installer.refusesPaths = fromThePc;
		ps5.installer.handsOver = how == HandedOver;
		ps5.installer.onlyStarts = how == CopyOfAnEarlierInstall || how == NothingFollowsIt;
		ps5.console.makeFolder("/user/app/CUSA00021");
		if(how == CopyOfAnEarlierInstall)
			ps5.console.putFile("/user/app/CUSA00021/app.pkg", std::string(static_cast<size_t>(fileSize(ps5.local)), 'x'));
		if(fromThePc)
			ps5.installer.whenAsked = [&]() {
				if(ps5.installer.lastUrls.at(0).front() == '/')
					return;
				CHECK_EQ(HttpClient(4000).get(ps5.installer.lastUrls.at(0)).status, 200);
				(how == HandedOverFromThePc ? ps5.installer.handsOver : ps5.installer.goneFromList) = true;
			};
		ps5.queue->start();
		if(how == NothingFollowsIt) // the console's own copy, whole: that does not say that it ended
		{
			CHECK(waitFor([&]() { return ps5.installer.installCalls == 1; }));
			ps5.console.putFile("/user/app/CUSA00021/app.pkg", std::string(static_cast<size_t>(fileSize(ps5.local)), 'x'));
		}
		CHECK(ps5.ends());
		CHECK(ps5.now().state == TaskState::Completed);
		CHECK_EQ(ps5.now().installed(), how == Ends);
		CHECK_EQ(ps5.copyKept(), how != Ends && !fromThePc); // served by this PC: nothing reads the copy
		if(how != Ends)
		{
			CHECK_EQ(ps5.now().message, std::string(kGoesOn));
			CHECK(ps5.leftover() == (fromThePc ? Leftover::Ended : Leftover::Handed));
		}
		if(how == CopyOfAnEarlierInstall)
			CHECK_EQ(ps5.now().doneBytes, static_cast<int64_t>(0)); // nothing of this one was seen
		CHECK_EQ(ps5.installer.installCalls.load(), fromThePc ? 2 : 1);
	}
}

ORBISLINK_TEST(a_package_that_is_not_all_on_a_ps5_is_not_given_to_its_installer)
{
	// Cut after it was sent, with and without the PC's own; and one whose upload was cut by a server that says that it is
	// done, and no sizes.
	enum { Cut, CutAndGoneFromThePc, SentCut };
	for(const int how : { Cut, CutAndGoneFromThePc, SentCut })
	{
		SentToPs5 ps5;
		ps5.console.putFile(ps5.there, "copy");
		if(how == CutAndGoneFromThePc)
			removeTempFile(ps5.local);
		if(how == SentCut)
		{
			test::FakeFtpServer::Faults faults;
			faults.noSize = faults.saysDone = faults.takesTheRest = true;
			faults.fullAfter = 100;
			ps5.console.setFaults(faults);
			CHECK(ps5.queue->remove(ps5.id));
			ps5.queue->enqueueUploadTo(ps5.local, "/data/pkg/", true);
		}
		ps5.queue->start();
		CHECK(waitFor([&]() { return ps5.queue->tasks().empty(); }));
		for(const std::string &asked : ps5.installer.lastUrls)
			CHECK_EQ(asked.substr(0, 7), std::string("http://")); // from this PC, where it is whole
		CHECK_EQ(ps5.installer.installCalls.load(), how == CutAndGoneFromThePc ? 0 : 1);
		if(how != SentCut)
			CHECK(ps5.now().state == (how == Cut ? TaskState::Completed : TaskState::Error));
	}
}

ORBISLINK_TEST(a_program_that_arrived_whole_on_a_ps5_that_says_its_decrypted_size_is_sent)
{
	SentToPs5 ps5;
	CHECK(ps5.queue->remove(ps5.id));
	test::FakeFtpServer::Faults faults;
	faults.decrypts = test::FakeFtpServer::Faults::On;
	ps5.console.setFaults(faults);
	std::vector<uint8_t> bytes(64, 7);
	bytes[0] = 0x54, bytes[1] = 0x14, bytes[2] = 0xF5, bytes[3] = 0xEE;
	const std::string program = writeTempFile("eboot.bin", bytes);
	ps5.queue->enqueueUploadTo(program, "/data/homebrew/", false);
	ps5.queue->start();
	CHECK(waitFor([&]() { return ps5.queue->tasks().empty(); }));
	CHECK(ps5.queue->history().at(0).state == TaskState::Completed);
	CHECK_EQ(ps5.console.file(ps5.queue->history().at(0).remotePath), std::string(bytes.begin(), bytes.end()));
	removeTempFile(program);
}

// The app closes as the console puts it in place: what it saved has it still going up.
ORBISLINK_TEST(a_ps5_that_never_says_how_it_sends_programs_does_not_hold_a_cancel)
{
	SentToPs5 ps5;
	CHECK(ps5.queue->remove(ps5.id));
	std::atomic<bool> asked { false }, over { false };
	test::FakeFtpServer::Faults faults;
	faults.instead = [&](const std::string &line) {
		if(line.rfind("SELF", 0) == 0)
			for(asked = true; !over;)
				std::this_thread::sleep_for(std::chrono::milliseconds(20));
		return std::string();
	};
	ps5.console.setFaults(faults);
	const std::string program = writeTempFile("eboot.bin", { 0x54, 0x14, 0xF5, 0xEE, 1, 2, 3, 4 });
	const std::string id = ps5.queue->enqueueUploadTo(program, "/data/homebrew/", false);
	ps5.queue->start();
	CHECK(waitFor([&]() { return asked.load(); }));
	const auto began = std::chrono::steady_clock::now();
	CHECK(ps5.queue->cancel(id));
	CHECK(waitFor([&]() { return ps5.queue->tasks().empty(); }));
	CHECK(std::chrono::steady_clock::now() - began < std::chrono::seconds(8)); // one try alone takes 20 s
	CHECK(ps5.queue->history().at(0).state == TaskState::Cancelled);
	over = true;
	removeTempFile(program);
}

ORBISLINK_TEST(programs_put_in_place_on_a_ps5_that_says_decrypted_sizes_are_known_the_next_time)
{
	const std::string program = writeTempFile("eboot.bin", { 0x54, 0x14, 0xF5, 0xEE, 1, 2, 3, 4, 5, 6, 7, 8 });
	for(const bool folder : { true, false })
	{
		SentToPs5 ps5;
		CHECK(ps5.queue->remove(ps5.id));
		std::string saved;
		test::FakeFtpServer::Faults faults;
		faults.decrypts = test::FakeFtpServer::Faults::On;
		faults.unanswered = [&](const std::string &) {
			saved = ps5.queue->toJson();
			return false;
		};
		ps5.console.setFaults(faults);
		ps5.id = ps5.queue->enqueue({ program }, TransferMode::FtpUpload, nullptr, nullptr, [&](QueueTask &task) {
			task.remoteDirectory = "/data/homebrew";
			if(!folder)
				return;
			task.finalFolder = "/data/homebrew/Game";
			task.stagedFolder = task.remoteDirectory = "/data/orbislink/staging/" + installationId() + "/f00d/Game";
			task.folderFiles = 1;
			task.folderBytes = fileSize(program);
		}).at(0);
		ps5.queue->start();
		CHECK(ps5.ends());
		CHECK(ps5.now().state == TaskState::Completed);
		ps5.queue->stop();
		faults.unanswered = {};
		ps5.console.setFaults(faults);
		ps5.open();
		CHECK(ps5.queue->fromJson(saved));
		ps5.queue->start();
		CHECK(ps5.ends());
		CHECK(ps5.now().state == TaskState::Completed);
		CHECK_EQ(ps5.console.count("STOR"), 1);
	}
	removeTempFile(program);
}

ORBISLINK_TEST(an_install_on_a_ps5_that_began_and_failed_is_not_begun_again_from_the_pc)
{
	SentToPs5 ps5;
	ps5.installer.stepBytes = 0;
	ps5.installer.errorText = "nexHEN could not install the package: example message";
	ps5.queue->start();
	CHECK(ps5.ends());
	CHECK(ps5.now().state == TaskState::Error);
	CHECK_EQ(ps5.installer.installCalls.load(), 1);
	CHECK(ps5.copyKept());
}

ORBISLINK_TEST(a_cancelled_install_on_a_ps5_says_whether_the_console_was_told)
{
	enum { NotAsked, AboutToBeAsked, Told, CannotBeTold };
	for(const int how : { NotAsked, AboutToBeAsked, Told, CannotBeTold })
	{
		SentToPs5 ps5;
		ps5.installer.stepBytes = 0;
		ps5.installer.onlyStarts = how == CannotBeTold;
		if(how == NotAsked)
			ps5.queue->pause("by the person");
		if(how == AboutToBeAsked)
			ps5.installer.cancels = [&ps5]() {
				removeTempFile(ps5.local); // nor can it be installed from this PC
				CHECK(ps5.queue->cancel(ps5.id));
			};
		ps5.queue->start();
		if(how == Told || how == CannotBeTold)
			CHECK(waitFor([&]() { return ps5.now().state == TaskState::Installing && ps5.now().installedFromConsole; }));
		if(how != AboutToBeAsked)
			CHECK(ps5.queue->cancel(ps5.id));
		CHECK(ps5.ends());
		CHECK(ps5.now().state == TaskState::Cancelled);
		CHECK_EQ(ps5.now().message, std::string(how == CannotBeTold ? kGoesOn : "Cancelled by the user."));
		CHECK_EQ(ps5.installer.stopCalls.load(), how == Told ? 1 : 0);
		CHECK(ps5.leftover() == (how == CannotBeTold ? Leftover::Handed : Leftover::Ended));
		CHECK(ps5.copyKept());
	}
}

ORBISLINK_TEST(a_copy_sent_to_a_ps5_and_never_given_to_it_is_not_said_to_be)
{
	SentToPs5 ps5("192.0.2.30");
	CHECK(ps5.queue->remove(ps5.id));
	const std::string upload = ps5.queue->enqueueUploadTo(ps5.local, "/data/pkg/", true);
	ps5.queue->setListener([&](const QueueTask &task) {
		if(task.mode == TransferMode::ConsoleInstall && task.state == TaskState::Pending)
			ps5.queue->pause("by the person"); // as the upload ends
	});
	ps5.queue->start();
	CHECK(waitFor([&]() { return ps5.queue->tasks().size() == 1 && ps5.queue->tasks()[0].mode == TransferMode::ConsoleInstall; }));
	ps5.id = ps5.queue->tasks()[0].id;
	CHECK_EQ(ps5.now().sentBy, upload); // whose install it is, also after the app was closed
	InstallQueue again(InstallQueue::Dependencies {}, Settings {});
	CHECK(again.fromJson(ps5.queue->toJson()));
	CHECK_EQ(again.tasks().at(0).sentBy, upload);
	CHECK(!ps5.console.file(ps5.now().remotePath).empty());
	CHECK(ps5.queue->cancel(ps5.id));
	CHECK_EQ(ps5.installer.installCalls.load(), 0);
	CHECK(library::leftoverJob(ps5.queue->history(), upload) == Leftover::Ended);
}

ORBISLINK_TEST(closing_the_app_leaves_a_ps5_that_took_all_of_it_from_the_pc_installing)
{
	for(const bool whole : { true, false })
	{
		SentToPs5 ps5;
		ps5.installer.refusesPaths = true;
		ps5.installer.stepBytes = 0;
		std::atomic<bool> taken { false };
		ps5.installer.whenAsked = [&]() {
			if(ps5.installer.lastUrls.at(0).front() == '/' || taken)
				return;
			if(whole)
				CHECK_EQ(HttpClient(4000).get(ps5.installer.lastUrls.at(0)).status, 200);
			taken = true;
		};
		ps5.queue->start();
		CHECK(waitFor([&]() { return taken.load(); }));
		const int before = ps5.installer.stopCalls;
		ps5.queue->stop();
		CHECK_EQ(ps5.installer.stopCalls - before, whole ? 0 : 1);
		CHECK_EQ(ps5.now().isTerminal(), whole);
		if(whole)
			CHECK_EQ(ps5.now().message, std::string(kGoesOn));
		CHECK(ps5.copyKept());
	}
}

ORBISLINK_TEST(closing_the_app_leaves_a_ps5_installing_and_it_is_followed_again)
{
	enum { StillListed, FailedMeanwhile, NotListed, CannotBeFollowed, CancelledBeforeItIs, ThereAlreadyAndCancelled };
	for(const int how : { StillListed, FailedMeanwhile, NotListed, CannotBeFollowed, CancelledBeforeItIs, ThereAlreadyAndCancelled })
	{
		SentToPs5 ps5;
		if(how == ThereAlreadyAndCancelled) // a package of the console's own, installed from the Files page
		{
			CHECK(ps5.queue->remove(ps5.id));
			ps5.id = ps5.queue->enqueueConsoleInstall(ps5.there, PkgInspector().inspect(ps5.local));
		}
		ps5.installer.stepBytes = 0;
		ps5.installer.onlyStarts = how == CannotBeFollowed;
		ps5.queue->start();
		CHECK(waitFor([&]() { return ps5.now().state == TaskState::Installing && ps5.now().installedFromConsole; }));
		ps5.queue->stop();
		CHECK_EQ(ps5.installer.stopCalls.load(), 0);
		CHECK_EQ(ps5.installer.unregisterCalls.load(), 0);
		const std::string saved = ps5.queue->toJson();
		ps5.open();
		CHECK(ps5.queue->fromJson(saved));
		if(how == CannotBeFollowed) // over for this app, and never asked for twice
		{
			CHECK_EQ(ps5.now().message, std::string(kGoesOn));
			CHECK(ps5.now().state == TaskState::Completed);
			CHECK(ps5.leftover() == Leftover::Handed);
			CHECK(ps5.queue->tasks().empty());
			continue;
		}
		if(how == CancelledBeforeItIs || how == ThereAlreadyAndCancelled)
		{
			CHECK(ps5.queue->cancel(ps5.id));
			CHECK_EQ(ps5.now().message, std::string(kGoesOn));
			CHECK(ps5.leftover() == Leftover::Handed);
			continue;
		}
		ps5.installer.stepBytes = 1 << 20;
		if(how == StillListed || how == FailedMeanwhile)
			ps5.installer.stillLists = ps5.there;
		if(how == FailedMeanwhile)
			ps5.installer.errorText = "not enough space";
		ps5.queue->start();
		CHECK(ps5.ends());
		if(how == FailedMeanwhile) // it says why; tried again, it is asked for again, not followed to the same error
		{
			CHECK(ps5.now().state == TaskState::Error);
			CHECK_EQ(ps5.now().message, std::string("not enough space"));
			CHECK_EQ(ps5.installer.installCalls.load(), 1);
			ps5.installer.whenAsked = [&ps5]() {
				if(ps5.installer.installCalls == 2)
					ps5.installer.errorText.clear();
			};
			CHECK(ps5.queue->retry(ps5.id));
			CHECK(ps5.ends());
		}
		if(how == NotListed) // it may have ended, and the console been restarted since: asked for again only by the person
		{
			CHECK(ps5.now().state == TaskState::Error);
			CHECK(ps5.now().message.find("does not list this install") != std::string::npos);
			CHECK_EQ(ps5.installer.installCalls.load(), 1);
			CHECK(ps5.leftover() == Leftover::Handed);
			CHECK(ps5.copyKept());
			CHECK(ps5.queue->retry(ps5.id));
			CHECK(ps5.ends());
		}
		CHECK(ps5.now().installed());
		CHECK(!ps5.copyKept());
		CHECK_EQ(ps5.installer.installCalls.load(), how == StillListed ? 1 : 2);
	}
}

ORBISLINK_TEST(closing_the_app_as_an_install_ends_still_deletes_a_ps5s_copy)
{
	enum { BeforeTheDelete, DuringTheDelete, HandedOverFromThePc, NoAnswer, Ps4 };
	for(const int how : { BeforeTheDelete, DuringTheDelete, HandedOverFromThePc, NoAnswer, Ps4 })
	{
		std::atomic<bool> tested { false };
		SentToPs5 ps5;
		std::future<void> closing;
		const auto close = [&]() {
			if(closing.valid())
				return;
			closing = std::async(std::launch::async, [&]() { ps5.queue->stop(); });
			CHECK(waitFor([&]() { return !ps5.queue->running(); }));
			std::this_thread::sleep_for(std::chrono::milliseconds(100)); // and whatever it has under way told to end
		};
		ps5.installer.stepBytes = 1 << 20; // it ended by the first time it is asked
		ps5.installer.ps5 = how != Ps4;
		ps5.installer.refusesPaths = how == HandedOverFromThePc;
		if(how == HandedOverFromThePc)
			ps5.installer.whenAsked = [&]() {
				if(ps5.installer.lastUrls.at(0).front() == '/')
					return;
				CHECK_EQ(HttpClient(4000).get(ps5.installer.lastUrls.at(0)).status, 200);
				ps5.installer.handsOver = true;
			};
		else if(how != DuringTheDelete && how != NoAnswer)
			ps5.installer.whenAsked = close;
		if(how == DuringTheDelete || how == HandedOverFromThePc || how == NoAnswer)
		{
			test::FakeFtpServer::Faults faults;
			faults.instead = [&](const std::string &line) -> std::string {
				if(line.rfind("DELE ", 0) != 0)
					return "";
				close();
				return how == NoAnswer && !waitFor([&]() { return tested.load(); }, 20000) ? "close" : "";
			};
			ps5.console.setFaults(faults);
		}
		ps5.queue->start();
		CHECK(waitFor([&]() { return !ps5.queue->running(); }));
		const auto asked = std::chrono::steady_clock::now();
		ps5.queue->stop();
		CHECK(std::chrono::steady_clock::now() - asked < std::chrono::seconds(10)); // a console that went quiet keeps nothing open
		const bool kept = ps5.copyKept();
		const QueueTask task = ps5.now();
		tested = true;
		closing.get();
		CHECK(task.state == TaskState::Completed);
		CHECK_EQ(kept, how == NoAnswer || how == Ps4);
		CHECK_EQ(task.message.find("Copy deleted") != std::string::npos, how == BeforeTheDelete || how == DuringTheDelete);
		CHECK_EQ(task.message.find("could not delete") != std::string::npos, how == NoAnswer || how == Ps4);
	}
}

ORBISLINK_TEST(a_console_install_nothing_reports_on_ends_with_a_word)
{
	PkgOptions options = gameOptions("CUSA00018", "Quiet Install");
	const std::string local = writeTempFile("quiet-game.pkg", buildPkg(options));
	const PkgInfo info = PkgInspector().inspect(local);

	FakeInstaller installer;
	installer.onlyStarts.store(true);
	InstallQueue::Dependencies deps;
	deps.installer = &installer;
	InstallQueue queue(deps, Settings {}, fastTuning());
	const std::string id = queue.enqueueConsoleInstall("/data/OrbisLinkFPKG/quiet.pkg", info);
	queue.start();
	CHECK(waitFor([&]() {
		QueueTask task;
		return queue.task(id, &task) && task.isTerminal();
	}));
	queue.stop();

	QueueTask task;
	CHECK(queue.task(id, &task));
	CHECK(task.state == TaskState::Completed);
	CHECK(!task.installed()); // the console may still be installing it
	CHECK(task.message.find("notifications") != std::string::npos);
	removeTempFile(local);
}

ORBISLINK_TEST(skips_installed_title_when_the_policy_says_so)
{
	PkgFile game("existing-game.pkg", gameOptions("CUSA00013", "Existing Game"));

	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = "127.0.0.1";
	config.port = 0;
	config.autoSelectPort = false;
	CHECK(server.start(config, nullptr));

	FakeInstaller installer;
	installer.alreadyInstalled.store(true);
	installer.totalBytes.store(fileSize(game.path));

	InstallQueue::Dependencies deps;
	deps.httpServer = &server;
	deps.installer = &installer;
	Settings settings;
	settings.checkAlreadyInstalled = true;

	InstallQueue queue(deps, settings, fastTuning());
	queue.setExistingPolicyResolver([](const QueueTask &) { return ExistingPolicy::Skip; });
	const std::string id = queue.enqueueOne(game.path, TransferMode::DirectInstall);
	queue.start();

	CHECK(waitFor([&]() {
		QueueTask task;
		return queue.task(id, &task) && task.state == TaskState::Cancelled;
	}));
	queue.stop();

	QueueTask task;
	CHECK(queue.task(id, &task));
	CHECK(task.message.find("Already on the console") != std::string::npos);
	CHECK_EQ(installer.installCalls.load(), 0);
	server.stop();
}

ORBISLINK_TEST(persistence_restores_interrupted_tasks_as_pending)
{
	PkgFile game("persist-game.pkg", gameOptions("CUSA00014", "Persisted Game"));
	PkgFile patch("persist-patch.pkg", patchOptions("CUSA00014", "Persisted Game"));

	InstallQueue original(InstallQueue::Dependencies {}, Settings {});
	original.enqueue({ game.path, patch.path }, TransferMode::DirectInstall);

	InstallQueue restored(InstallQueue::Dependencies {}, Settings {});
	CHECK(restored.fromJson(original.toJson()));
	const auto tasks = restored.tasks();
	CHECK_EQ(tasks.size(), static_cast<size_t>(2));
	CHECK(tasks[0].state == TaskState::Pending);
	CHECK_EQ(tasks[0].title, std::string("Persisted Game"));
	CHECK(tasks[0].category == PkgCategory::Game);
	CHECK_EQ(tasks[0].totalBytes, fileSize(game.path));
}

ORBISLINK_TEST(upload_keeps_the_name_chosen_for_the_console)
{
	// A name already taken on the console, sent under another one: the
	// choice survives saving and loading the queue.
	PkgFile game("rename-game.pkg", gameOptions("CUSA00015", "Renamed Game"));
	PkgFile other("rename-other.pkg", gameOptions("CUSA00016", "Other Game"));

	InstallQueue original(InstallQueue::Dependencies {}, Settings {});
	const std::vector<std::string> names { "rename-game-1.pkg", "" };
	original.enqueue({ game.path, other.path }, TransferMode::FtpUpload, nullptr, &names);

	InstallQueue restored(InstallQueue::Dependencies {}, Settings {});
	CHECK(restored.fromJson(original.toJson()));
	const auto tasks = restored.tasks();
	CHECK_EQ(tasks.size(), static_cast<size_t>(2));
	for(const QueueTask &task : tasks)
	{
		if(task.title == "Renamed Game")
			CHECK_EQ(task.remoteName, std::string("rename-game-1.pkg"));
		else
			CHECK(task.remoteName.empty());
	}
}

ORBISLINK_TEST(a_package_put_back_in_the_library_is_only_copied)
{
	// A converted disc from the console's library: its package goes back to
	// the disc's folder, installed or, when asked, only left there — even
	// with "install after upload" on — and that survives a restart.
	PkgFile kept("library-kept.pkg", gameOptions("CUSA00017", "Kept Game"));
	PkgFile installed("library-installed.pkg", gameOptions("CUSA00018", "Installed Game"));
	Settings settings;
	settings.installAfterUpload = true;
	InstallQueue original(InstallQueue::Dependencies {}, settings);
	const std::string folder = "/mnt/usb0/OrbisLinkFPKG/";
	CHECK(!original.enqueueUploadTo(kept.path, folder, false).empty());
	CHECK(!original.enqueueUploadTo(installed.path, folder, true).empty());

	InstallQueue restored(InstallQueue::Dependencies {}, settings);
	CHECK(restored.fromJson(original.toJson()));
	const auto tasks = restored.tasks();
	CHECK_EQ(tasks.size(), static_cast<size_t>(2));
	for(const QueueTask &task : tasks)
	{
		CHECK(task.mode == TransferMode::FtpUpload);
		CHECK_EQ(task.remoteDirectory, folder);
		const bool install = task.title == "Installed Game";
		CHECK(task.copyOnly == !install);
		CHECK(task.installAfter == install);
		CHECK(task.deleteAfterInstall == install);
	}
}

ORBISLINK_TEST(reorder_cancel_and_retry)
{
	PkgFile a("move-a.pkg", gameOptions("CUSA00021", "Game A"));
	PkgFile b("move-b.pkg", gameOptions("CUSA00022", "Game B"));

	InstallQueue queue(InstallQueue::Dependencies {}, Settings {});
	const auto ids = queue.enqueue({ a.path, b.path }, TransferMode::DirectInstall);
	CHECK_EQ(ids.size(), static_cast<size_t>(2));

	CHECK(queue.moveUp(ids[1]));
	std::string firstId = queue.tasks()[0].id;
	CHECK_EQ(firstId, ids[1]);
	CHECK(queue.moveDown(ids[1]));
	firstId = queue.tasks()[0].id;
	CHECK_EQ(firstId, ids[0]);

	CHECK(queue.cancel(ids[0]));
	CHECK_EQ(queue.tasks().size(), static_cast<size_t>(1));
	CHECK_EQ(queue.history().size(), static_cast<size_t>(1));
	const auto historyAfterCancel = queue.history();
	CHECK(historyAfterCancel[0].state == TaskState::Cancelled);

	CHECK(queue.retry(ids[0]));
	CHECK_EQ(queue.tasks().size(), static_cast<size_t>(2));
	QueueTask task;
	CHECK(queue.task(ids[0], &task));
	CHECK(task.state == TaskState::Pending);

	CHECK(queue.remove(ids[0]));
	CHECK_EQ(queue.tasks().size(), static_cast<size_t>(1));
}

namespace {

// Bytes `from` to `to` of a served file, as a console takes it: in parts. How many came.
size_t takePart(const std::string &url, int64_t from, int64_t to)
{
	const size_t host = url.find("//") + 2, colon = url.find(':', host), path = url.find('/', host);
	const socket_t client = ::socket(AF_INET, SOCK_STREAM, 0);
	sockaddr_in at {};
	at.sin_family = AF_INET;
	at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	at.sin_port = htons(static_cast<uint16_t>(std::stoi(url.substr(colon + 1, path - colon - 1))));
	std::string all;
	if(::connect(client, reinterpret_cast<const sockaddr *>(&at), sizeof(at)) == 0)
	{
		const std::string ask = "GET " + url.substr(path) + " HTTP/1.1\r\nHost: x\r\nConnection: close\r\nRange: bytes="
			+ std::to_string(from) + "-" + std::to_string(to) + "\r\n\r\n";
		::send(client, ask.data(), static_cast<int>(ask.size()), test::kFtpSendFlags);
		char part[4096];
		for(auto got = ::recv(client, part, sizeof(part), 0); got > 0; got = ::recv(client, part, sizeof(part), 0))
			all.append(part, static_cast<size_t>(got));
	}
	closeSocketHandle(client);
	const size_t body = all.find("\r\n\r\n");
	return all.find(" 206 ") == std::string::npos || body == std::string::npos ? 0 : all.size() - body - 4;
}

// A game installed from this PC on a PS4 that reports its progress.
struct ServedToPs4
{
	std::string local = writeTempFile("ps4-served.pkg", buildPkg(gameOptions("CUSA00022", "Served To A PS4")));
	FakeInstaller installer;
	LocalHttpServer server;
	std::unique_ptr<InstallQueue> queue;
	std::string id;

	explicit ServedToPs4(int stallTimeoutMs = 300)
	{
		installer.totalBytes = fileSize(local);
		installer.stepBytes = 0;
		LocalHttpServer::Config config;
		config.bindAddress = "127.0.0.1";
		config.port = 0;
		config.autoSelectPort = false;
		CHECK(server.start(config, nullptr));
		queue = open(stallTimeoutMs);
		id = queue->enqueueOne(local, TransferMode::DirectInstall);
	}
	~ServedToPs4()
	{
		queue->stop();
		server.stop();
		removeTempFile(local);
	}
	std::unique_ptr<InstallQueue> open(int stallTimeoutMs, FtpClient *ftp = nullptr)
	{
		InstallQueue::Tuning tuning = fastTuning();
		tuning.stallTimeoutMs = stallTimeoutMs;
		return open(tuning, ftp);
	}
	std::unique_ptr<InstallQueue> open(const InstallQueue::Tuning &tuning, FtpClient *ftp = nullptr)
	{
		InstallQueue::Dependencies deps;
		deps.installer = &installer;
		deps.httpServer = &server;
		deps.ftp = ftp;
		Settings settings;
		settings.checkAlreadyInstalled = false;
		return std::make_unique<InstallQueue>(deps, settings, tuning);
	}
	QueueTask now() const
	{
		QueueTask task;
		CHECK(queue->task(id, &task));
		return task;
	}
	bool asked() const { return waitFor([this]() { return installer.installCalls.load() == 1; }); }
	bool ends() const { return waitFor([this]() { return now().isTerminal(); }); }
	std::string url() const { return installer.lastUrls.at(0); }
};

} // namespace

// Remote Package Installer put aside while the console goes on downloading: it stops answering, and the package is not taken from it.
ORBISLINK_TEST(a_package_the_console_goes_on_taking_is_served_though_the_installer_says_nothing)
{
	ServedToPs4 ps4;
	ps4.queue->start();
	CHECK(ps4.asked());
	const int64_t size = fileSize(ps4.local), step = size / 12;
	ps4.installer.available = false;
	for(int64_t from = 0; from < size; from += step)
	{
		const int64_t to = std::min(size, from + step) - 1;
		CHECK_EQ(takePart(ps4.url(), from, to), static_cast<size_t>(to - from + 1));
		CHECK(!ps4.queue->paused());
		std::this_thread::sleep_for(std::chrono::milliseconds(120)); // six questions without an answer
	}
	CHECK(ps4.ends());
	CHECK(ps4.now().state == TaskState::Completed);
	CHECK(!ps4.now().installed()); // nobody said so
	CHECK_EQ(ps4.installer.installCalls.load(), 1);

	// And once it takes nothing more either, the queue waits for the installer.
	ServedToPs4 other;
	other.queue->start();
	CHECK(other.asked());
	CHECK_EQ(takePart(other.url(), 0, 99), static_cast<size_t>(100));
	other.installer.available = false;
	CHECK(waitFor([&]() { return other.queue->waitingForService(); }));
}

// This PC's address changes while a PS4 is being asked: it is asked again with the new one, and not with one that is gone.
ORBISLINK_TEST(an_install_asked_for_as_the_address_changes_is_asked_for_at_the_new_one)
{
	for(const bool moves : { true, false })
	{
		std::atomic<bool> served { true };
		ServedToPs4 ps4;
		ps4.installer.unanswered = [&]() {
			if(!moves)
				return;
			ps4.server.stop();
			LocalHttpServer::Config config;
			config.bindAddress = "127.0.0.1"; // the port stands for the address here: a Mac has no second one
			config.port = 0;
			config.autoSelectPort = false;
			served = ps4.server.start(config, nullptr); // on the queue's thread: nothing is checked in it
		};
		ps4.queue->start();
		if(moves)
		{
			const bool asked = ps4.asked();
			CHECK(served);
			CHECK(asked);
			CHECK_EQ(ps4.installer.asked.size(), static_cast<size_t>(2));
			CHECK(ps4.installer.asked[0] != ps4.installer.asked[1]);
			CHECK_EQ(takePart(ps4.url(), 0, 99), static_cast<size_t>(100));
		}
		else // it waits for the installer, as ever
			CHECK(waitFor([&]() { return ps4.queue->waitingForService(); }) && ps4.installer.asked.size() == 1);
	}
}

// Paused on the console, or given up on here: the PC stays for it a while, and not for ever.
ORBISLINK_TEST(a_package_the_console_left_alone_needs_the_pc_no_more)
{
	for(const bool mute : { false, true })
	{
		ServedToPs4 ps4(mute ? 20 : 60000); // the first is still being followed, the other has ended with an error
		ps4.installer.onlyStarts = mute;
		InstallQueue::Tuning tuning = fastTuning();
		tuning.stallTimeoutMs = mute ? 20 : 60000;
		tuning.forgottenMs = 1500;
		ps4.queue = ps4.open(tuning);
		ps4.id = ps4.queue->enqueueOne(ps4.local, TransferMode::DirectInstall);
		ps4.queue->start();
		CHECK(ps4.asked());
		CHECK_EQ(takePart(ps4.url(), 0, 99), static_cast<size_t>(100));
		if(mute)
		{
			CHECK(ps4.ends() && ps4.now().state == TaskState::Error);
			CHECK_EQ(takePart(ps4.url(), 0, 99), static_cast<size_t>(100)); // counted from here, on a slow machine too
		}
		CHECK_EQ(ps4.queue->needThisPc().size(), static_cast<size_t>(1));
		CHECK(waitFor([&]() { return ps4.queue->needThisPc().empty(); }));
		CHECK_EQ(ps4.now().isTerminal(), mute);
		CHECK_EQ(takePart(ps4.url(), 100, 199), static_cast<size_t>(100)); // it was there all the same, and counts again
		CHECK_EQ(ps4.queue->needThisPc().size(), static_cast<size_t>(1));
	}
}

ORBISLINK_TEST(a_console_that_stops_in_the_middle_is_said_so_and_does_not_hold_the_queue_for_ever)
{
	ServedToPs4 ps4(100);
	ps4.queue->start();
	CHECK(ps4.asked());
	CHECK_EQ(takePart(ps4.url(), 0, 99), static_cast<size_t>(100));
	const auto from = std::chrono::steady_clock::now();
	CHECK(waitFor([&]() { return ps4.now().message.find("stopped downloading") != std::string::npos; }));
	CHECK(ps4.now().state == TaskState::Installing); // it may have been paused there: it is waited for a good while
	// It goes on: nothing more is said.
	CHECK_EQ(takePart(ps4.url(), 100, 199), static_cast<size_t>(100));
	CHECK(waitFor([&]() { return ps4.now().message.empty(); }));
	CHECK(ps4.ends());
	CHECK(std::chrono::steady_clock::now() - from > std::chrono::milliseconds(3000));
	CHECK(ps4.now().state == TaskState::Error);
	CHECK(ps4.now().message.find("stopped downloading") != std::string::npos);
	CHECK_EQ(ps4.installer.stopCalls.load(), 0);
	// It may still go on there: the package is there for it until it is asked for again.
	CHECK_EQ(takePart(ps4.url(), 200, 299), static_cast<size_t>(100));
	CHECK(ps4.queue->needThisPc().size() == 1 && ps4.queue->needThisPc()[0].id == ps4.id);
	const std::string first = ps4.url();
	CHECK(ps4.queue->retry(ps4.id));
	CHECK(waitFor([&]() { return ps4.installer.installCalls.load() == 2; }));
	CHECK_EQ(takePart(first, 0, 99), static_cast<size_t>(0));

	// The same for an installer that never says how it goes.
	ServedToPs4 mute(100);
	mute.installer.onlyStarts = true;
	mute.queue->start();
	CHECK(mute.asked());
	CHECK_EQ(takePart(mute.url(), 0, 99), static_cast<size_t>(100));
	CHECK(mute.ends());
	CHECK(mute.now().state == TaskState::Error);
	CHECK_EQ(takePart(mute.url(), 100, 199), static_cast<size_t>(100));
}

// It has it all, counted its own way (1% more), and installs it; or it read the beginning and makes room for it. Neither stopped.
ORBISLINK_TEST(a_console_that_installs_or_prepares_for_long_is_not_said_to_have_stopped)
{
	for(const bool prepares : { false, true })
	{
		ServedToPs4 ps4(50);
		ps4.queue->start();
		CHECK(ps4.asked());
		const int64_t size = fileSize(ps4.local);
		ps4.installer.saysTotal = size + size / 100;
		ps4.installer.says = prepares ? 0 : size - size / 200;
		const int64_t part = prepares ? 100 : size;
		CHECK_EQ(takePart(ps4.url(), 0, part - 1), static_cast<size_t>(part));
		for(int i = 1; i <= 25; ++i) // 50 times 50 ms: more than the ten minutes of the app
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
			if(prepares)
				ps4.installer.preparing = i;
			CHECK(!ps4.now().isTerminal() && (prepares || ps4.now().message.empty()));
		}
		ps4.installer.says = ps4.installer.saysTotal.load();
		CHECK(ps4.ends());
		CHECK(ps4.now().state == TaskState::Completed);
	}
}

ORBISLINK_TEST(a_console_slow_to_ask_for_its_first_byte_is_waited_for)
{
	ServedToPs4 ps4;
	ps4.queue->start();
	CHECK(ps4.asked());
	std::this_thread::sleep_for(std::chrono::milliseconds(900)); // three times what it was given
	CHECK(!ps4.now().isTerminal());
	CHECK_EQ(takePart(ps4.url(), 0, 99), static_cast<size_t>(100));
	ps4.installer.stepBytes = 1 << 20;
	CHECK(ps4.ends());
	CHECK(ps4.now().installed());
}

ORBISLINK_TEST(cancelling_what_the_console_could_not_be_told_of_says_so)
{
	for(const bool told : { true, false })
	{
		ServedToPs4 ps4;
		ps4.queue->start();
		CHECK(ps4.asked());
		CHECK_EQ(takePart(ps4.url(), 0, 99), static_cast<size_t>(100));
		if(!told)
			ps4.installer.stopRefused = true;
		CHECK(ps4.queue->cancel(ps4.id));
		CHECK(ps4.ends());
		CHECK(ps4.now().state == TaskState::Cancelled);
		CHECK_EQ(ps4.now().message.find("could not be told") != std::string::npos, !told);
		CHECK_EQ(takePart(ps4.url(), 0, 99), static_cast<size_t>(0));
	}
}

// Its console's address changed while the installer was being asked: the queue made again for it offers the package once.
ORBISLINK_TEST(a_queue_made_again_while_its_installer_was_asked_offers_the_package_once)
{
	ServedToPs4 ps4;
	std::atomic<bool> asking { false };
	ps4.installer.cancels = [&]() {
		asking = true;
		waitFor([&]() { return !ps4.queue->running(); });
	};
	ps4.queue->start();
	CHECK(waitFor([&]() { return asking.load(); }));
	ps4.queue->stop();
	CHECK_EQ(ps4.server.allStats().size(), static_cast<size_t>(1));
	ps4.installer.cancels = nullptr;
	auto again = ps4.open(300);
	CHECK(again->fromJson(ps4.queue->toJson(true)));
	ps4.queue = std::move(again);
	ps4.queue->start();
	CHECK(ps4.asked());
	CHECK_EQ(ps4.server.allStats().size(), static_cast<size_t>(1));
	ps4.installer.stepBytes = 1 << 20;
	CHECK(ps4.ends());
	CHECK(ps4.server.allStats().empty());
}

// Stopped in the middle of an install, a queue has none under way: the other consoles' would wait for it for ever.
// Taken over from another queue, and it ends (or goes) before it is offered again: the address of before goes with it.
ORBISLINK_TEST(a_job_taken_over_leaves_no_address_behind)
{
	for(const bool removed : { false, true })
	{
		ServedToPs4 ps4;
		std::atomic<bool> asking { false };
		ps4.installer.cancels = [&]() { asking = true; waitFor([&]() { return !ps4.queue->running(); }); };
		ps4.queue->start();
		CHECK(waitFor([&]() { return asking.load(); }));
		ps4.queue->stop();
		ps4.installer.cancels = nullptr;
		CHECK_EQ(ps4.server.allStats().size(), static_cast<size_t>(1));
		InstallQueue::Dependencies deps;
		deps.installer = &ps4.installer;
		deps.httpServer = &ps4.server;
		Settings settings;
		settings.checkAlreadyInstalled = true;
		auto again = std::make_unique<InstallQueue>(deps, settings, fastTuning());
		CHECK(again->fromJson(ps4.queue->toJson(true)));
		ps4.queue = std::move(again);
		ps4.installer.alreadyInstalled = true;
		ps4.queue->setExistingPolicyResolver([](const QueueTask &) { return ExistingPolicy::Skip; });
		if(removed)
			CHECK(ps4.queue->remove(ps4.id));
		else
		{
			ps4.queue->start();
			CHECK(ps4.ends());
		}
		CHECK(ps4.server.allStats().empty());
	}
}

ORBISLINK_TEST(a_stopped_queue_holds_no_install)
{
	ServedToPs4 ps4;
	ps4.queue->start();
	CHECK(ps4.asked());
	CHECK(ps4.queue->holdInstalls(true));
	ps4.queue->stop();
	CHECK(!ps4.queue->holdInstalls(true));
}

ORBISLINK_TEST(cancelled_as_the_install_ends_its_copy_on_the_console_goes_all_the_same)
{
	test::FakeFtpServer console;
	CHECK(console.start());
	const std::string there = "/data/orbislink/staging/own/job/game.pkg";
	console.makeFolder("/data/orbislink/staging/own/job");
	console.putFile(there, "copy");
	FtpClient::Config at;
	at.host = "127.0.0.1";
	at.port = console.port();
	FtpClient ftp(at);
	ServedToPs4 ps4;
	ps4.queue = ps4.open(300, &ftp);
	const auto ids = ps4.queue->enqueue({ ps4.local }, TransferMode::DirectInstall, nullptr, nullptr,
		[&](QueueTask &task) { task.cleanupRemotePath = there; });
	ps4.id = ids.at(0);
	ps4.installer.stepBytes = 1 << 20;
	ps4.installer.whenAsked = [&]() { ps4.queue->cancel(ps4.id); };
	ps4.queue->start();
	CHECK(ps4.ends());
	CHECK(ps4.now().installed());
	CHECK(console.file(there).empty());
}

// The console went to rest: what is left does not fail one after the other.
ORBISLINK_TEST(uploads_wait_for_a_console_that_is_gone)
{
	const std::string first = writeTempFile("rest-1.bin", std::vector<uint8_t>(300000, 'a')),
		second = writeTempFile("rest-2.bin", std::vector<uint8_t>(1000, 'b'));
	auto console = std::make_unique<test::FakeFtpServer>();
	CHECK(console->start());
	FtpClient::Config at;
	at.host = "127.0.0.1";
	at.port = console->port();
	at.connectTimeoutSeconds = 1;
	at.maxRetries = 0;
	FtpClient ftp(at);
	FakeInstaller installer;
	InstallQueue::Dependencies deps;
	deps.ftp = &ftp;
	deps.installer = &installer;
	InstallQueue queue(deps, Settings {}, fastTuning());
	const auto ids = queue.enqueue({ first, second }, TransferMode::FtpUpload);
	CHECK_EQ(ids.size(), static_cast<size_t>(2));
	const auto stateOf = [&](size_t n) {
		QueueTask task;
		CHECK(queue.task(ids[n], &task));
		return task;
	};
	test::FakeFtpServer::Faults slow;
	slow.blockDelayMs = 200;
	console->setFaults(slow);
	installer.available = false;
	CHECK(queue.needThisPc().empty());
	queue.start();
	CHECK(waitFor([&]() { return stateOf(0).doneBytes > 0; }));
	CHECK(queue.needThisPc().size() == 1 && queue.needThisPc()[0].id == ids[0]);
	console->stop();
	CHECK(waitFor([&]() { return queue.paused(); }));
	CHECK(waitFor([&]() { return queue.needThisPc().empty(); })); // the PC may sleep while it waits
	CHECK(queue.waitingForService() && queue.waitingForFtp());
	CHECK(stateOf(0).state == TaskState::Pending && stateOf(1).state == TaskState::Pending);
	CHECK(queue.pauseReason().find("does not answer") != std::string::npos);

	// Back, it goes on from there.
	auto back = std::make_unique<test::FakeFtpServer>();
	CHECK(back->start());
	at.port = back->port();
	ftp.setConfig(at);
	queue.resume();
	CHECK(!queue.waitingForFtp());
	CHECK(waitFor([&]() { return stateOf(0).isTerminal() && stateOf(1).isTerminal(); }));
	CHECK(stateOf(0).state == TaskState::Completed && stateOf(1).state == TaskState::Completed);

	// With its FTP alone off, what is sent waits and what installs from this PC goes on, unless it comes after a package that
	// installs once sent.
	back->stop();
	installer.available = true;
	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = "127.0.0.1";
	config.port = 0;
	config.autoSelectPort = false;
	CHECK(server.start(config, nullptr));
	const std::string game = writeTempFile("rest-game.pkg", buildPkg(gameOptions("CUSA00023", "Goes On")));
	installer.totalBytes = fileSize(game);
	deps.httpServer = &server;
	for(const bool after : { false, true })
	{
		Settings settings;
		settings.installAfterUpload = after;
		InstallQueue other(deps, settings, fastTuning());
		const std::string sent = other.enqueueOne(after ? game : second, TransferMode::FtpUpload),
			installed = other.enqueueOne(game, TransferMode::DirectInstall);
		other.start();
		CHECK(waitFor([&]() { return other.waitingForFtp(); }));
		QueueTask task;
		CHECK_EQ(waitFor([&]() { return other.task(installed, &task) && task.isTerminal(); }, after ? 1500 : 8000), !after);
		CHECK(task.state == (after ? TaskState::Pending : TaskState::Completed));
		CHECK(other.waitingForFtp() && other.task(sent, &task) && task.state == TaskState::Pending);
		if(after)
			CHECK(other.cancel(sent) && waitFor([&]() { return other.task(installed, &task) && task.isTerminal(); }));
		other.stop();
	}
	server.stop();
	queue.stop();
	removeTempFile(game);
	removeTempFile(first);
	removeTempFile(second);
}

// It goes to rest time after time, and each time the upload gets further: it is not given up on.
ORBISLINK_TEST(an_upload_that_gets_further_each_time_is_not_given_up_on)
{
	test::FakeFtpServer console;
	test::FakeFtpServer::Faults slow;
	slow.blockDelayMs = 1; // 4 KB each
	console.setFaults(slow);
	CHECK(console.start());
	FtpClient::Config at;
	at.host = "127.0.0.1";
	at.port = console.port();
	at.connectTimeoutSeconds = 1;
	at.maxRetries = 0;
	FtpClient ftp(at);
	FakeInstaller installer;
	InstallQueue::Dependencies deps;
	deps.ftp = &ftp;
	deps.installer = &installer;
	InstallQueue queue(deps, Settings {}, fastTuning());
	const std::string local = writeTempFile("rests.bin", std::vector<uint8_t>(24 << 20, 'a'));
	const std::string id = queue.enqueueOne(local, TransferMode::FtpUpload);
	queue.start();
	QueueTask task;
	for(int rest = 0; rest < 6; ++rest)
	{
		const int64_t had = console.received();
		CHECK(waitFor([&]() { return console.received() >= had + (512 << 10); }));
		console.stop();
		if(rest == 5)
			console.setFaults({}); // and the rest of it at once
		CHECK(waitFor([&]() { return queue.waitingForFtp(); }));
		CHECK(console.start());
		at.port = console.port();
		ftp.setConfig(at);
		queue.resume(true);
	}
	CHECK(waitFor([&]() { return queue.task(id, &task) && task.isTerminal(); }));
	CHECK(task.state == TaskState::Completed);
	queue.stop();
	removeTempFile(local);
}

// Cut half sent, and then the PS5 refuses paths: what was sent is not forgotten before it is deleted.
ORBISLINK_TEST(what_was_sent_to_a_ps5_that_refuses_paths_is_deleted_once_its_ftp_answers)
{
	FakeInstaller installer;
	installer.ps5 = true;
	installer.refusesPaths = true;
	LocalHttpServer server;
	LocalHttpServer::Config config;
	config.bindAddress = "127.0.0.1";
	config.port = 0;
	config.autoSelectPort = false;
	CHECK(server.start(config, nullptr));
	test::FakeFtpServer console;
	CHECK(console.start());
	FtpClient::Config at;
	at.host = "127.0.0.1";
	at.port = console.port();
	at.connectTimeoutSeconds = 1;
	at.maxRetries = 0;
	FtpClient ftp(at);
	InstallQueue::Dependencies deps;
	deps.installer = &installer;
	deps.httpServer = &server;
	deps.ftp = &ftp;
	Settings settings;
	settings.consoleAddress = "192.0.2.40";
	settings.installAfterUpload = settings.deleteFromConsoleAfterInstall = true;
	InstallQueue queue(deps, settings, fastTuning());
	std::vector<uint8_t> bytes = buildPkg(gameOptions("CUSA00033", "Cut"));
	bytes.resize(4 << 20);
	const std::string file = writeTempFile("cut-ps5.pkg", bytes), other = writeTempFile("refused-ps5.pkg", buildPkg(gameOptions("CUSA00034", "Refused")));
	const std::string id = queue.enqueueOne(file, TransferMode::FtpUpload);
	test::FakeFtpServer::Faults slow;
	slow.blockDelayMs = 5;
	console.setFaults(slow);
	queue.start();
	CHECK(waitFor([&]() { return console.received() > (256 << 10); }));
	console.stop();
	CHECK(waitFor([&]() { return queue.waitingForFtp(); }));
	CHECK(!console.under("/data/orbislink/staging").empty());
	// Another of its packages is refused by path meanwhile.
	{
		InstallQueue refused(deps, settings, fastTuning());
		refused.enqueueConsoleInstall("/data/pkg/there.pkg", PkgInspector().inspect(other));
		refused.start();
		CHECK(waitFor([&]() { return !refused.history().empty(); }));
		refused.stop();
	}
	queue.resume(true); // and its FTP is still away
	QueueTask task;
	CHECK(waitFor([&]() { return queue.waitingForFtp() && queue.task(id, &task) && task.state == TaskState::Pending; }));
	CHECK(!task.sending.empty());
	console.setFaults({});
	CHECK(console.start());
	at.port = console.port();
	ftp.setConfig(at);
	queue.resume(true);
	CHECK(waitFor([&]() { return queue.task(id, &task) && task.mode == TransferMode::DirectInstall; }));
	CHECK(console.under("/data/orbislink/staging").empty());
	queue.stop();
	server.stop();
	removeTempFile(file);
	removeTempFile(other);
}

// The console goes with the old file already aside: the wait keeps that, and the new one ends in its place.
ORBISLINK_TEST(a_replacement_cut_by_a_console_that_is_gone_ends_once_it_is_back)
{
	test::FakeFtpServer console;
	const std::string local = writeTempFile("rest.txt", std::vector<uint8_t>(3, 'n')), there = "/data/pkg/" + baseName(local).substr(1); // hidden here, not there
	console.makeFolder("/data/pkg");
	console.putFile(there, "old");
	const std::string aside = there + ".orbislink-" + installationId() + "-old";
	std::atomic<bool> gone { false };
	test::FakeFtpServer::Faults faults;
	faults.noRenameOver = true;
	faults.instead = [&](const std::string &) {
		gone = gone || console.hasFile(aside);
		return std::string(gone ? "close" : "");
	};
	console.setFaults(faults);
	CHECK(console.start());
	FtpClient::Config at;
	at.host = "127.0.0.1";
	at.port = console.port();
	at.maxRetries = 1;
	FtpClient ftp(at);
	FakeInstaller installer;
	installer.available = false;
	InstallQueue::Dependencies deps;
	deps.ftp = &ftp;
	deps.installer = &installer;
	InstallQueue queue(deps, Settings {}, fastTuning());
	const auto ids = queue.enqueue({ local }, TransferMode::FtpUpload, nullptr, nullptr,
		[](QueueTask &task) { task.remoteDirectory = "/data/pkg"; task.replaces = true; });
	queue.start();
	CHECK(waitFor([&]() { return queue.waitingForFtp(); }, 20000));
	CHECK(!console.hasFile(there) && console.file(aside) == "old");
	console.setFaults({});
	queue.resume();
	QueueTask task;
	CHECK(waitFor([&]() { return queue.task(ids.at(0), &task) && task.isTerminal(); }));
	CHECK(task.state == TaskState::Completed);
	CHECK_EQ(console.file(there), std::string("nnn"));
	CHECK(console.file(aside) == "old" && task.message.find(aside) != std::string::npos); // kept, and said
	CHECK(console.under("/data/orbislink/staging").empty());
	queue.stop();
	removeTempFile(local);
}

// An FTP that is there and refuses is an answer, and one that is there and never gets further has three tries: the next one has its turn.
ORBISLINK_TEST(an_upload_that_gets_no_further_ends_and_the_next_has_its_turn)
{
	for(const bool refuses : { true, false })
	{
		test::FakeFtpServer console;
		test::FakeFtpServer::Faults faults;
		faults.instead = [&](const std::string &line) {
			return std::string(!refuses ? "close" : line.rfind("PASS", 0) == 0 ? "530 Not logged in." : "");
		};
		console.setFaults(faults);
		CHECK(console.start());
		FtpClient::Config at;
		at.host = "127.0.0.1";
		at.port = console.port();
		at.maxRetries = 0;
		FtpClient ftp(at);
		FakeInstaller installer;
		installer.available = false;
		InstallQueue::Dependencies deps;
		deps.ftp = &ftp;
		deps.installer = &installer;
		InstallQueue queue(deps, Settings {}, fastTuning());
		const std::string local = writeTempFile("no-further.bin", std::vector<uint8_t>(1000, 'a'));
		const std::string id = queue.enqueueOne(local, TransferMode::FtpUpload);
		queue.start();
		QueueTask task;
		int waits = 0;
		const auto ended = [&]() { return queue.task(id, &task) && task.isTerminal(); };
		for(int i = 0; !refuses && i < 5; ++i) // the person's own tries are not counted
		{
			CHECK(waitFor([&]() { return queue.waitingForFtp(); }));
			queue.resume();
		}
		for(; waitFor([&]() { return queue.waitingForFtp() || ended(); }) && !ended() && waits < 9; ++waits)
			queue.resume(true); // it answers, as far as can be seen
		CHECK_EQ(waits, refuses ? 0 : 3);
		CHECK(task.state == TaskState::Error);
		CHECK(!queue.paused());
		queue.stop();
		removeTempFile(local);
	}
}

TEST_MAIN()
