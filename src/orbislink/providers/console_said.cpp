// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/providers/console_said.h"

#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/console/console_manager.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <mutex>

namespace orbislink::provider {
namespace {

struct Known
{
	std::string answered; // Remote Play's last answer
	int answers = 0;
	int64_t askAgainMs = 0;
	bool looked = false, greeted = false; // its FTP was looked at, and it greets
	bool goldHen = false, goldHenFolder = false;
	bool savedAsPs5 = false; // from its own answer, another day
	bool refused = false; // said in the log already
};

std::mutex mutex;
std::map<std::string, Known> consoles; // by host
std::function<std::string(const std::string &)> askKind;

ConsoleSaid saidBy(const Known &its)
{
	if(its.goldHen)
		return { "ps4", its.answered != "ps5" };
	if(!its.answered.empty())
		return { its.answered, true };
	return { its.goldHenFolder && !its.savedAsPs5 ? "ps4" : "", false };
}

} // namespace

void consoleAnswered(const std::string &host, bool ps5)
{
	const std::lock_guard<std::mutex> lock(mutex);
	Known &its = consoles[host];
	its.answered = ps5 ? "ps5" : "ps4";
	++its.answers;
	its.askAgainMs = monotonicMillis() + 5000;
}

void consoleGreeted(const std::string &host, const std::string &greeting)
{
	const std::lock_guard<std::mutex> lock(mutex);
	Known &its = consoles[host];
	its.looked = true;
	if(!greeting.empty())
	{
		its.goldHen = ftpServerFromGreeting(greeting).name == "GoldHEN";
		if(!its.greeted)
			its.askAgainMs = 0; // it came back: another may be there
	}
	its.greeted = !greeting.empty();
}

void consoleHasFolders(const std::string &host, const std::vector<std::string> &folders)
{
	const std::lock_guard<std::mutex> lock(mutex);
	consoles[host].goldHenFolder = std::find(folders.begin(), folders.end(), "GoldHEN") != folders.end();
}

void consolesSavedAsPs5(const std::set<std::string> &hosts)
{
	const std::lock_guard<std::mutex> lock(mutex);
	for(auto &[host, its] : consoles)
		its.savedAsPs5 = false;
	for(const std::string &host : hosts)
		consoles[host].savedAsPs5 = true;
}

void forgetConsoleSaid(const std::string &host)
{
	const std::lock_guard<std::mutex> lock(mutex);
	consoles.erase(host);
}

ConsoleSaid consoleSaid(const std::string &host)
{
	const std::lock_guard<std::mutex> lock(mutex);
	const auto found = consoles.find(host);
	return found == consoles.end() ? ConsoleSaid() : saidBy(found->second);
}

void setAskConsoleKind(std::function<std::string(const std::string &host)> ask)
{
	const std::lock_guard<std::mutex> lock(mutex);
	askKind = std::move(ask);
}

bool takesPs5Port(const std::string &host)
{
	std::function<std::string(const std::string &)> ask;
	int before = 0;
	{
		const std::lock_guard<std::mutex> lock(mutex);
		const Known &its = consoles[host];
		before = its.answers;
		if(!its.goldHen && monotonicMillis() >= its.askAgainMs)
			ask = askKind;
	}
	if(ask)
	{
		std::string kind = ask(host);
		if(kind.empty()) // one reply that is lost is no answer
			kind = ask(host);
		if(!kind.empty())
			consoleAnswered(host, kind == "ps5");
		else
		{
			const std::lock_guard<std::mutex> lock(mutex);
			Known &its = consoles[host];
			if(its.answers == before) // nobody else heard it meanwhile
			{
				if(its.answered == "ps5") // another may have its address by now; a PS4 is not taken for less
					its.answered.clear();
				its.askAgainMs = monotonicMillis() + 60000;
			}
		}
	}
	const std::lock_guard<std::mutex> lock(mutex);
	Known &its = consoles[host];
	const std::string kind = saidBy(its).kind;
	const bool takes = kind == "ps5" || (kind.empty() && its.looked);
	if(kind == "ps4" && !its.refused)
		logWarning("Port 9090 is not asked at " + host + ": it is saved as a PS5, and what answers there is a PS4's.");
	its.refused = kind == "ps4";
	return takes;
}

} // namespace orbislink::provider
