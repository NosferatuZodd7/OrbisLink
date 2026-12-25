// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Internal to ftp/: what FtpClient and FtpStream set alike on a libcurl handle.

#include "orbislink/ftp/ftp_client.h"

#include <curl/curl.h>

namespace orbislink {

// Setup shared by every operation.
void applyCommonOptions(CURL *curl, const FtpClient::Config &cfg, char *errorBuffer);

} // namespace orbislink
