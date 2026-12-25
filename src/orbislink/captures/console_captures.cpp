// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/captures/console_captures.h"

#include "orbislink/common/util.h"
#include "orbislink/library/shelf.h"

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <deque>

namespace orbislink {

namespace {

std::string kindOfCapture(const std::string &name)
{
	const std::string ext = fileExtensionLower(name);
	if(ext == ".jpg" || ext == ".jpeg" || ext == ".png")
		return "photo";
	if(ext == ".mp4" || ext == ".webm" || ext == ".mkv" || ext == ".m4v")
		return "video";
	return std::string();
}

// A game's title ID (CUSA12345, PPSA01234), not a system application's
// (NPXS40087, the PS5's capture service) nor a folder of the console's own.
bool looksLikeTitleId(const std::string &name)
{
	if(name.size() != 9 || name.compare(0, 4, "NPXS") == 0)
		return false;
	for(size_t i = 0; i < 9; ++i)
		if(i < 4 ? (name[i] < 'A' || name[i] > 'Z') : (name[i] < '0' || name[i] > '9'))
			return false;
	return true;
}

// A PS5 names a capture after when it was taken (YYYYMMDD_hhmmss_…), on the
// console's clock, read here as this PC's: the listing's own date may be
// to the minute or the day only. 0 when the name is not of that form.
int64_t timeFromName(const std::string &name)
{
	if(name.size() < 15 || name[8] != '_'
		|| (name.substr(0, 8) + name.substr(9, 6)).find_first_not_of("0123456789") != std::string::npos)
		return 0;
	const auto number = [&name](size_t at, size_t length) { return std::atoi(name.substr(at, length).c_str()); };
	std::tm taken {};
	taken.tm_year = number(0, 4) - 1900;
	taken.tm_mon = number(4, 2) - 1;
	taken.tm_mday = number(6, 2);
	taken.tm_hour = number(9, 2);
	taken.tm_min = number(11, 2);
	taken.tm_sec = number(13, 2);
	taken.tm_isdst = -1;
	// mktime() moves a date that does not exist (30 February, the hour the
	// clocks skip) to one that does.
	std::tm real = taken;
	const std::time_t seconds = std::mktime(&real);
	return seconds > 0 && real.tm_mon == taken.tm_mon && real.tm_mday == taken.tm_mday && real.tm_hour == taken.tm_hour
			&& real.tm_min == taken.tm_min && real.tm_sec == taken.tm_sec ? static_cast<int64_t>(seconds) : 0;
}

// The pictures and clips under `root`, down to `maxDepth` levels of folders,
// added to `found`. `error` (may be null) gets why `root` itself could not be
// read.
//
// A PS4 keeps them in photo/<game> and video/<game>; its "thumbnail" folders
// are the system's own small pictures, skipped. A PS5 (as read from a
// third-party tool's source, PS5-Upload-Suite, not yet seen here) keeps
// its photos encrypted, as .dat with a .meta beside, in
// photo/NPXS40087/NPXS40087/<bucket>; the only pictures that can be read
// are its previews, thumbnails/photo/NPXS40087/NPXS40087/<bucket>/<name>.jpg.jpeg.
// So on a PS5 the thumbnails folders are what is listed, the folders are
// not games (the game is left empty unless one is a title ID), and the date
// is the name's.
void walkCaptures(FtpClient &ftp, const std::string &root, int maxDepth, bool ps5, std::vector<Capture> *found,
	int *budget, std::string *error, const std::atomic<bool> &stop)
{
	std::deque<std::pair<std::string, int>> dirs { { root, 0 } };
	const int64_t now = static_cast<int64_t>(std::time(nullptr));
	bool first = true;
	while(!dirs.empty() && *budget > 0 && !stop.load())
	{
		const auto [dir, depth] = dirs.front();
		dirs.pop_front();
		std::vector<FtpEntry> entries;
		const FtpResult listed = ftp.list(dir, &entries);
		if(!listed.ok)
		{
			if(first && error)
				*error = listed.message;
			first = false;
			continue;
		}
		first = false;
		const std::string parent = dir.substr(dir.find_last_of('/') + 1);
		for(const FtpEntry &entry : entries)
		{
			if(--*budget <= 0)
				break;
			if(entry.name.empty() || entry.name[0] == '.')
				continue;
			const std::string path = dir + "/" + entry.name;
			if(entry.isDirectory)
			{
				if(depth < maxDepth && (ps5 || toLower(entry.name).find("thumbnail") == std::string::npos))
					dirs.emplace_back(path, depth + 1);
				continue;
			}
			// The PS5's encrypted originals (.dat, .meta) are not among these.
			const std::string kind = kindOfCapture(entry.name);
			if(kind.empty())
				continue;
			Capture capture;
			capture.path = path;
			capture.name = entry.name;
			capture.kind = kind;
			const std::string lowered = toLower(parent);
			if(ps5)
				capture.game = looksLikeTitleId(parent) ? parent : std::string();
			else
				capture.game = lowered == "photo" || lowered == "video" || lowered == "av_contents" ? std::string() : parent;
			capture.size = entry.size;
			capture.time = ps5 ? timeFromName(entry.name) : 0;
			if(capture.time == 0)
				capture.time = library::ftpListingTime(entry.modified, now);
			found->push_back(capture);
		}
	}
}

} // namespace

std::vector<Capture> listCaptures(FtpClient &ftp, bool ps5, std::string *error, const std::atomic<bool> &stop)
{
	std::vector<Capture> found;
	int budget = 20000;
	// thumbnails/photo/NPXS40087/NPXS40087/<bucket> is five folders down.
	walkCaptures(ftp, kCapturesRoot, ps5 ? 6 : 4, ps5, &found, &budget, error, stop);
	if(ps5 && found.empty() && (!error || error->empty()))
	{
		std::vector<FtpEntry> users;
		if(ftp.list("/user/home", &users).ok)
			for(const FtpEntry &user : users)
				if(user.isDirectory && !user.name.empty() && user.name[0] != '.' && !stop.load())
					walkCaptures(ftp, "/user/home/" + user.name + "/screenshot", 2, ps5, &found, &budget, nullptr,
						stop);
	}
	std::sort(found.begin(), found.end(), [](const Capture &a, const Capture &b) {
		return a.time != b.time ? a.time > b.time : a.path > b.path;
	});
	return found;
}

} // namespace orbislink
