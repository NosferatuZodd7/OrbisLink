// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/payloads/payload_catalog.h"

#include "orbislink/common/json.h"
#include "orbislink/common/util.h"
#include "orbislink/payloads/payload_layout.h"
#include "orbislink/update/sha256.h"

#include <algorithm>
#include <cctype>

namespace orbislink {
namespace payloads {

namespace {

bool plainFileName(const std::string &name)
{
	return !name.empty() && name.find('/') == std::string::npos && name.find('\\') == std::string::npos
		&& name != "." && name != "..";
}

// Lower case, letters and digits only: "Titan.Core" and "TITAN-CORE" are
// both "titancore", "BD-JB" is "bdjb".
std::string squashed(const std::string &text)
{
	std::string out;
	for(const char c : text)
		if(std::isalnum(static_cast<unsigned char>(c)))
			out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return out;
}

// Whether `word` is in `text` with no letter or digit either side of it.
bool hasWord(const std::string &text, const std::string &word)
{
	const auto alnum = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; };
	for(size_t at = text.find(word); at != std::string::npos; at = text.find(word, at + 1))
	{
		const size_t end = at + word.size();
		if((at == 0 || !alnum(text[at - 1])) && (end == text.size() || !alnum(text[end])))
			return true;
	}
	return false;
}

} // namespace

bool barredFromList(const CatalogPayload &payload)
{
	// Small on purpose, and anywhere in the text, joined or not
	// ("PS5Relapse", "kstuff2"): an entry renamed past them is still
	// checked by its file and addresses.
	static const char *const barred[] = {
		"kstuff", "titancore", "etahen", "byepervisor", "fakelib", "backpork", "hyperhen",
		"relapse", "y2jb", "pppwn", "psfree", "umtx", "bdjb", "webkitautoloader",
		"ps5linuxloader", "pswloader",
	};
	for(const std::string &field : { payload.name, payload.filename, payload.url, payload.source, payload.sourceDirect })
	{
		const std::string text = squashed(field);
		for(const char *word : barred)
			if(text.find(word) != std::string::npos)
				return true;
		// Short enough to be part of another word ("collapse"): whole only.
		if(hasWord(toLower(field), "lapse"))
			return true;
	}
	return false;
}

std::vector<CatalogPayload> parseCatalog(const std::string &json, std::string *error)
{
	std::vector<CatalogPayload> list;
	std::string why;
	const Json root = Json::parse(json, &why);
	const Json &items = root.isObject() && root.contains("payloads") ? root["payloads"] : root;
	if(!items.isArray())
	{
		if(error)
			*error = why.empty() ? "not a list of payloads" : why;
		return list;
	}
	for(const Json &item : items.items())
	{
		CatalogPayload p;
		p.name = trim(item["name"].toString());
		p.filename = trim(item["filename"].toString());
		p.url = trim(item["url"].toString());
		if(p.name.empty() || !plainFileName(p.filename) || p.url.rfind("https://", 0) != 0)
			continue;
		p.source = item["source"].toString();
		p.sourceDirect = item["source_direct"].toString();
		p.description = item["description"].toString();
		p.lastUpdate = item["last_update"].toString();
		p.version = item["version"].toString();
		p.category = item["category"].toString();
		if(p.category.empty())
			p.category = "Uncategorized";
		p.checksum = toLower(trim(item["checksum"].toString()));
		if(!barredFromList(p))
			list.push_back(p);
	}
	return list;
}

std::string pageOf(const CatalogPayload &payload)
{
	static const char *const unlinked[] = { "elfldr", "websrv", "shsrv", "pldmgr" };
	for(const char *name : unlinked)
		if(hasWord(toLower(payload.name), name) || hasWord(toLower(payload.source), name))
			return std::string();
	return payload.source;
}

std::string detailsJson(const CatalogPayload &p, const std::string &downloadedAt)
{
	Json details = Json::makeObject();
	details.set("name", Json::fromString(p.name));
	details.set("filename", Json::fromString(p.filename));
	details.set("url", Json::fromString(p.url));
	details.set("source", Json::fromString(p.source));
	details.set("source_direct", Json::fromString(p.sourceDirect));
	details.set("description", Json::fromString(p.description));
	details.set("last_update", Json::fromString(p.lastUpdate));
	details.set("version", Json::fromString(p.version));
	details.set("checksum", Json::fromString(p.checksum));
	details.set("category", Json::fromString(p.category));
	details.set("downloaded_at", Json::fromString(downloadedAt));
	details.set("install_source", Json::fromString("repository"));
	details.set("install_source_detail", Json::fromString("OrbisLink"));
	details.set("source_name", Json::fromString(""));
	return details.dump() + "\n";
}

void readDetails(const std::string &json, std::string *name, std::string *version)
{
	const Json details = Json::parse(json);
	if(name)
		*name = details["name"].toString();
	if(version)
		*version = details["version"].toString();
}

bool isFileOf(const CatalogPayload &payload, const std::string &fileName)
{
	const std::string file = toLower(fileName);
	if(file == toLower(payload.filename))
		return true;
	const std::string name = toLower(payload.name);
	if(file.size() <= name.size() || file.compare(0, name.size(), name) != 0)
		return false;
	// The name, then a version or the extension: "kstuff-lite" is not "kstuff".
	const char next = file[name.size()];
	if(next == '.')
		return true;
	if((next == '_' || next == '-') && file.size() > name.size() + 1)
	{
		const char after = file[name.size() + 1];
		return after == 'v' || std::isdigit(static_cast<unsigned char>(after));
	}
	return false;
}

std::vector<AutoloadStep> autoloadSteps(const std::string &text)
{
	std::vector<AutoloadStep> steps;
	int wait = 0;
	size_t start = 0;
	while(start <= text.size())
	{
		size_t end = text.find('\n', start);
		if(end == std::string::npos)
			end = text.size();
		const std::string line = trim(text.substr(start, end - start));
		start = end + 1;
		if(line.empty() || line[0] == '#' || line[0] == ';')
			continue;
		if(line[0] == '!')
		{
			const std::string digits = line.substr(1);
			if(!digits.empty() && std::all_of(digits.begin(), digits.end(),
					[](char c) { return std::isdigit(static_cast<unsigned char>(c)); }))
				wait += std::stoi(digits.substr(0, 9));
			continue;
		}
		steps.push_back({ line, wait });
		wait = 0;
	}
	return steps;
}

std::string autoloadText(const std::vector<AutoloadStep> &steps, const std::string &previous)
{
	const bool crlf = previous.find("\r\n") != std::string::npos;
	const char *eol = crlf ? "\r\n" : "\n";
	std::string out;
	size_t start = 0;
	while(start < previous.size())
	{
		size_t end = previous.find('\n', start);
		if(end == std::string::npos)
			end = previous.size();
		const std::string line = trim(previous.substr(start, end - start));
		start = end + 1;
		if(!line.empty() && (line[0] == '#' || line[0] == ';'))
			out += line + eol;
	}
	for(const AutoloadStep &step : steps)
	{
		if(step.name.empty())
			continue;
		if(step.delayMs > 0)
			out += "!" + std::to_string(step.delayMs) + eol;
		out += step.name + eol;
	}
	return out;
}

namespace {

// The release itself, or the newest of a list of them (pre-releases are
// left out of "latest").
Json releaseOf(const std::string &json)
{
	Json parsed = Json::parse(json);
	if(parsed.isArray())
		return parsed.items().empty() ? Json() : parsed.items().front();
	return parsed;
}

// The payload in a release: the .elf named after the tool, else the .bin
// ("etaHEN-2.5B.bin"), else its first .elf ("kstuff.elf").
const Json *payloadAsset(const OfficialTool &tool, const Json &release)
{
	const Json *best = nullptr;
	int bestRank = 3;
	for(const Json &asset : release["assets"].items())
	{
		const std::string name = asset["name"].toString();
		const std::string ext = lowerExtension(name);
		const bool named = toLower(name).rfind(toLower(tool.name), 0) == 0;
		const int rank = ext == ".elf" ? (named ? 0 : 2) : ext == ".bin" && named ? 1 : 3;
		if(rank < bestRank)
		{
			best = &asset;
			bestRank = rank;
		}
	}
	return best;
}

const Json *checksumsAsset(const Json &release)
{
	for(const Json &asset : release["assets"].items())
	{
		const std::string name = toLower(asset["name"].toString());
		if(name == "sha256sums" || name == "sha256sums.txt")
			return &asset;
	}
	return nullptr;
}

// 64 hex digits, lower-cased; "" for anything else.
std::string hexSha256(const std::string &text)
{
	const std::string hex = toLower(text);
	return hex.size() == 64 && hex.find_first_not_of("0123456789abcdef") == std::string::npos ? hex : std::string();
}

// The SHA-256 a SHA256SUMS text gives `file` ("<sha256>  <file>" or
// "<sha256> *<file>", one per line); "" when it lists none.
std::string listedSha256(const std::string &sums, const std::string &file)
{
	std::string checksum;
	size_t start = 0;
	while(start < sums.size())
	{
		size_t end = sums.find('\n', start);
		if(end == std::string::npos)
			end = sums.size();
		const std::string line = trim(sums.substr(start, end - start));
		start = end + 1;
		const size_t space = line.find_first_of(" \t");
		if(space != 64 || line.size() <= space)
			continue;
		std::string named = trim(line.substr(space));
		if(!named.empty() && named.front() == '*')
			named.erase(0, 1);
		if(named == file)
			checksum = hexSha256(line.substr(0, 64));
	}
	return checksum;
}

// Whether a release file's address is exactly
// <repository>/releases/download/<tag>/<name>, with nothing in the tag or
// name that a URL reads as another place ("..", "%", "?", "#", slashes).
// Scheme, host, owner and repository in any case (as GitHub reads them);
// the tag and the name exactly.
bool fromItsRepository(const OfficialTool &tool, const std::string &tag, const std::string &name,
	const std::string &url)
{
	const auto plain = [](const std::string &part) {
		return plainFileName(part) && part.find("..") == std::string::npos
			&& part.find_first_of("%?#") == std::string::npos;
	};
	const std::string base = std::string(tool.repository) + "/releases/download/";
	return plain(tag) && plain(name) && url.size() > base.size() && toLower(url.substr(0, base.size())) == toLower(base)
		&& url.substr(base.size()) == tag + "/" + name;
}

// A tag as a version: no surrounding space, no leading "v", any case.
std::string versionOfTag(const std::string &tag)
{
	std::string version = toLower(trim(tag));
	if(!version.empty() && version.front() == 'v')
		version.erase(0, 1);
	return version;
}

} // namespace

std::string checksumsUrl(const OfficialTool &tool, const std::string &releaseJson)
{
	const Json release = releaseOf(releaseJson);
	const Json *sums = release.isObject() ? checksumsAsset(release) : nullptr;
	if(!sums)
		return std::string();
	const std::string url = (*sums)["browser_download_url"].toString();
	return fromItsRepository(tool, release["tag_name"].toString(), (*sums)["name"].toString(), url) ? url
																								   : std::string();
}

bool fromRelease(const OfficialTool &tool, const std::string &releaseJson, const std::string &sha256sums,
	CatalogPayload *out, std::string *error)
{
	const Json release = releaseOf(releaseJson);
	const Json *asset = release.isObject() ? payloadAsset(tool, release) : nullptr;
	if(!asset)
	{
		if(error)
			*error = "the release has no payload (.elf or .bin)";
		return false;
	}
	const std::string file = (*asset)["name"].toString();
	const std::string url = (*asset)["browser_download_url"].toString();
	const std::string tag = release["tag_name"].toString();
	if(!fromItsRepository(tool, tag, file, url))
	{
		if(error)
			*error = file + " is not at " + tool.repository + "/releases/download/" + tag + "/";
		return false;
	}
	// The SHA-256 to check it against: the release's checksums file when it
	// has one, else GitHub's digest of the asset, else a hash pinned here.
	std::string checksum;
	std::string why;
	const Json &digest = (*asset)["digest"];
	const Json *sumsAsset = checksumsAsset(release);
	if(sumsAsset)
	{
		// A release with a checksums file is checked against it, never
		// against GitHub's digest instead: refused when it cannot be read.
		if(!fromItsRepository(tool, tag, (*sumsAsset)["name"].toString(),
			   (*sumsAsset)["browser_download_url"].toString()))
			why = (*sumsAsset)["name"].toString() + " is not at " + tool.repository + "/releases/download/" + tag + "/";
		else if(sha256sums.empty())
			why = "its SHA256SUMS is empty";
		else if((checksum = listedSha256(sha256sums, file)).empty())
			why = "SHA256SUMS does not list " + file;
	}
	else if(!digest.isNull())
	{
		const std::string value = digest.toString();
		checksum = value.compare(0, 7, "sha256:") == 0 ? hexSha256(value.substr(7)) : std::string();
		if(checksum.empty())
			why = "GitHub's digest of " + file + " is not a SHA-256";
	}
	const std::string pin = *tool.pinnedTag && tag == tool.pinnedTag ? listedSha256(tool.pinnedSums, file) : "";
	if(why.empty() && checksum.empty())
	{
		checksum = pin;
		if(checksum.empty())
			why = "release " + tag + " publishes no SHA-256 (no checksums file, no digest) and none is pinned for it";
	}
	else if(why.empty() && !pin.empty() && pin != checksum)
		why = "release " + tag + " gives " + file + " another SHA-256 than the one pinned for it";
	if(!why.empty())
	{
		if(error)
			*error = why;
		return false;
	}
	CatalogPayload payload;
	payload.name = tool.name;
	payload.filename = file;
	payload.url = url;
	payload.source = release["html_url"].toString(std::string(tool.repository) + "/releases");
	payload.sourceDirect = url;
	payload.description = tool.description;
	payload.lastUpdate = release["published_at"].toString().substr(0, 10);
	std::string version = tag;
	if(!version.empty() && (version.front() == 'v' || version.front() == 'V'))
		version.erase(0, 1);
	payload.version = version;
	payload.category = "Jailbreak";
	payload.checksum = checksum;
	payload.origin = tool.repository;
	payload.licence = tool.licence;
	payload.tag = tag;
	*out = payload;
	return true;
}

bool matchesChecksum(const CatalogPayload &payload, const std::string &bytes, std::string *why)
{
	if(payload.checksum.empty() && payload.origin.empty())
		return true;
	const std::string got = sha256Hex(bytes);
	if(got == payload.checksum)
		return true;
	if(why)
		*why = payload.filename + "'s SHA-256 is " + got + "; "
			+ (payload.origin.empty() ? std::string("the list") : "its release at " + payload.origin) + " gives "
			+ (payload.checksum.empty() ? std::string("none") : payload.checksum);
	return false;
}

bool keepsItsPin(const std::map<std::string, std::map<std::string, std::string>> &pins,
	const CatalogPayload &payload, std::string *why)
{
	const auto tool = pins.find(payload.name);
	if(payload.origin.empty() || tool == pins.end())
		return true;
	// Tags that read as the same version ("v1.0", "V1.0", "1.0") are one release.
	for(const auto &kept : tool->second)
	{
		if(versionOfTag(kept.first) != versionOfTag(payload.tag) || kept.second == payload.checksum)
			continue;
		if(why)
			*why = payload.name + " " + payload.tag + ": its release now gives " + payload.filename + " the SHA-256 "
				+ (payload.checksum.empty() ? std::string("none") : payload.checksum) + "; " + kept.second
				+ " was verified when " + kept.first + " was first downloaded";
		return false;
	}
	return true;
}

void pinOnFirstUse(std::map<std::string, std::map<std::string, std::string>> *pins, const CatalogPayload &payload)
{
	if(!payload.origin.empty() && !payload.tag.empty() && payload.checksum.size() == 64)
		(*pins)[payload.name].emplace(payload.tag, payload.checksum);
}

bool fetchAgreed(const std::string &agreedTag, bool autoUpdate, const std::string &tag)
{
	return !agreedTag.empty() && (agreedTag == tag || autoUpdate);
}

} // namespace payloads
} // namespace orbislink
