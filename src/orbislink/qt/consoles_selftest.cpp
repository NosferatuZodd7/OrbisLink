// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/consoles_selftest.h"

#include "orbislink/qt/app_controller.h"
#include "orbislink/qt/library_controller.h"
#include "orbislink/qt/store_controller.h"
#include "orbislink/settings/settings_store.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QTimer>
#include <QWindow>
#include <cstdio>
#include <iostream>
#include <memory>
#include <string>
#include <thread>

namespace orbislink::consolesselftest {

std::vector<Sighting> everyoneWhoAnswers()
{
	std::vector<Sighting> all;
	QFile in(QString::fromStdString(SettingsStore::defaultDirectory() + "/who-answers.json"));
	if(!in.open(QIODevice::ReadOnly))
		return all;
	const QJsonObject said = QJsonDocument::fromJson(in.readAll()).object();
	for(auto it = said.constBegin(); it != said.constEnd(); ++it)
		all.push_back({ it.key().toStdString(), it.value().toString().toStdString() });
	return all;
}

std::string whoAnswers(const std::string &address)
{
	for(const Sighting &one : everyoneWhoAnswers())
		if(one.address == address)
			return one.id;
	return std::string();
}

// The window that asks about names already on the console.
static QObject *uploadQuestion()
{
	static QPointer<QObject> dialog;
	const auto windows = QGuiApplication::allWindows();
	for(const QWindow *window : windows)
		for(QObject *child : dialog ? QObjectList() : window->findChildren<QObject *>())
			if(QByteArray(child->metaObject()->className()).startsWith("UploadConflictDialog"))
				dialog = child;
	return dialog;
}

void run(AppController &controller, LibraryController &library, StoreController &store)
{
	auto handled = std::make_shared<int>(0);
	auto said = std::make_shared<QString>();
	QObject::connect(&controller, &AppController::notify, &controller,
		[said](const QString &, const QString &message, bool) { *said = message; });
	QObject::connect(&store, &StoreController::finished, &controller, [said](const QString &message, bool) { *said = message; });
	const auto taskOf = [&controller](const QString &title) {
		QueueModel *const model = controller.queue();
		for(int row = 0; row < model->rowCount(); ++row)
			if(model->data(model->index(row, 0), QueueModel::TitleRole).toString() == title)
				return model->data(model->index(row, 0), QueueModel::TaskIdRole).toString();
		return QString();
	};
	const auto print = [&controller, &library, &store, handled, said, last = QByteArray()]() mutable {
		QueueModel *const model = controller.queue();
		const QVariantList rows = model->rows();
		QJsonArray jobs;
		for(int row = 0; row < model->rowCount(); ++row)
			jobs.append(QJsonObject { { QStringLiteral("title"), model->data(model->index(row, 0), QueueModel::TitleRole).toString() },
				{ QStringLiteral("state"), model->data(model->index(row, 0), QueueModel::StateRole).toString() },
				{ QStringLiteral("message"), model->data(model->index(row, 0), QueueModel::MessageRole).toString() },
				{ QStringLiteral("console"), rows.at(row).toMap().value(QStringLiteral("console")).toString() },
				{ QStringLiteral("down"), model->data(model->index(row, 0), QueueModel::CanMoveDownRole).toBool() } });
		QJsonArray files;
		for(int row = 0; row < controller.files()->rowCount(); ++row)
			files.append(controller.files()->data(controller.files()->index(row, 0), FtpModel::NameRole).toString());
		QJsonObject saved;
		for(const ConsoleEntry &console : controller.settings().consoles)
			saved.insert(QString::fromStdString(console.name), QString::fromStdString(console.address));
		QJsonObject offered; // what the stores have, and the version of it that the console has
		const QVariantList apps = store.apps();
		for(const QVariant &app : apps)
			offered.insert(app.toMap().value(QStringLiteral("titleId")).toString(), app.toMap().value(QStringLiteral("installedVersion")).toString());
		QJsonArray nexHen; // nexHEN's own queue, as the panel shows it
		const QVariantList listed = controller.nexHenQueue();
		for(const QVariant &item : listed)
			nexHen.append(item.toMap().value(QStringLiteral("target")).toString());
		QJsonArray copies; // to this PC
		const QVariantList cards = library.jobs();
		for(const QVariant &card : cards)
			copies.append(card.toMap().value(QStringLiteral("state")).toString());
		const QObject *const question = uploadQuestion();
		const QString asked = question && question->property("opened").toBool()
			? question->property("item").toMap().value(QStringLiteral("suggestion")).toString() : QString();
		const QByteArray line = QJsonDocument(QJsonObject { { QStringLiteral("saved"), saved }, { QStringLiteral("handled"), *handled },
			{ QStringLiteral("inUse"), controller.consoleAddress() }, { QStringLiteral("ftp"), controller.canUseFtp() },
			{ QStringLiteral("installer"), controller.canInstallDirectly() },
			// A question still closing has not sent its answers yet.
			{ QStringLiteral("busy"), controller.workLeft() || (question && question->property("visible").toBool()) },
			{ QStringLiteral("block"), controller.consoleSwitchBlock() }, { QStringLiteral("paused"), controller.queuePaused() },
			{ QStringLiteral("jobs"), jobs }, { QStringLiteral("files"), files }, { QStringLiteral("nexHen"), nexHen },
			{ QStringLiteral("store"), offered }, { QStringLiteral("getting"), store.working() }, { QStringLiteral("said"), *said },
			{ QStringLiteral("asked"), asked },
			{ QStringLiteral("askedFor"), question ? question->property("whose").toString() : QString() },
			{ QStringLiteral("copies"), copies },
			{ QStringLiteral("status"), controller.statusMessage() } }).toJson(QJsonDocument::Compact);
		if(line == last)
			return;
		last = line;
		puts(line.constData());
		fflush(stdout);
	};
	auto *const watch = new QTimer(&controller);
	QObject::connect(watch, &QTimer::timeout, &controller, print);
	watch->start(50);

	std::thread([&controller, &library, &store, handled, taskOf]() {
		for(std::string line; std::getline(std::cin, line);)
			QMetaObject::invokeMethod(&controller, [&controller, &library, &store, handled, taskOf, text = QString::fromStdString(line)]() {
				const QString command = text.section(QLatin1Char(' '), 0, 0), what = text.section(QLatin1Char(' '), 1);
				if(command == QLatin1String("list"))
					controller.ftpRefresh();
				else if(command == QLatin1String("check"))
					controller.checkServices(false);
				else if(command == QLatin1String("nexhen")) // its list read, as the panel does every 2 s
					controller.refreshNexHenQueue();
				else if(command == QLatin1String("use"))
					controller.selectConsole(what);
				else if(command == QLatin1String("send") || command == QLatin1String("install"))
					controller.addPaths({ what }, command == QLatin1String("send") ? 1 : 0,
						command == QLatin1String("send") ? controller.ftpPath() : QString());
				else if(command == QLatin1String("install-on") || command == QLatin1String("send-to")) // "<its address> <file>"
				{
					const QString address = what.section(QLatin1Char(' '), 0, 0), file = what.section(QLatin1Char(' '), 1);
					for(const ConsoleEntry &console : controller.settings().consoles)
						if(console.address == address.toStdString() && command == QLatin1String("send-to"))
							controller.sendTo(file, controller.ftpPath(), false, console.id);
						else if(console.address == address.toStdString())
							controller.installOn(console.id, file);
				}
				else if(command == QLatin1String("install-there")) // a package of the console's own disk
					controller.installFromConsole(what);
				else if(command == QLatin1String("cancel"))
					controller.cancelTask(taskOf(what));
				else if(command == QLatin1String("answer")) // to the question about a name already there
					QMetaObject::invokeMethod(uploadQuestion(), "answer", Q_ARG(QVariant, what));
				else if(command == QLatin1String("pause"))
					controller.pauseQueue();
				else if(command == QLatin1String("resume"))
					controller.resumeQueue();
				else if(command == QLatin1String("store"))
					store.refresh();
				else if(command == QLatin1String("get"))
					store.install(what);
				else if(command == QLatin1String("retry"))
					controller.retryTask(taskOf(what));
				else if(command == QLatin1String("move"))
				{
					const QString from = what.section(QLatin1Char(' '), 0, 0), to = what.section(QLatin1Char(' '), 1);
					QString name;
					for(const ConsoleEntry &console : controller.settings().consoles)
						if(console.address == from.toStdString())
							name = QString::fromStdString(console.name);
					controller.updateConsole(from, name, to);
					controller.rememberConsoleType(to, false, QString::fromStdString(whoAnswers(to.toStdString()))); // as the main page does
				}
				else if(command == QLatin1String("set")) // "<one of the settings> <its value>", or nothing: saved as they are
					controller.applySettings(what.isEmpty() ? QVariantMap()
						: QVariantMap { { what.section(QLatin1Char(' '), 0, 0), what.section(QLatin1Char(' '), 1) } });
				else if(command == QLatin1String("copy"))
				{
					const QString file = what.section(QLatin1Char(' '), 2, 2), folder = what.section(QLatin1Char(' '), 3);
					const QString name = QFileInfo(file).fileName();
					library.copyToPc(QFileInfo(file).completeBaseName(), QString(), folder,
						{ { file, folder + QLatin1Char('/') + name, what.section(QLatin1Char(' '), 1, 1).toLongLong(), QStringLiteral("game") } },
						what.section(QLatin1Char(' '), 0, 0));
				}
				else if(command == QLatin1String("download")) // as the Files page: "<the size it lists> <folder here> <file of the console>"
					library.download({ QVariantMap { { QStringLiteral("path"), what.section(QLatin1Char(' '), 2) },
						{ QStringLiteral("size"), what.section(QLatin1Char(' '), 0, 0).toDouble() } } }, what.section(QLatin1Char(' '), 1, 1));
				else if(command == QLatin1String("drag")) // "<the size it lists> <file of the console>"
					controller.ftpPrepareForDrag(what.section(QLatin1Char(' '), 1), QFileInfo(what).fileName(),
						what.section(QLatin1Char(' '), 0, 0).toLongLong());
				else if(command == QLatin1String("carry")) // "<folder of the console> <what to move there>"
					controller.ftpMove(what.section(QLatin1Char(' '), 1), what.section(QLatin1Char(' '), 0, 0));
				else if(command == QLatin1String("go-on"))
				{
					const QVariantList jobs = library.jobs();
					for(const QVariant &job : jobs)
						if(job.toMap().value(QStringLiteral("name")).toString() == what)
							library.retryJob(job.toMap().value(QStringLiteral("id")).toString());
				}
				else if(command == QLatin1String("forget"))
					controller.removeConsole(what);
				else if(command == QLatin1String("quit"))
					QCoreApplication::exit(0); // as it is: nothing asks about what still runs
				++*handled;
			}, Qt::QueuedConnection);
	}).detach();
}

} // namespace orbislink::consolesselftest
