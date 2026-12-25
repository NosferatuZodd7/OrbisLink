// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/nova/nova_release.h"

#include "orbislink/common/json.h"
#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/settings/settings_store.h"
#include "orbislink/update/version.h"

#include <nova/protocol/version.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>

namespace orbislink {

namespace {

constexpr const char *kRepository = "https://github.com/NosferatuZodd7/NOVA-HEN";
constexpr const char *kReleasesApi = "https://api.github.com/repos/NosferatuZodd7/NOVA-HEN/releases?per_page=20";
constexpr const char *kManifest = "nova-hen-manifest.json";
constexpr size_t kMaxList = 4u << 20;
constexpr size_t kMaxManifest = 64u << 10;
constexpr int64_t kMaxElf = 64 << 20;

constexpr auto fail = novaSetupFail;

bool knownConsole(const std::string &console)
{
	return console == "ps4" || console == "ps5";
}

// "nova-hen-ps4": its file's name without ".elf", and its name in the pins.
std::string nameFor(const std::string &console)
{
	return "nova-hen-" + console;
}

// For payload_catalog's checks; `name` must outlive it.
payloads::OfficialTool toolFor(const std::string &name)
{
	return { name.c_str(), kRepository, kReleasesApi, kReleasesApi, "GPL-3.0-or-later", "", "", "" };
}

bool isElf(const std::string &bytes)
{
	return bytes.compare(0, 4, "\x7f" "ELF") == 0;
}

const Json &assetOf(const Json &release, const std::string &name)
{
	static const Json none;
	for(const Json &asset : release["assets"].items())
		if(asset["name"].toString() == name)
			return asset;
	return none;
}

// The newest pre-release tagged v<version>-dev.<N> with the manifest and
// `elfName`; null when there is none.
const Json *newestRelease(const Json &list, const std::string &elfName)
{
	static const std::regex tagged("v((0|[1-9][0-9]{0,4})\\.){2}(0|[1-9][0-9]{0,4})-dev\\.(0|[1-9][0-9]{0,8})");
	const Json *best = nullptr;
	for(const Json &release : list.items())
	{
		const std::string tag = release["tag_name"].toString();
		if(release["draft"].toLooseBool(false) || !release["prerelease"].toLooseBool(false)
			|| !std::regex_match(tag, tagged) || assetOf(release, kManifest).isNull()
			|| assetOf(release, elfName).isNull())
			continue;
		if(!best || compareVersions(tag, (*best)["tag_name"].toString()) > 0)
			best = &release;
	}
	return best;
}

// Whether this app speaks the protocol of the NOVA-SDK a NOVA was built with
// ("1.0"): the same major (minors only add, PROTOCOL.md §9).
NovaSetupError protocolError(const std::string &protocol)
{
	static const std::regex shape("([0-9]{1,4})\\.[0-9]{1,4}");
	std::smatch parts;
	if(!std::regex_match(protocol, parts, shape))
		return NovaSetupError::BadRelease;
	const int major = std::stoi(parts[1]);
	return major > nova::protocol::kProtocolMajor ? NovaSetupError::AppTooOld
		: major < nova::protocol::kProtocolMajor  ? NovaSetupError::NovaTooOld
												  : NovaSetupError::None;
}

// What a manifest says of one console's file.
struct ManifestFile
{
	std::string protocol;
	std::string sha256;
	int64_t size = 0;
};

NovaSetupResult readManifest(const std::string &text, const std::string &tag, const std::string &console,
	ManifestFile *file)
{
	const Json manifest = Json::parse(text);
	const Json &schema = manifest["schema"];
	if(schema.type() != Json::Type::Int)
		return fail(NovaSetupError::BadRelease, tag + "'s manifest is not one");
	if(schema.toInt() != 1)
		return fail(NovaSetupError::AppTooOld, tag + "'s manifest is schema " + std::to_string(schema.toInt()));
	if(manifest["name"].toString() != "nova-hen" || manifest["tag"].toString() != tag
		|| !startsWith(tag, "v" + manifest["version"].toString() + "-dev."))
		return fail(NovaSetupError::BadRelease, tag + "'s manifest is another release's");
	// What it says goes to the log only once its shape is known.
	file->protocol = manifest["nova_sdk"]["protocol"].toString();
	const NovaSetupError error = protocolError(file->protocol);
	if(error == NovaSetupError::BadRelease)
		return fail(error, tag + "'s manifest gives no NOVA-SDK protocol version");
	if(error != NovaSetupError::None)
		return fail(error, tag + " speaks protocol \"" + file->protocol + "\"; this app "
			+ std::string(nova::protocol::kProtocolVersion));
	const Json &entry = manifest["files"][console];
	file->sha256 = entry["sha256"].toString();
	file->size = entry["size"].toInt();
	if(entry["name"].toString() != nameFor(console) + ".elf")
		return fail(NovaSetupError::BadRelease, tag + "'s manifest gives the " + console + " another file");
	if(file->sha256.size() != 64 || file->sha256.find_first_not_of("0123456789abcdef") != std::string::npos
		|| file->size < 4 || file->size > kMaxElf)
		return fail(NovaSetupError::BadRelease, tag + "'s manifest gives no size and SHA-256 to check");
	return NovaSetupResult();
}

std::string answerOf(const HttpResponse &reply)
{
	return reply.transportOk ? "HTTP " + std::to_string(reply.status) : reply.error;
}

// The last good file is two files: "<name>-<sha256>.elf" and "<name>.json",
// which names it and is replaced last, in one step. A crash in between
// leaves the old pair.
std::string recordPath(const std::string &console, const std::string &folder)
{
	return joinPath(folder, nameFor(console) + ".json");
}

std::string elfPath(const std::string &console, const std::string &folder, const std::string &sha256)
{
	return joinPath(folder, nameFor(console) + "-" + sha256 + ".elf");
}

std::string readFile(const std::string &path)
{
	std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// False when nothing usable is noted there: none, not this console's, or a
// protocol this app does not speak (kept by another version of it).
bool readRecord(const std::string &console, const std::string &folder, payloads::CatalogPayload *release, int64_t *size)
{
	if(!knownConsole(console))
		return false;
	const Json record = Json::parse(readFile(recordPath(console, folder)));
	release->name = record["name"].toString();
	release->filename = nameFor(console) + ".elf";
	release->origin = kRepository;
	release->tag = record["tag"].toString();
	release->version = record["version"].toString();
	release->checksum = record["sha256"].toString();
	*size = record["size"].toInt();
	return release->name == nameFor(console) && release->checksum.size() == 64
		&& release->checksum.find_first_not_of("0123456789abcdef") == std::string::npos
		&& protocolError(record["protocol"].toString()) == NovaSetupError::None;
}

void keepElf(const std::string &console, const std::string &folder, const payloads::CatalogPayload &release,
	const std::string &protocol, const std::string &elf)
{
	payloads::CatalogPayload old;
	int64_t oldSize = 0;
	readRecord(console, folder, &old, &oldSize);
	Json record = Json::makeObject();
	record.set("name", Json::fromString(release.name));
	record.set("tag", Json::fromString(release.tag));
	record.set("version", Json::fromString(release.version));
	record.set("protocol", Json::fromString(protocol));
	record.set("size", Json::fromInt(static_cast<int64_t>(elf.size())));
	record.set("sha256", Json::fromString(release.checksum));
	SettingsStore::ensureDirectory(folder);
	if(!writeFileReplacing(elfPath(console, folder, release.checksum), elf)
		|| !writeFileReplacing(recordPath(console, folder), record.dump() + "\n"))
	{
		logWarning("Connect NOVA: " + release.tag + " could not be kept on this PC for later.");
		return;
	}
	std::error_code ignored;
	if(old.checksum.size() == 64 && old.checksum != release.checksum)
		std::filesystem::remove(elfPath(console, folder, old.checksum), ignored);
}

// The newest release and what its manifest gives for this console's file, checked: all but the ELF itself.
NovaSetupResult findNewest(const std::string &console, const NovaReleaseDeps &deps, ManifestFile *expected,
	std::string *elfUrl)
{
	if(!knownConsole(console))
		return fail(NovaSetupError::UnknownConsole, "the console's type (PS4 or PS5) is not known");
	const std::string name = nameFor(console);
	const std::string file = name + ".elf";

	const HttpResponse list = deps.download(kReleasesApi, kMaxList);
	if(list.unreachable)
		return fail(NovaSetupError::Unreachable, "GitHub could not be reached: " + list.error);
	if(list.transportOk && (list.status == 403 || list.status == 429))
		return fail(NovaSetupError::RateLimited, "GitHub's rate limit: " + answerOf(list));
	const Json releases = Json::parse(list.body);
	if(!list.transportOk || (list.status != 200 && list.status != 404) || (list.status == 200 && !releases.isArray()))
		return fail(NovaSetupError::Download, "NOVA-HEN's releases: " + answerOf(list));
	const Json *newest = newestRelease(releases, file);
	if(!newest)
		return fail(NovaSetupError::NotPublished, "no NOVA-HEN pre-release has a manifest and " + file);
	const std::string tag = (*newest)["tag_name"].toString();

	payloads::OfficialTool tool = toolFor(name);
	const std::string manifestUrl = assetOf(*newest, kManifest)["browser_download_url"].toString();
	*elfUrl = assetOf(*newest, file)["browser_download_url"].toString();
	if(!payloads::fromItsRepository(tool, tag, kManifest, manifestUrl)
		|| !payloads::fromItsRepository(tool, tag, file, *elfUrl))
		return fail(NovaSetupError::BadRelease, tag + "'s files are not at " + kRepository);
	const HttpResponse manifest = deps.download(manifestUrl, kMaxManifest);
	if(!manifest.transportOk || manifest.status != 200)
		return fail(manifest.tooLarge ? NovaSetupError::BadRelease : NovaSetupError::Download,
			tag + "'s manifest: " + answerOf(manifest));
	NovaSetupResult result = readManifest(manifest.body, tag, console, expected);
	if(!result.ok())
		return result;

	// The manifest's SHA-256 as the pinned one: GitHub's digest of the file,
	// when it gives one, must agree with it.
	const std::string sums = expected->sha256 + "  " + file;
	tool.pinnedTag = tag.c_str();
	tool.pinnedSums = sums.c_str();
	Json only = *newest;
	Json assets = Json::makeArray();
	assets.push(assetOf(*newest, file));
	only.set("assets", assets);
	std::string why;
	if(!payloads::fromRelease(tool, only.dump(), std::string(), &result.release, &why))
		return fail(NovaSetupError::HashMismatch, why);
	if(!payloads::keepsItsPin(deps.pins, result.release, &why))
		return fail(NovaSetupError::ReleaseChanged, why);
	return result;
}

} // namespace

NovaSetupResult novaSetupFail(NovaSetupError error, const std::string &detail)
{
	NovaSetupResult result;
	result.error = error;
	result.detail = detail;
	logWarning("Connect NOVA: " + detail);
	return result;
}

HttpResponse novaDownload(const std::string &url, size_t maxBytes, const std::atomic<bool> *cancel)
{
	// The list is waited for less: with no way to GitHub the kept file is next.
	HttpClient client(url == kReleasesApi ? 15000 : 120000);
	HttpClient::FetchOptions options;
	options.httpsRedirectsOnly = true;
	options.maxBytes = maxBytes;
	options.cancel = cancel;
	return client.fetch(url, options);
}

std::string defaultNovaKeptFolder()
{
	return joinPath(SettingsStore::defaultDirectory(), "nova");
}

NovaSetupResult newestNovaRelease(const std::string &console, const NovaReleaseDeps &deps)
{
	ManifestFile expected;
	std::string elfUrl;
	return findNewest(console, deps, &expected, &elfUrl);
}

NovaSetupResult newestNovaElf(const std::string &console, const NovaReleaseDeps &deps, std::string *elf)
{
	ManifestFile expected;
	std::string elfUrl, why;
	NovaSetupResult result = findNewest(console, deps, &expected, &elfUrl);
	if(!result.ok())
		return result;
	const payloads::CatalogPayload release = result.release;
	const std::string &tag = release.tag;
	const std::string file = nameFor(console) + ".elf";
	if(!payloads::fetchAgreed(deps.agreedTag, deps.autoUpdate, tag))
	{
		result = fail(NovaSetupError::NotAgreed, "the user has not agreed to download " + tag + " yet");
		result.release = release;
		return result;
	}

	const HttpResponse got = deps.download(elfUrl, static_cast<size_t>(expected.size));
	if(got.tooLarge)
		return fail(NovaSetupError::HashMismatch, file + " is longer than its manifest says");
	if(!got.transportOk || got.status != 200)
		return fail(NovaSetupError::Download, file + ": " + answerOf(got));
	if(static_cast<int64_t>(got.body.size()) != expected.size)
		return fail(NovaSetupError::HashMismatch, file + " has " + std::to_string(got.body.size()) + " bytes; its manifest says "
			+ std::to_string(expected.size));
	if(!payloads::matchesChecksum(release, got.body, &why))
		return fail(NovaSetupError::HashMismatch, why);
	if(!isElf(got.body))
		return fail(NovaSetupError::BadRelease, file + " is not an ELF");
	if(deps.keepPin)
		deps.keepPin(release);
	keepElf(console, deps.keptFolder, release, expected.protocol, got.body);
	logInfo("Connect NOVA: " + file + " " + tag + " downloaded and checked, SHA-256 " + release.checksum + ".");
	*elf = got.body;
	return result;
}

std::string keptNovaTag(const std::string &console, const std::string &folder)
{
	payloads::CatalogPayload release;
	int64_t size = 0;
	return readRecord(console, folder, &release, &size) ? release.tag : std::string();
}

bool novaElfKept(const std::string &console, const std::string &folder)
{
	return !keptNovaTag(console, folder).empty();
}

NovaSetupResult keptNovaElf(const std::string &console, const NovaReleaseDeps &deps, std::string *elf)
{
	const std::string &folder = deps.keptFolder;
	NovaSetupResult result;
	int64_t size = 0;
	if(!readRecord(console, folder, &result.release, &size))
		return fail(NovaSetupError::NoKeptFile, "no NOVA file is kept on this PC for this console");
	const std::string path = elfPath(console, folder, result.release.checksum);
	std::string bytes = readFile(path);
	std::string why = "its size or its release changed";
	// The hash pinned for that very tag when it was downloaded: the note beside the file is only a note.
	const auto pins = deps.pins.find(result.release.name);
	const bool pinned = pins != deps.pins.end() && pins->second.count(result.release.tag)
		&& pins->second.at(result.release.tag) == result.release.checksum;
	if(!pinned || static_cast<int64_t>(bytes.size()) != size || !isElf(bytes)
		|| !payloads::matchesChecksum(result.release, bytes, &why))
	{
		// Nothing to go back to: the next Reconnect downloads it again.
		std::error_code ignored;
		std::filesystem::remove(recordPath(console, folder), ignored);
		std::filesystem::remove(path, ignored);
		return fail(NovaSetupError::NoKeptFile, "the NOVA file kept on this PC is not the one downloaded: " + why);
	}
	logInfo("Connect NOVA: " + result.release.filename + " " + result.release.tag + " kept on this PC, SHA-256 "
		+ result.release.checksum + ".");
	result.kept = true;
	*elf = std::move(bytes);
	return result;
}

} // namespace orbislink
