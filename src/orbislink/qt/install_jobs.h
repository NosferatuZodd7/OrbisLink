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

// A file copied to the console and nothing else: no package, or one that is only to be there. `installsAfter`: what the
// settings say of a copy that says nothing of its own.
inline bool onlyCopied(const QVariantMap &row, bool installsAfter)
{
	const QString after = row.value(QStringLiteral("after")).toString();
	return !row.value(QStringLiteral("install")).toBool()
		&& (row.value(QStringLiteral("kind")).toString().isEmpty() || after == QLatin1String("nothing") || (after.isEmpty() && !installsAfter));
}

inline bool jobEnded(const QString &state)
{
	return state == QLatin1String("completed") || state == QLatin1String("error") || state == QLatin1String("cancelled");
}

} // namespace orbislink
