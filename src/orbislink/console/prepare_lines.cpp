// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/console/prepare_lines.h"

namespace orbislink {

namespace {

bool isOn(const PrepareFacts &facts)
{
	return facts.ftp || facts.installs || facts.seen == PrepareFacts::Seen::On;
}

PrepareLine consoleLine(const PrepareFacts &facts)
{
	if(!facts.chosen)
		return { "console", PrepareState::NeedsYou, "choose", "" };
	if(isOn(facts))
		return { "console", PrepareState::Ready, facts.kind.empty() ? "kind-unknown" : "on", "change" };
	if(facts.seen == PrepareFacts::Seen::Rest)
		return { "console", PrepareState::NeedsYou, "rest", "change" };
	if(!facts.checked)
		return { "console", PrepareState::Checking, "checking", "change" };
	return { "console", PrepareState::NeedsYou, "silent", "change" };
}

// What the three lines under it say while the jailbreak does not answer.
bool noneYet(const PrepareFacts &facts, PrepareLine *line)
{
	if(facts.jailbreak)
		return false;
	if(!facts.chosen)
		*line = { line->id, PrepareState::Unseen, "no-console", "" };
	else if(!facts.checked)
		*line = { line->id, PrepareState::Checking, "checking", "" };
	else
		*line = { line->id, PrepareState::Unseen, isOn(facts) ? "no-jailbreak" : "away", "" };
	return true;
}

PrepareLine jailbreakLine(const PrepareFacts &facts)
{
	PrepareLine line { "jailbreak", PrepareState::Ready, "named", "" };
	if(noneYet(facts, &line))
	{
		if(line.why == "no-jailbreak")
			line.state = PrepareState::NeedsYou;
	}
	else if(facts.jailbreakName.empty())
		line.why = "unnamed";
	return line;
}

PrepareLine installLine(const PrepareFacts &facts)
{
	PrepareLine line { "install", PrepareState::Ready, "ready", "" };
	if(facts.installs || noneYet(facts, &line))
		return line;
	if(facts.kind.empty())
		return { line.id, PrepareState::NeedsYou, "kind", "kind" };
	if(facts.goldHen && facts.kind == "ps5")
		return { line.id, PrepareState::NeedsYou, "ps4-maybe", "kind" };
	if(facts.installerPort != usualInstallerPort(facts))
		return { line.id, PrepareState::NeedsYou, usualInstallerPort(facts) == 9090 && facts.jailbreakName.empty() ? "port-maybe" : "port",
			"usual-port" };
	return { line.id, PrepareState::NeedsYou, "none", "" };
}

PrepareLine filesLine(const PrepareFacts &facts)
{
	PrepareLine line { "files", PrepareState::Ready, "ready", "" };
	if(facts.ftp || noneYet(facts, &line))
		return line;
	return { line.id, PrepareState::NeedsYou, "off", "" };
}

PrepareLine novaLine(const PrepareFacts &facts)
{
	const std::string id = "nova";
	if(!facts.novaBuilt)
		return { id, PrepareState::NotNeeded, "not-built", "" };
	if(!facts.chosen)
		return { id, PrepareState::NotNeeded, "no-console", "" };
	if(facts.novaState == "on" && facts.novaAction == "update" && facts.novaReplaces && facts.ftp)
		return { id, PrepareState::Ready, "newer", "connect" };
	if(facts.novaState == "on")
		return { id, PrepareState::Ready, facts.novaAction == "update" ? "on-older" : "on", "" };
	if(facts.novaState == "busy")
		return { id, PrepareState::Checking, "busy", "" };
	const bool runs = facts.novaAction != "connect";
	// Sending it needs the console's files: its settings are changed there first.
	if(!runs && !facts.ftp)
		return { id, PrepareState::NotNeeded, "needs-files", "" };
	if(facts.novaState == "error")
		return { id, PrepareState::NeedsYou, "error", runs && facts.novaAction != "pair" ? "check" : facts.novaAction }; // to update one is for its page
	return { id, PrepareState::NotNeeded, facts.novaAction == "pair" ? "pair" : facts.novaState == "silent" ? "silent" : "off",
		facts.novaAction };
}

PrepareLine remotePlayLine(const PrepareFacts &facts)
{
	const std::string id = "remoteplay";
	if(!facts.streamBuilt)
		return { id, PrepareState::NotNeeded, "not-built", "" };
	if(!facts.chosen)
		return { id, PrepareState::Unseen, "no-console", "" };
	if(facts.registered)
		return { id, PrepareState::Ready, "registered", "" };
	if(facts.sessionElsewhere)
		return { id, PrepareState::Unseen, "elsewhere", "" };
	if(facts.checked && !isOn(facts) && !facts.jailbreak)
		return { id, PrepareState::Unseen, "away", "" };
	// Never "needs you": who only installs games has no use for it.
	const auto offers = [&id](const char *why, const char *action) {
		return PrepareLine { id, PrepareState::NotNeeded, why, action };
	};
	if(facts.kind != "ps5")
		return offers("by-hand", "by-hand");
	if(facts.registerState.empty())
		return offers(facts.novaBuilt ? "or-nova" : "by-hand", "by-hand");
	if(facts.registerWaits)
		return offers("restart", "by-hand");
	if(facts.registerState == "ready")
		return offers("register", "register");
	if(facts.registerState == "off" || (facts.registerState == "refused" && facts.registerRefused))
		return offers("allow", "allow");
	if(facts.registerState == "refused")
		return offers("pair", "pair");
	return offers(facts.registerState == "missing" ? "nova-old" : "not-now", "by-hand");
}

} // namespace

uint16_t usualInstallerPort(const PrepareFacts &facts)
{
	if(facts.kind != "ps5" || facts.goldHen)
		return 12800;
	// Which one runs is not known: a 9090 that is set stays, its installer may only have stopped.
	const bool maybe = facts.jailbreakName.empty() && (facts.nexHenFolder || facts.installerPort == 9090);
	return facts.jailbreakName == "nexHEN" || maybe ? 9090 : 12800;
}

std::vector<PrepareLine> prepareLines(const PrepareFacts &facts)
{
	return { consoleLine(facts), jailbreakLine(facts), installLine(facts), filesLine(facts), novaLine(facts), remotePlayLine(facts) };
}

} // namespace orbislink
