// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/nova/nova_installer.h"

#include "orbislink/common/log.h"
#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"
#include "orbislink/installer/error_codes.h"
#include "orbislink/providers/console_provider.h"

#include <algorithm>
#include <mutex>

namespace orbislink {
namespace {

using provider::ErrorKind;

constexpr int64_t kListEveryMs = 2000; // PROTOCOL.md §10.12: not more often
constexpr size_t kLongestTitle = 120;

const char *const kNotOffered = QT_TRANSLATE_NOOP("Messages", "NOVA only installs here: this is not something it does.");
const char *const kNotRunning = QT_TRANSLATE_NOOP("Messages", "The part of NOVA that installs is not running on the console.");

// The queue names an entry with a text, and the app an install with a number: always the same one for the same text.
int numberOf(const std::string &id)
{
	uint32_t hash = 2166136261u;
	for(const unsigned char c : id)
		hash = (hash ^ c) * 16777619u;
	return static_cast<int>(hash & 0x7fffffffu);
}

// No longer than the queue takes, and no letter cut in two.
std::string shortened(std::string title)
{
	if(title.size() <= kLongestTitle)
		return title;
	size_t end = kLongestTitle;
	while(end > 0 && (static_cast<unsigned char>(title[end]) & 0xc0) == 0x80)
		--end;
	title.resize(end);
	return title;
}

class NovaInstaller : public provider::InstallOnlyBackend
{
public:
	NovaInstaller(std::string host, uint16_t port, std::function<NovaDeviceCredential()> credential, provider::NovaIdentity known)
		: InstallOnlyBackend(kNotOffered), host_(std::move(host)), port_(port), credential_(std::move(credential)), known_(std::move(known))
	{
	}

	std::string name() const override { return "NOVA"; }
	std::string endpoint() const override { return "ws://" + host_ + ":" + std::to_string(port_); }
	bool installsFromConsole() const override { return true; }
	bool onlyFromConsole() override { return true; }
	std::vector<std::string> atWorkOn() override
	{
		std::lock_guard<std::mutex> lock(mutex_);
		std::vector<std::string> paths;
		if(look().ok)
			for(const NovaInstall &row : queue_.rows)
				if(!row.over())
					paths.push_back((row.place == "pkg" ? "/data/pkg/" : "/data/orbislink/staging/") + row.path);
		return paths;
	}

	bool probe(std::string *detail) override
	{
		std::lock_guard<std::mutex> lock(mutex_);
		const InstallerResult result = look();
		if(detail)
			*detail = result.ok ? "NOVA's queue of installs" : result.message;
		return result.ok;
	}

	InstallerResult installDirect(const std::vector<std::string> &packages, InstallTaskHandle *handle) override
	{
		std::lock_guard<std::mutex> lock(mutex_);
		NovaInstall package;
		if(packages.size() != 1 || !handle || !novaPlaceOf(packages.front(), &package.place, &package.path))
			return InstallerResult::error(ErrorKind::NotSupported, QT_TRANSLATE_NOOP("Messages",
				"NOVA installs only packages that are on the console, in /data/pkg or where this app sends them."));
		package.size = handle->size;
		package.contentId = handle->contentId;
		package.title = shortened(handle->name.empty() ? package.path.substr(package.path.rfind('/') + 1) : handle->name);
		std::string id;
		const NovaLinkResult added = link_.addInstall(host_, port_, credential_(), known_, package, &id);
		listedAt_ = -1;
		if(!added.ok && (added.code == "TRANSPORT_ERROR" || added.code == "DEADLINE_EXCEEDED" || added.code == "CANCELLED") && look().ok)
			// It may have been taken all the same: then it is there, and is not asked for twice.
			for(const NovaInstall &row : queue_.rows)
				if(!row.over() && row.place == package.place && row.path == package.path && row.size == package.size)
					id = row.id;
		if(id.empty())
		{
			InstallerResult result = said(added);
			if(added.code == "NOT_FOUND")
				result.message = QT_TRANSLATE_NOOP("Messages", "NOVA did not find that package on the console as it was sent.");
			else if(added.code == "CONFLICT")
				result.message = QT_TRANSLATE_NOOP("Messages", "The console's queue of installs is full. Try again when some have ended.");
			else if(added.code == "INVALID_REQUEST")
				result.message = QT_TRANSLATE_NOOP("Messages", "NOVA does not take this package: its name, its size or its content ID.");
			return result;
		}
		handle->taskId = numberOf(id);
		logInfo("NOVA: " + package.path + " is in the console's queue of installs.");
		return InstallerResult::success();
	}

	InstallerResult taskProgress(int taskId, TaskProgress *progress) override
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(const InstallerResult looked = look(); !looked.ok)
			return looked;
		const NovaInstall *row = find(taskId);
		if(!row)
			return InstallerResult::failure(QT_TRANSLATE_NOOP("Messages", "The console's queue no longer lists this install."));
		if(!progress)
			return InstallerResult::success();
		using State = NovaInstall::State;
		progress->waiting = row->state == State::Waiting;
		progress->handedOver = row->state == State::Handed;
		progress->reportedPercent = row->state == State::Installed ? 100 : std::clamp(row->progress * 100, 0.0, 99.9);
		if(row->state == State::Failed || row->state == State::Cancelled)
		{
			progress->errorResult = static_cast<int32_t>(row->consoleCode);
			progress->errorText = novaInstallProblem(*row);
		}
		return InstallerResult::success();
	}

	InstallerResult stopTask(int taskId) override
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(const InstallerResult looked = look(); !looked.ok)
			return looked;
		const NovaInstall *row = find(taskId);
		if(!row)
			return InstallerResult::failure(QT_TRANSLATE_NOOP("Messages", "The console's queue no longer lists this install."));
		const NovaLinkResult stopped = link_.installs(host_, port_, credential_(), known_, NovaQueueAction::Cancel, row->id, nullptr);
		listedAt_ = -1;
		return said(stopped);
	}
	// The list keeps the ones that ended by itself, and every device sees it.
	InstallerResult unregisterTask(int) override { return InstallerResult::success(); }

	InstallerResult followAgain(int taskId, const std::string &path) override
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(const InstallerResult looked = look(); !looked.ok)
			return looked;
		std::string place, under;
		const NovaInstall *row = novaPlaceOf(path, &place, &under) ? find(taskId) : nullptr;
		return row && row->place == place && row->path == under ? InstallerResult::success()
																 : IInstallerBackend::followAgain(taskId, path);
	}

private:
	static InstallerResult said(const NovaLinkResult &result)
	{
		if(result.ok)
			return InstallerResult::success();
		// Nothing there installs: as an installer that does not answer, so the app's queue waits for it.
		if(result.code == "CAPABILITY_UNAVAILABLE" || result.code == "CAPABILITY_UNSUPPORTED")
			return InstallerResult::error(ErrorKind::Unreachable, kNotRunning);
		return InstallerResult::error(result.code == "DEADLINE_EXCEEDED" ? ErrorKind::Unreachable : result.kind, "NOVA: " + result.message);
	}

	// Reads the list, or has read it a moment ago.
	InstallerResult look()
	{
		const int64_t now = monotonicMillis();
		if(listedAt_ >= 0 && now - listedAt_ < kListEveryMs)
			return listed_;
		listed_ = said(link_.installs(host_, port_, credential_(), known_, NovaQueueAction::List, std::string(), &queue_));
		listedAt_ = now;
		return listed_;
	}

	const NovaInstall *find(int taskId) const
	{
		for(const NovaInstall &row : queue_.rows)
			if(numberOf(row.id) == taskId)
				return &row;
		return nullptr;
	}

	const std::string host_;
	const uint16_t port_;
	const std::function<NovaDeviceCredential()> credential_;
	const provider::NovaIdentity known_;
	std::mutex mutex_; // all below
	NovaLink link_;
	NovaInstalls queue_;
	InstallerResult listed_;
	int64_t listedAt_ = -1;
};

} // namespace

std::shared_ptr<IInstallerBackend> makeNovaInstaller(const std::string &host, uint16_t port,
	std::function<NovaDeviceCredential()> credential, const provider::NovaIdentity &known)
{
	return std::make_shared<NovaInstaller>(host, port, std::move(credential), known);
}

std::string novaInstallProblem(const NovaInstall &install)
{
	if(install.state == NovaInstall::State::Cancelled)
		return QT_TRANSLATE_NOOP("Messages", "It was taken off the console's queue.");
	if(install.reason == "file_missing")
		return QT_TRANSLATE_NOOP("Messages", "The package was no longer on the console when its turn came.");
	if(install.reason == "file_changed")
		return QT_TRANSLATE_NOOP("Messages", "The package on the console was another one when its turn came.");
	if(install.reason == "no_space")
		return QT_TRANSLATE_NOOP("Messages", "The console has no room to install it.");
	if(install.reason == "already_installed")
		return QT_TRANSLATE_NOOP("Messages", "It is already on the console, and NOVA never replaces what is there.");
	if(install.reason == "game_failed")
		return QT_TRANSLATE_NOOP("Messages", "Its game did not install.");
	if(install.consoleCode != 0)
		return describeConsoleError(install.consoleCode);
	return QT_TRANSLATE_NOOP("Messages", "The console did not install it, and did not say why.");
}

} // namespace orbislink
