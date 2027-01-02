// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace orbislink {

// Where the homebrew enablers keep their payloads and plugins on the
// console, and how each one decides what starts by itself:
//
// PS4 (GoldHEN)
//   /data/GoldHEN/payloads   goldhen.bin: GoldHEN itself, loaded at every
//                            boot by the PPPwn loader. Removing it stops the
//                            jailbreak from coming back.
//   /data/payloads           the payload library Payload Guest lists.
//   /data/GoldHEN/plugins    .prx plugins; /data/GoldHEN/plugins.ini says
//                            which load: "[default]" for every game, a title
//                            ID for one, each line "<path>=true|false".
//   Payloads are sent to GoldHEN's BinLoader, port 9090.
//
// PS5 (its enabler, and the autoloader that runs after the exploit)
//   /data/etaHEN/payloads    ELF payloads; /data/etaHEN/plugins plugins.
//                            A file starts with etaHEN when "<name>.auto_start"
//                            sits next to it. Settings: /data/etaHEN/config.ini.
//   /data/OnionHEN           the same two folders and mark, its own config.ini.
//   /data/nexHEN             the same two folders, but it reads no mark: what
//                            starts is in its payloads.ini and plugins.ini,
//                            which its toolbox writes (only read here).
//   /data/ps5_autoloader     ELFs and autoload.txt: one file name per line,
//                            in order, "!<ms>" lines waiting between them.
//   /data/pldmgr/payloads    PLK's Payload Manager (PLDMGR), in slots of its
//                            own: repo/<id>@<hash>/ and local/<key>/, each
//                            with the payload and a meta.json. Its list,
//                            /data/pldmgr/autoload.txt, names slots
//                            ("repo/<id>@<hash>"). It asks other programs not
//                            to write there, so it is only read. Older ones: a
//                            folder per payload, "<file>.json" beside it, the
//                            list the autoloader's format.
//   ELF payloads go to the ELF loader on port 9021.
namespace payloads {

enum class Kind
{
	Ps4,
	Ps5,
};

// How a folder marks the ones that start by themselves.
enum class AutoStart
{
	None,
	Marker,   // "<name>.auto_start" next to the file (etaHEN)
	List,     // listed in a text file (the PS5 autoloader's autoload.txt)
	Ini,      // "[default]" of GoldHEN's plugins.ini
};

struct Folder
{
	std::string id;
	std::string path;
	// The files it is about, lower case with the dot (".elf").
	std::vector<std::string> extensions;
	AutoStart autoStart = AutoStart::None;
	// The text file that decides it (List, Ini).
	std::string configPath;
	// A file in it the jailbreak itself depends on.
	std::string criticalFile;
	// The files sit one level down, a folder each (PLDMGR, before its slots).
	bool nested = false;
	// Whose folder it is, as the app names it; "" for no enabler's.
	std::string enabler = std::string();
};

std::vector<Folder> folders(Kind kind);

// The settings files worth editing by hand on that console, and whose.
struct ConfigFile
{
	std::string path;
	std::string enabler;
};
std::vector<ConfigFile> configFiles(Kind kind);

// Whether the page shows a folder (or a settings file) of `enabler` on a
// console that runs `running` ("" when that is not known): its own, no
// enabler's, and another's only when there is something in it.
bool shownFor(const std::string &enabler, const std::string &running, bool exists, bool hasFiles);

// The loader that takes a file like this one right now: PS4 GoldHEN's
// BinLoader (9090); on a PS5, ELF/SELF to 9021, the exploit's .bin loader
// to 9020, and the Lua (9026), JAR (9025) and JS (50000) loaders.
uint16_t loaderPort(Kind kind, const std::string &fileName);

// Whether the console can be sent the file to run now.
bool sendable(Kind kind, const std::string &fileName);

// The port a PS5 payload opens itself once it runs, by its file's name
// ("ftpsrv_v0.23.elf": 2121), so the app can tell whether it started; 0 for
// one that opens none, or none that is known.
uint16_t ownPort(const std::string &fileName);

std::string lowerExtension(const std::string &fileName);

// What a payload or plugin is called whatever its version, type and the mark of a copy ("x (2).elf", "x - Copy.elf"):
// "kstuff-lite_v1.10.elf" → "kstuff-lite", "GoldHEN_v2.4b18.bin" →
// "goldhen", "afr.prx" → "afr". A number that is part of the name stays
// ("ps4debug", "ps5-app-dumper"). Never empty for a file that has a name; the
// cases are in tests/fixtures/payload_names.tsv, shared with the TV app.
std::string payloadKey(const std::string &fileName);

// What is known of a payload or plugin people keep on a console, found by
// its name (payloadKey(), or the longest known one that stands before a
// version: "kstuff-ng_v1.06-beta.elf"), so a file with no description of its own still
// says what it does. The text is English, marked for translation in
// PayloadsController's context; the source is its authors' own page, kept
// only where it was checked ("" otherwise). Never a download address.
struct KnownPayload
{
	const char *keys;   // the names it goes by, "|" between them
	const char *text;
	const char *source;
	// What to say before a PS5 is sent it, marked as `text` is; nullptr for
	// nothing to ask. The name is all that is looked at, never what is in the
	// file, and the text says so.
	const char *asks = nullptr;
};

// The entry for this file, or nullptr. The whole name must match one of the
// keys: "kstuff-lite" is not "kstuff", and "onionHEN-ftpsrv-plugin" is not
// OnionHEN.
const KnownPayload *knownPayload(const std::string &fileName);

// ── autoload.txt (PS5 autoloader)

// The file names it starts, in order: neither the comments nor the
// instructions ("@sync"), which every change below leaves as they are.
std::vector<std::string> autoloadEntries(const std::string &text);
bool autoloadListed(const std::string &text, const std::string &name);
// Adds the name at the end, or takes it out together with the "!<ms>" wait
// right before it.
std::string autoloadSet(const std::string &text, const std::string &name, bool listed);
std::string autoloadRename(const std::string &text, const std::string &from, const std::string &to);

// ── Payload Manager's slots (PLDMGR)

// A folder that Payload Manager keeps slots in: with one in
// /data/pldmgr/payloads, nothing there is changed from here.
bool holdsSlots(const std::string &folderName);

// What is in a slot: its payload's file ("" for none), and the name and
// version its meta.json gives. `files` is what the slot's folder lists.
struct Slot
{
	std::string file;
	std::string name;
	std::string version;
};
Slot readSlot(const std::vector<std::string> &files, const std::string &meta);

// Whether its list starts the file at `path`, in the slot `key`: by the
// slot, by the whole path or, from before the slots, by the file's name.
bool slotListed(const std::string &text, const std::string &key, const std::string &path);

// Whether a reply to GET /api/v1/info (port 8084) is Payload Manager's.
bool isManagerInfo(const std::string &body);

// ── plugins.ini (GoldHEN)

// Whether the plugin at `path` loads for every game.
bool pluginEnabled(const std::string &ini, const std::string &path);
// Turns it on or off in "[default]" (made when missing); the other
// sections are left as they are.
std::string pluginSet(const std::string &ini, const std::string &path, bool enabled);
// The plugin moved: every line naming it follows, in every section.
std::string pluginRename(const std::string &ini, const std::string &from, const std::string &to);
// Every line naming it goes, in every section.
std::string pluginRemove(const std::string &ini, const std::string &path);

} // namespace payloads
} // namespace orbislink
