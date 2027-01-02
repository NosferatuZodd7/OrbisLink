// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/prepare_controller.h"

#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/providers/nova_probe.h"
#include "orbislink/qt/prepare_secrets.h"

#include <QRegularExpression>
#include <QStringList>
#include <QVariantMap>

#include <algorithm>
#include <optional>
#include <thread>
#include <utility>

namespace orbislink {

PrepareController::PrepareController(Host host, QObject *parent) : QObject(parent), host_(std::move(host))
{
	refresh();
}

PrepareController::~PrepareController()
{
	lifeline_->cut();
	letGo();
}

// ───────────────────────────── the lines

QVariantMap PrepareController::words(const PrepareLine &line, const Console &console) const
{
	const std::string &why = line.why;
	QString title, text;
	if(line.id == "console")
	{
		title = why == "choose" ? tr("Console") : console.name;
		const QString where = QStringList({ host_.facts().kind == "ps5" ? QStringLiteral("PS5") : QStringLiteral("PS4"),
			console.firmware.isEmpty() ? QString() : tr("firmware %1").arg(console.firmware), console.address })
								  .filter(QRegularExpression(QStringLiteral(".")))
								  .join(QStringLiteral("  ·  "));
		text = why == "choose" ? tr("Choose your console. The ones that answer on your network are listed here.")
			: why == "on" ? where
			: why == "kind-unknown" ? tr("It answers at %1, but it has not said yet whether it is a PS4 or a PS5.").arg(console.address)
			: why == "rest" ? tr("It is in rest mode. Turn it on.")
			: why == "silent" ? tr("Nothing answers at %1. Turn the console on, on the same network as this PC.").arg(console.address)
			: tr("Looking at %1…").arg(console.address);
	}
	else if(line.id == "jailbreak")
	{
		title = tr("Jailbreak");
		text = why == "named" ? tr("%1 is running.").arg((QString::fromStdString(host_.facts().jailbreakName)
								 + QLatin1Char(' ') + console.jailbreakVersion).trimmed())
			: why == "unnamed" ? tr("One is running. It did not say which.")
			: why == "no-jailbreak" ? tr("None answers. Start yours on the console. This line changes by "
										 "itself once it runs. If it is running already, its FTP may be off.")
			: QString();
	}
	else if(line.id == "install")
	{
		title = tr("Installing packages");
		text = why == "ready" ? (console.installVia.isEmpty() ? tr("Ready on port %1.").arg(console.installPort)
									: tr("Through %1, on port %2.").arg(console.installVia).arg(console.installPort))
			: why == "port" ? tr("This PC asks on port %1, and that console's installer uses %2.")
								  .arg(host_.facts().installerPort).arg(installerPort())
			: why == "port-maybe" ? tr("Nothing installs on port %1. If it is nexHEN that runs, its installer is on port %2.")
										.arg(host_.facts().installerPort).arg(installerPort())
			: why == "kind" ? tr("Say whether it is a PS4 or a PS5: the installer is not in the same place on both.")
			: why == "ps4-maybe" ? tr("GoldHEN's folder is on it, and GoldHEN is for the PS4. If it is a PS5, turn on Remote Play in its settings: "
									  "it then says so itself.")
			: why == "none" ? host_.ways(true)
			: QString();
	}
	else if(line.id == "files")
	{
		title = tr("Files (FTP)");
		text = why == "ready" ? tr("Answers on port %1.").arg(console.ftpPort) : why == "off" ? host_.ways(false) : QString();
	}
	else if(line.id == "nova")
	{
		title = tr("NOVA");
		const QString adds = tr("A small program on the console. It adds the free space of its disks, notices on the TV and, on a "
								"PS5, registering for Remote Play with no PIN to type.");
		text = why == "on" ? (console.novaVersion.isEmpty() ? tr("Connected.") : tr("Connected, version %1.").arg(console.novaVersion))
			: why == "on-older" ? tr("Connected, version %1. There is a newer one: NOVA's page has the steps to update it.").arg(console.novaVersion)
			: why == "newer" ? tr("Connected. There is a newer version: send it and it takes the place of this one, with no restart and no "
								  "new pairing.")
			: why == "off" ? adds
			: why == "needs-files" ? adds + QLatin1Char(' ') + tr("It needs the console's files (FTP) first.")
			: why == "silent" ? tr("Connected before, and not running now.")
			: why == "pair" ? tr("It is running. This PC only has to pair with it.")
			: why == "error" ? (console.novaMessage.isEmpty() ? tr("The last try did not work.") : console.novaMessage)
			: why == "busy" ? (console.novaMessage.isEmpty() ? tr("Working…") : console.novaMessage)
			: why == "not-built" ? tr("This version of OrbisLink was made without it.")
			: QString();
	}
	else
	{
		title = tr("Remote Play");
		text = why == "registered" ? tr("This PC is registered.")
			: why == "by-hand" ? tr("The console shows a PIN in its settings, and you type it here.")
			: why == "or-nova" ? tr("The console shows a PIN in its settings, and you type it here. With NOVA connected there is no PIN to "
									"type.")
			: why == "register" ? tr("NOVA can register this PC: no PIN to type.")
			: why == "allow" ? tr("NOVA can register this PC with no PIN to type, once its settings on the console allow it.")
			: why == "restart" ? tr("Allowed from the next time NOVA starts: restart the console, run the jailbreak again and send NOVA-HEN. "
									"Or use the PIN now.")
			: why == "pair" ? tr("NOVA can register this PC with no PIN to type. This PC has to pair with it once more first, by a code on "
								 "the TV.")
			: why == "nova-old" ? tr("The NOVA on the console cannot do it: v0.1.0-dev.4 is the first that can, and NOVA's page installs "
									 "the newest. Or use the PIN from the console's settings.")
			: why == "not-now" ? tr("NOVA cannot do it on this console now. Use the PIN from the console's settings.")
			: why == "elsewhere" ? tr("Remote Play is on with another console. Close that session first.")
			: why == "not-built" ? tr("This version of OrbisLink was made without it.")
			: QString();
	}
	if(why == "no-console" && line.id != "nova")
		text = tr("Seen once a console is chosen.");
	else if(why == "no-console")
		text = tr("Offered once a console is chosen.");
	else if(why == "away")
		text = tr("Seen once the console is on.");
	else if(why == "checking" && line.id != "console")
		text = tr("Looking…");
	else if(why == "no-jailbreak" && line.id != "jailbreak")
		text = tr("Seen once the jailbreak runs.");

	static const char *const states[] = { "ready", "needs", "optional", "unseen", "checking" };
	const QString stateTexts[] = { tr("Ready"), tr("Needs you"), tr("Not needed"), tr("Could not see"), tr("Checking") };
	const std::string &action = line.action;
	const QString actionText = action == "change" ? tr("Change…")
		: action == "kind" ? tr("PS4 or PS5…")
		: action == "usual-port" ? tr("Use port %1").arg(installerPort())
		: action == "connect" ? tr("Send NOVA-HEN")
		: action == "pair" ? tr("Pair…")
		: action == "check" ? tr("Check again")
		: action == "register" ? tr("Register…")
		: action == "allow" ? tr("Allow…")
		: action == "by-hand" ? tr("Use the PIN…")
		: QString();
	const size_t state = static_cast<size_t>(line.state);
	return { { QStringLiteral("id"), QString::fromStdString(line.id) }, { QStringLiteral("title"), title },
		{ QStringLiteral("state"), QString::fromLatin1(states[state]) }, { QStringLiteral("stateText"), stateTexts[state] },
		{ QStringLiteral("text"), text }, { QStringLiteral("action"), QString::fromStdString(action) },
		{ QStringLiteral("actionText"), actionText },
		{ QStringLiteral("byPerson"), line.id == "console" && host_.facts().kindByPerson } };
}

void PrepareController::refresh()
{
	const Console console = host_.console();
	if(!step_.isEmpty() && console.address != address_)
		giveUp();
	QVariantList lines;
	for(const PrepareLine &line : prepareLines(host_.facts()))
		lines.append(words(line, console));
	if(lines == lines_)
		return;
	lines_ = lines;
	emit changed();
}

// ───────────────────────────── the registration

QVariantList PrepareController::users() const
{
	QVariantList list;
	if(secrets_)
		for(const NovaRemotePlayUser &user : secrets_->users)
			list.append(QVariantMap {
				{ QStringLiteral("name"), user.name.empty() ? tr("User with no name") : QString::fromStdString(user.name) },
				{ QStringLiteral("usable"), user.account == NovaRemotePlayUser::Account::Known },
				{ QStringLiteral("none"), user.account == NovaRemotePlayUser::Account::None },
				{ QStringLiteral("front"), user.foreground } });
	return list;
}

void PrepareController::setStep(const QString &step, const QString &message, const QString &next)
{
	step_ = step;
	message_ = message;
	next_ = next;
	emit stepChanged();
}

// The last holder closes the connection, and the PIN ends with it: that can wait on the network, so not on this thread.
void PrepareController::letGo()
{
	if(secrets_)
		secrets_->wipe();
	secrets_.reset();
	user_ = -1;
	if(link_)
		std::thread([last = std::move(link_)]() {}).detach();
	link_.reset();
}

void PrepareController::giveUp()
{
	if(step_.isEmpty())
		return;
	++generation_; // what still runs is answered into the void
	if(secrets_ && !secrets_->pin.pin.empty())
	{
		++abandoned_;
		host_.cancelRegistering();
	}
	letGo();
	setStep(QString());
}

void PrepareController::chooseUser(int index)
{
	if(step_ != QLatin1String("confirm") || !secrets_ || index < 0 || index >= static_cast<int>(secrets_->users.size())
		|| secrets_->users[static_cast<size_t>(index)].account != NovaRemotePlayUser::Account::Known)
		return;
	user_ = index;
	emit stepChanged();
}

#ifdef ORBISLINK_HAS_NOVA
namespace {

QString seconds(int64_t ms)
{
	return PrepareController::tr("Wait %n second(s), then try again.", "",
		static_cast<int>(std::max<int64_t>(1, (ms + 999) / 1000)));
}

// The code only: what else was said could name a person.
void note(const NovaLinkResult &result)
{
	if(!result.ok)
		logWarning("NOVA Bridge: registering for Remote Play: " + result.code + " " + result.consoleCode);
}

} // namespace

std::pair<QString, QString> PrepareController::explain(const NovaLinkResult &result)
{
	const QString again = QStringLiteral("again");
	switch(novaRemotePlayOutcome(result))
	{
	case NovaRemotePlayOutcome::Done: break;
	case NovaRemotePlayOutcome::Missing:
		return { tr("The NOVA on the console cannot do it: v0.1.0-dev.4 is the first that can, and NOVA's page installs "
									 "the newest. Or use the PIN from the console's settings."), QString() };
	case NovaRemotePlayOutcome::Off:
		return { tr("This is turned off in NOVA's settings on the console."), QStringLiteral("allow") };
	case NovaRemotePlayOutcome::NotAllowed:
		return { tr("This PC was paired without the permission for this. Pair it again, by a code on the TV."),
			QStringLiteral("pair") };
	case NovaRemotePlayOutcome::NotPaired:
		return { tr("The console no longer knows this PC. Pair it again, by a code on the TV."),
			QStringLiteral("pair") };
	case NovaRemotePlayOutcome::Unavailable:
		return { tr("The console did not do it: this firmware may not have it, or the notice on the TV could not be "
									   "shown. Try again, or use the PIN from the console's settings."), again };
	case NovaRemotePlayOutcome::Busy:
		return { tr("Another device is registering with this console now.") + QLatin1Char(' ')
				+ seconds(result.retryAfterMs), again };
	case NovaRemotePlayOutcome::Wait:
		return { tr("The console was asked too many times.") + QLatin1Char(' ') + seconds(result.retryAfterMs),
			again };
	case NovaRemotePlayOutcome::Refused:
		return { (result.consoleCode.empty() ? tr("The console refused.")
					: tr("The console refused (%1).").arg(QString::fromStdString(result.consoleCode)))
				+ QLatin1Char(' ') + tr("Check that Remote Play is turned on in its settings, then try again."),
			again };
	case NovaRemotePlayOutcome::Ended:
		return { tr("The PIN ended before it was used. Try again: the console gives another."), again };
	case NovaRemotePlayOutcome::Network:
		return { tr("NOVA did not answer. Check that the console is on and that NOVA is running, then try again."),
			again };
	case NovaRemotePlayOutcome::Failed:
		return { tr("NOVA did not do it. Its answer is in Log and diagnostics."), again };
	}
	return {};
}

#endif

void PrepareController::startRegistering()
{
#ifdef ORBISLINK_HAS_NOVA
	giveUp();
	address_ = host_.console().address;
	if(!address_.isEmpty())
		setStep(QStringLiteral("warn"));
#endif
}

void PrepareController::askUsers()
{
#ifdef ORBISLINK_HAS_NOVA
	const Console console = host_.console();
	link_ = std::make_shared<NovaLink>();
	setStep(QStringLiteral("asking"), tr("Asking the console who is signed in…"));
	const int port = console.novaPort > 0 ? console.novaPort : kNovaBridgePort;
	std::thread([this, life = lifeline_, link = link_, generation = ++generation_, id = console.id.toStdString(),
					host = console.address.toStdString(), port, known = host_.identity()]() {
		const auto secrets = std::make_shared<Secrets>();
		const NovaLinkResult result = link->remotePlayUsers(host, static_cast<uint16_t>(port),
			NovaCredentialStore(NovaCredentialStore::defaultPath()).load(id, host), known, &secrets->users);
		life->post([this, generation, result, secrets]() {
			if(generation != generation_)
				return;
			note(result);
			if(!result.ok)
			{
				const auto [text, next] = explain(result);
				letGo();
				setStep(QStringLiteral("failed"), text, next);
				return;
			}
			// The one in front is proposed: the console may take no other.
			int pick = -1;
			for(size_t i = 0; i < secrets->users.size(); ++i)
				if(secrets->users[i].account == NovaRemotePlayUser::Account::Known && (pick < 0 || secrets->users[i].foreground))
					pick = static_cast<int>(i);
			if(pick < 0)
			{
				const bool none = std::any_of(secrets->users.begin(), secrets->users.end(),
					[](const NovaRemotePlayUser &user) { return user.account == NovaRemotePlayUser::Account::None; });
				letGo();
				setStep(QStringLiteral("failed"),
					secrets->users.empty() ? tr("No one is signed in on the console. Choose a user there, then try again.")
						: none ? tr("The user on the console has no PSN account, and Remote Play needs one. Choose another user there, "
									"then try again.")
							   : tr("The console did not say which PSN account its user has. Use the PIN from the console's settings."),
					QStringLiteral("again"));
				return;
			}
			secrets_ = secrets;
			user_ = pick;
			if(secrets->users.size() > 1)
			{
				setStep(QStringLiteral("confirm"));
				return;
			}
			step_ = QStringLiteral("confirm"); // nothing to choose
			registerNow();
		});
	}).detach();
#endif
}

void PrepareController::registerNow()
{
#ifdef ORBISLINK_HAS_NOVA
	if(step_ == QLatin1String("warn"))
		return askUsers();
	if(step_ != QLatin1String("confirm") || !secrets_ || user_ < 0)
		return;
	const Console console = host_.console();
	setStep(QStringLiteral("registering"), tr("Registering this PC… The console shows a notice on the TV."));
	const int port = console.novaPort > 0 ? console.novaPort : kNovaBridgePort;
	std::thread([this, life = lifeline_, link = link_, secrets = secrets_, generation = generation_, id = console.id.toStdString(),
					host = console.address.toStdString(), port, known = host_.identity()]() {
		NovaRegistrationPin pin;
		const NovaLinkResult result = link->beginRegistration(host, static_cast<uint16_t>(port),
			NovaCredentialStore(NovaCredentialStore::defaultPath()).load(id, host), known, &pin);
		const auto box = std::make_shared<Secrets>(); // wiped too when nobody waits for it any more
		box->pin = pin;
		wipeText(&pin.pin);
		life->post([this, generation, result, box]() {
			if(generation != generation_ || !secrets_)
				return;
			note(result);
			if(!result.ok)
			{
				const auto [text, next] = explain(result);
				letGo();
				setStep(QStringLiteral("failed"), text, next);
				return;
			}
			secrets_->pin = box->pin;
			const std::shared_ptr<Secrets> mine = secrets_; // its end may come before this returns
			if(!host_.registerConsole(mine->pin.pin, mine->users[static_cast<size_t>(user_)].accountId))
				registrationEnded(false, tr("Remote Play is on with another console. Close that session first."));
		});
	}).detach();
#endif
}

void PrepareController::registrationEnded(bool ok, const QString &message)
{
#ifdef ORBISLINK_HAS_NOVA
	if(abandoned_ > 0)
	{
		--abandoned_;
		return;
	}
	if(step_ != QLatin1String("registering") || !secrets_ || secrets_->pin.pin.empty())
		return; // one made by hand
	++generation_;
	if(link_)
		std::thread([link = std::move(link_)]() {
			std::optional<bool> registered;
			note(link->endRegistration(&registered));
		}).detach();
	letGo();
	if(ok)
		setStep(QStringLiteral("done"), tr("This PC is registered. Remote Play opens from now on without a PIN."));
	else
		setStep(QStringLiteral("failed"), message, QStringLiteral("again"));
	refresh();
#else
	Q_UNUSED(ok)
	Q_UNUSED(message)
#endif
}

} // namespace orbislink
