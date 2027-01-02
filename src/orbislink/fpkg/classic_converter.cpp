// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/fpkg/classic_converter.h"

#include "orbislink/common/tr.h"
#include "orbislink/fpkg/classic_settings.h"
#include "orbislink/fpkg/cue_sheet.h"
#include "orbislink/fpkg/param_sfo.h"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace orbislink::fpkg {

namespace {

namespace fs = std::filesystem;

std::string lower(std::string s)
{
	for(char &c : s)
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return s;
}

bool fileExists(const fs::path &p)
{
	std::error_code ec;
	return fs::is_regular_file(p, ec);
}

std::vector<std::string> readLines(const fs::path &p)
{
	std::vector<std::string> lines;
	std::ifstream in(p, std::ios::binary);
	std::string line;
	while(std::getline(in, line))
	{
		if(!line.empty() && line.back() == '\r')
			line.pop_back();
		lines.push_back(line);
	}
	return lines;
}

void setOrAdd(std::vector<std::string> &lines, const std::string &key, const std::string &value)
{
	for(std::string &l : lines)
	{
		if(l.rfind(key, 0) == 0)
		{
			l = key + value;
			return;
		}
	}
	lines.push_back(key + value);
}

Bytes joinLines(const std::vector<std::string> &lines)
{
	std::string text;
	for(const std::string &l : lines)
		text += l + "\n";
	return Bytes(text.begin(), text.end());
}

// Every file under `dir`, as (path inside, path on disk), in a stable order.
std::vector<std::pair<std::string, std::string>> listFiles(const fs::path &dir)
{
	std::vector<std::pair<std::string, std::string>> out;
	std::error_code ec;
	for(fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
		!ec && it != end; it.increment(ec))
	{
		if(!it->is_regular_file(ec))
			continue;
		std::string rel = fs::relative(it->path(), dir, ec).generic_u8string();
		out.emplace_back(rel, it->path().u8string());
	}
	std::sort(out.begin(), out.end());
	return out;
}

std::string utcDate(int64_t now)
{
	const std::time_t t = static_cast<std::time_t>(now);
	std::tm tm {};
#ifdef _WIN32
	gmtime_s(&tm, &t);
#else
	gmtime_r(&t, &tm);
#endif
	char buffer[16];
	std::strftime(buffer, sizeof buffer, "%Y%m%d", &tm);
	return buffer;
}

void addMemory(PkgRequest &request, const std::string &target, Bytes data)
{
	PkgSource s;
	s.targetPath = target;
	s.data = std::move(data);
	request.files.push_back(std::move(s));
}

// The disc's image. PS2: the emulator reads an ISO, so a game on CD held as
// a raw .bin gives the one inside it. PS1: the whole sectors, but not the
// subchannel some images have after each.
void addImage(PkgRequest &request, const std::string &target, const DiscInfo &disc)
{
	PkgSource s;
	s.targetPath = target;
	if(disc.parts.empty())
		s.sourcePath = disc.path;
	for(const DiscPart &part : disc.parts)
		s.parts.push_back({part.path, part.offset, part.size});
	if(disc.platform == "ps2" && disc.sectorSize != 2048)
	{
		s.rawSectorSize = disc.sectorSize;
		s.rawDataOffset = disc.dataOffset;
	}
	else if(disc.platform == "ps1" && disc.sectorSize == kRawSubSector)
	{
		s.rawSectorSize = disc.sectorSize;
		s.rawDataSize = kRawSector;
	}
	request.files.push_back(std::move(s));
}

void addPs1Disc(PkgRequest &request, const std::string &name, const DiscInfo &disc)
{
	std::vector<DiscTrack> tracks = disc.tracks;
	if(tracks.empty())
		tracks = {{1, trackMode(disc.sectorSize, disc.dataOffset), {{1, 0}}}};
	const std::string cue = writeCue(tracks, name + ".bin");
	addMemory(request, "data/" + name + ".cue", Bytes(cue.begin(), cue.end()));
	addMemory(request, "data/" + name + ".toc", writeToc(tracks, disc.size / disc.sectorSize));
	addImage(request, "data/" + name + ".bin", disc);
}

} // namespace

EmulatorInfo findEmulators(const std::string &folder)
{
	// The layout of the downloaded files (see classics_assets.h):
	// emus/<name>/eboot.bin, lua_include/, ps2ids.txt, ps1ids.txt.
	EmulatorInfo info;
	if(folder.empty())
		return info;
	const fs::path root = fs::u8path(folder);
	std::error_code ec;
	if(fs::is_directory(root / "lua_include", ec))
		info.luaInclude = (root / "lua_include").u8string();
	if(fs::is_directory(root / "ps2-configs", ec))
		info.configsDir = (root / "ps2-configs").u8string();
	if(fileExists(root / "ps2ids.txt"))
		info.titleDatabase = (root / "ps2ids.txt").u8string();
	if(fileExists(root / "ps1ids.txt"))
		info.ps1TitleDatabase = (root / "ps1ids.txt").u8string();
	std::vector<fs::path> dirs;
	for(fs::directory_iterator it(root / "emus", ec), end; !ec && it != end; it.increment(ec))
		if(it->is_directory(ec) && fileExists(it->path() / "eboot.bin"))
			dirs.push_back(it->path());
	std::sort(dirs.begin(), dirs.end());
	for(const fs::path &d : dirs)
	{
		const std::string name = lower(d.filename().u8string());
		if(fileExists(d / "ps2-emu-compiler.self"))
		{
			info.ps2Dirs[d.filename().u8string()] = d.u8string();
			// "Jak v2" is easy-ps2-fpkg's default: most games are happy with it.
			if(info.ps2Dir.empty() || name == "jak v2")
			{
				info.ps2Dir = d.u8string();
				info.ps2Name = d.filename().u8string();
			}
		}
		// Without its compiler a PS2 emulator is not a PS1 one, only broken.
		else if(name == "ps1hd" || (info.ps1Dir.empty() && name.find("psp") == std::string::npos
				&& !fileExists(d / "config-emu-ps4.txt")))
			info.ps1Dir = d.u8string();
	}
	return info;
}

bool emulatorsComplete(const EmulatorInfo &emulators)
{
	return lower(emulators.ps2Name) == "jak v2" && emulators.hasPs1()
		&& fileExists(fs::u8path(emulators.ps2Dir) / "sce_sys" / "param.sfo");
}

std::string lookupTitle(const std::string &databasePath, const std::string &titleId)
{
	if(databasePath.empty() || titleId.empty())
		return {};
	// "SLUS20946;Title" in ps2ids.txt, "SLPS-00965;Title" in ps1ids.txt.
	auto key = [](const std::string &id) {
		std::string k;
		for(char c : id)
			if(c != '-' && c != '_' && c != '.')
				k += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		return k;
	};
	const std::string wanted = key(titleId);
	std::ifstream in(fs::u8path(databasePath));
	std::string line;
	while(std::getline(in, line))
	{
		const size_t semicolon = line.find(';');
		if(semicolon == std::string::npos || key(line.substr(0, semicolon)) != wanted)
			continue;
		std::string title = line.substr(semicolon + 1);
		while(!title.empty() && (title.back() == '\r' || title.back() == ' '))
			title.pop_back();
		// Some names are quoted, for their commas: "Incredibles, The".
		if(title.size() >= 2 && title.front() == '"' && title.back() == '"')
			title = title.substr(1, title.size() - 2);
		return title;
	}
	return {};
}

std::string packageFileName(const std::string &title, const std::string &titleId)
{
	// Plain letters, digits and dashes: the name survives FTP servers and
	// the console's file browser as it is.
	std::string clean;
	bool dash = false;
	for(char c : title)
	{
		const unsigned char u = static_cast<unsigned char>(c);
		if(std::isalnum(u) && u < 128)
		{
			if(dash && !clean.empty())
				clean += '-';
			clean += c;
			dash = false;
		}
		else
			dash = true;
	}
	if(clean.size() > 60)
		clean.resize(60);
	if(clean.empty())
		clean = "Game";
	return clean + "_" + titleId + ".pkg";
}

std::string whyNotConverted(const DiscInfo &disc)
{
	const bool ps2 = disc.platform == "ps2";
	if(disc.platform != "ps1" && !ps2)
		return disc.problem.empty() ? QT_TRANSLATE_NOOP("Messages", "this is not a PS1 or PS2 disc") : disc.problem;
	if(!disc.problem.empty() || disc.titleId.size() == 9)
		return disc.problem;
	if(!ps2)
		return QT_TRANSLATE_NOOP("Messages",
			"this disc does not say its serial; put it in front of the file's name, like SLUS-12345 Name.bin");
	if(!disc.bootFile.empty())
		return std::string(QT_TRANSLATE_NOOP("Messages", "this is a disc of software or a tool, not a game (such as "
			"PS2 Linux, which needs the PS2's hard disk and network adapter); it starts")) + ": " + disc.bootFile;
	return QT_TRANSLATE_NOOP("Messages", "the disc's serial could not be read");
}

bool prepareClassic(const DiscInfo &disc, const EmulatorInfo &emulators,
	const ClassicOptions &options, PkgRequest *request, ClassicResult *result, std::string *error)
{
	auto fail = [&](const std::string &message) {
		if(error)
			*error = message;
		return false;
	};
	const bool ps2 = disc.platform == "ps2";
	const std::string problem = whyNotConverted(disc);
	if(!problem.empty())
		return fail(problem);
	std::vector<const DiscInfo *> discs = {&disc};
	for(const DiscInfo &next : disc.moreDiscs)
	{
		if(!next.problem.empty())
			return fail(next.fileName + ": " + next.problem);
		if(next.platform != disc.platform)
			return fail(QT_TRANSLATE_NOOP("Messages", "the discs of a game must all be PS1 or all PS2"));
		discs.push_back(&next);
	}
	if(discs.size() > maxDiscs(disc.platform))
		return fail(std::string(QT_TRANSLATE_NOOP("Messages", "this game has more discs than a package holds")) + " ("
			+ std::to_string(maxDiscs(disc.platform)) + ")");
	const std::string emuDir = ps2 ? ps2EmulatorFor(disc, emulators, options) : emulators.ps1Dir;
	if(emuDir.empty())
		return fail(ps2 ? QT_TRANSLATE_NOOP("Messages", "the PS2 emulator files are not there")
			: QT_TRANSLATE_NOOP("Messages", "the PS1 emulator files are not there"));

	// The name: the one given, else the emulator's title list, else the
	// file's name.
	std::string title = options.title;
	if(title.empty())
	{
		title = lookupTitle(ps2 ? emulators.titleDatabase : emulators.ps1TitleDatabase, disc.titleId);
		if(discs.size() > 1)
			title = titleWithoutDisc(title);
	}
	if(title.empty())
		title = disc.title;

	const std::string contentId = "UP9000-" + disc.titleId + "_00-" + disc.titleId
		+ (ps2 ? "0000001" : "PS1FPKG");

	PkgRequest req;
	req.maker = options.maker;
	req.contentId = contentId;
	req.volumeTime = options.now;
	req.creationDate = utcDate(options.now);

	// PS2: easy-ps2-fpkg's recipe. The emulator folder is copied as it is,
	// then the shared lua_include over it; its config gets the game's
	// serial; its own param.sfo gets the game's IDs and name.
	// PS1: PS Classics fPKG Builder's — the emulator, a config and a
	// param.sfo written for the game.
	const std::string configName = ps2 ? "config-emu-ps4.txt" : "config-title.txt";
	std::map<std::string, PkgSource> files;
	auto put = [&](const std::string &target, const std::string &path) {
		PkgSource s;
		s.targetPath = target;
		s.sourcePath = path;
		files[target] = std::move(s);
	};
	std::vector<std::string> config;
	Bytes templateSfo;
	for(const auto &f : listFiles(fs::u8path(emuDir)))
	{
		if(f.first == configName)
		{
			if(ps2)
				config = readLines(fs::u8path(f.second));
			continue;
		}
		if(f.first == "sce_sys/param.sfo")
		{
			std::ifstream in(fs::u8path(f.second), std::ios::binary);
			templateSfo.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
			continue;
		}
		put(f.first, f.second);
	}
	if(ps2 && !emulators.luaInclude.empty())
		for(const auto &f : listFiles(fs::u8path(emulators.luaInclude)))
			put("lua_include/" + f.first, f.second);
	for(auto &f : files)
		req.files.push_back(std::move(f.second));

	if(ps2)
	{
		if(config.empty())
			config = {"--path-vmc=\"/tmp/vmc\"", "--host-audio=1", "--host-display-mode=full",
				"--rom=\"PS20220WD20050620.crack\""};
		setOrAdd(config, "--ps2-title-id=", disc.serial);
		if(discs.size() > 1)
			setOrAdd(config, "--max-disc-num=", std::to_string(discs.size()));
		else if(std::none_of(config.begin(), config.end(),
			   [](const std::string &l) { return l.rfind("--max-disc-num=", 0) == 0; }))
			config.push_back("--max-disc-num=1");
	}
	else
	{
		config = {"--ps4-trophies=0", "--ps5-uds=0", "--trophies=0"};
		// The emulator looks for the serial in the disc, and takes a disc that
		// does not say it for a Japanese one. Nine characters, or it stops.
		config.push_back("--ps1-title-id=" + disc.titleId);
		config.push_back("--image=\"data/disc1.bin\"");
		// The emulator's own list of discs to change to counts from 0.
		for(size_t i = 0; discs.size() > 1 && i < discs.size(); ++i)
		{
			const std::string id = std::to_string(i), number = std::to_string(i + 1);
			config.push_back("--image" + id + "=\"data/disc" + number + ".bin\"");
			config.push_back("--imageName" + id + "=\"Disc " + number + "\"");
		}
	}
	ClassicResult res;
	const bool settled = ps2 ? applyPs2Settings(disc, emulators, options, &config, &req, error, &res.leftOut, &res.notes)
							 : applyPs1Settings(disc, options, &config, &req, error, &res.leftOut);
	if(!settled)
		return false;
	// A folder the package does not have is not named to the emulator: "Rogue v1" ships these lines on.
	for(const std::string folder : { "patches", "trophy_data", "feature_data" })
		if(std::none_of(req.files.begin(), req.files.end(),
			   [&](const PkgSource &s) { return s.targetPath.rfind(folder + "/", 0) == 0; }))
			for(std::string &line : config)
				if(line.rfind("--path-", 0) == 0 && line.find("=\"/app0/" + folder + "\"") != std::string::npos)
					line.insert(0, "#");
	addMemory(req, configName, joinLines(config));

	ParamSfo sfo;
	if(ps2)
	{
		std::string why;
		if(templateSfo.empty() || !sfo.parse(templateSfo, &why))
			return fail(QT_TRANSLATE_NOOP("Messages", "the emulator has no usable sce_sys/param.sfo"));
		sfo.setString("CONTENT_ID", contentId, 48);
		sfo.setString("TITLE", title, 128);
		sfo.setString("TITLE_ID", disc.titleId, 12);
	}
	else
	{
		sfo.setInteger("APP_TYPE", 1);
		sfo.setString("APP_VER", "01.00", 8);
		sfo.setInteger("ATTRIBUTE", 0);
		sfo.setString("CATEGORY", "gd", 4);
		sfo.setString("CONTENT_ID", contentId, 48);
		sfo.setInteger("DOWNLOAD_DATA_SIZE", 0);
		sfo.setString("FORMAT", "obs", 4);
		sfo.setInteger("PARENTAL_LEVEL", 5);
		sfo.setInteger("SYSTEM_VER", 0);
		sfo.setString("TITLE", title, 128);
		sfo.setString("TITLE_ID", disc.titleId, 12);
		sfo.setString("VERSION", "01.00", 8);
	}
	addMemory(req, "sce_sys/param.sfo", sfo.serialize());

	// Art: the game's cover when there is one, else the emulator's own.
	auto replace = [&](const std::string &target, const Bytes &data) {
		req.files.erase(std::remove_if(req.files.begin(), req.files.end(),
							[&](const PkgSource &s) { return s.targetPath == target; }),
			req.files.end());
		addMemory(req, target, data);
	};
	if(!options.icon.empty())
		replace("sce_sys/icon0.png", options.icon);
	if(!options.background.empty())
	{
		replace("sce_sys/pic1.png", options.background);
		replace("sce_sys/pic0.png", options.background);
	}

	// The discs last: they are most of the package.
	for(size_t i = 0; i < discs.size(); ++i)
	{
		const std::string number = std::to_string(i + 1);
		if(ps2)
			addImage(req, "image/disc0" + number + ".iso", *discs[i]);
		else
			addPs1Disc(req, "disc" + number, *discs[i]);
	}

	res.contentId = contentId;
	res.titleId = disc.titleId;
	res.title = title;
	const std::string fileName = options.fileName.empty() ? packageFileName(title, disc.titleId) : options.fileName;
	res.pkgPath = (fs::u8path(options.outputDir) / fs::u8path(fileName)).u8string();
	if(request)
		*request = std::move(req);
	if(result)
		*result = res;
	return true;
}

uint64_t packageSpaceNeeded(const PkgRequest &request)
{
	constexpr uint64_t block = 0x10000;
	uint64_t needed = 0;
	std::set<std::string> folders;
	for(const PkgSource &s : request.files)
	{
		uint64_t size = s.data.size();
		if(!s.parts.empty())
		{
			size = 0;
			for(const PkgSource::Part &part : s.parts)
				size += part.size;
		}
		else if(!s.sourcePath.empty())
		{
			// A size that cannot be read counts nothing (it is -1 then).
			std::error_code ec;
			size = fs::file_size(fs::u8path(s.sourcePath), ec);
			if(ec)
				size = 0;
		}
		if(s.rawSectorSize > 0)
			size = size / s.rawSectorSize * s.rawDataSize;
		needed += (size + block - 1) / block * block;
		for(size_t slash = s.targetPath.rfind('/'); slash != std::string::npos && slash > 0;
			slash = s.targetPath.rfind('/', slash - 1))
			folders.insert(s.targetPath.substr(0, slash));
	}
	// A block per folder, about a thousandth for the block tables and
	// digests, 256 bytes to list each file, and what every package has.
	return needed + folders.size() * block + needed / 1000 + request.files.size() * 256 + (32ull << 20);
}

bool convertClassic(const DiscInfo &disc, const EmulatorInfo &emulators,
	const ClassicOptions &options, const PkgProgress &progress, ClassicResult *result,
	std::string *error)
{
	PkgRequest request;
	ClassicResult res;
	if(!prepareClassic(disc, emulators, options, &request, &res, error))
		return false;

	std::error_code ec;
	fs::create_directories(fs::u8path(options.outputDir), ec);
	// Room for it, checked before spending minutes on it.
	const uint64_t needed = packageSpaceNeeded(request);
	const fs::space_info space = fs::space(fs::u8path(options.outputDir), ec);
	if(!ec && space.available < needed)
	{
		if(error)
		{
			std::ostringstream m;
			m << "not enough free space in the output folder (needs about " << (needed >> 20)
			  << " MB, has " << (space.available >> 20) << " MB)";
			*error = m.str();
		}
		return false;
	}
	if(options.lastFileName)
		request.lastPath = [&]() {
			return res.pkgPath = (fs::u8path(options.outputDir) / fs::u8path(options.lastFileName())).u8string();
		};
	if(!buildFakePkg(request, res.pkgPath, progress, error))
		return false;
	if(result)
		*result = res;
	return true;
}

} // namespace orbislink::fpkg
