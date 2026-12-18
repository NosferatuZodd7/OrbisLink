// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/shadowmount_controller.h"

#include "orbislink/common/log.h"
#include "orbislink/ftp/ftp_client.h"
#include "orbislink/qt/app_controller.h"
#include "orbislink/qt/translate_message.h"

#include <QDirIterator>
#include <QFileInfo>
#include <QLocale>
#include <QUrl>

#include <cstdlib>
#include <thread>

namespace orbislink {
namespace {

QString text(const std::string &value)
{
	return QString::fromStdString(smp::shortText(value));
}

bool startsWith(const std::string &text, const char *prefix)
{
	return text.rfind(prefix, 0) == 0;
}

QString driveOf(const std::string &path)
{
	if(startsWith(path, "/data/") || startsWith(path, "/user/"))
		return QStringLiteral("internal");
	if(startsWith(path, "/mnt/usb"))
		return QStringLiteral("usb");
	if(startsWith(path, "/mnt/ext"))
		return QStringLiteral("ext");
	return QString();
}

} // namespace

ShadowMountController::ShadowMountController(AppController *app, QObject *parent) : QObject(parent), app_(app)
{
	timer_.setSingleShot(true);
	connect(&timer_, &QTimer::timeout, this, &ShadowMountController::tick);
	lastAddress_ = address();
	connect(app_, &AppController::settingsChanged, this, [this]() {
		if(address() != lastAddress_)
			consoleChanged();
	});
	connect(app_, &AppController::statusChanged, this, &ShadowMountController::stateChanged);
	loadSavedMove();
	if(following())
		timer_.start(0);
}

ShadowMountController::~ShadowMountController()
{
	lifeline_->cut();
	cancel_->store(true);
}

bool ShadowMountController::ps5() const
{
	return selftestPort_ != 0 || app_->activeIsPs5();
}

QString ShadowMountController::consoleName() const
{
	return selftestPort_ != 0 ? QStringLiteral("PS5") : app_->consoleName();
}

std::string ShadowMountController::address() const
{
	return selftestPort_ != 0 ? selftestAddress_.toStdString() : app_->settings().consoleAddress;
}

smp::Client ShadowMountController::client() const
{
	return smp::Client(address(), static_cast<uint16_t>(port_), cancel_.get());
}

void ShadowMountController::useForSelftest(const QString &address, uint16_t port)
{
	selftestAddress_ = address;
	selftestPort_ = port;
	port_ = port;
	consoleChanged();
}

void ShadowMountController::consoleChanged()
{
	// Requests to the other console stop; a move it runs goes on there, and
	// is followed again once it is the console in use (never cancelled).
	cancel_->store(true);
	cancel_ = std::make_shared<std::atomic<bool>>(false);
	++generation_;
	lastAddress_ = address();
	games_.clear();
	destinations_.clear();
	settingsRead_ = false;
	jobKnown_ = false;
	failures_ = 0;
	checking_ = false;
	timer_.stop();
	version_.clear();
	port_ = selftestPort_ != 0 ? selftestPort_ : smp::kDefaultPort;
	loadSavedMove();
	setBusy(false);
	setMessage(QString(), false);
	setState(QString(), QString());
	publish();
	if(following())
		timer_.start(0);
}

void ShadowMountController::setState(const QString &state, const QString &text)
{
	state_ = state;
	stateText_ = text;
	emit stateChanged();
}

void ShadowMountController::setMessage(const QString &text, bool error)
{
	message_ = text;
	messageError_ = error;
	emit messageChanged();
}

void ShadowMountController::setBusy(bool busy)
{
	if(busy_ == busy)
		return;
	busy_ = busy;
	emit busyChanged();
}

void ShadowMountController::refresh()
{
	if(busy_)
		return;
	if(!ps5())
		return setState(QStringLiteral("not-ps5"), tr("ShadowMountPlus runs on a PS5."));
	setState(QStringLiteral("checking"), tr("Asking ShadowMountPlus…"));
	setBusy(true);
	FtpClient::Config config = app_->ftpClientConfig();
	config.maxRetries = 0;
	config.connectTimeoutSeconds = 5;
	const bool ftpUp = selftestPort_ == 0 && app_->canUseFtp();
	std::thread([this, life = lifeline_, cancel = cancel_, config, ftpUp, host = address(), port = selftestPort_,
					generation = generation_]() {
		Snapshot snapshot;
		FtpClient ftp(config);
		snapshot.probe = smp::probe(host, ftpUp ? &ftp : nullptr, port, cancel.get());
		if(snapshot.probe.state == smp::Probe::State::Answered)
		{
			const smp::Version &version = snapshot.probe.version;
			const smp::Client client(host, snapshot.probe.api.port, cancel.get());
			const smp::Result games = client.call("/api/v1/games", "{\"include_size\":false}");
			snapshot.listed = games.ok();
			snapshot.games = smp::parseGames(games.body);
			if(version.has("storage_space"))
				snapshot.destinations = smp::parseDestinations(client.call("/api/v1/storage").body);
			const smp::Result settings = client.call("/api/v1/settings");
			snapshot.settingsRead = settings.ok();
			snapshot.settings = smp::parseSettings(settings.body);
			if(version.has("storage_job_status"))
				snapshot.jobKnown = smp::currentJob(client, &snapshot.job);
		}
		life->post([this, snapshot, generation]() {
			if(generation != generation_)
				return;
			setBusy(false);
			apply(snapshot);
		});
	}).detach();
}

void ShadowMountController::apply(const Snapshot &snapshot)
{
	const smp::Probe &probe = snapshot.probe;
	port_ = probe.api.port;
	if(probe.state != smp::Probe::State::Answered)
	{
		static const char *const states[] = { "found", "other-api", "refused", "not-api", "silent", "silent",
			"no-ftp", "not-found", "unknown" };
		games_.clear();
		destinations_.clear();
		settingsRead_ = false;
		jobKnown_ = false;
		version_.clear();
		publish();
		return setState(QString::fromLatin1(states[static_cast<int>(probe.state)]), AppController::shadowMountText(probe));
	}
	smpVersion_ = probe.version;
	version_ = text(probe.version.version);
	games_ = snapshot.games;
	destinations_ = snapshot.destinations;
	settingsRead_ = snapshot.settingsRead;
	smpSettings_ = snapshot.settings;
	jobKnown_ = snapshot.jobKnown;
	job_ = snapshot.job;
	publish();
	setState(QStringLiteral("found"), snapshot.listed
			? AppController::shadowMountText(probe)
			: tr("ShadowMountPlus %1 answers, but its list of games could not be read. Read it again.").arg(version_));
	// A job this app does not follow (started elsewhere): watched until it ends.
	if(!following() && jobKnown_ && job_.active && !smp::jobFinished(job_.state))
		timer_.start(5000);
}

const smp::Game *ShadowMountController::findGame(const QString &titleId) const
{
	for(const smp::Game &game : games_)
		if(QString::fromStdString(game.titleId) == titleId)
			return &game;
	return nullptr;
}

bool ShadowMountController::jobRunning() const
{
	return following() || (jobKnown_ && job_.active && !smp::jobFinished(job_.state));
}

void ShadowMountController::publish()
{
	const bool running = jobRunning();
	const auto why = [&](const smp::Game &game, smp::Action action) {
		const std::string reason = smp::whyNot(smpVersion_, game, action, running, !destinations_.empty());
		return reason.empty() ? QString() : translateMessage(reason);
	};
	gamesList_.clear();
	for(const smp::Game &game : games_)
	{
		// Titles on the same image move with it (its API treats them as one).
		QStringList shares;
		for(const smp::Game &other : games_)
			if(&other != &game && !game.path.empty() && other.path == game.path)
				shares << text(other.name.empty() ? other.titleId : other.name);
		gamesList_.append(QVariantMap {
			{ QStringLiteral("titleId"), QString::fromStdString(game.titleId) },
			{ QStringLiteral("name"), text(game.name.empty() ? game.titleId : game.name) },
			{ QStringLiteral("version"), text(game.version) },
			{ QStringLiteral("platform"), text(game.platform).toUpper() },
			{ QStringLiteral("sourceType"), text(game.sourceType) },
			{ QStringLiteral("path"), text(game.path) },
			{ QStringLiteral("drive"), driveOf(game.path) },
			{ QStringLiteral("mounted"), game.mounted },
			{ QStringLiteral("installedPkg"), game.installedPkg },
			{ QStringLiteral("shares"), shares },
			{ QStringLiteral("mountWhy"), why(game, smp::Action::Mount) },
			{ QStringLiteral("unmountWhy"), why(game, smp::Action::Unmount) },
			{ QStringLiteral("moveWhy"), why(game, smp::Action::Move) },
			{ QStringLiteral("uninstallWhy"), why(game, smp::Action::Uninstall) },
		});
	}
	emit listsChanged();
	emit jobChanged();
}

QVariantList ShadowMountController::destinations() const
{
	QVariantList list;
	for(const smp::Destination &destination : destinations_)
		list.append(QVariantMap { { QStringLiteral("path"), text(destination.path) },
			{ QStringLiteral("filesystem"), text(destination.filesystem) },
			{ QStringLiteral("available"), static_cast<double>(destination.availableBytes) },
			{ QStringLiteral("readOnly"), destination.readOnly },
			{ QStringLiteral("drive"), driveOf(destination.path) } });
	return list;
}

QVariantMap ShadowMountController::settings() const
{
	QStringList paths;
	for(const std::string &path : smpSettings_.scanPaths)
		paths << text(path);
	return { { QStringLiteral("read"), settingsRead_ }, { QStringLiteral("apiEnabled"), smpSettings_.apiEnabled },
		{ QStringLiteral("lanAccess"), smpSettings_.lanAccess }, { QStringLiteral("autoRemove"), smpSettings_.autoRemove },
		{ QStringLiteral("autoRemoveDelay"), static_cast<double>(smpSettings_.autoRemoveDelaySeconds) },
		{ QStringLiteral("scanPaths"), paths } };
}

QVariantMap ShadowMountController::job() const
{
	const bool ours = following();
	const bool seen = jobKnown_ && (ours ? job_.id == saved_.jobId : job_.active && !smp::jobFinished(job_.state));
	if(!ours && !seen)
		return {};
	const std::string state = seen ? job_.state : saved_.lastState;
	QString name = text(seen && !job_.titleName.empty() ? job_.titleName : ours ? saved_.titleId : job_.titleId);
	if(const smp::Game *game = findGame(QString::fromStdString(ours ? saved_.titleId : job_.titleId)))
		name = text(game->name);
	QString stateText;
	if(state == "preparing" || state == "measuring")
		stateText = tr("Getting ready");
	else if(state == "transferring")
		stateText = tr("Copying");
	else if(smp::jobDeleting(state))
		stateText = tr("Deleting the original: it can no longer be cancelled");
	else
		stateText = text(state);
	return { { QStringLiteral("ours"), ours }, { QStringLiteral("name"), name },
		{ QStringLiteral("operation"), text(seen ? job_.operation : std::string("move")) },
		{ QStringLiteral("from"), text(saved_.from) }, { QStringLiteral("to"), text(ours ? saved_.to : job_.destination) },
		{ QStringLiteral("stateText"), stateText }, { QStringLiteral("percent"), seen ? job_.percent : 0.0 },
		{ QStringLiteral("processed"), static_cast<double>(seen ? job_.processedBytes : 0) },
		{ QStringLiteral("total"), static_cast<double>(seen ? job_.totalBytes : 0) },
		{ QStringLiteral("cancellable"), ours && seen && job_.cancellable && !smp::jobDeleting(state)
				&& smpVersion_.has("storage_job_cancel") },
		{ QStringLiteral("stalled"), ours && failures_ >= 3 } };
}

QString ShadowMountController::describe(const smp::Result &result) const
{
	using Kind = smp::Result::Kind;
	const std::string sentence = smp::refusalText(result.httpStatus, result.reason);
	if(!sentence.empty())
		return translateMessage(sentence);
	switch(result.kind)
	{
	case Kind::Ok:
	case Kind::Cancelled:
		return QString();
	case Kind::Refused:
		return translateMessage(result.error);
	case Kind::Unreachable:
		return tr("The console did not answer.");
	case Kind::TooLarge:
		return tr("Its answer was too large to read.");
	case Kind::NotApi:
		return tr("The answer was not ShadowMountPlus's.");
	case Kind::Failed:
		break;
	}
	// Its own words, in English: the reason it gave has no sentence here.
	return result.error.empty() ? tr("ShadowMountPlus refused (status %1).").arg(result.status) : text(result.error);
}

void ShadowMountController::send(const std::string &route, const std::string &body,
	std::function<void(const smp::Result &)> done)
{
	setBusy(true);
	std::thread([this, life = lifeline_, cancel = cancel_, host = address(), port = port_, route, body,
					generation = generation_, done = std::move(done)]() {
		const smp::Result result = smp::Client(host, static_cast<uint16_t>(port), cancel.get()).call(route, body);
		life->post([this, result, generation, done]() {
			if(generation != generation_)
				return;
			setBusy(false);
			done(result);
		});
	}).detach();
}

void ShadowMountController::scan()
{
	if(busy_ || state_ != QLatin1String("found") || !smpVersion_.has("rescan"))
		return;
	send("/api/v1/scan", smp::scanBody(), [this](const smp::Result &result) {
		if(result.ok())
			setMessage(tr("ShadowMountPlus is looking for games again. Read the list again in a moment."), false);
		else
			setMessage(tr("ShadowMountPlus did not start looking: %1").arg(describe(result)), true);
	});
}

void ShadowMountController::mount(const QString &titleId)
{
	setMounted(titleId, true);
}

void ShadowMountController::unmount(const QString &titleId)
{
	setMounted(titleId, false);
}

void ShadowMountController::setMounted(const QString &titleId, bool mounting)
{
	const smp::Game *game = findGame(titleId);
	if(busy_ || !game || game->mounted == mounting
		|| !smp::whyNot(smpVersion_, *game, mounting ? smp::Action::Mount : smp::Action::Unmount, jobRunning(),
			!destinations_.empty()).empty())
		return;
	const QString name = text(game->name);
	if(mounting && !mountWarned_)
	{
		mountWarned_ = true;
		emit messageChanged();
	}
	// Its own default mode: this app never asks for "rw".
	send(mounting ? "/api/v1/games/mount" : "/api/v1/games/unmount", smp::titleBody(game->titleId),
		[this, name, mounting](const smp::Result &result) {
			if(result.ok())
				setMessage(mounting ? tr("%1 is mounted.").arg(name) : tr("%1 is unmounted.").arg(name), false);
			else
				setMessage((mounting ? tr("%1 was not mounted: %2") : tr("%1 was not unmounted: %2"))
						.arg(name, describe(result)), true);
			refresh();
		});
}

void ShadowMountController::uninstall(const QString &titleId, bool confirmed)
{
	const smp::Game *game = findGame(titleId);
	const std::string body = smp::titleBody(titleId.toStdString());
	if(!confirmed || busy_ || !game || body.empty()
		|| !smp::whyNot(smpVersion_, *game, smp::Action::Uninstall, jobRunning(), !destinations_.empty()).empty())
	{
		logWarning("ShadowMountPlus: uninstall refused (not confirmed, not offered, or not a title id).");
		return;
	}
	const QString name = text(game->name);
	const QString path = text(game->path);
	send("/api/v1/games/uninstall", body, [this, name, path](const smp::Result &result) {
		if(result.ok())
			setMessage(tr("%1 was uninstalled: it left the home screen. Its folder or image is still at %2.")
					.arg(name, path), false);
		else
			setMessage(tr("%1 was not uninstalled: %2").arg(name, describe(result)), true);
		refresh();
	});
}

void ShadowMountController::move(const QString &titleId, const QString &destination, bool confirmed)
{
	const smp::Game *game = findGame(titleId);
	bool offered = false;
	for(const smp::Destination &place : destinations_)
		offered = offered || QString::fromStdString(place.path) == destination;
	if(!confirmed || busy_ || !game || !offered
		|| !smp::whyNot(smpVersion_, *game, smp::Action::Move, jobRunning(), !destinations_.empty()).empty())
	{
		logWarning("ShadowMountPlus: move refused (not confirmed, not offered, or not one of its drives).");
		return;
	}
	setBusy(true);
	const QString name = text(game->name);
	std::thread([this, life = lifeline_, cancel = cancel_, host = address(), port = port_, id = game->titleId,
					from = game->path, to = destination.toStdString(), name, generation = generation_]() {
		smp::SavedMove saved;
		const smp::MoveStart start = smp::startMove(
			smp::Client(host, static_cast<uint16_t>(port), cancel.get()), id, from, to, &saved);
		life->post([this, start, saved, name, generation]() {
			if(generation != generation_)
				return;
			setBusy(false);
			switch(start.kind)
			{
			case smp::MoveStart::Kind::Started:
				saved_ = saved;
				failures_ = 0;
				saveMove();
				setMessage(tr("Moving %1…").arg(name), false);
				publish();
				timer_.start(1000);
				break;
			case smp::MoveStart::Kind::Refused:
				setMessage(tr("%1 was not moved: %2").arg(name, describe(start.result)), true);
				break;
			case smp::MoveStart::Kind::Unknown:
				// Never sent again on its own: what the console has is read first.
				setMessage(tr("The console did not say whether the move of %1 started. Read the list again "
							  "before trying again.").arg(name), true);
				refresh();
				break;
			}
		});
	}).detach();
}

void ShadowMountController::cancelMove()
{
	const std::string body = smp::jobBody(saved_.jobId);
	if(busy_ || !following() || body.empty() || !job().value(QStringLiteral("cancellable")).toBool())
		return;
	send("/api/v1/games/storage/cancel", body, [this](const smp::Result &result) {
		if(result.ok())
			setMessage(tr("Cancelling the move…"), false);
		else
			setMessage(tr("The move was not cancelled: %1").arg(describe(result)), true);
	});
}

void ShadowMountController::dismissOutcome()
{
	outcome_.clear();
	outcomeError_ = false;
	emit jobChanged();
}

// ── the move being followed (B9)

bool ShadowMountController::following() const
{
	return saved_.jobId > 0 && !saved_.address.empty() && saved_.address == address();
}

void ShadowMountController::loadSavedMove()
{
	const std::map<std::string, std::string> &move = app_->settings().shadowMountMove;
	const auto value = [&move](const char *key) {
		const auto found = move.find(key);
		return found == move.end() ? std::string() : found->second;
	};
	saved_ = smp::SavedMove();
	saved_.address = value("address");
	saved_.jobId = std::atoll(value("job").c_str());
	saved_.titleId = value("title");
	saved_.from = value("from");
	saved_.to = value("to");
	saved_.lastState = value("state");
	const int port = std::atoi(value("port").c_str());
	if(port > 0 && port < 65536 && saved_.address == address())
		port_ = port;
}

void ShadowMountController::saveMove()
{
	if(selftestPort_ != 0)
		return;
	if(saved_.jobId <= 0)
		return app_->setShadowMountMove({});
	app_->setShadowMountMove({ { "address", saved_.address }, { "job", std::to_string(saved_.jobId) },
		{ "title", saved_.titleId }, { "from", saved_.from }, { "to", saved_.to }, { "state", saved_.lastState },
		{ "port", std::to_string(port_) } });
}

void ShadowMountController::tick()
{
	if(checking_)
		return;
	if(!following())
	{
		// A job started elsewhere: watched every few seconds until it ends.
		if(!jobKnown_ || !job_.active || smp::jobFinished(job_.state) || !smpVersion_.has("storage_job_status"))
			return;
		checking_ = true;
		std::thread([this, life = lifeline_, cancel = cancel_, host = address(), port = port_,
						generation = generation_]() {
			smp::Job job;
			const bool known = smp::currentJob(smp::Client(host, static_cast<uint16_t>(port), cancel.get()), &job);
			life->post([this, known, job, generation]() {
				if(generation != generation_)
					return;
				checking_ = false;
				const bool ended = !known || !job.active || smp::jobFinished(job.state);
				jobKnown_ = known;
				job_ = job;
				publish();
				if(ended)
					refresh();
				else
					timer_.start(5000);
			});
		}).detach();
		return;
	}
	checking_ = true;
	std::thread([this, life = lifeline_, cancel = cancel_, host = address(), port = port_, saved = saved_,
					generation = generation_]() mutable {
		const smp::MoveCheck check = smp::checkMove(smp::Client(host, static_cast<uint16_t>(port), cancel.get()), saved);
		life->post([this, check, saved, generation]() { moveChecked(check, saved, generation); });
	}).detach();
}

void ShadowMountController::moveChecked(const smp::MoveCheck &check, const smp::SavedMove &saved, int generation)
{
	if(generation != generation_)
		return;
	checking_ = false;
	if(saved.jobId != saved_.jobId)
		return;
	const smp::Game *game = findGame(QString::fromStdString(saved.titleId));
	const QString name = game ? text(game->name) : text(saved.titleId);
	const QString from = text(saved.from);
	const QString to = text(saved.to);
	const QString unfinished = tr("The move did not finish. The original is still at %1. %2 may hold an incomplete "
								  "copy: remove it on the console before playing.").arg(from, to);
	const QString deleting = tr("The copy at %1 was complete. ShadowMountPlus had started deleting the original at "
								"%2, which may now be incomplete. Play the copy at %1.").arg(to, from);
	using Kind = smp::MoveCheck::Kind;
	switch(check.kind)
	{
	case Kind::Running:
		failures_ = 0;
		jobKnown_ = true;
		job_ = check.job;
		if(saved.lastState != saved_.lastState)
		{
			saved_.lastState = saved.lastState;
			saveMove();
		}
		publish();
		timer_.start(1000);
		return;
	case Kind::NoAnswer:
		// 1 s between tries, then 5 s once it has missed three.
		++failures_;
		publish();
		timer_.start(failures_ >= 3 ? 5000 : 1000);
		return;
	case Kind::Completed:
		return endMove(tr("%1 was moved to %2.").arg(name, to), false);
	case Kind::Cancelled:
		return endMove(tr("The move of %1 was cancelled. The original is still at %2.").arg(name, from), false);
	case Kind::Failed:
	{
		smp::Result result;
		result.kind = smp::Result::Kind::Failed;
		result.status = check.job.resultStatus;
		result.error = check.job.resultError;
		result.reason = check.job.resultReason;
		const QString what = check.deleting ? deleting : unfinished;
		return endMove(result.error.empty() && result.reason.empty()
				? what : tr("ShadowMountPlus stopped the move: %1 %2").arg(describe(result), what), true);
	}
	case Kind::Lost:
		return endMove(check.deleting ? deleting : unfinished, true);
	}
}

void ShadowMountController::endMove(const QString &outcome, bool error)
{
	saved_ = smp::SavedMove();
	saveMove();
	failures_ = 0;
	jobKnown_ = false;
	outcome_ = outcome;
	outcomeError_ = error;
	emit app_->notify(QStringLiteral("ShadowMountPlus"), outcome, error);
	publish();
	refresh();
}

// ── uploads, through the transfers queue

QVariantMap ShadowMountController::uploadCheck(const QVariantList &urls, const QString &destination) const
{
	QVariantMap check { { QStringLiteral("problem"), QString() }, { QStringLiteral("internal"), false } };
	const smp::Destination *place = nullptr;
	for(const smp::Destination &candidate : destinations_)
		if(QString::fromStdString(candidate.path) == destination)
			place = &candidate;
	if(!place)
	{
		check[QStringLiteral("problem")] = tr("Choose one of the drives ShadowMountPlus offers.");
		return check;
	}
	check[QStringLiteral("internal")] = driveOf(place->path) == QLatin1String("internal");
	if(place->readOnly)
	{
		check[QStringLiteral("problem")] = tr("%1 is read-only.").arg(destination);
		return check;
	}
	qint64 total = 0;
	const auto look = [&](const QFileInfo &file) {
		total += file.size();
		switch(smp::uploadRefusal(*place, file.fileName().toStdString(), file.size()))
		{
		case smp::UploadRefusal::NameTooLong:
			return tr("%1: the name is too long for the console's drives.").arg(file.fileName());
		case smp::UploadRefusal::TooLargeForFat32:
			return tr("%1 is 4 GB or larger, and %2 is a FAT32 drive, which cannot hold it. Use a drive formatted "
					  "as exFAT.").arg(file.fileName(), destination);
		case smp::UploadRefusal::None:
			break;
		}
		return QString();
	};
	for(const QVariant &entry : urls)
	{
		const QUrl url = entry.toUrl();
		const QFileInfo info(url.isLocalFile() ? url.toLocalFile() : entry.toString());
		QString problem;
		if(info.isDir())
		{
			QDirIterator files(info.absoluteFilePath(), QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
			while(problem.isEmpty() && files.hasNext())
			{
				files.next();
				problem = look(files.fileInfo());
			}
		}
		else if(info.isFile())
			problem = look(info);
		else
			problem = tr("%1 is not there any more.").arg(info.fileName());
		if(!problem.isEmpty())
		{
			check[QStringLiteral("problem")] = problem;
			return check;
		}
	}
	if(place->availableBytes >= 0 && total > place->availableBytes)
		check[QStringLiteral("problem")] = tr("%1 has %2 free; this needs %3.")
											   .arg(destination, QLocale().formattedDataSize(place->availableBytes),
												   QLocale().formattedDataSize(total));
	return check;
}

void ShadowMountController::upload(const QVariantList &urls, const QString &destination, bool internalConfirmed)
{
	const QVariantMap check = uploadCheck(urls, destination);
	if(!check.value(QStringLiteral("problem")).toString().isEmpty()
		|| (check.value(QStringLiteral("internal")).toBool() && !internalConfirmed))
	{
		logWarning("ShadowMountPlus: upload refused (a problem, or the internal drive without consent).");
		return;
	}
	QStringList paths;
	for(const QVariant &entry : urls)
	{
		const QUrl url = entry.toUrl();
		paths << (url.isLocalFile() ? url.toLocalFile() : entry.toString());
	}
	app_->addPaths(paths, 1, destination);
	setMessage(tr("Queued for %1: the transfers panel shows them. ShadowMountPlus is asked to look once they are "
				  "there.").arg(destination), false);
}

} // namespace orbislink
