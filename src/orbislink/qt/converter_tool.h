// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The programs that make a PS5 package or image of a game, each run as a
// program of its own: ps5upload's converter (pkg/ps5_converter.h) and Packwright.

#include "orbislink/pkg/ps5_converter.h"

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <functional>

namespace orbislink {

class ConverterTool
{
public:
	enum class Kind
	{
		None,
		Ps5upload,
		Packwright,
	};
	struct Found
	{
		Kind kind = Kind::None;
		QString program;
		// Set: the one downloaded here, which is only run with its SHA-256 right.
		const ConverterRelease *own = nullptr;
		// The one chosen was moved, or its drive is not there: an installed Packwright takes its place, nothing else unasked.
		bool chosenGone = false;
	};

	// Where the one downloaded here is kept.
	static QString ownFolder();
	// The one to use: what the user chose, the one downloaded here, Packwright,
	// the one of ps5upload's app on this PC. `ownFirst`: the one downloaded here
	// before the one chosen (asked for after it). Programs are asked what
	// they are, so never on the interface's thread; `stop` gives up.
	static Found find(const QString &chosen, bool ownFirst, const std::function<bool()> &stop);
	// The release to download before converting, given what find() found; null for none.
	static const ConverterRelease *toFetch(const Found &found, bool ownFirst);
	// What a program is, by what it says (kept while the file stays the same).
	static Kind ask(const QString &program, const std::function<bool()> &stop);
	// Packwright's program: the one chosen, else where its installers put it,
	// else on the PATH; "" when it is not there. Nothing is asked.
	static QString findPackwright(const QString &configured);

	struct End
	{
		bool started = false;
		bool stopped = false;
		bool crashed = false;
		int code = -1;
		QString problem; // why it did not start
	};
	// Runs a program until it ends or `stop`, asked often, is true: then it ends
	// with whatever it started. `line` gets each line it says; `log` is true for
	// those of its error output, unless `merged`.
	static End run(const QString &program, const QStringList &arguments, bool merged, const std::function<bool()> &stop,
		const std::function<void(const QString &line, bool log)> &line);
};

} // namespace orbislink
