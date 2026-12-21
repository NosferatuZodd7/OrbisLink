// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/library/console_library.h"
#include "orbislink/library/archive_set.h"

#include "orbislink/common/json.h"
#include "orbislink/library/text.h"
#include "orbislink/pkg/sfo_parser.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <regex>

namespace orbislink {
namespace library {

namespace {

// "/mnt/usb3/…" → "/mnt/usb3"; empty when `path` is not on such a drive.
std::string mountPointOf(const std::string &path, const std::string &prefix)
{
	if(!startsWith(path, prefix) || path.size() <= prefix.size()
		|| !std::isdigit(static_cast<unsigned char>(path[prefix.size()])))
		return std::string();
	size_t end = prefix.size();
	while(end < path.size() && std::isdigit(static_cast<unsigned char>(path[end])))
		++end;
	return end == path.size() || path[end] == '/' ? path.substr(0, end) : std::string();
}

} // namespace

std::vector<std::string> libraryFolders()
{
	std::vector<std::string> folders = { std::string("/data/") + kFolderName };
	for(int i = 0; i < 8; ++i)
		folders.push_back("/mnt/usb" + std::to_string(i) + "/" + kFolderName);
	for(int i = 0; i < 2; ++i)
		folders.push_back("/mnt/ext" + std::to_string(i) + "/" + kFolderName);
	return folders;
}

Kind kindOf(const std::string &name, bool directory, int64_t size)
{
	if(directory)
		return Kind::Folder;
	const std::string ext = extensionOf(name);
	if(ext == ".pkg")
		return Kind::Package;
	if(ext == ".iso" || ext == ".img" || ext == ".cue")
		return Kind::Disc;
	// A disc's track is hundreds of megabytes; a payload a few.
	if(ext == ".bin")
		return size >= 32ll * 1024 * 1024 ? Kind::Disc : Kind::Payload;
	if(ext == ".ffpkg" || ext == ".exfat" || ext == ".ffpfs" || ext == ".ffpfsc")
		return Kind::Image;
	if(ext == ".elf" || ext == ".self" || ext == ".lua" || ext == ".js" || ext == ".jar")
		return Kind::Payload;
	if(ext == ".zip" || ext == ".7z" || ext == ".rar" || parseArchiveVolume(name, nullptr))
		return Kind::Archive;
	return Kind::Other;
}

const char *kindName(Kind kind)
{
	switch(kind)
	{
		case Kind::Package: return "package";
		case Kind::Disc: return "disc";
		case Kind::Image: return "image";
		case Kind::Folder: return "folder";
		case Kind::Payload: return "payload";
		case Kind::Archive: return "archive";
		case Kind::Other: break;
	}
	return "other";
}

ImageCheck checkImageHead(const std::string &extension, const std::vector<uint8_t> &head)
{
	std::string ext = extension;
	std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	if(!ext.empty() && ext.front() != '.')
		ext.insert(ext.begin(), '.');
	if(ext == ".ffpkg")
	{
		constexpr size_t at = 65536 + 1372;
		if(head.size() < at + 4)
			return ImageCheck::Differs;
		const uint32_t magic = static_cast<uint32_t>(head[at]) | (static_cast<uint32_t>(head[at + 1]) << 8)
			| (static_cast<uint32_t>(head[at + 2]) << 16) | (static_cast<uint32_t>(head[at + 3]) << 24);
		return magic == 0x19540119u ? ImageCheck::Matches : ImageCheck::Differs;
	}
	if(ext == ".exfat")
	{
		if(head.size() < 512)
			return ImageCheck::Differs;
		return std::memcmp(head.data() + 3, "EXFAT   ", 8) == 0 && head[510] == 0x55 && head[511] == 0xAA
			? ImageCheck::Matches : ImageCheck::Differs;
	}
	return ImageCheck::NotChecked;
}

std::string titleIdInName(const std::string &name)
{
	// The prefixes of PS5, PS4, homebrew and PS1/PS2 discs; anything else
	// that looks like four letters and five digits is left alone.
	static const std::regex pattern(
		"(PPSA|CUSA|PCJS|PLJS|PLJM|PCAS|PLAS|ELJM|ELJS|ECAS|ELAS|LAPY|FAKE|SLUS|SCUS|SLES|SCES|SLPM|SLPS|SCPS|"
		"SCPM|SLKA|SCKA|SCAJ|SLAJ|SCED|SLED|PBPX|PAPX|PCPX|SIPS)[-_ ]?([0-9]{3})\\.?([0-9]{2})(?![0-9])");
	std::smatch match;
	const std::string text = upper(name);
	if(!std::regex_search(text, match, pattern))
		return std::string();
	return match[1].str() + match[2].str() + match[3].str();
}

std::string driveOf(const std::string &path)
{
	if(startsWith(path, "/mnt/usb"))
		return "usb";
	if(startsWith(path, "/mnt/ext"))
		return "ext";
	return "internal";
}

std::string mountFolderFor(const std::string &path)
{
	// /user/data is the same folder as /data on a PS5.
	for(const char *internal : { "/data/", "/user/data/" })
		if(startsWith(path, internal))
			return std::string(internal) + "homebrew";
	for(const char *prefix : { "/mnt/usb", "/mnt/ext" })
	{
		const std::string point = mountPointOf(path, prefix);
		if(!point.empty())
			return point + "/homebrew";
	}
	return std::string();
}

std::string stagingFolderFor(const std::string &path)
{
	const std::string scanned = mountFolderFor(path);
	// scanned is <drive>/homebrew.
	return scanned.empty() ? scanned
		: scanned.substr(0, scanned.size() - std::string("/homebrew").size()) + "/orbislink/staging";
}

std::string imageStagingPath(const std::string &remotePath, const std::string &owner)
{
	const size_t slash = remotePath.find_last_of('/');
	const std::string name = slash == std::string::npos ? remotePath : remotePath.substr(slash + 1);
	const std::string staging = stagingFolderFor(remotePath);
	if(name.empty() || kindOf(name, false, 0) != Kind::Image || staging.empty())
		return std::string();
	std::string folder;
	for(const char c : owner)
		if(std::isalnum(static_cast<unsigned char>(c)) && folder.size() < 32)
			folder += c;
	return staging + "/" + (folder.empty() ? std::string("upload") : folder) + "/" + name + ".orbislink-part";
}

bool isImageStagingPath(const std::string &path, std::string *owner)
{
	static const std::string suffix = ".orbislink-part";
	const size_t nameAt = path.find_last_of('/');
	if(nameAt == std::string::npos || nameAt == 0 || path.size() < nameAt + 1 + suffix.size()
		|| path.compare(path.size() - suffix.size(), suffix.size(), suffix) != 0)
		return false;
	const size_t ownerAt = path.find_last_of('/', nameAt - 1);
	if(ownerAt == std::string::npos)
		return false;
	const std::string folder = path.substr(ownerAt + 1, nameAt - ownerAt - 1);
	const std::string name = path.substr(nameAt + 1, path.size() - nameAt - 1 - suffix.size());
	// Named again from its parts, it must come out the same: an image's name,
	// the owner's folder as written, under its own drive's staging folder.
	if(imageStagingPath(path.substr(0, ownerAt) + "/" + name, folder) != path)
		return false;
	if(owner)
		*owner = folder;
	return true;
}

int folderUploadRank(const std::string &relative)
{
	std::string path = toLower(relative);
	std::replace(path.begin(), path.end(), '\\', '/');
	if(startsWith(path, "sce_sys/param."))
		return 2;
	if(path.find('/') == std::string::npos && startsWith(path, "eboot") && endsWith(path, ".bin"))
		return 1;
	return 0;
}

bool firmwareLibraryPath(const std::string &path)
{
	std::string lower = toLower(path);
	std::replace(lower.begin(), lower.end(), '\\', '/');
	const std::string wrapped = "/" + lower + "/";
	return wrapped.find("/fakelib/") != std::string::npos || wrapped.find("/backports/") != std::string::npos;
}

AppParams readParamJson(const std::string &json)
{
	AppParams params;
	const Json root = Json::parse(json);
	if(!root.isObject())
		return params;
	params.titleId = root["titleId"].toString();
	params.contentId = root["contentId"].toString();
	params.version = root["contentVersion"].toString();
	// The name in the default language, else the first there is.
	const Json &localized = root["localizedParameters"];
	if(localized.isObject())
	{
		const std::string language = localized["defaultLanguage"].toString("en-US");
		params.title = localized[language]["titleName"].toString();
		for(const auto &entry : localized.members())
			if(params.title.empty() && entry.second.isObject())
				params.title = entry.second["titleName"].toString();
	}
	params.ok = !params.titleId.empty();
	return params;
}

AppParams readParamSfo(const std::vector<uint8_t> &sfo)
{
	AppParams params;
	Sfo parsed;
	if(!parsed.parse(sfo))
		return params;
	params.titleId = parsed.stringValue("TITLE_ID");
	params.title = parsed.stringValue("TITLE");
	params.version = parsed.stringValue("APP_VER", parsed.stringValue("VERSION"));
	params.contentId = parsed.stringValue("CONTENT_ID");
	params.ok = !params.titleId.empty();
	return params;
}

BlockReader::BlockReader(Fetch fetch, int64_t size, size_t blockSize)
	: fetch_(std::move(fetch)), size_(size), blockSize_(blockSize == 0 ? 64 * 1024 : blockSize)
{
}

const BlockReader::Block *BlockReader::block(int64_t index)
{
	const int64_t offset = index * static_cast<int64_t>(blockSize_);
	for(const Block &kept : cache_)
		if(kept.offset == offset)
			return &kept;
	if(offset >= size_)
		return nullptr;
	Block fresh;
	fresh.offset = offset;
	const size_t length = static_cast<size_t>(std::min<int64_t>(static_cast<int64_t>(blockSize_), size_ - offset));
	++fetches_;
	if(!fetch_(offset, length, &fresh.bytes) || fresh.bytes.size() < length)
		return nullptr;
	// A few blocks are plenty for a header: the oldest goes.
	if(cache_.size() >= 16)
		cache_.erase(cache_.begin());
	cache_.push_back(std::move(fresh));
	return &cache_.back();
}

bool BlockReader::read(int64_t offset, void *out, size_t length)
{
	if(offset < 0 || offset + static_cast<int64_t>(length) > size_)
		return false;
	auto *target = static_cast<uint8_t *>(out);
	size_t done = 0;
	while(done < length)
	{
		const int64_t at = offset + static_cast<int64_t>(done);
		const Block *found = block(at / static_cast<int64_t>(blockSize_));
		if(!found)
			return false;
		const size_t inside = static_cast<size_t>(at - found->offset);
		const size_t take = std::min(length - done, found->bytes.size() - inside);
		std::memcpy(target + done, found->bytes.data() + inside, take);
		done += take;
	}
	return true;
}

} // namespace library
} // namespace orbislink
