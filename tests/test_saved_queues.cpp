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
	CHECK_EQ(shown(queues[2]), std::string("p:h:a=error b=error c "));

	// Kept, and its own again when it is back in the list.
	CHECK(saveQueues(folder.path, queues));
	settings.consoles.back() = gone;
	settings.consoles.back().id.clear();
	normaliseConsoles(settings);
	queues = loadQueues(folder.path, folder.old, settings);
	CHECK_EQ(queues.size(), size_t(2));
	CHECK_EQ(shown(queues[1]), std::string("p:h:a=error b=error c "));
	CHECK(!queues[1].gone);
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
	}
	CHECK(takeOldQueue(folder.old));
}

TEST_MAIN()
