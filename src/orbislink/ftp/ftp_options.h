// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Internal to ftp/: what FtpClient and FtpStream set alike on a libcurl handle.

#include "orbislink/ftp/ftp_client.h"

#include <curl/curl.h>

namespace orbislink {

// Setup shared by every operation. It ends once `stopped` is true, which must outlive `curl`; a transfer that has a way
// of its own to be stopped sets that instead, afterwards.
void applyCommonOptions(CURL *curl, const FtpClient::Config &cfg, char *errorBuffer, const std::atomic<bool> *stopped);

} // namespace orbislink
