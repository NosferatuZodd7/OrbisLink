// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/ftp/ftp_stream.h"

#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"
#include "orbislink/ftp/ftp_options.h"
#include "orbislink/net/curl_global.h"
#include "orbislink/net/socket_compat.h"

#include <algorithm>

namespace orbislink {

namespace {

constexpr size_t kBufferBytes = 1024 * 1024;
// How long the "226" is waited for with the whole file here: only the login
// depends on it, and libcurl waits inside one call, with the last bytes held.
constexpr long kLastWordSeconds = 1;

// libcurl says QUIT on a connection at rest and waits for the answer: a
// console gone by then would hold this for half a minute. Only while the
// handle is still in the multi one: after that it does not tell its socket.
void hangUp(CURL *easy)
{
	curl_socket_t control = CURL_SOCKET_BAD;
	if(curl_easy_getinfo(easy, CURLINFO_ACTIVESOCKET, &control) == CURLE_OK && control != CURL_SOCKET_BAD)
		::shutdown(control, 2);
}

} // namespace

FtpStream::FtpStream(const FtpClient::Config &config, const std::string &remotePath, int64_t size)
	: size_(size), idleSeconds_(static_cast<long>(config.idleTimeoutSeconds))
{
	static_assert(sizeof(errorBuffer_) >= CURL_ERROR_SIZE, "libcurl writes that much");
	ensureCurlGlobal();
	buffer_.reserve(kBufferBytes);
	multi_ = curl_multi_init();
	easy_ = curl_easy_init();
	CURL *curl = static_cast<CURL *>(easy_);
	applyCommonOptions(curl, config, errorBuffer_, &cancelled_);
	curl_easy_setopt(curl, CURLOPT_URL, FtpClient(config).urlFor(normalizeRemotePath(remotePath)).c_str());
	curl_easy_setopt(curl, CURLOPT_BUFFERSIZE, 512L * 1024); // as FtpClient::download()
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, this);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, +[](char *data, size_t size, size_t count, void *stream) -> size_t {
		FtpStream *self = static_cast<FtpStream *>(stream);
		std::vector<uint8_t> &buffer = self->buffer_;
		// Bytes past the listed size are not held back: fill() waits for the end
		// there. The first ones show it is not the same file, no more are taken.
		const int64_t left = self->size_ - self->bufferStart_ - static_cast<int64_t>(buffer.size());
		if(left < 0)
			return 0;
		if(left > 0 && buffer.size() + size * count > kBufferBytes)
			return CURL_WRITEFUNC_PAUSE;
		buffer.insert(buffer.end(), data, data + size * count);
		if(left > 0 && static_cast<int64_t>(size * count) >= left)
			curl_easy_setopt(static_cast<CURL *>(self->easy_), CURLOPT_SERVER_RESPONSE_TIMEOUT, kLastWordSeconds);
		return size * count;
	});
	// What the system takes on its own while nobody reads: left to it, that
	// grows to tens of MiB on some.
	curl_easy_setopt(curl, CURLOPT_SOCKOPTFUNCTION, +[](void *, curl_socket_t sock, curlsocktype) -> int {
		const int bytes = 512 * 1024;
		setsockopt(sock, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char *>(&bytes), sizeof(bytes));
		return CURL_SOCKOPT_OK;
	});
	// At the end of the file libcurl waits for the "226" on its own, where
	// only this gets a cancel() through.
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(curl, CURLOPT_XFERINFODATA, this);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION,
		+[](void *self, curl_off_t, curl_off_t, curl_off_t, curl_off_t) -> int {
			return static_cast<FtpStream *>(self)->cancelled_.load() ? 1 : 0;
		});
}

FtpStream::~FtpStream()
{
	hangUp(static_cast<CURL *>(easy_));
	stop();
	curl_easy_cleanup(static_cast<CURL *>(easy_));
	curl_multi_cleanup(static_cast<CURLM *>(multi_));
}

void FtpStream::cancel()
{
	cancelled_.store(true);
	curl_multi_wakeup(static_cast<CURLM *>(multi_));
}

void FtpStream::start()
{
	stop();
	// A handle left while paused stays so in some versions of libcurl (8.18):
	// its next transfer never connects. A copy has the options and no past,
	// and a login at rest is the multi handle's.
	CURL *fresh = curl_easy_duphandle(static_cast<CURL *>(easy_));
	if(fresh)
	{
		curl_easy_cleanup(static_cast<CURL *>(easy_));
		easy_ = fresh;
	}
	errorBuffer_[0] = 0;
	// An answer that never comes, not only bytes that do not (libcurl's own: 2 minutes).
	curl_easy_setopt(static_cast<CURL *>(easy_), CURLOPT_SERVER_RESPONSE_TIMEOUT, idleSeconds_);
	curl_easy_setopt(static_cast<CURL *>(easy_), CURLOPT_RESUME_FROM_LARGE, static_cast<curl_off_t>(bufferStart_));
	curl_multi_add_handle(static_cast<CURLM *>(multi_), static_cast<CURL *>(easy_));
	openedAt_ = bufferStart_;
	open_ = true;
}

void FtpStream::stop()
{
	curl_multi_remove_handle(static_cast<CURLM *>(multi_), static_cast<CURL *>(easy_));
	open_ = false;
}

bool FtpStream::read(int64_t offset, size_t length, std::vector<uint8_t> *bytes)
{
	bytes->clear();
	error_.clear();
	if(offset < 0 || offset >= size_ || length == 0)
		return false;
	if(cancelled_.load())
	{
		error_ = QT_TRANSLATE_NOOP("Messages", "Operation cancelled.");
		return false;
	}
	const int64_t end = bufferStart_ + static_cast<int64_t>(buffer_.size());
	if(offset < bufferStart_ || offset > end)
	{
		stop();
		brokeOff_ = false;
	}
	if(offset < bufferStart_ || offset >= end)
	{
		buffer_.clear();
		bufferStart_ = offset;
	}
	while(buffer_.empty())
	{
		if(!open_)
			start();
		const bool second = brokeOff_;
		bool again = false;
		if(!fill(&again) && (second || !again))
		{
			brokeOff_ = false;
			return false;
		}
	}
	const auto from = buffer_.begin() + static_cast<std::ptrdiff_t>(offset - bufferStart_);
	bytes->assign(from, from + static_cast<std::ptrdiff_t>(std::min(length, static_cast<size_t>(buffer_.end() - from))));
	return true;
}

bool FtpStream::fill(bool *again)
{
	CURL *curl = static_cast<CURL *>(easy_);
	CURLM *multi = static_cast<CURLM *>(multi_);
	curl_easy_pause(curl, CURLPAUSE_CONT);
	for(;;)
	{
		int running = 0, left = 0;
		curl_multi_perform(multi, &running);
		const CURLMsg *over = curl_multi_info_read(multi, &left);
		const CURLcode code = over ? over->data.result : running ? CURLE_OK : CURLE_FAILED_INIT;
		if(cancelled_.load())
		{
			buffer_.clear();
			hangUp(curl);
			error_ = QT_TRANSLATE_NOOP("Messages", "Operation cancelled.");
			stop();
			return false;
		}
		const bool ended = over || code != CURLE_OK;
		const int64_t reached = bufferStart_ + static_cast<int64_t>(buffer_.size());
		// Only with the transfer begun: before, it is the whole file's, and none
		// (-1) from a server that does not say.
		curl_off_t rest = -1;
		if(!buffer_.empty())
			curl_easy_getinfo(curl, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &rest);
		if((rest >= 0 && openedAt_ + rest != size_) || reached > size_ || code == CURLE_BAD_DOWNLOAD_RESUME
			|| (ended && code == CURLE_OK && reached < size_))
		{
			buffer_.clear();
			hangUp(curl);
			error_ = "The file is not of the size the console listed: it changed since.";
			stop();
			return false;
		}
		if(ended)
			open_ = false;
		brokeOff_ = code != CURLE_OK && reached < size_;
		// At the end of the file, once the transfer is over too: the login stays for the next.
		if(!buffer_.empty() && (ended || reached < size_))
			return true;
		if(ended)
		{
			error_ = code == CURLE_FTP_COULDNT_USE_REST ? "The console's FTP server cannot start in the middle of a file."
				: errorBuffer_[0] ? errorBuffer_ : curl_easy_strerror(code);
			// The server's own answer, or a wait that was already long.
			*again = code != CURLE_FTP_COULDNT_USE_REST && code != CURLE_REMOTE_ACCESS_DENIED
				&& code != CURLE_REMOTE_FILE_NOT_FOUND && code != CURLE_OPERATION_TIMEDOUT;
			return false;
		}
		curl_multi_poll(multi, nullptr, 0, 1000, nullptr);
	}
}

} // namespace orbislink
