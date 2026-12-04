// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>

namespace orbislink {

// A queue between a thread that must never wait (the stream's) and one that
// may be slow (the one writing to disk). It has a limit, by count and by
// bytes: when full, what is pushed is dropped and counted, instead of making
// the stream wait or memory grow without end.
//
// T must have a `size_t bytes() const`.
template<typename T>
class BoundedQueue
{
public:
	BoundedQueue(size_t maxItems, size_t maxBytes) : maxItems_(maxItems), maxBytes_(maxBytes) {}

	// Never blocks. False when the item was dropped because the queue is full
	// or closed.
	bool tryPush(T item)
	{
		{
			std::lock_guard<std::mutex> lock(mutex_);
			if(closed_)
				return false;
			const size_t size = item.bytes();
			if(items_.size() >= maxItems_ || bytes_ + size > maxBytes_)
			{
				++dropped_;
				return false;
			}
			bytes_ += size;
			items_.push_back(std::move(item));
		}
		ready_.notify_one();
		return true;
	}

	// Waits up to `timeout` for an item. Empty when none came, or when the
	// queue is closed and has nothing left.
	std::optional<T> pop(std::chrono::milliseconds timeout)
	{
		std::unique_lock<std::mutex> lock(mutex_);
		ready_.wait_for(lock, timeout, [this]() { return !items_.empty() || closed_; });
		if(items_.empty())
			return std::nullopt;
		T item = std::move(items_.front());
		items_.pop_front();
		bytes_ -= item.bytes();
		return item;
	}

	// No more pushes; pop() still hands out what is left.
	void close()
	{
		{
			std::lock_guard<std::mutex> lock(mutex_);
			closed_ = true;
		}
		ready_.notify_all();
	}

	// Empty and open again, with these limits.
	void reopen(size_t maxItems, size_t maxBytes)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		maxItems_ = maxItems;
		maxBytes_ = maxBytes;
		closed_ = false;
		items_.clear();
		bytes_ = 0;
		dropped_ = 0;
	}

	bool closed() const
	{
		std::lock_guard<std::mutex> lock(mutex_);
		return closed_;
	}

	// How many pushes were dropped for lack of room.
	uint64_t dropped() const
	{
		std::lock_guard<std::mutex> lock(mutex_);
		return dropped_;
	}

	size_t size() const
	{
		std::lock_guard<std::mutex> lock(mutex_);
		return items_.size();
	}

private:
	size_t maxItems_;
	size_t maxBytes_;
	mutable std::mutex mutex_;
	std::condition_variable ready_;
	std::deque<T> items_;
	size_t bytes_ = 0;
	uint64_t dropped_ = 0;
	bool closed_ = false;
};

} // namespace orbislink
