// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/nova/nova_panel.h"

namespace orbislink {

namespace {

// Whether `release` ("0.1.0-dev.3", or with its tag's "v") is older than the newest one: false unless certain.
bool older(const std::string &release, const std::string &newest)
{
	return checkNovaRelease(release.compare(0, 1, "v") == 0 ? release.substr(1) : release, newest).order
		== NovaReleaseOrder::Older;
}

} // namespace

NovaPanelView novaPanelView(const NovaPanelFacts &facts)
{
	NovaPanelView view;
	if(facts.answers)
	{
		view.version = checkNovaRelease(facts.running, facts.newest).kind;
		view.upToDev2 = view.version == NovaReleaseKind::Absent && facts.runningBase == "0.1.0";
	}
	if(facts.busy)
	{
		view.state = NovaPanelState::Working;
		view.action = NovaPanelAction::None;
		return view;
	}

	if(facts.answers && (!facts.paired || (facts.failed && facts.refused)))
		view.action = NovaPanelAction::Pair;
	else if(facts.answers && !facts.session && !facts.failed)
		view.action = NovaPanelAction::CheckAgain;
	else if(facts.answers)
	{
		view.state = NovaPanelState::Connected;
		view.action = NovaPanelAction::CheckAgain;
		if(facts.needsPermission)
			view.action = NovaPanelAction::Pair;
		else if(older(facts.running, facts.newest))
			view.action = NovaPanelAction::Update;
		// Every release after dev.2 says which one it is, so with none newer than dev.2 there is nothing else to install.
		else if(view.version == NovaReleaseKind::Absent && older(view.upToDev2 ? "0.1.0-dev.2" : facts.runningBase, facts.newest))
			view.action = NovaPanelAction::InstallNewest;
		view.restartFirst = view.action == NovaPanelAction::Update || view.action == NovaPanelAction::InstallNewest;
	}
	else if(facts.paired)
	{
		view.state = NovaPanelState::NoAnswer;
		// Update is the way of Connect, with the newest file: Reconnect would send the old one again.
		view.action = facts.kept.empty() || facts.needsPermission ? NovaPanelAction::Connect
			: older(facts.kept, facts.newest) ? NovaPanelAction::Update
											  : NovaPanelAction::Reconnect;
		view.orReconnect = !facts.kept.empty() && view.action != NovaPanelAction::Reconnect;
	}
	if(facts.failed && !facts.session)
		view.state = NovaPanelState::Failed;
	return view;
}

} // namespace orbislink
