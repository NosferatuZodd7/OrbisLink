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
// are translated up to the value, which stays as it came; those naming a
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
			return translated + QString::fromStdString(message.substr(pos));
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
