// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Thin layer over BSD sockets/Winsock so the rest of the core has no
// scattered #ifdefs. Windows is the main platform (§1); Linux/macOS use the
// same POSIX paths.

#ifdef _WIN32
#	ifndef WIN32_LEAN_AND_MEAN
#		define WIN32_LEAN_AND_MEAN
#	endif
#	include <winsock2.h>
#	include <ws2tcpip.h>
#	include <iphlpapi.h>
using socket_t = SOCKET;
#	define ORBISLINK_INVALID_SOCKET INVALID_SOCKET
#else
#	include <arpa/inet.h>
#	include <errno.h>
#	include <fcntl.h>
#	include <ifaddrs.h>
#	include <net/if.h>
#	include <netdb.h>
#	include <netinet/in.h>
#	include <netinet/tcp.h>
#	include <sys/select.h>
#	include <sys/socket.h>
#	include <unistd.h>
using socket_t = int;
#	define ORBISLINK_INVALID_SOCKET (-1)
#endif

#include <cstdint>
#include <atomic>
#include <string>

namespace orbislink {

// Initialises Winsock only once (no-op outside Windows).
void initSocketsOnce();

void closeSocketHandle(socket_t sock);
bool setSocketNonBlocking(socket_t sock, bool nonBlocking);
int lastSocketError();
std::string socketErrorString(int error);

// What select() takes as its first argument for this one socket (ignored
// by Winsock).
inline int selectFirstArgument(socket_t sock)
{
#ifdef _WIN32
	(void)sock;
	return 0;
#else
	return static_cast<int>(sock) + 1;
#endif
}

// A TCP connection to host:port, given up after `timeoutMs` or as soon as
// `*cancel` turns true (seen within 100 ms); connected and back in blocking
// mode, or ORBISLINK_INVALID_SOCKET. `*refused`: the other side said that
// nothing listens there; false when it only never answered.
socket_t connectTcp(const std::string &host, uint16_t port, int timeoutMs,
	const std::atomic<bool> *cancel = nullptr, bool *refused = nullptr);

} // namespace orbislink
