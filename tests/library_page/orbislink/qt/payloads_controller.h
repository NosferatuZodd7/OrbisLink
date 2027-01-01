// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The payloads page as the library uses it: it asks nothing here.
#pragma once

#include <QString>

#include <cstdint>
#include <vector>

namespace orbislink {

class PayloadsController
{
public:
	static QString firmwareQuestion(const std::vector<uint8_t> &, uint16_t) { return {}; }
};

} // namespace orbislink
