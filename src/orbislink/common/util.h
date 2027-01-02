// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace orbislink {

std::string trim(const std::string &s);
bool iequals(const std::string &a, const std::string &b);
bool startsWith(const std::string &s, const std::string &prefix);
bool endsWith(const std::string &s, const std::string &suffix);
std::string toLower(const std::string &s);
std::string toUpper(std::string s);
std::vector<std::string> split(const std::string &s, char sep, bool keepEmpty = true);
std::string join(const std::vector<std::string> &parts, const std::string &sep);

// Unguessable hexadecimal token for the local HTTP server URLs (§5.3).
std::string randomToken(size_t bytes = 16);

// Writes over a secret before its memory is given back, and empties it.
void wipeText(std::string *text);

// Keeps only safe characters in the name exposed in the URL/FTP.
std::string sanitizeFileName(const std::string &name);
std::string urlEncodePath(const std::string &path);
std::string urlDecode(const std::string &text);

// Decodes UTF-8 into code points. False when it is not UTF-8: a stray or
// missing continuation byte, an overlong form, a surrogate, or a value past
// U+10FFFF.
bool decodeUtf8(const std::string &text, std::vector<uint32_t> *out);
// Characters that do not show but change what a name looks like: C1
// controls, bidirectional overrides and isolates (which turn "gpj.exe"
// around on screen), zero-width spaces and joiners, the byte-order mark and
// the other Unicode format characters.
bool isInvisibleCharacter(uint32_t c);
// Text another program wrote, fit to show: without control characters or those, cut at so many characters; empty when it is not UTF-8.
std::string shownText(const std::string &text, size_t maxCharacters);

std::string baseName(const std::string &path);
std::string fileExtensionLower(const std::string &path);
std::string joinPath(const std::string &a, const std::string &b);
// Normalises an absolute FTP path (resolves "." and "..", removes duplicate slashes).
std::string normalizeRemotePath(const std::string &path);

// Size of a local file in bytes; -1 if it does not exist or cannot be read.
// These three take UTF-8 paths, on Windows too.
int64_t fileSize(const std::string &path);
bool fileExists(const std::string &path);
bool directoryExists(const std::string &path);

// Now, on this PC's clock (strftime's format).
std::string localTimeText(const char *format);

// Writes `content` to a temporary file beside `path`, waits for it to be on the disk, and then
// renames it over `path`, so a crash, a power cut or a full disk never leaves
// the old file cut short: when it fails (false), the old file is still whole.
// It refuses a path readKeptFile found but could not open. `path` is UTF-8.
// `ownerOnly` (secrets): on POSIX the temporary file is created 0600 before a
// byte is written, so no other user can open it at any point; on Windows the
// data folder's own permissions apply.
bool writeFileReplacing(const std::string &path, const std::string &content, bool ownerOnly = false);

// Unreadable: there, but still held (by an antivirus, say) after about 1 s.
enum class FileRead { Ok, NotThere, Unreadable, Damaged };
FileRead readWholeFile(const std::string &path, std::string *text);

// Reads one of the app's own files; `parses` takes the text and says whether
// it is good. A damaged one is moved aside as <name>.damaged-<date time>. One
// that is Unreadable is not written over (writeFileReplacing) until it is read.
FileRead readKeptFile(const std::string &path, const std::function<bool(const std::string &)> &parses);

// What readKeptFile moved aside, or noteCopyUsed says, for the window to tell once.
struct DamagedFile
{
	std::string name;
	std::string keptAs;  // file name only; empty when it was not damaged, but missing or held
	std::string copyDay; // "2026-12-25": the copy used in its place, if any
	bool held = false;   // there, but not read: nothing is saved over it
};
void noteCopyUsed(const std::string &path, const std::string &day, bool held);
std::vector<DamagedFile> takeDamagedFiles();

// The free bytes of the disk `folder` is on; -1 when that is not known. Tests put their own in its place.
extern int64_t (*freeBytesOn)(const std::string &folder);

std::string humanBytes(int64_t bytes);
std::string humanDuration(int64_t seconds);

int64_t nowUnixSeconds();
int64_t monotonicMillis();

} // namespace orbislink
