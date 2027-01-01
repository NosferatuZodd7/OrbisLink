// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/net/curl_global.h"

#include "orbislink/common/util.h"
#include "orbislink/net/socket_compat.h"

namespace orbislink {

namespace {

constexpr int kLookMs = 200; // between two looks at whether it is over

struct Kept
{
	CURLM *multi = nullptr;
	curl_socket_t atRest = CURL_SOCKET_BAD;
};

Kept *keptOf(CURL *curl)
{
	char *kept = nullptr;
	curl_easy_getinfo(curl, CURLINFO_PRIVATE, &kept);
	return reinterpret_cast<Kept *>(kept);
}

} // namespace

CURL *newCurl()
{
	ensureCurlGlobal();
	CURLM *multi = curl_multi_init();
	CURL *curl = multi ? curl_easy_init() : nullptr;
	if(!curl)
	{
		curl_multi_cleanup(multi);
		return nullptr;
	}
	Kept *kept = new Kept;
	kept->multi = multi;
	curl_easy_setopt(curl, CURLOPT_PRIVATE, kept);
	return curl;
}

void resetCurl(CURL *curl)
{
	Kept *kept = keptOf(curl);
	curl_easy_reset(curl);
	curl_easy_setopt(curl, CURLOPT_PRIVATE, kept);
}

void endCurl(CURL *curl)
{
	Kept *kept = keptOf(curl);
	// Before 8.10 or so libcurl says QUIT to an FTP server and waits up to two
	// minutes for the answer of a console that went to rest meanwhile.
	if(kept->atRest != CURL_SOCKET_BAD)
		::shutdown(kept->atRest, 2);
	curl_easy_cleanup(curl);
	curl_multi_cleanup(kept->multi);
	delete kept;
}

CURLcode runCurl(CURL *curl, const std::function<bool()> &over)
{
	Kept *kept = keptOf(curl);
	if(curl_multi_add_handle(kept->multi, curl) != CURLM_OK)
		return CURLE_FAILED_INIT;
	CURLcode code = CURLE_ABORTED_BY_CALLBACK;
	while(!over())
	{
		int running = 0, left = 0;
		if(curl_multi_perform(kept->multi, &running) != CURLM_OK)
		{
			code = CURLE_FAILED_INIT;
			break;
		}
		kept->atRest = CURL_SOCKET_BAD; // not before: until here the connection of the request before is still at rest
		if(!running)
		{
			const CURLMsg *end = curl_multi_info_read(kept->multi, &left);
			code = end ? end->data.result : CURLE_FAILED_INIT;
			// Told only while the handle is in the multi one.
			curl_easy_getinfo(curl, CURLINFO_ACTIVESOCKET, &kept->atRest);
			break;
		}
		curl_multi_poll(kept->multi, nullptr, 0, kLookMs, nullptr);
	}
	curl_multi_remove_handle(kept->multi, curl);
	return code;
}

static thread_local const std::atomic<bool> *threadOver = nullptr, *threadAlsoOver = nullptr;
static thread_local int threadGraceMs = 0;
static thread_local int64_t threadOverSinceMs = -1;

void endThisThreadsWorkWhen(const std::atomic<bool> *over, const std::atomic<bool> *orOver, int graceMs)
{
	threadOver = over;
	threadAlsoOver = orOver;
	threadGraceMs = graceMs;
	threadOverSinceMs = -1;
}

bool thisThreadsWorkIsOver()
{
	if(!(threadOver && threadOver->load()) && !(threadAlsoOver && threadAlsoOver->load()))
		return false;
	if(threadGraceMs <= 0)
		return true;
	if(threadOverSinceMs < 0)
		threadOverSinceMs = monotonicMillis();
	return monotonicMillis() - threadOverSinceMs > threadGraceMs;
}

} // namespace orbislink
