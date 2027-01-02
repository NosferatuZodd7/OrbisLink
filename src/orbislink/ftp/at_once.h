// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <condition_variable>
#include <functional>
#include <mutex>

namespace orbislink {

// Several files at the same time, as many as a number says that may change meanwhile: more begin within a moment when it
// goes up; when it goes down those under way end, and no other begins. At one, all is done on the calling thread, one
// after another.
class AtOnce
{
public:
	using Work = std::function<void()>;

	explicit AtOnce(std::function<int()> most) : most_(std::move(most)) {}

	// Does what `next` gives, until it gives none with nothing of this run under way. One thread at a time asks it, so
	// what it does itself (a folder made before the files in it) is done before anything after it begins. None: nothing
	// can begin now; it is asked again as something ends, and every moment.
	// `inside`: called from a work of another run of this same object, whose place it goes on with.
	void run(const std::function<Work()> &next, bool inside = false);

private:
	struct Run;
	bool take(const Run &run);
	void give();
	bool tooMany();
	Work begin(Run &run);
	void end(Run &run);
	void help(Run &run, int number);

	std::function<int()> most_;
	std::mutex mutex_;
	std::condition_variable changed_;
	int busy_ = 0;
};

} // namespace orbislink
