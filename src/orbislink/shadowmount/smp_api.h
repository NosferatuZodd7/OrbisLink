// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// ShadowMountPlus's HTTP API as this app uses it: what it sends, what it
// reads back and which actions a game offers. Interoperation by protocol
// only, from its published API documents (docs/SHADOWMOUNT.md); none of its
// code is used. Replies are read tolerantly: its OpenAPI file is known to
// be stricter than its real answers, so unknown fields are ignored and only
// what this app uses is checked.

#include "orbislink/common/json.h"

#include <cstdint>
#include <string>
#include <vector>

namespace orbislink::smp {

constexpr uint16_t kDefaultPort = 10101;
// Its settings file (its README, "Files"; the same in 1.7 and 1.7beta1).
constexpr const char *kConfigPath = "/data/shadowmount/config.ini";
// What it mounts as a game (its README, "Image formats").
constexpr const char *kImageExtensions[] = { ".ffpkg", ".exfat", ".ffpfs", ".ffpfsc" };
bool isImageName(const std::string &name);

// Ports that never get an HTTP request, whatever its settings say: every
// port below 1024, and those of the other services a jailbroken console
// runs: payload loaders (9020, 9021, 9025, 9026, 9090, 50000), command IPC
// (9028, 9030), shell (2323), debugger (2159), kernel logs (3232, 9081), FTP
// (1337, 2121), web server (8080), RPC (8000) and package installers (9090,
// 12800).
bool portRefused(uint16_t port);

struct ApiConfig
{
	bool enabled = true;     // on unless the file turns it off
	std::string bindAddress; // "" when the file does not set it
	uint16_t port = kDefaultPort;
	bool portSet = false;
};
// The three API values of its config.ini, from 1.7's [api] section
// (enabled, bind_address, port) or 1.7beta1's flat keys (api_enabled,
// api_bind_address, api_port). Nothing else is kept, and `ini` is
// overwritten before this returns: the file holds SMB passwords in plain text.
ApiConfig readApiConfig(std::string &ini);

struct Version
{
	int apiVersion = 0;
	std::string version; // shown, never compared: builds report `git describe` text
	std::vector<std::string> capabilities;
	bool has(const std::string &capability) const;
};

struct Game
{
	std::string titleId, name, version, platform, sourceType, path;
	bool mounted = false;
	bool installedPkg = false;
	// SMP's own per-game permissions; false when its reply has no such flag.
	bool canUninstall = false;
	bool canManageSource = false;
	// Its reply carries those flags at all (1.7 does, 1.7beta1 does not).
	bool flagsSent = false;
};

struct Destination
{
	std::string path, filesystem;
	int64_t availableBytes = -1;
	bool readOnly = false;
};

struct Settings
{
	bool apiEnabled = false;
	bool lanAccess = false;
	bool autoRemove = false;
	int64_t autoRemoveDelaySeconds = 0;
	std::vector<std::string> scanPaths;
};

struct Job
{
	int64_t id = 0;
	std::string operation, state, titleId, titleName, destination;
	bool active = false;
	bool cancellable = false;
	double percent = 0;
	int64_t processedBytes = 0, totalBytes = 0;
	int resultStatus = 0;
	std::string resultError, resultReason;
};

// Why a file of this name and size cannot be sent to `destination`: a
// FAT32 drive (`msdosfs`) holds files under 4 GiB, and a name has at most
// 255 bytes there, an image's with the ".orbislink-part" it goes up under.
enum class UploadRefusal { None, NameTooLong, TooLargeForFat32 };
UploadRefusal uploadRefusal(const Destination &destination, const std::string &name, int64_t size);

// Each false or empty when the reply is not what the route answers.
bool parseVersion(const Json &reply, Version *version);
std::vector<Game> parseGames(const Json &reply);
// Local drives only: an SMB share (remote, or not under /data/, /mnt/usb
// or /mnt/ext) is left out, and no destination's `source` is kept.
std::vector<Destination> parseDestinations(const Json &storage);
Settings parseSettings(const Json &reply);
bool parseJob(const Json &reply, Job *job);
// The paths of the images it lists (/api/v1/images).
std::vector<std::string> parseImagePaths(const Json &reply);
bool jobFinished(const std::string &state);
// The original is being deleted: the move can no longer be undone.
bool jobDeleting(const std::string &state);

enum class Action { Mount, Unmount, Uninstall, Move };
// Whether `game` offers `action` now: "" when it does, otherwise why not
// (English, marked for translation, to follow "Can't move: "). Only the API
// version, its capability and SMP's own flag for that game decide: a flag
// the reply lacks means no, and the reason then says it was not given.
std::string whyNot(const Version &version, const Game &game, Action action, bool jobRunning, bool haveDestinations);

// Request bodies; "" when an argument is not acceptable.
std::string titleBody(const std::string &titleId);
std::string moveBody(const std::string &titleId, const std::string &destination);
std::string jobBody(int64_t id);
std::string scanBody(); // resets its retry counters, as the app's other callers do

// A sentence for a refusal it explains with `error_reason` (1.7) or its
// HTTP status; "" when neither says more than its own `error` text.
std::string refusalText(long httpStatus, const std::string &reason);

// A console-supplied string as shown: at most 1 KiB, cut on a character.
std::string shortText(const std::string &text);

} // namespace orbislink::smp
