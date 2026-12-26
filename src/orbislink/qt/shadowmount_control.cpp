// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/shadowmount_control.h"

#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/net/http_client.h"
#include "orbislink/net/payload_sender.h"
#include "orbislink/payloads/payload_layout.h"
#include "orbislink/qt/payloads_controller.h"
#include "orbislink/shadowmount/smp_client.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>

#include <mutex>

namespace orbislink {
namespace shadowmount {

bool ask(const std::string &address, const std::string &route, const std::string &body)
{
	// Its API (port 10101, since 1.7) listens on any address by default, so
	// this goes straight to it; with "allow LAN access" off, or
	// api_bind_address=127.0.0.1, it listens only on the PS5 itself and does
	// not answer here, nor does a version before 1.7. A short wait: the caller
	// then starts it again instead.
	// Its own answer only (a JSON reply with status 0), from the console's
	// IPv4 address: anything else on that port does not count as it.
	return smp::Client(address, smp::kDefaultPort).call(route, body).ok();
}

Restart restart(const FtpClient::Config &config, const std::string &address, const std::atomic<bool> *cancel,
	bool download)
{
	// One at a time: two images landing together (or a library mount meanwhile)
	// would share the ELF's temporary file and start it twice.
	static std::mutex running;
	std::lock_guard<std::mutex> once(running);
	// Its file on the console, where the payload managers keep it.
	FtpClient ftp(config);
	std::vector<std::string> folders;
	std::vector<std::string> nested; // Payload Manager's: a folder per payload, looked in last
	for(const payloads::Folder &folder : payloads::folders(payloads::Kind::Ps5))
		(folder.nested ? nested : folders).push_back(folder.path);
	folders.push_back("/data/shadowmount");
	for(size_t i = 0; i < nested.size(); ++i)
	{
		std::vector<FtpEntry> entries;
		if(!ftp.list(nested[i], &entries).ok)
			continue;
		for(const FtpEntry &entry : entries)
			if(entry.isDirectory && entry.name != "." && entry.name != "..")
				(payloads::holdsSlots(entry.name) ? nested : folders).push_back(entry.path);
	}
	std::string found;
	for(const std::string &folder : folders)
	{
		std::vector<FtpEntry> entries;
		if(!ftp.list(folder, &entries).ok)
			continue;
		for(const FtpEntry &entry : entries)
			if(!entry.isDirectory && startsWith(toLower(entry.name), "shadowmount") && endsWith(toLower(entry.name), ".elf"))
				found = entry.path;
		if(!found.empty())
			break;
	}
	std::vector<uint8_t> bytes;
	if(!found.empty())
	{
		const QString local = QDir(QDir::tempPath()).filePath(
			QStringLiteral("orbislink-smp-%1.elf").arg(QCoreApplication::applicationPid()));
		if(ftp.download(found, local.toStdString()).ok)
		{
			QFile file(local);
			if(file.open(QIODevice::ReadOnly))
			{
				const QByteArray data = file.readAll();
				bytes.assign(data.constData(), data.constData() + data.size());
			}
		}
		QFile::remove(local);
	}
	if(bytes.empty() && !download)
	{
		logInfo("ShadowMountPlus: its file is not on the console; nothing is downloaded without a yes.");
		return Restart::NotOnConsole;
	}
	QString why;
	if(bytes.empty()
		&& !PayloadsController::fetchFromLibrary(QStringLiteral("ShadowMountPlus"), cancel, &bytes, nullptr, &why, true))
	{
		logWarning("ShadowMountPlus could not be started again: " + why.toStdString());
		return Restart::Failed;
	}
	PayloadSender::Options options;
	options.mayChange = config.mayChange;
	options.listenMs = 1500;
	options.cancel = cancel;
	const PayloadSender::Result sent = PayloadSender::send(address, payloads::loaderPort(payloads::Kind::Ps5, "ShadowMountPlus.elf"), bytes, options);
	if(!sent.sent)
	{
		logWarning("ShadowMountPlus could not be started again: " + sent.error);
		return Restart::Failed;
	}
	logInfo("ShadowMountPlus started again (" + (found.empty() ? std::string("from the payload library") : found)
		+ "), on request.");
	return Restart::Started;
}

bool rescan(const std::string &address)
{
	return ask(address, "/api/v1/scan", "{\"reset_attempts\":true}");
}

} // namespace shadowmount
} // namespace orbislink
