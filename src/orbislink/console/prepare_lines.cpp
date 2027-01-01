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
	if(!facts.kind.empty() && facts.installerPort != usualInstallerPort(facts))
		return { line.id, PrepareState::NeedsYou, "port", "usual-port" };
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
	if(facts.novaState == "on")
		return { id, PrepareState::Ready, "on", "" };
	if(facts.novaState == "busy")
		return { id, PrepareState::Checking, "busy", "" };
	const bool runs = facts.novaAction == "pair" || facts.novaAction == "check";
	// Sending it needs the console's files: its settings are changed there first.
	if(!runs && !facts.ftp)
		return { id, PrepareState::NotNeeded, "needs-files", "" };
	if(facts.novaState == "error")
		return { id, PrepareState::NeedsYou, "error", facts.novaAction };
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
	const auto needs = [&id](const char *why, const char *action) {
		return PrepareLine { id, PrepareState::NeedsYou, why, action };
	};
	if(facts.kind != "ps5")
		return needs("by-hand", "by-hand");
	if(facts.registerState.empty())
		return needs(facts.novaBuilt ? "or-nova" : "by-hand", "by-hand");
	if(facts.registerWaits)
		return needs("restart", "by-hand");
	if(facts.registerState == "ready")
		return needs("register", "register");
	if(facts.registerState == "off" || (facts.registerState == "refused" && facts.registerRefused))
		return needs("allow", "allow");
	if(facts.registerState == "refused")
		return needs("pair", "pair");
	return needs(facts.registerState == "missing" ? "nova-old" : "not-now", "by-hand");
}

} // namespace

uint16_t usualInstallerPort(const PrepareFacts &facts)
{
	return facts.kind == "ps5" && facts.jailbreakName == "nexHEN" ? 9090 : 12800;
}

std::vector<PrepareLine> prepareLines(const PrepareFacts &facts)
{
	return { consoleLine(facts), jailbreakLine(facts), installLine(facts), filesLine(facts), novaLine(facts), remotePlayLine(facts) };
}

} // namespace orbislink
