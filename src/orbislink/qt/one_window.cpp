// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/one_window.h"

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QLocalSocket>
#include <QThread>
#include <QTimer>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace orbislink {

OneWindow::~OneWindow()
{
	server_.close();
#ifdef _WIN32
	if(file_)
		CloseHandle(file_);
#else
	if(file_ >= 0)
		::close(file_);
#endif
}

// False: another process has it (`taken`), or it cannot be locked at all.
bool OneWindow::lock(const QString &path, bool *taken)
{
	*taken = false;
#ifdef _WIN32
	if(!file_)
	{
		const HANDLE file = CreateFileW(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(path).utf16()),
			GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS,
			FILE_ATTRIBUTE_NORMAL, nullptr);
		if(file == INVALID_HANDLE_VALUE)
			return false;
		file_ = file;
	}
	OVERLAPPED where {};
	if(LockFileEx(file_, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &where))
		return true;
	*taken = GetLastError() == ERROR_LOCK_VIOLATION;
#else
	// Not left open in the programs this one starts, which would keep it.
	if(file_ < 0)
		file_ = ::open(QFile::encodeName(path).constData(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
	if(file_ < 0)
		return false;
	if(::flock(file_, LOCK_EX | LOCK_NB) == 0)
		return true;
	*taken = errno == EWOULDBLOCK;
#endif
	return false;
}

OneWindow::Start OneWindow::start(const QString &folder, int patienceMs)
{
	QDir().mkpath(folder);
	const QString path = QDir(folder).filePath(QStringLiteral("window.lock"));
	const QString place = QDir(folder).absolutePath();
	QString name = QStringLiteral("orbislink-")
		+ QString::fromLatin1(QCryptographicHash::hash(place.toUtf8(), QCryptographicHash::Sha256).toHex().left(24));
#ifndef _WIN32
	// In the folder itself: in the temporary one, which all share, another user could take the name first. A socket's path has
	// room for some hundred characters.
	if(const QString own = place + QStringLiteral("/window.sock"); QFile::encodeName(own).size() <= 100)
		name = own;
#endif
	QElapsedTimer since;
	since.start();
	do
	{
		bool taken = false;
		if(lock(path, &taken))
		{
			// What one that crashed left behind has nobody listening.
			QLocalServer::removeServer(name);
			server_.setSocketOptions(QLocalServer::UserAccessOption);
			connect(&server_, &QLocalServer::newConnection, this, [this]() {
				while(QLocalSocket *const other = server_.nextPendingConnection())
				{
					connect(other, &QLocalSocket::disconnected, other, &QObject::deleteLater);
					// In a moment: told to close at the same time, it is closing by then, and the other one opens.
					QTimer::singleShot(100, other, [this, other]() {
						if(!server_.isListening())
							return;
						if(!toFront_ || !toFront_())
							return other->disconnectFromServer(); // it asks again at once
						other->write("shown\n");
						other->flush();
					});
				}
			});
			if(!server_.listen(name))
				qWarning("One window: nobody can ask this one to come to the front (%s).", qPrintable(server_.errorString()));
			return Start::First;
		}
		if(!taken)
		{
			// A folder where nothing can be locked (some network drives): it opens, as it always did.
			qWarning("One window: %s cannot be locked.", qPrintable(path));
			return Start::First;
		}
#ifdef _WIN32
		// Only the program the person has just opened may bring a window to the front, and it may let the other one.
		AllowSetForegroundWindow(ASFW_ANY);
#endif
		QLocalSocket other;
		other.connectToServer(name);
		if(other.waitForConnected(500) && other.waitForReadyRead(2000) && other.readAll().startsWith("shown"))
			return Start::Shown;
		QThread::msleep(200);
	} while(since.elapsed() < patienceMs);
	return Start::Silent;
}

} // namespace orbislink
