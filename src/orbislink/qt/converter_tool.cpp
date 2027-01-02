// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/converter_tool.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QProcess>
#include <QStandardPaths>

#ifdef Q_OS_UNIX
#include <signal.h>
#include <unistd.h>
#endif

namespace orbislink {

namespace {

bool runnable(const QString &path)
{
	const QFileInfo file(path);
	return file.isFile() && (file.isExecutable() || path.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive)
		|| path.endsWith(QStringLiteral(".cmd"), Qt::CaseInsensitive)
		|| path.endsWith(QStringLiteral(".bat"), Qt::CaseInsensitive));
}

// The program a choice names: itself, or in a folder the first of `names`.
QString programAt(const QString &chosen, const QStringList &names)
{
	if(chosen.isEmpty())
		return {};
	if(!QFileInfo(chosen).isDir())
		return runnable(chosen) ? QDir::toNativeSeparators(chosen) : QString();
	for(const QString &name : names)
		if(runnable(QDir(chosen).filePath(name)))
			return QDir::toNativeSeparators(QDir(chosen).filePath(name));
	return {};
}

} // namespace

QString ConverterTool::ownFolder()
{
	return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)).filePath(QStringLiteral("converter"));
}

ConverterTool::Found ConverterTool::find(const QString &chosen, bool ownFirst, const std::function<bool()> &stop)
{
	Found own;
	for(const ConverterRelease &release : converterReleases())
	{
		// Its SHA-256 is read before each run; here, whether it is there.
		const QFileInfo file(QString::fromStdString(converterPath(ownFolder().toStdString(), release)));
		if(own.own || !file.isFile() || file.size() != release.size)
			continue;
		own.kind = Kind::Ps5upload;
		own.own = &release;
		own.program = QDir::toNativeSeparators(file.filePath());
	}
	if(own.own && ownFirst)
		return own;

	Found other;
	other.chosenGone = !ownFirst && !chosen.isEmpty() && !QFileInfo::exists(chosen);
	if(other.chosenGone)
	{
		other.program = findPackwright({});
		other.kind = other.program.isEmpty() ? Kind::None : Kind::Packwright;
		return other;
	}
	other.program = programAt(chosen, { QStringLiteral("ps5upload-engine.exe"), QStringLiteral("ps5upload-engine"),
		QStringLiteral("Packwright.exe"), QStringLiteral("Packwright"), QStringLiteral("packwright") });
	other.kind = other.program.isEmpty() ? Kind::None : ask(other.program, stop);
	if(other.kind != Kind::None)
		return other;
	if(own.own)
		return own;

	// Who has Packwright, and chose nothing, keeps it.
	other.program = findPackwright({});
	if(!other.program.isEmpty())
	{
		other.kind = Kind::Packwright;
		return other;
	}

	// ps5upload's app takes its converter out to its own local data, under another
	// name when the usual one is in use. An old one does not convert.
	const QDir app(QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation))
		.filePath(QStringLiteral("com.phantomptr.ps5upload/engine")));
	for(const QFileInfo &file : app.entryInfoList({ QStringLiteral("ps5upload-engine*") }, QDir::Files, QDir::Time))
	{
		other.program = QDir::toNativeSeparators(file.filePath());
		other.kind = runnable(other.program) ? ask(other.program, stop) : Kind::None;
		if(other.kind == Kind::Ps5upload)
			return other;
	}
	return {};
}

const ConverterRelease *ConverterTool::toFetch(const Found &found, bool ownFirst)
{
	if(converterReleases().empty() || found.chosenGone)
		return nullptr;
	const ConverterRelease *newest = &converterReleases().front();
	return found.kind == Kind::None || (found.own ? found.own != newest : ownFirst) ? newest : nullptr;
}

ConverterTool::Kind ConverterTool::ask(const QString &program, const std::function<bool()> &stop)
{
	static QMutex mutex;
	static QHash<QString, Kind> known;
	const QFileInfo file(program);
	const QString key = QStringLiteral("%1|%2|%3").arg(program).arg(file.size()).arg(file.lastModified().toMSecsSinceEpoch());
	{
		const QMutexLocker lock(&mutex);
		if(known.contains(key))
			return known.value(key);
	}
	// Its help on converting: a window of either app would open without the
	// "convert". One that says nothing of use in half a minute is another program.
	QString said;
	QElapsedTimer since;
	since.start();
	const End end = run(program, { QStringLiteral("convert"), QStringLiteral("--help") }, true,
		[&]() { return stop() || since.elapsed() > 30000 || said.size() > 64 * 1024; },
		[&said](const QString &line, bool) { said += line + QLatin1Char('\n'); });
	if(stop())
		return Kind::None;
	const Kind kind = said.contains(QStringLiteral("ps5upload-engine convert")) ? Kind::Ps5upload
		: said.contains(QStringLiteral("packwright"), Qt::CaseInsensitive)
			|| file.fileName().contains(QStringLiteral("packwright"), Qt::CaseInsensitive) ? Kind::Packwright
		: Kind::None;
	// One that did not start (held by an antivirus, say), or had not ended, is asked again the next time.
	if(!end.started || end.stopped)
		return kind;
	const QMutexLocker lock(&mutex);
	known.insert(key, kind);
	return kind;
}

QString ConverterTool::findPackwright(const QString &configured)
{
	const QString given = programAt(configured, { QStringLiteral("Packwright.exe"), QStringLiteral("Packwright"),
		QStringLiteral("packwright") });
	if(!given.isEmpty())
		return given;
	QStringList places;
#ifdef Q_OS_WIN
	// Its installer: per user (no administrator rights), or for everyone.
	places << QDir(qEnvironmentVariable("LOCALAPPDATA")).filePath(QStringLiteral("Programs/Packwright/Packwright.exe"))
		   << QDir(qEnvironmentVariable("ProgramFiles")).filePath(QStringLiteral("Packwright/Packwright.exe"));
#elif defined(Q_OS_MACOS)
	places << QStringLiteral("/Applications/Packwright.app/Contents/MacOS/Packwright");
#else
	// Its .deb, .rpm and Arch packages.
	places << QStringLiteral("/opt/packwright/Packwright") << QStringLiteral("/usr/bin/packwright");
#endif
	for(const QString &place : places)
		if(runnable(place))
			return QDir::toNativeSeparators(place);
	const QString onPath = QStandardPaths::findExecutable(QStringLiteral("packwright"));
	return onPath.isEmpty() ? QString() : QDir::toNativeSeparators(onPath);
}

ConverterTool::End ConverterTool::run(const QString &program, const QStringList &arguments, bool merged,
	const std::function<bool()> &stop, const std::function<void(const QString &line, bool log)> &line)
{
	End end;
	QProcess process;
	process.setProcessChannelMode(merged ? QProcess::MergedChannels : QProcess::SeparateChannels);
#ifdef Q_OS_UNIX
	// A group of its own: a launcher script's children go with it when it is stopped.
	process.setChildProcessModifier([]() { ::setsid(); });
#endif
	// Stopped with whatever it started (a .cmd's cmd.exe runs Packwright
	// as a child; so may a launcher script).
	auto stopAll = [&process]() {
		if(process.state() == QProcess::NotRunning)
			return;
#ifdef Q_OS_WIN
		QProcess::execute(QStringLiteral("taskkill"), { QStringLiteral("/PID"),
			QString::number(process.processId()), QStringLiteral("/T"), QStringLiteral("/F") });
#elif defined(Q_OS_UNIX)
		if(process.processId() > 0)
			::kill(-static_cast<pid_t>(process.processId()), SIGKILL);
#endif
		process.kill();
		process.waitForFinished(5000);
	};
#ifdef Q_OS_WIN
	if(program.endsWith(QStringLiteral(".cmd"), Qt::CaseInsensitive)
		|| program.endsWith(QStringLiteral(".bat"), Qt::CaseInsensitive))
	{
		// A .cmd runs through cmd.exe, which reads its own command line: /s
		// takes only the outer quotes off, so paths with spaces stay whole.
		QString text = QStringLiteral("/d /s /c \"\"") + program + QLatin1Char('"');
		for(const QString &argument : arguments)
			text += QStringLiteral(" \"") + argument + QLatin1Char('"');
		text += QLatin1Char('"');
		process.setProgram(QStringLiteral("cmd.exe"));
		process.setNativeArguments(text);
		process.start();
	}
	else
#endif
		process.start(program, arguments);
	if(!process.waitForStarted(15000))
	{
		end.problem = process.errorString();
		return end;
	}
	end.started = true;
	QByteArray pending[2];
	const auto read = [&](bool last) {
		for(const bool log : { false, true })
		{
			if(log && merged)
				break;
			QByteArray &text = pending[log];
			text += log ? process.readAllStandardError() : process.readAllStandardOutput();
			// A progress may come after a \r, its output not being a terminal.
			text.replace('\r', '\n');
			if(last)
				text += '\n';
			for(qsizetype at; (at = text.indexOf('\n')) >= 0; text.remove(0, at + 1))
				if(const QString said = QString::fromUtf8(text.left(at)).trimmed(); !said.isEmpty())
					line(said, log);
			if(text.size() > 1024 * 1024) // no line of theirs: what it is does not matter
				text.clear();
		}
	};
	while(process.state() != QProcess::NotRunning)
	{
		if(stop())
		{
			stopAll();
			end.stopped = true;
			return end;
		}
		process.waitForReadyRead(250);
		read(false);
	}
	process.waitForFinished(-1);
	read(true);
	end.crashed = process.exitStatus() == QProcess::CrashExit;
	end.code = end.crashed ? -1 : process.exitCode();
	return end;
}

} // namespace orbislink
