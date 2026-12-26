// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/common/json.h"
#include "orbislink/common/util.h"
#include "orbislink/queue/install_queue.h"
#include "orbislink/queue/saved_queues.h"
#include "test_support.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>

using namespace orbislink;

namespace {

namespace fs = std::filesystem;

struct Folder
{
	fs::path dir = fs::temp_directory_path() / ("orbislink-queues-" + randomToken(6));
	std::string path = (dir / "queues.json").u8string(), old = (dir / "queue.json").u8string();
	Folder() { fs::create_directory(dir); }
	~Folder()
	{
		std::error_code ignored;
		fs::remove_all(dir, ignored);
	}
};

Settings consoles()
{
	Settings settings;
	settings.consoleName = "Sala PS4";
	settings.consoleAddress = "192.0.2.10";
	settings.consoles = { { "Sala PS4", "192.0.2.10" }, { "Quarto PS5", "192.0.2.11" } };
	settings.consoles[0].hostId = "0A1B2C3D4E5F";
	settings.consoles[1].mac = "0a:1b:2c:3d:4e:60";
	normaliseConsoles(settings);
	return settings;
}

// "p:" what is still to do, "h:" the history, as the queue itself reads them.
std::string shown(const SavedQueue &saved)
{
	InstallQueue queue({}, Settings());
	if(!queue.fromJson(saved.jobs))
		return "unreadable";
	std::string text = "p:";
	for(const QueueTask &task : queue.tasks())
		text += task.id + (task.state == TaskState::Pending ? "" : std::string("=") + taskStateName(task.state)) + " ";
	text += "h:";
	for(const QueueTask &task : queue.history())
		text += task.id + (task.state == TaskState::Completed ? "" : std::string("=") + taskStateName(task.state)) + " ";
	return text;
}

std::string jobs(const std::vector<std::string> &waiting, const std::vector<std::string> &past)
{
	const auto list = [](const std::vector<std::string> &ids, const char *state) {
		std::string text;
		for(const std::string &id : ids)
			text += (text.empty() ? "" : ",") + std::string("{\"id\":\"") + id + "\",\"local_path\":\"/jogos/" + id
				+ ".pkg\",\"state\":\"" + state + "\"}";
		return "[" + text + "]";
	};
	return "{\"version\":1,\"tasks\":" + list(waiting, "installing") + ",\"history\":" + list(past, "completed") + "}";
}

void write(const std::string &path, const std::string &text)
{
	std::ofstream(fs::u8path(path), std::ios::binary | std::ios::trunc) << text;
}

} // namespace

ORBISLINK_TEST(the_queue_of_before_goes_to_the_console_in_use_once)
{
	Folder folder;
	Settings settings = consoles();
	write(folder.old, jobs({ "a", "b" }, { "c" }));
	std::vector<SavedQueue> queues = loadQueues(folder.path, folder.old, settings);
	CHECK_EQ(queues.size(), size_t(2));
	CHECK_EQ(shown(queues[0]), std::string("p:a b h:c "));
	CHECK_EQ(shown(queues[1]), std::string("p:h:"));

	// Closed between the two files: the same jobs, not twice.
	CHECK(saveQueues(folder.path, queues));
	queues = loadQueues(folder.path, folder.old, settings);
	CHECK_EQ(shown(queues[0]), std::string("p:a b h:c "));
	CHECK(takeOldQueue(folder.old));

	// Another in use now, and the history cleared by hand: nothing of the old file comes back, to nobody.
	settings.consoleAddress = "192.0.2.11";
	settings.consoleName = "Quarto PS5";
	queues[0].jobs = jobs({ "b" }, {});
	CHECK(saveQueues(folder.path, queues));
	queues = loadQueues(folder.path, folder.old, settings);
	CHECK_EQ(shown(queues[0]), std::string("p:b h:"));
	CHECK_EQ(shown(queues[1]), std::string("p:h:"));

	// The version before this one finds its history, and nothing to do.
	InstallQueue before({}, Settings());
	std::ifstream file(fs::u8path(folder.old), std::ios::binary);
	CHECK(before.fromJson(std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>())));
	CHECK(before.tasks().empty() && before.history().size() == 1);
}

ORBISLINK_TEST(back_to_the_version_before_and_forward_again)
{
	Folder folder;
	Settings settings = consoles();
	std::vector<SavedQueue> queues = loadQueues(folder.path, folder.old, settings);
	queues[0].jobs = jobs({ "a" }, { "b" });
	queues[1].jobs = jobs({ "d" }, {});
	CHECK(saveQueues(folder.path, queues));
	// That version saved the settings, without the identifiers, and its own queue, for whatever was in use.
	write(folder.old, jobs({ "n" }, { "m", "b" }));
	settings.consoleAddress = "192.0.2.77"; // the first one, moved; it is known by its host-id, and the other by its MAC
	settings.consoles[0].address = "192.0.2.77";
	settings.consoles[1].address = "192.0.2.10";
	for(ConsoleEntry &console : settings.consoles)
		console.id.clear();
	normaliseConsoles(settings);
	queues = loadQueues(folder.path, folder.old, settings);
	CHECK_EQ(queues.size(), size_t(2));
	CHECK_EQ(shown(queues[0]), std::string("p:a n h:m b "));
	CHECK_EQ(shown(queues[1]), std::string("p:d h:"));
}

ORBISLINK_TEST(jobs_of_a_console_that_is_gone_go_to_no_other)
{
	Folder folder;
	Settings settings = consoles();
	std::vector<SavedQueue> queues = loadQueues(folder.path, folder.old, settings);
	queues[1].jobs = jobs({ "a", "b" }, { "c" });
	CHECK(saveQueues(folder.path, queues));
	const ConsoleEntry gone = settings.consoles[1];
	settings.consoles.pop_back();
	// Another at its address, which says that it is another.
	settings.consoles.push_back({ "Outra", "192.0.2.11" });
	settings.consoles.back().mac = "0a:1b:2c:3d:4e:99";
	normaliseConsoles(settings);
	queues = loadQueues(folder.path, folder.old, settings);
	CHECK_EQ(queues.size(), size_t(3));
	CHECK_EQ(shown(queues[0]) + shown(queues[1]), std::string("p:h:p:h:"));
	CHECK(queues[2].gone && queues[2].console.name == "Quarto PS5");
	CHECK_EQ(shown(queues[2]), std::string("p:a b h:c "));
	CHECK(queues[2].jobs.find("no longer in the list") != std::string::npos);

	// Kept, and its own again when it is back in the list.
	CHECK(saveQueues(folder.path, queues));
	settings.consoles.back() = gone;
	settings.consoles.back().id.clear();
	normaliseConsoles(settings);
	queues = loadQueues(folder.path, folder.old, settings);
	CHECK_EQ(queues.size(), size_t(2));
	CHECK_EQ(shown(queues[1]), std::string("p:a b h:c "));
	CHECK(!queues[1].gone);
}

// The version before drops the identifiers: a console known only by its address does not take the jobs' place of one that says who it is.
// A console added where one of the list was, and that did not say yet which it is, gets none of the other's jobs.
ORBISLINK_TEST(jobs_do_not_go_to_a_new_console_at_the_same_address)
{
	for(const size_t which : { 0, 1 }) // one known by its host-id, and one by its adapter
	{
		const Folder folder;
		Settings settings = consoles();
		const std::vector<SavedQueue> open = { { settings.consoles[which], false, jobs({ "a1" }, { "a0" }) } };
		CHECK(saveQueues(folder.path, open));
		const std::string address = settings.consoles[which].address;
		settings.consoles[which] = {};
		settings.consoles[which].name = "Outra";
		settings.consoles[which].address = address;
		normaliseConsoles(settings);
		const std::vector<SavedQueue> queues = loadQueues(folder.path, folder.old, settings);
		CHECK_EQ(queues.size(), size_t(3));
		CHECK_EQ(shown(queues[which]), std::string("p:h:"));
		CHECK(queues[2].gone);
		CHECK_EQ(shown(queues[2]), std::string("p:a1 h:a0 "));
	}
}

ORBISLINK_TEST(jobs_known_only_by_an_address_do_not_take_anothers_place)
{
	Folder folder;
	Settings settings = consoles();
	settings.consoles[0].hostId.clear(); // never known
	settings.consoles[1].hostId = "0A1B2C3D4E77";
	for(const char *first : { "00000001", "ffffffff" }) // whichever is read first
	{
		settings.consoles[0].id = first;
		settings.consoles[1].id = "88888888";
		std::vector<SavedQueue> queues = loadQueues(folder.path, folder.old, settings);
		queues[0].jobs = jobs({ "sala" }, {});
		queues[1].jobs = jobs({ "quarto" }, {});
		CHECK(saveQueues(folder.path, queues));
		Settings later = settings; // the first one is gone, and the other has its address
		later.consoles.erase(later.consoles.begin());
		later.consoles[0].address = later.consoleAddress = "192.0.2.10";
		later.consoles[0].id = "44444444";
		queues = loadQueues(folder.path, folder.old, later);
		CHECK_EQ(queues.size(), size_t(2));
		CHECK_EQ(shown(queues[0]), std::string("p:quarto h:"));
		CHECK(queues[1].gone);
		CHECK_EQ(shown(queues[1]), std::string("p:sala h:"));
	}
}

// A job that failed here, tried again in the version before, is still to do; what ended well is not done twice.
ORBISLINK_TEST(a_failed_job_tried_again_in_the_version_before)
{
	Folder folder;
	const Settings settings = consoles();
	std::vector<SavedQueue> queues = loadQueues(folder.path, folder.old, settings);
	std::string past = jobs({}, { "bad", "good", "worse" });
	for(const char *id : { "bad", "worse" })
	{
		const std::string from = std::string(id) + ".pkg\",\"state\":\"completed";
		past.replace(past.find(from), from.size(), std::string(id) + ".pkg\",\"state\":\"error");
	}
	queues[0].jobs = past;
	CHECK(saveQueues(folder.path, queues));
	write(folder.old, jobs({ "bad", "good" }, {}));
	queues = loadQueues(folder.path, folder.old, settings);
	CHECK_EQ(shown(queues[0]), std::string("p:bad h:good worse=error "));
}

ORBISLINK_TEST(the_history_goes_from_the_newest_on)
{
	Folder folder;
	const Settings settings = consoles();
	const auto ended = [](const std::string &id, int at) {
		return "{\"id\":\"" + id + "\",\"local_path\":\"/jogos/x.pkg\",\"state\":\"completed\",\"finished_at\":" + std::to_string(at) + "}";
	};
	std::vector<SavedQueue> queues = loadQueues(folder.path, folder.old, settings);
	queues[0].jobs = "{\"history\":[" + ended("n3", 30) + "," + ended("n1", 10) + "]}";
	CHECK(saveQueues(folder.path, queues));
	write(folder.old, "{\"tasks\":[],\"history\":[" + ended("o2", 20) + "," + ended("o0", 5) + "]}");
	CHECK_EQ(shown(loadQueues(folder.path, folder.old, settings)[0]), std::string("p:h:n3 o2 n1 o0 "));
}

// The queues that are open go on as they are, whatever the files have.
ORBISLINK_TEST(open_queues_are_not_read_from_the_file)
{
	Folder folder;
	const Settings settings = consoles();
	std::vector<SavedQueue> queues = loadQueues(folder.path, folder.old, settings);
	queues[0].jobs = jobs({ "stale" }, {});
	CHECK(saveQueues(folder.path, queues));
	write(folder.old, jobs({ "older" }, {}));
	queues[0].jobs = jobs({}, { "stale" });
	queues[1].jobs = jobs({ "since" }, {});
	queues = loadQueues(folder.path, folder.old, settings, queues);
	CHECK_EQ(shown(queues[0]) + shown(queues[1]), std::string("p:h:stale p:since h:"));
}

ORBISLINK_TEST(what_is_queued_before_there_is_a_console_is_of_the_first_one)
{
	Folder folder;
	Settings settings;
	std::vector<SavedQueue> queues = loadQueues(folder.path, folder.old, settings);
	CHECK(queues.size() == 1 && queues[0].console.id.empty() && !queues[0].gone);
	queues[0].jobs = jobs({ "a" }, {});
	CHECK(saveQueues(folder.path, queues));
	CHECK_EQ(shown(loadQueues(folder.path, folder.old, settings)[0]), std::string("p:a h:"));
	settings = consoles();
	queues = loadQueues(folder.path, folder.old, settings);
	CHECK_EQ(queues.size(), size_t(2));
	CHECK_EQ(shown(queues[0]), std::string("p:a h:"));
}

ORBISLINK_TEST(files_that_cannot_be_read_are_empty_queues)
{
	Folder folder;
	const Settings settings = consoles();
	for(const char *text : { "", "{", "[]", "{\"consoles\":[1]}", "{\"consoles\":{\"x\":7}}" })
	{
		write(folder.path, text);
		write(folder.old, text);
		const std::vector<SavedQueue> queues = loadQueues(folder.path, folder.old, settings);
		CHECK(queues.size() >= 2 && shown(queues[0]) == "p:h:" && shown(queues[1]) == "p:h:");
		// One that is no queue at all is kept aside: the next one saved does not end it.
		std::ifstream aside(fs::u8path(folder.path + ".damaged"), std::ios::binary);
		const bool damaged = *text && std::string(text).rfind("{\"", 0) != 0; // an empty one takes no other's place
		CHECK_EQ(aside.is_open(), damaged);
		if(damaged)
			CHECK_EQ(std::string(std::istreambuf_iterator<char>(aside), {}), std::string(text));
		aside.close();
		fs::remove(fs::u8path(folder.path + ".damaged"));
	}
	CHECK(takeOldQueue(folder.old));
}

TEST_MAIN()
