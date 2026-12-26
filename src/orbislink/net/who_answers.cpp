// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/net/who_answers.h"

#include "orbislink/common/log.h"
#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"
#include "orbislink/net/console_locator.h"
#include "orbislink/net/net_utils.h"

#include <set>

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
	for(const auto &[id, console] : saved_)
		if(!consoles.count(id))
			left_[id] = console;
		else if(consoles.at(id).address != console.address)
			answers_.erase(console.address); // what was heard there went with it
	if(places(consoles) != places(saved_)) // all are asked, and told of, anew; but a silence takes back nothing that was heard
	{
		for(auto &[address, answer] : answers_)
			answer = { answer.id };
		++known_;
	}
	saved_ = std::move(consoles);
}

bool WhoAnswers::mayChange(const std::string &console, const std::string &address, std::string *why)
{
	bool other = false; // another of the list is the one that answers
	const auto words = [&other]() -> std::string {
		return other ? QT_TRANSLATE_NOOP("Messages", "Another console of the list answers at this address now. Nothing was "
				"written. Correct the addresses in the console list, or remove the entry that is no longer used.")
			: QT_TRANSLATE_NOOP("Messages", "Another console answers at this address now. Nothing was "
				"written. If this is your new console, edit it in the console list and save it.");
	};
	const auto refuse = [&words, why]() {
		if(why)
			*why = words();
		return false;
	};
	std::string wanted, mac;
	Answer answer;
	int known = 0;
	bool listed = true;
	std::set<std::string> othersIds; // the host-ids of the other consoles in the list
	std::map<std::string, std::string> othersMacs; // and their adapters, each with its address
	{
		std::unique_lock<std::mutex> lock(mutex_);
		auto saved = saved_.find(console);
		if(saved == saved_.end())
		{
			listed = false; // what it still had under way ends there, and not on another that has its address by then
			saved = left_.find(console);
			if(saved == left_.end())
				return true;
		}
		if(saved->second.address != address) // it is known to have moved since
		{
			// Unless it says itself that it is still there: only the list changed, and what it has under way there is its own.
			const std::string its = normaliseHardwareId(saved->second.hostId);
			if(!its.empty() && ask_)
			{
				if(const auto heard = answers_.find(address); heard != answers_.end() && heard->second.id == its
					&& !heard->second.silent && now_() < heard->second.untilMs)
					return true;
				const int before = known_;
				lock.unlock();
				std::string id = normaliseHardwareId(ask_(address));
				if(id.empty()) // one reply that is lost is no answer
					id = normaliseHardwareId(ask_(address));
				if(id == its)
				{
					lock.lock();
					if(before == known_) // good for as long as any other
					{
						Answer &heard = answers_[address];
						heard.id = id;
						heard.silent = false;
						heard.untilMs = now_() + 5000;
					}
					return true;
				}
			}
			if(why)
				*why = QT_TRANSLATE_NOOP("Messages", "This console has another address by now: nothing was written at the one it "
					"had before. Try again.");
			return false;
		}
		wanted = normaliseHardwareId(saved->second.hostId);
		mac = normaliseHardwareId(saved->second.mac);
		for(const auto &[id, other] : saved_)
			if(id != console)
			{
				if(!other.hostId.empty())
					othersIds.insert(normaliseHardwareId(other.hostId));
				if(!other.mac.empty())
					othersMacs[normaliseHardwareId(other.mac)] = other.address;
			}
		answer = answers_[address];
		known = known_;
	}
	if(wanted.empty() && othersIds.empty() && (mac.empty() || othersMacs.empty()))
		return true;
	const bool asks = ask_ && now_() >= answer.untilMs;
	if(asks)
	{
		// A silence takes nothing back: the reply was lost, or the network is coming back, maybe with the addresses swapped.
		const std::string id = normaliseHardwareId(ask_(address));
		answer.silent = id.empty();
		if(!answer.silent)
			answer.id = id;
		// shortcut: five seconds, no swap of two consoles takes less; a minute for one that never said anything, whose every
		// change would wait for it otherwise. The mark on the console itself closes both (when the question about it exists).
		answer.untilMs = now_() + (answer.id.empty() ? 60000 : 5000);
	}
	// One whose host-id was never known is any but the others of the list.
	other = answer.id != wanted && othersIds.count(answer.id) != 0;
	bool another = !answer.id.empty() && answer.id != wanted && (other || !wanted.empty());
	// Answering from the adapter it had: the same one. Unless it is another of the list (an extender lends its adapter to all).
	if(another && !mac.empty() && !other)
		if(const auto neighbours = neighbours_(); neighbours.count(address))
			another = normaliseHardwareId(neighbours.at(address)) != mac;
	// With Remote Play off neither says who it is now, and only the adapter tells: another's of the list, and no longer at that
	// one's own address (behind an extender both have the same).
	if((answer.id.empty() || answer.silent) && !another && !mac.empty() && !othersMacs.empty())
	{
		const auto neighbours = neighbours_();
		const auto here = neighbours.find(address);
		const auto its = here == neighbours.end() ? othersMacs.end() : othersMacs.find(normaliseHardwareId(here->second));
		if(its != othersMacs.end() && its->first != mac)
		{
			const auto there = neighbours.find(its->second);
			another = other = there == neighbours.end() || normaliseHardwareId(there->second) != its->first;
		}
	}
	const bool news = listed && another && !answer.another;
	if(listed)
		answer.another = another;
	bool moved = false;
	{
		const std::lock_guard<std::mutex> lock(mutex_);
		moved = known != known_ || (answer.id.empty() && !answers_[address].id.empty()); // or another thread heard it
		if(!moved)
			answers_[address] = answer;
	}
	if(moved) // the list changed while it was asked: again, with what is known now
		return mayChange(console, address, why);
	if(asks && answer.id.empty())
		logDebug("The console at " + address + " did not say which one it is: what is asked of it goes on.");
	if(news)
	{
		logWarning("Another console answers at " + address + ", where a saved one was: nothing is changed on it.");
		if(told_)
			told_(address, words());
	}
	return another ? refuse() : true;
}

void WhoAnswers::askAgain(const std::string &address)
{
	const std::lock_guard<std::mutex> lock(mutex_);
	if(const auto its = answers_.find(address); its != answers_.end() && !its->second.id.empty())
		its->second.untilMs = 0; // one that never says who it is would be waited for each time
}

bool WhoAnswers::listed(const std::string &console) const
{
	const std::lock_guard<std::mutex> lock(mutex_);
	return saved_.count(console) != 0;
}

std::string WhoAnswers::lastAnswer(const std::string &address) const
{
	const std::lock_guard<std::mutex> lock(mutex_);
	const auto answer = answers_.find(address);
	return answer == answers_.end() ? std::string() : answer->second.id;
}

} // namespace orbislink
