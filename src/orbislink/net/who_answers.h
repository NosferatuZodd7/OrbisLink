// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Whether the console that answers at an address is still the one the work is for, asked right before anything is changed there:
// a router hands addresses out again, and what was asked of one console would be done on another.
//
// Only a different host-id (what Remote Play's discovery answers) says that it is another console; for one whose own was never
// known, that of another in the list. One that does not answer is not known: then all goes on as before, and only the log says so.

#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <string>

namespace orbislink {

class WhoAnswers
{
public:
	struct Saved
	{
		std::string address; // where it is now
		std::string hostId;  // empty: never known
		std::string mac;     // the adapter it was seen answering from, if known
	};
	using Ask = std::function<std::string(const std::string &address)>; // the host-id that answers there, empty for none

	explicit WhoAnswers(Ask ask, std::function<int64_t()> now = {},
		std::function<std::map<std::string, std::string>()> neighbours = {});

	// The saved consoles, by their identifiers: in place of those known before. One that left the list is still checked, for what
	// it had under way.
	void know(std::map<std::string, Saved> consoles);
	// Told once each time another console starts to answer at one of those addresses, and what to do, from the thread that asked.
	void setOnAnother(std::function<void(const std::string &address, const std::string &why)> told) { told_ = std::move(told); }

	// Whether what is meant for that saved console may be done at `address` now, where it was when the work began; if not, `why`
	// says so. From any thread. It may take as long as asking does: a second, for a console that never answers.
	bool mayChange(const std::string &console, const std::string &address, std::string *why = nullptr);
	// The connection to that address was lost: whoever answers there next is asked who it is. From any thread.
	void askAgain(const std::string &address);
	// Whether that console is still in the list. From any thread.
	bool listed(const std::string &console) const;
	// The host-id last heard from there, empty for none.
	std::string lastAnswer(const std::string &address) const;

private:
	struct Answer
	{
		std::string id; // the last one heard
		int64_t untilMs = 0; // it is asked again from then on
		bool another = false;
		bool silent = false; // the last time it was asked
	};

	const Ask ask_;
	const std::function<int64_t()> now_;
	const std::function<std::map<std::string, std::string>()> neighbours_;
	std::function<void(const std::string &, const std::string &)> told_;
	mutable std::mutex mutex_;
	std::map<std::string, Saved> saved_, left_;
	std::map<std::string, Answer> answers_; // by address
	int known_ = 0;                         // how many times know() was told
};

} // namespace orbislink
