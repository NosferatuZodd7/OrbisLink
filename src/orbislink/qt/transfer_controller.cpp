// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/transfer_controller.h"

#include "orbislink/common/log.h"
#include "orbislink/qt/app_controller.h"
#include "orbislink/transfer/transfer_names.h"

#ifdef ORBISLINK_HAS_STREAM
#	include "orbislink/stream/credentials.h"
#endif

#include <QVariantMap>

namespace orbislink {

using namespace transfer;

namespace {

// A name inside a sentence: cut to 24 characters with an ellipsis, kept on
// one line (no-break spaces) so a long name never wraps the sentence, and
// isolated so its direction cannot reorder the text round it.
QString isolate(const QString &name)
{
	const QList<uint> points = name.toUcs4();
	QString line = points.size() > 24 ? QString::fromUcs4(reinterpret_cast<const char32_t *>(points.constData()), 23)
			+ QChar(0x2026)
										: name;
	line.replace(QChar(' '), QChar(0x00A0));
	return QChar(0x2068) + line + QChar(0x2069);
}

QString reasonWords(uint8_t reason)
{
	switch(static_cast<Abort>(reason))
	{
		case Abort::Cancelled: return TransferController::tr("cancelled");
		case Abort::Timeout: return TransferController::tr("the time limit ran out");
		case Abort::Protocol: return TransferController::tr("the messages did not follow the protocol");
		case Abort::UnsupportedVersion: return TransferController::tr("the other side speaks another version of the protocol");
		case Abort::CommitmentMismatch:
			return TransferController::tr("the TV's key did not match the one it committed to (possible interference on the network)");
		case Abort::InvalidPublicKey: return TransferController::tr("an invalid key");
		case Abort::WrongCode: return TransferController::tr("the code was wrong");
		case Abort::DecryptionFailed: return TransferController::tr("a message could not be verified");
		case Abort::InvalidPayload: return TransferController::tr("the registration data was not valid");
		case Abort::StorageFailed: return TransferController::tr("the TV could not store it");
		default: return TransferController::tr("an unexpected error");
	}
}

// What the payload is built from, wiped when the last holder lets it go.
struct PayloadSource
{
	StoredRegistration registration;
	Settings settings;
	bool includePasscode = false;

	~PayloadSource()
	{
		wipe(registration.registKey);
		wipe(registration.rpKeyHex);
		for(ConsoleEntry &console : settings.consoles)
			wipe(console.remotePlayPin);
		for(SavedAccount &account : settings.accounts)
			wipe(account.remotePlayPin);
	}
};

} // namespace

TransferController::TransferController(AppController *app, QObject *parent)
	: QObject(parent), app_(app), lifeline_(std::make_shared<Lifeline>(this))
{
	tvTimer_.setInterval(1000);
	connect(&tvTimer_, &QTimer::timeout, this, [this] {
		QVariantList list;
		for(const AnnouncementListener::Tv &tv : listener_.current())
		{
			QVariantMap entry;
			entry[QStringLiteral("address")] = QString::fromStdString(tv.address);
			entry[QStringLiteral("port")] = tv.port;
			entry[QStringLiteral("name")] = isolate(QString::fromStdString(displayName(tv.name)));
			list.append(entry);
		}
		if(list != tvs_)
		{
			tvs_ = list;
			emit tvsChanged();
		}
	});
}

TransferController::~TransferController()
{
	lifeline_->cut();
	if(client_)
		client_->cancel();
	client_.reset(); // waits for the worker
	listener_.stop();
	wipeRegistrations();
}

void TransferController::wipeRegistrations()
{
	for(StoredRegistration &r : registrations_)
	{
		wipe(r.registKey);
		wipe(r.rpKeyHex);
	}
	registrations_.clear();
}

QString TransferController::consoleLabel(const StoredRegistration &registration) const
{
	for(const ConsoleEntry &console : app_->settings().consoles)
		if(!console.hostId.empty() && QString::fromStdString(console.hostId).compare(
				QString::fromStdString(registration.hostId), Qt::CaseInsensitive) == 0)
			return QString::fromStdString(displayName(console.name));
	const std::string name = payloadConsoleName(registration.nickname);
	return name.empty() ? (registration.target >= 1000000 ? QStringLiteral("PS5") : QStringLiteral("PS4"))
						: QString::fromStdString(name);
}

QString TransferController::accountLabel(const StoredRegistration &registration) const
{
	for(const SavedAccount &account : app_->settings().accounts)
		if(account.accountId == registration.accountId)
			return QString::fromStdString(payloadAccountName(account.label));
	return QString::fromStdString(registration.accountId);
}

QVariantList TransferController::registrations() const
{
	QVariantList list;
	for(const StoredRegistration &r : registrations_)
	{
		QVariantMap entry;
		entry[QStringLiteral("console")] = consoleLabel(r);
		entry[QStringLiteral("account")] = accountLabel(r);
		entry[QStringLiteral("passcode")] = !passcodeFor(r, app_->settings()).empty();
		list.append(entry);
	}
	return list;
}

void TransferController::open()
{
	wipeRegistrations();
#ifdef ORBISLINK_HAS_STREAM
	CredentialStore store(CredentialStore::defaultPath());
	for(StreamCredentials &c : store.all())
	{
		StoredRegistration r { c.nickname, c.hostId, c.accountId, c.registKey, c.rpKeyHex, c.rpKeyType, c.target,
			c.ps5 };
		wipe(c.registKey);
		wipe(c.rpKeyHex);
		if(canOffer(r))
			registrations_.push_back(std::move(r));
		else
		{
			wipe(r.registKey);
			wipe(r.rpKeyHex);
		}
	}
#endif
	emit registrationsChanged();
	if(state_ == QStringLiteral("done"))
		setState(QStringLiteral("idle"));
	tvs_.clear();
	emit tvsChanged();
	listener_.start();
	tvTimer_.start();
}

void TransferController::close()
{
	cancel();
	tvTimer_.stop();
	listener_.stop();
	tvs_.clear();
	emit tvsChanged();
	if(state_ != QStringLiteral("cancelling"))
		setState(QStringLiteral("idle"));
	wipeRegistrations();
	emit registrationsChanged();
}

bool TransferController::noticeSeen() const { return app_->settings().transferNoticeSeen; }

void TransferController::acknowledgeNotice()
{
	app_->updateSettings([](Settings &s) { s.transferNoticeSeen = true; });
	emit changed();
}

bool TransferController::pcNameOk(const QString &name) const { return deviceNameOk(name.toStdString()); }

void TransferController::setState(const QString &state)
{
	state_ = state;
	if(state != QStringLiteral("confirming"))
	{
		// The confirmation code shows only while its session lasts (spec 6.2).
		confirmText_.clear();
		conf_.clear();
	}
	if(state == QStringLiteral("idle") || state == QStringLiteral("connecting"))
	{
		message_.clear();
		saved_ = false;
	}
	emit changed();
}

bool TransferController::send(int index, const QString &address, bool includePasscode)
{
	if(state_ != QStringLiteral("idle") && state_ != QStringLiteral("done"))
		return false;
	std::string host;
	uint16_t port = 0;
	if(index < 0 || index >= static_cast<int>(registrations_.size())
		|| !parseTvAddress(address.toStdString(), &host, &port))
	{
		message_ = tr("Type the address the TV shows, for example 192.0.2.20 or 192.0.2.20:7721.");
		saved_ = false;
		emit changed();
		return false;
	}
	std::string pcName = app_->settings().pcName;
	if(!deviceNameOk(pcName))
		pcName = "OrbisLink PC";

	// The one copy of the keys and PINs this session takes, wiped when the
	// worker drops it: after the payload is built, or when the session ends.
	auto source = std::make_shared<PayloadSource>();
	source->registration = registrations_[static_cast<size_t>(index)];
	source->settings = app_->settings();
	source->includePasscode = includePasscode;
	const StoredRegistration &registration = source->registration;
	const QString shown = host.find(':') != std::string::npos
		? QStringLiteral("[%1]:%2").arg(QString::fromStdString(host)).arg(port)
		: QStringLiteral("%1:%2").arg(QString::fromStdString(host)).arg(port);
	prompt_ = tr("Send %1 (%2) to the TV at %3: type the code shown on the TV")
				  .arg(isolate(consoleLabel(registration)), isolate(accountLabel(registration)), shown);
	setState(QStringLiteral("connecting"));
	logInfo("transfer: sending a registration to a TV");

	const unsigned session = ++session_;
	LifelinePtr lifeline = lifeline_;
	TransferClient::Events events;
	events.codeNeeded = [this, lifeline, session] {
		lifeline->post([this, session] {
			if(session == session_)
				setState(QStringLiteral("code"));
		});
	};
	events.codeRejected = [this, lifeline, session](PcSession::Entry entry, int left) {
		lifeline->post([this, session, entry, left] {
			if(session != session_)
				return;
			message_ = entry == PcSession::Entry::Malformed ? tr("Type the 6 digits the TV shows")
				: left == 1                                  ? tr("Wrong code. 1 try left.")
															 : tr("Wrong code. %1 tries left.").arg(left);
			emit changed();
		});
	};
	events.confirming = [this, lifeline, session](const std::string &tvName, const std::string &conf) {
		const QString name = isolate(QString::fromStdString(displayName(tvName)));
		const QString code = QString::fromStdString(conf);
		lifeline->post([this, session, name, code] {
			if(session != session_)
				return;
			message_.clear();
			setState(QStringLiteral("confirming"));
			confirmText_ = tr("Confirm on %1 with the code %2").arg(name, code);
			conf_ = code;
			emit changed();
		});
	};
	events.finished = [this, lifeline, session](const TransferClient::Result &result) {
		lifeline->post([this, session, result] {
			if(session == session_)
				finish(result);
		});
	};
	auto build = [source](std::string *json) mutable {
		const bool ok = buildPayload(source->registration, source->settings, source->includePasscode, json);
		source.reset();
		return ok;
	};
	if(!client_)
		client_ = std::make_unique<TransferClient>();
	client_->start(host, port, pcName, std::move(build), std::move(events));
	return true;
}

void TransferController::submitCode(const QString &code)
{
	if(client_ && state_ == QStringLiteral("code"))
		client_->submitCode(code.toStdString());
}

void TransferController::cancel()
{
	if(!client_ || state_ == QStringLiteral("idle") || state_ == QStringLiteral("done"))
		return;
	client_->cancel();
	setState(QStringLiteral("cancelling"));
}

void TransferController::finish(const TransferClient::Result &result)
{
	using Outcome = TransferClient::Outcome;
	saved_ = result.outcome == Outcome::Saved;
	switch(result.outcome)
	{
		case Outcome::Saved: message_ = tr("Registration saved on the TV"); break;
		case Outcome::Declined: message_ = tr("The TV declined the registration"); break;
		case Outcome::NoValidAnswer:
			message_ = tr("No valid answer from the TV: check on the TV whether the registration was saved.");
			break;
		case Outcome::NotAccepted:
			message_ = tr("The TV did not accept the connection. It may be busy with another PC, its window may "
						  "be closed, the address may be wrong, or this PC may not be on the TV's network.");
			break;
		case Outcome::ConnectionLost: message_ = tr("The TV closed the connection."); break;
		case Outcome::WrongCodeThrice: message_ = tr("Wrong code three times: sending cancelled."); break;
		case Outcome::Cancelled: message_ = tr("Sending cancelled."); break;
		case Outcome::Aborted:
			message_ = tr("The transfer stopped: %1.").arg(reasonWords(static_cast<uint8_t>(result.reason)));
			break;
		case Outcome::PeerAborted:
			message_ = tr("The TV ended the transfer: %1.").arg(reasonWords(result.peerReason));
			break;
	}
	// Only that a transfer happened and how it ended (spec 9).
	std::string outcome;
	switch(result.outcome)
	{
		case Outcome::Saved: outcome = "saved"; break;
		case Outcome::Declined: outcome = "declined"; break;
		case Outcome::NoValidAnswer: outcome = "no valid answer"; break;
		case Outcome::NotAccepted: outcome = "not accepted"; break;
		case Outcome::ConnectionLost: outcome = "connection closed"; break;
		case Outcome::PeerAborted: outcome = std::string("aborted by the TV, ") + abortName(result.peerReason); break;
		default: outcome = std::string("aborted, ") + abortName(static_cast<uint8_t>(result.reason)); break;
	}
	logInfo("transfer: ended (" + outcome + ")");
	const QString kept = message_;
	const bool wasSaved = saved_;
	setState(QStringLiteral("done"));
	message_ = kept;
	saved_ = wasSaved;
	emit changed();
}

} // namespace orbislink
