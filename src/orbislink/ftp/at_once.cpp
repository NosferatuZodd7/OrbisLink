// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/ftp/at_once.h"

#include "orbislink/ftp/ftp_client.h"

#include <atomic>
#include <chrono>
#include <thread>

namespace orbislink {

namespace {
// How often the number is looked at, and `next` asked again, with nothing ending meanwhile.
constexpr std::chrono::milliseconds kLook(200);
} // namespace

struct AtOnce::Run
{
	explicit Run(const std::function<Work()> &next_) : next(next_) {}
	const std::function<Work()> &next;
	std::mutex order;
	int under = 0; // under `order`
	std::atomic<bool> over { false };
};

// False: the run was over first.
bool AtOnce::take(const Run &run)
{
	std::unique_lock<std::mutex> lock(mutex_);
	while(busy_ >= most_())
	{
		if(run.over)
			return false;
		changed_.wait_for(lock, kLook);
	}
	++busy_;
	return true;
}

void AtOnce::give()
{
	{
		std::lock_guard<std::mutex> lock(mutex_);
		--busy_;
	}
	changed_.notify_all();
}

bool AtOnce::tooMany()
{
	std::lock_guard<std::mutex> lock(mutex_);
	return busy_ > most_();
}

AtOnce::Work AtOnce::begin(Run &run)
{
	std::lock_guard<std::mutex> lock(run.order);
	Work work = run.over ? Work() : run.next();
	if(work)
		++run.under;
	else if(run.under == 0)
		run.over = true;
	return work;
}

void AtOnce::end(Run &run)
{
	{
		std::lock_guard<std::mutex> lock(run.order);
		--run.under;
	}
	// Under its mutex, so that whoever looked just before is already waiting.
	std::lock_guard<std::mutex> lock(mutex_);
	changed_.notify_all();
}

void AtOnce::help(Run &run, int number)
{
	std::thread another; // one more only once this one has work: a run of one file costs one idle thread, not nine
	while(!run.over && take(run))
	{
		for(Work work = begin(run); work; work = tooMany() ? Work() : begin(run))
		{
			if(number < FtpClient::kMostAtOnce && !another.joinable())
				another = std::thread([this, &run, number]() { help(run, number + 1); });
			work();
			work = nullptr; // what it holds is let go before more begins
			end(run);
		}
		give();
		std::unique_lock<std::mutex> lock(mutex_);
		if(!run.over)
			changed_.wait_for(lock, kLook);
	}
	if(another.joinable())
		another.join();
}

void AtOnce::run(const std::function<Work()> &next, bool inside)
{
	Run run(next);
	if(!inside)
		take(run);
	std::thread helper([this, &run]() { help(run, 2); });
	while(!run.over)
	{
		if(Work work = begin(run))
		{
			work();
			work = nullptr;
			end(run);
			if(!tooMany())
				continue;
		}
		else if(run.over)
			break;
		// The place is another's while nothing of this run can begin; and it is had again to go on.
		give();
		{
			std::unique_lock<std::mutex> lock(mutex_);
			changed_.wait_for(lock, kLook);
		}
		std::unique_lock<std::mutex> lock(mutex_);
		while(busy_ >= most_() && !run.over)
			changed_.wait_for(lock, kLook);
		++busy_;
	}
	{
		std::lock_guard<std::mutex> lock(mutex_);
		changed_.notify_all();
	}
	helper.join();
	if(!inside)
		give();
}

} // namespace orbislink
