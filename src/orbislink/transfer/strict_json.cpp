// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/transfer/strict_json.h"

#include "orbislink/transfer/transfer_names.h"

namespace orbislink::transfer {

namespace {

class Reader
{
public:
	Reader(const std::string &text, int maxDepth) : s_(text), maxDepth_(maxDepth) {}

	bool document(StrictJson *out)
	{
		space();
		if(!value(out, 1))
			return false;
		space();
		return i_ == s_.size();
	}

private:
	void space()
	{
		while(i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\n' || s_[i_] == '\r'))
			++i_;
	}

	bool literal(const char *word)
	{
		const std::string w(word);
		if(s_.compare(i_, w.size(), w) != 0)
			return false;
		i_ += w.size();
		return true;
	}

	bool value(StrictJson *out, int depth)
	{
		if(i_ >= s_.size())
			return false;
		const char c = s_[i_];
		if(c == '{' || c == '[')
		{
			if(depth > maxDepth_)
				return false;
			return c == '{' ? object(out, depth) : array(out, depth);
		}
		if(c == '"')
		{
			out->type = StrictJson::Type::String;
			return string(&out->text, &out->loneSurrogate);
		}
		if(c == 't' || c == 'f')
		{
			out->type = StrictJson::Type::Bool;
			out->boolean = c == 't';
			return literal(c == 't' ? "true" : "false");
		}
		if(c == 'n')
		{
			out->type = StrictJson::Type::Null;
			return literal("null");
		}
		return number(out);
	}

	bool object(StrictJson *out, int depth)
	{
		out->type = StrictJson::Type::Object;
		++i_;
		space();
		if(i_ < s_.size() && s_[i_] == '}')
		{
			++i_;
			return true;
		}
		for(;;)
		{
			space();
			if(i_ >= s_.size() || s_[i_] != '"')
				return false;
			std::string name;
			bool lone = false;
			if(!string(&name, &lone))
				return false;
			out->memberNameLoneSurrogate = out->memberNameLoneSurrogate || lone;
			for(const auto &member : out->members)
				if(member.first == name)
					return false; // a member name twice, compared after unescaping
			space();
			if(i_ >= s_.size() || s_[i_] != ':')
				return false;
			++i_;
			space();
			StrictJson item;
			if(!value(&item, depth + 1))
				return false;
			out->members.emplace_back(std::move(name), std::move(item));
			space();
			if(i_ < s_.size() && s_[i_] == ',')
			{
				++i_;
				continue;
			}
			if(i_ < s_.size() && s_[i_] == '}')
			{
				++i_;
				return true;
			}
			return false;
		}
	}

	bool array(StrictJson *out, int depth)
	{
		out->type = StrictJson::Type::Array;
		++i_;
		space();
		if(i_ < s_.size() && s_[i_] == ']')
		{
			++i_;
			return true;
		}
		for(;;)
		{
			space();
			StrictJson item;
			if(!value(&item, depth + 1))
				return false;
			out->items.push_back(std::move(item));
			space();
			if(i_ < s_.size() && s_[i_] == ',')
			{
				++i_;
				continue;
			}
			if(i_ < s_.size() && s_[i_] == ']')
			{
				++i_;
				return true;
			}
			return false;
		}
	}

	bool hex4(unsigned *out)
	{
		if(s_.size() - i_ < 4)
			return false;
		unsigned v = 0;
		for(int k = 0; k < 4; ++k)
		{
			const char c = s_[i_++];
			v <<= 4;
			if(c >= '0' && c <= '9')
				v |= static_cast<unsigned>(c - '0');
			else if(c >= 'a' && c <= 'f')
				v |= static_cast<unsigned>(c - 'a' + 10);
			else if(c >= 'A' && c <= 'F')
				v |= static_cast<unsigned>(c - 'A' + 10);
			else
				return false;
		}
		*out = v;
		return true;
	}

	static void put(std::string *out, char32_t cp)
	{
		if(cp >= 0xD800 && cp <= 0xDFFF)
		{
			// Kept as its three bytes (WTF-8) so that no UTF-8 check passes it.
			out->push_back(static_cast<char>(0xE0 | (cp >> 12)));
			out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
			out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
			return;
		}
		*out += encodeUtf8({ cp });
	}

	bool string(std::string *out, bool *lone)
	{
		++i_; // the opening quote
		while(i_ < s_.size())
		{
			const unsigned char c = static_cast<unsigned char>(s_[i_]);
			if(c == '"')
			{
				++i_;
				return true;
			}
			if(c < 0x20)
				return false;
			if(c != '\\')
			{
				out->push_back(static_cast<char>(c));
				++i_;
				continue;
			}
			++i_;
			if(i_ >= s_.size())
				return false;
			const char e = s_[i_++];
			switch(e)
			{
				case '"': out->push_back('"'); break;
				case '\\': out->push_back('\\'); break;
				case '/': out->push_back('/'); break;
				case 'b': out->push_back('\b'); break;
				case 'f': out->push_back('\f'); break;
				case 'n': out->push_back('\n'); break;
				case 'r': out->push_back('\r'); break;
				case 't': out->push_back('\t'); break;
				case 'u':
				{
					unsigned unit = 0;
					if(!hex4(&unit))
						return false;
					if(unit >= 0xD800 && unit <= 0xDBFF && s_.compare(i_, 2, "\\u") == 0)
					{
						const size_t back = i_;
						i_ += 2;
						unsigned low = 0;
						if(!hex4(&low))
							return false;
						if(low >= 0xDC00 && low <= 0xDFFF)
						{
							put(out, 0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00));
							break;
						}
						i_ = back; // not a pair: the high one is alone
					}
					if(unit >= 0xD800 && unit <= 0xDFFF)
						*lone = true;
					put(out, unit);
					break;
				}
				default: return false;
			}
		}
		return false;
	}

	bool number(StrictJson *out)
	{
		out->type = StrictJson::Type::Number;
		auto digit = [this]() { return i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9'; };
		bool negative = false;
		if(i_ < s_.size() && s_[i_] == '-')
		{
			negative = true;
			++i_;
		}
		if(!digit())
			return false;
		const size_t intStart = i_;
		if(s_[i_] == '0')
			++i_;
		else
			while(digit())
				++i_;
		const std::string integerPart = s_.substr(intStart, i_ - intStart);
		bool fraction = false;
		if(i_ < s_.size() && s_[i_] == '.')
		{
			++i_;
			if(!digit())
				return false;
			while(digit())
				++i_;
			fraction = true;
		}
		if(i_ < s_.size() && (s_[i_] == 'e' || s_[i_] == 'E'))
		{
			++i_;
			if(i_ < s_.size() && (s_[i_] == '+' || s_[i_] == '-'))
				++i_;
			if(!digit())
				return false;
			while(digit())
				++i_;
			fraction = true;
		}
		out->isInteger = !fraction && !(negative && integerPart == "0");
		if(out->isInteger && integerPart.size() <= 18)
		{
			int64_t v = 0;
			for(char d : integerPart)
				v = v * 10 + (d - '0');
			out->integer = negative ? -v : v;
			out->fits = true;
		}
		return true;
	}

	const std::string &s_;
	size_t i_ = 0;
	int maxDepth_;
};

} // namespace

const StrictJson *StrictJson::member(const std::string &name) const
{
	for(const auto &m : members)
		if(m.first == name)
			return &m.second;
	return nullptr;
}

bool parseStrictJson(const std::string &utf8, StrictJson *out, int maxDepth)
{
	std::vector<char32_t> scratch;
	if(!decodeUtf8(utf8, &scratch))
		return false;
	*out = StrictJson();
	return Reader(utf8, maxDepth).document(out);
}

} // namespace orbislink::transfer
