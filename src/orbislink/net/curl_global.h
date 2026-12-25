// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <curl/curl.h>

#include <functional>

namespace orbislink {

// libcurl's global set-up, done once for the whole program (HTTP and FTP
// alike) before the first handle. Older libcurls do not make
// curl_global_init safe to call from two threads; a function-local static
// runs it exactly once.
inline void ensureCurlGlobal()
{
	struct CurlGlobal
	{
		CurlGlobal() { curl_global_init(CURL_GLOBAL_DEFAULT); }
		~CurlGlobal() { curl_global_cleanup(); }
	};
	static CurlGlobal global;
	(void)global;
}

// A handle for runCurl(), with the connection it keeps for its next request;
// ended with endCurl() only. CURLOPT_PRIVATE is taken.
CURL *newCurl();
// Every option back to its default; the open connection stays.
void resetCurl(CURL *curl);
void endCurl(CURL *curl);

// curl_easy_perform(), given up within a moment of `over` being true, with
// CURLE_ABORTED_BY_CALLBACK. The progress function is not enough for that:
// libcurl 8.24 does not call it before the server's first answer.
CURLcode runCurl(CURL *curl, const std::function<bool()> &over);

} // namespace orbislink
