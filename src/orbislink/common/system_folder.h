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
	// By name on every system: a disk may come from another one.
	std::filesystem::path::string_type name = path.filename().native();
	for(auto &letter : name)
		if(letter >= 'A' && letter <= 'Z')
			letter = static_cast<std::filesystem::path::value_type>(letter + ('a' - 'A'));
	for(const char *known : { "$recycle.bin", "system volume information", "#recycle" })
		if(name == std::filesystem::path(known).native())
			return true;
	if(name.rfind(std::filesystem::path(".trash-").native(), 0) == 0)
		return true;
#ifdef _WIN32
	constexpr DWORD kBoth = FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM;
	const DWORD has = GetFileAttributesW(path.c_str());
	return has != INVALID_FILE_ATTRIBUTES && (has & kBoth) == kBoth;
#else
	return name[0] == '.' || name == "lost+found";
#endif
}

} // namespace orbislink
