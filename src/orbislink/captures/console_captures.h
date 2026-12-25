// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/ftp/ftp_client.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace orbislink {

constexpr const char *kCapturesRoot = "/user/av_contents";

struct Capture
{
	std::string path;
	std::string name;
	std::string kind; // "photo" or "video"
	std::string game; // its folder: the game's title ID (or name)
	int64_t size = 0;
	int64_t time = 0; // seconds since the epoch; 0 when not known
};

// Every picture and clip on the console, the newest first. On a PS5 with
// none under /user/av_contents, its users' screenshot folders too (where
// the same tool looks last).
// `error` gets why /user/av_contents itself could not be read.
std::vector<Capture> listCaptures(FtpClient &ftp, bool ps5, std::string *error, const std::atomic<bool> &stop);

} // namespace orbislink
