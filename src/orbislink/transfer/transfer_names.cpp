// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/transfer/transfer_names.h"

#include <algorithm>
#include <iterator>

namespace orbislink::transfer {

namespace {

struct Run
{
	char32_t first;
	char kind; // F forbidden, D digit, V visible, O allowed but not visible
};

const Run kRuns[] = {
#include "orbislink/transfer/name_classes.inc"
};

char kindOf(char32_t cp)
{
	const Run *end = std::end(kRuns);
	const Run *it = std::upper_bound(std::begin(kRuns), end, cp,
		[](char32_t value, const Run &run) { return value < run.first; });
	return it == std::begin(kRuns) ? 'F' : (it - 1)->kind;
}

size_t utf8Length(char32_t cp)
{
	return cp < 0x80 ? 1 : cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
}

bool hasVisible(const std::vector<char32_t> &text)
{
	return std::any_of(text.begin(), text.end(), [](char32_t cp) {
		const char kind = kindOf(cp);
		return kind == 'V' || kind == 'D';
	});
}

// Forbidden characters out, then cut at a character boundary to `limit` bytes.
std::vector<char32_t> cleaned(const std::string &stored, size_t limit)
{
	std::vector<char32_t> text;
	std::vector<char32_t> out;
	if(!decodeUtf8(stored, &text))
		return out;
	size_t bytes = 0;
	for(char32_t cp : text)
	{
		if(kindOf(cp) == 'F')
			continue;
		if(bytes + utf8Length(cp) > limit)
			break;
		bytes += utf8Length(cp);
		out.push_back(cp);
	}
	return out;
}

} // namespace

const char *unicodeVersion() { return ORBISLINK_TRANSFER_UNICODE_VERSION; }

bool decodeUtf8(const std::string &bytes, std::vector<char32_t> *out)
{
	out->clear();
	const auto *s = reinterpret_cast<const unsigned char *>(bytes.data());
	const size_t n = bytes.size();
	for(size_t i = 0; i < n;)
	{
		const unsigned char b = s[i];
		size_t extra = 0;
		char32_t cp = 0;
		char32_t min = 0;
		if(b < 0x80)
		{
			out->push_back(b);
			++i;
			continue;
		}
		if(b >= 0xC2 && b <= 0xDF)
		{
			extra = 1;
			cp = b & 0x1F;
			min = 0x80;
		}
		else if(b >= 0xE0 && b <= 0xEF)
		{
			extra = 2;
			cp = b & 0x0F;
			min = 0x800;
		}
		else if(b >= 0xF0 && b <= 0xF4)
		{
			extra = 3;
			cp = b & 0x07;
			min = 0x10000;
		}
		else
			return false;
		if(n - i <= extra)
			return false;
		for(size_t k = 1; k <= extra; ++k)
		{
			const unsigned char c = s[i + k];
			if((c & 0xC0) != 0x80)
				return false;
			cp = (cp << 6) | (c & 0x3F);
		}
		if(cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
			return false;
		out->push_back(cp);
		i += extra + 1;
	}
	return true;
}

std::string encodeUtf8(const std::vector<char32_t> &codePoints)
{
	std::string out;
	for(char32_t cp : codePoints)
	{
		if(cp < 0x80)
			out += static_cast<char>(cp);
		else if(cp < 0x800)
		{
			out += static_cast<char>(0xC0 | (cp >> 6));
			out += static_cast<char>(0x80 | (cp & 0x3F));
		}
		else if(cp < 0x10000)
		{
			out += static_cast<char>(0xE0 | (cp >> 12));
			out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
			out += static_cast<char>(0x80 | (cp & 0x3F));
		}
		else
		{
			out += static_cast<char>(0xF0 | (cp >> 18));
			out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
			out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
			out += static_cast<char>(0x80 | (cp & 0x3F));
		}
	}
	return out;
}

bool nameOk(const std::string &utf8, size_t minBytes, size_t maxBytes, bool digits)
{
	if(utf8.size() < minBytes || utf8.size() > maxBytes)
		return false;
	std::vector<char32_t> text;
	if(!decodeUtf8(utf8, &text))
		return false;
	for(char32_t cp : text)
	{
		const char kind = kindOf(cp);
		if(kind == 'F' || (kind == 'D' && !digits))
			return false;
	}
	return text.empty() || hasVisible(text);
}

bool deviceNameOk(const std::string &utf8) { return nameOk(utf8, 1, 96, false); }

std::string payloadConsoleName(const std::string &stored)
{
	const std::vector<char32_t> text = cleaned(stored, 32);
	return hasVisible(text) ? encodeUtf8(text) : std::string();
}

std::string payloadAccountName(const std::string &stored)
{
	const std::vector<char32_t> text = cleaned(stored, 96);
	return hasVisible(text) ? encodeUtf8(text) : std::string("PSN account");
}

std::string displayName(const std::string &utf8)
{
	return encodeUtf8(cleaned(utf8, utf8.size()));
}

} // namespace orbislink::transfer
