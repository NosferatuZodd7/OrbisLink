// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// ps5upload's converter (phantomptr/ps5upload, GPL-3.0-or-later): a program of
// its own, not part of OrbisLink, downloaded from its author's release when the
// first conversion needs it. It makes PS5 packages and images from game folders and images.

#include "orbislink/common/tr.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace orbislink {

struct ConverterRelease
{
	std::string version;
	std::string url;
	std::string sha256; // nothing else is ever run
	int64_t size = 0;
};

// The versions tried with OrbisLink, for this system, the newest first. One that
// is replaced stays in the list: who has it goes on with it until the newer
// could be downloaded. Empty on a system its author makes none for.
const std::vector<ConverterRelease> &converterReleases();

// Where a version is kept in the converter's own folder.
std::string converterPath(const std::string &folder, const ConverterRelease &release);

// Whether the file there is that version's, to the last byte. Unread: another
// program holds it (waited for a few seconds), which says nothing of what it is.
enum class ConverterFile
{
	Right,
	Other,
	Missing,
	Unread,
};
ConverterFile converterFile(const std::string &path, const ConverterRelease &release);

constexpr const char *kConverterInUse = QT_TRANSLATE_NOOP("Messages",
	"another program on this PC holds its file, an antivirus perhaps; try again in a moment");
constexpr const char *kConverterTaken = QT_TRANSLATE_NOOP("Messages",
	"it was taken away or changed right after it came, perhaps by an antivirus; let it through there, then try again");

// Downloads it to its place, once its SHA-256 is right; the versions before go
// then. `progress` gets the bytes done of all, and stops it by returning false
// (the error is then "cancelled"). What came of a download cut short is kept for
// the next try.
bool fetchConverter(const std::string &folder, const ConverterRelease &release,
	const std::function<bool(int64_t done, int64_t total)> &progress, std::string *error, int silenceSeconds = 20);

} // namespace orbislink
