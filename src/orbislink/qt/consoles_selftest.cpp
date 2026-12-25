// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/consoles_selftest.h"

#include "orbislink/qt/app_controller.h"

#include <QCoreApplication>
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
		const QByteArray line = QJsonDocument(QJsonObject { { QStringLiteral("handled"), *handled },
			{ QStringLiteral("inUse"), controller.consoleAddress() }, { QStringLiteral("ftp"), controller.canUseFtp() },
			{ QStringLiteral("installer"), controller.canInstallDirectly() }, { QStringLiteral("busy"), controller.queueBusy() },
			{ QStringLiteral("jobs"), jobs }, { QStringLiteral("said"), *said } }).toJson(QJsonDocument::Compact);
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
				if(command == QLatin1String("use"))
					controller.selectConsole(what);
				else if(command == QLatin1String("send") || command == QLatin1String("install"))
					controller.addPaths({ what }, command == QLatin1String("send") ? 1 : 0,
						command == QLatin1String("send") ? controller.ftpPath() : QString());
				else if(command == QLatin1String("retry"))
					controller.retryTask(taskOf(what));
				else if(command == QLatin1String("move"))
					controller.updateConsole(what.section(QLatin1Char(' '), 0, 0), QString(), what.section(QLatin1Char(' '), 1));
				else if(command == QLatin1String("forget"))
					controller.removeConsole(what);
				else if(command == QLatin1String("quit"))
					QCoreApplication::quit();
				++*handled;
			}, Qt::QueuedConnection);
	}).detach();
}

} // namespace orbislink::consolesselftest
