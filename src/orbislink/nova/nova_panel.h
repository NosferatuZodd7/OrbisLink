// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/providers/nova_probe.h"

#include <string>

namespace orbislink {

// The NOVA panel without its look: the state it shows and the one thing it
// offers next. Everything here is already known to the app; nothing is asked
// of the console.

enum class NovaPanelState
{
	NotConnected, // no NOVA answers, or one does that this PC is not paired with, or not logged in to
	NoAnswer,     // paired, and no NOVA answers: off, restarting, or not loaded since
	Working,      // connecting, pairing, logging in or saving, or about to
	Connected,
	Failed,       // connecting or logging in ended in an error
};

enum class NovaPanelAction
{
	None,          // while it works
	Connect,       // send the newest NOVA and pair
	Pair,          // with the NOVA that runs, by the code on the console's screen
	Reconnect,     // send the file kept on this PC again
	Update,        // a newer one is known for certain
	InstallNewest, // the one that runs does not say its version: no claim that it is older
	CheckAgain,
};

struct NovaPanelFacts
{
	bool answers = false; // the status check found a NOVA Bridge
	bool paired = false;  // this PC has a pairing with the console
	bool session = false; // logged in with it
	bool busy = false;
	bool failed = false;  // the last connection or login; false again once one works
	bool refused = false; // and so because the console no longer knows this PC
	// The notices were turned on here and the console has them on, or no NOVA
	// answers, and this PC's pairing lacks their permission: only pairing again
	// gets it (Connect does so too, Reconnect does not: Pair follows it).
	bool needsPermission = false;
	std::string running;    // the hello's bridge_release, "" when it does not say
	std::string runningBase; // the hello's bridge_version
	std::string kept;       // the tag of the file kept on this PC, "" when none
	std::string newest;     // the tag of NOVA-HEN's newest release, "" while not known
};

struct NovaPanelView
{
	NovaPanelState state = NovaPanelState::NotConnected;
	NovaPanelAction action = NovaPanelAction::Connect;
	// Beside Update or Connect, with no NOVA running: the file kept here goes on
	// working, for who does not want the newest one now, or cannot get it.
	bool orReconnect = false;
	// A NOVA that runs is never replaced by a second one: the console has to be
	// restarted, and its jailbreak run again, before `action` can be done.
	bool restartFirst = false;
	// Of the NOVA that runs. Absent with `upToDev2`: "dev.2 or earlier". The
	// console's word: it chooses what is offered and shown, nothing else.
	NovaReleaseKind version = NovaReleaseKind::Absent;
	bool upToDev2 = false;
};

NovaPanelView novaPanelView(const NovaPanelFacts &facts);

} // namespace orbislink
