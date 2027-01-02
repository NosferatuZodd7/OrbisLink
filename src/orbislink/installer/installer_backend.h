// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/providers/provider_vocabulary.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace orbislink {

// Result of any call to the console's installer.
struct InstallerResult
{
	bool ok = false;
	uint32_t errorCode = 0;   // code returned by the console (0 if none)
	std::string message;      // message already worded for the user
	long httpStatus = 0;
	std::string rawBody;      // raw reply, for the log/diagnostics
	// Why it failed, in the providers' words (Failed: the console or the
	// payload refused, in `message`).
	provider::ErrorKind kind = provider::ErrorKind::Failed;

	// Nothing answered: the installer is not running (not a refusal). The
	// queue then waits for it instead of failing the task.
	bool unavailable() const { return !ok && kind == provider::ErrorKind::Unreachable; }

	static InstallerResult success() { InstallerResult r; r.ok = true; return r; }
	static InstallerResult failure(const std::string &message, uint32_t code = 0)
	{
		InstallerResult r;
		r.message = message;
		r.errorCode = code;
		return r;
	}
	static InstallerResult error(provider::ErrorKind kind, const std::string &message)
	{
		InstallerResult r = failure(message);
		r.kind = kind;
		return r;
	}
};

struct InstallTaskHandle
{
	int taskId = -1;
	std::string title;
	// The address given is not where the package is any more: another try with it is no use.
	std::function<bool()> moved;
	// What the one who asks knows of the package, for an installer that has to say it: its exact size where it is, -1 if not known.
	int64_t size = -1;
	std::string contentId;
	std::string name;
};

// Fields returned by /api/get_task_progress (see Remote Package Installer's
// server.c). The values come in hexadecimal without quotes in the JSON.
struct TaskProgress
{
	uint32_t bits = 0;
	int32_t errorResult = 0;
	int64_t length = 0;
	int64_t transferred = 0;
	int64_t lengthTotal = 0;
	int64_t transferredTotal = 0;
	uint32_t numIndex = 0;
	uint32_t numTotal = 0;
	uint32_t restSec = 0;
	uint32_t restSecTotal = 0;
	int32_t preparingPercent = 0;
	int32_t localCopyPercent = 0;
	// An error the installer gave in words instead of a code (nexHEN).
	std::string errorText;
	// 0..100 as an installer that counts no bytes says it (nexHEN, for an
	// install by address or path); -1 when it does not.
	double reportedPercent = -1;
	// Taken, but its turn has not come or somebody paused it (nexHEN).
	bool waiting = false;
	// The console has it and goes on by itself, and the installer does not say when it ends (nexHEN on a PS5).
	bool handedOver = false;
	// An error before the console took anything (nexHEN on a PS5).
	bool notStarted = false;

	// 0..100 based on the total transferred.
	double percent() const
	{
		if(lengthTotal <= 0)
			return 0.0;
		const double value = 100.0 * static_cast<double>(transferredTotal) / static_cast<double>(lengthTotal);
		return value < 0.0 ? 0.0 : (value > 100.0 ? 100.0 : value);
	}

	bool finished() const
	{
		return !handedOver && ((lengthTotal > 0 && transferredTotal >= lengthTotal) || reportedPercent >= 100);
	}
};

// Task sub-types /api/find_task takes (the installer's README).
enum class TaskSubType { Game = 6, AdditionalContent = 7, Patch = 8, License = 9 };

// Abstract interface (§5.4): lets the installer be swapped without touching
// the UI. Each provider that installs has one (providers/), and the router
// that picks among them is one too.
class IInstallerBackend
{
public:
	virtual ~IInstallerBackend() = default;

	virtual std::string name() const = 0;
	virtual std::string endpoint() const = 0;

	// Availability: any HTTP reply counts as available (§5.1).
	virtual bool probe(std::string *detail = nullptr) = 0;

	virtual InstallerResult installDirect(const std::vector<std::string> &packageUrls,
		InstallTaskHandle *handle) = 0;
	virtual InstallerResult installFromReferenceJson(const std::string &url,
		InstallTaskHandle *handle) = 0;

	virtual InstallerResult isExists(const std::string &titleId, bool *exists, int64_t *size) = 0;
	virtual InstallerResult taskProgress(int taskId, TaskProgress *progress) = 0;
	virtual InstallerResult findTask(const std::string &contentId, TaskSubType subType, int *taskId) = 0;

	virtual InstallerResult startTask(int taskId) = 0;
	virtual InstallerResult stopTask(int taskId) = 0;
	virtual InstallerResult pauseTask(int taskId) = 0;
	virtual InstallerResult resumeTask(int taskId) = 0;
	virtual InstallerResult unregisterTask(int taskId) = 0;
	// Goes on following `taskId`, which this app was given for `uri` before it closed: ok only while the installer still lists
	// that very install, under way or ended in one way or the other.
	virtual InstallerResult followAgain(int, const std::string &) { return InstallerResult::failure("not listed"); }

	virtual InstallerResult uninstallGame(const std::string &titleId) = 0;
	virtual InstallerResult uninstallPatch(const std::string &titleId) = 0;
	virtual InstallerResult uninstallAdditionalContent(const std::string &contentId) = 0;
	virtual InstallerResult uninstallTheme(const std::string &contentId) = 0;

	// Whether an install it starts can be followed (taskProgress and the
	// task commands). An installer that only starts installs (etaHEN's
	// DPI v2) is followed by what the PC serves.
	virtual bool followsTasks() const { return true; }
	// Whether it can install a package already on the console, by its path
	// there (the PS5's installers can; the PS4's takes only http://).
	virtual bool installsFromConsole() const { return false; }
	// Whether that is all it takes: a package of the PC's has to be sent there first. May ask the console who installs there.
	virtual bool onlyFromConsole() { return false; }
	// The packages that wait or install in a queue the console keeps itself: nothing may delete them. Asks the console.
	virtual std::vector<std::string> atWorkOn() { return {}; }
};

// Takes an installed title off the console so that a new version of its
// package can go on: the console does not install a package over itself (BGFT
// TASK_DUPLICATED). Only what the console says is installed is removed; when it
// cannot say (nexHEN), `knownInstalled` (what the caller read elsewhere)
// decides. *removed tells whether something came off. An installer that cannot
// uninstall, or does not answer, does not stop the new version: it is success
// with nothing removed, and the console answers the install itself.
inline InstallerResult removeInstalledTitle(IInstallerBackend &installer, const std::string &titleId, bool *removed,
	bool knownInstalled = false)
{
	if(removed)
		*removed = false;
	bool exists = false;
	if(!installer.isExists(titleId, &exists, nullptr).ok)
		exists = knownInstalled;
	if(!exists)
		return InstallerResult::success();
	installer.uninstallPatch(titleId); // its update, if it has one; none is fine
	const InstallerResult result = installer.uninstallGame(titleId);
	if(result.ok && removed)
		*removed = true;
	return result.kind == provider::ErrorKind::Failed ? result : InstallerResult::success();
}

} // namespace orbislink
