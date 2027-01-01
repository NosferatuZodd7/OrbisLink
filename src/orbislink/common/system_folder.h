// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <filesystem>
#include <string>

#ifdef _WIN32
#include <windows.h>
#endif

namespace orbislink {

// A folder of the system's own, like the recycle bin: what was deleted is
// neither offered nor touched. In a header: orbislink_fpkg stands alone.
inline bool isSystemFolder(const std::filesystem::path &path)
{
#ifdef _WIN32
	constexpr DWORD kBoth = FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM;
	const DWORD has = GetFileAttributesW(path.c_str());
	return has != INVALID_FILE_ATTRIBUTES && (has & kBoth) == kBoth;
#else
	const std::string name = path.filename().string();
	return name[0] == '.' || name == "lost+found";
#endif
}

} // namespace orbislink
