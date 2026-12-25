// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QObject>
#include <QStringList>
#include <QVariantList>

namespace orbislink {

class GamesController : public QObject
{
	Q_OBJECT
public:
	QStringList did;
	QVariantList conversions() const { return {}; }
	void convertFile(const QString &path, bool) { did << "convert " + path.section('/', -1); }
	void cancelConversion(const QString &id) { did << "cancel " + id; }
	void retryConversion(const QString &id) { did << "retry " + id; }
	void clearFinishedConversions() { did << "clear"; }
};

} // namespace orbislink
