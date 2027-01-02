// SPDX-License-Identifier: AGPL-3.0-or-later
//
// "Prepare the console": what each line says for what the app knows of the console.
#include "orbislink/console/prepare_lines.h"
#include "test_support.h"

using namespace orbislink;

namespace {

// "ready:on/change" of one line.
std::string said(const PrepareFacts &facts, const std::string &id)
{
	static const char *const kStates[] = { "ready", "needs", "not-needed", "unseen", "checking" };
	for(const PrepareLine &line : prepareLines(facts))
		if(line.id == id)
			return std::string(kStates[static_cast<int>(line.state)]) + ":" + line.why + (line.action.empty() ? "" : "/" + line.action);
	return "no such line";
}

PrepareFacts console(const char *kind, const char *jailbreak)
{
	PrepareFacts facts;
	facts.chosen = facts.checked = facts.novaBuilt = facts.streamBuilt = true;
	facts.kind = kind;
	facts.seen = PrepareFacts::Seen::On;
	facts.jailbreakName = jailbreak;
	facts.jailbreak = facts.ftp = facts.installs = *jailbreak != '\0';
	facts.installerPort = 12800;
	facts.novaState = "off";
	facts.novaAction = "connect";
	return facts;
}

} // namespace

ORBISLINK_TEST(a_ps4_with_goldhen_that_works_is_ready_at_once)
{
	PrepareFacts facts = console("ps4", "GoldHEN");
	facts.registered = true;
	const std::vector<PrepareLine> lines = prepareLines(facts);
	CHECK_EQ(lines.size(), size_t(6));
	for(const PrepareLine &line : lines)
		CHECK(line.state == (line.id == "nova" ? PrepareState::NotNeeded : PrepareState::Ready));
	CHECK_EQ(said(facts, "nova"), std::string("not-needed:off/connect"));

	// Its installer is closed: what to open, and no button. A port that is none of its own: the button.
	facts.installs = false;
	CHECK_EQ(said(facts, "install"), std::string("needs:none"));
	facts.installerPort = 9090;
	CHECK_EQ(said(facts, "install"), std::string("needs:port/usual-port"));
	CHECK_EQ(usualInstallerPort(facts), uint16_t(12800));

	// By hand, whatever a NOVA says: a PS4 has no other way.
	facts.registered = false;
	facts.registerState = "ready";
	CHECK_EQ(said(facts, "remoteplay"), std::string("not-needed:by-hand/by-hand"));
}

ORBISLINK_TEST(a_ps5_with_nexhen_installs_on_its_own_port)
{
	PrepareFacts facts = console("ps5", "nexHEN");
	facts.installerPort = 9090;
	CHECK_EQ(said(facts, "install"), std::string("ready:ready"));
	CHECK_EQ(usualInstallerPort(facts), uint16_t(9090));
	facts.installs = false;
	CHECK_EQ(said(facts, "install"), std::string("needs:none"));
	facts.installerPort = 12800;
	CHECK_EQ(said(facts, "install"), std::string("needs:port/usual-port"));
	CHECK_EQ(said(facts, "remoteplay"), std::string("not-needed:or-nova/by-hand"));
}

ORBISLINK_TEST(a_ps5_with_etahen_and_its_ftp_off_says_where_it_is_turned_on)
{
	PrepareFacts facts = console("ps5", "etaHEN");
	facts.ftp = false;
	CHECK_EQ(said(facts, "jailbreak"), std::string("ready:named"));
	CHECK_EQ(said(facts, "install"), std::string("ready:ready"));
	CHECK_EQ(said(facts, "files"), std::string("needs:off"));
	// NOVA's settings are changed over FTP before it is sent: no button that would only fail.
	CHECK_EQ(said(facts, "nova"), std::string("not-needed:needs-files"));
	facts.novaAction = "pair"; // another app's runs: a code is all it takes
	CHECK_EQ(said(facts, "nova"), std::string("not-needed:pair/pair"));
}

ORBISLINK_TEST(a_ps5_with_nothing_running_is_told_to_start_it_there)
{
	PrepareFacts facts = console("ps5", "");
	CHECK_EQ(said(facts, "console"), std::string("ready:on/change"));
	CHECK_EQ(said(facts, "jailbreak"), std::string("needs:no-jailbreak"));
	CHECK_EQ(said(facts, "install"), std::string("unseen:no-jailbreak"));
	CHECK_EQ(said(facts, "files"), std::string("unseen:no-jailbreak"));
	CHECK_EQ(said(facts, "remoteplay"), std::string("not-needed:or-nova/by-hand"));
	// One that does not say which it is.
	facts.jailbreak = facts.ftp = true;
	CHECK_EQ(said(facts, "jailbreak"), std::string("ready:unnamed"));
}

ORBISLINK_TEST(a_console_asleep_silent_or_not_looked_at_yet_is_not_called_broken)
{
	PrepareFacts facts = console("ps4", "");
	facts.seen = PrepareFacts::Seen::Rest;
	CHECK_EQ(said(facts, "console"), std::string("needs:rest/change"));
	CHECK_EQ(said(facts, "jailbreak"), std::string("unseen:away"));
	facts.seen = PrepareFacts::Seen::Silent;
	CHECK_EQ(said(facts, "console"), std::string("needs:silent/change"));
	CHECK_EQ(said(facts, "remoteplay"), std::string("unseen:away"));
	facts.seen = PrepareFacts::Seen::Unknown;
	facts.checked = false;
	for(const char *id : { "console", "jailbreak", "install", "files" })
		CHECK_EQ(said(facts, id).substr(0, 9), std::string("checking:"));
	// Its FTP answers and Remote Play's search does not (some PS4s): it is on.
	facts = console("ps4", "GoldHEN");
	facts.seen = PrepareFacts::Seen::Silent;
	CHECK_EQ(said(facts, "console"), std::string("ready:on/change"));
	facts.kind.clear();
	CHECK_EQ(said(facts, "console"), std::string("ready:kind-unknown/change"));
	facts.installs = false;
	facts.installerPort = 9090; // whose port is not known: not touched, the person says which console it is
	CHECK_EQ(said(facts, "install"), std::string("needs:kind/kind"));
}

// Found by its FTP only, or with more than one jailbreak's folder: no port is guessed but on a PS5.
ORBISLINK_TEST(port_9090_is_offered_on_a_ps5_only_and_never_taken_from_one)
{
	PrepareFacts facts = console("ps5", "");
	facts.jailbreak = facts.ftp = true;
	CHECK_EQ(said(facts, "install"), std::string("needs:none"));
	facts.nexHenFolder = true; // and another's: which one runs is not known
	CHECK_EQ(said(facts, "install"), std::string("needs:port-maybe/usual-port"));
	CHECK_EQ(usualInstallerPort(facts), uint16_t(9090));
	// Its services stopped for now: the right port stays.
	for(const bool folder : { false, true })
	{
		facts.nexHenFolder = folder;
		facts.installerPort = 9090;
		CHECK_EQ(said(facts, "install"), std::string("needs:none"));
	}
	facts.goldHen = true; // saved as a PS5, and it may be a PS4
	CHECK_EQ(said(facts, "install"), std::string("needs:ps4-maybe/kind"));
	CHECK_EQ(usualInstallerPort(facts), uint16_t(12800));
	facts.goldHen = false;
	facts.jailbreakName = "etaHEN"; // etaHEN's own does not install on it
	CHECK_EQ(said(facts, "install"), std::string("needs:port/usual-port"));

	for(const char *kind : { "", "ps4" })
		for(const char *name : { "", "nexHEN", "GoldHEN" })
			for(const uint16_t port : { uint16_t(9090), uint16_t(12800), uint16_t(1) })
			{
				facts.kind = kind;
				facts.jailbreakName = name;
				facts.installerPort = port;
				CHECK_EQ(usualInstallerPort(facts), uint16_t(12800));
				if(!*kind)
					CHECK_EQ(said(facts, "install"), std::string("needs:kind/kind"));
			}
	facts.kind.clear();
	facts.installs = true; // it works: nothing to ask
	CHECK_EQ(said(facts, "install"), std::string("ready:ready"));
}

ORBISLINK_TEST(with_no_console_in_use_only_the_first_line_asks)
{
	PrepareFacts facts;
	facts.novaBuilt = facts.streamBuilt = true;
	CHECK_EQ(said(facts, "console"), std::string("needs:choose"));
	for(const char *id : { "jailbreak", "install", "files", "remoteplay" })
		CHECK_EQ(said(facts, id), std::string("unseen:no-console"));
	CHECK_EQ(said(facts, "nova"), std::string("not-needed:no-console"));
}

ORBISLINK_TEST(remote_play_follows_what_nova_says_of_registering)
{
	PrepareFacts facts = console("ps5", "nexHEN");
	facts.novaState = "on";
	facts.novaAction.clear();
	const struct { const char *state; bool waits, refused; const char *said; } cases[] = {
		{ "ready", false, false, "not-needed:register/register" },
		{ "off", false, false, "not-needed:allow/allow" },
		{ "off", true, false, "not-needed:restart/by-hand" },
		{ "refused", false, false, "not-needed:pair/pair" },
		{ "refused", false, true, "not-needed:allow/allow" },
		{ "missing", false, false, "not-needed:nova-old/by-hand" },
		{ "unavailable", false, false, "not-needed:not-now/by-hand" },
		{ "", false, false, "not-needed:or-nova/by-hand" },
	};
	for(const auto &one : cases)
	{
		facts.registerState = one.state;
		facts.registerWaits = one.waits;
		facts.registerRefused = one.refused;
		CHECK_EQ(said(facts, "remoteplay"), std::string(one.said));
	}
	facts.registered = true;
	CHECK_EQ(said(facts, "remoteplay"), std::string("ready:registered"));
	facts.registered = false;
	facts.sessionElsewhere = true;
	CHECK_EQ(said(facts, "remoteplay"), std::string("unseen:elsewhere"));
	facts.streamBuilt = facts.novaBuilt = false;
	CHECK_EQ(said(facts, "remoteplay"), std::string("not-needed:not-built"));
	CHECK_EQ(said(facts, "nova"), std::string("not-needed:not-built"));
}

ORBISLINK_TEST(nova_that_failed_says_so_and_offers_its_one_way_on)
{
	PrepareFacts facts = console("ps5", "nexHEN");
	facts.novaState = "silent";
	facts.novaAction = "connect";
	CHECK_EQ(said(facts, "nova"), std::string("not-needed:silent/connect"));
	facts.novaState = "error";
	CHECK_EQ(said(facts, "nova"), std::string("needs:error/connect"));
	facts.novaAction = "check"; // it could not be told whether one runs
	CHECK_EQ(said(facts, "nova"), std::string("needs:error/check"));
	// One that runs and has a newer version: said, and the steps are on NOVA's page.
	facts.novaState = "on";
	facts.novaAction = "update";
	CHECK_EQ(said(facts, "nova"), std::string("ready:on-older"));
	facts.novaReplaces = facts.ftp = true; // unless it makes room by itself: the same button sends it
	CHECK_EQ(said(facts, "nova"), std::string("ready:newer/connect"));
	facts.ftp = false; // its settings are changed there first
	CHECK_EQ(said(facts, "nova"), std::string("ready:on-older"));
	facts.novaState = "busy";
	CHECK_EQ(said(facts, "nova"), std::string("checking:busy"));
}

TEST_MAIN()
