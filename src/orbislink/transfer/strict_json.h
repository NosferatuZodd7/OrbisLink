// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A strict JSON reader (RFC 8259) for orbislink-transfer/1: it refuses what
// the protocol refuses (a member name twice in any object, NaN and the like,
// trailing data, invalid UTF-8) and keeps what the rules need to tell apart
// (an integer from 1.0, 1e0 and -0; a lone surrogate escape). The core's
// tolerant Json class accepts too much for this.

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace orbislink::transfer {

struct StrictJson
{
	enum class Type
	{
		Null,
		Bool,
		Number,
		String,
		Array,
		Object
	};

	Type type = Type::Null;
	bool boolean = false;
	// Number: an integer is written without fraction or exponent and is not
	// "-0"; `fits` when it is within int64_t, in `integer`.
	bool isInteger = false;
	bool fits = false;
	int64_t integer = 0;
	// String: UTF-8, with a lone surrogate escape kept as its three bytes
	// (which no UTF-8 check passes) and flagged.
	std::string text;
	bool loneSurrogate = false;
	std::vector<StrictJson> items;
	// Members in their order; a name with a lone surrogate is flagged too.
	std::vector<std::pair<std::string, StrictJson>> members;
	bool memberNameLoneSurrogate = false;

	const StrictJson *member(const std::string &name) const;
};

// The whole text must be one JSON value, with only JSON whitespace around it.
// `maxDepth`: containers nested deeper fail (the top-level one is depth 1).
bool parseStrictJson(const std::string &utf8, StrictJson *out, int maxDepth = 512);

} // namespace orbislink::transfer
