// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/net/http_client.h"

#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/net/curl_global.h"

#include <curl/curl.h>

#include <cstdio>
#include <cstring>
#include <filesystem>

namespace orbislink {

namespace {

struct CappedBody
{
	std::string *body = nullptr;
	size_t maxBytes = 0;
	bool tooLarge = false;
};

size_t cappedWrite(char *data, size_t size, size_t count, void *userdata)
{
	auto *out = static_cast<CappedBody *>(userdata);
	const size_t bytes = size * count;
	if(out->body->size() + bytes > out->maxBytes)
	{
		out->tooLarge = true;
		return 0; // curl stops: the reply has no business being this long
	}
	out->body->append(data, bytes);
	return bytes;
}

// The path of a URL, for the log: the console's address stays out of it.
std::string pathOf(const std::string &url)
{
	const size_t scheme = url.find("://");
	const size_t slash = url.find('/', scheme == std::string::npos ? 0 : scheme + 3);
	return slash == std::string::npos ? std::string("/") : url.substr(slash);
}

HttpResponse perform(const std::string &url, const std::string *body,
	const std::string &contentType, int timeoutMs, const HttpClient::RequestOptions &options)
{
	HttpResponse response;
	CappedBody capped { &response.body, options.maxBytes, false };

	CURL *curl = newCurl();
	if(!curl)
	{
		response.error = "could not initialise libcurl";
		return response;
	}

	struct curl_slist *headers = nullptr;
	if(body)
		headers = curl_slist_append(headers, ("Content-Type: " + contentType).c_str());
	headers = curl_slist_append(headers, "Accept: application/json");
	headers = curl_slist_append(headers, "Expect:"); // evita o 100-continue

	curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
	curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, cappedWrite);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &capped);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(timeoutMs));
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(timeoutMs));
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_PROXY, "");
	curl_easy_setopt(curl, CURLOPT_USERAGENT, "OrbisLink/0.1");
	// A console's address only: a redirect elsewhere is an answer, not followed.
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
	if(body)
	{
		curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body->c_str());
		curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body->size()));
	}

	const int64_t takenByMs = monotonicMillis() + 3000;
	const CURLcode code = runCurl(curl, [&] {
		curl_off_t connected = 0;
		return (options.cancel && options.cancel->load())
			|| (thisThreadsWorkIsOver() && monotonicMillis() > takenByMs
				&& curl_easy_getinfo(curl, CURLINFO_CONNECT_TIME_T, &connected) == CURLE_OK && connected == 0);
	});
	response.unreachable = code == CURLE_COULDNT_CONNECT || code == CURLE_OPERATION_TIMEDOUT;
	if(code == CURLE_OK)
	{
		response.transportOk = true;
		curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response.status);
	}
	else if(capped.tooLarge)
	{
		response.tooLarge = true;
		response.error = "response too large";
	}
	else if(code == CURLE_ABORTED_BY_CALLBACK)
	{
		response.cancelled = true;
		response.error = "cancelled";
	}
	else
		response.error = curl_easy_strerror(code);

	curl_slist_free_all(headers);
	endCurl(curl);
	return response;
}

std::FILE *openFile(const std::string &path, const char *mode)
{
	std::FILE *file = nullptr;
#ifdef _WIN32
	const std::wstring wideMode(mode, mode + std::strlen(mode));
	if(_wfopen_s(&file, std::filesystem::u8path(path).c_str(), wideMode.c_str()) != 0)
		file = nullptr;
#else
	file = std::fopen(path.c_str(), mode);
#endif
	return file;
}

void removeFile(const std::string &path)
{
	std::error_code ignored;
	std::filesystem::remove(std::filesystem::u8path(path), ignored);
}

struct DownloadState
{
	std::FILE *file = nullptr;
	const std::string *path = nullptr;
	CURL *curl = nullptr;
	int64_t written = 0;
	// What the file had before (a download going on from there), until the
	// server shows it sends the whole file again.
	int64_t from = 0;
	bool answerSeen = false;
	bool writeFailed = false;
	const std::function<bool(int64_t, int64_t)> *progress = nullptr;
	bool cancelled = false;
};

size_t downloadWrite(char *data, size_t size, size_t count, void *userdata)
{
	auto *state = static_cast<DownloadState *>(userdata);
	const size_t bytes = size * count;
	if(!state->answerSeen)
	{
		state->answerSeen = true;
		long status = 0;
		curl_easy_getinfo(state->curl, CURLINFO_RESPONSE_CODE, &status);
		// Asked for the rest, it sends everything: from the start.
		if(state->from > 0 && status == 200)
		{
			std::fclose(state->file);
			state->file = openFile(*state->path, "wb");
			state->from = 0;
			if(!state->file)
			{
				state->writeFailed = true;
				return 0;
			}
		}
	}
	if(std::fwrite(data, 1, bytes, state->file) != bytes)
	{
		state->writeFailed = true;
		return 0; // the write failed: curl stops
	}
	state->written += static_cast<int64_t>(bytes);
	return bytes;
}

int downloadProgress(void *userdata, curl_off_t total, curl_off_t done, curl_off_t, curl_off_t)
{
	auto *state = static_cast<DownloadState *>(userdata);
	if(!state->progress || !*state->progress)
		return 0;
	// Until the server answered, what the file had is not known to stay.
	const int64_t had = state->answerSeen ? state->from : 0;
	const int64_t whole = total > 0 ? static_cast<int64_t>(total) + had : 0;
	if(!(*state->progress)(static_cast<int64_t>(done) + had, whole))
	{
		state->cancelled = true;
		return 1; // non-zero aborts the transfer
	}
	return 0;
}

CURLcode redirectToHttpsOnly(CURL *curl)
{
#if LIBCURL_VERSION_NUM >= 0x075500
	return curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
#else
	return curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, static_cast<long>(CURLPROTO_HTTPS));
#endif
}

} // namespace

HttpResponse HttpClient::fetch(const std::string &url, const FetchOptions &options) const
{
	logDebug("HTTP GET (external) " + url);
	HttpResponse response;
	CappedBody capped { &response.body, options.maxBytes, false };

	CURL *curl = newCurl();
	if(!curl)
	{
		response.error = "could not initialise libcurl";
		return response;
	}

	struct curl_slist *headers = nullptr;
	for(const std::string &header : options.headers)
		headers = curl_slist_append(headers, header.c_str());

	curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
	if(headers)
		curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, cappedWrite);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &capped);
	const bool whole = options.silenceSeconds <= 0;
	curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, whole ? static_cast<long>(timeoutMs_) : 0L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, whole ? static_cast<long>(timeoutMs_) : options.silenceSeconds * 1000L);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, whole ? 0L : 1L);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, whole ? 0L : static_cast<long>(options.silenceSeconds));
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, "OrbisLink");
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, options.followRedirects ? 1L : 0L);
	curl_easy_setopt(curl, CURLOPT_FILETIME, 1L);
	curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
	// Certificate verification stays at its default, on: this goes to the
	// internet, unlike the rest of the client.
	curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
	curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);

	CURLcode code = options.httpsRedirectsOnly ? redirectToHttpsOnly(curl) : CURLE_OK;
	if(code == CURLE_OK)
		code = runCurl(curl, [&] { return options.cancel && options.cancel->load(); });
	curl_off_t modified = -1;
	const char *redirect = nullptr;
	if(curl_easy_getinfo(curl, CURLINFO_FILETIME_T, &modified) == CURLE_OK)
		response.modified = static_cast<int64_t>(modified);
	if(curl_easy_getinfo(curl, CURLINFO_REDIRECT_URL, &redirect) == CURLE_OK && redirect)
		response.redirect = redirect;
	response.unreachable = code == CURLE_COULDNT_RESOLVE_PROXY || code == CURLE_COULDNT_RESOLVE_HOST
		|| code == CURLE_COULDNT_CONNECT || (code == CURLE_OPERATION_TIMEDOUT && response.body.empty());
	if(code == CURLE_OK)
	{
		response.transportOk = true;
		curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response.status);
	}
	else if(capped.tooLarge)
	{
		response.tooLarge = true;
		response.error = "response too large";
	}
	else
	{
		response.cancelled = options.cancel && options.cancel->load();
		response.error = response.cancelled ? "cancelled" : curl_easy_strerror(code);
	}

	if(headers)
		curl_slist_free_all(headers);
	endCurl(curl);
	return response;
}

HttpClient::DownloadResult HttpClient::download(const std::string &url,
	const std::string &destinationPath,
	const std::function<bool(int64_t done, int64_t total)> &progress) const
{
	return download(url, destinationPath, progress, DownloadOptions());
}

HttpClient::DownloadResult HttpClient::download(const std::string &url, const std::string &destinationPath,
	const std::function<bool(int64_t done, int64_t total)> &progress, const DownloadOptions &options) const
{
	logInfo("Downloading " + url + " to " + destinationPath);
	DownloadResult result;

	DownloadState state;
	state.progress = &progress;
	state.path = &destinationPath;
	if(options.resume)
	{
		std::FILE *existing = openFile(destinationPath, "rb");
		if(existing)
		{
			std::fseek(existing, 0, SEEK_END);
			state.from = static_cast<int64_t>(std::ftell(existing));
			std::fclose(existing);
		}
	}
	state.file = openFile(destinationPath, state.from > 0 ? "ab" : "wb");
	if(!state.file)
	{
		result.error = "could not write to " + destinationPath;
		return result;
	}

	CURL *curl = newCurl();
	if(!curl)
	{
		std::fclose(state.file);
		result.error = "could not initialise libcurl";
		return result;
	}
	state.curl = curl;

	struct curl_slist *headers = curl_slist_append(nullptr, "Accept: application/octet-stream");
	curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
	curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, downloadWrite);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &state);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, downloadProgress);
	curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &state);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
	// No total TIMEOUT: an 80 MB installer on a weak connection takes as long
	// as it takes. What is watched is the connection stopping altogether.
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(timeoutMs_));
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, static_cast<long>(options.silenceSeconds));
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, options.userAgent.empty() ? "OrbisLink" : options.userAgent.c_str());
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 10L);
	curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
	curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
	if(state.from > 0)
		curl_easy_setopt(curl, CURLOPT_RESUME_FROM_LARGE, static_cast<curl_off_t>(state.from));

	// Before the answer the progress function may not be called: asked here.
	CURLcode code = options.httpsRedirectsOnly ? redirectToHttpsOnly(curl) : CURLE_OK;
	if(code == CURLE_OK)
		code = runCurl(curl, [&] { return !state.answerSeen && downloadProgress(&state, 0, 0, 0, 0) != 0; });
	curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &result.status);
	curl_slist_free_all(headers);
	endCurl(curl);
	if(state.file)
		std::fclose(state.file);

	result.bytes = state.from + state.written;
	if(state.cancelled)
	{
		result.error = "cancelled";
		// Kept when it can go on from there next time.
		if(!options.resume)
			removeFile(destinationPath);
		return result;
	}
	// What was there already is the whole file or more than the server has
	// (416), or the server cannot send a part (curl stops at its 200): from
	// the start.
	if(state.from > 0 && (result.status == 416 || code == CURLE_RANGE_ERROR))
	{
		removeFile(destinationPath);
		DownloadOptions again = options;
		again.resume = false;
		return download(url, destinationPath, progress, again);
	}
	if(code != CURLE_OK)
	{
		result.error = state.writeFailed ? "could not write to " + destinationPath : curl_easy_strerror(code);
		// What came is kept to go on from, unless it is not the file at all.
		if(!options.resume || result.status >= 400 || state.writeFailed)
			removeFile(destinationPath);
		return result;
	}
	if(result.status >= 400)
	{
		result.error = "the server answered " + std::to_string(result.status);
		removeFile(destinationPath);
		return result;
	}
	result.ok = true;
	return result;
}

HttpResponse HttpClient::post(const std::string &url, const std::string &body,
	const std::string &contentType) const
{
	return post(url, body, contentType, RequestOptions());
}

HttpResponse HttpClient::post(const std::string &url, const std::string &body, const std::string &contentType,
	const RequestOptions &options) const
{
	// Neither the console's address nor the body (a title id, a path) goes to the log.
	logDebug("HTTP POST " + pathOf(url));
	return perform(url, &body, contentType, timeoutMs_, options);
}

HttpResponse HttpClient::get(const std::string &url) const
{
	return get(url, RequestOptions());
}

HttpResponse HttpClient::get(const std::string &url, const RequestOptions &options) const
{
	logDebug("HTTP GET " + pathOf(url));
	return perform(url, nullptr, std::string(), timeoutMs_, options);
}

} // namespace orbislink
