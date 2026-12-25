// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/common/installation.h"

#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/settings/settings_store.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>

namespace orbislink {

namespace {

std::mutex mutex;

std::string &current()
{
	static std::string id = randomToken(4);
	return id;
}

} // namespace

std::string installationId()
{
	std::lock_guard<std::mutex> lock(mutex);
	return current();
}

void keepInstallationId(const std::string &directory)
{
	const std::filesystem::path path = std::filesystem::u8path(joinPath(directory, "installation-id"));
	std::string kept;
	std::error_code ignored;
	bool unread = std::filesystem::exists(path, ignored);
	{
		std::ifstream in(path, std::ios::binary);
		unread = unread && !in;
		kept.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}
	std::lock_guard<std::mutex> lock(mutex);
	if(isInstallationId(kept))
	{
		current() = kept;
		return;
	}
	// Not one that could not be opened now: next time it can.
	if(unread)
	{
		logWarning("The identifier of this installation could not be read: another one until the app is opened again.");
		return;
	}
	SettingsStore::ensureDirectory(directory);
	if(!writeFileReplacing(path.u8string(), current()))
		logWarning("The identifier of this installation could not be kept: a new one next time.");
}

std::string installationDirectory()
{
#ifdef _WIN32
	const wchar_t *local = _wgetenv(L"LOCALAPPDATA");
	if(local && *local)
		return joinPath(std::filesystem::path(local).u8string(), "OrbisLink");
#else
	const char *state = std::getenv("XDG_STATE_HOME");
	if(state && *state)
		return joinPath(state, "orbislink");
	const char *home = std::getenv("HOME");
	if(home && *home)
		return joinPath(joinPath(joinPath(home, ".local"), "state"), "orbislink");
#endif
	return SettingsStore::defaultDirectory();
}

bool isInstallationId(const std::string &text)
{
	return text.size() == 8 && std::all_of(text.begin(), text.end(), [](char c) {
		return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
	});
}

} // namespace orbislink
