// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace orbislink {

struct HttpResponse
{
	bool transportOk = false; // there was an HTTP reply (even if 4xx/5xx)
	long status = 0;
	std::string body;
	std::string error; // libcurl's message when transportOk == false
	// The reply was longer than RequestOptions::maxBytes: body is cut there
	// and transportOk is false.
	bool tooLarge = false;
	bool cancelled = false;
	// No server was reached at all (no internet, no DNS, no answer in time).
	bool unreachable = false;
	std::string redirect; // fetch() with followRedirects off: where it is sent on to
	int64_t modified = -1; // fetch(): its Last-Modified, seconds since 1970; -1 when not given
};

// Minimal HTTP client on top of libcurl, used by RpiClient and the service
// checks. It does not follow redirects or use the system proxies: requests
// always go to the console on the local network.
class HttpClient
{
public:
	explicit HttpClient(int timeoutMs = 10000) : timeoutMs_(timeoutMs) {}

	void setTimeoutMs(int timeoutMs) { timeoutMs_ = timeoutMs; }
	int timeoutMs() const { return timeoutMs_; }

	// For requests to the console: a reply longer than maxBytes is cut off
	// (tooLarge), and `cancel` turning true stops the request.
	struct RequestOptions
	{
		size_t maxBytes = 4u << 20;
		const std::atomic<bool> *cancel = nullptr;
	};

	HttpResponse post(const std::string &url, const std::string &body,
		const std::string &contentType = "application/json") const;
	HttpResponse post(const std::string &url, const std::string &body, const std::string &contentType,
		const RequestOptions &options) const;
	HttpResponse get(const std::string &url) const;
	HttpResponse get(const std::string &url, const RequestOptions &options) const;

	// Requests outside the local network (the GitHub API, for the update
	// check). Unlike get() above, this one follows redirects — a renamed
	// repository answers 301 — and takes custom headers.
	struct FetchOptions
	{
		bool followRedirects = true;
		// Set: a redirect to anything but https is refused, not followed.
		bool httpsRedirectsOnly = false;
		// A longer reply is cut off (tooLarge).
		size_t maxBytes = SIZE_MAX;
		std::vector<std::string> headers;
		// Set: the request stops ("cancelled") once it turns true.
		const std::atomic<bool> *cancel = nullptr;
		// Set: given up after so long connecting or with nothing coming, in place of a limit on the whole.
		int silenceSeconds = 0;
	};
	HttpResponse fetch(const std::string &url, const FetchOptions &options) const;

	struct DownloadResult
	{
		bool ok = false;
		long status = 0;
		std::string error;
		int64_t bytes = 0;
	};
	// Downloads to a file. Progress is called along the way and returning
	// false cancels. It always follows redirects: GitHub release assets live
	// on another domain.
	DownloadResult download(const std::string &url, const std::string &destinationPath,
		const std::function<bool(int64_t done, int64_t total)> &progress = nullptr) const;

	struct DownloadOptions
	{
		// Sent as the User-Agent ("OrbisLink" when empty): some stores only
		// answer their own.
		std::string userAgent;
		// What is in the file already is kept and the rest asked for; a
		// server that sends it all again gets it written from the start. A
		// download that breaks keeps what came, for the next try.
		bool resume = false;
		// As in FetchOptions.
		bool httpsRedirectsOnly = false;
		int silenceSeconds = 60;
	};
	// With progress counting what the file already had.
	DownloadResult download(const std::string &url, const std::string &destinationPath,
		const std::function<bool(int64_t done, int64_t total)> &progress, const DownloadOptions &options) const;

private:
	int timeoutMs_;
};

} // namespace orbislink
