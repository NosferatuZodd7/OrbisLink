// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/fpkg/classics_assets.h"

#include "orbislink/common/tr.h"
#include "orbislink/fpkg/classic_converter.h"

#include <filesystem>

namespace orbislink::fpkg {

namespace fs = std::filesystem;

const char *const kClassicsAssetsUrl =
	"https://github.com/SvenGDK/PS-Classics-fPKG-Builder/releases/download/v1/"
	"PS.Classics.fPKG.Builder.v1.Linux.x64.tar.gz";

std::string classicsAssetPath(const std::string &key)
{
	// The same choice as easy-ps2-fpkg's MapAssetPath, plus the PS1 title list.
	const std::string tools = "Tools/PS4/";
	const size_t at = key.find(tools);
	if(at != std::string::npos)
	{
		const std::string rel = key.substr(at + tools.size());
		if(rel.rfind("emus/", 0) == 0 || rel.rfind("lua_include/", 0) == 0 || rel.rfind("ps2-configs/", 0) == 0)
			return rel.find("..") == std::string::npos ? rel : std::string();
		return {};
	}
	auto endsWith = [&](const std::string &tail) {
		return key.size() >= tail.size() && key.compare(key.size() - tail.size(), tail.size(), tail) == 0;
	};
	if(endsWith("Tools/ps2ids.txt"))
		return "ps2ids.txt";
	if(endsWith("Tools/ps1ids.txt"))
		return "ps1ids.txt";
	return {};
}

bool hasClassicsAssets(const std::string &dir)
{
	return emulatorsComplete(findEmulators(dir));
}

bool installClassicsAssets(const std::string &archive, const std::string &dir,
	const TarProgress &progress, std::string *error)
{
	// "x/" would put the partial folder inside the one it replaces.
	std::string folder = dir;
	while(folder.size() > 1 && (folder.back() == '/' || folder.back() == fs::path::preferred_separator))
		folder.pop_back();
	const fs::path target = fs::u8path(folder);
	const fs::path partial = fs::u8path(folder + ".partial");
	std::error_code ec;
	// What is there gets deleted: only ever the emulator files (even with some
	// of them lost), or nothing.
	const fs::file_status there = fs::status(fs::u8path(dir), ec);
	bool replaceable = !fs::exists(there) || (fs::is_directory(there) && fs::is_empty(target, ec));
	for(const char *own : {"emus", "lua_include", "ps2-configs", "ps2ids.txt", "ps1ids.txt"})
		replaceable = replaceable || fs::exists(target / own, ec);
	if(!replaceable)
	{
		if(error)
			*error = std::string(QT_TRANSLATE_NOOP("Messages",
				"This folder has other files in it. Choose an empty one for the emulator files")) + ": " + folder;
		return false;
	}
	fs::remove_all(partial, ec);
	fs::create_directories(partial, ec);
	const bool ok = extractTarGz(archive,
		[&](const std::string &path, uint64_t) {
			const std::string rel = classicsAssetPath(path);
			return rel.empty() ? std::string() : (partial / fs::u8path(rel)).u8string();
		},
		progress, error);
	if(!ok || !hasClassicsAssets(partial.u8string()))
	{
		if(ok && error)
			*error = QT_TRANSLATE_NOOP("Messages", "the archive has no emulators in it");
		fs::remove_all(partial, ec);
		return false;
	}
	fs::remove_all(target, ec);
	fs::rename(partial, target, ec);
	if(ec)
	{
		if(error)
			*error = std::string(QT_TRANSLATE_NOOP("Messages", "could not move the emulator files into place")) + ": " + ec.message();
		fs::remove_all(partial, ec);
		return false;
	}
	return true;
}

} // namespace orbislink::fpkg
