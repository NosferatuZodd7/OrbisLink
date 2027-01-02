// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/saves/save_vault.h"

#include "orbislink/common/installation.h"
#include "orbislink/common/json.h"
#include "orbislink/common/log.h"
#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"
#include "orbislink/ftp/ftp_client.h"
#include "orbislink/pkg/sfo_parser.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <mutex>
#include <set>

namespace fs = std::filesystem;

namespace orbislink {

namespace {

// An account folder under /user/home: eight hex digits.
bool isAccountId(const std::string &name)
{
	if(name.size() != 8)
		return false;
	return std::all_of(name.begin(), name.end(),
		[](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; });
}

// The date as LIST gives it comes in two shapes: "Oct 03 18:42" for recent
// files and "Oct 03 2025" for old ones; the same file can change shape when
// it ages, and keeps its day. Of a save written again since then the day is another.
bool sameModified(const std::string &a, const std::string &b)
{
	if(a.empty() || b.empty())
		return true;
	const bool aTime = a.find(':') != std::string::npos;
	const bool bTime = b.find(':') != std::string::npos;
	return aTime != bTime ? a.substr(0, a.rfind(' ')) == b.substr(0, b.rfind(' ')) : a == b;
}

std::string localStamp(const char *format)
{
	const std::time_t now = std::time(nullptr);
	std::tm parts {};
#ifdef _WIN32
	localtime_s(&parts, &now);
#else
	localtime_r(&now, &parts);
#endif
	char text[32] = {};
	std::strftime(text, sizeof(text), format, &parts);
	return text;
}

bool readFile(const std::string &path, std::vector<uint8_t> *data)
{
	std::ifstream in(fs::u8path(path), std::ios::binary);
	if(!in)
		return false;
	data->assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	return true;
}

// A save's own files in savedata_meta are its param.sfo and icon: anything
// bigger is not one of them.
constexpr int64_t kMetaFileMax = 4 * 1024 * 1024;

void ensureDir(const std::string &path)
{
	std::error_code ignored;
	fs::create_directories(fs::u8path(path), ignored);
}

// The names a save's param.sfo gives it.
void readSfo(const std::string &path, SaveInfo &save)
{
	std::vector<uint8_t> data;
	Sfo sfo;
	if(!readFile(path, &data) || !sfo.parse(data))
		return;
	const std::string title = sfo.stringValue("MAINTITLE", sfo.stringValue("TITLE"));
	if(!title.empty())
		save.gameTitle = title;
	const std::string subtitle = sfo.stringValue("SUBTITLE");
	if(!subtitle.empty())
		save.saveTitle = subtitle;
	const std::string detail = sfo.stringValue("DETAIL");
	if(!detail.empty())
		save.detail = detail;
	if(const SfoEntry *account = sfo.find("ACCOUNT_ID"))
	{
		if(account->value.size() >= 8)
		{
			static const char *digits = "0123456789abcdef";
			std::string hex;
			for(size_t i = 0; i < 8; ++i)
			{
				hex += digits[account->value[i] >> 4];
				hex += digits[account->value[i] & 0x0F];
			}
			// All zeros: a save made offline, with no account.
			if(hex != std::string(16, '0'))
				save.accountId = hex;
		}
	}
}

Json filesToJson(const std::vector<SaveFile> &files)
{
	Json list = Json::makeArray();
	for(const SaveFile &file : files)
	{
		Json item = Json::makeObject();
		item.set("relative", Json::fromString(file.relative));
		item.set("size", Json::fromInt(file.size));
		item.set("modified", Json::fromString(file.modified));
		list.push(std::move(item));
	}
	return list;
}

std::vector<SaveFile> filesFromJson(const Json &list)
{
	std::vector<SaveFile> files;
	for(const Json &item : list.items())
		files.push_back({ item["relative"].toString(), item["size"].toInt(), item["modified"].toString() });
	return files;
}

// The copies known on consoles: the most recent few, one per console user.
constexpr size_t kCopiesKept = 16;

Json copiesToJson(const std::vector<SaveCopy> &copies)
{
	Json list = Json::makeArray();
	for(const SaveCopy &copy : copies)
	{
		Json item = Json::makeObject();
		item.set("user", Json::fromString(copy.user));
		item.set("stamp", Json::fromString(copy.stamp));
		item.set("files", filesToJson(copy.files));
		list.push(std::move(item));
	}
	return list;
}

std::vector<SaveCopy> copiesFromJson(const Json &list)
{
	std::vector<SaveCopy> copies;
	for(const Json &item : list.items())
		copies.push_back({ item["user"].toString(), item["stamp"].toString(), filesFromJson(item["files"]) });
	return copies;
}

// This user's copy is now this one, or is about to be (`going`: the one it has stays noted too); the other users' stay.
void recordCopy(std::vector<SaveCopy> &copies, SaveCopy copy, bool going = false)
{
	copies.erase(std::remove_if(copies.begin(), copies.end(),
					 [&](const SaveCopy &c) { return !going && c.user == copy.user; }),
		copies.end());
	copies.push_back(std::move(copy));
	if(copies.size() > kCopiesKept)
		copies.erase(copies.begin(), copies.end() - kCopiesKept);
}

Json stringsToJson(const std::vector<std::string> &values)
{
	Json list = Json::makeArray();
	for(const std::string &value : values)
		list.push(Json::fromString(value));
	return list;
}

std::vector<std::string> stringsFromJson(const Json &list)
{
	std::vector<std::string> values;
	for(const Json &item : list.items())
		if(!item.toString().empty())
			values.push_back(item.toString());
	return values;
}

void addUser(std::vector<std::string> &users, const std::string &user)
{
	if(!user.empty() && std::find(users.begin(), users.end(), user) == users.end())
		users.push_back(user);
}

// "savedata/x" → the console path of that file; "meta/x" (or "meta/x/y")
// → under the game's folder in savedata_meta.
std::string consolePathOf(const SaveInfo &save, const std::string &relative)
{
	if(startsWith(relative, "savedata/"))
		return SaveVault::consoleSaveDir(save.account, save.titleId) + "/" + relative.substr(9);
	return SaveVault::consoleMetaRoot(save.account, save.titleId) + "/" + relative.substr(5);
}

// Only plain names: a file name from the console or a vault.json must not
// lead outside its folder. "savedata/<file>", "meta/<file>" or
// "meta/<folder>/<file>".
bool safeRelative(const std::string &relative)
{
	std::string rest;
	size_t depth = 0;
	if(startsWith(relative, "savedata/"))
	{
		rest = relative.substr(9);
		depth = 1;
	}
	else if(startsWith(relative, "meta/"))
	{
		rest = relative.substr(5);
		depth = 2;
	}
	else
		return false;
	if(rest.find('\\') != std::string::npos)
		return false;
	const std::vector<std::string> parts = split(rest, '/', true);
	if(parts.empty() || parts.size() > depth)
		return false;
	for(const std::string &part : parts)
		if(part.empty() || part == "." || part == "..")
			return false;
	return true;
}

// The PS4 keeps its own backup copy of a save as "sce_bu_<name>": it goes
// with the save, not as another one.
std::string saveNameOf(const std::string &name)
{
	return startsWith(name, "sce_bu_") ? name.substr(7) : name;
}

// Whether an entry of the game's savedata_meta folder is the save's.
bool metaBelongsTo(const std::string &entry, const std::string &dir)
{
	const std::string name = saveNameOf(entry);
	return name == dir || startsWith(name, dir + "_") || startsWith(name, dir + ".");
}

// What a small file from the console is: a param.sfo or a PNG.
bool startsWithBytes(const std::string &path, const char *magic, size_t length)
{
	std::ifstream in(fs::u8path(path), std::ios::binary);
	std::string head(length, '\0');
	return in.read(&head[0], static_cast<std::streamsize>(length)) && head.compare(0, length, magic, length) == 0;
}

// A PS5 game's save image starts with the byte 0x02 (a PS4 game's with
// 0x01).
bool isPs5Image(const std::string &path)
{
	return startsWithBytes(path, "\x02", 1);
}

// A PSID folder: sixteen hex digits.
bool isPsid(const std::string &name)
{
	return name.size() == 16 && std::all_of(name.begin(), name.end(),
		[](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; });
}

// The bytes of a hex number the other way round.
std::string reverseHex(const std::string &hex)
{
	std::string out;
	for(size_t i = hex.size(); i >= 2; i -= 2)
		out += hex.substr(i - 2, 2);
	return toLower(out);
}

// A save's name as a plain file name: nothing that leads elsewhere.
bool plainName(const std::string &name)
{
	return !name.empty() && name != "." && name != ".." && name.find('/') == std::string::npos
		&& name.find('\\') == std::string::npos;
}

std::string imageRelative(const std::string &dir) { return "savedata/sdimg_" + dir; }
std::string keyRelative(const std::string &dir) { return "savedata/" + dir + ".bin"; }

const SaveFile *findFile(const std::vector<SaveFile> &files, const std::string &relative)
{
	for(const SaveFile &file : files)
		if(file.relative == relative)
			return &file;
	return nullptr;
}

Json readJson(const std::string &path)
{
	std::vector<uint8_t> data;
	if(!readFile(path, &data))
		return Json();
	return Json::parse(std::string(data.begin(), data.end()));
}

bool writeJson(const std::string &path, const Json &json)
{
	std::ofstream out(fs::u8path(path), std::ios::binary | std::ios::trunc);
	out << json.dump();
	return static_cast<bool>(out);
}

bool copyFile(const std::string &from, const std::string &to)
{
	std::error_code failure;
	fs::copy_file(fs::u8path(from), fs::u8path(to), fs::copy_options::overwrite_existing, failure);
	return !failure;
}

// Whether two files are there and are the same, byte for byte.
bool sameBytes(const std::string &one, const std::string &other)
{
	std::ifstream a(fs::u8path(one), std::ios::binary), b(fs::u8path(other), std::ios::binary);
	if(!a || !b || fileSize(one) != fileSize(other))
		return false;
	std::vector<char> x(64 * 1024), y(x.size());
	while(a && b)
	{
		a.read(x.data(), static_cast<std::streamsize>(x.size()));
		b.read(y.data(), static_cast<std::streamsize>(y.size()));
		if(a.gcount() != b.gcount() || !std::equal(x.begin(), x.begin() + a.gcount(), y.begin()))
			return false;
	}
	return a.eof() && b.eof();
}

// Whether earlier backup `a` was made before `b`, by their folder names:
// "<YYYYMMDD-HHMMSS>", with "-2", "-3"… for more in the same second and
// "-pc" for one made on this PC. The parts are compared in turn, numbers
// as numbers ("-10" after "-9") and the "-pc" mark left out, so that the
// order is the order they were made in.
bool versionBefore(const std::string &a, const std::string &b)
{
	auto parts = [](const std::string &name) {
		std::vector<std::string> kept;
		for(const std::string &part : split(name, '-', true))
			if(part != "pc")
				kept.push_back(part);
		return kept;
	};
	auto number = [](const std::string &part) {
		return !part.empty() && part.size() < 19
			&& std::all_of(part.begin(), part.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; });
	};
	const std::vector<std::string> x = parts(a);
	const std::vector<std::string> y = parts(b);
	for(size_t i = 0; i < x.size() && i < y.size(); ++i)
	{
		if(x[i] == y[i])
			continue;
		if(number(x[i]) && number(y[i]))
			return std::stoll(x[i]) < std::stoll(y[i]);
		return x[i] < y[i];
	}
	if(x.size() != y.size())
		return x.size() < y.size();
	return a < b;
}

// Earlier backups in a save's info folder, oldest first.
std::vector<std::string> historyOf(const std::string &infoFolder)
{
	std::vector<std::string> versions;
	std::error_code error;
	for(const auto &entry : fs::directory_iterator(fs::u8path(infoFolder), error))
	{
		const std::string name = entry.path().filename().u8string();
		if(entry.is_directory() && !name.empty() && name.front() != '.')
			versions.push_back(entry.path().u8string());
	}
	std::sort(versions.begin(), versions.end(), [](const std::string &a, const std::string &b) {
		return versionBefore(fs::u8path(a).filename().u8string(), fs::u8path(b).filename().u8string());
	});
	return versions;
}

// Makes a folder on the console unless it is there: asking an FTP server
// to make one that exists is an error, and the client retries it.
void ensureRemoteDir(SaveRemote &remote, const std::string &dir)
{
	const size_t slash = dir.find_last_of('/');
	const std::string parent = slash == 0 ? "/" : dir.substr(0, slash);
	const std::string name = dir.substr(slash + 1);
	std::vector<FtpEntry> entries;
	std::string error;
	if(remote.list(parent, &entries, &error))
		for(const FtpEntry &entry : entries)
			if(entry.isDirectory && entry.name == name)
				return;
	remote.makeDirectory(dir);
}

// Takes away a folder if nothing is left in it.
void removeIfEmpty(const fs::path &folder)
{
	std::error_code ignored;
	if(fs::is_directory(folder, ignored) && fs::is_empty(folder, ignored))
		fs::remove(folder, ignored);
}

// For the tests: a rename the vault makes in its own folder can be made to
// fail, as one refused by the file system would.
std::function<bool(const std::string &from, const std::string &to)> &renameFault()
{
	static std::function<bool(const std::string &, const std::string &)> fault;
	return fault;
}

// Whether anything is at `path`: a file, a folder, or a link (even one that
// leads nowhere).
bool pathTaken(const std::string &path)
{
	std::error_code ignored;
	return fs::symlink_status(fs::u8path(path), ignored).type() != fs::file_type::not_found;
}

// Moves `from` to `to`, never over something already there: rename()
// replaces a file silently, and nothing kept may go that way.
bool moveNoReplace(const std::string &from, const std::string &to, std::string *why)
{
	if(pathTaken(to))
	{
		if(why)
			*why = "something is already at " + to;
		return false;
	}
	if(renameFault() && renameFault()(from, to))
	{
		if(why)
			*why = "could not move " + from + " to " + to + " (refused)";
		return false;
	}
	std::error_code failure;
	fs::rename(fs::u8path(from), fs::u8path(to), failure);
	if(failure)
	{
		if(why)
			*why = "could not move " + from + " to " + to + ": " + failure.message();
		return false;
	}
	return true;
}

// `base`, or `base-2`, `base-3`… : the first name nothing is at.
std::string freePath(const std::string &base)
{
	std::string path = base;
	for(int n = 2; pathTaken(path); ++n)
		path = base + "-" + std::to_string(n);
	return path;
}

// Whether a save's info.json says it was made on this PC (re-signed, or
// encrypted from a decrypted save) rather than backed up from a console.
bool madeOnPc(const Json &json)
{
	return json.isObject()
		&& (json["origin"].toString() == "pc" || json.contains("resigned_from") || json.contains("made_from"));
}

// Earlier backups made on this PC are named "<stamp>-pc" (or "<stamp>-pc-2"
// when that name was taken): each kind is kept apart from the other.
bool pcVersionName(const std::string &name)
{
	if(endsWith(name, "-pc"))
		return true;
	const size_t at = name.rfind("-pc-");
	if(at == std::string::npos || at + 4 >= name.size())
		return false;
	return std::all_of(name.begin() + static_cast<std::ptrdiff_t>(at + 4), name.end(),
		[](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; });
}

// Writes info.json through a temporary file beside it, renamed over it once
// whole: a write that fails leaves the info.json before as it was.
bool writeJsonReplacing(const std::string &path, const Json &json)
{
	const fs::path target = fs::u8path(path);
	const std::string temporary = (target.parent_path() / fs::u8path("." + target.filename().u8string() + ".new")).u8string();
	{
		std::ofstream out(fs::u8path(temporary), std::ios::binary | std::ios::trunc);
		out << json.dump();
		out.close();
		if(!out)
		{
			std::error_code ignored;
			if(fs::is_regular_file(fs::u8path(temporary), ignored))
				fs::remove(fs::u8path(temporary), ignored);
			return false;
		}
	}
	// Here replacing is the point: the new info.json takes the old one's place.
	std::error_code failure;
	if(!(renameFault() && renameFault()(temporary, path)))
		fs::rename(fs::u8path(temporary), target, failure);
	else
		failure = std::make_error_code(std::errc::permission_denied);
	if(failure)
	{
		std::error_code ignored;
		fs::remove(fs::u8path(temporary), ignored);
		return false;
	}
	return true;
}

// Notes in info.json which backup a console's user has, with the dates that the console gave its files: so it reads as that one
// and not as changed, on this console and on the others. A save copied into the vault by hand has no info.json until then.
void notePlaced(const std::string &path, const std::string &user, const std::string &version, const std::vector<SaveFile> &files, bool going)
{
	Json json = readJson(path);
	if(!json.isObject())
	{
		if(pathTaken(path)) // one that cannot be read now is not written over
			return;
		ensureDir(fs::u8path(path).parent_path().u8string());
		json = Json::makeObject();
	}
	std::vector<SaveCopy> copies = copiesFromJson(json["copies"]);
	std::vector<std::string> been = stringsFromJson(json["users"]);
	const std::string from = json["account"].toString();
	if(!json.contains("copies") && isAccountId(from))
		copies.push_back({ from, json["stamp"].toString(), filesFromJson(json["files"]) });
	addUser(been, isAccountId(from) ? from : std::string());
	recordCopy(copies, { user, version.empty() ? json["stamp"].toString() : version, files }, going);
	addUser(been, user);
	json.set("copies", copiesToJson(copies));
	json.set("users", stringsToJson(been));
	writeJsonReplacing(path, json);
}

// What keepIncoming moved, so that what follows it (writing info.json) can
// still put the vault back as it was when it fails.
struct KeptMoves
{
	std::string latestImage;
	std::string latestKey;
	std::string latestMeta;
	std::string incoming;
	std::string dir;
	// The folder the latest before went to ("" when nothing was moved
	// there), and which of its files went.
	std::string earlier;
	bool earlierImage = false;
	bool earlierKey = false;
	// The new files now in the latest's place.
	bool newImage = false;
	bool newKey = false;
	bool newMeta = false;
	// The latest's listing data, set aside while the new one is in place.
	std::string oldMeta;
};

// Puts back everything keepIncoming moved: the new files go back into
// `incoming`, the latest before back in its place, and the earlier-backup
// folder made for it goes. False when something could not be moved back;
// then nothing more is removed, so no file is lost.
bool undoKept(KeptMoves &moves)
{
	bool whole = true;
	std::string why;
	auto back = [&](bool &flag, const std::string &from, const std::string &to) {
		if(!flag)
			return;
		if(moveNoReplace(from, to, &why))
			flag = false;
		else
		{
			whole = false;
			logWarning("Saves: the vault could not be put back as it was: " + why);
		}
	};
	if(moves.newMeta)
	{
		back(moves.newMeta, moves.latestMeta, joinPath(moves.incoming, ".meta"));
		if(!moves.newMeta && !moves.oldMeta.empty())
		{
			bool oldThere = true;
			back(oldThere, moves.oldMeta, moves.latestMeta);
			if(!oldThere)
				moves.oldMeta.clear();
		}
	}
	back(moves.newKey, moves.latestKey, joinPath(moves.incoming, moves.dir + ".bin"));
	back(moves.newImage, moves.latestImage, joinPath(moves.incoming, moves.dir));
	if(!moves.newKey && !moves.newImage)
	{
		back(moves.earlierKey, joinPath(moves.earlier, moves.dir + ".bin"), moves.latestKey);
		back(moves.earlierImage, joinPath(moves.earlier, moves.dir), moves.latestImage);
	}
	// The folder made for the latest before: only once its files are back.
	if(!moves.earlier.empty() && !moves.earlierImage && !moves.earlierKey)
	{
		std::error_code ignored;
		fs::remove_all(fs::u8path(moves.earlier), ignored);
		moves.earlier.clear();
	}
	return whole;
}

// The new files stay: what was set aside for a way back goes.
void finishKept(const KeptMoves &moves)
{
	std::error_code ignored;
	if(!moves.oldMeta.empty())
		fs::remove_all(fs::u8path(moves.oldMeta), ignored);
	fs::remove_all(fs::u8path(moves.incoming), ignored);
}

// The files in `incoming` ("<dir>" and "<dir>.bin", and its listing data in
// ".meta" when `haveMeta`) become the latest backup of a save: the image in
// `images`, the rest in its `info` folder. The latest before, whatever of
// it is there (its image, its key, or both), goes with the earlier backups,
// in a new folder named after its stamp in `before` ("-pc" added when it was
// made on this PC). Nothing is ever overwritten: every move is checked, and
// when one fails everything moved is put back and false returned, with why.
// Without `withKey` (a PS5 game's save, its key inside the image) there is
// no "<dir>.bin": the image alone.
//
// On success `moves` says what was moved: the caller writes info.json, then
// calls finishKept(), or undoKept() when that fails.
bool keepIncoming(const std::string &images, const std::string &info, const std::string &dir,
	const std::string &incoming, bool haveMeta, const Json &before, bool withKey, KeptMoves *moves, std::string *error)
{
	KeptMoves &m = *moves;
	m = KeptMoves();
	m.latestImage = joinPath(images, dir);
	m.latestKey = m.latestImage + ".bin";
	m.latestMeta = joinPath(info, ".meta");
	m.incoming = incoming;
	m.dir = dir;
	std::string why;
	auto fail = [&](const std::string &what) {
		undoKept(m);
		if(error)
			*error = what + (why.empty() ? std::string() : ": " + why);
		return false;
	};

	const bool imageThere = pathTaken(m.latestImage);
	const bool keyThere = withKey && pathTaken(m.latestKey);
	if(imageThere || keyThere)
	{
		std::string stamp = before.isObject() ? before["stamp"].toString() : std::string();
		if(stamp.empty() || !plainName(stamp) || stamp.front() == '.')
			stamp = localStamp("%Y%m%d-%H%M%S") + "-before";
		if(madeOnPc(before))
			stamp += "-pc";
		// A folder of its own, made now: nothing of an earlier backup is in it.
		std::error_code made;
		std::string earlier;
		for(int n = 1; n < 1000; ++n)
		{
			const std::string candidate = joinPath(info, n == 1 ? stamp : stamp + "-" + std::to_string(n));
			if(pathTaken(candidate))
				continue;
			if(fs::create_directory(fs::u8path(candidate), made) && !made)
				earlier = candidate;
			break;
		}
		if(earlier.empty())
		{
			why = made ? made.message() : std::string("no free name");
			return fail("Could not make a folder for the backup before");
		}
		m.earlier = earlier;
		// The image first, then its key: if the key cannot go, the image comes
		// back, and the latest is as it was.
		if(imageThere)
		{
			if(!moveNoReplace(m.latestImage, joinPath(earlier, dir), &why))
				return fail("Could not move the backup before aside");
			m.earlierImage = true;
		}
		if(keyThere)
		{
			if(!moveNoReplace(m.latestKey, joinPath(earlier, dir + ".bin"), &why))
				return fail("Could not move the backup before aside");
			m.earlierKey = true;
		}
		// A copy of its listing data goes with it, when this backup brings its
		// own (else the one kept stays the latest's: the same save's).
		if(haveMeta && directoryExists(m.latestMeta))
		{
			std::error_code copied;
			fs::copy(fs::u8path(m.latestMeta), fs::u8path(joinPath(earlier, ".meta")), fs::copy_options::recursive,
				copied);
			if(copied)
			{
				why = copied.message();
				return fail("Could not copy the listing data of the backup before");
			}
		}
	}

	std::error_code made;
	fs::create_directories(fs::u8path(images), made);
	if(made)
	{
		why = made.message();
		return fail("Could not make the vault folder " + images);
	}
	if(!moveNoReplace(joinPath(incoming, dir), m.latestImage, &why))
		return fail("Could not put the new backup in place");
	m.newImage = true;
	if(withKey)
	{
		if(!moveNoReplace(joinPath(incoming, dir + ".bin"), m.latestKey, &why))
			return fail("Could not put the new backup in place");
		m.newKey = true;
	}
	if(haveMeta)
	{
		if(pathTaken(m.latestMeta))
		{
			const std::string aside = freePath(joinPath(info, ".meta-before"));
			if(!moveNoReplace(m.latestMeta, aside, &why))
				return fail("Could not move the listing data before aside");
			m.oldMeta = aside;
		}
		if(!moveNoReplace(joinPath(incoming, ".meta"), m.latestMeta, &why))
		{
			// Its own listing data back in its place.
			if(!m.oldMeta.empty())
			{
				std::string ignoredWhy;
				if(moveNoReplace(m.oldMeta, m.latestMeta, &ignoredWhy))
					m.oldMeta.clear();
			}
			return fail("Could not put the new listing data in place");
		}
		m.newMeta = true;
	}
	return true;
}

// How many backups are kept, and which of the copies on consoles are of one of them.
void noteHistory(SaveInfo &save, const std::string &infoFolder)
{
	const std::vector<std::string> earlier = historyOf(infoFolder);
	std::set<std::string> kept { save.stamp };
	for(const std::string &version : earlier)
		kept.insert(fs::u8path(version).filename().u8string());
	save.versions = 1 + static_cast<int>(earlier.size());
	for(SaveCopy &copy : save.copies)
		copy.kept = kept.count(copy.stamp) > 0 || kept.count(copy.stamp + "-pc") > 0;
}

// A name for a new backup: now, unless the one before or a copy known on a
// console has it already (a copy of an earlier backup must not read as of
// this one).
std::string freshStamp(const Json &before, const std::vector<SaveCopy> &copies)
{
	const std::string now = localStamp("%Y%m%d-%H%M%S");
	std::string stamp = now;
	auto taken = [&](const std::string &candidate) {
		if(before.isObject() && before["stamp"].toString() == candidate)
			return true;
		return std::any_of(copies.begin(), copies.end(),
			[&candidate](const SaveCopy &copy) { return copy.stamp == candidate; });
	};
	for(int n = 2; taken(stamp); ++n)
		stamp = now + "-" + std::to_string(n);
	return stamp;
}

// A file going to the console: from `local`, to `remote`, `size` bytes.
struct Placement
{
	std::string local;
	std::string remote;
	int64_t size = 0;
};

std::string folderOf(const std::string &remote)
{
	const size_t slash = remote.rfind('/');
	return slash == 0 ? std::string("/") : remote.substr(0, slash);
}

std::string nameOf(const std::string &remote)
{
	return remote.substr(remote.rfind('/') + 1);
}

// The temporary names in the same folder: the new file while it uploads,
// and the console's own file while the new one takes its place. Starting
// with a dot, they are never taken for a save ("sdimg_…"). They say which
// installation they are of: one app never touches another's.
std::string ownPrefix()
{
	return ".orbislink-" + installationId() + "-";
}

std::string partPath(const std::string &remote)
{
	return folderOf(remote) + "/" + ownPrefix() + "part-" + nameOf(remote);
}

// The number, from 2 on, is before the save's own name: after it, it could be
// the name of another save.
std::string asidePath(const std::string &remote, int number)
{
	return folderOf(remote) + "/.orbislink-" + installationId() + "-old"
		+ (number > 1 ? std::to_string(number) : std::string()) + "-" + nameOf(remote);
}

// What a name like those says: whose it is ("" for the versions before this one,
// which said none: ".orbislink-old-<name>"), and the save's file it is of. No name for any other.
struct Aside
{
	std::string whose;
	int number = 1;
	std::string name;
};

Aside asideFrom(const std::string &entry)
{
	const std::string prefix = ".orbislink-";
	Aside one;
	if(!startsWith(entry, prefix))
		return one;
	std::string rest = entry.substr(prefix.size());
	if(const size_t id = rest.find_first_not_of("0123456789abcdef"); id == installationId().size() && rest[id] == '-')
	{
		one.whose = rest.substr(0, id);
		rest.erase(0, id + 1);
	}
	if(!startsWith(rest, "old"))
		return one;
	const size_t dash = rest.find_first_not_of("0123456789", 3);
	if(dash != std::string::npos && dash > 9) // no number of ours
		return one;
	const std::string name = dash != std::string::npos && rest[dash] == '-' ? rest.substr(dash + 1) : std::string();
	if(startsWith(name, "sdimg_") || endsWith(name, ".bin"))
		one.name = name;
	one.number = std::max(std::atoi(rest.c_str() + 3), 1);
	return one;
}

// The newest of the copies `whose` left aside of the save's file `name`, or the one of that number; null for none.
const FtpEntry *asideThere(const std::vector<FtpEntry> &there, const std::string &whose, const std::string &name, int number = 0)
{
	const FtpEntry *newest = nullptr;
	int last = 0;
	for(const FtpEntry &entry : there)
		if(const Aside one = asideFrom(entry.name); !entry.isDirectory && one.name == name && one.whose == whose
			&& (number ? one.number == number : one.number > last))
		{
			newest = &entry;
			last = one.number;
		}
	return newest;
}

const FtpEntry *listedFile(const std::vector<FtpEntry> &entries, const std::string &name)
{
	for(const FtpEntry &entry : entries)
		if(!entry.isDirectory && entry.name == name)
			return &entry;
	return nullptr;
}

const char *const kChangedMeanwhile = QT_TRANSLATE_NOOP("Messages", "The save changed on the console meanwhile, by a game or by another "
	"device, and was left as it is now: look at the saves again, and try again");

// shortcut: a listing's dates are to the minute, and one written twice in the same one looks the same.
bool sameAsListed(const FtpEntry &a, const FtpEntry &b)
{
	return a.size == b.size && a.modified == b.modified;
}

// Whether a save's file has no file of its name: a listing may leave one out, and a rename may go over it.
bool isGone(SaveRemote &remote, const std::string &folder, const std::string &name, const std::vector<FtpEntry> &there)
{
	return !listedFile(there, name) && !remote.isThere(folder + "/" + name);
}

// Whether the console says that a file is not there, and not only that it did not give it.
bool saidMissing(SaveRemote &remote, const std::string &path)
{
	std::vector<FtpEntry> there;
	std::string ignored;
	return remote.list(folderOf(path), &there, &ignored) && isGone(remote, folderOf(path), nameOf(path), there);
}

// A save is its image and its key, and one opens only with the other.
std::string twinOf(const std::string &name)
{
	return startsWith(name, "sdimg_") ? name.substr(6) + ".bin" : "sdimg_" + name.substr(0, name.size() - 4);
}

constexpr int kDay = 24 * 60, kYear = 366 * kDay; // in minutes

// A date of a listing: whether it has a year ("Dec 25 2013") or an hour ("Dec 25 08:15"), and its minutes, -1 for one that cannot be read.
std::pair<bool, int> readDate(const std::string &date)
{
	static const std::map<std::string, int> months { { "Jan", 0 }, { "Feb", 31 }, { "Mar", 60 }, { "Apr", 91 }, { "May", 121 },
		{ "Jun", 152 }, { "Jul", 182 }, { "Aug", 213 }, { "Sep", 244 }, { "Oct", 274 }, { "Nov", 305 }, { "Dec", 335 } };
	char month[4] = {};
	int dayOf = 0, hour = 0, minute = 0;
	const int parts = std::sscanf(date.c_str(), "%3s %d %d:%d", month, &dayOf, &hour, &minute);
	const auto at = months.find(month);
	if(at == months.end() || parts < 3)
		return { false, -1 };
	const int start = (at->second + dayOf) * kDay;
	return parts == 3 ? std::pair(true, hour % 1000 * kYear + start) : std::pair(false, start + hour * 60 + minute);
}

// Whether two dates of one listing are at most ten minutes apart. One with a year is months away from one with none, and near
// another of the same day or the next; one that cannot be read may be near.
// shortcut: a server that writes the year of all of last year's files hides another device's mark at midnight on New Year's Eve.
bool nearInTime(const std::string &a, const std::string &b)
{
	const auto [yearA, one] = readDate(a);
	const auto [yearB, other] = readDate(b);
	const int apart = std::abs(one - other);
	return one < 0 || other < 0 || (yearA == yearB && (yearA ? apart <= kDay : std::min(apart, kYear - apart) <= 10));
}

// How long before `today` (the date of a mark just put there, so by the console's own clock) a date of the same listing is, in
// minutes; -1 for not known. One with no year is of the last months on some servers and of this year on others: of the last
// twelve months on both, and later than one with a year, but where today has one too (a console's clock ahead of this PC's).
// shortcut: a console's clock set back after the copy was written makes that one look almost a year old; and of two of one day,
// where only one has its hour, that one counts as the later. The person who is asked sees the date of what goes back.
int ageOf(const std::string &date, const std::string &today)
{
	const auto [dated, at] = readDate(date);
	const auto [todayDated, start] = readDate(today);
	const int now = todayDated ? start + kDay : start; // the end of it
	if(at < 0 || start < 0)
		return -1;
	return !dated ? (now - at + kYear) % kYear : todayDated ? std::max(now - at, 0) : 1000 * kYear - at;
}

// The copy `whose` left aside that a save's file can go back from. Not an image's without its key's (`alone`: it has none, a PS5
// game's): a key goes aside before its image, and its copy is deleted first, so that image is of a key that is no more.
const FtpEntry *asideToPutBack(const std::vector<FtpEntry> &there, const std::string &whose, const std::string &name, bool alone)
{
	const FtpEntry *const left = asideThere(there, whose, name);
	if(left && !alone && !whose.empty() && startsWith(name, "sdimg_")
		&& !asideThere(there, whose, twinOf(name), asideFrom(left->name).number))
		return nullptr;
	return left;
}

// One from each device that left one, the last to be in its place first: each was written there after the one before had gone.
// Where the dates do not say, this installation's.
std::vector<const FtpEntry *> asidesToPutBack(const std::vector<FtpEntry> &there, const std::string &name, bool alone,
	const std::string &today)
{
	std::vector<const FtpEntry *> left;
	for(const FtpEntry &entry : there)
		if(const Aside one = asideFrom(entry.name); one.name == name && asideToPutBack(there, one.whose, name, alone) == &entry)
			left.insert(one.whose == installationId() ? left.begin() : left.end(), &entry);
	for(size_t i = 1; i < left.size(); ++i)
		if(const int age = ageOf(left[i]->modified, today); age >= 0 && age < ageOf(left.front()->modified, today))
			std::swap(left[i], left.front());
	return left;
}

// Whatever the answer was, done when it is seen to be: one may be lost, and a server may say that it renamed, and not have.
// Both are names in `folder`.
bool moveIn(SaveRemote &remote, const std::string &folder, const std::string &from, const std::string &to, std::string *why)
{
	std::vector<FtpEntry> after;
	std::string ignored;
	const bool said = remote.rename(folder + "/" + from, folder + "/" + to, why);
	return remote.list(folder, &after, said ? why : &ignored) && listedFile(after, to) && isGone(remote, folder, from, after);
}

// A save's file back from the copy left aside, with the other of its pair when the same change left that one aside too (they
// have one number). What is in their places is the new one then, and takes the temporary name it was sent with first; then the
// old image goes back, and its key last. Stopped at any of these, what is on the console can still be put back the same way:
// so nothing is undone.
// All is as it was then, dates too, and a device that was copying the save may have the image of one and the key of another:
// `leaveNote` comes first, for it to see (SaveVault::backup). The note stays: a small file for each device, in the few folders
// where something went back; deleted, the next of the game's saves to be put back would hide it.
// shortcut: where the console refuses that file alone, or leaves it out of a listing, such a copy is not told from a whole one.
bool putAsideBack(SaveRemote &remote, const std::string &folder, const std::string &aside, const std::vector<FtpEntry> &there,
	const std::function<void()> &leaveNote, std::string *error)
{
	const Aside one = asideFrom(aside);
	const std::string other = twinOf(one.name), too = aside.substr(0, aside.size() - one.name.size()) + other;
	std::vector<std::pair<std::string, std::string>> back { { aside, one.name } };
	bool sure = true;
	if(listedFile(there, too))
		back.insert(startsWith(other, "sdimg_") ? back.begin() : back.end(), { too, other });
	else
		sure = !remote.isThere(folder + "/" + too); // the listing left it out: this one alone would be beside another one's
	std::string why;
	const auto done = [&]() {
		for(const auto &[from, name] : back)
		{
			const std::string part = nameOf(partPath(folder + "/" + name));
			if(isGone(remote, folder, name, there))
				continue;
			if(listedFile(there, part)) // what an earlier try had sent
				remote.removeFile(folder + "/" + part, &why);
			if(!moveIn(remote, folder, name, part, &why))
				return false;
		}
		return std::all_of(back.begin(), back.end(), [&](const auto &one) { return moveIn(remote, folder, one.first, one.second, &why); });
	};
	if(sure)
		leaveNote();
	if(sure && done())
	{
		logInfo("Saves: " + folder + "/" + one.name + " put back from " + aside + (back.size() > 1 ? ", with " + other : ""));
		return true;
	}
	if(error)
		*error = std::string(QT_TRANSLATE_NOOP("Messages", "The console's own file, which an earlier try "
			"had moved aside, could not be put back")) + ": " + folder + "/" + aside + (why.empty() ? "" : " (" + why + ")");
	return false;
}

// Whether a folder is of a PS5's own games' saves: an image each, with no key.
bool isProspero(const std::string &folder)
{
	return folder.find("/savedata_prospero/") != std::string::npos;
}

// What another device has there while it changes saves; the versions before this one put no mark, only the parts.
bool isAnothersMark(const FtpEntry &entry)
{
	return !entry.isDirectory && startsWith(entry.name, ".orbislink-") && !startsWith(entry.name, ownPrefix())
		&& (endsWith(entry.name, "-busy") || entry.name.find("-part-") != std::string::npos);
}

// Whether that file has been there, as it is, for ten minutes of this PC's clock: whoever wrote it stopped, whatever its date
// says. A mark's size says which one it is (takeTurn).
// shortcut: kept while the app runs, and one for two consoles with the same user, game and other device; as a date can be read
// on every server known, this alone decides only where it cannot.
bool longThere(const std::string &path, const FtpEntry &entry, std::chrono::steady_clock::time_point now)
{
	static std::mutex one;
	static std::map<std::string, std::pair<std::string, std::chrono::steady_clock::time_point>> seen;
	const std::lock_guard<std::mutex> lock(one);
	auto &[looked, since] = seen[path];
	if(const std::string looks = entry.modified + " " + std::to_string(entry.size); looked != looks)
	{
		looked = looks;
		since = now;
	}
	return now - since > std::chrono::minutes(10);
}

// Puts a save's files on the console, its image and then its key, without ever leaving one there in part, nor an image beside
// another one's key unless what is aside shows it. Each goes up under a temporary name in its own folder. Only once all are
// there whole (their sizes as listed) do the console's own go aside, the key first, and the new ones take their places, the
// image first when the console had one. The old ones are deleted only then, the key first too. So a key aside by itself is
// always of the image that is there (asideToPutBack). A failed or cut upload leaves the console's files as they were.
// `keepOwn` comes before all that: the console's own save, when it has one whole, is in the vault or nothing goes up.
// `stillAlone` is asked between the uploads, which may take longer than another device waits, and the first change.
// `goingIn` is told of the new files, with the console's sizes and dates, right before that change: whatever stops it from
// there on, the vault knows them again. Not where a listing has no dates: the ones there now could read as them.
bool placeOnConsole(SaveRemote &remote, const std::vector<Placement> &files, const std::string &what,
	const std::function<bool(std::string *)> &keepOwn,
	const std::function<bool(std::string *)> &stillAlone, const std::function<void()> &leaveNote,
	const std::function<void(const std::vector<SaveFile> &)> &goingIn, const SaveVault::Progress &progress, std::string *error)
{
	auto fail = [error](const std::string &why) {
		if(error)
			*error = why;
		return false;
	};
	auto dropParts = [&]() {
		for(const Placement &file : files)
		{
			std::string ignored;
			remote.removeFile(partPath(file.remote), &ignored);
		}
	};
	const auto lookAgain = [&](const std::string &where) {
		return fail(std::string(QT_TRANSLATE_NOOP("Messages", "The save was not put back, and the "
			"console's own file may still be aside. Look at the saves again, and the app asks to put it back in its place"))
			+ ": " + where);
	};
	const std::string folder = folderOf(files.front().remote); // of all of them
	std::vector<FtpEntry> there;
	std::string why;
	if(!remote.list(folder, &there, &why))
		return fail(why);
	const FtpEntry *const mark = listedFile(there, ownPrefix() + "busy"); // put there now
	const std::string today = mark ? mark->modified : std::string();
	std::vector<bool> own; // whether the console has its own
	for(const Placement &file : files)
		own.push_back(!isGone(remote, folder, nameOf(file.remote), there));
	// Half a save is what a try that was stopped left: the console's own is made whole first. One that is all gone may have been
	// deleted by a person: the new one just goes in, and what is aside stays there. The other half may be aside for another
	// device: left there, it would be put back later beside what is not its own. Where two devices left one, only a person says which.
	for(size_t i = 0; i < files.size() && std::count(own.begin(), own.end(), true); ++i)
	{
		const std::vector<const FtpEntry *> left = own[i] ? decltype(left)() : asidesToPutBack(there, nameOf(files[i].remote), false, today);
		if(left.size() > 1)
			return lookAgain(folder + "/" + left.front()->name);
		if(left.empty() || asideFrom(left.front()->name).whose.empty()) // a version before this one's may be of any time
			continue;
		if(!putAsideBack(remote, folder, left.front()->name, there, leaveNote, error))
			return false;
		if(!remote.list(folder, &there, &why))
			return fail(why);
		own[i] = true;
	}
	// Half of one, with its other half gone, opens with nothing: what putting back is for. What the save is by the time the new
	// one takes its place is compared below with `there`, listed before this copy.
	if(std::count(own.begin(), own.end(), false) == 0 && !keepOwn(error))
		return false;
	int number = 1; // one for all of them, free for each
	for(const Placement &file : files)
	{
		if(listedFile(there, nameOf(partPath(file.remote))))
			remote.removeFile(partPath(file.remote), &why);
		if(const FtpEntry *const last = asideThere(there, installationId(), nameOf(file.remote)))
			number = std::max(number, asideFrom(last->name).number + 1);
	}

	for(size_t i = 0; i < files.size(); ++i)
	{
		if(progress)
			progress(files[i].remote, static_cast<double>(i) / static_cast<double>(files.size()));
		why.clear();
		if(!remote.upload(files[i].local, partPath(files[i].remote), &why))
		{
			logWarning("Saves: putting back " + what + " failed at " + files[i].remote + ": " + why);
			dropParts(); // this one too: a cut upload may have left part of it
			return fail(why.empty()
					? std::string(QT_TRANSLATE_NOOP("Messages", "The console did not take the file")) + ": "
						+ nameOf(files[i].remote)
					: why);
		}
	}

	// All there, and whole, before any of the console's own files is touched.
	std::vector<FtpEntry> now;
	if(!stillAlone(&why) || !remote.list(folder, &now, &why))
	{
		dropParts();
		return fail(why);
	}
	for(const Placement &file : files)
	{
		const FtpEntry *entry = listedFile(now, nameOf(partPath(file.remote)));
		if(!entry || entry->size != file.size)
		{
			const std::string got = entry ? std::to_string(entry->size) + " of " + std::to_string(file.size) + " bytes"
										  : std::string("missing");
			logWarning("Saves: putting back " + what + ": " + nameOf(file.remote) + " " + got);
			dropParts();
			return fail(std::string(QT_TRANSLATE_NOOP("Messages",
				"The console did not take the file whole; its own file was left as it was")) + ": " + nameOf(file.remote)
				+ " (" + got + ")");
		}
	}

	// And what was there still is: during uploads that stopped for long another device may have come and gone, or a game saved.
	for(size_t i = 0; i < files.size(); ++i)
	{
		const FtpEntry *const was = listedFile(there, nameOf(files[i].remote)), *const is = listedFile(now, nameOf(files[i].remote));
		if(was && is ? sameAsListed(*was, *is) : own[i] == !isGone(remote, folder, nameOf(files[i].remote), now))
			continue;
		dropParts();
		return fail(kChangedMeanwhile);
	}
	std::vector<SaveFile> fresh; // a file renamed keeps its date
	for(const Placement &file : files)
		fresh.push_back({ "savedata/" + nameOf(file.remote), file.size, listedFile(now, nameOf(partPath(file.remote)))->modified });
	if(!fresh.front().modified.empty())
		goingIn(fresh);

	const auto place = [&](const Placement &file) {
		return moveIn(remote, folder, nameOf(partPath(file.remote)), nameOf(file.remote), &why);
	};
	// One file has no other to go with: right over the old one, where the server does that.
	why.clear();
	if(files.size() == 1 && place(files[0]))
		return true;
	bool going = true;
	for(size_t i = files.size(); going && i-- > 0;)
		going = !own[i] || moveIn(remote, folder, nameOf(files[i].remote), nameOf(asidePath(files[i].remote, number)), &why);
	for(size_t i = 0; going && i < files.size(); ++i)
		going = place(files[own[0] ? i : files.size() - 1 - i]);
	if(!going)
	{
		logWarning("Saves: putting back " + what + ": the new files did not take the old ones' place: " + why);
		const auto aside = std::find(own.begin(), own.end(), true);
		const std::string copy = aside == own.end() ? std::string() : asidePath(files[aside - own.begin()].remote, number);
		std::string ignored;
		const std::string sendAgain = std::string(QT_TRANSLATE_NOOP("Messages", "The console did not let the new file take the old "
			"one's place, and part of the save was already put back: send it again")) + (why.empty() ? std::string() : " (" + why + ")");
		// What the console has now says how far it went: an answer may have been lost.
		if(!remote.list(folder, &now, &ignored))
			return copy.empty() ? fail(sendAgain) : lookAgain(copy);
		const auto placed = [&](const Placement &file) {
			return isGone(remote, folder, nameOf(partPath(file.remote)), now) && !isGone(remote, folder, nameOf(file.remote), now);
		};
		going = std::all_of(files.begin(), files.end(), placed);
		bool asBefore = going;
		std::string unsure; // a copy that is not listed, and that may be there: nothing leaves its place for it
		for(size_t i = 0; i < files.size() && !asBefore; ++i)
			if(const std::string left = nameOf(asidePath(files[i].remote, number)); own[i] && listedFile(now, left))
			{
				if(!putAsideBack(remote, folder, left, now, leaveNote, error))
					return false;
				asBefore = true; // the other one too
			}
			else if(own[i] && !isGone(remote, folder, left, now))
				unsure = folder + "/" + left;
			else if(!own[i] && placed(files[i])
				&& !moveIn(remote, folder, nameOf(files[i].remote), nameOf(partPath(files[i].remote)), &ignored))
				return fail(sendAgain);
		if(!asBefore && !unsure.empty())
		{
			dropParts();
			return lookAgain(unsure);
		}
	}
	if(!going)
	{
		dropParts();
		return fail(std::string(QT_TRANSLATE_NOOP("Messages", "The console did not let the new file take the old one's place")) + ": "
			+ nameOf(files.front().remote) + (why.empty() ? std::string() : " (" + why + ")"));
	}
	for(size_t i = files.size(); i-- > 0;)
		if(const std::string aside = asidePath(files[i].remote, number); own[i] && !remote.removeFile(aside, &why))
		{
			logWarning("Saves: " + aside + " could not be deleted: " + why);
			break;
		}
	return true;
}

} // namespace

int64_t SaveInfo::consoleBytes() const
{
	int64_t total = 0;
	for(const SaveFile &file : consoleFiles)
		total += file.size;
	return total;
}

int64_t SaveInfo::vaultBytes() const
{
	int64_t total = 0;
	for(const SaveFile &file : vaultFiles)
		total += file.size;
	return total;
}

int64_t SaveInfo::usbBytes() const
{
	int64_t total = 0;
	for(const SaveFile &file : usbFiles)
		total += file.size;
	return total;
}

namespace {

// Whether the console's files are these: the encrypted image and its key
// decide, they are what is kept.
bool sameFiles(const std::vector<SaveFile> &console, const std::vector<SaveFile> &kept, const std::string &dir)
{
	for(const std::string &relative : { imageRelative(dir), keyRelative(dir) })
	{
		const SaveFile *a = findFile(console, relative);
		const SaveFile *b = findFile(kept, relative);
		if(!a && !b)
			continue;
		if(!a || !b || a->size != b->size || !sameModified(b->modified, a->modified))
			return false;
	}
	return true;
}

// Whether an earlier backup is the console's own save, kept when the latest went over it: dated after the latest. "-before"
// is of one from before that time, with no date of its own.
bool keptAfter(const std::string &latest, const std::string &name)
{
	return versionBefore(latest, name) && name.find("-before") == std::string::npos;
}

} // namespace

const SaveCopy *SaveInfo::consoleCopy() const
{
	// shortcut: a listing's dates are to the minute, and of two sent in the same one the last noted is said.
	const auto copy = std::find_if(copies.rbegin(), copies.rend(), [this](const SaveCopy &one) {
		return onConsole && one.user == account && sameFiles(consoleFiles, one.files, dir);
	});
	return copy == copies.rend() ? nullptr : &*copy;
}

SaveSync SaveInfo::sync() const
{
	if(onConsole && !inVault)
		return SaveSync::ConsoleOnly;
	if(!onConsole && !inVault && onUsb)
		return SaveSync::UsbOnly;
	if(!onConsole)
		return SaveSync::VaultOnly;
	// Backed up from there, or put there from the vault: of the latest
	// backup, or of an earlier one (put back, or another console's since).
	// One the console had, kept when the latest went over it, is not older.
	if(const SaveCopy *copy = consoleCopy())
		return copy->stamp == stamp || (copy->kept && keptAfter(stamp, copy->stamp)) ? SaveSync::Same
			: copy->kept ? SaveSync::Older : SaveSync::Changed;
	// None known for this user: as the latest backup or not, when it can be
	// that copy (one never there is another console's own save of that name).
	const bool known = std::any_of(copies.begin(), copies.end(), [this](const SaveCopy &copy) { return copy.user == account; });
	const bool beenHere = users.empty() || std::find(users.begin(), users.end(), account) != users.end();
	return !known && beenHere && sameFiles(consoleFiles, vaultFiles, dir) ? SaveSync::Same : SaveSync::Changed;
}

SaveVault::SaveVault(std::string root) : root_(std::move(root)) {}

void SaveVault::setLinks(std::map<std::string, std::string> psidOfUser)
{
	links_.clear();
	for(auto &pair : psidOfUser)
		if(isAccountId(pair.first) && isPsid(pair.second))
			links_[pair.first] = toLower(pair.second);
}

void SaveVault::setUsbDrives(std::vector<std::string> roots)
{
	usbDrives_ = std::move(roots);
}

std::string SaveVault::consoleSaveDir(const std::string &account, const std::string &titleId)
{
	return "/user/home/" + account + "/savedata/" + titleId;
}

std::string SaveVault::consoleMetaRoot(const std::string &account, const std::string &titleId)
{
	return "/user/home/" + account + "/savedata_meta/user/" + titleId;
}

bool SaveVault::validTitleId(const std::string &titleId)
{
	if(titleId.size() != 9)
		return false;
	for(size_t i = 0; i < 9; ++i)
	{
		const char c = titleId[i];
		if(i < 4 ? !(c >= 'A' && c <= 'Z') : !(c >= '0' && c <= '9'))
			return false;
	}
	return true;
}

std::string SaveVault::psidOfAccountId(const std::string &storedHex)
{
	return isPsid(storedHex) ? reverseHex(storedHex) : std::string();
}

std::string SaveVault::psidFor(const SaveInfo &save) const
{
	// The save's own ACCOUNT_ID says whose it is; else the user's link.
	const std::string own = psidOfAccountId(save.accountId);
	if(!own.empty())
		return own;
	const auto link = links_.find(save.account);
	if(link != links_.end())
		return link->second;
	return save.psid;
}

std::string SaveVault::userOf(const std::string &psid) const
{
	for(const auto &pair : links_)
		if(pair.second == psid)
			return pair.first;
	return std::string();
}

std::string SaveVault::consoleProsperoDir(const std::string &account, const std::string &titleId)
{
	return "/user/home/" + account + "/savedata_prospero/" + titleId;
}

std::string SaveVault::imageDir(const std::string &psid, const std::string &titleId, SavePlatform platform) const
{
	const char *top = platform == SavePlatform::Ps5 ? "PS5" : "PS4";
	return joinPath(joinPath(joinPath(joinPath(root_, top), "SAVEDATA"), psid), titleId);
}

std::string SaveVault::infoDir(const std::string &psid, const std::string &titleId, const std::string &dir,
	SavePlatform platform) const
{
	// A PS5 game's under .vault/PS5: "PS5" is no PSID, so the two never meet.
	std::string base = joinPath(root_, ".vault");
	if(platform == SavePlatform::Ps5)
		base = joinPath(base, "PS5");
	return joinPath(joinPath(joinPath(base, psid), titleId), dir);
}

void SaveVault::prune(const std::string &infoFolder, bool latestMadeOnPc, const std::string &justMade) const
{
	// Backups from a console and versions made on this PC (re-signed, or
	// encrypted from a decrypted save) are kept apart: up to kVersionsKept of
	// each, the latest (the one in PS4/SAVEDATA) counted with its own kind.
	// Making versions on the PC never pushes a console's backup out, and
	// the oldest of the same kind is the one that goes.
	std::vector<std::string> console;
	std::vector<std::string> pc;
	for(const std::string &version : historyOf(infoFolder))
		(pcVersionName(fs::u8path(version).filename().u8string()) ? pc : console).push_back(version);
	// By name: on Windows a path read from the disk and one put together here differ in their slashes.
	const std::string newest = fs::u8path(justMade).filename().u8string();
	auto keep = [&newest](std::vector<std::string> &versions, size_t kept) {
		while(versions.size() > kept)
		{
			std::error_code ignored;
			const auto oldest = versions.begin() + (fs::u8path(versions.front()).filename().u8string() == newest ? 1 : 0);
			fs::remove_all(fs::u8path(*oldest), ignored);
			versions.erase(oldest);
		}
	};
	const size_t all = static_cast<size_t>(kVersionsKept);
	keep(console, latestMadeOnPc ? all : all - 1);
	keep(pc, latestMadeOnPc ? all - 1 : all);
}

namespace {

// What a save's info.json says of it (names, dates, copies, users); the
// files it lists as they were at the latest backup.
std::vector<SaveFile> readInfo(const Json &json, SaveInfo &save)
{
	std::vector<SaveFile> listed;
	if(!json.isObject())
		return listed;
	save.account = json["account"].toString();
	save.gameTitle = json["game_title"].toString();
	save.saveTitle = json["save_title"].toString();
	save.detail = json["detail"].toString();
	save.accountId = json["account_id"].toString();
	save.backedUpAt = json["backed_up_at"].toString();
	save.stamp = json["stamp"].toString();
	save.encryptedBy = json["encrypted_by"].toString();
	listed = filesFromJson(json["files"]);
	save.copies = copiesFromJson(json["copies"]);
	save.users = stringsFromJson(json["users"]);
	// Kept before copies were: the one it was backed up from.
	if(!json.contains("copies") && isAccountId(save.account))
		save.copies.push_back({ save.account, save.stamp, listed });
	addUser(save.users, isAccountId(save.account) ? save.account : std::string());
	return listed;
}

} // namespace

void SaveVault::readVaultPs5(std::map<std::string, SaveInfo> &out)
{
	const fs::path saves = fs::u8path(joinPath(joinPath(root_, "PS5"), "SAVEDATA"));
	std::error_code error;
	for(const auto &owner : fs::directory_iterator(saves, error))
	{
		const std::string psid = toLower(owner.path().filename().u8string());
		if(!owner.is_directory() || !isPsid(psid))
			continue;
		for(const auto &title : fs::directory_iterator(owner.path(), error))
		{
			const std::string titleId = title.path().filename().u8string();
			if(!title.is_directory() || !validTitleId(titleId))
				continue;
			// Each file is a save's image (its key is inside it).
			for(const auto &file : fs::directory_iterator(title.path(), error))
			{
				const std::string name = file.path().filename().u8string();
				if(!file.is_regular_file() || !plainName(name) || name.front() == '.')
					continue;
				SaveInfo save;
				save.platform = SavePlatform::Ps5;
				save.psid = psid;
				save.titleId = titleId;
				save.dir = name;
				save.inVault = true;
				const std::string info = infoDir(psid, titleId, name, SavePlatform::Ps5);
				const std::vector<SaveFile> listed = readInfo(readJson(joinPath(info, "info.json")), save);
				if(!isAccountId(save.account))
					save.account = userOf(psid);
				SaveFile kept { imageRelative(name), static_cast<int64_t>(fs::file_size(file.path(), error)), std::string() };
				const SaveFile *known = findFile(listed, kept.relative);
				if(known && known->size == kept.size)
					kept.modified = known->modified;
				save.vaultFiles.push_back(kept);
				noteHistory(save, info);
				const std::string icon = joinPath(info, "icon0.png");
				if(fileExists(icon))
					save.iconPath = icon;
				out[save.key()] = save;
			}
		}
	}
}

void SaveVault::readVault(std::map<std::string, SaveInfo> &out)
{
	readVaultPs5(out);
	migrateLegacy();
	readLegacy(out);
	const fs::path saves = fs::u8path(joinPath(joinPath(root_, "PS4"), "SAVEDATA"));
	std::error_code error;
	for(const auto &owner : fs::directory_iterator(saves, error))
	{
		const std::string psid = toLower(owner.path().filename().u8string());
		if(!owner.is_directory() || !isPsid(psid))
			continue;
		for(const auto &title : fs::directory_iterator(owner.path(), error))
		{
			if(!title.is_directory() || !validTitleId(title.path().filename().u8string()))
				continue;
			for(const auto &file : fs::directory_iterator(title.path(), error))
			{
				const std::string name = file.path().filename().u8string();
				const fs::path key = title.path() / fs::u8path(name + ".bin");
				if(file.is_directory() || endsWith(name, ".bin") || !fs::is_regular_file(key, error))
					continue;
				SaveInfo save;
				save.psid = psid;
				save.titleId = title.path().filename().u8string();
				save.dir = name;
				save.inVault = true;
				const std::string info = infoDir(psid, save.titleId, save.dir);
				const std::vector<SaveFile> listed = readInfo(readJson(joinPath(info, "info.json")), save);
				if(!isAccountId(save.account))
					save.account = userOf(psid);
				// The files as they are, with the console's dates when the
				// sizes still match what info.json says.
				const std::pair<std::string, fs::path> files[] = {
					{ imageRelative(name), file.path() }, { keyRelative(name), key } };
				for(const auto &pair : files)
				{
					SaveFile kept { pair.first, static_cast<int64_t>(fs::file_size(pair.second, error)), std::string() };
					const SaveFile *known = findFile(listed, pair.first);
					if(known && known->size == kept.size)
						kept.modified = known->modified;
					save.vaultFiles.push_back(kept);
				}
				noteHistory(save, info);
				const std::string icon = joinPath(info, "icon0.png");
				if(fileExists(icon))
					save.iconPath = icon;
				out[save.key()] = save;
			}
		}
	}
}

namespace {

// "/mnt/usb3" and the like: the console's USB drives.
bool consoleUsbName(const std::string &name)
{
	return name.size() == 4 && startsWith(name, "usb") && std::isdigit(static_cast<unsigned char>(name[3]));
}

} // namespace

void SaveVault::readUsb(std::map<std::string, SaveInfo> &out, SaveRemote *remote)
{
	// One save found on a drive: added, or noted on the one already known.
	auto found = [&](const std::string &psid, const std::string &titleId, const std::string &dir,
					  const std::string &folder, bool onConsole, std::vector<SaveFile> files) {
		SaveInfo probe;
		probe.psid = psid;
		probe.titleId = titleId;
		probe.dir = dir;
		auto it = out.find(probe.key());
		if(it == out.end())
		{
			probe.account = userOf(psid);
			it = out.emplace(probe.key(), probe).first;
		}
		SaveInfo &save = it->second;
		// The first drive it is on is the one it is read from.
		if(save.onUsb)
			return;
		save.onUsb = true;
		save.usbOnConsole = onConsole;
		save.usbFolder = folder;
		save.usbFiles = std::move(files);
	};

	// This PC's drives; not the vault's own folder when it is on one.
	std::error_code error;
	const fs::path ownSaves = fs::weakly_canonical(fs::u8path(joinPath(joinPath(root_, "PS4"), "SAVEDATA")), error);
	for(const std::string &drive : usbDrives_)
	{
		const fs::path saves = fs::u8path(joinPath(joinPath(drive, "PS4"), "SAVEDATA"));
		std::error_code same;
		if(!fs::is_directory(saves, same) || fs::weakly_canonical(saves, same) == ownSaves)
			continue;
		for(const auto &owner : fs::directory_iterator(saves, error))
		{
			const std::string psid = toLower(owner.path().filename().u8string());
			if(!owner.is_directory() || !isPsid(psid))
				continue;
			for(const auto &title : fs::directory_iterator(owner.path(), error))
			{
				const std::string titleId = title.path().filename().u8string();
				if(!title.is_directory() || !validTitleId(titleId))
					continue;
				for(const auto &file : fs::directory_iterator(title.path(), error))
				{
					const std::string name = file.path().filename().u8string();
					const fs::path key = title.path() / fs::u8path(name + ".bin");
					if(file.is_directory() || endsWith(name, ".bin") || !plainName(name) || !fs::is_regular_file(key, error))
						continue;
					found(psid, titleId, name, title.path().u8string(), false,
						{ { imageRelative(name), static_cast<int64_t>(fs::file_size(file.path(), error)), std::string() },
							{ keyRelative(name), static_cast<int64_t>(fs::file_size(key, error)), std::string() } });
				}
			}
		}
	}

	if(!remote)
		return;
	// The console's: the drives /mnt lists (all of them when it lists none).
	std::vector<std::string> drives;
	std::vector<FtpEntry> mounts;
	std::string listError;
	if(remote->list("/mnt", &mounts, &listError))
		for(const FtpEntry &entry : mounts)
			if(entry.isDirectory && consoleUsbName(entry.name))
				drives.push_back("/mnt/" + entry.name);
	if(drives.empty() && !listError.empty())
		for(int n = 0; n < 8; ++n)
			drives.push_back("/mnt/usb" + std::to_string(n));
	for(const std::string &drive : drives)
	{
		const std::string saves = drive + "/PS4/SAVEDATA";
		std::vector<FtpEntry> owners;
		if(!remote->list(saves, &owners, &listError))
			continue;
		for(const FtpEntry &owner : owners)
		{
			const std::string psid = toLower(owner.name);
			if(!owner.isDirectory || !isPsid(psid))
				continue;
			std::vector<FtpEntry> titles;
			if(!remote->list(saves + "/" + owner.name, &titles, &listError))
				continue;
			for(const FtpEntry &title : titles)
			{
				if(!title.isDirectory || !validTitleId(title.name))
					continue;
				const std::string folder = saves + "/" + owner.name + "/" + title.name;
				std::vector<FtpEntry> files;
				if(!remote->list(folder, &files, &listError))
					continue;
				std::map<std::string, const FtpEntry *> byName;
				for(const FtpEntry &file : files)
					if(!file.isDirectory)
						byName[file.name] = &file;
				for(const auto &pair : byName)
				{
					const std::string &name = pair.first;
					const auto key = byName.find(name + ".bin");
					if(endsWith(name, ".bin") || !plainName(name) || key == byName.end())
						continue;
					found(psid, title.name, name, folder, true,
						{ { imageRelative(name), pair.second->size, pair.second->modified },
							{ keyRelative(name), key->second->size, key->second->modified } });
				}
			}
		}
	}
}

// Backups made before the vault took the PS4's layout:
// <root>/<user>/<TITLE_ID>/<dir>/<YYYYMMDD-HHMMSS>/{savedata,meta}/… and
// vault.json. They are moved over as soon as their PSID is known; until
// then they are shown as they are.
void SaveVault::readLegacy(std::map<std::string, SaveInfo> &out) const
{
	std::error_code error;
	for(const auto &account : fs::directory_iterator(fs::u8path(root_), error))
	{
		if(!account.is_directory() || !isAccountId(account.path().filename().u8string()))
			continue;
		for(const auto &title : fs::directory_iterator(account.path(), error))
		{
			if(!title.is_directory() || !validTitleId(title.path().filename().u8string()))
				continue;
			for(const auto &dir : fs::directory_iterator(title.path(), error))
			{
				if(!dir.is_directory())
					continue;
				std::vector<std::string> versions;
				for(const auto &version : fs::directory_iterator(dir.path(), error))
					if(version.is_directory() && fileExists(joinPath(version.path().u8string(), "vault.json")))
						versions.push_back(version.path().u8string());
				if(versions.empty())
					continue;
				std::sort(versions.begin(), versions.end());
				const std::string latest = versions.back();
				const Json info = readJson(joinPath(latest, "vault.json"));
				SaveInfo save;
				save.account = account.path().filename().u8string();
				save.titleId = title.path().filename().u8string();
				save.dir = dir.path().filename().u8string();
				save.inVault = true;
				save.versions = static_cast<int>(versions.size());
				save.gameTitle = info["game_title"].toString();
				save.saveTitle = info["save_title"].toString();
				save.detail = info["detail"].toString();
				save.accountId = info["account_id"].toString();
				save.backedUpAt = info["backed_up_at"].toString();
				for(const Json &item : info["files"].items())
				{
					SaveFile file { item["relative"].toString(), item["size"].toInt(), item["modified"].toString() };
					if(safeRelative(file.relative))
						save.vaultFiles.push_back(file);
				}
				const std::string icon = joinPath(joinPath(latest, "meta"), "icon0.png");
				if(fileExists(icon))
					save.iconPath = icon;
				out[save.key()] = save;
			}
		}
	}
}

void SaveVault::migrateLegacy()
{
	std::error_code error;
	std::vector<fs::path> accounts;
	for(const auto &account : fs::directory_iterator(fs::u8path(root_), error))
		if(account.is_directory() && isAccountId(account.path().filename().u8string()))
			accounts.push_back(account.path());
	for(const fs::path &account : accounts)
	{
		std::vector<fs::path> titles;
		for(const auto &title : fs::directory_iterator(account, error))
			if(title.is_directory())
				titles.push_back(title.path());
		for(const fs::path &title : titles)
		{
			std::vector<fs::path> dirs;
			for(const auto &dir : fs::directory_iterator(title, error))
				if(dir.is_directory())
					dirs.push_back(dir.path());
			for(const fs::path &folder : dirs)
			{
				std::vector<std::string> versions;
				for(const auto &version : fs::directory_iterator(folder, error))
					if(version.is_directory() && fileExists(joinPath(version.path().u8string(), "vault.json")))
						versions.push_back(version.path().u8string());
				if(versions.empty())
					continue;
				std::sort(versions.begin(), versions.end());
				SaveInfo save;
				save.account = account.filename().u8string();
				save.titleId = title.filename().u8string();
				save.dir = folder.filename().u8string();
				const Json latestInfo = readJson(joinPath(versions.back(), "vault.json"));
				save.accountId = latestInfo["account_id"].toString();
				const std::string psid = psidFor(save);
				if(!isPsid(psid) || !plainName(save.dir) || !validTitleId(save.titleId))
					continue;

				const std::string images = imageDir(psid, save.titleId);
				const std::string info = infoDir(psid, save.titleId, save.dir);
				const std::string image = joinPath(images, save.dir);
				const std::string key = image + ".bin";
				bool whole = true;
				bool haveLatest = fileExists(image) && fileExists(key);
				for(size_t i = 0; i < versions.size(); ++i)
				{
					const std::string data = joinPath(versions[i], "savedata");
					const std::string fromImage = joinPath(data, "sdimg_" + save.dir);
					const std::string fromKey = joinPath(data, save.dir + ".bin");
					if(!fileExists(fromImage) || !fileExists(fromKey))
						continue;
					const std::string stamp = fs::u8path(versions[i]).filename().u8string();
					if(i + 1 == versions.size() && !haveLatest)
					{
						ensureDir(images);
						ensureDir(info);
						whole = copyFile(fromImage, image) && copyFile(fromKey, key) && whole;
						Json json = Json::makeObject();
						json.set("account", Json::fromString(save.account));
						json.set("title_id", Json::fromString(save.titleId));
						json.set("dir", Json::fromString(save.dir));
						for(const char *field : { "game_title", "save_title", "detail", "account_id", "backed_up_at" })
							json.set(field, Json::fromString(latestInfo[field].toString()));
						json.set("stamp", Json::fromString(stamp));
						std::vector<SaveFile> files;
						for(const Json &item : latestInfo["files"].items())
						{
							const std::string relative = item["relative"].toString();
							if(relative == imageRelative(save.dir) || relative == keyRelative(save.dir))
								files.push_back({ relative, item["size"].toInt(), item["modified"].toString() });
						}
						json.set("files", filesToJson(files));
						whole = writeJson(joinPath(info, "info.json"), json) && whole;
						const std::string icon = joinPath(joinPath(versions[i], "meta"), "icon0.png");
						if(fileExists(icon))
							copyFile(icon, joinPath(info, "icon0.png"));
						haveLatest = true;
						continue;
					}
					const std::string earlier = joinPath(info, stamp);
					if(directoryExists(earlier))
						continue;
					ensureDir(earlier);
					whole = copyFile(fromImage, joinPath(earlier, save.dir))
						&& copyFile(fromKey, joinPath(earlier, save.dir + ".bin")) && whole;
				}
				if(!whole)
				{
					logWarning("Saves: could not move " + save.key() + " to the new layout; kept as it was.");
					continue;
				}
				prune(info, false);
				std::error_code ignored;
				fs::remove_all(folder, ignored);
				logInfo("Saves: moved " + save.key() + " to PS4/SAVEDATA/" + psid);
			}
			removeIfEmpty(title);
		}
		removeIfEmpty(account);
	}
}

std::vector<SaveInfo> SaveVault::vaultSaves()
{
	std::map<std::string, SaveInfo> saves;
	readVault(saves);
	readUsb(saves, nullptr);
	// The names of games known from before, for saves only on a drive.
	for(auto &pair : saves)
		if(pair.second.gameTitle.empty())
			pair.second.gameTitle = gameTitle(nullptr, pair.second.titleId);
	std::vector<SaveInfo> list;
	for(auto &pair : saves)
		list.push_back(std::move(pair.second));
	return list;
}

namespace {

// The name a console keeps for its user (username.dat: up to 16 bytes,
// padded with zeros), if it reads as one.
std::string readUserName(const std::string &path)
{
	std::vector<uint8_t> data;
	if(!readFile(path, &data) || data.empty() || data.size() > 64)
		return std::string();
	std::string name;
	for(uint8_t byte : data)
	{
		if(byte == 0)
			break;
		if(byte < 0x20 || byte == 0x7F)
			return std::string();
		name += static_cast<char>(byte);
	}
	return trim(name);
}

// The save's entries in its game's savedata_meta folder, `meta` being that folder's listing.
std::vector<SaveFile> metaFilesOf(SaveRemote &remote, const std::string &folder, const std::vector<FtpEntry> &meta,
	const std::string &dir)
{
	std::vector<SaveFile> files;
	for(const FtpEntry &entry : meta)
	{
		if(!metaBelongsTo(entry.name, dir))
			continue;
		if(!entry.isDirectory)
		{
			files.push_back({ "meta/" + entry.name, entry.size, entry.modified });
			continue;
		}
		std::vector<FtpEntry> inside;
		std::string insideError;
		if(!remote.list(folder + "/" + entry.name, &inside, &insideError))
			continue;
		for(const FtpEntry &file : inside)
			if(!file.isDirectory)
				files.push_back({ "meta/" + entry.name + "/" + file.name, file.size, file.modified });
	}
	return files;
}

} // namespace

bool SaveVault::listUsers(SaveRemote &remote, std::vector<ConsoleUser> *users, std::string *error)
{
	users->clear();
	std::vector<FtpEntry> entries;
	if(!remote.list("/user/home", &entries, error))
		return false;
	// Every console has one: this is another place, or a listing that stopped before anything.
	if(entries.empty())
	{
		if(error)
			*error = "The console's users could not be read.";
		return false;
	}
	const std::string cache = joinPath(joinPath(root_, ".cache"), "console");
	for(const FtpEntry &entry : entries)
	{
		if(!entry.isDirectory || !isAccountId(entry.name))
			continue;
		ConsoleUser user;
		user.folder = entry.name;
		// The name the console shows (a PS5 keeps it there; a PS4 may not).
		const std::string folder = joinPath(cache, entry.name);
		ensureDir(folder);
		const std::string local = joinPath(folder, "username.dat");
		std::string why;
		std::error_code ignored;
		if(remote.download("/user/home/" + entry.name + "/username.dat", local, &why))
			user.name = readUserName(local);
		else
			fs::remove(fs::u8path(local), ignored);
		const auto link = links_.find(entry.name);
		if(link != links_.end())
		{
			user.psid = link->second;
			user.linked = true;
		}
		users->push_back(user);
	}
	return true;
}

std::vector<ConsoleUser> SaveVault::readUsers(SaveRemote &remote, std::string *error)
{
	std::vector<ConsoleUser> users;
	listUsers(remote, &users, error);
	return users;
}

// A game's folder of saves. A copy left aside of a file that is gone is only noted: a change that was cut leaves it so, and so
// does a person who deletes the save. The last to be there comes before the others (asidesToPutBack), and a pair once.
bool SaveVault::listSaves(SaveRemote &remote, const std::string &dir, std::vector<FtpEntry> *files, std::string *error)
{
	if(!remote.list(dir, files, error))
		return false;
	std::map<std::string, const FtpEntry *> left;
	const auto gather = [&](const FtpEntry *mark) {
		bool several = false;
		left.clear();
		for(const FtpEntry &file : *files)
		{
			const Aside one = asideFrom(file.name);
			if(file.isDirectory || one.name.empty() || !isGone(remote, dir, one.name, *files))
				continue;
			const std::vector<const FtpEntry *> all = asidesToPutBack(*files, one.name, isProspero(dir), mark ? mark->modified : "");
			if(!all.empty() && (all.size() == 1 || mark))
				left[one.name] = all.front();
			several = several || all.size() > 1;
		}
		return several;
	};
	// Which of two devices' copies was the last one there takes the console's own date, from a mark put there now. Without it
	// (another device is at it, or nothing can be written) neither is offered: the next look at the saves asks again.
	std::vector<FtpEntry> now;
	std::string why;
	if(gather(nullptr) && alone(remote, dir, &why, [&]() { return remote.list(dir, &now, &why); }))
	{
		*files = now;
		gather(listedFile(*files, ownPrefix() + "busy"));
	}
	else if(!why.empty())
		logInfo("Saves: " + dir + ": two devices left a copy of one file aside, and neither is offered now: " + why);
	for(const auto &[name, file] : left)
	{
		const Aside one = asideFrom(file->name);
		const auto image = endsWith(name, ".bin") ? left.find(twinOf(name)) : left.end();
		if(image == left.end() || image->second != asideThere(*files, one.whose, image->first, one.number))
			asides_.push_back({ dir + "/" + file->name, name, file->size, file->modified });
	}
	return true;
}

// Another size each second, to tell one from the next where there are no dates; again with the one before gone, for a server that
// writes over no file; and none on a disk that is full, where a copy that is aside can still go back.
bool SaveVault::leave(SaveRemote &remote, const std::string &path, std::string *why) const
{
	const std::string local = joinPath(joinPath(root_, ".cache"), nameOf(path));
	ensureDir(folderOf(local));
	const auto put = [&](size_t size) { return writeFileReplacing(local, std::string(size, 'b')) && remote.upload(local, path, why); };
	const size_t size = 1 + static_cast<size_t>(std::time(nullptr) % 3600);
	return put(size) || (remote.removeFile(path, why) && put(size)) || put(0);
}

void SaveVault::leaveNote(SaveRemote &remote, const std::string &folder) const
{
	std::string why;
	if(!leave(remote, folder + "/" + ownPrefix() + "undone", &why))
		logWarning("Saves: " + folder + ": no note of what goes back could be left: " + why);
}

bool SaveVault::takeTurn(SaveRemote &remote, const std::string &folder, std::string *error) const
{
	const std::string mark = ownPrefix() + "busy";
	std::vector<FtpEntry> there;
	std::string why;
	const bool marked = leave(remote, folder + "/" + mark, &why) && remote.list(folder, &there, &why);
	const FtpEntry *const mine = marked ? listedFile(there, mark) : nullptr;
	const auto other = std::find_if(there.begin(), there.end(), [&](const FtpEntry &entry) {
		return mine && isAnothersMark(entry) && !longThere(folder + "/" + entry.name, entry, now()) && nearInTime(entry.modified, mine->modified);
	});
	if(mine && other == there.end())
		return true;
	if(error && mine)
		*error = std::string(QT_TRANSLATE_NOOP("Messages", "Another device is changing saves on this console, or was stopped while it did. "
			"Nothing was changed: try again once it is done, or in ten minutes")) + ": " + folder + "/" + other->name;
	else if(error)
		*error = why.empty() ? std::string(QT_TRANSLATE_NOOP("Messages", "The console did not take the file")) + ": " + mark : why;
	return false;
}

bool SaveVault::alone(SaveRemote &remote, const std::string &folder, std::string *error, const std::function<bool()> &change) const
{
	std::string ignored;
	const bool done = takeTurn(remote, folder, error) && change();
	remote.removeFile(folder + "/" + ownPrefix() + "busy", &ignored);
	return done;
}

bool SaveVault::putBack(SaveRemote &remote, const std::string &aside, std::string *error)
{
	const Aside one = asideFrom(nameOf(aside));
	const std::string folder = folderOf(aside);
	return !one.name.empty() && alone(remote, folder, error, [&]() {
		std::vector<FtpEntry> now;
		// Looked at again: a rename may go over a file that is there.
		if(!remote.list(folder, &now, error))
			return false;
		const FtpEntry *const back = asideToPutBack(now, one.whose, one.name, isProspero(folder));
		if(!back || back->name != nameOf(aside) || !isGone(remote, folder, one.name, now))
		{
			if(error)
				*error = QT_TRANSLATE_NOOP("Messages", "It is no longer missing: nothing was changed");
			return false;
		}
		return putAsideBack(remote, folder, back->name, now, [&]() { leaveNote(remote, folder); }, error);
	});
}

std::vector<SaveInfo> SaveVault::scan(SaveRemote &remote, std::string *error, const Progress &progress)
{
	asides_.clear();
	unread_ = 0;
	std::map<std::string, SaveInfo> merged;
	readVault(merged);

	if(!listUsers(remote, &users_, error))
		return {};
	const std::string cache = joinPath(joinPath(root_, ".cache"), "console");

	// What is in it is not known: neither nothing, nor the same as in the vault.
	const auto notRead = [this](const std::string &folder, const std::string &why) {
		++unread_;
		logWarning("Saves: " + folder + " could not be read" + (why.empty() ? std::string() : ": " + why));
	};
	std::vector<std::pair<std::string, std::string>> titles; // account, title
	for(const ConsoleUser &user : users_)
	{
		std::vector<FtpEntry> games;
		std::string listError;
		if(const std::string folder = "/user/home/" + user.folder + "/savedata"; !remote.list(folder, &games, &listError))
		{
			notRead(folder, listError);
			continue;
		}
		for(const FtpEntry &game : games)
			if(game.isDirectory && validTitleId(game.name))
				titles.emplace_back(user.folder, game.name);
	}
	// A PS5's own games' saves, in savedata_prospero: read after the others.
	std::vector<std::pair<std::string, std::string>> ps5Titles; // account, title
	for(const ConsoleUser &user : users_)
	{
		std::vector<FtpEntry> games;
		std::string listError;
		const std::string prospero = "/user/home/" + user.folder + "/savedata_prospero";
		if(!remote.list(prospero, &games, &listError))
		{
			notRead(prospero, listError);
			continue;
		}
		size_t taken = 0;
		std::string others;
		for(const FtpEntry &game : games)
		{
			// A folder, or a link to one: some servers list the games'
			// folders there as links.
			if((game.isDirectory || game.isSymlink) && validTitleId(game.name))
			{
				ps5Titles.emplace_back(user.folder, game.name);
				++taken;
			}
			else if(others.size() < 300)
				others += (others.empty() ? "" : ", ") + game.name + (game.isDirectory ? "/" : "");
		}
		if(!games.empty())
			logInfo("Saves: " + prospero + ": " + std::to_string(taken) + " game folder(s)"
				+ (others.empty() ? std::string() : "; not read as games: " + others));
	}
	const size_t allTitles = titles.size() + ps5Titles.size();

	std::vector<SaveInfo> found;
	// Saves whose own image or key is gone, only the system's copies left:
	// game/name → the user they are in.
	std::map<std::string, std::string> brokenHere;
	for(size_t t = 0; t < titles.size(); ++t)
	{
		const std::string &account = titles[t].first;
		const std::string &titleId = titles[t].second;
		if(progress)
			progress(titleId, static_cast<double>(t) / allTitles);
		std::vector<FtpEntry> files;
		std::string listError;
		if(!listSaves(remote, consoleSaveDir(account, titleId), &files, &listError))
		{
			notRead(consoleSaveDir(account, titleId), listError);
			continue;
		}
		// sdimg_<name> and <name>.bin make one save (with the PS4's own
		// backup copy of them, sce_bu_<name>).
		std::map<std::string, std::vector<SaveFile>> byDir;
		for(const FtpEntry &file : files)
		{
			if(file.isDirectory)
				continue;
			std::string dir;
			if(startsWith(file.name, "sdimg_"))
				dir = file.name.substr(6);
			else if(endsWith(file.name, ".bin"))
				dir = file.name.substr(0, file.name.size() - 4);
			dir = saveNameOf(dir);
			if(!plainName(dir))
				continue;
			byDir[dir].push_back({ "savedata/" + file.name, file.size, file.modified });
		}
		if(byDir.empty())
			continue;

		// The game's savedata_meta folder, once: each save's entries there
		// are files (or, on some systems, folders) named after it. Some
		// servers do not let it be read; the names then come from the game.
		std::vector<FtpEntry> meta;
		std::string metaError;
		const std::string metaKey = "meta:" + account + "/" + titleId;
		if(!missingMeta_.count(metaKey) && remote.list(consoleMetaRoot(account, titleId), &meta, &metaError) && meta.empty())
			missingMeta_.insert(metaKey);

		for(auto &pair : byDir)
		{
			// Without its own image and key the save is not there, even when
			// the system's backup copies of them are: the console shows it
			// broken, and it is what putting back is for.
			if(!findFile(pair.second, imageRelative(pair.first)) || !findFile(pair.second, keyRelative(pair.first)))
			{
				brokenHere[titleId + "/" + pair.first] = account;
				continue;
			}
			SaveInfo save;
			save.account = account;
			save.titleId = titleId;
			save.dir = pair.first;
			save.onConsole = true;
			save.consoleFiles = pair.second;

			const std::string local = joinPath(joinPath(joinPath(cache, account), titleId), save.dir);
			for(const SaveFile &file : metaFilesOf(remote, consoleMetaRoot(account, titleId), meta, save.dir))
			{
				if(!safeRelative(file.relative))
					continue;
				save.consoleMeta.push_back(file);
				// Small ones may be the save's param.sfo (names, account) or
				// its icon: a look at the first bytes says.
				if(file.size <= 0 || file.size > 512 * 1024)
					continue;
				ensureDir(local);
				std::string flat = file.relative.substr(5);
				std::replace(flat.begin(), flat.end(), '/', '_');
				const std::string target = joinPath(local, flat);
				// A param.sfo keeps its size while the game changes its texts: when it was written says so.
				const std::string stamp = target + ".when";
				std::vector<uint8_t> when;
				readFile(stamp, &when);
				if(fileSize(target) != file.size || std::string(when.begin(), when.end()) != file.modified)
				{
					std::string downloadError;
					if(remote.download(consolePathOf(save, file.relative), target, &downloadError))
						writeFileReplacing(stamp, file.modified);
				}
				if(startsWithBytes(target, "\0PSF", 4))
					readSfo(target, save);
				else if(startsWithBytes(target, "\x89PNG", 4) && save.iconPath.empty())
					save.iconPath = target;
			}
			save.psid = psidFor(save);
			found.push_back(std::move(save));
		}
	}

	// A PS5 game's saves: each "sdimg_<dir>" is one, whole (its key is
	// inside). Its param.sfo is inside the encrypted image too, so it has no
	// names of its own here: the game's name is given below.
	for(size_t t = 0; t < ps5Titles.size(); ++t)
	{
		const std::string &account = ps5Titles[t].first;
		const std::string &titleId = ps5Titles[t].second;
		if(progress)
			progress(titleId, static_cast<double>(titles.size() + t) / allTitles);
		std::vector<FtpEntry> files;
		std::string listError;
		if(!listSaves(remote, consoleProsperoDir(account, titleId), &files, &listError))
		{
			notRead(consoleProsperoDir(account, titleId), listError);
			continue;
		}
		size_t images = 0;
		std::string others;
		for(const FtpEntry &file : files)
			if(!file.isDirectory && startsWith(file.name, "sdimg_"))
				++images;
			else if(others.size() < 300)
				others += (others.empty() ? "" : ", ") + file.name + (file.isDirectory ? "/" : "");
		logInfo("Saves: " + consoleProsperoDir(account, titleId) + ": " + std::to_string(images) + " save image(s)"
			+ (others.empty() ? std::string() : "; other entries: " + others));
		for(const FtpEntry &file : files)
		{
			if(file.isDirectory || !startsWith(file.name, "sdimg_"))
				continue;
			const std::string dir = file.name.substr(6);
			// "sce_bu_" is the PS4's name for its own backup copy of a save;
			// should a PS5 keep one so too, it is not another save.
			if(!plainName(dir) || startsWith(dir, "sce_bu_"))
				continue;
			SaveInfo save;
			save.platform = SavePlatform::Ps5;
			save.account = account;
			save.titleId = titleId;
			save.dir = dir;
			save.onConsole = true;
			save.consoleFiles = { { imageRelative(dir), file.size, file.modified } };
			save.psid = psidFor(save);
			found.push_back(std::move(save));
		}
	}

	// A user's PSID where no link says it: what its saves' ACCOUNT_ID says,
	// when most of them agree.
	std::map<std::string, std::map<std::string, int>> votes;
	for(const SaveInfo &save : found)
	{
		const std::string own = psidOfAccountId(save.accountId);
		if(!own.empty())
			++votes[save.account][own];
	}
	for(ConsoleUser &user : users_)
	{
		if(!user.psid.empty())
			continue;
		int total = 0;
		std::pair<std::string, int> best;
		for(const auto &vote : votes[user.folder])
		{
			total += vote.second;
			if(vote.second > best.second)
				best = vote;
		}
		if(best.second * 2 > total)
			user.psid = best.first;
	}
	auto psidOfUser = [this](const std::string &folder) {
		for(const ConsoleUser &user : users_)
			if(user.folder == folder)
				return user.psid;
		return std::string();
	};

	// One save whichever console it is on: the console's is the vault's of
	// the same PSID, game and name.
	for(SaveInfo &save : found)
	{
		if(save.psid.empty())
			save.psid = psidOfUser(save.account);
		// Still not known: the vault's save of this user, game and name.
		if(save.psid.empty())
			for(const auto &pair : merged)
			{
				const SaveInfo &kept = pair.second;
				if(kept.inVault && isPsid(kept.psid) && kept.platform == save.platform && kept.titleId == save.titleId
					&& kept.dir == save.dir
					&& std::find(kept.users.begin(), kept.users.end(), save.account) != kept.users.end())
				{
					save.psid = kept.psid;
					break;
				}
			}
		const auto it = merged.find(save.key());
		if(it == merged.end())
		{
			merged[save.key()] = std::move(save);
			continue;
		}
		SaveInfo &kept = it->second;
		kept.account = save.account;
		kept.onConsole = true;
		kept.consoleFiles = save.consoleFiles;
		kept.consoleMeta = save.consoleMeta;
		if(!save.gameTitle.empty())
			kept.gameTitle = save.gameTitle;
		if(!save.saveTitle.empty())
			kept.saveTitle = save.saveTitle;
		if(!save.detail.empty())
			kept.detail = save.detail;
		if(!save.accountId.empty())
			kept.accountId = save.accountId;
		if(!save.iconPath.empty() && (kept.iconPath.empty() || !kept.inVault))
			kept.iconPath = save.iconPath;
	}

	// The saves on USB drives, this PC's and the console's.
	readUsb(merged, &remote);

	// A save of the vault not on this console: the user here it would go
	// to. The one with its PSID; else one it was on, or whose folder still
	// has the system's copies of it, while that user's PSID is not known.
	for(auto &pair : merged)
	{
		SaveInfo &save = pair.second;
		if(save.onConsole)
			continue;
		std::string user;
		for(const ConsoleUser &candidate : users_)
			if(!save.psid.empty() && candidate.psid == save.psid)
				user = candidate.folder;
		if(user.empty())
		{
			std::vector<std::string> been = save.users;
			addUser(been, save.account);
			// (Only a PS4 game's save leaves the system's copies behind.)
			const auto broken = brokenHere.find(save.titleId + "/" + save.dir);
			if(broken != brokenHere.end() && !save.isPs5())
				addUser(been, broken->second);
			for(const ConsoleUser &candidate : users_)
				if(candidate.psid.empty() && std::find(been.begin(), been.end(), candidate.folder) != been.end())
					user = candidate.folder;
		}
		save.account = user;
	}

	// A game's own name, for saves that do not carry one; asked once a game.
	std::map<std::string, std::string> names;
	for(auto &pair : merged)
		if(pair.second.gameTitle.empty())
		{
			const auto [name, isNew] = names.emplace(pair.second.titleId, std::string());
			if(isNew)
				name->second = gameTitle(&remote, pair.second.titleId);
			pair.second.gameTitle = name->second;
		}
	if(progress)
		progress(std::string(), 1.0);

	std::vector<SaveInfo> list;
	for(auto &pair : merged)
		list.push_back(std::move(pair.second));
	return list;
}

bool SaveVault::copyIn(SaveRemote &remote, SaveInfo &save, const std::string &incoming, bool *haveMeta, std::string *error,
	const Progress &progress) const
{
	// Both files in first, whole, before anything kept is touched.
	const bool fromUsb = !save.onConsole && save.onUsb;
	std::vector<SaveFile> &source = fromUsb ? save.usbFiles : save.consoleFiles;
	const bool ps5 = save.isPs5();
	SaveFile parts[] = { *findFile(source, imageRelative(save.dir)), ps5 ? SaveFile() : *findFile(source, keyRelative(save.dir)) };
	const std::string names[] = { save.dir, save.dir + ".bin" };
	const int count = ps5 ? 1 : 2;
	const bool overFtp = !fromUsb || save.usbOnConsole;
	const std::string folder = fromUsb ? save.usbFolder
		: ps5 ? consoleProsperoDir(save.account, save.titleId) : consoleSaveDir(save.account, save.titleId);
	const auto nameThere = [&](int i) { return fromUsb ? names[i] : parts[i].relative.substr(9); };
	const auto copyParts = [&]() {
		for(int i = 0; i < count; ++i)
		{
			if(progress)
				progress(parts[i].relative, static_cast<double>(i) / count);
			const std::string local = joinPath(incoming, names[i]);
			const bool copied = overFtp ? remote.download(folder + "/" + nameThere(i), local, error)
										: copyFile(joinPath(folder, names[i]), local);
			if(!copied && !overFtp && error)
				*error = "Could not read " + names[i] + " on the USB drive.";
			// What arrived must be what the console listed.
			if(copied && fileSize(local) == parts[i].size)
				continue;
			if(copied && error)
				*error = "Incomplete copy of " + parts[i].relative.substr(9) + ".";
			return false;
		}
		return true;
	};

	// Its listing data and icon from savedata_meta (small files), when the
	// console lets them be read: a console it is put back on without them
	// lists it as "Unknown", with no icon. Not having them does not stop the
	// backup; the files themselves are what matters.
	// Only a whole set counts, with its param.sfo: a set with a file missing
	// would replace a whole one kept from before, and the console would list
	// the save as "Unknown" all the same.
	const std::string incomingMeta = joinPath(incoming, ".meta");
	const auto copyMeta = [&]() {
		if(fromUsb)
			return;
		bool whole = true;
		bool sfo = false;
		for(const SaveFile &file : save.consoleMeta)
		{
			if(!safeRelative(file.relative) || file.size < 0 || file.size > kMetaFileMax)
				continue;
			const std::string local = joinPath(incomingMeta, file.relative.substr(5));
			ensureDir(fs::u8path(local).parent_path().u8string());
			std::string metaError;
			if(remote.download(consolePathOf(save, file.relative), local, &metaError) && fileSize(local) == file.size)
			{
				if(startsWithBytes(local, "\0PSF", 4))
					sfo = true;
				continue;
			}
			whole = false;
			logWarning("Saves: " + save.key() + ": " + file.relative + " could not be copied"
				+ (metaError.empty() ? std::string() : ": " + metaError) + "; its listing data kept as it was.");
			break;
		}
		*haveMeta = whole && sfo;
	};

	// The files are read one after the other, and nothing on the console holds them: what changed there meanwhile is of two
	// saves. So the folder is looked at before and after, and the vault keeps only what did not change, nor anything that a device
	// has there while it changes saves: one that put all back as it was leaves a note. Nothing is written there for it.
	// shortcut: where a listing has no dates, a save of the same size put there meanwhile, all of it, is not seen.
	std::set<std::string> marksBefore;
	const auto look = [&](bool first) {
		std::vector<FtpEntry> there;
		const auto allListed = [&]() {
			bool all = true;
			for(int i = 0; i < count; ++i)
				all = all && listedFile(there, nameThere(i));
			return all;
		};
		// Once more for one that is missing: a listing may leave it out.
		if(!remote.list(folder, &there, error) || (!allListed() && !remote.list(folder, &there, error)))
			return false;
		std::set<std::string> marks;
		for(const FtpEntry &entry : there)
			if(startsWith(entry.name, ".orbislink-"))
				marks.insert(entry.name + " " + std::to_string(entry.size) + " " + entry.modified);
		if(first)
			marksBefore = marks;
		bool same = marks == marksBefore;
		for(int i = 0; i < count; ++i)
		{
			const FtpEntry *const now = listedFile(there, nameThere(i));
			if(now && first) // the page may have been read a while ago
				for(SaveFile &file : source)
					if(file.relative == parts[i].relative)
						file = parts[i] = { file.relative, now->size, now->modified };
			same = same && now && now->size == parts[i].size && now->modified == parts[i].modified;
		}
		if(!same && error)
			*error = kChangedMeanwhile;
		return same;
	};
	*haveMeta = false;
	return (!overFtp || look(true)) && copyParts() && (copyMeta(), !overFtp || look(false));
}

bool SaveVault::backup(SaveRemote &remote, SaveInfo &save, std::string *error, const Progress &progress)
{
	// From the console; from the USB drive it is on when the console does
	// not have it.
	const bool fromUsb = !save.onConsole && save.onUsb;
	std::vector<SaveFile> &source = fromUsb ? save.usbFiles : save.consoleFiles;
	const SaveFile *image = findFile(source, imageRelative(save.dir));
	const SaveFile *key = findFile(source, keyRelative(save.dir));
	// A PS5 game's save is its image alone: the key is inside it.
	const bool ps5 = save.isPs5();
	if((!save.onConsole && !fromUsb) || !image || (!key && !ps5) || !plainName(save.dir) || !validTitleId(save.titleId))
	{
		if(error)
			*error = fromUsb ? "This save is not whole on the USB drive." : "This save is not whole on the console.";
		return false;
	}
	const std::string psid = psidFor(save);
	if(!isPsid(psid))
	{
		if(error)
			*error = "No PSID known for this console user: link it to an Account ID first.";
		return false;
	}
	const std::string images = imageDir(psid, save.titleId, save.platform);
	const std::string info = infoDir(psid, save.titleId, save.dir, save.platform);
	for(const SaveCopy &copy : save.copies)
		if(!fromUsb && copy.user == save.account && !copy.kept && sameFiles(source, copy.files, save.dir))
		{
			save.psid = psid;
			if(!keepConsoles(remote, save, save.account, error, progress, nullptr, copy.stamp))
				return false;
			noteHistory(save, info);
			return true;
		}
	const std::string incoming = joinPath(info, ".incoming");
	std::error_code ignored;
	fs::remove_all(fs::u8path(incoming), ignored);
	ensureDir(incoming);

	bool haveMeta = false;
	if(!copyIn(remote, save, incoming, &haveMeta, error, progress))
	{
		fs::remove_all(fs::u8path(incoming), ignored);
		return false;
	}
	// A PS5 game's image starts with 0x02: noted when this one does not (it
	// is kept all the same; putting back checks it).
	if(ps5 && !isPs5Image(joinPath(incoming, save.dir)))
		logWarning("Saves: " + save.key() + ": the image does not start as a PS5 game's save does.");

	// The backup before goes with the earlier ones.
	const Json before = readJson(joinPath(info, "info.json"));
	KeptMoves moves;
	std::string keepError;
	if(!keepIncoming(images, info, save.dir, incoming, haveMeta, before, !ps5, &moves, &keepError))
	{
		fs::remove_all(fs::u8path(incoming), ignored);
		logWarning("Saves: backing up " + save.key() + ": " + keepError);
		if(error)
			*error = std::string(QT_TRANSLATE_NOOP("Messages",
				"Could not write to the vault folder; the vault was left as it was")) + ": " + keepError;
		return false;
	}

	save.backedUpAt = localStamp("%Y-%m-%d %H:%M");
	save.psid = psid;
	save.vaultFiles = { *image };
	if(!ps5)
		save.vaultFiles.push_back(*key);
	// The copies on other consoles are of the backups before this one now.
	save.copies.clear();
	save.users.clear();
	if(before.isObject())
	{
		save.copies = copiesFromJson(before["copies"]);
		save.users = stringsFromJson(before["users"]);
		if(!before.contains("copies") && isAccountId(before["account"].toString()))
			save.copies.push_back({ before["account"].toString(), before["stamp"].toString(),
				filesFromJson(before["files"]) });
		addUser(save.users, isAccountId(before["account"].toString()) ? before["account"].toString() : std::string());
	}
	// Its own name: a copy of an earlier backup must not read as of this one.
	const std::string stamp = freshStamp(before, save.copies);
	save.stamp = stamp;
	// Where it came from has this backup: the console user (a USB drive is
	// not one).
	if(!fromUsb)
	{
		recordCopy(save.copies, { save.account, stamp, save.vaultFiles });
		addUser(save.users, save.account);
	}
	Json json = Json::makeObject();
	// The console user it was backed up from: none for a USB drive's.
	json.set("account", Json::fromString(fromUsb ? std::string() : save.account));
	json.set("title_id", Json::fromString(save.titleId));
	json.set("dir", Json::fromString(save.dir));
	json.set("game_title", Json::fromString(save.gameTitle));
	json.set("save_title", Json::fromString(save.saveTitle));
	json.set("detail", Json::fromString(save.detail));
	json.set("account_id", Json::fromString(save.accountId));
	json.set("backed_up_at", Json::fromString(save.backedUpAt));
	json.set("stamp", Json::fromString(stamp));
	json.set("files", filesToJson(save.vaultFiles));
	json.set("copies", copiesToJson(save.copies));
	json.set("users", stringsToJson(save.users));
	// Its folder says it too; written for whoever reads info.json alone.
	if(ps5)
		json.set("platform", Json::fromString("ps5"));
	json.set("origin", Json::fromString("console"));
	if(!writeJsonReplacing(joinPath(info, "info.json"), json))
	{
		// The files and info.json go together: without its info.json the new
		// backup does not stay, and the one before is put back.
		undoKept(moves);
		fs::remove_all(fs::u8path(incoming), ignored);
		if(error)
			*error = QT_TRANSLATE_NOOP("Messages",
				"Could not write the save's info.json to the vault folder; the vault was left as it was.");
		return false;
	}
	finishKept(moves);
	const std::string icon = joinPath(info, "icon0.png");
	if(!save.iconPath.empty() && save.iconPath != icon && fileExists(save.iconPath))
		copyFile(save.iconPath, icon);
	if(fileExists(icon))
		save.iconPath = icon;
	prune(info, false);
	save.inVault = true;
	save.versions = 1 + static_cast<int>(historyOf(info).size());
	if(progress)
		progress(std::string(), 1.0);
	logInfo("Saves: backed up " + save.key() + (fromUsb ? " from a USB drive" : "") + " to "
		+ (ps5 ? "PS5" : "PS4") + "/SAVEDATA/" + psid);
	return true;
}

bool SaveVault::keepConsoles(SaveRemote &remote, const SaveInfo &save, const std::string &user, std::string *error,
	const Progress &progress, bool *kept, const std::string &stamp) const
{
	SaveInfo own;
	own.platform = save.platform;
	own.account = user;
	own.titleId = save.titleId;
	own.dir = save.dir;
	own.psid = save.psid;
	own.onConsole = true;
	own.consoleFiles.push_back({ imageRelative(save.dir), 0, std::string() });
	std::string why;
	if(!save.isPs5())
	{
		own.consoleFiles.push_back({ keyRelative(save.dir), 0, std::string() });
		std::vector<FtpEntry> meta;
		const std::string metaRoot = consoleMetaRoot(user, save.titleId);
		if(remote.list(metaRoot, &meta, &why))
			own.consoleMeta = metaFilesOf(remote, metaRoot, meta, save.dir);
	}
	const std::string info = infoDir(save.psid, save.titleId, save.dir, save.platform);
	const std::string incoming = joinPath(info, ".incoming");
	std::error_code ignored;
	fs::remove_all(fs::u8path(incoming), ignored);
	ensureDir(incoming);
	bool haveMeta = false;
	why.clear();
	if(copyIn(remote, own, incoming, &haveMeta, &why, progress))
	{
		std::vector<std::string> versions = historyOf(info);
		versions.push_back(imageDir(save.psid, save.titleId, save.platform));
		if(std::any_of(versions.begin(), versions.end(), [&](const std::string &version) {
			   return sameBytes(joinPath(incoming, save.dir), joinPath(version, save.dir))
				   && (save.isPs5() || sameBytes(joinPath(incoming, save.dir + ".bin"), joinPath(version, save.dir + ".bin")));
		   }))
		{
			fs::remove_all(fs::u8path(incoming), ignored);
			return true;
		}
		if(!haveMeta)
			fs::remove_all(fs::u8path(joinPath(incoming, ".meta")), ignored);
		// With the earlier ones: the latest stays the one going to the console, also for another try, or another console.
		const Json before = readJson(joinPath(info, "info.json"));
		const std::string version = freePath(joinPath(info,
			plainName(stamp) ? stamp : freshStamp(before, copiesFromJson(before["copies"]))));
		if(moveNoReplace(incoming, version, &why))
		{
			// The person chose from what is there: the next backup makes room.
			if(save.version.empty())
				prune(info, madeOnPc(before), version);
			if(kept)
				*kept = true;
			logInfo("Saves: " + save.key() + ": the one on the console is kept as " + fs::u8path(version).filename().u8string());
			return true;
		}
	}
	fs::remove_all(fs::u8path(incoming), ignored);
	if(error && !stamp.empty())
		*error = why;
	else if(error)
		// A PS5 game's save does not go back once it is deleted: nothing is said of that.
		*error = std::string(save.isPs5()
			? QT_TRANSLATE_NOOP("Messages", "The save on the console was not replaced, because it could not be copied to the vault first")
			: QT_TRANSLATE_NOOP("Messages", "The save on the console was not replaced. If the console says that it is damaged, "
				"delete it there and send this one again. It could not be copied to the vault first"))
			+ (why.empty() ? std::string() : ": " + why);
	return false;
}

std::string SaveVault::versionDir(const SaveInfo &save) const
{
	return save.version.empty() ? imageDir(save.psid, save.titleId, save.platform)
		: joinPath(infoDir(save.psid, save.titleId, save.dir, save.platform), save.version);
}

std::string SaveVault::metaDir(const SaveInfo &save) const
{
	// An earlier one with none of its own has the latest's: the same save's.
	const std::string own = joinPath(versionDir(save), ".meta");
	return !save.version.empty() && directoryExists(own) ? own
		: joinPath(infoDir(save.psid, save.titleId, save.dir, save.platform), ".meta");
}

std::vector<SaveVersion> SaveVault::versions(const SaveInfo &save) const
{
	std::vector<std::string> folders = historyOf(infoDir(save.psid, save.titleId, save.dir, save.platform));
	folders.push_back(std::string()); // the latest
	const SaveCopy *const there = save.consoleCopy();
	std::vector<SaveVersion> found;
	for(auto folder = folders.rbegin(); folder != folders.rend(); ++folder)
	{
		SaveVersion one;
		SaveInfo of = save;
		of.version = one.name = fs::u8path(*folder).filename().u8string();
		const std::string image = joinPath(versionDir(of), save.dir);
		if(!fileExists(image) || (!save.isPs5() && !fileExists(image + ".bin")))
			continue;
		const bool latest = one.name.empty();
		one.stamp = latest ? save.stamp : one.name;
		one.size = fileSize(image) + (save.isPs5() ? 0 : fileSize(image + ".bin"));
		one.fromConsole = !latest && keptAfter(save.stamp, one.name);
		one.onConsole = there && (there->stamp == one.stamp || (!latest && there->stamp + "-pc" == one.name));
		found.push_back(one);
	}
	return found;
}

bool SaveVault::choose(SaveInfo &save, const std::string &name) const
{
	const std::vector<SaveVersion> kept = versions(save);
	if(name.empty() || std::none_of(kept.begin(), kept.end(), [&name](const SaveVersion &one) { return one.name == name; }))
		return false;
	save.version = name;
	const std::string image = joinPath(versionDir(save), save.dir);
	save.vaultFiles = { { imageRelative(save.dir), fileSize(image), std::string() } };
	if(!save.isPs5())
		save.vaultFiles.push_back({ keyRelative(save.dir), fileSize(image + ".bin"), std::string() });
	// The names it had then.
	std::error_code error;
	for(const auto &entry : fs::recursive_directory_iterator(fs::u8path(metaDir(save)), error))
		if(const std::string path = entry.path().u8string(); entry.is_regular_file() && fileSize(path) <= kMetaFileMax
			&& path.find("sce_bu_") == std::string::npos && startsWithBytes(path, "\0PSF", 4))
			readSfo(path, save);
	return true;
}

bool SaveVault::restore(SaveRemote &remote, const SaveInfo &save, const std::string &account, std::string *error,
	const Progress &progress, bool *kept)
{
	auto fail = [error](const std::string &why) {
		if(error)
			*error = why;
		return false;
	};
	const std::string user = account.empty() ? save.account : account;
	if(!isAccountId(user))
		return fail("No console user for this save: link its PSID to a console user first.");
	if(!save.inVault || !isPsid(save.psid) || !plainName(save.dir) || !validTitleId(save.titleId))
		return fail("This save has no backup in the vault.");
	if(save.isPs5())
		return restorePs5(remote, save, user, error, progress, kept);
	const std::string image = joinPath(versionDir(save), save.dir);
	const std::string key = image + ".bin";
	if(!fileExists(image) || !fileExists(key))
		return fail("This save's backup is not whole in the vault.");

	// It goes back to the user it belongs to, who must be on this console.
	std::vector<FtpEntry> users;
	std::string listError;
	if(!remote.list("/user/home", &users, &listError))
		return fail(listError.empty() ? std::string("The console's users could not be read.") : listError);
	if(std::none_of(users.begin(), users.end(),
		   [&user](const FtpEntry &entry) { return entry.isDirectory && entry.name == user; }))
		return fail("This console has no user " + user + ": a save only goes back to its own.");

	// The folders, one level at a time: FTP servers do not make parents.
	const std::string target = consoleSaveDir(user, save.titleId);
	ensureRemoteDir(remote, "/user/home/" + user + "/savedata");
	ensureRemoteDir(remote, target);
	return alone(remote, target, error,
		[&]() { return putOnConsole(remote, save, user, error, progress, kept); });
}

bool SaveVault::putOnConsole(SaveRemote &remote, const SaveInfo &save, const std::string &user, std::string *error,
	const Progress &progress, bool *kept)
{
	auto fail = [error](const std::string &why) {
		if(error)
			*error = why;
		return false;
	};
	const std::string image = joinPath(versionDir(save), save.dir);
	const std::string key = image + ".bin";
	const std::string target = consoleSaveDir(user, save.titleId);
	const std::string info = joinPath(infoDir(save.psid, save.titleId, save.dir), "info.json");
	if(!placeOnConsole(remote, { { image, target + "/sdimg_" + save.dir, fileSize(image) },
			{ key, target + "/" + save.dir + ".bin", fileSize(key) } }, save.key(),
			[&](std::string *why) { return keepConsoles(remote, save, user, why, progress, kept); },
			[&](std::string *why) { return takeTurn(remote, target, why); }, [&]() { leaveNote(remote, target); },
			[&](const std::vector<SaveFile> &files) { notePlaced(info, user, save.version, files, true); }, progress, error))
		return false;

	// Both there, and whole: a save put back in part is worse than none.
	std::vector<FtpEntry> now;
	std::string listError;
	if(!remote.list(target, &now, &listError))
		return fail(listError);
	auto listed = [&now](const std::string &name) -> const FtpEntry * {
		for(const FtpEntry &entry : now)
			if(!entry.isDirectory && entry.name == name)
				return &entry;
		return nullptr;
	};
	const std::pair<std::string, int64_t> expected[] = {
		{ "sdimg_" + save.dir, fileSize(image) }, { save.dir + ".bin", fileSize(key) } };
	for(const auto &want : expected)
	{
		const FtpEntry *entry = listed(want.first);
		if(!entry || entry->size != want.second)
		{
			const std::string got = entry ? std::to_string(entry->size) + " of " + std::to_string(want.second) + " bytes"
										  : std::string("missing");
			logWarning("Saves: putting back " + save.key() + ": " + want.first + " " + got);
			return fail("The console did not take " + want.first + " whole (" + got + ").");
		}
	}

	// Its listing data and icon, into the game's savedata_meta folder of
	// that user: without them the console lists the save as "Unknown", with
	// no icon. A backup made before they
	// were kept has none; backing the save up again brings them.
	const std::string metaFolder = metaDir(save);
	if(directoryExists(metaFolder))
	{
		const std::string metaRoot = consoleMetaRoot(user, save.titleId);
		ensureRemoteDir(remote, "/user/home/" + user + "/savedata_meta");
		ensureRemoteDir(remote, "/user/home/" + user + "/savedata_meta/user");
		ensureRemoteDir(remote, metaRoot);
		std::error_code walkError;
		for(fs::recursive_directory_iterator it(fs::u8path(metaFolder), walkError), end; !walkError && it != end;
			it.increment(walkError))
		{
			if(!it->is_regular_file())
				continue;
			std::string relative = fs::relative(it->path(), fs::u8path(metaFolder)).generic_u8string();
			if(!safeRelative("meta/" + relative) || fileSize(it->path().u8string()) > kMetaFileMax)
				continue;
			const size_t slash = relative.find('/');
			if(slash != std::string::npos)
				ensureRemoteDir(remote, metaRoot + "/" + relative.substr(0, slash));
			std::string metaError;
			if(!remote.upload(it->path().u8string(), metaRoot + "/" + relative, &metaError))
				logWarning("Saves: putting back " + save.key() + ": its " + relative + " did not go: " + metaError);
		}
	}
	else
		logInfo("Saves: " + save.key() + " has no listing data in the vault: back it up again to keep it.");

	std::vector<SaveFile> fresh;
	for(const auto &want : expected)
		fresh.push_back({ "savedata/" + want.first, want.second, listed(want.first)->modified });
	notePlaced(info, user, save.version, fresh, false);
	if(progress)
		progress(std::string(), 1.0);
	logInfo("Saves: put back " + save.key() + " for user " + user);
	return true;
}

bool SaveVault::restorePs5(SaveRemote &remote, const SaveInfo &save, const std::string &user, std::string *error,
	const Progress &progress, bool *kept)
{
	auto fail = [error](const std::string &why) {
		if(error)
			*error = why;
		return false;
	};
	const std::string image = joinPath(versionDir(save), save.dir);
	if(fileSize(image) <= 0)
		return fail("This save's backup is not whole in the vault.");
	// Only a PS5 game's image goes over a PS5 game's save.
	if(!isPs5Image(image))
		return fail("The vault's image of this save is not a PS5 game's save: it is not put back.");

	std::vector<FtpEntry> users;
	std::string listError;
	if(!remote.list("/user/home", &users, &listError))
		return fail(listError.empty() ? std::string("The console's users could not be read.") : listError);
	if(std::none_of(users.begin(), users.end(),
		   [&user](const FtpEntry &entry) { return entry.isDirectory && entry.name == user; }))
		return fail("This console has no user " + user + ": a save only goes back to its own.");

	// Only over the same save, already there: copying an image back over its
	// own save (the game closed) is known to be safe; a PS5 save the console
	// does not have would also need its row in the console's list of saves,
	// and adding one is not known to work. Nothing is made here.
	const std::string target = consoleProsperoDir(user, save.titleId);
	const std::string name = "sdimg_" + save.dir;
	auto imageIn = [&](const std::vector<FtpEntry> &entries) -> const FtpEntry * {
		for(const FtpEntry &entry : entries)
			if(!entry.isDirectory && entry.name == name)
				return &entry;
		return nullptr;
	};
	std::vector<FtpEntry> before;
	listError.clear();
	if(!remote.list(target, &before, &listError))
		return fail(listError.empty() ? std::string("The console's saves could not be read.") : listError);
	if(!imageIn(before))
	{
		// A person may have deleted it: only a person says that it goes back, whichever device left it.
		if(std::any_of(before.begin(), before.end(), [&](const FtpEntry &entry) { return !entry.isDirectory && asideFrom(entry.name).name == name; }))
			return fail(QT_TRANSLATE_NOOP("Messages", "The console's own save is not in its place, and a copy of it was left aside. "
				"Look at the saves again, let the app put that copy back, and then put back the backup."));
		return fail("This PS5 game's save (" + save.titleId + "/" + save.dir + ") is not on the console for user "
			+ user + ": a PS5 game's save only goes back over the same save. Start the game once to make it, "
			"close it, and put the backup back then.");
	}

	const std::string info = joinPath(infoDir(save.psid, save.titleId, save.dir, SavePlatform::Ps5), "info.json");
	return alone(remote, target, error, [&]() {
		if(!placeOnConsole(remote, { { image, target + "/" + name, fileSize(image) } }, save.key(),
			   [&](std::string *why) { return keepConsoles(remote, save, user, why, progress, kept); },
			   [&](std::string *why) { return takeTurn(remote, target, why); }, [&]() { leaveNote(remote, target); },
			   [&](const std::vector<SaveFile> &files) { notePlaced(info, user, save.version, files, true); }, progress, error))
			return false;

		// There, and whole: a save put back in part is worse than none.
		std::vector<FtpEntry> now;
		if(!remote.list(target, &now, &listError))
			return fail(listError);
		const FtpEntry *entry = imageIn(now);
		const int64_t want = fileSize(image);
		if(!entry || entry->size != want)
		{
			const std::string got =
				entry ? std::to_string(entry->size) + " of " + std::to_string(want) + " bytes" : std::string("missing");
			logWarning("Saves: putting back " + save.key() + ": " + name + " " + got);
			return fail("The console did not take " + name + " whole (" + got + ").");
		}

		notePlaced(info, user, save.version, { { imageRelative(save.dir), entry->size, entry->modified } }, false);
		if(progress)
			progress(std::string(), 1.0);
		logInfo("Saves: put back " + save.key() + " for user " + user);
		return true;
	});
}

namespace {

// "0123456789abcdef" → its 8 bytes, in that order.
std::vector<uint8_t> bytesOfHex(const std::string &hex)
{
	std::vector<uint8_t> bytes;
	for(size_t i = 0; i + 1 < hex.size(); i += 2)
		bytes.push_back(static_cast<uint8_t>(std::stoul(hex.substr(i, 2), nullptr, 16)));
	return bytes;
}

// A copy of a save's listing data (its .meta folder) with each param.sfo
// in it saying the new owner. False when one could not be changed: a
// listing that names the old owner would not go with the new save.
bool copyListingFor(const std::string &from, const std::string &to, const std::vector<uint8_t> &account)
{
	std::error_code failure;
	fs::copy(fs::u8path(from), fs::u8path(to), fs::copy_options::recursive, failure);
	if(failure)
		return false;
	bool sfo = false;
	std::error_code walkError;
	for(fs::recursive_directory_iterator it(fs::u8path(to), walkError), end; !walkError && it != end;
		it.increment(walkError))
	{
		if(!it->is_regular_file())
			continue;
		const std::string path = it->path().u8string();
		if(fileSize(path) > kMetaFileMax || !startsWithBytes(path, "\0PSF", 4))
			continue;
		std::vector<uint8_t> data;
		std::string why;
		if(!readFile(path, &data) || !patchSfoBytes(data, "ACCOUNT_ID", account, &why))
		{
			logWarning("Saves: the listing data " + it->path().filename().u8string() + " could not be given the new "
				"account" + (why.empty() ? std::string() : ": " + why) + ".");
			return false;
		}
		std::ofstream out(it->path(), std::ios::binary | std::ios::trunc);
		out.write(reinterpret_cast<const char *>(data.data()), static_cast<std::streamsize>(data.size()));
		out.close();
		if(!out)
			return false;
		sfo = true;
	}
	return !walkError && sfo;
}

} // namespace

bool SaveVault::resignCopy(const SaveInfo &save, const std::string &accountId, const Resigner &resigner,
	SaveInfo *copy, std::string *error)
{
	auto fail = [error](const std::string &why) {
		if(error)
			*error = why;
		return false;
	};
	// The PS5's save helper re-signs PS4 games' saves (an image and its key);
	// a PS5 game's save is not one of them, for now.
	if(save.isPs5())
		return fail("Re-signing is only for PS4 games' saves for now: this is a PS5 game's save, which the PS5's "
			"save helper does not re-sign here.");
	const std::string account = toLower(accountId);
	const std::string psid = psidOfAccountId(account);
	if(psid.empty() || account == std::string(16, '0'))
		return fail("Not an Account ID: 16 hexadecimal digits are needed.");
	if(!save.inVault || !isPsid(save.psid) || !plainName(save.dir) || !validTitleId(save.titleId))
		return fail("This save has no backup in the vault.");
	const std::string image = joinPath(imageDir(save.psid, save.titleId), save.dir);
	const std::string key = image + ".bin";
	if(!fileExists(image) || !fileExists(key))
		return fail("This save's backup is not whole in the vault.");
	if(psid == save.psid)
		return fail("This save already belongs to that account.");
	if(!resigner)
		return fail("Nothing to re-sign the save with.");

	// The new files come in beside the info of the save they will be, and
	// stay apart until they are whole.
	const std::string images = imageDir(psid, save.titleId);
	const std::string info = infoDir(psid, save.titleId, save.dir);
	const std::string incoming = joinPath(info, ".incoming-resign");
	const bool infoWasThere = directoryExists(info);
	std::error_code ignored;
	fs::remove_all(fs::u8path(incoming), ignored);
	ensureDir(incoming);
	auto cleanUp = [&]() {
		fs::remove_all(fs::u8path(incoming), ignored);
		if(!infoWasThere)
		{
			const fs::path folder = fs::u8path(info);
			removeIfEmpty(folder);
			removeIfEmpty(folder.parent_path());
			removeIfEmpty(folder.parent_path().parent_path());
		}
	};
	const std::string newImage = joinPath(incoming, save.dir);
	const std::string newKey = newImage + ".bin";
	std::string why;
	if(!resigner(image, key, newImage, newKey, &why))
	{
		cleanUp();
		return fail(why.empty() ? std::string("The save could not be re-signed.") : why);
	}
	if(fileSize(newImage) <= 0 || fileSize(newKey) <= 0)
	{
		cleanUp();
		return fail("The re-signed save did not arrive whole.");
	}

	// Its listing data, for the new owner: a console it goes to lists it by
	// that, and the listing names whose it is.
	const std::string sourceMeta = joinPath(infoDir(save.psid, save.titleId, save.dir), ".meta");
	bool haveMeta = false;
	if(directoryExists(sourceMeta))
	{
		haveMeta = copyListingFor(sourceMeta, joinPath(incoming, ".meta"), bytesOfHex(account));
		if(!haveMeta)
			fs::remove_all(fs::u8path(joinPath(incoming, ".meta")), ignored);
	}

	const Json before = readJson(joinPath(info, "info.json"));
	KeptMoves moves;
	std::string keepError;
	if(!keepIncoming(images, info, save.dir, incoming, haveMeta, before, true, &moves, &keepError))
	{
		cleanUp();
		logWarning("Saves: re-signing " + save.key() + ": " + keepError);
		return fail(std::string(QT_TRANSLATE_NOOP("Messages",
			"Could not write to the vault folder; the vault was left as it was")) + ": " + keepError);
	}

	SaveInfo made;
	made.titleId = save.titleId;
	made.dir = save.dir;
	made.gameTitle = save.gameTitle;
	made.saveTitle = save.saveTitle;
	made.detail = save.detail;
	made.accountId = account;
	made.psid = psid;
	made.inVault = true;
	made.backedUpAt = localStamp("%Y-%m-%d %H:%M");
	const std::string latestImage = joinPath(images, save.dir);
	made.vaultFiles = { { imageRelative(save.dir), fileSize(latestImage), std::string() },
		{ keyRelative(save.dir), fileSize(latestImage + ".bin"), std::string() } };
	// Where the backups before it went stays known: they are that account's.
	if(before.isObject())
	{
		made.copies = copiesFromJson(before["copies"]);
		made.users = stringsFromJson(before["users"]);
		if(!before.contains("copies") && isAccountId(before["account"].toString()))
			made.copies.push_back({ before["account"].toString(), before["stamp"].toString(),
				filesFromJson(before["files"]) });
		addUser(made.users, isAccountId(before["account"].toString()) ? before["account"].toString() : std::string());
	}
	made.stamp = freshStamp(before, made.copies);
	Json json = Json::makeObject();
	// From no console user: made on this PC.
	json.set("account", Json::fromString(std::string()));
	json.set("title_id", Json::fromString(made.titleId));
	json.set("dir", Json::fromString(made.dir));
	json.set("game_title", Json::fromString(made.gameTitle));
	json.set("save_title", Json::fromString(made.saveTitle));
	json.set("detail", Json::fromString(made.detail));
	json.set("account_id", Json::fromString(made.accountId));
	json.set("backed_up_at", Json::fromString(made.backedUpAt));
	json.set("stamp", Json::fromString(made.stamp));
	json.set("files", filesToJson(made.vaultFiles));
	json.set("copies", copiesToJson(made.copies));
	json.set("users", stringsToJson(made.users));
	// What it was made from: that PSID's backup of this name, at that stamp.
	json.set("resigned_from", Json::fromString(save.psid + "/" + save.stamp));
	// Made on this PC: its earlier versions never push a console's out.
	json.set("origin", Json::fromString("pc"));
	if(!writeJsonReplacing(joinPath(info, "info.json"), json))
	{
		undoKept(moves);
		cleanUp();
		return fail(QT_TRANSLATE_NOOP("Messages",
			"Could not write the save's info.json to the vault folder; the vault was left as it was."));
	}
	finishKept(moves);
	const std::string icon = joinPath(info, "icon0.png");
	const std::string sourceIcon = joinPath(infoDir(save.psid, save.titleId, save.dir), "icon0.png");
	if(fileExists(sourceIcon))
		copyFile(sourceIcon, icon);
	else if(!save.iconPath.empty() && fileExists(save.iconPath) && save.iconPath != icon)
		copyFile(save.iconPath, icon);
	if(fileExists(icon))
		made.iconPath = icon;
	prune(info, true);
	made.account = userOf(psid);
	made.versions = 1 + static_cast<int>(historyOf(info).size());
	logInfo("Saves: re-signed " + save.key() + " for PS4/SAVEDATA/" + psid
		+ (haveMeta ? std::string() : " (without its listing data)") + ".");
	if(copy)
		*copy = made;
	return true;
}

bool SaveVault::importEncrypted(const EncryptedImport &import, SaveInfo *made, std::string *error)
{
	auto fail = [error](const std::string &why) {
		if(error)
			*error = why;
		return false;
	};
	const bool ps5 = import.platform == SavePlatform::Ps5;
	const std::string psid = toLower(import.psid);
	if(!isPsid(psid) || psid == std::string(16, '0'))
		return fail("Not an Account ID: 16 hexadecimal digits are needed.");
	if(!plainName(import.dir) || import.dir.front() == '.' || endsWith(toLower(import.dir), ".bin")
		|| !validTitleId(import.titleId))
		return fail("Not a save name the vault can keep: " + import.titleId + "/" + import.dir);
	if(fileSize(import.image) <= 0 || (!ps5 && fileSize(import.key) != 96))
		return fail("The encrypted save is not whole.");
	// What each kind starts with: a PS4 game's save image 0x01, a PS5's 0x02.
	if(ps5 != isPs5Image(import.image))
		return fail(ps5 ? "This image is not a PS5 game's save." : "This image is not a PS4 game's save.");

	const std::string images = imageDir(psid, import.titleId, import.platform);
	const std::string info = infoDir(psid, import.titleId, import.dir, import.platform);
	const std::string incoming = joinPath(info, ".incoming-encrypted");
	const bool infoWasThere = directoryExists(info);
	std::error_code ignored;
	fs::remove_all(fs::u8path(incoming), ignored);
	ensureDir(incoming);
	auto cleanUp = [&]() {
		fs::remove_all(fs::u8path(incoming), ignored);
		if(!infoWasThere)
		{
			const fs::path folder = fs::u8path(info);
			removeIfEmpty(folder);
			removeIfEmpty(folder.parent_path());
			removeIfEmpty(folder.parent_path().parent_path());
		}
	};
	const std::string newImage = joinPath(incoming, import.dir);
	if(!copyFile(import.image, newImage) || fileSize(newImage) != fileSize(import.image)
		|| (!ps5 && (!copyFile(import.key, newImage + ".bin") || fileSize(newImage + ".bin") != 96)))
	{
		cleanUp();
		return fail("Could not write to the vault folder.");
	}

	// Its names, from the decrypted save's own param.sfo; for a PS4 game's
	// save that file and its icon are its listing data too, as a backup
	// keeps them from savedata_meta.
	SaveInfo save;
	save.platform = import.platform;
	save.psid = psid;
	save.titleId = import.titleId;
	save.dir = import.dir;
	save.encryptedBy = import.encryptedBy;
	const std::string sceSys = joinPath(import.decryptedFolder, "sce_sys");
	const std::string sfo = joinPath(sceSys, "param.sfo");
	const std::string icon = joinPath(sceSys, "icon0.png");
	readSfo(sfo, save);
	// Whose it is: the PSID it is kept under (its param.sfo says the same,
	// once re-signed for it).
	save.accountId = reverseHex(psid);
	bool haveMeta = false;
	if(!ps5 && fileExists(sfo) && fileSize(sfo) <= kMetaFileMax && startsWithBytes(sfo, "\0PSF", 4))
	{
		const std::string meta = joinPath(joinPath(incoming, ".meta"), import.dir);
		ensureDir(meta);
		haveMeta = copyFile(sfo, joinPath(meta, "param.sfo"));
		if(haveMeta && fileExists(icon) && fileSize(icon) <= kMetaFileMax)
			haveMeta = copyFile(icon, joinPath(meta, "icon0.png"));
		if(!haveMeta)
			fs::remove_all(fs::u8path(joinPath(incoming, ".meta")), ignored);
	}

	// The latest backup before, if any, goes with the earlier ones.
	const Json before = readJson(joinPath(info, "info.json"));
	KeptMoves moves;
	std::string keepError;
	if(!keepIncoming(images, info, import.dir, incoming, haveMeta, before, !ps5, &moves, &keepError))
	{
		cleanUp();
		logWarning("Saves: keeping " + import.titleId + "/" + import.dir + ": " + keepError);
		return fail(std::string(QT_TRANSLATE_NOOP("Messages",
			"Could not write to the vault folder; the vault was left as it was")) + ": " + keepError);
	}

	save.inVault = true;
	save.backedUpAt = localStamp("%Y-%m-%d %H:%M");
	const std::string latestImage = joinPath(images, import.dir);
	save.vaultFiles = { { imageRelative(import.dir), fileSize(latestImage), std::string() } };
	if(!ps5)
		save.vaultFiles.push_back({ keyRelative(import.dir), fileSize(latestImage + ".bin"), std::string() });
	// Where the backups before it went stays known: they are that account's.
	if(before.isObject())
	{
		save.copies = copiesFromJson(before["copies"]);
		save.users = stringsFromJson(before["users"]);
		if(!before.contains("copies") && isAccountId(before["account"].toString()))
			save.copies.push_back({ before["account"].toString(), before["stamp"].toString(),
				filesFromJson(before["files"]) });
		addUser(save.users, isAccountId(before["account"].toString()) ? before["account"].toString() : std::string());
	}
	save.stamp = freshStamp(before, save.copies);
	Json json = Json::makeObject();
	// From no console user: made from a decrypted save on this PC.
	json.set("account", Json::fromString(std::string()));
	json.set("title_id", Json::fromString(save.titleId));
	json.set("dir", Json::fromString(save.dir));
	json.set("game_title", Json::fromString(save.gameTitle));
	json.set("save_title", Json::fromString(save.saveTitle));
	json.set("detail", Json::fromString(save.detail));
	json.set("account_id", Json::fromString(save.accountId));
	json.set("backed_up_at", Json::fromString(save.backedUpAt));
	json.set("stamp", Json::fromString(save.stamp));
	json.set("files", filesToJson(save.vaultFiles));
	json.set("copies", copiesToJson(save.copies));
	json.set("users", stringsToJson(save.users));
	// The console that encrypted it: OrbisLink only carried the files.
	json.set("encrypted_by", Json::fromString(save.encryptedBy));
	json.set("made_from", Json::fromString("decrypted"));
	if(ps5)
		json.set("platform", Json::fromString("ps5"));
	// Made on this PC: its earlier versions never push a console's out.
	json.set("origin", Json::fromString("pc"));
	if(!writeJsonReplacing(joinPath(info, "info.json"), json))
	{
		undoKept(moves);
		cleanUp();
		return fail(QT_TRANSLATE_NOOP("Messages",
			"Could not write the save's info.json to the vault folder; the vault was left as it was."));
	}
	finishKept(moves);
	const std::string keptIcon = joinPath(info, "icon0.png");
	if(fileExists(icon) && fileSize(icon) <= kMetaFileMax)
		copyFile(icon, keptIcon);
	if(fileExists(keptIcon))
		save.iconPath = keptIcon;
	prune(info, true);
	save.account = userOf(psid);
	save.versions = 1 + static_cast<int>(historyOf(info).size());
	logInfo("Saves: kept " + save.key() + ", encrypted by " + save.encryptedBy + ", in " + (ps5 ? "PS5" : "PS4")
		+ "/SAVEDATA/" + psid + (save.versions > 1 ? " (the one before is kept as an earlier backup)" : "") + ".");
	if(made)
		*made = save;
	return true;
}

std::string SaveVault::saveDbPath(const std::string &account)
{
	return "/system_data/savedata/" + account + "/db/user/savedata.db";
}

SaveDbEntry SaveVault::dbEntry(const SaveInfo &save, const std::string &account) const
{
	SaveDbEntry entry;
	const std::string user = account.empty() ? save.account : account;
	entry.titleId = save.titleId;
	entry.dir = save.dir;
	entry.mainTitle = save.gameTitle;
	entry.subTitle = save.saveTitle;
	entry.detail = save.detail;
	if(const SaveFile *image = findFile(save.vaultFiles, imageRelative(save.dir)))
		entry.blocks = image->size / 32768;
	if(isPsid(save.psid))
		entry.accountId = static_cast<int64_t>(std::stoull(save.psid, nullptr, 16));
	if(isAccountId(user))
		entry.userId = static_cast<uint32_t>(std::stoul(user, nullptr, 16));
	return entry;
}

std::string SaveVault::gameTitle(SaveRemote *remote, const std::string &titleId)
{
	if(!validTitleId(titleId))
		return std::string();
	const std::string dir = joinPath(joinPath(root_, ".cache"), "games");
	const std::string local = joinPath(dir, titleId + ".sfo");
	if(fileSize(local) <= 0 && remote && !missingMeta_.count(titleId + ".sfo"))
	{
		ensureDir(dir);
		// Where the console keeps an installed game's param.sfo: the
		// system's own copy (of a game on an extended drive too), or the
		// user's, which some systems have instead.
		bool found = false, missing = true;
		for(const std::string &folder : { "/system_data/priv/appmeta/" + titleId,
				"/system_data/priv/appmeta/external/" + titleId, "/user/appmeta/" + titleId })
		{
			std::string error;
			if(remote->download(folder + "/param.sfo", local, &error) && fileSize(local) > 0)
			{
				found = true;
				break;
			}
			missing = missing && saidMissing(*remote, folder + "/param.sfo");
		}
		if(!found)
		{
			std::error_code ignored;
			fs::remove(fs::u8path(local), ignored);
			if(missing)
				missingMeta_.insert(titleId + ".sfo");
		}
	}
	std::vector<uint8_t> data;
	Sfo sfo;
	if(!readFile(local, &data) || !sfo.parse(data))
		return std::string();
	return sfo.stringValue("TITLE");
}

bool SaveVault::removeFromVault(const SaveInfo &save, std::string *error)
{
	if(!plainName(save.dir) || !validTitleId(save.titleId))
	{
		if(error)
			*error = std::string(QT_TRANSLATE_NOOP("Messages", "Not a save name the vault keeps")) + ": " + save.titleId
				+ "/" + save.dir;
		return false;
	}
	std::error_code failure;
	if(isPsid(save.psid))
	{
		const fs::path images = fs::u8path(imageDir(save.psid, save.titleId, save.platform));
		fs::remove(images / fs::u8path(save.dir), failure);
		// A PS5 game's save has no key file: the image is all of it.
		if(!failure && !save.isPs5())
			fs::remove(images / fs::u8path(save.dir + ".bin"), failure);
		const fs::path info = fs::u8path(infoDir(save.psid, save.titleId, save.dir, save.platform));
		if(!failure)
			fs::remove_all(info, failure);
		// Empty game and PSID folders go too.
		removeIfEmpty(images);
		removeIfEmpty(images.parent_path());
		removeIfEmpty(info.parent_path());
		removeIfEmpty(info.parent_path().parent_path());
	}
	// One not moved to the PS4 layout yet (only PS4 games' saves were kept so).
	if(!failure && !save.isPs5() && isAccountId(save.account))
	{
		const fs::path legacy = fs::u8path(joinPath(joinPath(joinPath(root_, save.account), save.titleId), save.dir));
		fs::remove_all(legacy, failure);
		removeIfEmpty(legacy.parent_path());
		removeIfEmpty(legacy.parent_path().parent_path());
	}
	if(failure)
	{
		if(error)
			*error = failure.message();
		return false;
	}
	logInfo("Saves: deleted from the vault " + save.key());
	return true;
}

std::string SaveVault::gameIcon(SaveRemote *remote, const std::string &titleId)
{
	if(!validTitleId(titleId))
		return std::string();
	const std::string dir = joinPath(joinPath(root_, ".cache"), "games");
	const std::string local = joinPath(dir, titleId + ".png");
	if(fileSize(local) > 0)
		return local;
	if(!remote || missingMeta_.count(titleId + ".png"))
		return std::string();
	ensureDir(dir);
	std::string error;
	const std::string icon = "/user/appmeta/" + titleId + "/icon0.png";
	if(!remote->download(icon, local, &error) || fileSize(local) <= 0)
	{
		std::error_code ignored;
		fs::remove(fs::u8path(local), ignored);
		if(saidMissing(*remote, icon))
			missingMeta_.insert(titleId + ".png");
		return std::string();
	}
	return local;
}

namespace save_vault_testing {

void setRenameFault(std::function<bool(const std::string &from, const std::string &to)> fault)
{
	renameFault() = std::move(fault);
}

} // namespace save_vault_testing

} // namespace orbislink
