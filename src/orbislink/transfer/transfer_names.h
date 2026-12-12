// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// orbislink-transfer/1, names (spec section 7): tv_name and pc_name in the
// frames and announcements, console.name and account.name in the payload.

#include <cstdint>
#include <string>
#include <vector>

namespace orbislink::transfer {

// The Unicode version of the character classes (tools/transfer/gen_name_classes.py).
const char *unicodeVersion();

// Strict UTF-8 (RFC 3629: no overlong forms, no surrogates, nothing above
// U+10FFFF) into code points; false on anything else.
bool decodeUtf8(const std::string &bytes, std::vector<char32_t> *out);
std::string encodeUtf8(const std::vector<char32_t> &codePoints);

// Spec 7 for a name given as UTF-8 bytes: valid UTF-8, `minBytes`..`maxBytes`
// long, no forbidden character, no digit unless `digits`, and a visible
// character unless it is empty.
bool nameOk(const std::string &utf8, size_t minBytes, size_t maxBytes, bool digits);
// tv_name and pc_name: 1..96 bytes, no digits.
bool deviceNameOk(const std::string &utf8);

// Spec 8.3: what the PC sends as console.name ("" when nothing visible is
// left) and account.name ("PSN account" then) for a stored nickname or account
// label: forbidden characters removed, cut at a character boundary to 32 or
// 96 bytes. Invalid UTF-8 in the stored text counts as nothing left.
std::string payloadConsoleName(const std::string &stored);
std::string payloadAccountName(const std::string &stored);

// For showing a name anywhere (spec 7): the forbidden characters removed
// (invalid UTF-8 gives "").
std::string displayName(const std::string &utf8);

} // namespace orbislink::transfer
