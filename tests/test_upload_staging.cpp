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
#include "orbislink/common/util.h"
#include "orbislink/ftp/ftp_client.h"
#include "orbislink/net/curl_global.h"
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

	// Whether everything queued has ended.
	bool drained(int ms = 60000)
	{
		const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
		while(!queue->tasks().empty() && std::chrono::steady_clock::now() < until)
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
		return queue->tasks().empty();
	}

	// The app closed and opened again: another queue, from what was saved (now, or then).
	void reopen(std::string saved = {})
	{
		queue->stop();
		if(saved.empty())
			saved = queue->toJson();
		InstallQueue::Dependencies deps;
		deps.ftp = ftp.get();
		queue = std::make_unique<InstallQueue>(deps, Settings());
		CHECK(queue->fromJson(saved));
		queue->start();
	}

	// `replaces`: the person was asked about the file there, and said yes.
	std::string send(const std::string &path, const std::string &into = "/data/homebrew", bool replaces = false)
	{
		const auto ids = queue->enqueue({ path }, TransferMode::FtpUpload, nullptr, nullptr,
			[&](QueueTask &task) { task.remoteDirectory = into; task.replaces = replaces; });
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
	while(rig.queue->atWork() && std::chrono::steady_clock::now() < until) // it is said to be over before what was sent goes
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	CHECK(rig.server.under("/data/orbislink/staging").empty());
}

// The app closes in the middle of a file, and the console may no longer answer: nothing is asked of it, and it goes on later.
ORBISLINK_TEST(an_app_that_closes_goes_on_from_what_was_sent)
{
	Rig rig;
	test::FakeFtpServer::Faults slow;
	slow.blockDelayMs = 5;
	rig.server.setFaults(slow);
	const std::string image = bytesOf(8u << 20, 'e');
	const std::string id = rig.send(writeLocal(rig.local / "Jogo.ffpkg", image));
	QueueTask task;
	for(int i = 0; i < 1000 && !(rig.queue->task(id, &task) && task.doneBytes > 0); ++i)
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	CHECK(task.doneBytes > 0);
	for(int i = 0; i < 1000 && rig.server.received() == 0; ++i) // sent is not yet there
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	rig.server.setFaults({});
	rig.queue->stop();
	// What was on its way when it closed gets there after: were it still coming, the file would come out too big, and go anew.
	for(int64_t had = -1; had != rig.server.received(); std::this_thread::sleep_for(std::chrono::milliseconds(200)))
		had = rig.server.received();
	rig.reopen();
	CHECK(rig.ended(id).state == TaskState::Completed);
	CHECK_EQ(rig.server.count("DELE"), 0);
	CHECK_EQ(rig.server.count("STOR"), 1);
	CHECK_EQ(rig.server.count("APPE"), 1);
	CHECK(rig.server.file("/data/homebrew/Jogo.ffpkg") == image);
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
			const std::string id = rig.send(writeLocal(rig.local / "notas.txt", content), folder, true);
			CHECK(rig.ended(id).state == TaskState::Error);
			CHECK_EQ(rig.server.file(folder + "/notas.txt"), std::string("old"));
			rig.reopen(); // the answer is kept with the task
			faults.fullAfter = -1;
			rig.server.setFaults(faults);
			CHECK(rig.queue->retry(id));
			CHECK(rig.ended(id).state == TaskState::Completed);
			CHECK(rig.server.file(folder + "/notas.txt") == content);
			CHECK_EQ(rig.server.under(folder).size(), static_cast<size_t>(1));
			CHECK(rig.server.under("/data/orbislink/staging").empty());
		}
}

// Nobody was asked about a file that was not there when it was queued, nor about
// one that cannot be seen.
ORBISLINK_TEST(a_name_taken_since_it_was_queued_is_not_written_over)
{
	Rig rig;
	rig.server.makeFolder("/data/pkg");
	rig.queue->pause("test");
	const std::string mine = writeLocal(rig.local / "Jogo.pkg", "mine"), there = "/data/pkg/Jogo.pkg";
	const std::string id = rig.send(mine, "/data/pkg");
	rig.server.putFile(there, "the other device's");
	rig.queue->resume();
	QueueTask task = rig.ended(id);
	CHECK(task.state == TaskState::Error);
	CHECK(task.message.find("already there") != std::string::npos);
	CHECK_EQ(rig.server.file(there), std::string("the other device's"));

	test::FakeFtpServer::Faults faults;
	faults.noSize = true;
	faults.brokenList = "/data/pkg";
	rig.server.setFaults(faults);
	task = rig.ended(rig.send(mine, "/data/pkg"));
	CHECK(task.state == TaskState::Error);
	CHECK(task.message.find("Could not see") != std::string::npos);
	CHECK_EQ(rig.server.file(there), std::string("the other device's"));
	CHECK(rig.server.under("/data/orbislink/staging").empty());
}

// A rename that was done and whose answer never came, each of them in turn.
ORBISLINK_TEST(a_rename_whose_answer_is_lost_is_seen_to_be_done)
{
	for(const auto &[there, refuses] : { std::pair(false, true), std::pair(true, true), std::pair(true, false) })
		for(int lost = 0, renames = 1; lost < renames; ++lost)
		{
			Rig rig;
			rig.server.makeFolder("/data/pkg");
			if(there)
				rig.server.putFile("/data/pkg/notas.txt", "old");
			int seen = 0;
			test::FakeFtpServer::Faults faults;
			faults.noRenameOver = refuses;
			faults.unanswered = [&](const std::string &) { return seen++ == lost; };
			rig.server.setFaults(faults);
			const QueueTask task = rig.ended(rig.send(writeLocal(rig.local / "notas.txt", "new"), "/data/pkg", there));
			renames = std::max(renames, seen);
			CHECK(task.state == TaskState::Completed);
			CHECK_EQ(rig.server.file("/data/pkg/notas.txt"), std::string("new"));
			CHECK_EQ(rig.server.under("/data/pkg").size(), static_cast<size_t>(1));
			CHECK(rig.server.under("/data/orbislink/staging").empty());
			CHECK_EQ(renames, there && refuses ? 2 : 1);
		}
}

// The app closes as the console puts the file in place: what it saved has it still going up.
ORBISLINK_TEST(a_file_already_put_in_place_is_known_when_the_app_opens_again)
{
	const std::string there = "/data/pkg/Jogo.pkg";
	enum { Mine, AnotherSize, ChangedHere, StillStaged };
	for(const int now : { Mine, AnotherSize, ChangedHere, StillStaged })
	{
		Rig rig;
		rig.server.makeFolder("/data/pkg");
		const std::string path = writeLocal(rig.local / "Jogo.pkg", "mine");
		std::string saved;
		test::FakeFtpServer::Faults faults;
		faults.unanswered = [&](const std::string &) {
			saved = rig.queue->toJson();
			return false;
		};
		rig.server.setFaults(faults);
		const std::string id = rig.send(path, "/data/pkg");
		CHECK(rig.ended(id).state == TaskState::Completed);
		if(now == AnotherSize)
			rig.server.putFile(there, "the other device's");
		if(now == ChangedHere)
			writeLocal(path, "mine, since changed");
		if(now == StillStaged) // so the one there is of someone else
			rig.server.putFile("/data/orbislink/staging/" + installationId() + "/" + id + "/Jogo.pkg.orbislink-part", "mine");
		const std::string before = rig.server.file(there);
		rig.reopen(saved);
		CHECK(rig.ended(id).state == (now == Mine ? TaskState::Completed : TaskState::Error));
		CHECK_EQ(rig.server.file(there), before);
		CHECK_EQ(rig.server.count("STOR"), 1);
		CHECK_EQ(rig.server.under("/data/orbislink/staging").empty(), now != StillStaged);
	}
}

// Another device's file of the same name and size is never taken for this job's: only one this job had whole there is.
ORBISLINK_TEST(a_file_of_someone_else_is_not_taken_for_this_jobs)
{
	const std::string mine = bytesOf(300000, 'm'), theirs = bytesOf(300000, 'o');
	for(const bool beside : { false, true })
	{
		Rig rig;
		const std::string folder = beside ? "/data/outro" : "/data/pkg";
		rig.server.makeFolder(folder);
		test::FakeFtpServer::Faults faults;
		faults.instead = [beside](const std::string &line) { // no byte of ours gets in: at once, or beside its place
			const bool refused = beside
				? line.rfind("RNFR", 0) == 0 || (line.rfind("STOR", 0) == 0 && line.find("-new") != std::string::npos)
				: line.rfind("STOR", 0) == 0;
			return std::string(refused ? "550 no" : "");
		};
		rig.server.setFaults(faults);
		const std::string id = rig.send(writeLocal(rig.local / "Jogo.pkg", mine), folder);
		CHECK(rig.ended(id).state == TaskState::Error);
		rig.server.setFaults({});
		rig.server.putFile(folder + "/Jogo.pkg", theirs);
		CHECK(rig.queue->retry(id));
		CHECK(rig.drained());
		const QueueTask task = rig.ended(id);
		CHECK(task.state == TaskState::Error);
		CHECK(task.message.find("already there") != std::string::npos);
		CHECK(rig.server.file(folder + "/Jogo.pkg") == theirs);
	}
}

// Nor when the console refused the last step, and what waited for it is gone since.
ORBISLINK_TEST(a_file_of_someone_else_is_not_taken_after_a_refused_rename)
{
	Rig rig;
	rig.server.makeFolder("/data/pkg");
	test::FakeFtpServer::Faults faults;
	faults.instead = [](const std::string &line) { return std::string(line.rfind("RNTO", 0) == 0 ? "550 no" : ""); };
	rig.server.setFaults(faults);
	const std::string id = rig.send(writeLocal(rig.local / "Jogo.pkg", "mine"), "/data/pkg");
	CHECK(rig.ended(id).state == TaskState::Error);
	rig.server.setFaults({});
	for(const std::string &path : rig.server.under("/data"))
		if(path.back() != '/')
			CHECK(rig.ftp->removeFile(path).ok);
	rig.server.putFile("/data/pkg/Jogo.pkg", "ours");
	CHECK(rig.queue->retry(id));
	CHECK(rig.ended(id).state == TaskState::Error);
	CHECK_EQ(rig.server.file("/data/pkg/Jogo.pkg"), std::string("ours"));
}

// The same as above for a game folder, and on a server that tells no sizes.
ORBISLINK_TEST(what_was_put_in_place_as_the_app_closed_is_known_for_a_folder_and_without_sizes)
{
	for(const bool folder : { true, false })
	{
		Rig rig;
		rig.server.makeFolder("/data/pkg");
		std::string saved;
		test::FakeFtpServer::Faults faults;
		faults.noSize = !folder;
		faults.unanswered = [&](const std::string &line) {
			if(line.find("RNTO") != std::string::npos)
				saved = rig.queue->toJson();
			return false;
		};
		rig.server.setFaults(faults);
		const std::vector<std::string> ids = folder
			? rig.sendFolder({ { "data.bin", bytesOf(2000, 'f') }, { "eboot.bin", bytesOf(3000, 'g') } })
			: std::vector<std::string> { rig.send(writeLocal(rig.local / "Jogo.pkg", "mine"), "/data/pkg") };
		CHECK(rig.drained());
		const size_t sent = rig.server.count("STOR");
		faults.unanswered = {};
		rig.server.setFaults(faults);
		rig.reopen(saved);
		CHECK(rig.drained());
		CHECK(rig.ended(ids.back()).state == TaskState::Completed);
		CHECK_EQ(static_cast<size_t>(rig.server.count("STOR")), sent);
		CHECK(rig.server.under("/data/orbislink/staging").empty());
	}
}

// What has its name there by then is not this job's unless it adds up: by the listing, on a server without SIZE. And a
// console that does not answer that says nothing of it: tried again, it is seen.
ORBISLINK_TEST(what_does_not_add_up_is_of_someone_else)
{
	for(const bool folder : { true, false })
	{
		Rig rig;
		rig.server.makeFolder("/data/pkg");
		std::string saved;
		test::FakeFtpServer::Faults faults;
		faults.noSize = !folder;
		faults.unanswered = [&](const std::string &line) {
			if(line.find("RNTO") != std::string::npos)
				saved = rig.queue->toJson();
			return false;
		};
		rig.server.setFaults(faults);
		const std::vector<std::string> ids = folder
			? rig.sendFolder({ { "data.bin", bytesOf(2000, 'f') }, { "eboot.bin", bytesOf(3000, 'g') } })
			: std::vector<std::string> { rig.send(writeLocal(rig.local / "Jogo.pkg", "mine"), "/data/pkg") };
		CHECK(rig.drained());
		const std::string there = folder ? "/data/homebrew/Jogo/data.bin" : "/data/pkg/Jogo.pkg", before = rig.server.file(there);
		CHECK(!before.empty());
		faults.unanswered = {};
		faults.instead = [](const std::string &line) { return std::string(line.rfind("LIST", 0) == 0 ? "425 no data connection" : ""); };
		rig.server.setFaults(faults);
		rig.reopen(saved);
		CHECK(rig.ended(ids.back()).state == TaskState::Error);
		faults.instead = {};
		rig.server.setFaults(faults);
		CHECK(rig.queue->retry(ids.back()));
		CHECK(rig.ended(ids.back()).state == TaskState::Completed);
		CHECK_EQ(rig.server.file(there), before);

		rig.server.putFile(there, "the other device's");
		rig.reopen(saved);
		CHECK(rig.ended(ids.back()).state == TaskState::Error);
		CHECK_EQ(rig.server.file(there), std::string("the other device's"));
	}
}

// The person cancels, the console says nothing, and the app closes: the job is over, and is not sent the next time.
ORBISLINK_TEST(what_was_cancelled_as_the_app_closed_does_not_come_back)
{
	std::atomic<bool> mute { true }, asked { false };
	Rig rig;
	test::FakeFtpServer::Faults faults;
	faults.instead = [&](const std::string &) {
		asked = true;
		while(mute)
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		return std::string();
	};
	rig.server.setFaults(faults);
	const std::string id = rig.send(writeLocal(rig.local / "notas.txt", "mine"));
	CHECK(!rig.queue->working() || !asked);
	for(int i = 0; i < 1000 && !asked; ++i)
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	CHECK(rig.queue->working());
	CHECK(rig.queue->cancel(id));
	rig.queue->stop();
	mute = false; // before any check: the server would never end
	CHECK(!rig.queue->working());
	rig.reopen();
	CHECK(rig.ended(id, 2000).state == TaskState::Cancelled);
	CHECK(rig.queue->tasks().empty());
	CHECK(!rig.server.hasFile("/data/homebrew/notas.txt"));
}

// Cancelled while the console says nothing: it is over at once, and what was sent is deleted when it answers again.
ORBISLINK_TEST(cancelling_does_not_wait_for_a_console_that_says_nothing)
{
	for(const bool sending : { false, true })
	{
		std::atomic<bool> mute { !sending }, asked { false };
		Rig rig;
		rig.server.makeFolder("/data/pkg");
		test::FakeFtpServer::Faults faults;
		faults.instead = [&](const std::string &) {
			asked = true;
			while(mute)
				std::this_thread::sleep_for(std::chrono::milliseconds(10));
			return std::string();
		};
		faults.blockDelayMs = sending ? 20 : 0;
		rig.server.setFaults(faults);
		const std::string id = rig.send(writeLocal(rig.local / "Jogo.pkg", bytesOf(8000000, 'm')), "/data/pkg");
		for(int i = 0; i < 1000 && !(sending ? rig.server.received() > 100000 : asked.load()); ++i)
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		mute = true;
		CHECK(rig.queue->cancel(id));
		const auto began = std::chrono::steady_clock::now();
		const TaskState state = rig.ended(id).state;
		const auto took = std::chrono::steady_clock::now() - began;
		mute = false; // before any check: the server would never end
		CHECK(state == TaskState::Cancelled);
		CHECK(took < std::chrono::seconds(3));
		for(int i = 0; i < 1000 && !rig.server.under("/data/orbislink/staging").empty(); ++i)
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		for(const std::string &left : rig.server.under("/data"))
			CHECK(left.find("Jogo") == std::string::npos);
	}
}

// A download that is cut goes on only from the console it began on.
ORBISLINK_TEST(a_download_goes_on_only_from_the_same_console)
{
	Rig rig;
	const std::string whole = bytesOf(3000000, 'a'), here = writeLocal(rig.local / "copied", "");
	rig.server.putFile("/data/Jogo.pkg", whole);
	test::FakeFtpServer::Faults faults;
	faults.readStopsAt = 1000000;
	rig.server.setFaults(faults);
	FtpClient::Config config;
	config.host = "127.0.0.1";
	config.port = rig.server.port();
	bool another = true;
	int asked = 0, lost = 0;
	config.connectionLost = [&]() { ++lost; };
	config.mayChange = [&](std::string *why) {
		++asked;
		if(another)
			*why = "another one";
		return !another;
	};
	FtpClient ftp(config);
	const FtpResult cut = ftp.download("/data/Jogo.pkg", here);
	CHECK(!cut.ok);
	CHECK_EQ(cut.message, std::string("another one"));
	CHECK_EQ(asked, 1);
	CHECK_EQ(lost, 1);
	const auto had = std::filesystem::file_size(here);
	CHECK(had > 0 && had < 3000000);
	CHECK(!ftp.download("/data/Jogo.pkg", here, {}, true).ok);
	CHECK_EQ(std::filesystem::file_size(here), had);
	another = false;
	CHECK(ftp.download("/data/Jogo.pkg", here, {}, true).ok);
	CHECK(std::filesystem::file_size(here) == 3000000);
	// Nor does it begin on another one, when the connection went before the first byte.
	another = true;
	asked = 0;
	bool cutOnce = false;
	faults.instead = [&](const std::string &line) {
		return std::string(line.rfind("RETR", 0) == 0 && !cutOnce ? (cutOnce = true, "close") : "");
	};
	rig.server.setFaults(faults);
	const std::string anew = writeLocal(rig.local / "anew", "");
	CHECK_EQ(ftp.download("/data/Jogo.pkg", anew).message, std::string("another one"));
	CHECK_EQ(asked, 1);
	CHECK(std::filesystem::file_size(anew) == 0);
}

// The part of a file changed on the PC since is not gone on from, not even when the try right after the change sent nothing.
ORBISLINK_TEST(half_of_the_old_file_never_ends_in_the_new_one)
{
	const std::string old = bytesOf(3000000, 'o'), changed = bytesOf(3000000, 'n');
	Rig rig;
	test::FakeFtpServer::Faults faults;
	faults.fullAfter = 1000000;
	rig.server.setFaults(faults);
	const std::string path = writeLocal(rig.local / "Jogo.ffpkg", old), id = rig.send(path);
	CHECK(rig.ended(id).state == TaskState::Error);
	CHECK(!rig.server.under("/data/orbislink/staging").empty());
	writeLocal(path, changed);
	std::filesystem::last_write_time(path, std::filesystem::last_write_time(path) + std::chrono::seconds(5));
	faults = {};
	faults.instead = [](const std::string &line) { return std::string(line.rfind("STOR", 0) == 0 ? "450 busy" : ""); };
	rig.server.setFaults(faults);
	CHECK(rig.queue->retry(id));
	CHECK(rig.ended(id).state == TaskState::Error);
	rig.server.setFaults({});
	CHECK(rig.queue->retry(id));
	CHECK(rig.ended(id).state == TaskState::Completed);
	CHECK(rig.server.file("/data/homebrew/Jogo.ffpkg") == changed);
}

// A replacement cut with the old one aside is finished the next time, and says where the old one is.
ORBISLINK_TEST(a_replacement_cut_by_closing_says_what_it_left_aside)
{
	for(int i = 0; i < 4; ++i)
	{
		const std::string name = i % 2 == 0 ? "lista.txt" : "lista.pkg";
		const bool again = i > 1; // tried again after a cancel
		Rig rig;
		const std::string path = "/data/pkg/" + name, aside = path + ".orbislink-" + installationId() + "-old";
		rig.server.makeFolder("/data/pkg");
		rig.server.putFile(path, "old");
		std::string saved;
		test::FakeFtpServer::Faults faults;
		faults.noRenameOver = true;
		faults.instead = [&](const std::string &line) {
			if(!rig.server.hasFile(aside))
				return std::string();
			if(saved.empty())
				saved = rig.queue->toJson();
			return std::string(line.rfind("USER", 0) == 0 ? "" : "close");
		};
		rig.server.setFaults(faults);
		const std::string id = rig.send(writeLocal(rig.local / name, "new"), "/data/pkg", true);
		CHECK(rig.ended(id).state == TaskState::Error);
		CHECK(!rig.server.hasFile(path) && rig.server.file(aside) == "old");
		faults.instead = {};
		rig.server.setFaults(faults);
		// Cancelled as it begins again: it says where to look for the old one.
		std::atomic<bool> asked { false };
		faults.instead = [&](const std::string &line) {
			if(line.rfind("SIZE", 0) == 0 && !asked.exchange(true))
				rig.queue->cancel(id);
			return std::string();
		};
		rig.server.setFaults(faults);
		rig.reopen(saved);
		CHECK(rig.ended(id).state == TaskState::Cancelled);
		CHECK(rig.ended(id).message.find("-old") != std::string::npos);
		CHECK(rig.server.file(aside) == "old");
		faults.instead = {};
		rig.server.setFaults(faults);
		if(again)
			CHECK(rig.queue->retry(id));
		else
			rig.reopen(saved);
		const QueueTask task = rig.ended(id);
		CHECK(task.state == TaskState::Completed);
		CHECK_EQ(rig.server.file(path), std::string("new"));
		CHECK_EQ(rig.server.file(aside), std::string("old"));
		CHECK(task.message.find(aside) != std::string::npos);
	}
}

// Cancelled as the file was replaced, by a console that went silent with the old one aside: it is said that the cancel was
// heard, and where the old one is, also once the app closed.
ORBISLINK_TEST(a_cancel_as_a_file_is_replaced_says_where_the_old_one_is)
{
	Rig rig;
	const std::string path = "/data/pkg/lista.txt", aside = path + ".orbislink-" + installationId() + "-old";
	rig.server.makeFolder("/data/pkg");
	rig.server.putFile(path, "old");
	std::atomic<bool> mute { true }, away { false };
	test::FakeFtpServer::Faults faults;
	faults.noRenameOver = true;
	faults.instead = [&](const std::string &) {
		away = away || rig.server.hasFile(aside);
		while(away && mute)
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		return std::string();
	};
	rig.server.setFaults(faults);
	const std::string id = rig.send(writeLocal(rig.local / "lista.txt", "new"), "/data/pkg", true);
	for(int i = 0; i < 1000 && !away; ++i)
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	const std::string saved = rig.queue->toJson();
	const bool heard = rig.queue->cancel(id);
	const std::vector<QueueTask> waiting = rig.queue->tasks();
	rig.queue->stop();
	mute = false;
	CHECK(heard && waiting.size() == 1);
	CHECK(waiting.front().message.find("when it was cancelled") != std::string::npos);
	CHECK(rig.ended(id).state == TaskState::Cancelled);
	CHECK(rig.ended(id).message.find(aside) != std::string::npos);
	CHECK(!rig.server.hasFile(path) && rig.server.file(aside) == "old");

	// The app closed before the cancel, and it is cancelled before it goes on.
	InstallQueue later({}, Settings());
	CHECK(later.fromJson(saved));
	CHECK(later.cancel(id));
	CHECK(later.history().front().message.find("-old") != std::string::npos);

	rig.reopen();
	CHECK(rig.queue->retry(id));
	CHECK(rig.ended(id).state == TaskState::Completed);
	CHECK_EQ(rig.server.file(path), std::string("new"));
}

// A connection at rest, to a console that went to sleep since: closing it waits for no goodbye.
ORBISLINK_TEST(a_connection_at_rest_is_closed_without_waiting)
{
	std::atomic<bool> mute { false };
	test::FakeFtpServer server;
	server.start();
	test::FakeFtpServer::Faults faults;
	faults.instead = [&mute](const std::string &) {
		while(mute)
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		return std::string();
	};
	server.setFaults(faults);
	FtpClient::Config config;
	config.host = "127.0.0.1";
	config.port = server.port();
	auto ftp = std::make_unique<FtpClient>(config);
	std::vector<FtpEntry> entries;
	CHECK(ftp->list("/", &entries).ok);
	mute = true;
	const auto began = std::chrono::steady_clock::now();
	ftp.reset();
	const auto took = std::chrono::steady_clock::now() - began;
	mute = false; // before any check: the server would never end
	CHECK(took < std::chrono::seconds(3));
	server.stop();
}

// Nor when the next request on it was cancelled before it began.
ORBISLINK_TEST(a_connection_at_rest_stays_so_when_its_next_request_does_not_begin)
{
	std::atomic<bool> mute { false };
	test::FakeFtpServer server;
	server.start();
	test::FakeFtpServer::Faults faults;
	faults.instead = [&mute](const std::string &) {
		while(mute)
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		return std::string();
	};
	server.setFaults(faults);
	const std::string url = "ftp://127.0.0.1:" + std::to_string(server.port()) + "/";
	CURL *curl = newCurl();
	curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
	curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
	const CURLcode first = runCurl(curl, [] { return false; });
	mute = true;
	const CURLcode next = runCurl(curl, [] { return true; });
	const auto began = std::chrono::steady_clock::now();
	endCurl(curl);
	const auto took = std::chrono::steady_clock::now() - began;
	mute = false; // before any check: the server would never end
	CHECK(first == CURLE_OK);
	CHECK(next == CURLE_ABORTED_BY_CALLBACK);
	CHECK(took < std::chrono::seconds(3));
	server.stop();
}

// A console with no room takes what is sent and keeps none of it: that is not headway, and it is said soon.
ORBISLINK_TEST(a_full_console_is_not_tried_again_and_again)
{
	for(const std::string how : { "some room", "no room", "no SIZE" })
	{
		Rig rig;
		std::atomic<int> tries { 0 };
		test::FakeFtpServer::Faults faults;
		faults.fullAfter = how == "no room" ? 0 : 1000000;
		faults.noSize = how == "no SIZE";
		faults.takesTheRest = true;
		faults.instead = [&tries](const std::string &line) {
			tries += line.rfind("STOR", 0) == 0 || line.rfind("APPE", 0) == 0;
			return std::string();
		};
		rig.server.setFaults(faults);
		CHECK(rig.ended(rig.send(writeLocal(rig.local / "Jogo.ffpkg", bytesOf(4000000, 'c')))).state == TaskState::Error);
		CHECK_EQ(tries.load(), 1); // the console says it is full
	}
}

// Cancelled at any answer up to the last one before the file is put in its place: nothing changes there, and nothing is left.
// `cut`: the server kept only a part and says it has all; `twice`: another disk, so that it is sent again beside its place.
ORBISLINK_TEST(a_cancel_as_the_size_is_checked_replaces_nothing)
{
	const std::string mine = bytesOf(300000, 'm'), old = bytesOf(9000, 'x');
	for(const std::string how : { "whole", "cut", "twice" })
	{
		Rig rig;
		rig.server.putFile("/data/pkg/Jogo.pkg", old);
		std::string id;
		std::atomic<bool> ready { false }, asked { false };
		std::atomic<int64_t> at { 0 };
		test::FakeFtpServer::Faults faults;
		if(how == "cut")
		{
			faults.fullAfter = 100000;
			faults.saysDone = true;
		}
		faults.instead = [&](const std::string &line) {
			if(how == "twice" && line.rfind("RNTO", 0) == 0)
				return std::string("550 another disk");
			if(line.rfind("SIZE", 0) == 0 && (how != "twice" || line.find("-new") != std::string::npos) && !asked.exchange(true))
			{
				while(!ready)
					std::this_thread::sleep_for(std::chrono::milliseconds(2));
				rig.queue->cancel(id);
				at = monotonicMillis();
				std::this_thread::sleep_for(std::chrono::milliseconds(how == "twice" ? 4000 : 700));
			}
			return std::string();
		};
		rig.server.setFaults(faults);
		id = rig.send(writeLocal(rig.local / "Jogo.pkg", mine), "/data/pkg", true);
		ready = true;
		CHECK(rig.ended(id).state == TaskState::Cancelled);
		CHECK(asked);
		CHECK(monotonicMillis() - at < 3000); // it waited for no answer
		CHECK(rig.server.file("/data/pkg/Jogo.pkg") == old);
		const auto left = [&rig]() {
			std::string all;
			for(const std::string &path : rig.server.under("/data"))
				if(path != "/data/pkg/Jogo.pkg" && path.find("Jogo") != std::string::npos)
					all += path + " ";
			return all;
		};
		for(int i = 0; i < 1000 && !left().empty(); ++i)
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		CHECK_EQ(left(), std::string());
	}
}

// The same for the last file of a folder: it is not put in its place.
ORBISLINK_TEST(a_folder_cancelled_at_its_last_file_is_not_put_in_place)
{
	for(const bool counted : { false, true }) // or as what arrived is counted
	{
		Rig rig;
		std::vector<std::string> ids;
		std::atomic<bool> ready { false }, sent { false };
		std::atomic<bool> asked { false };
		test::FakeFtpServer::Faults faults;
		faults.instead = [&](const std::string &line) {
			if(line.rfind("SIZE", 0) == 0 && line.find("param.json") != std::string::npos)
				sent = true;
			if(sent && line.rfind(counted ? "LIST" : "SIZE", 0) == 0 && !asked.exchange(true))
			{
				while(!ready)
					std::this_thread::sleep_for(std::chrono::milliseconds(2));
				rig.queue->cancel(ids.back());
				std::this_thread::sleep_for(std::chrono::milliseconds(700));
			}
			return std::string();
		};
		rig.server.setFaults(faults);
		ids = rig.sendFolder({ { "eboot.bin", bytesOf(3000, 'e') }, { "sce_sys/param.json", bytesOf(500, 'p') } });
		ready = true;
		CHECK(rig.ended(ids.back()).state == TaskState::Cancelled);
		CHECK(asked);
		CHECK(!rig.server.hasFile("/data/homebrew/Jogo/eboot.bin"));
	}
}

// Cancelled while the file is put in its place: where the old one was left is said all the same.
ORBISLINK_TEST(a_cancel_does_not_hide_where_the_old_file_is)
{
	Rig rig;
	rig.server.putFile("/data/pkg/Jogo.pkg", bytesOf(9000, 'x'));
	std::string id;
	std::atomic<bool> ready { false }, aside { false };
	test::FakeFtpServer::Faults faults;
	faults.noRenameOver = true;
	faults.instead = [&](const std::string &line) {
		const bool to = line.rfind("RNTO", 0) == 0;
		if(to && line.find("-old") != std::string::npos)
			aside = true;
		else if(to && aside)
		{
			while(!ready)
				std::this_thread::sleep_for(std::chrono::milliseconds(2));
			rig.queue->cancel(id);
			return std::string("550 no");
		}
		return std::string();
	};
	rig.server.setFaults(faults);
	id = rig.send(writeLocal(rig.local / "Jogo.pkg", bytesOf(300000, 'm')), "/data/pkg", true);
	ready = true;
	const QueueTask task = rig.ended(id);
	CHECK(task.state == TaskState::Error);
	CHECK(task.message.find("-old") != std::string::npos);
}

// Cut at the rename, opened again and cancelled before anything is sent: what was sent goes too.
ORBISLINK_TEST(cancelled_as_it_begins_again_leaves_nothing_of_the_try_before)
{
	Rig rig;
	std::string id;
	std::atomic<int> step { 0 };
	test::FakeFtpServer::Faults faults;
	faults.instead = [&](const std::string &line) {
		if(line.rfind("RNFR", 0) == 0 && step == 0)
		{
			step = 1;
			std::this_thread::sleep_for(std::chrono::milliseconds(500));
			return std::string("close");
		}
		if(step == 2 && line.rfind("SIZE", 0) == 0)
		{
			step = 3;
			rig.queue->cancel(id);
			std::this_thread::sleep_for(std::chrono::milliseconds(500));
		}
		return std::string();
	};
	rig.server.setFaults(faults);
	id = rig.send(writeLocal(rig.local / "Jogo.pkg", bytesOf(300000, 'm')), "/data/pkg");
	for(int i = 0; i < 1000 && step == 0; ++i)
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	rig.queue->stop();
	const std::string saved = rig.queue->toJson();
	std::this_thread::sleep_for(std::chrono::milliseconds(600));
	CHECK(!rig.server.under("/data/orbislink/staging").empty());
	rig.reopen(saved);
	step = 2;
	const QueueTask task = rig.ended(id);
	if(step == 3) // otherwise it had gone on by then
	{
		CHECK(task.state == TaskState::Cancelled);
		CHECK(task.placing.empty() && task.sending.empty()); // so that Try again sends it, whatever is there by then
	}
	for(int i = 0; i < 500 && !rig.server.under("/data/orbislink/staging").empty(); ++i)
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	CHECK(rig.server.under("/data/orbislink/staging").empty());
}

// Cancelled while it is put in its place, a package that was to be installed next is not.
ORBISLINK_TEST(a_cancelled_package_is_not_installed)
{
	const std::vector<uint8_t> bytes = buildPkg(PkgOptions());
	for(const bool passing : { false, true })
	{
		Rig rig;
		Settings settings;
		settings.installAfterUpload = true;
		settings.deleteFromConsoleAfterInstall = passing;
		rig.queue->stop();
		InstallQueue::Dependencies deps;
		deps.ftp = rig.ftp.get();
		rig.queue = std::make_unique<InstallQueue>(deps, settings);
		std::string id;
		std::atomic<bool> cancelled { false };
		test::FakeFtpServer::Faults faults;
		faults.instead = [&](const std::string &line) {
			if(line.rfind("RNTO", 0) == 0)
				cancelled = rig.queue->cancel(id);
			return std::string();
		};
		rig.server.setFaults(faults);
		id = rig.send(writeLocal(rig.local / "Jogo.pkg", std::string(bytes.begin(), bytes.end())), "/data/pkg");
		rig.queue->start();
		CHECK(rig.ended(id).state == (passing ? TaskState::Cancelled : TaskState::Completed));
		CHECK(cancelled);
		CHECK(rig.drained());
		CHECK_EQ(rig.queue->history().size(), size_t(1));
		CHECK_EQ(rig.server.hasFile("/data/pkg/Jogo.pkg"), !passing);
		for(int i = 0; i < 500 && !rig.server.under("/data/orbislink/staging").empty(); ++i)
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		CHECK(rig.server.under("/data/orbislink/staging").empty());
	}
}

// Closing does not wait for a console that no longer answers, and what is shared with the queue goes on.
ORBISLINK_TEST(a_queue_that_stops_waits_for_no_answer_and_ends_nobody_elses_work)
{
	std::atomic<bool> mute { true }, asked { false };
	Rig rig;
	test::FakeFtpServer::Faults faults;
	faults.instead = [&](const std::string &) {
		asked = true;
		while(mute)
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		return std::string();
	};
	rig.server.setFaults(faults);
	const std::string id = rig.send(writeLocal(rig.local / "notas.txt", "mine"));
	for(int i = 0; i < 1000 && !asked; ++i)
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	const auto began = std::chrono::steady_clock::now();
	rig.queue->stop();
	const auto took = std::chrono::steady_clock::now() - began;
	mute = false; // before any check: the server would never end
	CHECK(took < std::chrono::seconds(5));
	std::vector<FtpEntry> entries;
	CHECK(rig.ftp->list("/data", &entries).ok); // the file list uses the same client
	rig.reopen();
	CHECK(rig.ended(id).state == TaskState::Completed); // and the job was not over
	CHECK_EQ(rig.server.file("/data/homebrew/notas.txt"), std::string("mine"));
}

// A package that only goes there to be installed has its own name once it is whole.
ORBISLINK_TEST(half_a_package_to_install_does_not_have_its_name)
{
	Rig rig;
	PkgOptions options;
	options.contentId = "UP0001-CUSA00001_00-ORBISLINKTEST001";
	options.sfoEntries = { { "CATEGORY", "gd" }, { "TITLE", "Example Game" }, { "TITLE_ID", "CUSA00001" }, { "APP_VER", "01.00" } };
	const std::vector<unsigned char> package = buildPkg(options);
	const std::string path = writeLocal(rig.local / "Jogo.pkg", std::string(package.begin(), package.end()));
	test::FakeFtpServer::Faults faults;
	faults.fullAfter = 100;
	rig.server.setFaults(faults);
	const auto ids = rig.queue->enqueue({ path }, TransferMode::FtpUpload, nullptr, nullptr, [](QueueTask &task) {
		task.remoteDirectory = "/data/pkg";
		task.installAfter = task.deleteAfterInstall = true;
	});
	CHECK_EQ(ids.size(), static_cast<size_t>(1));
	const QueueTask task = rig.ended(ids.front());
	CHECK(task.state == TaskState::Error);
	CHECK_EQ(task.remotePath, "/data/orbislink/staging/" + installationId() + "/" + ids.front() + "/Jogo.pkg");
	CHECK(!rig.server.hasFile(task.remotePath));
	CHECK(rig.server.hasFile(task.remotePath + ".orbislink-part"));
}

// Another try goes on only from the same file's bytes.
ORBISLINK_TEST(two_files_are_never_joined_in_one)
{
	for(const std::string folder : { "/data/pkg", "/user/extra" })
		for(const bool changes : { false, true })
		{
			Rig rig;
			rig.server.makeFolder(folder);
			std::string one = bytesOf(300000, 'a');
			const std::string path = writeLocal(rig.local / "Jogo.pkg", one), there = folder + "/Jogo.pkg";
			test::FakeFtpServer::Faults faults;
			faults.fullAfter = 100000;
			rig.server.setFaults(faults);
			const std::string id = rig.send(path, folder);
			CHECK(rig.ended(id).state == TaskState::Error);
			CHECK(!rig.server.under(folder).empty() || !rig.server.under("/data/orbislink/staging").empty()); // the part sent

			if(changes) // on the PC, and is as big
			{
				writeLocal(rig.local / "Jogo.pkg", one = bytesOf(300000, 'q'));
				std::filesystem::last_write_time(path, std::filesystem::last_write_time(path) + std::chrono::seconds(5));
			}
			// Another job for a file of the same name.
			rig.server.setFaults(faults);
			const std::string second = rig.send(writeLocal(rig.local / "2" / "Jogo.pkg", bytesOf(300000, 'h')), folder);
			CHECK(rig.ended(second).state == TaskState::Error);
			faults.fullAfter = -1;
			rig.server.setFaults(faults);
			CHECK(rig.queue->retry(id));
			CHECK(rig.ended(id).state == TaskState::Completed);
			CHECK(rig.server.file(there) == one);
			CHECK(rig.queue->retry(second));
			CHECK(rig.ended(second).message.find("already there") != std::string::npos);
			CHECK(rig.server.file(there) == one);
		}
}

// No rename goes from one disk to another: the file is sent beside its place,
// and so is the next one, at once.
ORBISLINK_TEST(a_folder_with_another_disk_mounted_gets_its_files)
{
	Rig rig;
	rig.server.makeFolder("/data/pkg");
	rig.server.mountOn("/data/pkg");
	rig.server.putFile("/data/pkg/2.pkg", "old");
	test::FakeFtpServer::Faults faults;
	faults.disks = true;
	rig.server.setFaults(faults);
	const std::string content = bytesOf(300000, 'd');
	CHECK(rig.ended(rig.send(writeLocal(rig.local / "1.pkg", content), "/data/pkg")).state == TaskState::Completed);
	CHECK(rig.server.file("/data/pkg/1.pkg") == content);
	CHECK_EQ(rig.server.count("STOR"), 2);
	CHECK(rig.ended(rig.send(writeLocal(rig.local / "2.pkg", content), "/data/pkg", true)).state == TaskState::Completed);
	CHECK(rig.server.file("/data/pkg/2.pkg") == content);
	CHECK_EQ(rig.server.count("STOR"), 3);
	CHECK_EQ(rig.server.under("/data/pkg").size(), static_cast<size_t>(2));
	CHECK(rig.server.under("/data/orbislink/staging").empty());
}

// A list whose name nobody has, as another device stopped between its two
// renames, is not an empty list; and one left aside before is never deleted.
ORBISLINK_TEST(a_list_left_aside_is_never_taken_for_empty_nor_deleted)
{
	Rig rig;
	const std::string path = "/data/etaHEN/autoload.txt", theirs = path + ".orbislink-0a1b2c3d-old",
					  mine = path + ".orbislink-" + installationId() + "-old";
	rig.server.makeFolder("/data/etaHEN");
	rig.server.putFile(theirs, "a.elf\nb.elf\n");
	const auto add = [](const std::string &text) { return text + "c.elf\n"; };
	std::string text;
	const FtpResult read = rig.ftp->readText(path, &text);
	CHECK(!read.ok && read.message.find(theirs) != std::string::npos);
	CHECK(!rig.ftp->editText(path, add).ok);
	CHECK(!rig.server.hasFile(path));
	CHECK_EQ(rig.server.file(theirs), std::string("a.elf\nb.elf\n"));
	// Whatever listing fails meanwhile, it is not taken for empty.
	for(int refused = 1; refused < 5; ++refused)
	{
		std::atomic<int> lists { 0 };
		test::FakeFtpServer::Faults busy;
		busy.instead = [&](const std::string &line) { return std::string(line.rfind("LIST", 0) == 0 && ++lists == refused ? "451 busy" : ""); };
		rig.server.setFaults(busy);
		CHECK(!rig.ftp->editText(path, add).ok && !rig.server.hasFile(path));
	}

	// This app's own, with a list there that something else wrote since.
	test::FakeFtpServer::Faults faults;
	faults.noRenameOver = true;
	rig.server.setFaults(faults);
	rig.server.putFile(path, "x.elf\n");
	rig.server.putFile(mine, "a.elf\n");
	CHECK(rig.ftp->editText(path, add).ok);
	CHECK_EQ(rig.server.file(path), std::string("x.elf\nc.elf\n"));
	CHECK_EQ(rig.server.file(mine), std::string("a.elf\n"));
	CHECK_EQ(rig.server.under("/data/etaHEN").size(), static_cast<size_t>(3));

	// Stopped between the two renames, or deleted by the person: the newest is named, and nothing goes back by itself.
	const std::string newest = path + ".orbislink-" + installationId() + "-2-old";
	CHECK(rig.ftp->rename(path, newest).ok);
	const FtpResult edited = rig.ftp->editText(path, add);
	CHECK(!edited.ok && edited.message.find(newest) != std::string::npos);
	CHECK(!rig.server.hasFile(path) && rig.server.file(mine) == "a.elf\n" && rig.server.file(newest) == "x.elf\nc.elf\n");
}

// A file never takes the place of a folder of its name, however it is sent.
ORBISLINK_TEST(a_folder_is_never_replaced_by_a_file)
{
	Rig rig;
	for(const std::string folder : { "/data/mods/full", "/data/mods/empty" })
		rig.server.makeFolder(folder);
	rig.server.putFile("/data/mods/full/mine.dat", "user data");
	const std::vector<std::string> before = rig.server.under("/data/mods");
	for(const std::string name : { "full", "empty" })
	{
		CHECK(rig.ended(rig.send(writeLocal(rig.local / name, "new"), "/data/mods", true)).state == TaskState::Error);
		CHECK(!rig.ftp->replaceFile(writeLocal(rig.local / name, "new"), "/data/mods/" + name).ok);
		CHECK(rig.server.hasFolder("/data/mods/" + name));
	}
	CHECK(rig.server.under("/data/mods") == before);
}

// Said to be in its place, and not there: not done, and where the old one is.
ORBISLINK_TEST(a_replacement_that_is_not_there_is_not_done)
{
	Rig rig;
	const std::string path = "/data/etaHEN/autoload.txt";
	rig.server.makeFolder("/data/etaHEN");
	rig.server.putFile(path, "current");
	std::atomic<int> renames { 0 };
	test::FakeFtpServer::Faults faults;
	faults.noRenameOver = true;
	faults.instead = [&](const std::string &line) { return std::string(line.rfind("RNTO", 0) == 0 && ++renames == 3 ? "250 done" : ""); };
	rig.server.setFaults(faults);
	const std::string aside = path + ".orbislink-" + installationId() + "-old";
	const FtpResult put = rig.ftp->replaceFile(writeLocal(rig.local / "a", "new"), path);
	CHECK(!put.ok && put.message.find(aside) != std::string::npos);
	CHECK_EQ(rig.server.file(aside), std::string("current"));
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
			seen = 0;
			CHECK(rig.ftp->replaceFile(local, path).ok);
			commands = std::max(commands, seen);
			CHECK_EQ(rig.server.file(path), std::string("new"));
			// One left beside a file that is there stays: the file may be of another device.
			CHECK_EQ(rig.server.under("/data/pkg").size(), static_cast<size_t>(rig.server.hasFile(aside) ? 2 : 1));
			CHECK(!rig.server.hasFile(aside) || rig.server.file(aside) == "old");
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
