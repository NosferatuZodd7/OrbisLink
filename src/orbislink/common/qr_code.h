// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <string>
#include <vector>

namespace orbislink {

// The QR code of a short text, from ISO/IEC 18004: byte mode, error correction
// M. A square of rows, true is dark, without the quiet zone.
// shortcut: versions 1 to 3, 42 bytes (empty past them), enough for
// "http://<IPv4>:<port>/"; from version 4 on the correction comes in blocks.
std::vector<std::vector<bool>> qrCode(const std::string &text);

} // namespace orbislink
