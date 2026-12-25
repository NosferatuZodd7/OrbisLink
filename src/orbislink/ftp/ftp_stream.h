// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/ftp/ftp_client.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace orbislink {

// One file of the console read bit by bit, as a video is played: its transfer
// (RETR) stays open between reads, and a read elsewhere starts another there
// (REST).
//
// Nothing runs between two reads: libcurl only takes bytes off the connection
// inside read(), never more than 1.5 MiB ahead, and TCP itself holds the
// console back while the video is paused.
//
// libcurl keeps the login only of a transfer that reached the end of the file:
// one left halfway closes it, and the next logs in again. The old connection
// is always closed before the new one opens.
//
// Only for what is watched, never to keep or install a file: a server that
// takes REST and does not obey it passes unseen.
//
// read() and error() are for one thread at a time; cancel() for any. Neither
// may be running when it is destroyed.
class FtpStream
{
public:
	// `size`: the file's, as listed. A console that says another is refused.
	FtpStream(const FtpClient::Config &config, const std::string &remotePath, int64_t size);
	~FtpStream();
	FtpStream(const FtpStream &) = delete;
	FtpStream &operator=(const FtpStream &) = delete;

	// From 1 to `length` bytes from `offset`, as many as are at hand; waits
	// for the first. False, and no bytes, at the end of the file (error() is
	// empty) or when they cannot be read (it says why). A transfer that broke
	// off is taken up again where it was, once in a row.
	bool read(int64_t offset, size_t length, std::vector<uint8_t> *bytes);
	const std::string &error() const { return error_; }

	// The read under way returns false, and so does every one after it: at
	// once, or within a second at the end of the file (libcurl's own wait for
	// the console's "226").
	void cancel();

private:
	// Starts the transfer that brings what follows bufferStart_.
	void start();
	void stop();
	// Waits for bytes, for an empty buffer_. False: there will be none from
	// this transfer, error_ says why, and `again` whether another may do better.
	bool fill(bool *again);

	const int64_t size_;
	const long idleSeconds_;
	void *multi_ = nullptr;
	void *easy_ = nullptr;
	char errorBuffer_[256] = { 0 };
	bool open_ = false;         // a transfer is under way
	int64_t openedAt_ = 0;      // where in the file it began
	bool brokeOff_ = false;     // the last thing that happened was a transfer breaking off
	std::vector<uint8_t> buffer_;
	int64_t bufferStart_ = 0;   // where in the file buffer_ begins
	std::string error_;
	std::atomic<bool> cancelled_ { false };
};

} // namespace orbislink
