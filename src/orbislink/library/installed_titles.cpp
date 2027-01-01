// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/library/installed_titles.h"

#include "orbislink/common/json.h"
#include "orbislink/common/util.h"
#include "orbislink/ftp/ftp_client.h"
#include "orbislink/library/text.h"
#include "orbislink/pkg/sfo_parser.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>

namespace orbislink {
namespace library {

namespace {

bool titleIdLike(const std::string &name)
{
	if(name.size() != 9)
		return false;
	for(size_t i = 0; i < 4; ++i)
		if(!std::isupper(static_cast<unsigned char>(name[i])))
			return false;
	for(size_t i = 4; i < 9; ++i)
		if(!std::isdigit(static_cast<unsigned char>(name[i])))
			return false;
	return true;
}

// A PS5 title ID: PPSA (and the region and test series that go with it).
bool ps5TitleId(const std::string &id)
{
	static const std::set<std::string> prefixes { "PPSA", "ECAS", "ELAS", "ELJM", "ELJS", "PCAS", "PLAS" };
	return id.size() >= 4 && prefixes.count(id.substr(0, 4)) > 0;
}

// Plain letters, digits and dashes: a name every file system takes.
std::string cleanName(const std::string &text)
{
	std::string clean;
	bool dash = false;
	for(char c : text)
	{
		const unsigned char u = static_cast<unsigned char>(c);
		if((std::isalnum(u) && u < 128) || c == '.')
		{
			if(dash && !clean.empty())
				clean += '-';
			clean += c;
			dash = false;
		}
		else
			dash = true;
	}
	if(clean.size() > 60)
		clean.resize(60);
	return clean;
}

// The packages directly in a folder; `whole` is made false when it did not list,
// and `bare` says whether it listed with nothing at all in it.
std::vector<ShelfEntry> packagesIn(FileSource &source, const std::string &dir, bool *whole, bool *bare = nullptr)
{
	std::vector<ShelfEntry> entries;
	std::vector<ShelfEntry> found;
	if(!source.list(dir, &entries, nullptr))
	{
		*whole = false;
		return found;
	}
	if(bare)
		*bare = entries.empty();
	for(const ShelfEntry &entry : entries)
		if(!entry.directory && toLower(fileExtensionLower(entry.name)) == ".pkg")
			found.push_back(entry);
	std::sort(found.begin(), found.end(), [](const ShelfEntry &a, const ShelfEntry &b) { return a.name < b.name; });
	return found;
}

// The names of the folders in a folder.
std::set<std::string> foldersIn(FileSource &source, const std::string &dir, bool *whole = nullptr)
{
	std::vector<ShelfEntry> entries;
	std::set<std::string> names;
	if(source.list(dir, &entries, nullptr))
	{
		for(const ShelfEntry &entry : entries)
			if(entry.directory)
				names.insert(entry.name);
	}
	else if(whole)
		*whole = false;
	return names;
}

// Name, version and category from one of the title's metadata folders;
// its icon too when none was found yet. False when that folder says
// neither name nor version.
bool readMeta(FileSource &source, const std::string &dir, InstalledTitle *title)
{
	std::vector<ShelfEntry> entries;
	if(!source.list(dir, &entries, nullptr))
		return false;
	std::map<std::string, const ShelfEntry *> byName;
	for(const ShelfEntry &entry : entries)
		byName[toLower(entry.name)] = &entry;
	if(byName.count("icon0.png") && title->iconPath.empty())
		title->iconPath = byName["icon0.png"]->path;

	std::vector<uint8_t> bytes;
	if(byName.count("param.sfo") && source.read(byName["param.sfo"]->path, 0, 256 * 1024, &bytes))
	{
		Sfo sfo;
		if(!sfo.parse(bytes))
			return false;
		title->title = trim(sfo.stringValue("TITLE"));
		title->version = trim(sfo.stringValue("APP_VER", sfo.stringValue("VERSION")));
		title->category = trim(sfo.stringValue("CATEGORY"));
		if(title->platform.empty())
			title->platform = "ps4";
		return !title->title.empty() || !title->version.empty();
	}
	if(byName.count("param.json") && source.read(byName["param.json"]->path, 0, 1024 * 1024, &bytes))
	{
		const Json root = Json::parse(std::string(bytes.begin(), bytes.end()));
		if(!root.isObject())
			return false;
		const Json &local = root["localizedParameters"];
		if(local.isObject())
		{
			const std::string language = local["defaultLanguage"].toString("en-US");
			std::string name = local[language]["titleName"].toString();
			if(name.empty())
				for(const auto &pair : local.members())
					if(pair.second.isObject() && !pair.second["titleName"].toString().empty())
					{
						name = pair.second["titleName"].toString();
						break;
					}
			title->title = trim(name);
		}
		// Some homebrew says it at the top.
		if(title->title.empty())
			title->title = trim(root["titleName"].toString());
		title->version = trim(root["contentVersion"].toString());
		title->platform = "ps5";
		return !title->title.empty() || !title->version.empty();
	}
	return false;
}

} // namespace

int64_t InstalledTitle::size() const
{
	int64_t total = 0;
	for(const InstalledPart &part : parts)
		total += part.size;
	return total;
}

bool InstalledTitle::copyable() const
{
	return !parts.empty();
}

std::vector<InstalledTitle> readInstalled(FileSource &source, const std::string &root, const std::atomic<bool> *cancel,
	const std::function<void(const InstalledTitle &)> &found)
{
	auto at = [&](const std::string &relative) {
		return root.empty() ? "/" + relative : source.join(root, relative);
	};
	auto stop = [cancel]() { return cancel && cancel->load(); };

	std::vector<InstalledTitle> titles;
	const std::set<std::string> apps = foldersIn(source, at("user/app"));
	if(apps.empty() || stop())
		return titles;
	// Which have an update or add-ons: one look at each folder, not one per game.
	const std::set<std::string> patched = foldersIn(source, at("user/patch"));
	const std::set<std::string> extended = foldersIn(source, at("user/addcont"));
	// The system keeps each title's param.sfo (param.json on a PS5), its
	// version the update's once one is installed, in its own appmeta —
	// "external/" for the extended storage; /user/appmeta has the pictures.
	const std::string systemMeta = at("system_data/priv/appmeta");
	const std::string externalMeta = source.join(systemMeta, "external");
	bool knows = true, knowsExternal = true;
	const std::set<std::string> inSystem = foldersIn(source, systemMeta, &knows);
	const std::set<std::string> inExternal = foldersIn(source, externalMeta, &knowsExternal);
	// Whether what is in neither is known not to be installed: an empty list may be one that is not let be read.
	knows = knows && !inSystem.empty() && (knowsExternal || !inSystem.count("external"));

	for(const std::string &id : apps)
	{
		if(stop())
			break;
		if(!titleIdLike(id))
			continue;
		InstalledTitle title;
		title.titleId = id;
		title.platform = ps5TitleId(id) ? "ps5" : "";
		bool named = false;
		if(inSystem.count(id))
			named = readMeta(source, source.join(systemMeta, id), &title);
		if(!named && inExternal.count(id))
			named = readMeta(source, source.join(externalMeta, id), &title);
		// The pictures, and the name of what the system's folders do not have.
		InstalledTitle user = title;
		if(readMeta(source, source.join(at("user/appmeta"), id), &user) && !named)
			title = user;
		else
			title.iconPath = user.iconPath;
		if(title.title.empty())
			title.title = id;
		if(title.platform.empty())
			title.platform = "ps4";

		bool app = true, patch = true, addon = true, bare = false;
		for(const ShelfEntry &entry : packagesIn(source, source.join(at("user/app"), id), &app, &bare))
			title.parts.push_back({ "app", entry.path, entry.name, std::string(), entry.size });
		// The folder alone stayed of a game that is gone. One mounted from elsewhere has no package, but is not bare.
		if(bare && knows && !inSystem.count(id) && !inExternal.count(id))
			continue;
		if(patched.count(id))
			for(const ShelfEntry &entry : packagesIn(source, source.join(at("user/patch"), id), &patch))
				title.parts.push_back({ "patch", entry.path, entry.name, std::string(), entry.size });
		if(extended.count(id))
		{
			const std::string dir = source.join(at("user/addcont"), id);
			for(const std::string &label : foldersIn(source, dir, &addon))
			{
				bool whole = true;
				for(const ShelfEntry &entry : packagesIn(source, source.join(dir, label), &whole))
					title.parts.push_back({ "addon", entry.path, entry.name, label, entry.size });
				if(!whole)
					title.unread.insert("addon/" + label);
			}
		}
		for(const auto &[kind, whole] : { std::make_pair("app", app), std::make_pair("patch", patch), std::make_pair("addon", addon) })
			if(!whole)
				title.unread.insert(kind);
		if(found)
			found(title);
		titles.push_back(std::move(title));
	}
	return titles;
}

int compareVersions(const std::string &a, const std::string &b)
{
	size_t i = 0, j = 0;
	while(i < a.size() || j < b.size())
	{
		int64_t x = 0, y = 0; // a long has 32 bits on Windows
		while(i < a.size() && a[i] != '.')
		{
			if(a[i] >= '0' && a[i] <= '9')
				x = x * 10 + (a[i] - '0');
			++i;
		}
		while(j < b.size() && b[j] != '.')
		{
			if(b[j] >= '0' && b[j] <= '9')
				y = y * 10 + (b[j] - '0');
			++j;
		}
		if(x != y)
			return x < y ? -1 : 1;
		++i;
		++j;
	}
	return 0;
}

std::string contentLabel(const std::string &contentId)
{
	// XXYYYY-TITLEID_00-LABEL: the part after the second dash.
	const size_t first = contentId.find('-');
	const size_t second = first == std::string::npos ? std::string::npos : contentId.find('-', first + 1);
	return second == std::string::npos ? std::string() : contentId.substr(second + 1);
}

PendingExtras pendingExtras(const InstalledTitle &title, const std::vector<PcPackage> &packages)
{
	PendingExtras pending;
	const std::string id = upper(title.titleId);
	std::set<std::string> labels;
	// The update installed, by its size: an add-on goes by its label alone
	// (unlockers of one game are often all the same size).
	std::set<int64_t> updateSizes;
	for(const InstalledPart &part : title.parts)
	{
		if(part.kind == "addon")
			labels.insert(upper(part.label));
		if(part.kind == "patch")
			updateSizes.insert(part.size);
	}
	std::set<std::string> offered;
	for(const PcPackage &package : packages)
	{
		if(upper(package.titleId) != id)
			continue;
		if(package.category == "gp")
		{
			// By its size only when a version is missing: another update can be as big.
			if((package.version.empty() || title.version.empty()) && updateSizes.count(package.size))
				continue;
			// Newer than what is installed, and the newest of them.
			if(compareVersions(package.version, title.version) > 0
				&& (pending.update.path.empty() || compareVersions(package.version, pending.update.version) > 0))
				pending.update = package;
		}
		else if(package.category == "ac")
		{
			const std::string label = upper(contentLabel(package.contentId));
			if(label.empty() || labels.count(label) || !offered.insert(label).second)
				continue;
			pending.addons.push_back(package);
		}
	}
	return pending;
}

std::string copyFolderName(const InstalledTitle &title)
{
	const std::string name = cleanName(title.title);
	if(name.empty() || name == title.titleId)
		return title.titleId;
	return name + " [" + title.titleId + "]";
}

std::string copyFileName(const InstalledTitle &title, const InstalledPart &part)
{
	std::string base = cleanName(title.title);
	if(base.empty() || base == title.titleId)
		base = title.titleId;
	else
		base += "_" + title.titleId;
	if(part.kind == "patch")
		return base + "_patch" + (title.version.empty() ? std::string() : "_" + cleanName(title.version)) + ".pkg";
	if(part.kind == "addon")
		return base + "_" + (part.label.empty() ? cleanName(part.name) : cleanName(part.label)) + ".pkg";
	return base + ".pkg";
}

namespace {

// The console's folders, remembering which could not be listed; nothing more is
// asked of one that stopped answering.
class WatchedSource : public FtpSource
{
public:
	using FtpSource::FtpSource;
	bool list(const std::string &dir, std::vector<ShelfEntry> *entries, std::string *error) override
	{
		const bool done = !lost() && FtpSource::list(dir, entries, error);
		if(!done)
			failed.insert(dir);
		return done;
	}
	bool read(const std::string &path, int64_t offset, size_t length, std::vector<uint8_t> *bytes) override
	{
		return !lost() && FtpSource::read(path, offset, length, bytes);
	}
	std::set<std::string> failed;
};

} // namespace

std::shared_ptr<const std::vector<InstalledTitle>> readWholeConsole(FtpClient &ftp, const std::atomic<bool> *cancel,
	int64_t *freeBytes, const std::function<void(const InstalledTitle &)> &found)
{
	WatchedSource source(ftp);
	std::vector<InstalledTitle> titles = readInstalled(source, std::string(), cancel, found);
	if(source.lost() || cancel->load())
		return nullptr;
	// One of its folders did not list: right only where the console has no such folder.
	std::vector<FtpEntry> user;
	for(const char *name : { "app", "patch", "addcont" })
		if(source.failed.count("/user/" + std::string(name))
			&& ((user.empty() && !ftp.list("/user", &user).ok)
				|| std::any_of(user.begin(), user.end(), [name](const FtpEntry &entry) { return entry.name == name; })))
			return nullptr;
	if(!ftp.freeSpace("/user/app", freeBytes))
		*freeBytes = -1;
	return std::make_shared<const std::vector<InstalledTitle>>(std::move(titles));
}

} // namespace library
} // namespace orbislink
