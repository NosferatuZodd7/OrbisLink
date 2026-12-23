// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Uploads into the folders ShadowMountPlus scans, through the queue and a
// real FtpClient against an FTP server in memory: an image goes up under a
// staging name and is renamed into place, a game folder is put in place
// whole, nothing already there is written over (even when the server has no
// SIZE), a retry goes on from the bytes its own staging file holds, a
// cancel leaves nothing behind, a full disk is an error, not progress, a
// cut the console cannot answer about at once still counts as headway, and
// what a stopped upload left in staging is found and deleted alone.
#include "fake_ftp_server.h"
#include "orbislink/ftp/ftp_client.h"
#include "orbislink/queue/install_queue.h"
#include "test_fixtures.h"
#include "test_support.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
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
		const std::string staged = "/data/orbislink/staging/f00d/Jogo";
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
	const std::string staging = "/data/orbislink/staging/" + id + "/Jogo.ffpkg.orbislink-part";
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

// What an upload stopped for good leaves in staging is found and deleted,
// and nothing else is: not a part a queued task keeps for Retry, not
// another file there, not a game folder's staging, not a file elsewhere.
ORBISLINK_TEST(leftover_staging_parts_are_found_and_only_they_are_deleted)
{
	Rig rig;
	test::FakeFtpServer::Faults full;
	full.fullAfter = 1000;
	rig.server.setFaults(full);
	const std::string id = rig.send(writeLocal(rig.local / "Jogo.ffpkg", bytesOf(5000, 'k')));
	CHECK(rig.ended(id).state == TaskState::Error);
	rig.server.setFaults({});
	const std::string kept = "/data/orbislink/staging/" + id + "/Jogo.ffpkg.orbislink-part";
	CHECK(rig.server.hasFile(kept));

	const std::string staging = "/data/orbislink/staging";
	rig.server.makeFolder(staging + "/aaaa1111");
	rig.server.putFile(staging + "/aaaa1111/Outro.exfat.orbislink-part", "x");
	rig.server.putFile(staging + "/aaaa1111/notas.txt", "keep");
	rig.server.makeFolder(staging + "/bbbb2222");
	rig.server.putFile(staging + "/bbbb2222/Terceiro.ffpkg.orbislink-part", "y");
	rig.server.makeFolder(staging + "/cafe0000/Jogo/sce_sys");
	rig.server.putFile(staging + "/cafe0000/Jogo/eboot.bin", "g");
	rig.server.putFile(staging + "/cafe0000/Jogo/sce_sys/param.json.orbislink-part", "p");
	rig.server.putFile("/data/homebrew/Quarto.ffpkg.orbislink-part", "z");

	std::set<std::string> owners;
	for(const auto &list : { rig.queue->tasks(), rig.queue->history() })
		for(const QueueTask &task : list)
			owners.insert(task.id);
	std::vector<std::string> found;
	for(const FtpEntry &entry : leftoverImageStaging(*rig.ftp, { "/data/homebrew" }, owners))
		found.push_back(entry.path);
	std::sort(found.begin(), found.end());
	CHECK_EQ(found.size(), size_t(2));
	CHECK_EQ(found[0], staging + "/aaaa1111/Outro.exfat.orbislink-part");
	CHECK_EQ(found[1], staging + "/bbbb2222/Terceiro.ffpkg.orbislink-part");

	for(const std::string &path : { kept, staging + "/aaaa1111/notas.txt", staging + "/cafe0000/Jogo/eboot.bin",
			 staging + "/cafe0000/Jogo/sce_sys/param.json.orbislink-part", std::string("/data/homebrew/Quarto.ffpkg.orbislink-part"),
			 staging + "/aaaa1111/../bbbb2222/Terceiro.ffpkg.orbislink-part" })
		CHECK(!removeLeftoverImageStaging(*rig.ftp, path, owners).ok);
	for(const std::string &path : found)
		CHECK(removeLeftoverImageStaging(*rig.ftp, path, owners).ok);
	CHECK(!rig.server.hasFile(found[0]));
	CHECK(!rig.server.hasFile(found[1]));
	// Its owner's folder goes once empty, and only then.
	CHECK(!rig.server.hasFolder(staging + "/bbbb2222"));
	CHECK(rig.server.hasFolder(staging + "/aaaa1111"));
	for(const std::string &path : { kept, staging + "/aaaa1111/notas.txt", staging + "/cafe0000/Jogo/eboot.bin",
			 staging + "/cafe0000/Jogo/sce_sys/param.json.orbislink-part", std::string("/data/homebrew/Quarto.ffpkg.orbislink-part") })
		CHECK(rig.server.hasFile(path));

	// Taken off the queue, the failed upload's part is a leftover too.
	CHECK(leftoverImageStaging(*rig.ftp, { "/data/homebrew" }, {}).size() == 1);
}

// A full disk on the console: the bytes the socket took are not progress.
ORBISLINK_TEST(a_full_disk_is_an_error_and_not_progress)
{
	const std::filesystem::path local = std::filesystem::path(".orbislink-test-full") / "Jogo.ffpkg";
	struct Case
	{
		size_t size;    // fits in the socket buffers (the 552 is read), or not (the data connection drops)
		bool noSize;
	};
	for(const Case &c : { Case { 1500u << 10, false }, Case { 16u << 20, false }, Case { 16u << 20, true } })
	{
		test::FakeFtpServer server;
		server.start();
		server.makeFolder("/data");
		test::FakeFtpServer::Faults full;
		full.fullAfter = 1 << 20;
		full.noSize = c.noSize;
		server.setFaults(full);
		FtpClient::Config config;
		config.host = "127.0.0.1";
		config.port = server.port();
		config.maxRetries = 1; // short waits between tries
		FtpClient ftp(config);
		writeLocal(local, bytesOf(c.size, 'h'));
		int64_t most = 0;
		int64_t last = -1;
		const FtpResult result = ftp.upload(local.string(), "/data/Jogo.ffpkg", [&](int64_t done, int64_t) {
			most = std::max(most, done);
			last = done;
			return true;
		});
		CHECK(!result.ok);
		CHECK(most < static_cast<int64_t>(c.size));
		// Tries stop once the console's file stops growing (it used to go on for
		// 50 tries, each "making headway" with buffered bytes).
		CHECK(server.count("STOR") + server.count("APPE") <= 1 + config.maxRetries);
		if(c.size < (2u << 20))
		{
			CHECK(result.message.find("disk is full") != std::string::npos);
			CHECK_EQ(server.count("STOR") + server.count("APPE"), 1);
		}
		if(!c.noSize)
			CHECK_EQ(last, static_cast<int64_t>(1 << 20));
	}
	std::filesystem::remove_all(local.parent_path());
}

// A data connection cut over and over (flaky Wi-Fi), with the console not
// answering for a moment right after each cut: every try still made
// headway, so the upload goes on until it is whole.
ORBISLINK_TEST(a_cut_the_console_cannot_answer_about_yet_still_counts_as_headway)
{
	const std::filesystem::path local = std::filesystem::path(".orbislink-test-cut") / "Jogo.ffpkg";
	test::FakeFtpServer server;
	server.start();
	server.makeFolder("/data");
	test::FakeFtpServer::Faults cuts;
	cuts.dropEvery = 1536 << 10;
	cuts.busyAfterDrop = true;
	server.setFaults(cuts);
	FtpClient::Config config;
	config.host = "127.0.0.1";
	config.port = server.port();
	config.maxRetries = 1; // one try without headway ends it
	FtpClient ftp(config);
	const std::string image = bytesOf(5u << 20, 'c');
	writeLocal(local, image);
	const FtpResult result = ftp.upload(local.string(), "/data/Jogo.ffpkg", nullptr);
	CHECK(result.ok);
	CHECK(server.file("/data/Jogo.ffpkg") == image);
	CHECK_EQ(server.count("APPE"), 3);
	std::filesystem::remove_all(local.parent_path());
}

TEST_MAIN()
