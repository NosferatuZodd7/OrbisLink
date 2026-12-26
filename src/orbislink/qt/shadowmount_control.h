// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/ftp/ftp_client.h"

#include <atomic>
#include <string>

namespace orbislink {

// ShadowMountPlus on a PS5: what puts homebrew and game folders or images on
// the home screen. Both ask it to look again after something new was put
// where it looks.
namespace shadowmount {

// Its API (port 10101), when it lets the network in (api_bind_address).
bool ask(const std::string &address, const std::string &route, const std::string &body);
// Started again, which scans everything at once: a new copy asks the one
// running to stop and takes over ("[RESTART]" in its main.c). Its file from
// the console (an enabler's payloads or plugins, the autoloader, PLDMGR) to
// the ELF loader. Without a copy there, the payload library's is downloaded only
// with `download` (the person agreed, having been told from where) and only
// when the list pins its SHA-256. Blocks: on a worker. Only ever on a click
// ("Start ShadowMountPlus again"): a silent API is never answered with a
// payload sent on its own.
enum class Restart { Started, NotOnConsole, Failed };
Restart restart(const FtpClient::Config &config, const std::string &address, const std::atomic<bool> *cancel,
	bool download);
// Asks its API to look now, retrying what it gave up on; false when the API
// did not answer (nothing else is tried).
bool rescan(const std::string &address);

} // namespace shadowmount
} // namespace orbislink
