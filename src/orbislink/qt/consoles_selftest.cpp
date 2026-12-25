// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/consoles_selftest.h"

#include "orbislink/qt/app_controller.h"
#include "orbislink/settings/settings_store.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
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

void run(AppController &controller)
{
	auto handled = std::make_shared<int>(0);
	auto said = std::make_shared<QString>();
	QObject::connect(&controller, &AppController::notify, &controller,
		[said](const QString &, const QString &message, bool) { *said = message; });
	const auto taskOf = [&controller](const QString &title) {
		QueueModel *const model = controller.queue();
		for(int row = 0; row < model->rowCount(); ++row)
			if(model->data(model->index(row, 0), QueueModel::TitleRole).toString() == title)
				return model->data(model->index(row, 0), QueueModel::TaskIdRole).toString();
		return QString();
	};
	const auto print = [&controller, handled, said, last = QByteArray()]() mutable {
		QueueModel *const model = controller.queue();
		QJsonArray jobs;
		for(int row = 0; row < model->rowCount(); ++row)
			jobs.append(QJsonObject { { QStringLiteral("title"), model->data(model->index(row, 0), QueueModel::TitleRole).toString() },
				{ QStringLiteral("state"), model->data(model->index(row, 0), QueueModel::StateRole).toString() } });
		QJsonArray files;
		for(int row = 0; row < controller.files()->rowCount(); ++row)
			files.append(controller.files()->data(controller.files()->index(row, 0), FtpModel::NameRole).toString());
		QJsonObject saved;
		for(const ConsoleEntry &console : controller.settings().consoles)
			saved.insert(QString::fromStdString(console.name), QString::fromStdString(console.address));
		const QByteArray line = QJsonDocument(QJsonObject { { QStringLiteral("saved"), saved }, { QStringLiteral("handled"), *handled },
			{ QStringLiteral("inUse"), controller.consoleAddress() }, { QStringLiteral("ftp"), controller.canUseFtp() },
			{ QStringLiteral("installer"), controller.canInstallDirectly() }, { QStringLiteral("busy"), controller.queueBusy() },
			{ QStringLiteral("jobs"), jobs }, { QStringLiteral("files"), files }, { QStringLiteral("said"), *said } }).toJson(QJsonDocument::Compact);
		if(line == last)
			return;
		last = line;
		puts(line.constData());
		fflush(stdout);
	};
	auto *const watch = new QTimer(&controller);
	QObject::connect(watch, &QTimer::timeout, &controller, print);
	watch->start(50);

	std::thread([&controller, handled, taskOf]() {
		for(std::string line; std::getline(std::cin, line);)
			QMetaObject::invokeMethod(&controller, [&controller, handled, taskOf, text = QString::fromStdString(line)]() {
				const QString command = text.section(QLatin1Char(' '), 0, 0), what = text.section(QLatin1Char(' '), 1);
				if(command == QLatin1String("list"))
					controller.ftpRefresh();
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
				else if(command == QLatin1String("type")) // another address in the settings, for the console in use
					controller.applySettings({ { QStringLiteral("consoleAddress"), what } });
				else if(command == QLatin1String("forget"))
					controller.removeConsole(what);
				else if(command == QLatin1String("quit"))
					QCoreApplication::quit();
				++*handled;
			}, Qt::QueuedConnection);
	}).detach();
}

} // namespace orbislink::consolesselftest
