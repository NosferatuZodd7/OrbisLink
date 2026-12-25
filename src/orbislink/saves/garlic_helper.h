// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/common/json.h"
#include "orbislink/saves/stored_zip.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace orbislink {

// GarlicTransfer's local save helper (garlic-local-worker.elf, GPL-3.0, by
// earthonion): a payload for a jailbroken PS5 that decrypts, encrypts and
// re-signs saves with the console's own save services. OrbisLink does not
// ship it: it is downloaded when the user agrees, from the exact commit
// below, and used only when its size and SHA-256 are these.
namespace garlic {

constexpr const char *kHelperName = "garlic-local-worker.elf";
constexpr const char *kHelperLicense = "GPL-3.0";
constexpr const char *kHelperSource = "https://github.com/earthonion/GarlicTransfer";
constexpr const char *kHelperCommit = "44126f8eb4167804335894c8558e6e6302daed0f";
constexpr const char *kHelperUrl = "https://raw.githubusercontent.com/earthonion/GarlicTransfer/"
								   "44126f8eb4167804335894c8558e6e6302daed0f/poc/local_worker/garlic-local-worker.elf";
constexpr int64_t kHelperSize = 230672;
constexpr const char *kHelperSha256 = "16afabc222e24362ec47b95560c6b39c2bd242285cb6a662ecd57c91a5e6efac";

// Where it listens once running (one job per connection), and the PS5 ELF
// loader it is sent to.
constexpr uint16_t kHelperPort = 9023;
constexpr uint16_t kLoaderPort = 9021;
constexpr const char *kProtocol = "garlic-local-v1";

// Whether the file is that helper, byte for byte.
bool helperFileValid(const std::string &path);
// Whether these bytes are that helper: its size and SHA-256.
bool helperBytesValid(const std::vector<uint8_t> &bytes);
// Reads the file once into `bytes` and checks that copy: true only when
// it is the helper. What is sent to the console is then that same copy.
bool readHelperBytes(const std::string &path, std::vector<uint8_t> *bytes);
// Downloads it to `destination` (through a temporary file) and keeps it only
// when it is that file. `cancel` returning true stops it.
bool downloadHelper(const std::string &destination, const std::function<bool()> &cancel, std::string *error);

// "16 hex digits in param.sfo's order": the Account ID as the save stores
// it (its 8 bytes little-endian), lower-case. The helper writes it into the
// save's param.sfo byte for byte.
bool validAccountHex(const std::string &hex);
// A fresh job id: a random UUID, lower-case, 8-4-4-4-12.
std::string newJobId();

// The helper's greeting.
struct Hello
{
	std::string protocol;
	std::string platform;
	std::string instanceId;
	std::vector<std::string> capabilities;
};

struct ClientOptions
{
	int connectTimeoutMs = 3000;
	// The longest wait for the next byte from the console. The helper waits
	// 120 s for each of ours; the work between two of its messages (copying
	// and mounting a big save) can take a while.
	int ioTimeoutMs = 5 * 60 * 1000;
	// Polled often while waiting: true stops the job (the connection
	// closes; the helper cleans up its own folder).
	std::function<bool()> cancel;
	// The helper's log lines: level ("INFO", "WARNING", "ERROR") and text.
	std::function<void(const std::string &level, const std::string &message)> onLog;
	// Bytes sent of the archive, then bytes received of the result.
	std::function<void(bool sending, uint64_t done, uint64_t total)> onTransfer;
	// The most a result archive may be: the console is not trusted to stop.
	uint64_t maxResultBytes = 2ull * 1024 * 1024 * 1024;
	// The most a JSON message may be.
	uint32_t maxMessageBytes = 64 * 1024;
};

// Connects to the helper and reads its greeting: whether a helper that
// speaks this protocol listens at host:port. The connection then closes
// (the helper goes on to the next).
// `cancel` returning true stops the wait for the greeting.
bool probeHelper(const std::string &host, uint16_t port, int timeoutMs, Hello *hello, std::string *error,
	const std::function<bool()> &cancel = {});

// Makes sure the helper runs on the PS5 at `host`. When nothing greets on
// kHelperPort, the ELF at `elfPath` (checked again first: size and SHA-256)
// goes to the PS5's ELF loader on kLoaderPort, and its greeting is awaited
// for up to `waitMs`. `onLine` gets what the loader prints back.
// `started` says whether it was sent now (false: it was already running).
// `mayChange`: PayloadSender::Options.
bool startHelper(const std::string &host, const std::string &elfPath, int waitMs,
	const std::function<bool(std::string *why)> &mayChange, const std::function<bool()> &cancel,
	const std::function<void(const std::string &line)> &onLine, bool *started, std::string *error);

// One job, from greeting to final status: sends `inputs` as a stored ZIP
// when the helper asks for its files, and writes the archive it sends back
// to `resultZip`. True only when the helper said "done" after a result.
bool runJob(const std::string &host, uint16_t port, const ClientOptions &options, const std::string &operation,
	const Json &params, const std::vector<ZipInput> &inputs, const std::string &resultZip, std::string *error);

// A PS4 save re-signed for another account: its image and key (as the
// vault keeps them, "<dir>" and "<dir>.bin") go to the helper, and what it
// sends back, checked, is written to outImage and outKey. `workDir` holds
// the archive received (removed afterwards).
bool resignPs4Save(const std::string &host, uint16_t port, const ClientOptions &options,
	const std::string &accountHex, const std::string &dir, const std::string &image, const std::string &key,
	const std::string &workDir, const std::string &outImage, const std::string &outKey, std::string *error);

// Every file of `folder`, at any depth, as the helper's archive carries
// them: relative names with '/' between parts ("sce_sys/param.sfo",
// "data/slot1.bin"). Sorted, so the same folder gives the same archive.
// False, with why, for a link, a special file, a name the helper would
// refuse (GarlicTransfer poc/local_worker/src/local_validation.c: unsafe
// parts, a drive letter, a name of 1024 bytes or more with its folder on the
// console) or an empty folder. Empty sub-folders are not carried: a ZIP of
// files only has no entry for them.
bool folderZipInputs(const std::string &folder, std::vector<ZipInput> *inputs, std::string *error);

// The "saveblocks" to ask for when param.sfo has no SAVEDATA_BLOCKS. The
// helper makes an image of saveblocks * 65536 bytes (GarlicTransfer
// poc/local_worker/src/ps5/worker.c:1090-1091, garlic-worker v1.6.6), and
// without the number guesses from the sizes of the files at the top of the
// folder only, at least 32 MiB (worker.c:1092-1106). Here every file
// counts, with 1 MiB to spare for the file system's own blocks, and never
// below the helper's 32 MiB (512 blocks).
int64_t saveBlocksFor(uint64_t totalBytes);

// A decrypted save encrypted by the helper (operation "encrypt"): what
// came back, checked.
struct EncryptedSave
{
	bool ps4 = false;   // a PS4 save: an image and its key; else a PS5 image
	std::string image;  // outDir/<savename>
	std::string key;    // outDir/<savename>.bin; PS4 only
};

// Sends the whole decrypted save `folder` (its sce_sys/param.sfo at the
// archive's root) to the helper with "savename" (the save's folder name on
// the console: param.sfo's SAVEDATA_DIRECTORY), "saveblocks" (when above
// 0) and "account_id" (16 hex digits in param.sfo's order, which the helper
// writes into the save's param.sfo). The helper decides PS4 or PS5 from the
// save's own param.sfo (worker.c:906-917 detect_upload_is_ps4), makes a
// fresh image of that kind and sends back "<savename>" and, for a PS4 save,
// "<savename>.bin" (worker.c:1421-1450). That is checked: a PS4 image's
// first byte is 0x01 and its key a 96-byte "pfsSKKey"; a PS5 image's first
// byte is 0x02 with its key at 0x800; nothing else in the archive. The
// files go to `outDir` (which must exist); `workDir` holds the archive
// received and is emptied afterwards.
bool encryptDecryptedSave(const std::string &host, uint16_t port, const ClientOptions &options,
	const std::string &folder, const std::string &savename, int64_t saveblocks, const std::string &accountHex,
	const std::string &workDir, const std::string &outDir, EncryptedSave *result, std::string *error);

} // namespace garlic
} // namespace orbislink
