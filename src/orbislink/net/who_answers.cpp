// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/net/who_answers.h"

#include "orbislink/common/log.h"
#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"
#include "orbislink/net/console_locator.h"
#include "orbislink/net/net_utils.h"

namespace orbislink {

WhoAnswers::WhoAnswers(Ask ask, std::function<int64_t()> now, std::function<std::map<std::string, std::string>()> neighbours)
	: ask_(std::move(ask)), now_(now ? std::move(now) : monotonicMillis), neighbours_(neighbours ? std::move(neighbours) : neighbourMacs)
{
}

void WhoAnswers::know(std::map<std::string, Saved> consoles)
{
	const auto places = [](const std::map<std::string, Saved> &all) {
		std::map<std::string, std::string> at;
		for(const auto &[id, console] : all)
			at[id] = console.address;
		return at;
	};
	const std::lock_guard<std::mutex> lock(mutex_);
	if(places(consoles) != places(saved_)) // one that moved is asked anew: what answered there a moment ago may have moved too
	{
		answers_.clear();
		++known_;
	}
	saved_ = std::move(consoles);
}

bool WhoAnswers::mayChange(const std::string &console, const std::string &address, std::string *why)
{
	const auto refuse = [why]() {
		if(why)
			*why = QT_TRANSLATE_NOOP("Messages", "Another console answers at this address now. Nothing was written.");
		return false;
	};
	std::string wanted, mac;
	Answer answer;
	int known = 0;
	{
		const std::lock_guard<std::mutex> lock(mutex_);
		const auto saved = saved_.find(console);
		if(saved == saved_.end())
			return true;
		if(saved->second.address != address)
			return refuse(); // it is known to have moved since
		wanted = normaliseHardwareId(saved->second.hostId);
		mac = normaliseHardwareId(saved->second.mac);
		answer = answers_[address];
		known = known_;
	}
	if(wanted.empty() || !ask_)
		return true;
	const bool asks = now_() >= answer.untilMs;
	if(asks)
	{
		answer.id = normaliseHardwareId(ask_(address));
		// shortcut: five seconds, no swap of two consoles takes less; a minute for one that says nothing, whose every change
		// would wait for it otherwise. The mark on the console itself closes both (when the question about it exists).
		answer.untilMs = now_() + (answer.id.empty() ? 60000 : 5000);
	}
	bool another = !answer.id.empty() && answer.id != wanted;
	if(another && !mac.empty()) // answering from the adapter it had: the same one
		if(const auto neighbours = neighbours_(); neighbours.count(address))
			another = normaliseHardwareId(neighbours.at(address)) != mac;
	const bool news = another && !answer.another;
	answer.another = another;
	{
		const std::lock_guard<std::mutex> lock(mutex_);
		if(known != known_)
			return refuse(); // the consoles moved while it was asked: again, with what is known now
		answers_[address] = answer;
	}
	if(asks && answer.id.empty())
		logDebug("The console at " + address + " did not say which one it is: what is asked of it goes on.");
	if(news)
	{
		logWarning("Another console answers at " + address + ", where a saved one was: nothing is changed on it.");
		if(told_)
			told_(address);
	}
	return another ? refuse() : true;
}

} // namespace orbislink
