// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/library/install_rules.h"

#include <QString>
#include <QVariantMap>

namespace orbislink {

// A job of the queue (a row of QueueModel::rows()), as the rules of what goes to a console see it.
inline library::InstallPackage packageOfJob(const QVariantMap &row)
{
	const auto text = [&row](const char *key) { return row.value(QLatin1String(key)).toString().toStdString(); };
	library::InstallPackage package;
	package.kind = text("kind");
	package.titleId = text("titleId");
	package.title = text("title");
	package.version = text("version");
	package.label = text("label");
	package.size = static_cast<int64_t>(row.value(QStringLiteral("totalBytes")).toDouble());
	return package;
}

inline bool jobEnded(const QString &state)
{
	return state == QLatin1String("completed") || state == QLatin1String("error") || state == QLatin1String("cancelled");
}

} // namespace orbislink
