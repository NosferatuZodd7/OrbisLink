// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/klog_controller.h"

#include "orbislink/common/log.h"
#include "orbislink/qt/app_controller.h"
#include "orbislink/settings/settings_store.h"

#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStringList>

#include <algorithm>

namespace orbislink {

namespace {

// The most lines kept on screen, and the most waiting while paused.
constexpr size_t kMaxLines = 20000;

QString fromLine(const std::string &line)
{
	return QString::fromUtf8(line.data(), static_cast<qsizetype>(line.size()));
}

} // namespace

// --- KlogModel --------------------------------------------------------------

KlogModel::KlogModel(KlogBuffer *buffer, QObject *parent) : QAbstractListModel(parent), buffer_(buffer) {}

int KlogModel::rowCount(const QModelIndex &parent) const
{
	if(parent.isValid())
		return 0;
	return static_cast<int>(filterOnly_ ? visible_.size() : buffer_->size());
}

uint64_t KlogModel::seqAt(int row) const
{
	return filterOnly_ ? visible_[static_cast<size_t>(row)] : buffer_->firstSeq() + static_cast<uint64_t>(row);
}

const std::string &KlogModel::textOf(uint64_t seq) const
{
	return buffer_->at(static_cast<size_t>(seq - buffer_->firstSeq()));
}

QVariant KlogModel::data(const QModelIndex &index, int role) const
{
	if(!index.isValid() || index.row() < 0 || index.row() >= rowCount())
		return QVariant();
	const uint64_t seq = seqAt(index.row());
	switch(role)
	{
	case TextRole:
	case Qt::DisplayRole:
		return fromLine(textOf(seq));
	case MatchRole:
		return !search_.isEmpty() && (filterOnly_ || matches(textOf(seq)));
	case SelectedRole:
		return selection_ && seq >= std::min(anchor_, cursor_) && seq <= std::max(anchor_, cursor_);
	default:
		return QVariant();
	}
}

QHash<int, QByteArray> KlogModel::roleNames() const
{
	return {
		{ TextRole, "text" },
		{ MatchRole, "match" },
		{ SelectedRole, "selected" },
	};
}

bool KlogModel::matches(const std::string &line) const
{
	return !search_.isEmpty() && fromLine(line).contains(search_, Qt::CaseInsensitive);
}

QString KlogModel::lineAt(int row) const
{
	if(row < 0 || row >= rowCount())
		return QString();
	return fromLine(textOf(seqAt(row)));
}

void KlogModel::rebuild()
{
	visible_.clear();
	matchCount_ = 0;
	if(search_.isEmpty())
		return;
	for(size_t i = 0; i < buffer_->size(); ++i)
	{
		if(!matches(buffer_->at(i)))
			continue;
		++matchCount_;
		if(filterOnly_)
			visible_.push_back(buffer_->firstSeq() + i);
	}
}

void KlogModel::append(std::vector<std::string> &&lines)
{
	if(lines.empty())
		return;
	// More than the whole buffer at once: start the view again.
	if(lines.size() >= buffer_->maxLines())
	{
		beginResetModel();
		buffer_->append(std::move(lines));
		rebuild();
		endResetModel();
		return;
	}

	// First the oldest lines that make room…
	const size_t overflow = buffer_->overflowFor(lines.size());
	if(overflow > 0)
	{
		const uint64_t newFirst = buffer_->firstSeq() + overflow;
		int lostMatches = 0;
		for(size_t i = 0; i < overflow; ++i)
			if(matches(buffer_->at(i)))
				++lostMatches;
		size_t rows = overflow;
		if(filterOnly_)
		{
			rows = 0;
			while(rows < visible_.size() && visible_[rows] < newFirst)
				++rows;
		}
		if(rows > 0)
			beginRemoveRows(QModelIndex(), 0, static_cast<int>(rows) - 1);
		buffer_->dropFront(overflow);
		if(filterOnly_)
			visible_.erase(visible_.begin(), visible_.begin() + static_cast<std::ptrdiff_t>(rows));
		matchCount_ -= lostMatches;
		if(rows > 0)
			endRemoveRows();
	}

	// …then the new ones.
	std::vector<uint64_t> shown;
	const uint64_t firstNew = buffer_->nextSeq();
	for(size_t i = 0; i < lines.size(); ++i)
	{
		if(!matches(lines[i]))
			continue;
		++matchCount_;
		if(filterOnly_)
			shown.push_back(firstNew + i);
	}
	const size_t added = filterOnly_ ? shown.size() : lines.size();
	const int first = rowCount();
	if(added > 0)
		beginInsertRows(QModelIndex(), first, first + static_cast<int>(added) - 1);
	buffer_->append(std::move(lines));
	visible_.insert(visible_.end(), shown.begin(), shown.end());
	if(added > 0)
		endInsertRows();
}

void KlogModel::clear()
{
	beginResetModel();
	buffer_->clear();
	visible_.clear();
	matchCount_ = 0;
	selection_ = false;
	endResetModel();
}

void KlogModel::setSearch(const QString &search, bool filterOnly)
{
	if(search == search_ && filterOnly == filterOnly_)
		return;
	if(filterOnly == filterOnly_ && !filterOnly_)
	{
		// Only the tint changes: no rows come or go.
		search_ = search;
		rebuild();
		if(rowCount() > 0)
			emit dataChanged(index(0), index(rowCount() - 1), { MatchRole });
		return;
	}
	beginResetModel();
	search_ = search;
	filterOnly_ = filterOnly && !search.isEmpty();
	rebuild();
	endResetModel();
}

void KlogModel::select(int row, bool extend)
{
	if(row < 0 || row >= rowCount())
		return;
	const uint64_t seq = seqAt(row);
	if(!extend || !selection_)
		anchor_ = seq;
	cursor_ = seq;
	selection_ = true;
	emit dataChanged(index(0), index(rowCount() - 1), { SelectedRole });
}

void KlogModel::selectNone()
{
	if(!selection_)
		return;
	selection_ = false;
	if(rowCount() > 0)
		emit dataChanged(index(0), index(rowCount() - 1), { SelectedRole });
}

QString KlogModel::selectedText() const
{
	if(!selection_)
		return QString();
	const uint64_t low = std::min(anchor_, cursor_);
	const uint64_t high = std::max(anchor_, cursor_);
	QStringList out;
	for(int row = 0; row < rowCount(); ++row)
	{
		const uint64_t seq = seqAt(row);
		if(seq >= low && seq <= high)
			out << fromLine(textOf(seq));
	}
	return out.join(QLatin1Char('\n'));
}

int KlogModel::nextMatch(int row, bool forward) const
{
	const int count = rowCount();
	if(search_.isEmpty() || count == 0)
		return -1;
	for(int step = 1; step <= count; ++step)
	{
		int candidate = forward ? row + step : row - step;
		candidate = ((candidate % count) + count) % count;
		if(filterOnly_ || matches(textOf(seqAt(candidate))))
			return candidate;
	}
	return -1;
}

// --- KlogController ---------------------------------------------------------

KlogController::KlogController(AppController *app, QObject *parent)
	: QObject(parent), app_(app), buffer_(kMaxLines), model_(&buffer_, this), incoming_(kMaxLines)
{
	const uint16_t saved = app_->settings().klogPort;
	port_ = saved > 0 ? saved : kKlogDefaultPort;
	status_ = tr("Not connected.");

	// Another console in use: this log is of the one before.
	connect(app_, &AppController::settingsChanged, this, [this]() {
		if(active_ && app_->consoleAddress() != connectedAddress_)
			halt(tr("Stopped: another console is in use."));
		else
			emit stateChanged(); // the address shown
	});
	connect(app_, &AppController::consoleFirmwareChanged, this, &KlogController::stateChanged);
}

KlogController::~KlogController()
{
	lifeline_->cut();
	if(client_)
		client_->stop();
}

QString KlogController::address() const
{
	return active_ ? connectedAddress_ : app_->consoleAddress();
}

bool KlogController::klogsrvTooOld() const
{
	// klogsrv 0.9, its newest release in December 2026, stops at 13.60.
	return ps5FirmwareOf(app_->settings(), address().toStdString()) >= 0x1400;
}

void KlogController::setPort(int port)
{
	if(port < 1 || port > 65535 || port == port_)
		return;
	port_ = port;
	app_->updateSettings([port](Settings &settings) { settings.klogPort = static_cast<uint16_t>(port); });
	emit portChanged();
	// Connected elsewhere: move to the new port.
	if(active_)
		start();
}

void KlogController::start()
{
	const QString address = app_->consoleAddress().trimmed();
	if(client_)
		client_->stop();
	++generation_;
	// What the previous connection still had waiting is dropped, and so is
	// its pickup if one is on its way.
	incoming_.reset(generation_);
	if(address.isEmpty())
	{
		active_ = false;
		state_ = QStringLiteral("idle");
		status_ = tr("No console is in use.");
		hint_ = tr("Choose or add a console first.");
		emit stateChanged();
		return;
	}

	active_ = true;
	connectedAddress_ = address;
	const unsigned generation = generation_;
	KlogClient::Callbacks callbacks;
	callbacks.onState = [this, generation, lifeline = lifeline_](KlogClient::State state,
							KlogClient::Reason reason, int retryInMs, const std::string &detail) {
		const QString text = QString::fromStdString(detail);
		lifeline->post([this, generation, state, reason, retryInMs, text]() {
			onState(generation, state, reason, retryInMs, text);
		});
	};
	callbacks.onLines = [this, generation, lifeline = lifeline_](std::vector<std::string> &&lines) {
		if(incoming_.push(generation, std::move(lines)))
			lifeline->post([this, generation]() { drain(generation); });
	};
	client_ = std::make_unique<KlogClient>(std::move(callbacks), KlogClient::Options());
	logInfo("klog: connecting to " + address.toStdString() + ":" + std::to_string(port_));
	client_->start(address.toStdString(), static_cast<uint16_t>(port_));
}

void KlogController::stop()
{
	halt(tr("Disconnected."));
}

void KlogController::halt(const QString &why)
{
	if(client_)
		client_->stop();
	++generation_;
	active_ = false;
	state_ = QStringLiteral("idle");
	status_ = why;
	hint_.clear();
	// What arrived before the stop is still shown.
	show(incoming_.reset(generation_));
	emit stateChanged();
}

void KlogController::onState(unsigned generation, KlogClient::State state, KlogClient::Reason reason,
	int retryInMs, const QString &detail)
{
	if(generation != generation_ || !active_)
		return;
	const QString where = QStringLiteral("%1:%2").arg(connectedAddress_).arg(port_);
	const QString seconds = QString::number((retryInMs + 999) / 1000);
	hint_.clear();
	switch(state)
	{
	case KlogClient::State::Idle:
		state_ = QStringLiteral("idle");
		status_ = tr("Not connected.");
		break;
	case KlogClient::State::Connecting:
		state_ = QStringLiteral("connecting");
		status_ = tr("Connecting to %1…").arg(where);
		break;
	case KlogClient::State::Connected:
		state_ = QStringLiteral("connected");
		status_ = tr("Connected to %1.").arg(where);
		logInfo("klog: connected to " + where.toStdString());
		break;
	case KlogClient::State::Waiting:
		state_ = QStringLiteral("waiting");
		switch(reason)
		{
		case KlogClient::Reason::Refused:
			status_ = tr("Refused: nothing listens on port %1. Trying again in %2 s.").arg(port_).arg(seconds);
			hint_ = klogsrvTooOld()
				? tr("A klog server must be running on the console. On this PS5's firmware, use nexHEN's (port %1): the "
					 "klogsrv 0.9 payload stops at 13.60.").arg(kKlogDefaultPort)
				: tr("A klog server must be running on the console: the klogsrv payload, GoldHEN's or "
					   "nexHEN's klog server (port %1), or etaHEN with Klog turned on in its settings (port %2).")
						.arg(kKlogDefaultPort)
						.arg(kKlogEtaHenPort);
			break;
		case KlogClient::Reason::ClosedByPeer:
			status_ = tr("Closed by the console. Reconnecting in %1 s.").arg(seconds);
			break;
		case KlogClient::Reason::TimedOut:
			status_ = tr("The console did not answer. Trying again in %1 s.").arg(seconds);
			hint_ = tr("Check that the console is on and on the same network as this PC.");
			break;
		case KlogClient::Reason::Unreachable:
			status_ = tr("The console cannot be reached. Trying again in %1 s.").arg(seconds);
			hint_ = tr("Check that the console is on and on the same network as this PC.");
			break;
		case KlogClient::Reason::BadAddress:
			status_ = tr("The console's address is not valid. Trying again in %1 s.").arg(seconds);
			break;
		default:
			status_ = detail.isEmpty() ? tr("The connection failed. Trying again in %1 s.").arg(seconds)
									   : tr("The connection failed (%1). Trying again in %2 s.").arg(detail, seconds);
			break;
		}
		logInfo(std::string("klog: ") + KlogClient::reasonName(reason) + ", retry in "
			+ std::to_string(retryInMs) + " ms");
		break;
	}
	emit stateChanged();
}

void KlogController::drain(unsigned generation)
{
	// A pickup of an older connection takes nothing: the lines waiting are
	// the new connection's, and their own pickup is on its way.
	show(incoming_.take(generation));
}

void KlogController::show(std::vector<std::string> &&lines)
{
	if(lines.empty())
		return;
	if(paused_)
	{
		for(auto &line : lines)
			held_.push_back(std::move(line));
		if(held_.size() > kMaxLines)
		{
			const size_t extra = held_.size() - kMaxLines;
			held_.erase(held_.begin(), held_.begin() + static_cast<std::ptrdiff_t>(extra));
			heldDropped_ += extra;
		}
		emit countsChanged();
		return;
	}
	model_.append(std::move(lines));
	emit countsChanged();
	emit appended();
}

void KlogController::setPaused(bool paused)
{
	if(paused == paused_)
		return;
	paused_ = paused;
	emit pausedChanged();
	if(paused_)
		return;
	std::vector<std::string> waiting(std::make_move_iterator(held_.begin()), std::make_move_iterator(held_.end()));
	held_.clear();
	show(std::move(waiting));
	emit countsChanged();
}

void KlogController::clear()
{
	model_.clear();
	held_.clear();
	heldDropped_ = 0;
	emit countsChanged();
	emit selectionChanged();
}

void KlogController::setSearch(const QString &search)
{
	if(search == search_)
		return;
	search_ = search;
	model_.setSearch(search_, filterOnly_);
	emit searchChanged();
	emit countsChanged();
}

void KlogController::setFilterOnly(bool only)
{
	if(only == filterOnly_)
		return;
	filterOnly_ = only;
	model_.setSearch(search_, filterOnly_);
	emit searchChanged();
	emit countsChanged();
}

void KlogController::select(int row, bool extend)
{
	model_.select(row, extend);
	emit selectionChanged();
}

void KlogController::selectNone()
{
	model_.selectNone();
	emit selectionChanged();
}

int KlogController::nextMatch(int row, bool forward) const
{
	return model_.nextMatch(row, forward);
}

void KlogController::copySelection() const
{
	if(QClipboard *clipboard = QGuiApplication::clipboard())
		clipboard->setText(model_.selectedText());
}

QString KlogController::allText() const
{
	QString text;
	for(size_t i = 0; i < buffer_.size(); ++i)
		text += fromLine(buffer_.at(i)) + QLatin1Char('\n');
	for(const auto &line : held_)
		text += fromLine(line) + QLatin1Char('\n');
	return text;
}

void KlogController::copyAll() const
{
	if(QClipboard *clipboard = QGuiApplication::clipboard())
		clipboard->setText(allText());
}

QString KlogController::exportTo(const QUrl &file) const
{
	const QString path = file.isLocalFile() ? file.toLocalFile() : file.toString();
	if(path.isEmpty())
		return tr("No file was chosen.");
	QSaveFile out(path);
	if(!out.open(QIODevice::WriteOnly | QIODevice::Text))
		return tr("Could not write %1: %2").arg(path, out.errorString());
	out.write(allText().toUtf8());
	if(!out.commit())
		return tr("Could not write %1: %2").arg(path, out.errorString());
	return QString();
}

QUrl KlogController::suggestedFile() const
{
	QString folder = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
	if(folder.isEmpty())
		folder = QDir::homePath();
	const QString name = QStringLiteral("klog-%1.txt")
							 .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")));
	return QUrl::fromLocalFile(QDir(folder).filePath(name));
}

QString KlogController::localPath(const QUrl &file) const
{
	return QDir::toNativeSeparators(file.isLocalFile() ? file.toLocalFile() : file.toString());
}

} // namespace orbislink
