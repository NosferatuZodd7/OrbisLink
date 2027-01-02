// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/common/util.h"

#include "orbislink/common/log.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <random>
#include <set>
#include <filesystem>
#include <mutex>
#include <thread>
#include <utility>
#include <sys/stat.h>

#ifdef _WIN32
#include <io.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace orbislink {

namespace {

#ifdef _WIN32
// Our paths are UTF-8. The narrow _stat64 reads them in the ANSI code page
// and misses any name outside it, so the wide one is used.
bool statPath(const std::string &path, struct _stat64 *st)
{
	try
	{
		return _wstat64(std::filesystem::u8path(path).c_str(), st) == 0;
	}
	catch(...)
	{
		// Not valid UTF-8.
		return false;
	}
}
#endif

// An antivirus or a backup lets go of a file within about a second.
constexpr int kHeldTries = 20;
constexpr std::chrono::milliseconds kHeldWait(50);

std::mutex keptMutex;
// There, but not read in this run: never written over.
std::set<std::string> unreadPaths;
std::vector<DamagedFile> damagedFiles;

// Replaces `to` in one step: POSIX rename does, and libstdc++ and MSVC use
// MoveFileEx with MOVEFILE_REPLACE_EXISTING on Windows.
bool renameRetrying(const std::filesystem::path &from, const std::filesystem::path &to)
{
	std::error_code ec;
	std::filesystem::rename(from, to, ec);
#ifdef _WIN32
	// Windows does not replace a file marked read-only, as POSIX does.
	if(std::error_code ignored; ec)
		std::filesystem::permissions(to, std::filesystem::perms::owner_write, std::filesystem::perm_options::add, ignored);
	for(int tries = 1; ec && tries < kHeldTries; ++tries)
	{
		std::this_thread::sleep_for(kHeldWait);
		std::filesystem::rename(from, to, ec);
	}
#endif
	return !ec;
}

// Read at last: nothing to tell of it any more.
void forgetUnread(const std::string &path)
{
	if(unreadPaths.erase(path) != 0)
		damagedFiles.erase(std::remove_if(damagedFiles.begin(), damagedFiles.end(),
							   [&path](const DamagedFile &file) { return file.held && file.name == baseName(path); }),
			damagedFiles.end());
}

FileRead readRetrying(const std::string &path, std::string *text, int tries)
{
	for(int i = 0; i < tries; ++i)
	{
		if(i > 0)
			std::this_thread::sleep_for(kHeldWait);
		errno = 0;
#ifdef _WIN32
		std::FILE *file = _wfopen(std::filesystem::u8path(path).c_str(), L"rb");
#else
		std::FILE *file = std::fopen(path.c_str(), "rb");
#endif
		if(!file)
		{
			if(errno == ENOENT)
				return FileRead::NotThere;
			continue;
		}
		text->clear();
		char block[16384];
		size_t got = 0;
		while((got = std::fread(block, 1, sizeof(block), file)) > 0)
			text->append(block, got);
		const bool whole = std::ferror(file) == 0;
		std::fclose(file);
		if(whole)
			return FileRead::Ok;
	}
	return FileRead::Unreadable;
}

} // namespace

std::string trim(const std::string &s)
{
	size_t begin = 0;
	size_t end = s.size();
	while(begin < end && std::isspace(static_cast<unsigned char>(s[begin])))
		++begin;
	while(end > begin && std::isspace(static_cast<unsigned char>(s[end - 1])))
		--end;
	return s.substr(begin, end - begin);
}

void wipeText(std::string *text)
{
	volatile char *at = text->data(); // volatile: the compiler may not leave it out
	for(size_t i = 0; i < text->size(); ++i)
		at[i] = 0;
	text->clear();
}

std::string toLower(const std::string &s)
{
	std::string out;
	out.reserve(s.size());
	for(char c : s)
		out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
	return out;
}

std::string toUpper(std::string s)
{
	for(char &c : s)
		c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
	return s;
}

bool iequals(const std::string &a, const std::string &b)
{
	if(a.size() != b.size())
		return false;
	for(size_t i = 0; i < a.size(); ++i)
	{
		if(std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
			return false;
	}
	return true;
}

bool startsWith(const std::string &s, const std::string &prefix)
{
	return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

bool endsWith(const std::string &s, const std::string &suffix)
{
	return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::vector<std::string> split(const std::string &s, char sep, bool keepEmpty)
{
	std::vector<std::string> parts;
	std::string current;
	for(char c : s)
	{
		if(c == sep)
		{
			if(keepEmpty || !current.empty())
				parts.push_back(current);
			current.clear();
		}
		else
			current.push_back(c);
	}
	if(keepEmpty || !current.empty())
		parts.push_back(current);
	return parts;
}

std::string join(const std::vector<std::string> &parts, const std::string &sep)
{
	std::string out;
	for(size_t i = 0; i < parts.size(); ++i)
	{
		if(i)
			out += sep;
		out += parts[i];
	}
	return out;
}

std::string randomToken(size_t bytes)
{
	static const char *hex = "0123456789abcdef";
	std::random_device rd;
	std::string out;
	out.reserve(bytes * 2);
	for(size_t i = 0; i < bytes; ++i)
	{
		unsigned value = rd() & 0xFFu;
		out.push_back(hex[(value >> 4) & 0xF]);
		out.push_back(hex[value & 0xF]);
	}
	return out;
}

std::string sanitizeFileName(const std::string &name)
{
	std::string base = baseName(name);
	std::string out;
	out.reserve(base.size());
	for(char c : base)
	{
		const bool safe = std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-' || c == '_';
		out.push_back(safe ? c : '_');
	}
	while(!out.empty() && out.front() == '.')
		out.erase(out.begin());
	if(out.empty())
		out = "file";
	if(out.size() > 120)
		out = out.substr(out.size() - 120);
	return out;
}

std::string urlEncodePath(const std::string &path)
{
	static const char *hex = "0123456789ABCDEF";
	std::string out;
	for(unsigned char c : path)
	{
		const bool unreserved = std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~' || c == '/';
		if(unreserved)
			out.push_back(static_cast<char>(c));
		else
		{
			out.push_back('%');
			out.push_back(hex[(c >> 4) & 0xF]);
			out.push_back(hex[c & 0xF]);
		}
	}
	return out;
}

std::string urlDecode(const std::string &text)
{
	std::string out;
	for(size_t i = 0; i < text.size(); ++i)
	{
		if(text[i] == '%' && i + 2 < text.size()
			&& std::isxdigit(static_cast<unsigned char>(text[i + 1]))
			&& std::isxdigit(static_cast<unsigned char>(text[i + 2])))
		{
			auto digit = [](char c) -> int {
				if(c >= '0' && c <= '9') return c - '0';
				if(c >= 'a' && c <= 'f') return c - 'a' + 10;
				return c - 'A' + 10;
			};
			out.push_back(static_cast<char>((digit(text[i + 1]) << 4) | digit(text[i + 2])));
			i += 2;
		}
		else
			out.push_back(text[i]);
	}
	return out;
}

std::string baseName(const std::string &path)
{
	size_t pos = path.find_last_of("/\\");
	return pos == std::string::npos ? path : path.substr(pos + 1);
}

std::string fileExtensionLower(const std::string &path)
{
	const std::string base = baseName(path);
	size_t dot = base.find_last_of('.');
	if(dot == std::string::npos || dot + 1 >= base.size())
		return std::string();
	return toLower(base.substr(dot));
}

std::string joinPath(const std::string &a, const std::string &b)
{
	if(a.empty())
		return b;
	if(b.empty())
		return a;
	const bool aSlash = a.back() == '/' || a.back() == '\\';
	const bool bSlash = b.front() == '/' || b.front() == '\\';
	if(aSlash && bSlash)
		return a + b.substr(1);
	if(!aSlash && !bSlash)
		return a + "/" + b;
	return a + b;
}

bool decodeUtf8(const std::string &text, std::vector<uint32_t> *out)
{
	out->clear();
	size_t i = 0;
	while(i < text.size())
	{
		const unsigned char lead = static_cast<unsigned char>(text[i]);
		uint32_t value = 0;
		size_t extra = 0;
		uint32_t minimum = 0;
		if(lead < 0x80)
		{
			out->push_back(lead);
			++i;
			continue;
		}
		else if((lead & 0xE0) == 0xC0)
		{
			value = lead & 0x1F;
			extra = 1;
			minimum = 0x80;
		}
		else if((lead & 0xF0) == 0xE0)
		{
			value = lead & 0x0F;
			extra = 2;
			minimum = 0x800;
		}
		else if((lead & 0xF8) == 0xF0)
		{
			value = lead & 0x07;
			extra = 3;
			minimum = 0x10000;
		}
		else
			return false;
		if(i + extra >= text.size())
			return false;
		for(size_t k = 1; k <= extra; ++k)
		{
			const unsigned char next = static_cast<unsigned char>(text[i + k]);
			if((next & 0xC0) != 0x80)
				return false;
			value = (value << 6) | (next & 0x3F);
		}
		if(value < minimum || value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF))
			return false;
		out->push_back(value);
		i += extra + 1;
	}
	return true;
}

bool isInvisibleCharacter(uint32_t c)
{
	return (c >= 0x80 && c <= 0x9F) || c == 0xAD || (c >= 0x600 && c <= 0x605) || c == 0x61C || c == 0x6DD
		|| c == 0x70F || c == 0x8E2 || c == 0x180E || (c >= 0x200B && c <= 0x200F) || (c >= 0x2028 && c <= 0x202E)
		|| (c >= 0x2060 && c <= 0x206F) || c == 0xFEFF || (c >= 0xFFF9 && c <= 0xFFFB) || c == 0x110BD
		|| c == 0x110CD || (c >= 0x13430 && c <= 0x1343F) || (c >= 0x1BCA0 && c <= 0x1BCA3)
		|| (c >= 0x1D173 && c <= 0x1D17A) || (c >= 0xE0000 && c <= 0xE007F);
}

std::string shownText(const std::string &text, size_t maxCharacters)
{
	std::vector<uint32_t> characters;
	std::string shown;
	if(!decodeUtf8(text, &characters))
		return shown;
	size_t at = 0, kept = 0;
	for(const uint32_t c : characters)
	{
		const size_t length = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
		if(kept == maxCharacters)
			break;
		if(c >= 0x20 && c != 0x7F && !isInvisibleCharacter(c))
		{
			shown.append(text, at, length);
			++kept;
		}
		at += length;
	}
	return shown;
}

std::string normalizeRemotePath(const std::string &path)
{
	std::vector<std::string> stack;
	for(const std::string &part : split(path, '/', false))
	{
		if(part == ".")
			continue;
		if(part == "..")
		{
			if(!stack.empty())
				stack.pop_back();
			continue;
		}
		stack.push_back(part);
	}
	return "/" + join(stack, "/");
}

int64_t fileSize(const std::string &path)
{
#ifdef _WIN32
	struct _stat64 st {};
	if(!statPath(path, &st))
		return -1;
#else
	struct stat st {};
	if(stat(path.c_str(), &st) != 0)
		return -1;
#endif
	return static_cast<int64_t>(st.st_size);
}

bool fileExists(const std::string &path)
{
#ifdef _WIN32
	struct _stat64 st {};
	return statPath(path, &st) && (st.st_mode & _S_IFREG) != 0;
#else
	struct stat st {};
	return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
#endif
}

bool directoryExists(const std::string &path)
{
#ifdef _WIN32
	struct _stat64 st {};
	return statPath(path, &st) && (st.st_mode & _S_IFDIR) != 0;
#else
	struct stat st {};
	return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

std::string localTimeText(const char *format)
{
	const std::time_t now = std::time(nullptr);
	std::tm parts {};
#ifdef _WIN32
	localtime_s(&parts, &now);
#else
	localtime_r(&now, &parts);
#endif
	char text[64];
	return std::string(text, std::strftime(text, sizeof(text), format, &parts));
}

bool writeFileReplacing(const std::string &path, const std::string &content, bool ownerOnly)
{
	namespace fs = std::filesystem;
	const std::lock_guard<std::mutex> lock(keptMutex);
	if(unreadPaths.count(path) != 0)
	{
		logError("Not saved: " + path + " is there but could not be read, and is not written over.");
		return false;
	}
	const fs::path target = fs::u8path(path);
	// A name of its own: another OrbisLink open now may be writing the same file.
	fs::path temporary = target;
	temporary += "." + randomToken(4) + ".tmp";
	std::error_code ec;
#ifdef _WIN32
	(void)ownerOnly;
	std::FILE *file = _wfopen(temporary.c_str(), L"wb");
#else
	// Secrets: made 0600 (O_EXCL: not one that is there with wider
	// permissions, which someone may still hold open).
	const int fd = ::open(temporary.c_str(), O_WRONLY | O_CREAT | O_CLOEXEC | O_EXCL, ownerOnly ? 0600 : 0666);
	std::FILE *file = fd < 0 ? nullptr : ::fdopen(fd, "wb");
#endif
	if(!file)
		return false;
	bool written = std::fwrite(content.data(), 1, content.size(), file) == content.size() && std::fflush(file) == 0;
	// On the disk before the rename: a power cut could otherwise keep the new
	// name with none of the bytes.
#ifdef _WIN32
	written = written && _commit(_fileno(file)) == 0;
#else
	written = written && ::fsync(::fileno(file)) == 0;
#endif
	written = std::fclose(file) == 0 && written;
	if(!written || !renameRetrying(temporary, target))
	{
		fs::remove(temporary, ec);
		return false;
	}
	return true;
}

FileRead readWholeFile(const std::string &path, std::string *text)
{
	return readRetrying(path, text, kHeldTries);
}

FileRead readKeptFile(const std::string &path, const std::function<bool(const std::string &)> &parses)
{
	namespace fs = std::filesystem;
	const std::lock_guard<std::mutex> lock(keptMutex);
	std::string text;
	// Waited for once: the window must not stop at every read of it after that.
	const int tries = unreadPaths.count(path) != 0 ? 1 : kHeldTries;
	FileRead read = readRetrying(path, &text, tries);
	bool good = read == FileRead::Ok && parses(text);
	if(read == FileRead::Ok && !good)
	{
		// Once more: another OrbisLink that starts now may have put a good one in its place.
		std::this_thread::sleep_for(kHeldWait);
		read = readRetrying(path, &text, tries);
		good = read == FileRead::Ok && parses(text);
	}
	if(read == FileRead::Unreadable)
	{
		if(unreadPaths.insert(path).second)
			logWarning("Could not open " + path + "; it is left as it is.");
		return read;
	}
	if(read == FileRead::NotThere || good)
	{
		forgetUnread(path);
		return read;
	}
	const std::string first = path + ".damaged-" + localTimeText("%Y%m%d-%H%M%S");
	std::string aside = first;
	std::error_code ignored;
	for(int i = 2; fs::exists(fs::u8path(aside), ignored); ++i)
		aside = first + "-" + std::to_string(i);
	if(!renameRetrying(fs::u8path(path), fs::u8path(aside)))
	{
		if(!fs::exists(fs::u8path(path), ignored) && !ignored)
			return FileRead::NotThere; // another OrbisLink set it aside first
		if(unreadPaths.insert(path).second)
			logWarning("Damaged, and could not be set aside: " + path + "; it is left as it is.");
		return FileRead::Unreadable;
	}
	forgetUnread(path);
	logWarning("Damaged: " + path + "; kept as " + baseName(aside));
	damagedFiles.push_back({ baseName(path), baseName(aside), std::string(), false });
	return FileRead::Damaged;
}

void noteCopyUsed(const std::string &path, const std::string &day, bool held)
{
	const std::lock_guard<std::mutex> lock(keptMutex);
	auto file = std::find_if(damagedFiles.begin(), damagedFiles.end(),
		[&path](const DamagedFile &one) { return one.name == baseName(path); });
	if(file == damagedFiles.end())
		file = damagedFiles.insert(file, { baseName(path), std::string(), std::string(), false });
	file->copyDay = day;
	file->held = held;
}

std::vector<DamagedFile> takeDamagedFiles()
{
	const std::lock_guard<std::mutex> lock(keptMutex);
	return std::exchange(damagedFiles, {});
}

int64_t (*freeBytesOn)(const std::string &) = [](const std::string &folder) -> int64_t {
	std::error_code error;
	const std::filesystem::space_info space = std::filesystem::space(std::filesystem::u8path(folder), error);
	return error ? -1 : static_cast<int64_t>(space.available);
};

std::string humanBytes(int64_t bytes)
{
	if(bytes < 0)
		return "?";
	static const char *units[] = { "B", "KB", "MB", "GB", "TB" };
	double value = static_cast<double>(bytes);
	int unit = 0;
	while(value >= 1024.0 && unit < 4)
	{
		value /= 1024.0;
		++unit;
	}
	char buf[48];
	std::snprintf(buf, sizeof(buf), unit == 0 ? "%.0f %s" : "%.1f %s", value, units[unit]);
	return buf;
}

std::string humanDuration(int64_t seconds)
{
	if(seconds < 0)
		return "?";
	const int64_t h = seconds / 3600;
	const int64_t m = (seconds % 3600) / 60;
	const int64_t s = seconds % 60;
	char buf[48];
	if(h > 0)
		std::snprintf(buf, sizeof(buf), "%lldh%02lldm", static_cast<long long>(h), static_cast<long long>(m));
	else if(m > 0)
		std::snprintf(buf, sizeof(buf), "%lldm%02llds", static_cast<long long>(m), static_cast<long long>(s));
	else
		std::snprintf(buf, sizeof(buf), "%llds", static_cast<long long>(s));
	return buf;
}

int64_t nowUnixSeconds()
{
	return std::chrono::duration_cast<std::chrono::seconds>(
		std::chrono::system_clock::now().time_since_epoch())
		.count();
}

int64_t monotonicMillis()
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::steady_clock::now().time_since_epoch())
		.count();
}

} // namespace orbislink
