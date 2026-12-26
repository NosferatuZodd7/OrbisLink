// SPDX-License-Identifier: AGPL-3.0-or-later
//
// One card for each package: the upload's goes once its install has one.
#include "orbislink/qt/queue_model.h"
#include "test_support.h"

using namespace orbislink;

namespace {

QueueTask job(const std::string &id, TransferMode mode, TaskState state, const std::string &file = "/pc/game.pkg")
{
	QueueTask task;
	task.id = id;
	task.mode = mode;
	task.state = state;
	task.localPath = file;
	return task;
}

} // namespace

ORBISLINK_TEST(a_package_sent_and_installed_has_one_card)
{
	for(const TransferMode install : { TransferMode::ConsoleInstall, TransferMode::DirectInstall })
		for(const TaskState state : { TaskState::Pending, TaskState::Installing, TaskState::Completed, TaskState::Error })
		{
			QueueModel model;
			model.applySnapshot({ job("install", install, state), job("upload", TransferMode::FtpUpload, TaskState::Completed),
				job("other", TransferMode::FtpUpload, TaskState::Completed, "/pc/other.pkg"),
				job("again", TransferMode::FtpUpload, TaskState::Sending) });
			const auto hidden = [&](int row) { return model.data(model.index(row, 0), QueueModel::SupersededRole).toBool(); };
			CHECK(!hidden(0));
			CHECK(hidden(1));
			CHECK(!hidden(2));
			CHECK(!hidden(3));
		}
}

// The same file, sent to another console too, or once more to the first one's library.
ORBISLINK_TEST(a_copy_keeps_its_card_whatever_was_installed_of_that_file)
{
	QueueTask copy = job("copy", TransferMode::FtpUpload, TaskState::Completed);
	copy.copyOnly = true;
	QueueModel model;
	model.applySnapshot({ copy, job("elsewhere", TransferMode::FtpUpload, TaskState::Completed),
							job("install", TransferMode::ConsoleInstall, TaskState::Completed),
							job("upload", TransferMode::FtpUpload, TaskState::Completed) },
		{ { "elsewhere", "Another console" } });
	const auto hidden = [&](int row) { return model.data(model.index(row, 0), QueueModel::SupersededRole).toBool(); };
	CHECK(!hidden(0));
	CHECK(!hidden(1));
	CHECK(!hidden(2));
	CHECK(hidden(3));
}

TEST_MAIN()
