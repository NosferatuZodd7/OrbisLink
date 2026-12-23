// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/fpkg/cue_sheet.h"

#include "orbislink/common/tr.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace orbislink::fpkg {

namespace {

namespace fs = std::filesystem;

constexpr uint32_t kFramesPerSecond = 75;
// A CD has 99 tracks, so a cue sheet has no more files than that.
constexpr size_t kMaxTracks = 99;

std::string lower(std::string s)
{
	for(char &c : s)
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return s;
}

std::string upper(std::string s)
{
	for(char &c : s)
		c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
	return s;
}

void appendUtf8(std::string &out, uint32_t c)
{
	if(c < 0x80)
		out += static_cast<char>(c);
	else if(c < 0x800)
	{
		out += static_cast<char>(0xC0 | c >> 6);
		out += static_cast<char>(0x80 | (c & 0x3F));
	}
	else if(c < 0x10000)
	{
		out += static_cast<char>(0xE0 | c >> 12);
		out += static_cast<char>(0x80 | (c >> 6 & 0x3F));
		out += static_cast<char>(0x80 | (c & 0x3F));
	}
	else
	{
		out += static_cast<char>(0xF0 | c >> 18);
		out += static_cast<char>(0x80 | (c >> 12 & 0x3F));
		out += static_cast<char>(0x80 | (c >> 6 & 0x3F));
		out += static_cast<char>(0x80 | (c & 0x3F));
	}
}

bool isUtf8(const std::string &s)
{
	for(size_t i = 0; i < s.size();)
	{
		const unsigned char c = static_cast<unsigned char>(s[i]);
		const size_t more = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2
			: c >= 0xF0 && c < 0xF5 ? 3 : 4;
		if(more == 4 || i + more >= s.size())
			return false;
		uint32_t value = more == 0 ? c : c & (0x3F >> more);
		for(size_t k = 1; k <= more; ++k)
		{
			const unsigned char next = static_cast<unsigned char>(s[i + k]);
			if((next & 0xC0) != 0x80)
				return false;
			value = value << 6 | (next & 0x3F);
		}
		// Not the longest way to write it, nor half of a UTF-16 pair.
		if((more == 2 && value < 0x800) || (more == 3 && (value < 0x10000 || value > 0x10FFFF))
			|| (value >= 0xD800 && value < 0xE000))
			return false;
		i += more + 1;
	}
	return true;
}

// Old rippers wrote names in the code page of their Windows, and Windows
// refuses a path that is not UTF-8 by throwing.
std::string toUtf8(const std::string &s)
{
	if(isUtf8(s))
		return s;
	static const uint16_t high[32] = {0x20AC, 0x81, 0x201A, 0x192, 0x201E, 0x2026, 0x2020, 0x2021, 0x2C6, 0x2030,
		0x160, 0x2039, 0x152, 0x8D, 0x17D, 0x8F, 0x90, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
		0x2DC, 0x2122, 0x161, 0x203A, 0x153, 0x9D, 0x17E, 0x178};
	std::string out;
	for(char ch : s)
	{
		const unsigned char c = static_cast<unsigned char>(ch);
		appendUtf8(out, c >= 0x80 && c < 0xA0 ? high[c - 0x80] : c);
	}
	return out;
}

// Without the byte order mark, and from UTF-16 when the mark says so.
std::string decodeText(const std::string &text)
{
	if(text.compare(0, 3, "\xEF\xBB\xBF") == 0)
		return text.substr(3);
	const bool little = text.compare(0, 2, "\xFF\xFE") == 0;
	if(!little && text.compare(0, 2, "\xFE\xFF") != 0)
		return text;
	std::string out;
	uint32_t first = 0; // of a pair
	for(size_t i = 2; i + 1 < text.size(); i += 2)
	{
		const uint32_t a = static_cast<unsigned char>(text[i]), b = static_cast<unsigned char>(text[i + 1]);
		const uint32_t c = little ? a | b << 8 : a << 8 | b;
		if(c >= 0xD800 && c < 0xDC00)
			first = c;
		else
			appendUtf8(out, first && c >= 0xDC00 && c < 0xE000 ? 0x10000 + ((first - 0xD800) << 10) + (c - 0xDC00) : c);
		if(c < 0xD800 || c >= 0xDC00)
			first = 0;
	}
	return out;
}

std::string trimmed(const std::string &s)
{
	const size_t a = s.find_first_not_of(" \t");
	return a == std::string::npos ? std::string() : s.substr(a, s.find_last_not_of(" \t") - a + 1);
}

// What follows FILE: a name, in quotes or not, and the kind of file.
CueSheet::File parseFile(const std::string &rest)
{
	CueSheet::File file;
	const size_t closing = rest.empty() || rest[0] != '"' ? 0 : rest.rfind('"');
	if(closing > 0)
	{
		file.name = rest.substr(1, closing - 1);
		file.type = upper(trimmed(rest.substr(closing + 1)));
	}
	else
	{
		file.name = rest;
		const size_t space = rest.find_last_of(" \t");
		const std::string last = space == std::string::npos ? std::string() : upper(rest.substr(space + 1));
		for(const char *type : {"BINARY", "MOTOROLA", "WAVE", "MP3", "AIFF", "FLAC"})
			if(last == type)
			{
				file.type = last;
				file.name = trimmed(rest.substr(0, space));
			}
		if(!file.name.empty() && file.name[0] == '"')
			file.name.erase(0, 1);
	}
	file.name = toUtf8(file.name);
	return file;
}

// "mm:ss:ff" in sectors, or -1.
int64_t parseTime(const std::string &s)
{
	int m = 0, c = 0, f = 0;
	char more = 0;
	if(std::sscanf(s.c_str(), "%3d:%2d:%2d%c", &m, &c, &f, &more) != 3 || m < 0 || c < 0 || c > 59 || f < 0 || f > 74)
		return -1;
	const int64_t at = (int64_t(m) * 60 + c) * kFramesPerSecond + f;
	return at < 450000 ? at : -1; // 100 minutes: more than any CD
}

std::string timeText(uint32_t sectors)
{
	char text[32];
	std::snprintf(text, sizeof text, "%02u:%02u:%02u", sectors / kFramesPerSecond / 60,
		sectors / kFramesPerSecond % 60, sectors % kFramesPerSecond);
	return text;
}

std::string lastComponent(const std::string &name)
{
	std::string last = name.substr(name.find_last_of("/\\") + 1);
	while(last.size() > 2 && last[1] == ':') // "C:Game.bin", or "C:C:Game.bin"
		last.erase(0, 2);
	return last == "." || last == ".." ? std::string() : last;
}

std::string extensionOf(const std::string &name)
{
	const std::string last = lastComponent(name);
	const size_t dot = last.rfind('.');
	return dot == std::string::npos ? std::string() : lower(last.substr(dot));
}

uint32_t le(const char *p, int bytes)
{
	uint32_t v = 0;
	for(int i = bytes - 1; i >= 0; --i)
		v = v << 8 | static_cast<unsigned char>(p[i]);
	return v;
}

// Where the sound is in a .wav that holds it as a CD does: 44.1 kHz, stereo,
// 16 bits, not compressed. False for any other.
bool findCdSound(const std::string &path, uint64_t *offset, uint64_t *size)
{
	std::error_code ec;
	const uint64_t fileSize = fs::file_size(fs::u8path(path), ec);
	std::ifstream in(fs::u8path(path), std::ios::binary);
	char b[16];
	if(ec || !in.read(b, 12) || std::memcmp(b, "RIFF", 4) != 0 || std::memcmp(b + 8, "WAVE", 4) != 0)
		return false;
	bool cdSound = false;
	uint64_t at = 12;
	for(int chunks = 0; chunks < 100 && in.seekg(static_cast<std::streamoff>(at)) && in.read(b, 8); ++chunks)
	{
		const uint32_t length = le(b + 4, 4);
		if(std::memcmp(b, "data", 4) == 0)
		{
			*offset = at + 8;
			*size = std::min<uint64_t>(length, fileSize - *offset);
			return cdSound && *size > 0;
		}
		if(std::memcmp(b, "fmt ", 4) == 0 && in.read(b, 16))
			cdSound = (le(b, 2) == 1 || le(b, 2) == 0xFFFE) && le(b + 2, 2) == 2 && le(b + 4, 4) == 44100
				&& le(b + 14, 2) == 16;
		at += 8 + uint64_t(length) + (length & 1);
	}
	return false;
}

} // namespace

bool parseCue(const std::string &written, CueSheet *cue, std::string *error)
{
	*cue = CueSheet();
	std::string why; // the first thing wrong; the names are read to the end
	const auto wrong = [&](const char *what) {
		if(why.empty())
			why = what;
	};
	const std::string text = decodeText(written);
	for(size_t pos = 0; pos < text.size();)
	{
		const size_t end = std::min(text.find_first_of("\r\n", pos), text.size());
		const std::string line = trimmed(text.substr(pos, end - pos));
		pos = end + 1;
		const size_t keyEnd = std::min(line.find_first_of(" \t\""), line.size());
		const std::string key = upper(line.substr(0, keyEnd));
		const std::string rest = trimmed(line.substr(keyEnd));
		if(key == "FILE")
		{
			const CueSheet::File file = parseFile(rest);
			if(file.name.empty())
				continue;
			// Some sheets write the file again before each of its tracks.
			if(!cue->files.empty() && cue->files.back().name == file.name)
				continue;
			if(std::any_of(cue->files.begin(), cue->files.end(),
				   [&](const CueSheet::File &f) { return f.name == file.name; }))
				wrong(QT_TRANSLATE_NOOP("Messages",
				"the cue sheet cannot be followed: it goes back to a file it had left"));
			else if(cue->files.size() == kMaxTracks)
				wrong(QT_TRANSLATE_NOOP("Messages",
				"the cue sheet cannot be followed: it names too many files"));
			else
				cue->files.push_back(file);
			continue;
		}
		if(key != "TRACK" && key != "INDEX" && key != "PREGAP")
			continue;
		const size_t space = std::min(rest.find_first_of(" \t"), rest.size());
		const int number = std::atoi(rest.substr(0, space).c_str());
		std::string value = trimmed(rest.substr(space));
		if(key == "TRACK")
		{
			if(cue->files.empty() || value.empty() || cue->tracks.size() == kMaxTracks
				|| number != static_cast<int>(cue->tracks.size()) + 1)
			{
				wrong(QT_TRANSLATE_NOOP("Messages",
				"the cue sheet cannot be followed: its tracks are not numbered from 1"));
				continue;
			}
			CueSheet::Track track;
			track.number = number;
			track.mode = upper(value);
			cue->tracks.push_back(track);
			continue;
		}
		if(key == "PREGAP")
			value = rest;
		// Some sheets have a note after the time.
		const int64_t at = parseTime(value.substr(0, value.find_first_of(" \t;")));
		if(cue->tracks.empty() || at < 0 || number < 0 || number > 99)
			wrong(QT_TRANSLATE_NOOP("Messages",
				"the cue sheet cannot be followed: a time in it is not valid"));
		else if(key == "PREGAP")
			cue->tracks.back().pregap = static_cast<uint32_t>(at);
		else
			cue->tracks.back().index.push_back({number, cue->files.size() - 1, static_cast<uint32_t>(at)});
		// shortcut: POSTGAP is left out, no PS1 dump was seen with one; add it
		// as silence before the next track if one turns up.
	}
	if(cue->files.empty())
		why = QT_TRANSLATE_NOOP("Messages", "the cue sheet names no file");
	else if(why.empty() && cue->tracks.empty())
		wrong(QT_TRANSLATE_NOOP("Messages",
				"the cue sheet cannot be followed: it has no tracks"));
	for(const CueSheet::Track &track : cue->tracks)
		if(std::none_of(track.index.begin(), track.index.end(), [](const CueSheet::Index &i) { return i.number == 1; }))
			wrong(QT_TRANSLATE_NOOP("Messages",
				"the cue sheet cannot be followed: a track has no start (INDEX 01)"));
	if(error)
		*error = why;
	return why.empty();
}

std::string readCueText(const std::string &cuePath)
{
	std::ifstream in(fs::u8path(cuePath), std::ios::binary);
	std::string text(64 * 1024, '\0');
	in.read(&text[0], static_cast<std::streamsize>(text.size()));
	text.resize(static_cast<size_t>(in.gcount()));
	return text;
}

std::vector<std::string> cueFileNames(const std::string &cueText)
{
	CueSheet cue;
	parseCue(cueText, &cue, nullptr);
	std::vector<std::string> names;
	for(const CueSheet::File &file : cue.files)
	{
		const std::string name = lastComponent(file.name);
		if(!name.empty() && std::find(names.begin(), names.end(), name) == names.end())
			names.push_back(name);
	}
	return names;
}

std::string writtenPath(const std::string &listPath, const std::string &written)
{
	std::string name = toUtf8(written);
	std::replace(name.begin(), name.end(), '\\', '/');
	return (fs::u8path(listPath).parent_path() / fs::u8path(name)).lexically_normal().u8string();
}

std::string resolveCueFile(const std::string &cuePath, const std::string &written)
{
	const std::string name = toUtf8(written);
	const fs::path folder = fs::u8path(cuePath).parent_path();
	const std::string last = lastComponent(name);
	if(last.empty())
		return {};
	std::string slashes = name;
	std::replace(slashes.begin(), slashes.end(), '\\', '/');
	std::error_code ec;
	for(const std::string &way : {name, slashes, last})
	{
		// Never a file of the PC's outside the folder: what is named here goes
		// into a package, or to a console.
		const fs::path given = fs::u8path(way);
		if(given.has_root_path() || std::find(given.begin(), given.end(), fs::path("..")) != given.end())
			continue;
		const fs::path file = folder / given;
		if(fs::is_regular_file(file, ec))
			return file.lexically_normal().u8string();
	}
	const std::string wanted = lower(last);
	for(fs::directory_iterator it(folder.empty() ? fs::path(".") : folder, ec), end; !ec && it != end; it.increment(ec))
	{
		try
		{
			std::error_code notFile;
			const std::string found = it->path().filename().u8string();
			if(lower(toUtf8(found)) == wanted && it->is_regular_file(notFile))
				return (folder / it->path().filename()).lexically_normal().u8string();
		}
		catch(const std::exception &)
		{
			// A name Windows cannot put into UTF-8: not one a cue names.
		}
	}
	return {};
}

std::vector<std::string> cueFilePaths(const std::string &cuePath, const CueSheet &cue)
{
	std::vector<std::string> paths;
	for(const CueSheet::File &file : cue.files)
		paths.push_back(resolveCueFile(cuePath, file.name));
	if(paths.size() == 1 && paths[0].empty())
		paths[0] = resolveCueFile(cuePath, fs::u8path(cuePath).stem().u8string() + ".bin");
	return paths;
}

std::vector<std::string> cueFilePaths(const std::string &cuePath)
{
	CueSheet cue;
	parseCue(readCueText(cuePath), &cue, nullptr);
	std::vector<std::string> paths = cueFilePaths(cuePath, cue);
	paths.erase(std::remove(paths.begin(), paths.end(), std::string()), paths.end());
	return paths;
}

bool joinTracks(const CueSheet &cue, const std::vector<std::string> &paths, uint32_t sectorSize,
	uint32_t dataOffset, std::vector<DiscPart> *parts, std::vector<DiscTrack> *tracks, std::string *error)
{
	parts->clear();
	tracks->clear();
	const auto fail = [&](const std::string &why) {
		if(error)
			*error = why;
		return false;
	};
	const bool raw = sectorSize == kRawSector || sectorSize == kRawSubSector;
	if(!raw && cue.tracks.size() > 1)
		return fail(QT_TRANSLATE_NOOP("Messages", "this disc's data track is not raw (2352 bytes a sector), so it "
			"cannot go with its audio tracks; make a .bin copy of the disc"));
	for(const CueSheet::Track &t : cue.tracks)
	{
		DiscTrack track;
		track.number = t.number;
		// What the disc is, over what the sheet says it is.
		track.mode = t.number > 1 && t.mode == "AUDIO" ? t.mode : trackMode(sectorSize, dataOffset);
		tracks->push_back(track);
	}

	uint32_t at = 0; // sectors of the joined image so far
	const auto add = [&](const std::string &path, uint64_t offset, uint64_t size) {
		if(size == 0)
			return;
		if(!parts->empty() && parts->back().path == path
			&& (path.empty() || parts->back().offset + parts->back().size == offset))
			parts->back().size += size;
		else
			parts->push_back({path, offset, size});
	};
	for(size_t f = 0; f < cue.files.size(); ++f)
	{
		const std::string &name = cue.files[f].name;
		const std::string &type = cue.files[f].type;
		const std::string ext = extensionOf(name);
		uint64_t start = 0, size = 0, count = 0;
		if(type == "MOTOROLA")
			return fail(name + ": " + QT_TRANSLATE_NOOP("Messages",
				"its bytes are swapped (MOTOROLA); make a .bin copy of the disc again without that"));
		if(type == "WAVE" || ext == ".wav")
		{
			if(sectorSize != kRawSector || !findCdSound(paths[f], &start, &size))
				return fail(name + ": " + QT_TRANSLATE_NOOP("Messages",
				"not sound as a CD holds it; make a .bin copy of the disc instead"));
			count = (size + sectorSize - 1) / sectorSize; // the last sector filled with silence
		}
		else if((!type.empty() && type != "BINARY") || ext == ".mp3" || ext == ".flac" || ext == ".ape" || ext == ".ogg")
			return fail(name + ": " + QT_TRANSLATE_NOOP("Messages",
				"compressed sound (MP3, FLAC...); make a .bin copy of the disc instead"));
		else
		{
			std::error_code ec;
			size = fs::file_size(fs::u8path(paths[f]), ec);
			// A cut sector is only harmless at the very end.
			if(ec || size < sectorSize || (size % sectorSize != 0 && f + 1 < cue.files.size()))
				return fail(name + ": " + QT_TRANSLATE_NOOP("Messages",
				"not made of whole CD sectors; make a copy of the disc again"));
			count = size / sectorSize;
		}
		if(at + count > 0xFFFFFFFFull / sectorSize)
			return fail(name + ": " + QT_TRANSLATE_NOOP("Messages",
				"too big for a CD"));

		uint64_t from = 0; // sectors of this file already placed
		const auto placeUpTo = [&](uint64_t to) {
			const uint64_t first = from * sectorSize, end = to * sectorSize;
			const uint64_t held = std::min(end, size);
			add(paths[f], start + first, held - first);
			add(std::string(), 0, end - held);
			at += static_cast<uint32_t>(to - from);
			from = to;
		};
		for(size_t n = 0; n < cue.tracks.size(); ++n)
			for(size_t i = 0; i < cue.tracks[n].index.size(); ++i)
			{
				const CueSheet::Index &index = cue.tracks[n].index[i];
				if(index.file != f)
					continue;
				if(index.at < from || index.at >= count)
					return fail(name + ": " + QT_TRANSLATE_NOOP("Messages",
						"a track of the cue sheet starts where this file has none"));
				placeUpTo(index.at);
				std::vector<DiscTrack::Index> &out = (*tracks)[n].index;
				// Silence that is in no file goes into the image, or every
				// track after it would start early. The first track's is the
				// disc's lead-in, which no image has.
				const uint32_t pregap = n > 0 && i == 0 ? cue.tracks[n].pregap : 0;
				if(pregap > 0)
				{
					out.push_back({0, at});
					add(std::string(), 0, uint64_t(pregap) * sectorSize);
					at += pregap;
					if(index.number == 0)
						continue; // it starts with the silence
				}
				out.push_back({index.number, at});
			}
		placeUpTo(count);
	}
	return true;
}

std::string trackMode(uint32_t sectorSize, uint32_t dataOffset)
{
	if(sectorSize == 2048)
		return "MODE1/2048";
	if(sectorSize == 2336)
		return "MODE2/2336";
	return dataOffset == 16 ? "MODE1/2352" : "MODE2/2352";
}

std::string writeCue(const std::vector<DiscTrack> &tracks, const std::string &imageName)
{
	std::string text = "FILE \"" + imageName + "\" BINARY\n";
	char number[16];
	for(const DiscTrack &t : tracks)
	{
		std::snprintf(number, sizeof number, "%02d", t.number);
		text += std::string("  TRACK ") + number + " " + t.mode + "\n";
		for(const DiscTrack::Index &i : t.index)
		{
			std::snprintf(number, sizeof number, "%02d", i.number);
			text += std::string("    INDEX ") + number + " " + timeText(i.at) + "\n";
		}
	}
	return text;
}

std::vector<uint8_t> writeToc(const std::vector<DiscTrack> &tracks, uint64_t sectors)
{
	std::vector<uint8_t> toc;
	const auto bcd = [](uint64_t v) { return static_cast<uint8_t>(v % 10 + 16 * (v / 10 % 10)); };
	// Times count from two seconds before the image. cue2toc writes a whole
	// second as frame 75 of the one before, and this does too.
	const auto time = [&](uint64_t sector) {
		uint64_t t = std::min<uint64_t>(sector + 2 * kFramesPerSecond, 449999);
		const uint64_t frame = t % kFramesPerSecond == 0 ? kFramesPerSecond : t % kFramesPerSecond;
		t = (t - frame) / kFramesPerSecond;
		for(uint64_t v : {t / 60, t % 60, frame})
			toc.push_back(bcd(v));
	};
	toc.insert(toc.end(), {0x41, 0, 0xA0, 0, 0, 0, 0, 0x01, 0x20, 0x00});
	toc.insert(toc.end(), {0x01, 0, 0xA1, 0, 0, 0, 0, bcd(tracks.size()), 0, 0});
	toc.insert(toc.end(), {0x01, 0, 0xA2, 0, 0, 0, 0});
	time(sectors);
	for(size_t n = 0; n < tracks.size(); ++n)
	{
		if(n == 0)
		{
			toc.insert(toc.end(), {0x41, 0, 0x01, 0, 0, 0, 0, 0x00, 0x02, 0x00});
			continue;
		}
		uint32_t start = 0;
		for(const DiscTrack::Index &i : tracks[n].index)
			if(i.number == 1)
				start = i.at;
		uint32_t gap = start;
		for(const DiscTrack::Index &i : tracks[n].index)
			if(i.number == 0)
				gap = i.at;
		toc.insert(toc.end(), {0x01, 0, bcd(n + 1)});
		time(gap);
		toc.push_back(0);
		time(start);
	}
	return toc;
}

} // namespace orbislink::fpkg
