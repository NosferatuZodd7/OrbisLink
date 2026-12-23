// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QCoreApplication>
#include <QString>

#include <string>

namespace orbislink {

// Texts born outside Qt (queue, FTP, installer, Remote Play, updates) come
// in English, marked with QT_TRANSLATE_NOOP("Messages", ...) — see
// orbislink/common/tr.h. They are translated here, when they reach the
// interface.
//
// Those carrying a value at the end ("text: value" or "text (detail)")
// are translated up to the value, which stays as it came unless it is one
// of these texts too ("what failed: why (detail)"); those naming a
// file first ("name.pkg: text") have the text after the name translated.
inline QString translateMessage(const std::string &message)
{
	const QString original = QString::fromStdString(message);
	const QString whole = QCoreApplication::translate("Messages", message.c_str());
	if(whole != original)
		return whole;
	for(size_t pos = 0; pos < message.size(); ++pos)
	{
		const bool separator = message.compare(pos, 2, ": ") == 0 || message.compare(pos, 2, " (") == 0;
		if(!separator)
			continue;
		const std::string start = message.substr(0, pos);
		const QString translated = QCoreApplication::translate("Messages", start.c_str());
		if(translated != QString::fromStdString(start))
			return translated + (message[pos] == ':'
				? QStringLiteral(": ") + translateMessage(message.substr(pos + 2))
				: QString::fromStdString(message.substr(pos)));
	}
	const size_t named = message.find(": ");
	if(named != std::string::npos)
	{
		const std::string rest = message.substr(named + 2);
		const QString translated = QCoreApplication::translate("Messages", rest.c_str());
		if(translated != QString::fromStdString(rest))
			return QString::fromStdString(message.substr(0, named + 2)) + translated;
	}
	return original;
}

// A failure to reach a server, as it came (libcurl's words, an HTTP status,
// a message ending in either), said as what to check, in the interface's
// language. The raw text stays in the log and under the error's Details.
inline QString plainNetworkError(const QString &raw)
{
	const QString t = raw.toLower();
	auto has = [&t](const char *word) { return t.contains(QLatin1String(word)); };
	if(has("resolve"))
		return QCoreApplication::translate("Messages",
			"The server's name could not be found: check this PC's internet connection.");
	if(has("timeout") || has("timed out"))
		return QCoreApplication::translate("Messages", "The server took too long to answer: try again in a moment.");
	if(has("ssl") || has("certificate") || has("tls"))
		return QCoreApplication::translate("Messages",
			"A secure connection could not be made: check this PC's date and time.");
	if(has("receiving") || has("connection lost") || has("reset") || has("returned nothing") || has("empty reply"))
		return QCoreApplication::translate("Messages", "The connection was cut: try again.");
	if(has("http ") || has("answered"))
		return QCoreApplication::translate("Messages", "The server answered with an error: try again later.");
	return QCoreApplication::translate("Messages", "Check this PC's internet connection, then try again.");
}

// An account saved without a name is called "PSN account <n>" in the
// settings (normaliseAccounts); it is shown in the interface's language.
inline QString accountLabel(const std::string &label)
{
	const std::string fallback = "PSN account ";
	if(label.size() > fallback.size() && label.compare(0, fallback.size(), fallback) == 0
		&& label.find_first_not_of("0123456789", fallback.size()) == std::string::npos)
		return QCoreApplication::translate("Messages", "PSN account %1")
			.arg(QString::fromStdString(label.substr(fallback.size())));
	return QString::fromStdString(label);
}

} // namespace orbislink
