// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/library/pkg_organizer.h"

#include "orbislink/common/system_folder.h"
#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"
#include "orbislink/pkg/pkg_parts.h"

#include <algorithm>
#include <filesystem>
#include <map>
#include <set>
#include <system_error>

namespace fs = std::filesystem;

namespace orbislink {
namespace library {

namespace {

// How deep the folders of the folder organised are looked in.
constexpr int kMaxDepth = 4;
constexpr size_t kMaxNameBytes = 200;

// In file names, a package's kind in plain words (not translated: a file
// name is the same for everyone).
std::string kindWord(PkgCategory kind)
{
	switch(kind)
	{
		case PkgCategory::Game: return "Game";
		case PkgCategory::Patch:
		case PkgCategory::DeltaPatch: return "Update";
		case PkgCategory::Dlc: return "DLC";
		case PkgCategory::Theme: return "Theme";
		case PkgCategory::Unknown: break;
	}
	return std::string();
}

// "00 - " the game, "01 - " its update, "02 - " its add-ons.
std::string orderPrefix(PkgCategory kind)
{
	switch(kind)
	{
		case PkgCategory::Game: return "00 - ";
		case PkgCategory::Patch:
		case PkgCategory::DeltaPatch: return "01 - ";
		case PkgCategory::Dlc: return "02 - ";
		default: return std::string();
	}
}

void replaceAll(std::string &text, const std::string &from, const std::string &to)
{
	if(from.empty())
		return;
	size_t at = 0;
	while((at = text.find(from, at)) != std::string::npos)
	{
		text.replace(at, from.size(), to);
		at += to.size();
	}
}

// A placeholder left empty leaves its brackets: "[]", "(v)"… go.
std::string tidy(std::string text)
{
	bool changed = true;
	while(changed)
	{
		const std::string before = text;
		for(const char *empty : { "[]", "()", "[v]", "(v)", "[ ]", "( )" })
			replaceAll(text, empty, "");
		replaceAll(text, "  ", " ");
		// "… v" when the version is not known.
		if(text.size() >= 2 && text.compare(text.size() - 2, 2, " v") == 0)
			text.resize(text.size() - 2);
		changed = text != before;
	}
	// No dangling separators at either end.
	auto edge = [](char c) { return c == ' ' || c == '-' || c == '_' || c == '.'; };
	while(!text.empty() && edge(text.front()))
		text.erase(text.begin());
	while(!text.empty() && edge(text.back()))
		text.pop_back();
	return text;
}

bool isPkg(const fs::path &path)
{
	return toLower(path.extension().u8string()) == ".pkg";
}

void collect(const fs::path &dir, int depth, std::vector<fs::path> *found, const std::atomic<bool> *cancel)
{
	std::error_code ec;
	fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
	if(ec)
		return;
	for(; it != fs::directory_iterator(); it.increment(ec))
	{
		if(ec || (cancel && cancel->load()))
			return;
		const fs::directory_entry &entry = *it;
		if(entry.is_symlink(ec))
			continue;
		if(entry.is_directory(ec))
		{
			if(depth < kMaxDepth && !isSystemFolder(entry.path()))
				collect(entry.path(), depth + 1, found, cancel);
		}
		else if(entry.is_regular_file(ec) && isPkg(entry.path()))
		{
			found->push_back(entry.path());
		}
	}
}

// What a name ends with and keeps: "_3.pkg" for a part, ".pkg" for a whole package.
std::string tailOf(const fs::path &file, bool part)
{
	std::string base;
	const std::string name = file.filename().u8string();
	return part && parsePkgPartName(name, &base, nullptr) ? name.substr(base.size()) : ".pkg";
}

// The files of one package, one or its parts, and the ends of their names.
struct Files
{
	std::vector<fs::path> paths;
	std::vector<std::string> tails;
	explicit Files(const OrganizeStep &step)
	{
		for(const std::string &path : step.parts.empty() ? std::vector<std::string> { step.from } : step.parts)
		{
			paths.push_back(fs::u8path(path));
			tails.push_back(tailOf(paths.back(), !step.parts.empty()));
		}
	}
	fs::path at(size_t i, const fs::path &stem) const { return fs::u8path(stem.u8string() + tails[i]); }
};

// Whether another file in the folder of `stem` would be taken for one of its parts.
bool hasOtherParts(const fs::path &stem, const Files &files)
{
	const auto ours = [&files](const fs::path &file) { // not by name: a disk may not tell upper from lower case
		return std::any_of(files.paths.begin(), files.paths.end(), [&file](const fs::path &own) {
			std::error_code none;
			return fs::equivalent(own, file, none);
		});
	};
	std::error_code ec;
	for(fs::directory_iterator it(stem.parent_path(), ec), end; !ec && it != end; it.increment(ec))
	{
		std::string base;
		if(parsePkgPartName(it->path().filename().u8string(), &base, nullptr)
			&& toLower(base) == toLower(stem.filename().u8string())
			&& !ours(it->path()))
			return true;
	}
	return false;
}

// `stem`, or "<stem> (2)", "<stem> (3)"…: the first with which none of the names is in `taken`, nor on the disk
// (but for the file itself). Empty when there is none.
fs::path freeStem(const fs::path &stem, const Files &files, const std::set<std::string> &taken)
{
	const auto usable = [&](const fs::path &candidate) {
		for(size_t i = 0; i < files.paths.size(); ++i)
		{
			const fs::path file = files.at(i, candidate);
			std::error_code ec;
			if(taken.count(toLower(file.u8string())) || (fs::exists(file, ec) && !fs::equivalent(file, files.paths[i], ec)))
				return false;
		}
		return files.paths.size() == 1 || !hasOtherParts(candidate, files);
	};
	if(usable(stem))
		return stem;
	for(int n = 2; n < 1000; ++n)
	{
		const fs::path candidate = fs::u8path(stem.u8string() + " (" + std::to_string(n) + ")");
		if(usable(candidate))
			return candidate;
	}
	return {};
}

// The packages in parts among `files`, taken out of it: those that join go to `packages` and `parts` (by their first
// part), the others to `stay`, with why.
void takeParts(std::vector<fs::path> *files, std::vector<PkgInfo> *packages,
	std::map<std::string, std::vector<std::string>> *parts, std::vector<OrganizeStep> *stay, const PkgInspector &inspector)
{
	std::map<std::pair<std::string, std::string>, std::map<int, fs::path>> groups; // by folder and base
	for(const fs::path &file : *files)
	{
		std::string base;
		int index = -1;
		if(parsePkgPartName(file.filename().u8string(), &base, &index))
			groups[{ file.parent_path().u8string(), base }].emplace(index, file);
	}
	std::set<std::pair<std::string, std::string>> taken;
	for(const auto &[key, group] : groups)
	{
		OrganizeStep step;
		const auto first = group.find(0);
		if(first != group.end())
		{
			// As the library tells them: its first part is smaller than its header says, or (PS5) says no size.
			const PkgInfo head = inspector.inspect(first->second.u8string());
			std::error_code ec;
			const bool whole = head.valid && head.declaredSize > 0 && head.declaredSize <= fs::file_size(first->second, ec);
			if(whole || (group.size() < 2 && head.declaredSize == 0))
				continue;
			const PkgPartSet set = planPkgParts(first->second.u8string());
			if(set.ok)
			{
				packages->push_back(inspectPkgParts(set));
				(*parts)[packages->back().path] = set.parts;
			}
			step.from = first->second.u8string();
			step.title = head.valid ? head.displayTitle() : key.second;
			step.problem = set.error;
		}
		else if(group.count(kPkgContainerPart))
		{
			step.from = group.at(kPkgContainerPart).u8string();
			step.title = key.second;
			step.problem = std::string(QT_TRANSLATE_NOOP("Messages", "A part of the package is missing")) + ": "
				+ key.second + "_0.pkg";
		}
		else
			continue;
		taken.insert(key);
		step.to = step.from;
		if(!step.problem.empty())
			stay->push_back(step);
	}
	files->erase(std::remove_if(files->begin(), files->end(), [&taken](const fs::path &file) {
		std::string base;
		return parsePkgPartName(file.filename().u8string(), &base, nullptr)
			&& taken.count({ file.parent_path().u8string(), base }) != 0;
	}), files->end());
}

} // namespace

const std::vector<std::string> &organizePatterns()
{
	static const std::vector<std::string> patterns = {
		"{TITLE} [{TITLE_ID}] [{CATEGORY}] [v{VERSION}]",
		"{TITLE_ID} - {TITLE} ({CATEGORY} {VERSION})",
		"{TITLE} ({REGION}) v{VERSION}",
		"{CONTENT_ID}",
	};
	return patterns;
}

std::string regionOf(const std::string &contentId)
{
	const std::string prefix = contentId.size() >= 2 ? contentId.substr(0, 2) : std::string();
	if(prefix == "UP")
		return "USA";
	if(prefix == "EP")
		return "EUR";
	if(prefix == "JP")
		return "JPN";
	if(prefix == "HP")
		return "ASIA";
	if(prefix == "KP")
		return "KOR";
	if(prefix == "IP")
		return "INT";
	return std::string();
}

std::string expandPattern(const std::string &pattern, const PkgInfo &info)
{
	std::string text = pattern;
	const std::string version = !info.appVersion.empty() ? info.appVersion : info.version;
	replaceAll(text, "{TITLE}", info.displayTitle());
	replaceAll(text, "{TITLE_ID}", info.titleId);
	replaceAll(text, "{CONTENT_ID}", info.contentId);
	replaceAll(text, "{VERSION}", version);
	replaceAll(text, "{CATEGORY}", kindWord(info.kind));
	replaceAll(text, "{REGION}", regionOf(info.contentId));
	replaceAll(text, "{FIRMWARE}", firmwareText(info.requiredFirmware));
	replaceAll(text, "{TYPE}", info.official ? "Official" : "Fake");
	return tidy(text);
}

std::string safeFileName(const std::string &name)
{
	std::string out;
	out.reserve(name.size());
	for(size_t i = 0; i < name.size(); ++i)
	{
		const unsigned char c = static_cast<unsigned char>(name[i]);
		if(c == ':')
			out += " -";
		else if(c < 0x20 || c == 0x7F || c == '/' || c == '\\' || c == '*' || c == '?' || c == '"' || c == '<'
			|| c == '>' || c == '|')
			out += ' ';
		else
			out += static_cast<char>(c);
	}
	replaceAll(out, "  ", " ");
	replaceAll(out, "  ", " ");
	// Not past the limit, nor in the middle of a character.
	if(out.size() > kMaxNameBytes)
	{
		size_t cut = kMaxNameBytes;
		while(cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80)
			--cut;
		out.resize(cut);
	}
	while(!out.empty() && (out.back() == ' ' || out.back() == '.'))
		out.pop_back();
	while(!out.empty() && out.front() == ' ')
		out.erase(out.begin());
	// Names Windows keeps for devices.
	const std::string lower = toLower(out);
	static const std::set<std::string> reserved = { "con", "prn", "aux", "nul", "com1", "com2", "com3", "com4",
		"com5", "com6", "com7", "com8", "com9", "lpt1", "lpt2", "lpt3", "lpt4", "lpt5", "lpt6", "lpt7", "lpt8",
		"lpt9" };
	if(reserved.count(lower))
		out += "_";
	return out;
}

std::vector<OrganizeStep> planOrganize(const std::string &folder, const OrganizeOptions &options,
	const std::atomic<bool> *cancel)
{
	std::vector<fs::path> files;
	collect(fs::u8path(folder), 0, &files, cancel);
	std::vector<PkgInfo> packages;
	PkgInspector::Options read;
	read.extractIcon = false;
	const PkgInspector inspector(read);
	std::map<std::string, std::vector<std::string>> parts; // by the path of the first
	std::vector<OrganizeStep> plan;
	takeParts(&files, &packages, &parts, &plan, inspector);
	for(const fs::path &file : files)
	{
		if(cancel && cancel->load())
			return {};
		PkgInfo info = inspector.inspect(file.u8string());
		if(info.valid)
			packages.push_back(std::move(info));
	}
	std::sort(packages.begin(), packages.end(), [](const PkgInfo &a, const PkgInfo &b) { return a.path < b.path; });

	// A game's folder is named after the game, which its update says too
	// (an add-on says its own name): the game's, else its update's, else
	// an add-on's.
	std::map<std::string, std::pair<int, std::string>> gameTitles; // title ID → (rank, title)
	for(const PkgInfo &info : packages)
	{
		const int rank = info.kind == PkgCategory::Game ? 0 : info.isPatch ? 1 : 2;
		auto &best = gameTitles[info.titleId];
		if(best.second.empty() || rank < best.first)
			best = { rank, info.displayTitle() };
	}

	const fs::path root = fs::u8path(folder);
	std::map<std::string, std::string> firstOf; // same package → the first file
	std::set<std::string> taken;
	for(const PkgInfo &info : packages)
	{
		OrganizeStep step;
		step.from = info.path;
		step.to = info.path;
		step.title = info.displayTitle();
		if(const auto cut = parts.find(info.path); cut != parts.end())
			step.parts = cut->second;
		const std::string same = info.contentId + "|" + pkgCategoryCode(info.kind) + "|" + info.appVersion
			+ "|" + info.version;
		const auto first = firstOf.find(same);
		if(first != firstOf.end() && !info.contentId.empty())
		{
			step.duplicate = true;
			step.sameAs = first->second;
			plan.push_back(step);
			continue;
		}
		firstOf[same] = info.path;

		const Files of(step);
		const fs::path from = of.paths.front();
		std::string name = safeFileName(expandPattern(options.pattern, info));
		if(name.empty())
		{
			name = from.filename().u8string();
			name.resize(name.size() - of.tails.front().size());
		}
		if(options.installOrder)
			name = orderPrefix(info.kind) + name;
		fs::path dir = from.parent_path();
		if(options.folderPerGame && !info.titleId.empty())
		{
			const std::string game = gameTitles[info.titleId].second;
			dir = root / fs::u8path(safeFileName(game + " (" + info.titleId + ")"));
			std::error_code ec;
			if(fs::equivalent(dir, from.parent_path(), ec)) // it is there already, in another case
				dir = from.parent_path();
		}
		const fs::path wanted = dir / fs::u8path(name);
		// Not over another package's new name, nor over any file there is.
		if(of.at(0, wanted) != from)
			if(const fs::path stem = freeStem(wanted, of, taken); !stem.empty() && of.at(0, stem) != from)
			{
				for(size_t i = 0; i < of.paths.size(); ++i)
					taken.insert(toLower(of.at(i, stem).u8string()));
				step.to = of.at(0, stem).u8string();
			}
		plan.push_back(step);
	}
	std::stable_sort(plan.begin(), plan.end(), [](const OrganizeStep &a, const OrganizeStep &b) { return a.from < b.from; });
	return plan;
}

OrganizeResult applyOrganize(const std::string &folder, const std::vector<OrganizeStep> &plan,
	const std::function<void(int done, int total)> &progress)
{
	OrganizeResult result;
	const fs::path root = fs::u8path(folder);
	int total = 0;
	for(const OrganizeStep &step : plan)
		if(step.changes())
			++total;
	std::set<std::string> taken;
	std::set<fs::path> left; // folders a package left
	int done = 0;
	for(const OrganizeStep &step : plan)
	{
		if(!step.changes())
			continue;
		const Files files(step);
		const fs::path from = files.paths.front();
		if(!step.parts.empty())
			if(const PkgPartSet now = planPkgParts(step.from); !now.ok || now.parts != step.parts)
			{
				result.failed.push_back(from.filename().u8string() + ": " + (now.ok
					? QT_TRANSLATE_NOOP("Messages", "The parts of the package changed since the list was made.") : now.error));
				if(progress)
					progress(++done, total);
				continue;
			}
		const fs::path to = fs::u8path(step.to);
		std::string name = to.filename().u8string();
		name.resize(name.size() - files.tails.front().size());
		std::error_code ec;
		fs::create_directories(to.parent_path(), ec);
		// Taken since the plan was made: the next free name.
		const fs::path stem = freeStem(to.parent_path() / fs::u8path(name), files, taken);
		ec = stem.empty() ? std::make_error_code(std::errc::file_exists) : std::error_code();
		size_t gone = 0;
		for(; !ec && gone < files.paths.size(); ++gone)
		{
			fs::rename(files.paths[gone], files.at(gone, stem), ec);
			if(ec)
				break;
		}
		if(ec)
		{
			std::string why = files.paths[gone].filename().u8string() + ": " + ec.message();
			// The parts already moved go back.
			std::string stuck;
			while(gone > 0)
			{
				--gone;
				const fs::path moved = files.at(gone, stem);
				fs::rename(moved, files.paths[gone], ec);
				if(ec)
					stuck = moved.lexically_relative(root).u8string() + (stuck.empty() ? "" : ", ") + stuck;
			}
			if(stuck.empty())
				result.failed.push_back(why);
			else // first: the interface says only the first one
				result.failed.insert(result.failed.begin(), stuck + ": " + QT_TRANSLATE_NOOP("Messages", "The package now has "
					"two names. These parts kept the new one; give them the old one back to join it. What failed") + ": " + why);
		}
		else
		{
			++result.moved;
			for(size_t i = 0; i < files.paths.size(); ++i)
				taken.insert(toLower(files.at(i, stem).u8string()));
			if(from.parent_path() != stem.parent_path())
				left.insert(from.parent_path());
		}
		if(progress)
			progress(++done, total);
	}
	// The folders moved out of, when nothing is left in them (never the
	// folder organised itself, nor above it).
	for(const fs::path &dir : left)
	{
		fs::path at = dir;
		std::error_code ec;
		while(!at.empty() && at != root && at.u8string().size() > root.u8string().size()
			&& fs::is_directory(at, ec) && fs::is_empty(at, ec))
		{
			fs::remove(at, ec);
			at = at.parent_path();
		}
	}
	return result;
}

} // namespace library
} // namespace orbislink
