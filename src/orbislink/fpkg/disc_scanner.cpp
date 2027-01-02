// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/fpkg/disc_scanner.h"

#include "orbislink/common/system_folder.h"
#include "orbislink/common/tr.h"
#include "orbislink/fpkg/cue_sheet.h"
#include "orbislink/fpkg/libcrypt.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <set>

namespace orbislink::fpkg {

namespace {

namespace fs = std::filesystem;

std::string lower(std::string s)
{
	for(char &c : s)
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return s;
}

std::string trim(const std::string &s)
{
	size_t a = 0, b = s.size();
	while(a < b && std::isspace(static_cast<unsigned char>(s[a])))
		++a;
	while(b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
		--b;
	return s.substr(a, b - a);
}

uint32_t le32(const uint8_t *p)
{
	return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

// Reads the 2048-byte user data of a sector, whatever the image's sector
// size: plain ISO (2048), raw CD (2352, mode 1 or mode 2; 2448 with its
// subchannel) or 2336.
class SectorReader
{
public:
	explicit SectorReader(ByteReader read) : read_(std::move(read)) {}

	bool detect()
	{
		static const struct
		{
			uint32_t size, offset;
		} layouts[] = {{2048, 0}, {2352, 24}, {2352, 16}, {2336, 8}, {2448, 24}, {2448, 16}};
		for(const auto &l : layouts)
		{
			sectorSize_ = l.size;
			dataOffset_ = l.offset;
			uint8_t pvd[2048];
			if(read(16, pvd) && pvd[0] == 1 && std::memcmp(pvd + 1, "CD001", 5) == 0)
			{
				std::memcpy(pvd_, pvd, sizeof pvd_);
				return true;
			}
		}
		return false;
	}

	bool read(uint64_t lba, uint8_t *out) { return read_(lba * sectorSize_ + dataOffset_, out, 2048); }

	const uint8_t *pvd() const { return pvd_; }
	uint32_t sectorSize() const { return sectorSize_; }
	uint32_t dataOffset() const { return dataOffset_; }

private:
	ByteReader read_;
	uint32_t sectorSize_ = 2048;
	uint32_t dataOffset_ = 0;
	uint8_t pvd_[2048] = {};
};

// SYSTEM.CNF from the root directory, or empty.
std::string readSystemCnf(SectorReader &reader)
{
	const uint8_t *root = reader.pvd() + 156;
	const uint32_t extent = le32(root + 2);
	const uint32_t length = std::min<uint32_t>(le32(root + 10), 64 * 2048);
	uint8_t sector[2048];
	for(uint32_t s = 0; s * 2048 < length; ++s)
	{
		if(!reader.read(extent + s, sector))
			return {};
		for(size_t pos = 0; pos < 2048;)
		{
			const uint8_t len = sector[pos];
			// A record is at least 34 bytes: 33 fixed, then its name.
			if(len < 34 || pos + len > 2048)
				break;
			const uint8_t nameLen = sector[pos + 32];
			std::string name(reinterpret_cast<const char *>(sector + pos + 33),
				std::min<size_t>(nameLen, len > 33 ? len - 33 : 0));
			const size_t semicolon = name.find(';');
			if(semicolon != std::string::npos)
				name.resize(semicolon);
			if(lower(name) == "system.cnf")
			{
				const uint32_t fileExtent = le32(sector + pos + 2);
				const uint32_t fileSize = std::min<uint32_t>(le32(sector + pos + 10), 4096);
				std::string text;
				uint8_t data[2048];
				for(uint32_t k = 0; k * 2048 < fileSize; ++k)
				{
					if(!reader.read(fileExtent + k, data))
						break;
					text.append(reinterpret_cast<const char *>(data),
						std::min<uint32_t>(2048, fileSize - k * 2048));
				}
				return text;
			}
			pos += len;
		}
	}
	return {};
}

// What sector 4 of a PS1 disc says about where it was sold ("Licensed by Sony
// Computer Entertainment Euro pe"), as a region; or empty.
std::string readLicenceRegion(SectorReader &reader)
{
	uint8_t sector[2048];
	if(!reader.read(4, sector))
		return {};
	std::string text; // the words are broken by spaces on the disc
	for(size_t i = 0; i < 512; ++i)
		if(sector[i] > ' ' && sector[i] < 127)
			text += static_cast<char>(sector[i]);
	const std::string who = "LicensedbySonyComputerEntertainment";
	const size_t at = text.find(who);
	if(at == std::string::npos)
		return {};
	const auto next = [&](const char *word) { return text.compare(at + who.size(), std::strlen(word), word) == 0; };
	return next("Europe") ? "Europe" : next("Amer") ? "USA" : next("Inc.") ? "Japan" : std::string();
}

std::string videoOfRegion(const std::string &region)
{
	return region.empty() ? std::string() : region == "Europe" ? "PAL" : "NTSC";
}

// A file's name without its extension, and the extension in lower case. Not
// through fs::path: a name from a console may be anything, and Windows
// throws at one that is not UTF-8.
std::string stemOf(const std::string &fileName)
{
	const size_t dot = fileName.rfind('.');
	return dot == std::string::npos || dot == 0 ? fileName : fileName.substr(0, dot);
}

std::string extensionOf(const std::string &fileName)
{
	return lower(fileName.substr(stemOf(fileName).size()));
}

bool isAlnum(const std::string &s, size_t i)
{
	return i < s.size() && std::isalnum(static_cast<unsigned char>(s[i]));
}

bool isDigit(const std::string &s, size_t i)
{
	return i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]));
}

// Where a serial written at `pos` ("SLUS_209.46", "SLUS-20946",
// "SLUS20946") ends, or npos when there is none.
size_t serialEnd(const std::string &s, size_t pos)
{
	for(int i = 0; i < 4; ++i, ++pos)
		if(!isAlnum(s, pos) || isDigit(s, pos))
			return std::string::npos;
	if(pos < s.size() && (s[pos] == '_' || s[pos] == '-'))
		++pos;
	for(int i = 0; i < 5; ++i, ++pos)
	{
		if(i == 3 && pos < s.size() && s[pos] == '.')
			++pos;
		if(!isDigit(s, pos))
			return std::string::npos;
	}
	return pos;
}

// A serial anywhere in a file's name; only one with a prefix that games have.
std::string serialInName(const std::string &name)
{
	for(size_t i = 0; i < name.size(); ++i)
	{
		const size_t end = i > 0 && isAlnum(name, i - 1) ? std::string::npos : serialEnd(name, i);
		if(end == std::string::npos || isAlnum(name, end))
			continue;
		const std::string serial = normaliseSerial(name.substr(i, end - i));
		if(!regionOfSerial(serial).empty())
			return serial;
	}
	return {};
}

// "SLUS_209.05.Some Game" → "Some Game": the serial in front is not part of
// the name.
std::string withoutSerialPrefix(const std::string &name)
{
	size_t end = serialEnd(name, 0);
	if(end == std::string::npos)
		return name;
	while(end < name.size() && (std::isspace(static_cast<unsigned char>(name[end])) || std::strchr("._-", name[end])))
		++end;
	return end < name.size() ? name.substr(end) : name;
}

// The name without what is in brackets, underscores and repeated spaces.
std::string tidyTitle(const std::string &name)
{
	std::string out;
	for(size_t i = 0; i < name.size(); ++i)
	{
		const char c = name[i];
		if(c == '(' || c == '[')
		{
			const size_t end = name.find(c == '(' ? ')' : ']', i);
			if(end == std::string::npos)
				break;
			i = end;
			continue;
		}
		out += c == '_' ? ' ' : c;
	}
	std::string collapsed;
	for(char c : trim(out))
	{
		if(c == ' ' && !collapsed.empty() && collapsed.back() == ' ')
			continue;
		collapsed += c;
	}
	return collapsed.empty() ? name : collapsed;
}

// Which disc of a set a name says it is.
struct DiscTag
{
	int number = 0;      // 0: it does not say
	int total = 0;       // of "1 of 3", or 0
	std::string before;  // the name up to there, without what parts them
	// Only the last words of the name ("Game CD2"): a title may end like that.
	bool bare = false;
};

// "disc 1", "Disk2", "CD B", "dvd 1 of 2" at `pos` of a name in lower case.
// `end` is where it stops.
bool readDiscTag(const std::string &s, size_t pos, DiscTag *tag, size_t *end)
{
	size_t at = 0;
	for(const char *word : {"disc", "disk", "dvd", "cd"})
		if(at == 0 && s.compare(pos, std::strlen(word), word) == 0)
			at = pos + std::strlen(word);
	if(at == 0)
		return false;
	const size_t digits = std::min(s.find_first_not_of(" _-", at), s.size());
	if(isDigit(s, digits))
	{
		// DVD5 and DVD9 are kinds of disc, not discs 5 and 9.
		if(digits == at && s[pos + 1] == 'v' && (s[digits] == '5' || s[digits] == '9'))
			return false;
		at = digits + 1;
		tag->number = s[digits] - '0';
		if(isDigit(s, at))
			tag->number = tag->number * 10 + (s[at++] - '0');
	}
	else if(digits > at && digits < s.size() && s[digits] >= 'a' && s[digits] <= 'd')
	{
		tag->number = s[digits] - 'a' + 1;
		at = digits + 1;
	}
	else
		return false;
	const size_t of = std::min(s.find_first_not_of(' ', at), s.size());
	const size_t total = s.compare(of, 2, "of") == 0 ? std::min(s.find_first_not_of(' ', of + 2), s.size()) : s.size();
	if(isDigit(s, total) && !isDigit(s, total + 1))
	{
		tag->total = s[total] - '0';
		at = total + 1;
	}
	*end = at;
	return tag->number > 0 && !isAlnum(s, at);
}

DiscTag discTagOf(const std::string &stem)
{
	const std::string name = withoutSerialPrefix(stem);
	const std::string s = lower(name);
	const auto upTo = [&](size_t at, const char *parting) {
		const std::string before = name.substr(0, at);
		return before.substr(0, before.find_last_not_of(parting) + 1);
	};
	size_t end = 0;
	// In brackets, anywhere.
	for(size_t i = 0; i < s.size(); ++i)
	{
		DiscTag tag;
		if((s[i] == '(' || s[i] == '[') && readDiscTag(s, i + 1, &tag, &end))
		{
			tag.before = upTo(i, " _-");
			return tag;
		}
	}
	// "Game - Disc 2", or the last words before any brackets: "Game CD2".
	for(size_t i = 1; i < s.size(); ++i)
	{
		DiscTag tag;
		if(!std::strchr(" _-.", s[i - 1]) || !readDiscTag(s, i, &tag, &end))
			continue;
		const size_t next = s.find_first_not_of(" _", end);
		if(next != std::string::npos && s[next] != '(' && s[next] != '[')
			continue;
		tag.before = upTo(i, " _-.");
		tag.bare = i < 3 || s.compare(i - 3, 3, " - ") != 0;
		return tag;
	}
	return {};
}

// "Game (Track 1).bin" with its other tracks beside it: on its own it would
// become a game without its music.
bool hasOtherTracksBeside(const std::string &image)
{
	std::string name = fs::u8path(image).filename().u8string();
	for(const char *first : {"(track 1)", "(track 01)"})
	{
		const size_t at = lower(name).find(first);
		if(at == std::string::npos)
			continue;
		name[at + std::strlen(first) - 2] = '2';
		return !resolveCueFile(image, name).empty();
	}
	return false;
}

// What is beside a disc under one of keyFileNames(), in any case.
std::vector<fs::path> keyFiles(const DiscInfo &disc)
{
	const std::vector<std::string> names = keyFileNames(disc);
	std::set<fs::path> folders, files;
	for(const std::string &path : {disc.listedPath, disc.path})
		folders.insert(fs::u8path(path).parent_path());
	for(const fs::path &folder : folders)
	{
		std::error_code ec;
		for(fs::directory_iterator it(folder.empty() ? fs::path(".") : folder, ec), end; !ec && it != end; it.increment(ec))
		{
			try
			{
				std::error_code none;
				const std::string name = it->path().filename().u8string();
				const std::string ext = extensionOf(name);
				if((ext == ".sbi" || ext == ".sub") && std::find(names.begin(), names.end(), lower(name)) != names.end()
					&& it->is_regular_file(none))
					files.insert(folder / it->path().filename());
			}
			catch(const std::exception &)
			{
				// Windows: a name with no UTF-8 form.
			}
		}
	}
	return std::vector<fs::path>(files.begin(), files.end());
}

// A PS1 disc's LibCrypt key, from a file beside the image or from the
// subchannel in the image itself.
void readProtection(DiscInfo &info)
{
	const auto read = [](const fs::path &path, uint32_t sectorSize, uint32_t at, uint16_t *key) {
		std::ifstream in(path, std::ios::binary);
		return libcryptOfSubchannel(
			[&](uint32_t sector, uint8_t *out) {
				in.clear();
				in.seekg(static_cast<std::streamoff>(uint64_t(sector) * sectorSize + at));
				in.read(reinterpret_cast<char *>(out), 96);
				return static_cast<bool>(in);
			},
			key);
	};
	const bool ps1 = info.platform == "ps1";
	// A clean one in the image may only have been made again: a file beside it
	// says more.
	if(ps1 && info.sectorSize == kRawSubSector)
		read(fs::u8path(info.path), kRawSubSector, kRawSector, &info.libcrypt);
	// Nor does a clean file hide another with the key, or one that is not whole.
	for(const fs::path &file : info.libcrypt != 0 ? std::vector<fs::path>() : keyFiles(info))
	{
		bool whole = false;
		if(ps1 && extensionOf(file.filename().u8string()) == ".sbi")
		{
			std::ifstream in(file, std::ios::binary);
			std::string sbi(64u << 10, '\0');
			in.read(&sbi[0], static_cast<std::streamsize>(sbi.size()));
			sbi.resize(static_cast<size_t>(in.gcount()));
			info.libcrypt = libcryptOfSbi(sbi);
		}
		else
			whole = ps1 && read(file, 96, 0, &info.libcrypt);
		if(info.libcrypt != 0)
		{
			info.subchannelFile = false;
			return;
		}
		info.subchannelFile = info.subchannelFile || !whole;
	}
}

DiscInfo inspectImage(const std::string &image, const std::string &listed)
{
	std::error_code ec;
	const fs::path file = fs::u8path(image);
	const uint64_t size = fs::file_size(file, ec);
	auto in = std::make_shared<std::ifstream>(file, std::ios::binary);
	DiscInfo info = inspectDisc(file.filename().u8string(), ec ? 0 : size,
		[in](uint64_t offset, uint8_t *out, size_t length) {
			in->clear();
			in->seekg(static_cast<std::streamoff>(offset));
			in->read(reinterpret_cast<char *>(out), static_cast<std::streamsize>(length));
			return static_cast<bool>(*in);
		});
	info.listedPath = listed;
	// Written one way only, so the same file is the same text however it was
	// reached (on Windows a cue gives "C:/Games\x.bin").
	info.path = file.lexically_normal().u8string();
	// The name shown is the one found in the folder (the .cue's).
	info.fileName = fs::u8path(listed).filename().u8string();
	info.title = titleFromFileName(info.fileName, &info.discNumber);
	return info;
}

} // namespace

std::vector<std::string> keyFileNames(const DiscInfo &disc)
{
	std::vector<std::string> names;
	for(const std::string &path : {disc.listedPath, disc.path})
		for(const char *ext : {".sbi", ".sub"})
			names.push_back(lower(stemOf(fs::u8path(path).filename().u8string()) + ext));
	return names;
}

void readKeys(DiscInfo *disc)
{
	disc->libcrypt = 0;
	disc->subchannelFile = false;
	readProtection(*disc);
	for(DiscInfo &other : disc->moreDiscs)
		readKeys(&other);
}

namespace {

// Said, not refused: copies that only miss the end of what the disc counts are good ones, and the last two seconds (150 sectors)
// are left out of many. shortcut: a data track cut short is not seen when the disc's other tracks are longer than what it lacks.
void noteIfCut(DiscInfo &info)
{
	static const char *const cut = QT_TRANSLATE_NOOP("Messages", "the image is smaller than the disc says it is: it may be cut short, and the game may stop");
	const bool small = info.sectors > info.size / info.sectorSize + 150;
	if(small)
		info.notice = cut;
	else if(info.notice == cut)
		info.notice.clear();
}

// A PS1 disc without a serial of its own gets the one in the file's name.
void takeSerialFromName(DiscInfo &info)
{
	if(info.platform != "ps1" || !info.serial.empty())
		return;
	info.serial = serialInName(info.fileName);
	if(info.serial.empty())
		return;
	info.bootFile.clear();
	info.titleId = info.serial.substr(0, 4) + info.serial.substr(5);
	info.region = regionOfSerial(info.serial);
	if(info.video.empty())
		info.video = videoOfRegion(info.region);
}

// An image without a cue sheet.
DiscInfo inspectAlone(const std::string &path)
{
	DiscInfo info = inspectImage(path, path);
	if(info.platform == "ps1" && hasOtherTracksBeside(path))
		info.problem = QT_TRANSLATE_NOOP("Messages", "this disc's other tracks are beside it, but no cue sheet that names them");
	return info;
}

// `files` gets the images the sheet stands for, not to be listed apart.
DiscInfo inspectCue(const std::string &path, std::vector<std::string> *files)
{
	CueSheet cue;
	std::string wrong;
	parseCue(readCueText(path), &cue, &wrong);
	const std::vector<std::string> paths = cueFilePaths(path, cue);
	// The data track is the first; an old sheet may still name the tracks
	// joined since into a .bin called like it.
	std::string image = paths.empty() ? std::string() : paths[0];
	if(image.empty())
		image = resolveCueFile(path, fs::u8path(path).stem().u8string() + ".bin");
	const auto missing = std::find(paths.begin(), paths.end(), std::string());
	const std::string notThere = missing == paths.end() ? std::string()
		: std::string(QT_TRANSLATE_NOOP("Messages", "a file the cue sheet names is not beside it")) + ": "
			+ cue.files[static_cast<size_t>(missing - paths.begin())].name;
	if(image.empty())
	{
		DiscInfo info;
		info.listedPath = info.path = path;
		info.fileName = fs::u8path(path).filename().u8string();
		info.title = titleFromFileName(info.fileName, &info.discNumber);
		info.problem = notThere.empty() ? wrong : notThere;
		return info;
	}
	DiscInfo info = inspectImage(image, path);
	takeSerialFromName(info);
	if(files)
	{
		*files = paths;
		files->push_back(info.path);
	}
	// A PS2 package has only the data track in it, as an ISO.
	if(info.platform != "ps1")
		return info;
	const bool oneFile = cue.files.size() == 1 && notThere.empty();
	if(!notThere.empty() || cue.files.empty())
		info.problem = notThere.empty() ? wrong : notThere;
	else if(cue.tracks.empty() && cue.files.size() == 1)
		return info; // it only names the image: one data track
	else if(!wrong.empty())
		info.problem = wrong;
	else if(joinTracks(cue, paths, info.sectorSize, info.dataOffset, &info.parts, &info.tracks, &info.problem))
	{
		// One file from its start is itself, with any cut sector at its end.
		if(info.parts.size() == 1 && info.parts[0].path == paths[0] && info.parts[0].offset == 0)
			info.parts.clear();
		if(!info.parts.empty())
		{
			info.size = 0;
			for(const DiscPart &part : info.parts)
				info.size += part.size;
			noteIfCut(info);
		}
	}
	// With everything in one file, a sheet that cannot be followed costs the
	// game its music and no more: it is packed as its one data track.
	if(oneFile && !info.problem.empty())
	{
		info.problem.clear();
		info.parts.clear();
		info.tracks.clear();
		if(info.notice.empty()) // a file cut short has a sheet that names more than it holds
			info.notice = QT_TRANSLATE_NOOP("Messages", "the cue sheet of this disc has a fault: the game may have no music");
	}
	return info;
}

// The cue sheet beside an image that names it (first the one called like
// it), or empty.
std::string cueNaming(const std::string &image)
{
	const fs::path file = fs::u8path(image);
	const std::string wanted = lower(file.filename().u8string());
	const std::string stem = lower(file.stem().u8string());
	const fs::path folder = file.parent_path();
	// Nearest name first, "Game.cue" for "Game (Track 2).bin": in a folder of many games the others need not be opened.
	std::vector<std::pair<int, std::string>> cues;
	std::error_code ec;
	for(fs::directory_iterator it(folder.empty() ? fs::path(".") : folder, ec), end; !ec && it != end; it.increment(ec))
	{
		try
		{
			const std::string name = it->path().filename().u8string();
			std::error_code none;
			if(extensionOf(name) != ".cue" || !it->is_regular_file(none)) // a pipe would be waited for
				continue;
			const std::string sheet = lower(stemOf(name));
			cues.emplace_back(sheet == stem ? 0 : stem.compare(0, sheet.size(), sheet) == 0 ? 1 : 2,
				(folder / it->path().filename()).u8string());
		}
		catch(const std::exception &)
		{
			// Windows: a name with no UTF-8 form.
		}
	}
	std::sort(cues.begin(), cues.end());
	for(const auto &cue : cues)
	{
		if(cue.first != 0)
		{
			const std::vector<std::string> names = cueFileNames(readCueText(cue.second));
			if(std::none_of(names.begin(), names.end(), [&](const std::string &n) { return lower(n) == wanted; }))
				continue;
		}
		for(const std::string &path : cueFilePaths(cue.second))
			if(fs::equivalent(fs::u8path(path), file, ec))
				return cue.second;
	}
	return {};
}

// On Windows a sheet may write "GAME.BIN" for game.bin.
bool sameFile(const std::string &a, const std::string &b)
{
	std::error_code ec;
	return a == b || (lower(a) == lower(b) && fs::equivalent(fs::u8path(a), fs::u8path(b), ec));
}

bool isGroupable(const DiscInfo &disc)
{
	return disc.problem.empty() && disc.moreDiscs.empty();
}

// Puts `order` (disc 1 first) together in its first disc; the others are
// left without a platform, to be taken out.
void makeSet(std::vector<DiscInfo> &found, const std::vector<size_t> &order, const std::string &title)
{
	DiscInfo &first = found[order[0]];
	first.title = title;
	first.discNumber = 0; // the whole game now, not its disc 1
	for(size_t i = 1; i < order.size(); ++i)
	{
		DiscInfo &next = found[order[i]];
		next.discNumber = static_cast<int>(i) + 1;
		if(first.notice.empty())
			first.notice = next.notice;
		first.moreDiscs.push_back(std::move(next));
		next = DiscInfo();
	}
}

// A playlist beside the discs says which they are, and in what order.
void groupByPlaylist(std::vector<DiscInfo> &found, const std::string &playlist)
{
	const auto indexOf = [&found](const std::string &path) {
		size_t i = 0;
		while(i < found.size() && !sameFile(found[i].path, path)
			&& !sameFile(fs::u8path(found[i].listedPath).lexically_normal().u8string(), path))
			++i;
		return i;
	};
	std::vector<size_t> order;
	const std::string text = readCueText(playlist);
	for(size_t pos = 0; pos < text.size();)
	{
		const size_t end = std::min(text.find_first_of("\r\n", pos), text.size());
		std::string line = trim(text.substr(pos, end - pos));
		pos = end + 1;
		if(line.compare(0, 3, "\xEF\xBB\xBF") == 0)
			line.erase(0, 3);
		if(line.empty() || line[0] == '#')
			continue;
		size_t i = indexOf(writtenPath(playlist, line));
		if(i == found.size())
			i = indexOf(resolveCueFile(playlist, line));
		if(i == found.size() || !isGroupable(found[i]) || std::count(order.begin(), order.end(), i) > 0)
			return;
		order.push_back(i);
	}
	if(order.size() < 2 || order.size() > maxDiscs(found[order[0]].platform) || found[order[0]].titleId.empty())
		return;
	for(size_t i : order)
		if(found[i].platform != found[order[0]].platform)
			return;
	const DiscTag tag = discTagOf(stemOf(found[order[0]].fileName));
	makeSet(found, order, tag.before.empty() ? titleFromFileName(fs::u8path(playlist).filename().u8string())
		: tidyTitle(tag.before));
}

// The rest by their names: the same up to the disc's number, and 1 to N
// without a gap or a repeat. Any doubt leaves them apart.
void groupByName(std::vector<DiscInfo> &found)
{
	struct Member
	{
		DiscTag tag;
		size_t at;
	};
	std::map<std::string, std::vector<Member>> sets;
	for(size_t i = 0; i < found.size(); ++i)
	{
		const DiscTag tag = found[i].platform.empty() || !found[i].moreDiscs.empty()
			? DiscTag() : discTagOf(stemOf(found[i].fileName));
		std::string name = lower(tag.before);
		std::replace(name.begin(), name.end(), '_', ' ');
		// "Demo Disc 1" and "Demo Disc 2" may well be two titles: such names
		// are taken for one game only from a playlist.
		if(tag.number > 0 && !tag.bare && !name.empty())
			sets[found[i].platform + "/" + name].push_back({tag, i});
	}
	for(auto &set : sets)
	{
		std::vector<Member> &members = set.second;
		std::sort(members.begin(), members.end(),
			[](const Member &a, const Member &b) { return a.tag.number < b.tag.number; });
		const DiscInfo &first = found[members[0].at];
		bool sure = members.size() > 1 && members.size() <= maxDiscs(first.platform) && !first.titleId.empty();
		std::vector<size_t> order;
		for(const Member &m : members)
		{
			const DiscInfo &disc = found[m.at];
			order.push_back(m.at);
			sure = sure && isGroupable(disc) && m.tag.number == static_cast<int>(order.size())
				&& (m.tag.total == 0 || m.tag.total == static_cast<int>(members.size()))
				&& disc.region == first.region && disc.video == first.video;
		}
		if(sure)
			makeSet(found, order, tidyTitle(members[0].tag.before));
	}
}

} // namespace

std::string cueImageName(const std::string &cueText)
{
	const std::vector<std::string> names = cueFileNames(cueText);
	return names.empty() ? std::string() : names[0];
}

std::string normaliseSerial(const std::string &text)
{
	std::string letters, digits;
	for(char c : text)
	{
		const unsigned char u = static_cast<unsigned char>(c);
		if(letters.size() < 4)
		{
			if(std::isalpha(u))
				letters += static_cast<char>(std::toupper(u));
			else if(!letters.empty())
				return {};
			continue;
		}
		if(std::isdigit(u))
		{
			digits += c;
			if(digits.size() == 5)
				break;
		}
		else if(c != '_' && c != '-' && c != '.' && c != ' ')
			return {};
	}
	if(letters.size() != 4 || digits.size() != 5)
		return {};
	return letters + "-" + digits;
}

std::string regionOfSerial(const std::string &serial)
{
	// Checked against PCSX2's game index and the title lists. PBPX is left
	// out: Sony's pack-in discs, sold everywhere.
	static const struct
	{
		const char *region, *prefixes;
	} regions[] = {
		{"USA", "SLUS SCUS PUPX SLUD"},
		{"Europe", "SLES SCES SCED SLED TCES TLES"},
		{"Japan", "SLPS SLPM SCPS SCPM SIPS PAPX PCPX ESPM TCPS SCPN"},
		{"Asia", "SCAJ SLAJ SLKA SCKA SCCS SCZS"},
	};
	const std::string prefix = serial.substr(0, 4);
	if(prefix.size() == 4 && prefix.find(' ') == std::string::npos)
		for(const auto &r : regions)
			if(std::strstr(r.prefixes, prefix.c_str()))
				return r.region;
	return {};
}

std::string titleFromFileName(const std::string &fileName, int *discNumber)
{
	const std::string stem = stemOf(fileName);
	if(discNumber)
	{
		const DiscTag tag = discTagOf(stem);
		*discNumber = tag.bare ? 0 : tag.number;
	}
	return tidyTitle(withoutSerialPrefix(stem));
}

std::string titleWithoutDisc(const std::string &title)
{
	const std::string before = discTagOf(title).before;
	return before.empty() ? title : before;
}

size_t maxDiscs(const std::string &platform)
{
	return platform == "ps2" ? 5 : 4;
}

namespace {

DiscInfo inspectFile(const std::string &path)
{
	const std::string ext = extensionOf(fs::u8path(path).filename().u8string());
	if(ext == ".cue")
		return inspectCue(path, nullptr);
	if(ext == ".bin" || ext == ".img")
	{
		const std::string cue = cueNaming(path);
		if(!cue.empty())
			return inspectCue(cue, nullptr);
	}
	return inspectAlone(path);
}

} // namespace

DiscInfo inspectDisc(const std::string &path)
{
	DiscInfo info = inspectFile(path);
	readKeys(&info);
	return info;
}

DiscInfo inspectDisc(const std::string &fileName, uint64_t size, const ByteReader &read)
{
	DiscInfo info;
	info.listedPath = fileName;
	info.path = fileName;
	info.fileName = fileName;
	info.title = titleFromFileName(info.fileName, &info.discNumber);
	const std::string ext = extensionOf(fileName);
	info.format = ext.empty() ? std::string() : ext.substr(1);
	info.size = size;
	if(size == 0)
	{
		info.problem = QT_TRANSLATE_NOOP("Messages", "the file cannot be read");
		return info;
	}

	SectorReader reader(read);
	if(!reader.detect())
	{
		info.problem = QT_TRANSLATE_NOOP("Messages", "not a PlayStation disc image");
		return info;
	}
	info.sectorSize = reader.sectorSize();
	info.dataOffset = reader.dataOffset();
	info.sectors = le32(reader.pvd() + 80);
	noteIfCut(info);
	const std::string cnf = readSystemCnf(reader);
	size_t pos = 0;
	while(pos < cnf.size())
	{
		size_t end = cnf.find_first_of("\r\n", pos);
		if(end == std::string::npos)
			end = cnf.size();
		const std::string line = cnf.substr(pos, end - pos);
		pos = end + 1;
		const size_t eq = line.find('=');
		if(eq == std::string::npos)
			continue;
		const std::string key = lower(trim(line.substr(0, eq)));
		if(key == "vmode")
		{
			const std::string mode = lower(trim(line.substr(eq + 1)));
			info.video = mode == "pal" ? "PAL" : mode == "ntsc" ? "NTSC" : "";
		}
		if((key != "boot2" && key != "boot") || !info.platform.empty())
			continue;
		std::string value = trim(line.substr(eq + 1));
		const size_t cut = value.find_last_of("\\/:");
		if(cut != std::string::npos)
			value = value.substr(cut + 1);
		info.serial = normaliseSerial(value);
		info.platform = key == "boot2" ? "ps2" : "ps1";
		// A game starts the program named after its serial; anything else is
		// a disc of software or a tool.
		if(info.serial.empty())
		{
			const size_t version = value.find(';');
			info.bootFile = version == std::string::npos ? value : value.substr(0, version);
		}
	}
	if(info.platform.empty())
	{
		// A disc without SYSTEM.CNF boots PSX.EXE: an early PS1 game.
		const std::string system(reinterpret_cast<const char *>(reader.pvd() + 8), 32);
		if(system.find("PLAYSTATION") != std::string::npos)
			info.platform = reader.sectorSize() == 2048 && info.size > 900ull * 1024 * 1024 ? "ps2" : "ps1";
		else
			info.problem = QT_TRANSLATE_NOOP("Messages", "no PlayStation boot file on the disc");
	}
	if(!info.serial.empty())
	{
		info.titleId = info.serial.substr(0, 4) + info.serial.substr(5);
		info.region = regionOfSerial(info.serial);
	}
	if(info.platform == "ps1")
	{
		// The serial tells Asia from Japan, the disc itself is sure of the
		// TV standard.
		const std::string licence = readLicenceRegion(reader);
		info.video = videoOfRegion(licence);
		if(info.region.empty())
			info.region = licence;
	}
	if(info.video.empty())
		info.video = videoOfRegion(info.region);
	takeSerialFromName(info);
	return info;
}

std::vector<DiscInfo> scanFolder(const std::string &folder,
	const std::function<bool(const std::string &)> &progress, std::vector<std::string> *notYet)
{
	std::vector<std::string> cues, images, playlists;
	std::error_code ec;
	fs::recursive_directory_iterator it(fs::u8path(folder),
		fs::directory_options::skip_permission_denied, ec);
	for(; !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
	{
		if(it.depth() > 3 || (it->is_directory(ec) && isSystemFolder(it->path())))
		{
			it.disable_recursion_pending();
			continue;
		}
		if(!it->is_regular_file(ec))
			continue;
		std::string path;
		try
		{
			path = it->path().u8string();
		}
		catch(const std::exception &)
		{
			continue; // Windows: a name with no UTF-8 form
		}
		const std::string ext = lower(fs::u8path(path).extension().u8string());
		if(ext == ".cue")
			cues.push_back(path);
		else if(ext == ".iso" || ext == ".bin" || ext == ".img")
			images.push_back(path);
		else if(ext == ".m3u" || ext == ".m3u8")
			playlists.push_back(path);
		else if(notYet)
			for(const char *other : {".chd", ".cso", ".zso", ".mdf", ".ecm", ".nrg", ".pbp"})
				if(ext == other)
					notYet->push_back(path);
	}
	if(notYet)
		std::sort(notYet->begin(), notYet->end());

	std::vector<DiscInfo> found;
	// The images the cue sheets stand for, by their names in lower case.
	std::map<std::string, std::string> covered;
	for(const std::string &cue : cues)
	{
		if(progress && !progress(cue))
			return found;
		std::vector<std::string> files;
		DiscInfo info = inspectCue(cue, &files);
		for(const std::string &file : files)
			covered.emplace(lower(file), file);
		if(!info.platform.empty())
			found.push_back(std::move(info));
	}
	for(const std::string &image : images)
	{
		const std::string path = fs::u8path(image).lexically_normal().u8string();
		const auto cue = covered.find(lower(path));
		if(cue != covered.end() && sameFile(cue->second, path))
			continue;
		if(progress && !progress(image))
			return found;
		DiscInfo info = inspectAlone(image);
		if(!info.platform.empty())
			found.push_back(std::move(info));
	}
	for(const std::string &playlist : playlists)
		groupByPlaylist(found, playlist);
	groupByName(found);
	found.erase(std::remove_if(found.begin(), found.end(), [](const DiscInfo &d) { return d.platform.empty(); }),
		found.end());
	std::sort(found.begin(), found.end(), [](const DiscInfo &a, const DiscInfo &b) {
		const std::string la = lower(a.title), lb = lower(b.title);
		return la != lb ? la < lb : a.discNumber < b.discNumber;
	});
	return found;
}

} // namespace orbislink::fpkg
