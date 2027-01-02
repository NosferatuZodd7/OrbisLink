// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace orbislink {

// "Prepare the console": what the app already knows of the console in use, as the lines of one screen. Nothing is asked of
// the console here: the facts are those of the checks that run anyway.
struct PrepareFacts
{
	bool chosen = false; // a console is in use
	std::string kind;    // "ps4", "ps5", "" while not known for certain
	bool kindByPerson = false; // somebody said so, and the console did not: it can be changed
	enum class Seen { Unknown, On, Rest, Silent };
	Seen seen = Seen::Unknown; // what Remote Play's search says
	bool checked = false;      // FTP and the installer were asked since it is in use

	bool jailbreak = false;     // something only a jailbreak opens answers
	std::string jailbreakName;  // "" while it did not say which
	bool nexHenFolder = false;  // nexHEN's folder is in /data, alone or with others'
	bool goldHen = false;       // GoldHEN was seen on it: 9090 is not for it, whatever it is saved as

	bool ftp = false;
	bool installs = false;      // a package can go now
	uint16_t installerPort = 0; // the one saved

	bool novaBuilt = false;
	std::string novaState, novaAction; // NovaController::panel()'s
	bool novaReplaces = false;         // its "update" needs no restart of the console first

	bool streamBuilt = false;
	bool registered = false;
	bool sessionElsewhere = false; // Remote Play is on with another console
	std::string registerState;     // NovaController::registerState() of this console, "" with no login
	bool registerWaits = false;    // turned on in NOVA's settings, and NOVA did not start since
	bool registerRefused = false;  // paired for it, and the permission did not come
};

enum class PrepareState { Ready, NeedsYou, NotNeeded, Unseen, Checking };

// One line: `why` is which sentence, `action` its one button ("" for none).
struct PrepareLine
{
	std::string id;
	PrepareState state = PrepareState::Checking;
	std::string why, action;
};

// "console", "jailbreak", "install", "files", "nova" and "remoteplay", always in that order.
std::vector<PrepareLine> prepareLines(const PrepareFacts &facts);

// The port that jailbreak's installer listens on, or may. 9090 only on a PS5: on a PS4 payloads go there.
uint16_t usualInstallerPort(const PrepareFacts &facts);

} // namespace orbislink
