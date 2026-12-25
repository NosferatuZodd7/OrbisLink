// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Installing a homebrew app from the catalog on a jailbroken PS5: its ZIP
// holds the app folder (<TITLEID>/ with eboot.bin and sce_sys/), which goes to
// a folder ShadowMountPlus scans (/data/homebrew by default); ShadowMountPlus
// then adds it to the home screen by itself. No package is built: the
// folder is the install.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace orbislink {
struct FtpEntry;
}

namespace orbislink::store {

// What the installer needs from the console: its FTP.
// A transfer under way: bytes so far and in all. Returning false cancels.
using Transfer = std::function<bool(int64_t done, int64_t total)>;

class StoreRemote
{
public:
	virtual ~StoreRemote() = default;
	// False when the console did not answer, or has no such folder.
	virtual bool list(const std::string &dir, std::vector<FtpEntry> *entries, std::string *error) = 0;
	virtual bool download(const std::string &remote, const std::string &local, std::string *error) = 0;
	// Cancelled through `progress`, it fails with the error "cancelled".
	virtual bool upload(const std::string &local, const std::string &remote, std::string *error,
		const Transfer &progress) = 0;
	virtual bool makeDirectory(const std::string &dir) = 0;
	virtual bool rename(const std::string &from, const std::string &to, std::string *error) = 0;
	virtual bool removeFile(const std::string &path, std::string *error) = 0;
	// FtpClient's: only when `full` may what is in a listed folder be deleted.
	virtual bool removeFolderOrLink(const std::string &path, std::string *error, bool *full, bool emptied) = 0;
	// Whether a listed folder with something in it is a real one, not a link
	// or a mounted folder: only then may what is in it be moved.
	virtual bool isRealFolder(const std::string &path) = 0;
	// False when the server does not do SITE CHMOD.
	virtual bool chmod(const std::string &path, const std::string &mode, std::string *error) = 0;
};

// What an install did beyond putting the app in place.
struct InstallReport
{
	// False when the console's FTP could not set permissions: the app may
	// not start (CE-107750-0) until its folder is set to 777 by hand.
	bool permissionsSet = true;
	bool replaced = false; // an earlier copy
	// The user's files moved on into the new folder, by their path in it, and
	// those left behind, by where they are on the console.
	std::vector<std::string> carried;
	std::vector<std::string> left;
	// Every copy of this app in previousRoot(), by name.
	std::vector<std::string> earlierCopies;
};

struct InstalledApp
{
	std::string titleId;
	std::string contentVersion; // from its sce_sys/param.json, "" if unknown
	std::string folder;
};

// The app a ZIP holds, from its sce_sys/param.json.
struct ArchiveApp
{
	std::string titleId;
	std::string name;
	std::string contentVersion;
};

// Reads it without unpacking the rest (`scratchDir` holds param.json for a
// moment); false when the archive holds no app folder.
bool readArchiveApp(const std::string &zipPath, const std::string &scratchDir, ArchiveApp *out, std::string *error);

class StoreInstaller
{
public:
	// The stage ("unpack", "finish") and how far, in bytes of the app's
	// files sent to the console (total 0 when the stage has none).
	// Returning false cancels.
	using Progress = std::function<bool(const std::string &stage, uint64_t done, uint64_t total)>;

	explicit StoreInstaller(std::string installRoot = "/data/homebrew");
	const std::string &installRoot() const { return installRoot_; }

	// The apps in the install folder, with their content version.
	std::vector<InstalledApp> installed(StoreRemote &remote, const std::string &scratchDir, std::string *error);

	// Puts the app folder from the ZIP in place: unpacked into a staging
	// folder outside what ShadowMountPlus scans, opened to everyone (the
	// console starts an app only with permissions 777), then moved in. The
	// copy it replaces is kept in /data/orbislink/previous/<TITLEID>-<n>, and no
	// update deletes one; what the user put in it (what the new archive does
	// not have: games, saves, settings) moves on into the new folder, as
	// copying the new version over the old one would keep it. An update cut
	// halfway leaves <TITLEID>-moving-<n>, and the next one goes on with it.
	// Nothing in place changes before the end, nor at all when what is there
	// changed meanwhile.
	bool install(StoreRemote &remote, const std::string &zipPath, const std::string &titleId,
		const std::string &scratchDir, const Progress &progress, std::string *error,
		InstallReport *report = nullptr);

	// Takes the app out of the install folder. Nothing in it is deleted, as it
	// may be the user's: it goes to `kept`, in removedRoot() ("" when the app
	// was not there).
	bool uninstall(StoreRemote &remote, const std::string &titleId, std::string *kept, std::string *error);

	static std::string stagingRoot() { return "/data/orbislink/staging"; }
	static std::string previousRoot() { return "/data/orbislink/previous"; }
	static std::string removedRoot() { return "/data/orbislink/removed"; }

private:
	std::string installRoot_;
};

// Removes a folder on the console and all inside it. Stopped inside it, the
// error says first whether anything went; `some` is that, for a folder in it.
bool removeRemoteTree(StoreRemote &remote, const std::string &path, std::string *error, bool *some = nullptr);

} // namespace orbislink::store
