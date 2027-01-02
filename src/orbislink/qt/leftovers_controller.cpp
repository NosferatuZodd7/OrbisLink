// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/leftovers_controller.h"

#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/library/shelf.h"
#include "orbislink/providers/console_provider.h"
#include "orbislink/qt/app_controller.h"
#include "orbislink/qt/translate_message.h"

#include <QDateTime>

#include <algorithm>
#include <ctime>
#include <numeric>

namespace orbislink {

namespace {

using library::ConsoleLeftover;
using library::LeftoverBusy;
using Kind = ConsoleLeftover::Kind;

QVariantMap toMap(const ConsoleLeftover &one)
{
	const QString name = QString::fromStdString(one.name), size = QString::fromStdString(humanBytes(one.size));
	const int64_t when = library::ftpListingTime(one.modified, std::time(nullptr));
	// On the console's own clock, as in Files.
	const QString date = when > 0 ? QDateTime::fromSecsSinceEpoch(when, Qt::UTC).toString(QStringLiteral("yyyy-MM-dd HH:mm"))
								  : QString::fromStdString(one.modified);
	const auto with = [&](const QString &text) { return text.arg(size, date); };
	QString row, question;
	switch(one.kind)
	{
	case Kind::Forgotten:
	case Kind::Mine: row = with(LeftoversController::tr("Left by this PC · %1 · %2")); break;
	case Kind::Handed: row = with(LeftoversController::tr("Given to the console to install · %1 · %2")); break;
	case Kind::Other: row = with(LeftoversController::tr("Left by another installation of OrbisLink · %1 · %2")); break;
	case Kind::OldNames: row = with(LeftoversController::tr("Left by an earlier version · %1 · %2")); break;
	case Kind::Previous: row = with(LeftoversController::tr("The app's earlier version · %1 · %2")); break;
	case Kind::Only: row = with(LeftoversController::tr("Copy of an app that is not installed · %1 · %2")); break;
	case Kind::Removed: row = with(LeftoversController::tr("The app you removed · %1 · %2")); break;
	}
	switch(one.kind)
	{
	case Kind::Handed:
		question = with(LeftoversController::tr("Delete this copy (%1, %2)? The console was given it to install and does "
												"not say when it ends. Delete it only if the game already opens."));
		break;
	case Kind::Forgotten:
		question = with(LeftoversController::tr("Delete what was left there (%1, %2)? What it was is no longer in the queue's "
												"list. If the console was given it to install, delete it only if the game already opens."));
		break;
	case Kind::Previous:
		question = LeftoversController::tr("Delete the earlier version of «%1» (%2, %3)? It may have files of yours.")
					   .arg(name, size, date);
		break;
	case Kind::Only:
		question = LeftoversController::tr("Delete this copy of «%1» (%2, %3)? The app is not in its place on the console: this may be "
										   "its only copy, with files of yours.")
					   .arg(name, size, date);
		break;
	case Kind::Removed:
		question = LeftoversController::tr("Delete «%1», which you removed (%2, %3)? It may have files of yours.")
					   .arg(name, size, date);
		break;
	default:
		question = with(LeftoversController::tr("Delete what was left there (%1, %2)? If a PC or a TV is still sending it, "
												"its transfer fails; if the console is installing it, so does that. The date does not prove "
												"that nobody uses it."));
	}
	return { { QStringLiteral("path"), QString::fromStdString(one.path) }, { QStringLiteral("name"), name },
		{ QStringLiteral("size"), static_cast<qint64>(one.size) }, { QStringLiteral("row"), row },
		{ QStringLiteral("question"), question } };
}

} // namespace

LeftoversController::LeftoversController(AppController *app, QObject *parent) : QObject(parent), app_(app)
{
	connect(app_, &AppController::settingsChanged, this, [this]() {
		if(QString::fromStdString(app_->settings().consoleAddress) != address_ && !address_.isEmpty())
			drop();
	});
}

LeftoversController::~LeftoversController()
{
	lifeline_->cut();
	stopping_->store(true);
	if(worker_.joinable())
		worker_.join();
}

QString LeftoversController::total() const
{
	const int64_t bytes = std::accumulate(found_.begin(), found_.end(), int64_t(0),
		[](int64_t sum, const ConsoleLeftover &one) { return sum + one.size; });
	return QString::fromStdString(humanBytes(bytes));
}

// Another console: nothing of the one before stays on the page.
void LeftoversController::drop()
{
	stopping_->store(true);
	address_.clear();
	found_.clear();
	items_.clear();
	message_.clear();
	error_ = scanned_ = false;
	emit changed();
}

void LeftoversController::run(Job job)
{
	const std::string address = app_->settings().consoleAddress;
	if(busy_ || address.empty())
		return;
	address_ = QString::fromStdString(address);
	message_.clear();
	error_ = false;
	if(!app_->ftpAnswers(address))
	{
		message_ = tr("The console's FTP is not answering: what is on its drives is read over it.");
		error_ = true;
		emit changed();
		return;
	}
	busy_ = true;
	emit changed();
	if(worker_.joinable())
		worker_.join();
	stopping_ = std::make_shared<std::atomic<bool>>(false);
	std::vector<std::string> besides { app_->uploadDirectory().toStdString() };
	const auto jobs = app_->queueTasks();
	for(const QueueTask &task : jobs())
		if(const size_t slash = task.remotePath.rfind('/'); slash != std::string::npos && slash > 0)
			besides.push_back(task.remotePath.substr(0, slash));
	worker_ = std::thread([this, address, besides, jobs, life = lifeline_, stop = stopping_, job = std::move(job), config = app_->ftpClientConfigFor(address)]() {
		FtpClient ftp(config);
		library::LeftoverWork work;
		// A job of this app, or one that the console's own queue has (NOVA's), whoever asked for it.
		const auto installer = provider::novaInstaller(address);
		const std::vector<std::string> there = installer ? installer->atWorkOn() : std::vector<std::string>();
		work.job = [jobs, there](const std::string &folder) {
			for(const std::string &path : there)
				if(path.find("/" + folder + "/") != std::string::npos)
					return library::LeftoverWork::Job::Active;
			return library::leftoverJob(jobs(), folder);
		};
		work.store = [this]() { return storeBusy_.load(); };
		work.besides = besides;
		work.stopped = [stop]() { return stop->load(); };
		bool error = false;
		const QString message = job(ftp, work, &error);
		life->post([this, stop, message, error]() {
			busy_ = false;
			if(!*stop)
			{
				message_ = message;
				error_ = error;
			}
			emit changed();
		});
	});
}

void LeftoversController::refresh()
{
	if(busy_)
		return;
	found_.clear();
	items_.clear();
	scanned_ = false;
	run([this, life = lifeline_](FtpClient &ftp, const library::LeftoverWork &work, bool *error) -> QString {
		const auto stop = stopping_;
		const FtpResult looked = library::findLeftovers(ftp, work, [&](const ConsoleLeftover &one) {
			life->post([this, stop, one]() {
				if(*stop)
					return;
				found_.push_back(one);
				items_ << toMap(one);
				emit changed();
			});
			return !*stop;
		});
		life->post([this, stop, whole = looked.ok]() { scanned_ = !*stop && whole; });
		*error = !looked.ok;
		return looked.ok ? QString() : tr("Not everything could be read on the console: %1").arg(translateMessage(looked.message));
	});
}

void LeftoversController::remove(const QString &path, bool confirmed)
{
	const auto it = std::find_if(found_.begin(), found_.end(),
		[&](const ConsoleLeftover &one) { return one.path == path.toStdString(); });
	if(!confirmed || busy_ || it == found_.end())
		return;
	run([this, life = lifeline_, one = *it](FtpClient &ftp, const library::LeftoverWork &work, bool *error) -> QString {
		LeftoverBusy busy = LeftoverBusy::No;
		const FtpResult removed = library::removeLeftover(ftp, work, one, &busy);
		*error = !removed.ok;
		logInfo("Storage: a leftover of " + humanBytes(one.size) + (removed.ok ? " was deleted." : " was not deleted."));
		if(busy == LeftoverBusy::ThisApp)
			return tr("This PC is using this now: nothing was deleted.");
		if(busy == LeftoverBusy::Changed)
			return tr("It is not what was listed any more, so something may be using it: nothing was deleted. Look again.");
		if(!removed.ok)
			return tr("It could not be deleted: %1").arg(translateMessage(removed.message));
		life->post([this, stop = stopping_, one]() {
			if(*stop)
				return;
			const auto same = [&](const ConsoleLeftover &other) { return other.path == one.path; };
			const auto gone = std::find_if(found_.begin(), found_.end(), same);
			if(gone == found_.end())
				return;
			items_.removeAt(static_cast<int>(gone - found_.begin()));
			found_.erase(gone);
		});
		return tr("«%1» was deleted from the console.").arg(QString::fromStdString(one.name));
	});
}

} // namespace orbislink
