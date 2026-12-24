// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/common/log.h"
#include "orbislink/common/util.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <vector>
#include <ctime>
#include <iostream>
#include <regex>

namespace orbislink {

const char *logLevelName(LogLevel level)
{
	switch(level)
	{
		case LogLevel::Debug: return "DEBUG";
		case LogLevel::Info: return "INFO";
		case LogLevel::Warning: return "WARNING";
		case LogLevel::Error: return "ERROR";
		case LogLevel::Off: return "OFF";
	}
	return "?";
}

Logger &Logger::instance()
{
	static Logger logger;
	return logger;
}

void Logger::setLevel(LogLevel level)
{
	std::lock_guard<std::mutex> lock(mutex_);
	level_ = level;
}

LogLevel Logger::level() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return level_;
}

void Logger::setConsoleOutput(bool enabled)
{
	std::lock_guard<std::mutex> lock(mutex_);
	console_ = enabled;
}

void Logger::setSink(std::function<void(LogLevel, const std::string &)> sink)
{
	std::lock_guard<std::mutex> lock(mutex_);
	sink_ = std::move(sink);
}

bool Logger::setFile(const std::string &path, uint64_t maxBytes, int maxFiles)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if(file_.is_open())
		file_.close();
	path_ = path;
	maxBytes_ = maxBytes > 0 ? maxBytes : 1;
	maxFiles_ = maxFiles > 1 ? maxFiles : 1;
	file_.open(path_, std::ios::app | std::ios::binary);
	if(!file_.is_open())
		return false;
	file_.seekp(0, std::ios::end);
	written_ = static_cast<uint64_t>(file_.tellp());
	return true;
}

void Logger::rotateIfNeeded()
{
	if(path_.empty() || written_ < maxBytes_)
		return;
	file_.close();
	// orbislink.log -> orbislink.log.1 -> ... -> orbislink.log.(maxFiles_-1)
	std::string oldest = path_ + "." + std::to_string(maxFiles_ - 1);
	std::remove(oldest.c_str());
	for(int i = maxFiles_ - 2; i >= 1; --i)
	{
		std::string from = path_ + "." + std::to_string(i);
		std::string to = path_ + "." + std::to_string(i + 1);
		std::rename(from.c_str(), to.c_str());
	}
	std::string first = path_ + ".1";
	std::rename(path_.c_str(), first.c_str());
	file_.open(path_, std::ios::trunc | std::ios::binary);
	written_ = 0;
}

void Logger::log(LogLevel level, const std::string &message)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if(level < level_ || level_ == LogLevel::Off)
		return;

	auto now = std::chrono::system_clock::now();
	auto seconds = std::chrono::system_clock::to_time_t(now);
	auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
	std::tm tm {};
#ifdef _WIN32
	gmtime_s(&tm, &seconds);
#else
	gmtime_r(&seconds, &tm);
#endif
	char stamp[80];
	std::snprintf(stamp, sizeof(stamp), "%04d-%02d-%02d %02d:%02d:%02d.%03d", tm.tm_year + 1900,
		tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, static_cast<int>(millis));

	// Only a new message starts at the margin, with its time: words from a
	// console or a server cannot pass for a line of this log.
	// What else some viewers break a line at, and ESC, is left out before the
	// redaction, so that it splits no name either (U+0085, U+2028, U+2029 last).
	static const std::string dropped[] = { "\r", "\v", "\f", "\x1B", "\xC2\x85", "\xE2\x80\xA8", "\xE2\x80\xA9" };
	std::string plain;
	for(const char c : message)
	{
		plain += c;
		for(const std::string &mark : dropped)
			if(endsWith(plain, mark))
				plain.resize(plain.size() - mark.size());
	}
	std::string safe;
	for(const char c : redactSensitive(plain))
		safe += c == '\n' ? std::string("\n    ") : std::string(1, c);
	const std::string line = std::string(stamp) + " [" + logLevelName(level) + "] " + safe + "\n";

	if(console_)
	{
		std::ostream &out = level >= LogLevel::Warning ? std::cerr : std::cout;
		out << line;
		out.flush();
	}
	if(file_.is_open())
	{
		file_ << line;
		file_.flush();
		written_ += line.size();
		rotateIfNeeded();
	}
	recent_.push_back(line.substr(0, line.size() - 1));
	while(recent_.size() > recentCapacity_)
		recent_.pop_front();

	if(sink_)
		sink_(level, safe);
}

std::vector<std::string> Logger::recent(size_t max) const
{
	std::lock_guard<std::mutex> lock(mutex_);
	if(max == 0 || max >= recent_.size())
		return std::vector<std::string>(recent_.begin(), recent_.end());
	return std::vector<std::string>(recent_.end() - static_cast<long>(max), recent_.end());
}

void Logger::setRecentCapacity(size_t lines)
{
	std::lock_guard<std::mutex> lock(mutex_);
	recentCapacity_ = lines > 0 ? lines : 1;
	while(recent_.size() > recentCapacity_)
		recent_.pop_front();
}

void logDebug(const std::string &message) { Logger::instance().log(LogLevel::Debug, message); }
void logInfo(const std::string &message) { Logger::instance().log(LogLevel::Info, message); }
void logWarning(const std::string &message) { Logger::instance().log(LogLevel::Warning, message); }
void logError(const std::string &message) { Logger::instance().log(LogLevel::Error, message); }

std::string redactSensitive(const std::string &text)
{
	// Built once and inside a try: if this platform's regular expression
	// library refuses the pattern, redaction is lost but the app is not.
	// (Without this, a regex_error here would silently kill the process on
	// the first message written.)
	static const std::vector<std::regex> patterns = []() {
		std::vector<std::regex> compiled;
		try
		{
			// The name of a key or secret in key=value pairs or JSON. Its sign and value are looked for by hand
			// below: libstdc++ recurses once per character matched, and a long value overflowed the stack.
			compiled.emplace_back(
				R"re((account_?id|psn_?account_?id|rp_?key|rp_?regist_?key|regist_?key|remote_?play_?pin|login_?pin|morning|apssid|ap_?bssid|ap_?key|ap_?name|user_?credential|password|token|device_?secret|session_?key|pairing_?code)"?)re",
				std::regex::icase);
		}
		catch(const std::exception &)
		{
			compiled.clear();
		}
		return compiled;
	}();
	if(patterns.empty())
		return text;
	try
	{
		std::string out = text;
		for(const auto &re : patterns)
		{
			std::string masked;
			size_t at = 0;
			size_t from = 0;
			std::smatch found;
			while(std::regex_search(out.cbegin() + static_cast<std::ptrdiff_t>(from), out.cend(), found, re))
			{
				const size_t name = from + static_cast<size_t>(found.position(0));
				const size_t sign = out.find_first_not_of(" \t\r\n\v\f", name + static_cast<size_t>(found.length(0)));
				if(sign == std::string::npos || (out[sign] != ':' && out[sign] != '='))
				{
					from = name + 1; // two names can overlap
					continue;
				}
				size_t value = std::min(out.find_first_not_of(" \t\r\n\v\f", sign + 1), out.size());
				if(value < out.size() && out[value] == '"')
					++value;
				const size_t end = std::min(out.find_first_of("\",} \t\r\n\v\f", value), out.size());
				masked.append(out, at, value - at);
				if(end > value)
					masked += "[REDACTED]";
				at = from = end;
			}
			out = masked + out.substr(at);
		}
		return out;
	}
	catch(const std::exception &)
	{
		// A match can fail at run time (MSVC's complexity limit on a long
		// input): that one message is withheld, never written unredacted.
		return "(message withheld: it could not be redacted)";
	}
}

static std::string redactLineForSharing(const std::string &line);

std::string redactForSharing(const std::string &text, const std::vector<std::string> &names)
{
	// Line by line, so that one long input cannot exceed a regex library's
	// limits (MSVC throws error_complexity) and take the whole report with it:
	// a line that cannot be redacted is left out instead.
	std::string out;
	size_t start = 0;
	while(start <= text.size())
	{
		size_t end = text.find('\n', start);
		if(end == std::string::npos)
			end = text.size();
		out += redactLineForSharing(text.substr(start, end - start));
		if(end == text.size())
			break;
		out += '\n';
		start = end + 1;
	}
	for(const std::string &name : names)
	{
		const std::string wanted = toLower(trim(name));
		if(wanted.size() < 2)
			continue;
		std::string lowered = toLower(out);
		for(size_t at = lowered.find(wanted); at != std::string::npos; at = lowered.find(wanted, at + 6))
		{
			out.replace(at, wanted.size(), "[name]");
			lowered.replace(at, wanted.size(), "[name]");
		}
	}
	return out;
}

static std::string redactLineForSharing(const std::string &line)
{
	// libstdc++'s regex recurses once per character matched: a line of ~5000
	// characters overflows a 2 MB stack (mingw's default), a crash no catch
	// can stop. Longer lines are left out, as MSVC's complexity limit does.
	if(line.size() > 2048)
		return "(line left out: it could not be redacted)";
	std::string out = redactSensitive(line);
	try
	{
		// A whole IPv4 address (each part up to 255), but loopback, 0.0.0.0
		// and masks: what they say is not where anyone is.
		static const std::regex ipv4(R"((^|[^0-9.])((\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3}))(?![0-9]|\.[0-9]))");
		std::string result;
		auto last = out.cbegin();
		for(auto it = std::sregex_iterator(out.cbegin(), out.cend(), ipv4); it != std::sregex_iterator(); ++it)
		{
			const std::smatch &match = *it;
			bool address = true;
			for(int part = 3; part <= 6; ++part)
				address = address && std::stoi(match[part].str()) <= 255;
			const std::string first = match[3].str();
			const bool keep = !address || first == "127" || first == "255" || match[2].str() == "0.0.0.0";
			result.append(last, match[2].first);
			result += keep ? match[2].str() : "[ip]";
			last = match[2].second;
		}
		result.append(last, out.cend());
		out = result;

		static const std::vector<std::pair<std::regex, std::string>> rules = {
			{ std::regex(R"([A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,})"), "[email]" },
			{ std::regex(R"(\b[0-9A-Fa-f]{2}([:-])[0-9A-Fa-f]{2}(?:\1[0-9A-Fa-f]{2}){4}\b)"), "[mac]" },
			// Three colons or more, or "::" after a group (not a time of day,
			// not C++'s "a::b").
			{ std::regex(R"(\b(?:[0-9A-Fa-f]{1,4}:){3,7}[0-9A-Fa-f]{1,4}\b|\b(?:[0-9A-Fa-f]{1,4}:){1,7}:(?:[0-9A-Fa-f]{1,4}\b(?::[0-9A-Fa-f]{1,4}\b){0,6})?)"),
				"[ip]" },
			{ std::regex(R"(\b(?=[0-9A-Fa-f]*[A-Fa-f])(?=[0-9A-Fa-f]*[0-9])[0-9A-Fa-f]{12,}\b)"), "[id]" },
			{ std::regex(R"(\b[0-9]{15,20}\b)"), "[id]" },
			{ std::regex(R"((^|[^A-Za-z0-9+/])[A-Za-z0-9+/]{11}=(?!=))"), "$1[id]" },
			{ std::regex(R"((/(?:home|Users)/|[A-Za-z]:[\\/]Users[\\/])[^/\\\s]+)", std::regex::icase), "$1[user]" },
		};
		for(const auto &rule : rules)
			out = std::regex_replace(out, rule.first, rule.second);
	}
	catch(const std::exception &)
	{
		// Without the patterns, nothing would be scrubbed: better nothing at all.
		return "(line left out: it could not be redacted)";
	}
	return out;
}

} // namespace orbislink
