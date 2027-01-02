// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/payloads/payload_catalog.h"

#include "orbislink/common/json.h"
#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/payloads/payload_layout.h"
#include "orbislink/update/sha256.h"
#include "orbislink/update/version.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <optional>
#include <regex>
#include <thread>

namespace orbislink {
namespace payloads {

namespace {

// Nor a name Windows gives to a device ("nul.elf") or to another file ("a.elf:b", "a.elf.").
bool plainFileName(const std::string &name)
{
	static const std::regex device("^(con|prn|aux|nul|com[0-9]|lpt[0-9]) *(\\..*)?$", std::regex::icase);
	return !name.empty() && name.find_first_of("/\\:") == std::string::npos && name.back() != '.'
		&& std::none_of(name.begin(), name.end(), [](unsigned char c) { return c < 0x20 || c == 0x7F; })
		&& !std::regex_match(name, device);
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

// 64 hex digits, lower-cased; "" for anything else.
std::string hexSha256(const std::string &text)
{
	const std::string hex = toLower(text);
	return hex.size() == 64 && hex.find_first_not_of("0123456789abcdef") == std::string::npos ? hex : std::string();
}

std::string extensionOf(const std::string &file)
{
	const size_t dot = file.rfind('.');
	return dot == std::string::npos ? std::string() : toLower(file.substr(dot));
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
		p.checksum = hexSha256(trim(item["checksum"].toString()));
		if(p.name.empty() || !plainFileName(p.filename) || p.url.rfind("https://", 0) != 0 || p.checksum.empty())
			continue;
		p.source = item["source"].toString();
		p.sourceDirect = item["source_direct"].toString();
		p.description = item["description"].toString();
		p.lastUpdate = item["last_update"].toString();
		p.version = item["version"].toString();
		p.category = item["category"].toString();
		if(p.category.empty())
			p.category = "Uncategorized";
		p.picture = hexSha256(item["icon_key"].toString());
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

bool authorHasIt(const CatalogPayload &payload)
{
	return payload.sourceDirect.rfind("https://", 0) == 0 && payload.sourceDirect != payload.url && !payload.checksum.empty()
		&& extensionOf(payload.sourceDirect) == extensionOf(payload.filename);
}

HttpResponse downloadPayload(const CatalogPayload &payload, const Fetch &fetch, std::string *why)
{
	if(authorHasIt(payload))
	{
		const HttpResponse reply = fetch(payload.sourceDirect);
		if(reply.cancelled)
			return reply;
		const bool read = reply.transportOk && reply.status == 200;
		std::string differs;
		if(read && matchesChecksum(payload, reply.body, &differs))
		{
			logInfo("Payloads: " + payload.filename + " downloaded from its author's, " + payload.sourceDirect + ".");
			return reply;
		}
		logWarning("Payloads: " + payload.filename + " is taken from the list's mirror, not from " + payload.sourceDirect + ": "
			+ (read ? differs : reply.transportOk ? "HTTP " + std::to_string(reply.status) : reply.error) + ".");
	}
	HttpResponse reply = fetch(payload.url);
	if(!reply.transportOk || reply.status != 200 || reply.body.empty())
		return reply;
	if(matchesChecksum(payload, reply.body, why))
		logInfo("Payloads: " + payload.filename + " downloaded from " + payload.url + ".");
	else
		reply.body.clear();
	return reply;
}

std::map<std::string, std::string> picturesOf(const std::string &iconsJson, const std::vector<std::string> &keys)
{
	std::map<std::string, std::string> pictures;
	if(iconsJson.size() > kMaxIcons)
		return pictures;
	const Json root = Json::parse(iconsJson);
	const Json &icons = root["icons"];
	for(const std::string &key : keys)
	{
		const std::string uri = icons[key].toString();
		for(const std::string start : { "data:image/png;base64,", "data:image/jpeg;base64,", "data:image/svg+xml;base64," })
			if(uri.compare(0, start.size(), start) == 0 && uri.size() - start.size() <= (kMaxPicture + 2) / 3 * 4)
				pictures[key] = uri.substr(start.size());
	}
	return pictures;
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

std::string versionInName(const std::string &payload, const std::string &fileName)
{
	size_t at = payload.size() + 1;
	if(fileName.size() <= at || toLower(fileName.substr(0, payload.size())) != toLower(payload)
		|| (fileName[at - 1] != '_' && fileName[at - 1] != '-'))
		return std::string();
	// "nexHEN-PS5_v1.60.elf"
	if(const std::string kind = toLower(fileName.substr(at, 4)); kind == "ps5_" || kind == "ps5-")
		at += 4;
	const size_t digit = fileName[at] == 'v' || fileName[at] == 'V' ? at + 1 : at;
	const size_t dot = fileName.rfind('.');
	return dot != std::string::npos && dot > digit && std::isdigit(static_cast<unsigned char>(fileName[digit]))
		? fileName.substr(at, dot - at) : std::string();
}

bool isFileOf(const CatalogPayload &payload, const std::string &fileName)
{
	const std::string file = toLower(fileName);
	std::string key = payloadKey(fileName);
	std::replace(key.begin(), key.end(), '_', '-'); // "nexHEN_PS5.elf"
	if(file == toLower(payload.filename) || (!payload.releaseFile.empty() && key == payloadKey(payload.releaseFile)))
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
		if(line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '@')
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
		if(!line.empty() && (line[0] == '#' || line[0] == ';' || line[0] == '@'))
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

// The payload in a release: the .elf whose name begins as `start`; with no `start`, the .elf named after the tool,
// else the .bin ("etaHEN-2.5B.bin"), else its first .elf ("kstuff.elf").
const Json *elfAsset(const OfficialTool &tool, const Json &release, const std::string &start)
{
	const Json *best = nullptr;
	int bestRank = 3;
	for(const Json &asset : release["assets"].items())
	{
		const std::string name = toLower(asset["name"].toString());
		const std::string ext = extensionOf(name);
		const bool named = name.rfind(toLower(start.empty() ? tool.name : start), 0) == 0;
		const int rank = name.find("debug") != std::string::npos ? 3
			: ext == ".elf" ? (named ? 0 : start.empty() ? 2 : 3) : ext == ".bin" && named && start.empty() ? 1 : 3;
		if(rank < bestRank)
		{
			best = &asset;
			bestRank = rank;
		}
	}
	return best;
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

// A tag as a version: no surrounding space, no leading "v", any case.
std::string versionOfTag(const std::string &tag)
{
	std::string version = toLower(trim(tag));
	if(!version.empty() && version.front() == 'v')
		version.erase(0, 1);
	return version;
}

} // namespace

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
	const Json *asset = release.isObject() ? elfAsset(tool, release, tool.file) : nullptr;
	if(!asset)
	{
		if(error)
			*error = std::string("the release has no ") + (*tool.file ? tool.file : "payload (.elf or .bin)");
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
	payload.newestFirmware = *tool.file14 && elfAsset(tool, release, tool.file14) ? 0x1360 : tool.newestFirmware;
	payload.oldestFirmware = tool.oldestFirmware;
	payload.picture = pictureKey(tool);
	payload.lastUpdate = release["published_at"].toString().substr(0, 10);
	const std::string inFile = tool.versionInFile ? versionInName(tool.name, file) : std::string();
	std::string version = inFile.empty() ? tag : inFile;
	if(!version.empty() && (version.front() == 'v' || version.front() == 'V'))
		version.erase(0, 1);
	payload.version = version;
	payload.category = "Jailbreak";
	payload.checksum = checksum;
	payload.origin = tool.repository;
	payload.licence = tool.licence;
	payload.tag = tag;
	if(tool.renamed)
	{
		payload.filename = payload.name + "_" + tag + ".elf";
		if(payloadKey(file) != "kstuff") // any of them may be called that
			payload.releaseFile = file;
	}
	*out = payload;
	return true;
}

std::string pictureKey(const OfficialTool &tool)
{
	return *tool.picture ? sha256Hex(tool.picture) : std::string();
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

namespace {

// "https://github.com/<owner>/<repository>" and the tag, from the address of a file of a release there.
bool releaseOfFile(const std::string &url, std::string *repository, std::string *tag)
{
	static const std::string site = "https://github.com/", mark = "/releases/download/";
	const size_t at = url.find(mark);
	if(url.compare(0, site.size(), site) != 0 || at == std::string::npos)
		return false;
	const size_t end = url.find('/', at + mark.size());
	*repository = url.substr(0, at);
	*tag = url.substr(at + mark.size(), end - at - mark.size());
	return end != std::string::npos && std::count(repository->begin(), repository->end(), '/') == 4;
}

// A release file's name without the version in it, to know it again in the next one.
std::string nameWithoutVersion(const std::string &file, const std::string &tag)
{
	std::string name = toLower(file);
	const std::string version = versionOfTag(tag);
	const size_t at = version.empty() ? std::string::npos : name.rfind(version);
	return at == std::string::npos ? name : name.erase(at, version.size());
}

// Digits of any length as numbers: "010" is 10, and "48007192576" does not overflow.
int orderOfNumbers(std::string a, std::string b)
{
	a.erase(0, a.find_first_not_of('0'));
	b.erase(0, b.find_first_not_of('0'));
	const int order = a.size() != b.size() ? (a.size() < b.size() ? -1 : 1) : a.compare(b);
	return (order > 0) - (order < 0);
}

// What follows a version's numbers: "beta13b" is the word "beta", 13 and "b"; "-sdk-src" has neither word nor number.
struct VersionTail
{
	std::string word, number, more;
	explicit VersionTail(const std::string &text)
	{
		more = text.substr(std::min(text.size(), text.find_first_not_of("-._ ")));
		for(const std::string name : { "alpha", "beta", "rc", "pre", "dev" })
			if(more.compare(0, name.size(), name) == 0)
			{
				word = name;
				const size_t at = more.find_first_not_of("-._", name.size());
				const size_t end = more.find_first_not_of("0123456789", at);
				number = at == std::string::npos ? std::string() : more.substr(at, end - at);
				more = end == std::string::npos ? std::string() : more.substr(end);
				break;
			}
		// "beta-3f2a9c": a commit, not a number.
		if(more.size() > 1 && std::isalnum(static_cast<unsigned char>(more[0])))
			number.clear();
	}
};

std::optional<int> orderOfTails(const std::string &a, const std::string &b)
{
	if(a == b)
		return 0;
	const VersionTail x(a), y(b);
	if(a.empty() && !y.word.empty())
		return 1; // the release after its betas
	if(b.empty() && !x.word.empty())
		return -1;
	const auto stage = [](const std::string &word) { return word == "alpha" || word == "beta" || word == "rc"; };
	if(x.word != y.word && stage(x.word) && stage(y.word))
		return x.word < y.word ? -1 : 1; // they come in the alphabet's order
	if(x.word != y.word || x.number.empty() != y.number.empty())
		return std::nullopt;
	if(const int order = orderOfNumbers(x.number, y.number))
		return order;
	const auto letter = [](const std::string &text) { return text.size() == 1 && text[0] >= 'a' && text[0] <= 'z'; };
	if(letter(x.more) && letter(y.more) && x.more != y.more)
		return x.more < y.more ? -1 : 1;
	return std::nullopt;
}

} // namespace

std::optional<int> versionOrder(const std::string &a, const std::string &b)
{
	std::string x = versionOfTag(a), y = versionOfTag(b);
	if(x == y)
		return 0;
	// The number at the start of `text`, taken off it with the dot before the next one.
	const auto next = [](std::string *text) {
		const std::string number = text->substr(0, text->find_first_not_of("0123456789"));
		text->erase(0, number.size());
		if(!number.empty() && text->size() > 1 && (*text)[0] == '.' && std::isdigit(static_cast<unsigned char>((*text)[1])))
			text->erase(0, 1);
		return number;
	};
	std::string m = next(&x), n = next(&y);
	if(m.empty() || n.empty())
		return std::nullopt;
	int order = 0;
	for(; !m.empty() || !n.empty(); m = next(&x), n = next(&y))
	{
		if(order)
			continue;
		// "1.05" is before "1.1" to some and after it to others.
		const bool padded = (m.size() > 1 && m[0] == '0') || (n.size() > 1 && n[0] == '0');
		if(padded && m.size() != n.size())
			return std::nullopt;
		order = orderOfNumbers(m, n);
	}
	const std::optional<int> tails = orderOfTails(x, y);
	if(!order)
		return tails;
	if(!x.empty() && !y.empty() && tails != 0 && tails != order)
		return std::nullopt;
	return order;
}

bool newerFromAuthor(const CatalogPayload &listed, const std::string &releaseJson, CatalogPayload *out, std::string *why)
{
	std::string repository, listedTag;
	const auto no = [why](const std::string &reason) {
		if(why)
			*why = reason;
		return false;
	};
	if(!releaseOfFile(listed.sourceDirect, &repository, &listedTag))
		return no("its author's address is not known");
	const Json release = Json::parse(releaseJson);
	const std::string tag = release["tag_name"].toString();
	const std::string date = release["published_at"].toString().substr(0, 10);
	const std::optional<int> order = versionOrder(tag, listedTag);
	// An older one is what is left when the one listed was taken down, or is a pre-release.
	if(date.empty() || date < listed.lastUpdate || (order && *order <= 0))
		return no("not newer than the list's");
	if(!order)
		return no("whether it is newer than " + listedTag + " cannot be told");
	const std::string listedFile = listed.sourceDirect.substr(listed.sourceDirect.rfind('/') + 1);
	const Json *file = nullptr;
	for(const Json &asset : release["assets"].items())
		if(nameWithoutVersion(asset["name"].toString(), tag) == nameWithoutVersion(listedFile, listedTag))
		{
			if(file)
				return no("more than one of its files could be it");
			file = &asset;
		}
	if(!file)
		return no("none of its files is named as " + listedFile);
	const std::string name = (*file)["name"].toString();
	// The list's own is unpacked from an archive.
	if(extensionOf(name) != extensionOf(listed.filename))
		return no(name + " is an archive");
	const std::string url = (*file)["browser_download_url"].toString();
	const OfficialTool tool { listed.name.c_str(), repository.c_str(), "", "", "", "", "", "" };
	if(!fromItsRepository(tool, tag, name, url))
		return no(name + " is not at " + repository + "/releases/download/" + tag + "/");
	const std::string digest = (*file)["digest"].toString();
	const std::string checksum = digest.compare(0, 7, "sha256:") == 0 ? hexSha256(digest.substr(7)) : std::string();
	if(checksum.empty())
		return no("GitHub gives no SHA-256 of " + name);
	CatalogPayload newer = listed;
	newer.url = newer.sourceDirect = url;
	newer.version = tag;
	newer.lastUpdate = date;
	newer.checksum = checksum;
	newer.newerThanList = true;
	const size_t at = listed.version.empty() ? std::string::npos : listed.filename.rfind(listed.version);
	if(at != std::string::npos)
		newer.filename.replace(at, listed.version.size(), tag);
	if(barredFromList(newer))
		return no("it is not one OrbisLink offers");
	*out = newer;
	return true;
}

std::string latestReleaseUrl(const CatalogPayload &listed)
{
	std::string repository, tag;
	return releaseOfFile(listed.sourceDirect, &repository, &tag)
		? "https://api.github.com/repos/" + repository.substr(19) + "/releases/latest" : std::string();
}

std::vector<std::string> takeNewerFromAuthors(std::vector<CatalogPayload> *list, const AskAuthor &ask, bool *allAsked,
	const std::vector<CatalogPayload> &before)
{
	// Where to begin: with the first one left out, or a slow GitHub would always leave the same ones out. One that is
	// not answered even as the first gives its turn to the next.
	static size_t from = 0;
	const size_t count = list->size();
	std::vector<std::string> notTaken(count);
	std::vector<char> answered(count, false);
	std::atomic<size_t> next { 0 };
	std::atomic<bool> stop { false }; // GitHub is out of reach, or asks to be left alone
	const auto refused = [&stop](const HttpResponse &reply) {
		stop = true;
		logInfo("Payloads: GitHub did not say the latest releases ("
			+ (reply.transportOk ? "HTTP " + std::to_string(reply.status) : reply.error) + ").");
	};
	// One that is no longer there says nothing of the others; any other answer is GitHub not saying.
	const auto gone = [](const HttpResponse &reply) {
		return reply.transportOk && (reply.status == 404 || reply.status == 410 || reply.status == 451);
	};
	const auto work = [&]() {
		for(size_t n = next++; n < count && !stop; n = next++)
		{
			const size_t i = (from + n) % count;
			answered[i] = true;
			CatalogPayload &payload = (*list)[i];
			std::string repository, listedTag;
			if(!releaseOfFile(payload.sourceDirect, &repository, &listedTag))
				continue;
			// Its page of the latest release is sent on to ".../releases/tag/<tag>".
			const HttpResponse latest = ask(repository + "/releases/latest", false);
			if(gone(latest))
				continue;
			if(!latest.transportOk || latest.redirect.rfind("https://github.com/", 0) != 0)
			{
				answered[i] = false;
				refused(latest);
				break;
			}
			static const std::string mark = "/releases/tag/";
			const size_t at = latest.redirect.find(mark);
			if(at == std::string::npos)
			{
				logInfo("Payloads: " + payload.name + "'s latest release is not known: " + repository + " sends to "
					+ latest.redirect + ".");
				continue;
			}
			const std::string tag = latest.redirect.substr(at + mark.size());
			if(versionOrder(tag, listedTag).value_or(1) <= 0)
				continue;
			const HttpResponse release = ask(latestReleaseUrl(payload), true);
			if(!gone(release) && (!release.transportOk || release.status != 200))
			{
				answered[i] = false;
				refused(release);
				break;
			}
			std::string why = "GitHub's API: HTTP " + std::to_string(release.status);
			CatalogPayload newer;
			if(release.status == 200 && newerFromAuthor(payload, release.body, &newer, &why))
			{
				payload = newer;
				why = "taken from its author's release, SHA-256 known";
			}
			else if(why != "not newer than the list's")
				notTaken[i] = payload.name + " " + tag + " (" + payload.version + ")";
			logInfo("Payloads: " + payload.name + " " + tag + " is not in the list yet: " + why + ".");
		}
	};
	std::vector<std::thread> workers;
	for(int i = 0; i < 4; ++i)
		workers.emplace_back(work);
	for(std::thread &worker : workers)
		worker.join();
	if(allAsked)
		*allAsked = !stop;
	// Kept only where GitHub said nothing: elsewhere the author may have taken that release down.
	std::vector<CatalogPayload> kept = *list;
	keepNewer(&kept, before);
	size_t reached = count;
	for(size_t n = 0; n < count; ++n)
	{
		const size_t i = (from + n) % count;
		if(answered[i])
			continue;
		reached = std::min(reached, std::max<size_t>(n, 1));
		(*list)[i] = kept[i];
	}
	from += reached;
	notTaken.erase(std::remove(notTaken.begin(), notTaken.end(), std::string()), notTaken.end());
	return notTaken;
}

std::string keptAnswersText(const KeptAnswers &kept)
{
	Json all = Json::makeObject();
	for(const auto &answer : kept)
	{
		Json one = Json::makeObject();
		one.set("at", Json::fromInt(answer.second.at));
		one.set("body", Json::fromString(answer.second.body));
		all.set(answer.first, one);
	}
	return all.dump() + "\n";
}

KeptAnswers readKeptAnswers(const std::string &text)
{
	KeptAnswers kept;
	const Json all = Json::parse(text);
	for(const auto &answer : all.members())
		if(const std::string body = answer.second["body"].toString(); !body.empty())
			kept[answer.first] = { body, answer.second["at"].toInt() };
	return kept;
}

HttpResponse AuthorAsker::operator()(const std::string &url, bool followRedirects)
{
	static const std::string api = "https://api.github.com/repos/", page = "https://github.com/", mark = "/releases/tag/";
	if(!followRedirects)
	{
		const HttpResponse reply = ask_(url, false);
		if(const size_t at = reply.redirect.find(mark); reply.transportOk && at != std::string::npos)
		{
			std::lock_guard<std::mutex> lock(mutex_);
			tags_[url] = reply.redirect.substr(at + mark.size());
		}
		return reply;
	}
	HttpResponse had; // kept, and not known to be of another tag
	int64_t age = -1;
	bool sameTag = false;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		const auto kept = kept_.find(url);
		const auto tag = url.rfind(api, 0) == 0 ? tags_.find(page + url.substr(api.size())) : tags_.end();
		if(kept != kept_.end())
		{
			sameTag = tag != tags_.end() && Json::parse(kept->second.body)["tag_name"].toString() == tag->second;
			if(sameTag || tag == tags_.end())
			{
				had.transportOk = true;
				had.status = 200;
				had.body = kept->second.body;
				age = now_ - kept->second.at;
			}
		}
	}
	if(age >= 0 && age < 3600)
		return had;
	const HttpResponse reply = ask_(url, true);
	const bool gone = reply.transportOk && (reply.status == 404 || reply.status == 410 || reply.status == 451);
	std::lock_guard<std::mutex> lock(mutex_);
	if(reply.transportOk && reply.status == 200 && reply.body.size() <= (1u << 20))
		kept_[url] = { reply.body, now_ };
	else if(gone)
		kept_.erase(url);
	else if(sameTag)
		return had;
	return reply;
}

std::string AuthorAsker::keptBody(const std::string &url) const
{
	std::lock_guard<std::mutex> lock(mutex_);
	const auto kept = kept_.find(url);
	return kept == kept_.end() ? std::string() : kept->second.body;
}

KeptAnswers AuthorAsker::kept() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	KeptAnswers recent;
	for(const auto &answer : kept_)
		if(now_ - answer.second.at < 30 * 24 * 3600)
			recent.insert(answer);
	return recent;
}

void keepNewer(std::vector<CatalogPayload> *list, const std::vector<CatalogPayload> &before)
{
	for(CatalogPayload &payload : *list)
		for(const CatalogPayload &had : before)
			if(had.newerThanList && had.name == payload.name && had.source == payload.source
				&& versionOrder(had.version, payload.version) == 1)
				payload = had;
}

void pinOnFirstUse(std::map<std::string, std::map<std::string, std::string>> *pins, const CatalogPayload &payload)
{
	if(!payload.origin.empty() && !payload.tag.empty() && payload.checksum.size() == 64)
		(*pins)[payload.name].emplace(payload.tag, payload.checksum);
}

bool fetchAgreed(const std::string &agreedTag, bool autoUpdate, const std::string &tag)
{
	return !agreedTag.empty() && (agreedTag == tag || (autoUpdate && compareVersions(tag, agreedTag) >= 0));
}

} // namespace payloads
} // namespace orbislink
