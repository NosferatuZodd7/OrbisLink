// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/saves/save_decrypted.h"

#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"
#include "orbislink/saves/save_sfo_params.h"

#include <algorithm>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace orbislink {

namespace {

struct WalkEntry
{
	fs::path relative;
	bool directory = false;
	uint64_t size = 0;
};

bool fail(std::string *error, const std::string &message)
{
	if(error)
		*error = message;
	return false;
}

std::string u8(const fs::path &path)
{
	return path.u8string();
}

// Lists the folder, depth first, without following anything: a link of any
// kind, or anything that is not a plain file or folder, stops the walk.
bool walkFolder(const fs::path &root, const DecryptedSaveLimits &limits, std::vector<WalkEntry> *entries,
	uint64_t *totalBytes, uint64_t *fileCount, std::string *error)
{
	std::error_code ec;
	const auto rootStatus = fs::symlink_status(root, ec);
	if(ec || !fs::is_directory(rootStatus))
		return fail(error, std::string(QT_TRANSLATE_NOOP("Messages", "Not a folder")) + ": " + u8(root));
	uint64_t total = 0, files = 0;
	std::vector<WalkEntry> out;
	fs::recursive_directory_iterator it(root, fs::directory_options::none, ec);
	if(ec)
		return fail(error, std::string(QT_TRANSLATE_NOOP("Messages", "The folder cannot be read")) + ": " + u8(root));
	for(; it != fs::recursive_directory_iterator(); it.increment(ec))
	{
		if(ec)
			return fail(error, std::string(QT_TRANSLATE_NOOP("Messages", "The folder cannot be read")) + ": " + u8(root));
		if(it.depth() >= limits.maxDepth)
			return fail(error, QT_TRANSLATE_NOOP("Messages", "The save folder is nested too deep."));
		const fs::path path = it->path();
		const auto status = fs::symlink_status(path, ec);
		if(ec)
			return fail(error, std::string(QT_TRANSLATE_NOOP("Messages", "A file cannot be read")) + ": " + u8(path));
		WalkEntry entry;
		entry.relative = path.lexically_relative(root);
		if(fs::is_symlink(status))
			return fail(error, std::string(QT_TRANSLATE_NOOP("Messages", "The save folder holds a link, which "
				"OrbisLink does not follow")) + ": " + u8(entry.relative));
		if(fs::is_directory(status))
			entry.directory = true;
		else if(fs::is_regular_file(status))
		{
			entry.size = fs::file_size(path, ec);
			if(ec)
				return fail(error, std::string(QT_TRANSLATE_NOOP("Messages", "A file cannot be read")) + ": " + u8(path));
			total += entry.size;
			++files;
			if(files > limits.maxFiles)
				return fail(error, QT_TRANSLATE_NOOP("Messages", "The save folder holds too many files."));
			if(total > limits.maxTotalBytes)
				return fail(error, QT_TRANSLATE_NOOP("Messages", "The save folder is larger than a save can be."));
		}
		else
			return fail(error, std::string(QT_TRANSLATE_NOOP("Messages", "The save folder holds something that is "
				"not a file")) + ": " + u8(entry.relative));
		out.push_back(std::move(entry));
	}
	if(entries)
		*entries = std::move(out);
	if(totalBytes)
		*totalBytes = total;
	if(fileCount)
		*fileCount = files;
	return true;
}

bool readSmallFile(const fs::path &path, uint64_t maxBytes, std::vector<uint8_t> *data)
{
	std::error_code ec;
	const auto status = fs::symlink_status(path, ec);
	if(ec || !fs::is_regular_file(status))
		return false;
	const uint64_t size = fs::file_size(path, ec);
	if(ec || size > maxBytes)
		return false;
	std::ifstream in(path, std::ios::binary);
	if(!in)
		return false;
	std::vector<uint8_t> out(static_cast<size_t>(size));
	if(size > 0 && !in.read(reinterpret_cast<char *>(out.data()), static_cast<std::streamsize>(size)))
		return false;
	*data = std::move(out);
	return true;
}

bool writeWholeFile(const fs::path &path, const std::vector<uint8_t> &data)
{
	std::ofstream out(path, std::ios::binary | std::ios::trunc);
	if(!out)
		return false;
	out.write(reinterpret_cast<const char *>(data.data()), static_cast<std::streamsize>(data.size()));
	out.close();
	return static_cast<bool>(out);
}

bool isRegular(const fs::path &path)
{
	std::error_code ec;
	return fs::is_regular_file(fs::symlink_status(path, ec)) && !ec;
}

// Whether `inner` is `outer` or lies inside it, comparing normalised paths.
bool insideOrSame(const fs::path &inner, const fs::path &outer)
{
	auto i = inner.begin();
	for(auto o = outer.begin(); o != outer.end(); ++o, ++i)
	{
		if(o->empty())
			continue;
		if(i == inner.end() || *i != *o)
			return false;
	}
	return true;
}

// A hidden working folder beside `destination`, unique.
fs::path workingFolderFor(const fs::path &destination)
{
	const fs::path parent = destination.parent_path();
	return parent / fs::u8path("." + destination.filename().u8string() + ".orbislink-" + randomToken(6) + ".partial");
}

// The copy itself, into `target` (made here). The caller removes `target`
// when this fails.
bool copyTree(const fs::path &source, const fs::path &target, const std::vector<WalkEntry> &entries,
	const DecryptedSaveLimits &limits, std::string *error)
{
	std::error_code ec;
	if(!fs::create_directory(target, ec) || ec)
		return fail(error, std::string(QT_TRANSLATE_NOOP("Messages", "Could not create the folder")) + ": " + u8(target));
	for(const WalkEntry &entry : entries)
	{
		if(limits.cancel && limits.cancel())
			return fail(error, QT_TRANSLATE_NOOP("Messages", "Operation cancelled."));
		const fs::path to = target / entry.relative;
		if(entry.directory)
		{
			fs::create_directory(to, ec);
			if(ec)
				return fail(error, std::string(QT_TRANSLATE_NOOP("Messages", "Could not create the folder")) + ": "
					+ u8(to));
			continue;
		}
		const fs::path from = source / entry.relative;
		// Checked again just before: a file swapped for a link since the walk
		// is not followed.
		if(!isRegular(from))
			return fail(error, std::string(QT_TRANSLATE_NOOP("Messages", "A file changed during the copy")) + ": "
				+ u8(entry.relative));
		if(!fs::copy_file(from, to, fs::copy_options::none, ec) || ec)
			return fail(error, std::string(QT_TRANSLATE_NOOP("Messages", "Could not copy the file")) + ": "
				+ u8(entry.relative));
		const uint64_t copied = fs::file_size(to, ec);
		if(ec || copied != entry.size)
			return fail(error, std::string(QT_TRANSLATE_NOOP("Messages", "A file changed during the copy")) + ": "
				+ u8(entry.relative));
	}
	return true;
}

// Checks the destination can be made: it does not exist, its parent does,
// and it is not inside the source (a copy into itself).
bool checkDestination(const fs::path &source, const fs::path &destination, std::string *error)
{
	std::error_code ec;
	if(destination.empty() || destination.filename().empty())
		return fail(error, QT_TRANSLATE_NOOP("Messages", "No destination folder given."));
	if(fs::exists(fs::symlink_status(destination, ec)))
		return fail(error, std::string(QT_TRANSLATE_NOOP("Messages", "The destination already exists")) + ": "
			+ u8(destination));
	const fs::path parent = destination.parent_path();
	if(!fs::is_directory(parent.empty() ? fs::path(".") : parent, ec))
		return fail(error, std::string(QT_TRANSLATE_NOOP("Messages", "The destination's folder does not exist")) + ": "
			+ u8(parent));
	const fs::path realSource = fs::weakly_canonical(source, ec);
	const fs::path realDestination = fs::weakly_canonical(destination, ec);
	if(!ec && insideOrSame(realDestination, realSource))
		return fail(error, QT_TRANSLATE_NOOP("Messages", "A save cannot be copied into itself."));
	return true;
}

// Duplicates into a working folder and leaves it there; the caller renames
// it into place or removes it.
bool duplicateToWorking(const fs::path &source, const fs::path &destination, const DecryptedSaveLimits &limits,
	fs::path *working, std::string *error)
{
	if(!checkDestination(source, destination, error))
		return false;
	std::vector<WalkEntry> entries;
	if(!walkFolder(source, limits, &entries, nullptr, nullptr, error))
		return false;
	if(!isRegular(source / "sce_sys" / "param.sfo"))
		return fail(error, QT_TRANSLATE_NOOP("Messages", "Not a decrypted save: sce_sys/param.sfo is missing."));
	*working = workingFolderFor(destination);
	if(!copyTree(source, *working, entries, limits, error))
	{
		std::error_code ignored;
		fs::remove_all(*working, ignored);
		return false;
	}
	return true;
}

bool moveIntoPlace(const fs::path &working, const fs::path &destination, std::string *error)
{
	std::error_code ec;
	// Checked again: something may have appeared there during the copy.
	if(fs::exists(fs::symlink_status(destination, ec)))
	{
		fs::remove_all(working, ec);
		return fail(error, std::string(QT_TRANSLATE_NOOP("Messages", "The destination already exists")) + ": "
			+ u8(destination));
	}
	fs::rename(working, destination, ec);
	if(ec)
	{
		std::error_code ignored;
		fs::remove_all(working, ignored);
		return fail(error, std::string(QT_TRANSLATE_NOOP("Messages", "Could not put the copy in place")) + ": "
			+ u8(destination));
	}
	return true;
}

} // namespace

bool inspectDecryptedSave(const std::string &folder, DecryptedSaveInfo *info, std::string *error,
	const DecryptedSaveLimits &limits)
{
	const fs::path root = fs::u8path(folder);
	DecryptedSaveInfo out;
	out.folder = folder;
	if(!walkFolder(root, limits, nullptr, &out.totalBytes, &out.fileCount, error))
		return false;

	const fs::path sys = root / "sce_sys";
	std::vector<uint8_t> sfoData;
	out.hasParamSfo = isRegular(sys / "param.sfo");
	if(!out.hasParamSfo)
		return fail(error, QT_TRANSLATE_NOOP("Messages", "Not a decrypted save: sce_sys/param.sfo is missing."));
	if(!readSmallFile(sys / "param.sfo", limits.maxParamSfoBytes, &sfoData))
		return fail(error, QT_TRANSLATE_NOOP("Messages", "The save's param.sfo cannot be read."));
	SfoEditor sfo;
	std::string sfoError;
	if(!sfo.load(sfoData, &sfoError))
		return fail(error, std::string(QT_TRANSLATE_NOOP("Messages", "The save's param.sfo cannot be read")) + ": "
			+ sfoError);

	out.hasKeystone = isRegular(sys / "keystone");
	out.hasIcon = isRegular(sys / "icon0.png");
	out.hasChivesJson = isRegular(root / "chives.json");
	if(!out.hasKeystone)
		out.notes.push_back(QT_TRANSLATE_NOOP("Messages", "No sce_sys/keystone: the console may refuse the save "
			"once it is encrypted again."));
	if(!out.hasIcon)
		out.notes.push_back(QT_TRANSLATE_NOOP("Messages", "No sce_sys/icon0.png."));

	sfo.getString("TITLE_ID", &out.titleId);
	sfo.getString("MAINTITLE", &out.mainTitle);
	sfo.getString("SUBTITLE", &out.subTitle);
	sfo.getString("DETAIL", &out.detail);
	sfo.getString("SAVEDATA_DIRECTORY", &out.saveDirectory);
	out.accountFormat = sfo.accountIdFormat();
	sfo.getAccountId(&out.accountIdHex);
	if(out.accountIdHex.empty())
		out.notes.push_back(QT_TRANSLATE_NOOP("Messages", "param.sfo has no readable ACCOUNT_ID."));

	SavePlatformInputs inputs;
	inputs.titleId = out.titleId;
	inputs.paramSfo = sfoData;
	inputs.hasChivesJson = out.hasChivesJson;
	out.platform = SavePlatformDetector::detect(inputs);

	if(info)
		*info = std::move(out);
	return true;
}

bool duplicateDecryptedSave(const std::string &source, const std::string &destination, std::string *error,
	const DecryptedSaveLimits &limits)
{
	fs::path working;
	if(!duplicateToWorking(fs::u8path(source), fs::u8path(destination), limits, &working, error))
		return false;
	return moveIntoPlace(working, fs::u8path(destination), error);
}

OfflineResignResult resignDecryptedSaveCopy(const std::string &source, const std::string &destination,
	const OfflineResignRequest &request, const DecryptedSaveLimits &limits)
{
	OfflineResignResult result;
	auto failed = [&](const std::string &message) {
		result.ok = false;
		result.error = message;
		return result;
	};

	// The request first: nothing is copied for a request that cannot work.
	std::vector<uint8_t> accountBytes;
	if(!sfoAccountHexToBytes(request.accountIdHex, &accountBytes))
		return failed(QT_TRANSLATE_NOOP("Messages", "Not an Account ID: 16 hexadecimal digits are needed."));
	if(std::all_of(accountBytes.begin(), accountBytes.end(), [](uint8_t b) { return b == 0; }))
		return failed(QT_TRANSLATE_NOOP("Messages", "The Account ID 0000000000000000 belongs to no one."));

	const fs::path sourcePath = fs::u8path(source);
	const fs::path destinationPath = fs::u8path(destination);
	std::vector<uint8_t> original;
	if(!readSmallFile(sourcePath / "sce_sys" / "param.sfo", limits.maxParamSfoBytes, &original))
		return failed(QT_TRANSLATE_NOOP("Messages", "Not a decrypted save: sce_sys/param.sfo is missing."));

	// The new param.sfo, worked out before anything is written.
	SfoEditor sfo;
	std::string error;
	if(!sfo.load(original, &error))
		return failed(std::string(QT_TRANSLATE_NOOP("Messages", "The save's param.sfo cannot be read")) + ": " + error);
	sfo.getAccountId(&result.accountIdBefore);
	if(!sfo.setAccountId(request.accountIdHex, &error))
		return failed(std::string(QT_TRANSLATE_NOOP("Messages", "The Account ID cannot be written")) + ": " + error);
	result.changed.push_back("ACCOUNT_ID");
	// Bytes allowed to change: ACCOUNT_ID's value, and the PARAMS ranges asked for.
	std::vector<std::pair<size_t, size_t>> allowed;
	allowed.push_back({ sfo.field("ACCOUNT_ID")->valueOffset, 8 });
	const SfoField *params = sfo.field("PARAMS");
	if(request.userId != 0)
	{
		if(!patchSaveParamsUserId(sfo, request.userId, &error))
			return failed(std::string(QT_TRANSLATE_NOOP("Messages", "The user id cannot be written")) + ": " + error);
		allowed.push_back({ params->valueOffset + 0x04, 4 });
		result.changed.push_back("PARAMS.user_id");
	}
	if(request.setPsid)
	{
		if(!patchSaveParamsPsid(sfo, request.psid, &error))
			return failed(std::string(QT_TRANSLATE_NOOP("Messages", "The console id cannot be written")) + ": " + error);
		allowed.push_back({ params->valueOffset + 0x08, 32 });
		result.changed.push_back("PARAMS.psid_hmac");
	}
	if(request.copyTitleId)
	{
		if(!patchSaveParamsTitleCopy(sfo, &error))
			return failed(std::string(QT_TRANSLATE_NOOP("Messages", "The title id cannot be written")) + ": " + error);
		allowed.push_back({ params->valueOffset + 0x3C, 16 });
		result.changed.push_back("PARAMS.title_id_2");
	}
	const std::vector<uint8_t> patched = sfo.data();

	fs::path working;
	if(!duplicateToWorking(sourcePath, destinationPath, limits, &working, &error))
		return failed(error);
	auto abandon = [&](const std::string &message) {
		std::error_code ignored;
		fs::remove_all(working, ignored);
		return failed(message);
	};
	const fs::path copySfo = working / "sce_sys" / "param.sfo";
	// The copied param.sfo must still be the one the patch was made from.
	std::vector<uint8_t> copied;
	if(!readSmallFile(copySfo, limits.maxParamSfoBytes, &copied) || copied != original)
		return abandon(QT_TRANSLATE_NOOP("Messages", "The save's param.sfo changed during the copy."));
	if(!writeWholeFile(copySfo, patched))
		return abandon(QT_TRANSLATE_NOOP("Messages", "Could not write the copy's param.sfo."));

	// Read back and check: the new owner is there, the size is the same, and
	// no byte outside the allowed ranges moved.
	std::vector<uint8_t> reread;
	SfoEditor check;
	std::string account;
	if(!readSmallFile(copySfo, limits.maxParamSfoBytes, &reread) || !check.load(reread, &error)
		|| !check.getAccountId(&account))
		return abandon(QT_TRANSLATE_NOOP("Messages", "The copy's param.sfo did not read back."));
	if(reread.size() != original.size() || account != toLower(request.accountIdHex))
		return abandon(QT_TRANSLATE_NOOP("Messages", "The copy's param.sfo did not read back as written."));
	for(size_t i = 0; i < reread.size(); ++i)
	{
		if(reread[i] == original[i])
			continue;
		const bool inside = std::any_of(allowed.begin(), allowed.end(),
			[i](const std::pair<size_t, size_t> &range) { return i >= range.first && i < range.first + range.second; });
		if(!inside)
			return abandon(QT_TRANSLATE_NOOP("Messages", "The copy's param.sfo changed in an unexpected place."));
	}

	if(!moveIntoPlace(working, destinationPath, &error))
		return failed(error);
	result.ok = true;
	result.folder = destination;
	result.accountIdAfter = account;
	result.message = QT_TRANSLATE_NOOP("Messages", "Metadata re-signed on a decrypted save; it still has to be "
		"encrypted by a console to be used.");
	return result;
}

} // namespace orbislink
