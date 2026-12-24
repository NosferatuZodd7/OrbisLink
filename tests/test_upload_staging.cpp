// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Uploads into the folders ShadowMountPlus scans, through the queue and a
// real FtpClient against an FTP server in memory: an image goes up under a
// staging name and is renamed into place, a game folder is put in place
// whole, nothing already there is written over (even when the server has no
// SIZE), a retry goes on from the bytes its own staging file holds, and a
// cancel leaves nothing behind. And what two devices send at once, or an app
// that stops halfway, never costs the console a file.
#include "fake_ftp_server.h"
#include "orbislink/common/installation.h"
#include "orbislink/ftp/ftp_client.h"
#include "orbislink/queue/install_queue.h"
#include "test_fixtures.h"
#include "test_support.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <thread>

using namespace orbislink;
using namespace orbislink_test;

namespace {

std::string bytesOf(size_t size, char seed)
{
	std::string bytes(size, '\0');
	for(size_t i = 0; i < size; ++i)
		bytes[i] = static_cast<char>(seed + static_cast<char>(i * 7 % 251));
	return bytes;
}

std::string writeLocal(const std::filesystem::path &path, const std::string &bytes)
{
	std::filesystem::create_directories(path.parent_path());
	std::ofstream(path, std::ios::binary | std::ios::trunc) << bytes;
	return path.string();
}

struct Rig
{
	test::FakeFtpServer server;
	std::unique_ptr<FtpClient> ftp;
	std::unique_ptr<InstallQueue> queue;
	std::filesystem::path local = std::filesystem::path(".orbislink-test-staging");

	Rig()
	{
		std::filesystem::remove_all(local);
		server.start();
		server.makeFolder("/data/homebrew");
		FtpClient::Config config;
		config.host = "127.0.0.1";
		config.port = server.port();
		config.maxRetries = 1; // no waits between tries
		ftp = std::make_unique<FtpClient>(config);
		InstallQueue::Dependencies deps;
		deps.ftp = ftp.get();
		queue = std::make_unique<InstallQueue>(deps, Settings());
		queue->start();
	}
	~Rig()
	{
		queue->stop();
		server.stop();
		std::filesystem::remove_all(local);
	}

	// Whether everything queued has ended.
	bool drained(int ms = 60000)
	{
		const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
		while(!queue->tasks().empty() && std::chrono::steady_clock::now() < until)
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
		return queue->tasks().empty();
	}

	// The app closed and opened again: another queue, from what was saved.
	void reopen()
	{
		const std::string saved = queue->toJson();
		queue->stop();
		InstallQueue::Dependencies deps;
		deps.ftp = ftp.get();
		queue = std::make_unique<InstallQueue>(deps, Settings());
		CHECK(queue->fromJson(saved));
		queue->start();
	}

	std::string send(const std::string &path, const std::string &into = "/data/homebrew")
	{
		const auto ids = queue->enqueue({ path }, TransferMode::FtpUpload, nullptr, nullptr,
			[&into](QueueTask &task) { task.remoteDirectory = into; });
		return ids.empty() ? std::string() : ids.front();
	}

	// The task once it has ended (Pending when it did not in time).
	QueueTask ended(const std::string &id, int ms = 20000)
	{
		const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
		QueueTask task;
		while(std::chrono::steady_clock::now() < until)
		{
			for(const QueueTask &done : queue->history())
				if(done.id == id)
					return done;
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
		}
		task.state = TaskState::Pending;
		return task;
	}

	// A game folder as the app sends one: under staging, put in place whole.
	std::vector<std::string> sendFolder(const std::vector<std::pair<std::string, std::string>> &files)
	{
		std::vector<std::string> paths;
		std::map<std::string, std::string> inside;
		int64_t bytes = 0;
		for(const auto &[relative, content] : files)
		{
			const std::string path = writeLocal(local / "Jogo" / relative, content);
			paths.push_back(path);
			const size_t slash = relative.find_last_of('/');
			inside[path] = slash == std::string::npos ? std::string() : "/" + relative.substr(0, slash);
			bytes += static_cast<int64_t>(content.size());
		}
		const std::string staged = "/data/orbislink/staging/" + installationId() + "/f00d/Jogo";
		return queue->enqueue(paths, TransferMode::FtpUpload, nullptr, nullptr, [&](QueueTask &task) {
			task.remoteDirectory = staged + inside[task.localPath];
			task.stagedFolder = staged;
			task.finalFolder = "/data/homebrew/Jogo";
			task.folderFiles = static_cast<int64_t>(files.size());
			task.folderBytes = bytes;
		});
	}
};

} // namespace

ORBISLINK_TEST(an_image_is_staged_then_renamed_into_place)
{
	Rig rig;
	const std::string image = bytesOf(300000, 'a');
	const QueueTask task = rig.ended(rig.send(writeLocal(rig.local / "Jogo.ffpkg", image)));
	CHECK(task.state == TaskState::Completed);
	CHECK(task.message.find("not read back") != std::string::npos);
	CHECK(rig.server.file("/data/homebrew/Jogo.ffpkg") == image);
	// Sent under the staging name, its own folder gone afterwards.
	CHECK_EQ(rig.server.count("STOR Jogo.ffpkg.orbislink-part"), 1);
	CHECK(rig.server.under("/data/orbislink/staging").empty());
}

ORBISLINK_TEST(an_image_already_there_is_never_written_over_even_without_size)
{
	for(const bool noSize : { false, true })
	{
		Rig rig;
		test::FakeFtpServer::Faults faults;
		faults.noSize = noSize;
		rig.server.setFaults(faults);
		const std::string mine = bytesOf(1000, 'x');
		rig.server.putFile("/data/homebrew/Jogo.ffpkg", mine);
		const QueueTask task = rig.ended(rig.send(writeLocal(rig.local / "Jogo.ffpkg", bytesOf(5000, 'b'))));
		CHECK(task.state == TaskState::Error);
		CHECK(task.message.find("already there") != std::string::npos);
		CHECK(rig.server.file("/data/homebrew/Jogo.ffpkg") == mine);
		CHECK_EQ(rig.server.received(), 0);
		// And with the name free, a server without SIZE still takes it.
		const std::string other = bytesOf(5000, 'c');
		const QueueTask sent = rig.ended(rig.send(writeLocal(rig.local / "Outro.exfat", other)));
		CHECK(sent.state == TaskState::Completed);
		CHECK(rig.server.file("/data/homebrew/Outro.exfat") == other);
	}
}

ORBISLINK_TEST(a_retry_goes_on_from_its_own_staging_file)
{
	Rig rig;
	const std::string image = bytesOf(3u << 20, 'd');
	test::FakeFtpServer::Faults full;
	// Under 1 MiB short: bytes still in the socket buffers when the server
	// says full must not count as headway, or the client tries again for long.
	full.fullAfter = 2600000;
	rig.server.setFaults(full);
	const std::string id = rig.send(writeLocal(rig.local / "Jogo.ffpkg", image));
	const QueueTask failed = rig.ended(id);
	CHECK(failed.state == TaskState::Error);
	const std::string staging = "/data/orbislink/staging/" + installationId() + "/" + id + "/Jogo.ffpkg.orbislink-part";
	// Kept for Retry, and nothing where ShadowMountPlus looks.
	CHECK_EQ(rig.server.file(staging).size(), static_cast<size_t>(2600000));
	CHECK(!rig.server.hasFile("/data/homebrew/Jogo.ffpkg"));

	rig.server.setFaults({});
	const int64_t before = rig.server.received();
	const int appends = rig.server.count("APPE");
	CHECK(rig.queue->retry(id));
	const QueueTask again = rig.ended(id);
	CHECK(again.state == TaskState::Completed);
	CHECK(rig.server.file("/data/homebrew/Jogo.ffpkg") == image);
	// Only the part missing went again, appended to what was there.
	CHECK_EQ(rig.server.received() - before, static_cast<int64_t>(image.size()) - 2600000);
	CHECK(rig.server.count("APPE") > appends);
	CHECK(rig.server.under("/data/orbislink/staging").empty());
}

ORBISLINK_TEST(a_cancel_in_the_middle_of_a_file_leaves_nothing_behind)
{
	Rig rig;
	test::FakeFtpServer::Faults slow;
	slow.blockDelayMs = 5;
	rig.server.setFaults(slow);
	const std::string id = rig.send(writeLocal(rig.local / "Jogo.ffpkg", bytesOf(8u << 20, 'e')));
	const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
	QueueTask task;
	while(std::chrono::steady_clock::now() < until && !(rig.queue->task(id, &task) && task.doneBytes > 0))
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	CHECK(task.doneBytes > 0);
	CHECK(rig.queue->cancel(id));
	const QueueTask cancelled = rig.ended(id);
	CHECK(cancelled.state == TaskState::Cancelled);
	CHECK(!rig.server.hasFile("/data/homebrew/Jogo.ffpkg"));
	CHECK(rig.server.under("/data/orbislink/staging").empty());
}

// Two devices send files of one name to one place, in the same second.
ORBISLINK_TEST(a_file_that_got_there_first_is_not_written_over)
{
	for(const std::string name : { "notas.txt", "Jogo.ffpkg" })
	{
		Rig rig;
		const std::string there = "/data/homebrew/" + name;
		test::FakeFtpServer::Faults faults;
		faults.instead = [&](const std::string &line) {
			if(line.rfind("STOR", 0) == 0 || line.rfind("APPE", 0) == 0)
				rig.server.putFile(there, "the other device's");
			return std::string();
		};
		rig.server.setFaults(faults);
		const QueueTask task = rig.ended(rig.send(writeLocal(rig.local / name, bytesOf(300000, 'k'))));
		CHECK(task.state == TaskState::Error);
		CHECK(task.message.find("appeared there meanwhile") != std::string::npos);
		CHECK_EQ(rig.server.file(there), std::string("the other device's"));
		CHECK(rig.server.under("/data/orbislink/staging").empty());
	}
}

// One there from the start is replaced, as was asked, only once the new one is
// whole; on none of the drives, its own name is beside it.
ORBISLINK_TEST(a_file_is_replaced_only_once_the_new_one_is_whole)
{
	for(const std::string folder : { "/data/pkg", "/user/extra" })
		for(const bool refuses : { false, true })
		{
			Rig rig;
			rig.server.makeFolder(folder);
			rig.server.putFile(folder + "/notas.txt", "old");
			const std::string content = bytesOf(300000, 'm');
			test::FakeFtpServer::Faults faults;
			faults.noRenameOver = refuses;
			faults.fullAfter = 100000;
			rig.server.setFaults(faults);
			const std::string id = rig.send(writeLocal(rig.local / "notas.txt", content), folder);
			CHECK(rig.ended(id).state == TaskState::Error);
			CHECK_EQ(rig.server.file(folder + "/notas.txt"), std::string("old"));
			faults.fullAfter = -1;
			rig.server.setFaults(faults);
			CHECK(rig.queue->retry(id));
			CHECK(rig.ended(id).state == TaskState::Completed);
			CHECK(rig.server.file(folder + "/notas.txt") == content);
			CHECK_EQ(rig.server.under(folder).size(), static_cast<size_t>(1));
			CHECK(rig.server.under("/data/orbislink/staging").empty());
		}
}

// The connection goes at each command of a replacement, and the app stops
// there: what was in the file is still on the console, and the next one ends it.
ORBISLINK_TEST(a_replacement_cut_anywhere_loses_nothing)
{
	for(const bool refuses : { false, true })
		for(int cut = 0, commands = 1; cut < commands; ++cut)
		{
			Rig rig;
			const std::string path = "/data/pkg/autoload.txt", aside = path + ".orbislink-" + installationId() + "-old";
			rig.server.makeFolder("/data/pkg");
			rig.server.putFile(path, "old");
			int seen = 0;
			test::FakeFtpServer::Faults faults;
			faults.noRenameOver = refuses;
			faults.instead = [&](const std::string &) { return std::string(seen++ >= cut ? "close" : ""); };
			rig.server.setFaults(faults);
			const std::string local = writeLocal(rig.local / "autoload.txt", "new");
			if(rig.ftp->replaceFile(local, path).ok) // only the clean-up was left
				CHECK_EQ(rig.server.file(path), std::string("new"));
			CHECK(rig.server.file(path) == "old" || rig.server.file(path) == "new" || rig.server.file(aside) == "old");

			faults.instead = [&](const std::string &) { ++seen; return std::string(); };
			rig.server.setFaults(faults);
			const bool gone = !rig.server.hasFile(path);
			CHECK_EQ(rig.ftp->putBackAside(path), gone);
			CHECK(rig.server.hasFile(path));
			seen = 0;
			CHECK(rig.ftp->replaceFile(local, path).ok);
			commands = std::max(commands, seen);
			CHECK_EQ(rig.server.file(path), std::string("new"));
			CHECK_EQ(rig.server.under("/data/pkg").size(), static_cast<size_t>(1));
		}
}

ORBISLINK_TEST(a_game_folder_is_put_in_place_whole)
{
	Rig rig;
	const auto ids = rig.sendFolder(
		{ { "data.bin", bytesOf(200000, 'f') }, { "eboot.bin", bytesOf(3000, 'g') }, { "sce_sys/param.json", "{}" } });
	CHECK_EQ(ids.size(), static_cast<size_t>(3));
	QueueTask last;
	for(const std::string &id : ids)
		last = rig.ended(id);
	CHECK(last.state == TaskState::Completed);
	CHECK(last.message.find("folder put in place") != std::string::npos);
	CHECK(rig.server.file("/data/homebrew/Jogo/data.bin") == bytesOf(200000, 'f'));
	CHECK(rig.server.file("/data/homebrew/Jogo/eboot.bin") == bytesOf(3000, 'g'));
	CHECK(rig.server.file("/data/homebrew/Jogo/sce_sys/param.json") == "{}");
	CHECK(rig.server.under("/data/orbislink/staging").empty());
}

ORBISLINK_TEST(a_file_that_does_not_arrive_holds_back_eboot_and_param)
{
	Rig rig;
	test::FakeFtpServer::Faults refuse;
	refuse.refusedName = "data.bin";
	rig.server.setFaults(refuse);
	const auto ids = rig.sendFolder(
		{ { "data.bin", bytesOf(200000, 'f') }, { "eboot.bin", bytesOf(3000, 'g') }, { "sce_sys/param.json", "{}" } });
	for(const std::string &id : ids)
		CHECK(rig.ended(id).state == TaskState::Error);
	CHECK(rig.ended(ids[1]).message.find("Not sent") != std::string::npos);
	CHECK_EQ(rig.server.count("STOR eboot.bin"), 0);
	CHECK_EQ(rig.server.count("STOR param.json"), 0);
	CHECK(!rig.server.hasFolder("/data/homebrew/Jogo"));

	// Retry on one file sends the folder's missing ones, and puts it in place.
	rig.server.setFaults({});
	CHECK(rig.queue->retry(ids[0]));
	for(const std::string &id : ids)
		CHECK(rig.ended(id).state == TaskState::Completed);
	CHECK(rig.server.file("/data/homebrew/Jogo/sce_sys/param.json") == "{}");
	CHECK(rig.server.under("/data/orbislink/staging").empty());
}

ORBISLINK_TEST(a_big_folder_is_put_in_place_after_one_file_failed)
{
	// More files than the history keeps, tried again at once and after the app was closed.
	for(const bool reopened : { false, true })
	{
		Rig rig;
		std::vector<std::pair<std::string, std::string>> files;
		for(int i = 0; i < 160; ++i)
			files.emplace_back("f" + std::to_string(1000 + i) + ".dat", "abc");
		files.emplace_back("eboot.bin", "xy");
		files.emplace_back("sce_sys/param.json", "{}");
		test::FakeFtpServer::Faults refuse;
		refuse.refusedName = "f1005.dat";
		rig.server.setFaults(refuse);
		rig.sendFolder(files);
		CHECK(rig.drained());
		CHECK(!rig.server.hasFolder("/data/homebrew/Jogo"));

		rig.server.setFaults({});
		if(reopened)
			rig.reopen();
		CHECK(rig.queue->retry(rig.queue->history().front().id));
		CHECK(rig.drained());
		CHECK(rig.server.hasFolder("/data/homebrew/Jogo"));
		for(const auto &[relative, content] : files)
			CHECK(rig.server.file("/data/homebrew/Jogo/" + relative) == content);
		CHECK(rig.server.under("/data/orbislink/staging").empty());
		// Nothing left to recover: back to the usual length.
		CHECK_EQ(rig.queue->history().size(), static_cast<size_t>(100));
	}
}

ORBISLINK_TEST(a_game_folder_already_there_is_never_written_over)
{
	Rig rig;
	rig.server.makeFolder("/data/homebrew/Jogo");
	rig.server.putFile("/data/homebrew/Jogo/eboot.bin", "old");
	const auto ids = rig.sendFolder({ { "data.bin", bytesOf(2000, 'f') }, { "eboot.bin", bytesOf(3000, 'g') } });
	const QueueTask first = rig.ended(ids[0]);
	CHECK(first.state == TaskState::Error);
	CHECK(first.message.find("already there") != std::string::npos);
	CHECK(rig.ended(ids[1]).state == TaskState::Error);
	CHECK_EQ(rig.server.received(), 0);
	CHECK(rig.server.file("/data/homebrew/Jogo/eboot.bin") == "old");
}

#ifdef __linux__
// A file this small waits in the buffer until it is closed: the disk being full shows only then.
ORBISLINK_TEST(a_download_with_no_room_for_it_here_is_a_failure)
{
	test::FakeFtpServer server;
	CHECK(server.start());
	server.putFile("/small.json", "{}");
	FtpClient::Config config;
	config.host = "127.0.0.1";
	config.port = server.port();
	config.maxRetries = 1;
	FtpClient ftp(config);
	CHECK(!ftp.download("/small.json", "/dev/full").ok);
}
#endif

TEST_MAIN()
