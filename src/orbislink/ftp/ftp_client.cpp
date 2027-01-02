// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/ftp/ftp_client.h"

#include "orbislink/common/installation.h"
#include "orbislink/common/log.h"
#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"
#include "orbislink/ftp/ftp_options.h"
#include "orbislink/net/curl_global.h"
#include "orbislink/net/send_budget.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <condition_variable>
#include <cstdlib>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <curl/curl.h>
#include <filesystem>
#include <fstream>
#include <list>
#include <map>
#include <regex>
#include <sstream>
#include <thread>

namespace orbislink {

namespace {

// Days since 1970-01-01 → year, month, day (Howard Hinnant's civil_from_days).
void civilFromDays(int64_t days, int *year, int *month, int *day)
{
	days += 719468;
	const int64_t era = (days >= 0 ? days : days - 146096) / 146097;
	const int64_t doe = days - era * 146097;
	const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
	const int64_t mp = (5 * doy + 2) / 153;
	*day = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
	*month = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
	*year = static_cast<int>(yoe + era * 400 + (*month <= 2 ? 1 : 0));
}

int64_t daysFromCivil(int year, int month, int day)
{
	year -= month <= 2 ? 1 : 0;
	const int64_t era = (year >= 0 ? year : year - 399) / 400;
	const int64_t yoe = year - era * 400;
	const int64_t doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
	const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return era * 146097 + doe - 719468;
}

// "20261117221300" (MLSD's modify, UTC) → seconds since 1970; 0 if unreadable.
int64_t machineTime(const std::string &text)
{
	if(text.size() < 14 || text.find_first_not_of("0123456789", 0) < 14)
		return 0;
	auto number = [&](size_t at, size_t length) { return std::atoi(text.substr(at, length).c_str()); };
	const int year = number(0, 4), month = number(4, 2), day = number(6, 2);
	if(year < 1970 || month < 1 || month > 12 || day < 1 || day > 31)
		return 0;
	return daysFromCivil(year, month, day) * 86400 + number(8, 2) * 3600 + number(10, 2) * 60 + number(12, 2);
}

// The same moment as LIST writes it: "Nov 17 22:13" within the last half
// year, "Nov 17 2024" before.
std::string listStyleTime(int64_t when, int64_t nowUnix)
{
	static const char *const months[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct",
		"Nov", "Dec" };
	int year = 0, month = 0, day = 0;
	civilFromDays(when / 86400, &year, &month, &day);
	char text[32];
	const bool recent = when <= nowUnix + 86400 && nowUnix - when < 180LL * 86400;
	if(recent)
	{
		const int64_t seconds = ((when % 86400) + 86400) % 86400;
		std::snprintf(text, sizeof(text), "%s %02d %02d:%02d", months[month - 1], day,
			static_cast<int>(seconds / 3600), static_cast<int>(seconds % 3600 / 60));
	}
	else
		std::snprintf(text, sizeof(text), "%s %02d %d", months[month - 1], day, year);
	return text;
}

// "0755" → "rwxr-xr-x", behind the kind ("d" or "-").
std::string permissionText(const std::string &mode, bool directory)
{
	std::string out(1, directory ? 'd' : '-');
	const std::string digits = mode.size() > 3 ? mode.substr(mode.size() - 3) : mode;
	if(digits.size() != 3 || digits.find_first_not_of("01234567") != std::string::npos)
		return std::string();
	for(const char digit : digits)
	{
		const int bits = digit - '0';
		out += (bits & 4) ? 'r' : '-';
		out += (bits & 2) ? 'w' : '-';
		out += (bits & 1) ? 'x' : '-';
	}
	return out;
}

void sortEntries(std::vector<FtpEntry> &entries)
{
	std::sort(entries.begin(), entries.end(), [](const FtpEntry &a, const FtpEntry &b) {
		if(a.isDirectory != b.isDirectory)
			return a.isDirectory;
		return toLower(a.name) < toLower(b.name);
	});
}

// Whether text can go into a raw FTP command line as it is.
bool safeInCommand(const std::string &text)
{
	return text.find_first_of(std::string("\r\n\0", 3)) == std::string::npos;
}

size_t appendToString(char *data, size_t size, size_t count, void *userdata)
{
	static_cast<std::string *>(userdata)->append(data, size * count);
	return size * count;
}

size_t writeToStream(char *data, size_t size, size_t count, void *userdata)
{
	auto *stream = static_cast<std::ofstream *>(userdata);
	stream->write(data, static_cast<std::streamsize>(size * count));
	return stream->good() ? size * count : 0;
}

size_t readFromStream(char *buffer, size_t size, size_t count, void *userdata)
{
	auto *stream = static_cast<std::ifstream *>(userdata);
	const size_t goes = sendBudget().take(size * count);
	stream->read(buffer, static_cast<std::streamsize>(goes));
	sendBudget().sent(static_cast<size_t>(stream->gcount()));
	return static_cast<size_t>(stream->gcount());
}

struct ProgressState
{
	FtpProgressCallback callback;
	const std::atomic<uint64_t> *generation = nullptr;
	uint64_t startedAt = 0;
	int64_t knownTotal = 0;
	int64_t offset = 0; // already on the other side before this transfer
	bool cancelled = false;
	std::atomic<int64_t> *answered = nullptr; // bytes moving: the server is there
};

int progressCallback(void *userdata, curl_off_t dlTotal, curl_off_t dlNow, curl_off_t ulTotal,
	curl_off_t ulNow)
{
	auto *state = static_cast<ProgressState *>(userdata);
	if(state->generation && state->generation->load() != state->startedAt)
	{
		state->cancelled = true;
		return 1; // aborts the transfer
	}
	if(state->answered && (ulNow > 0 || dlNow > 0))
		state->answered->store(monotonicMillis());
	const int64_t done = state->offset + (ulNow > 0 ? static_cast<int64_t>(ulNow) : static_cast<int64_t>(dlNow));
	int64_t total = ulTotal > 0 ? static_cast<int64_t>(ulTotal) : static_cast<int64_t>(dlTotal);
	if(total <= 0 || state->offset > 0)
		total = state->knownTotal;
	if(state->callback && !state->callback(done, total))
	{
		state->cancelled = true;
		return 1;
	}
	return 0;
}

// Field order of a Unix-style LIST:
// drwxr-xr-x  2 user group  4096 Jan 01 00:00 name with spaces
bool parseUnixLine(const std::string &line, FtpEntry *entry)
{
	if(line.size() < 10)
		return false;
	const char first = line[0];
	if(first != 'd' && first != '-' && first != 'l' && first != 'b' && first != 'c' && first != 'p'
		&& first != 's')
		return false;

	std::istringstream stream(line);
	std::string permissions, links, owner, group, sizeText, month, day, timeOrYear;
	if(!(stream >> permissions >> links >> owner >> group >> sizeText >> month >> day >> timeOrYear))
		return false;

	std::string name;
	std::getline(stream, name);
	name.erase(0, 1); // one space: any other is the name's, and "one " is not "one"
	if(name.empty())
		return false;

	entry->permissions = permissions;
	entry->isDirectory = first == 'd';
	entry->isSymlink = first == 'l';
	entry->modified = month + " " + day + " " + timeOrYear;
	try { entry->size = static_cast<int64_t>(std::stoll(sizeText)); }
	catch(...) { entry->size = 0; }

	if(entry->isSymlink)
	{
		const size_t arrow = name.find(" -> ");
		if(arrow != std::string::npos)
			name = name.substr(0, arrow);
	}
	entry->name = name;
	return true;
}

// MS-DOS format, in case some server uses it:
// 01-01-70  00:00AM       <DIR>          name
bool parseDosLine(const std::string &line, FtpEntry *entry)
{
	std::istringstream stream(line);
	std::string date, time, sizeOrDir;
	if(!(stream >> date >> time >> sizeOrDir))
		return false;
	if(date.size() < 6 || date.find('-') == std::string::npos)
		return false;

	std::string name;
	std::getline(stream, name);
	name.erase(0, name.find_first_not_of(' ')); // columns
	if(name.empty())
		return false;

	entry->modified = date + " " + time;
	if(sizeOrDir == "<DIR>")
	{
		entry->isDirectory = true;
		entry->size = 0;
	}
	else
	{
		try { entry->size = static_cast<int64_t>(std::stoll(sizeOrDir)); }
		catch(...) { return false; }
	}
	entry->name = name;
	return true;
}

std::string curlMessage(CURLcode code, const char *errorBuffer)
{
	const std::string detail = errorBuffer && errorBuffer[0] ? errorBuffer : curl_easy_strerror(code);
	return detail;
}

FtpResult cancelledResult()
{
	FtpResult result = FtpResult::failure(QT_TRANSLATE_NOOP("Messages", "Operation cancelled."));
	result.cancelled = true;
	return result;
}

// The server's last reply; asked before giveBack(), which ends the handle.
long lastReply(CURL *curl)
{
	long reply = 0;
	curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &reply);
	return reply;
}

// A failure to read: the server refusing, or the file not being there, is
// its answer and not a dropped connection.
FtpResult readFailure(CURLcode code, const char *errorBuffer, long reply = 0)
{
	FtpResult result = FtpResult::failure(curlMessage(code, errorBuffer));
	result.final = code == CURLE_REMOTE_ACCESS_DENIED || code == CURLE_REMOTE_FILE_NOT_FOUND;
	result.refused = result.final || (code == CURLE_FTP_COULDNT_RETR_FILE && reply >= 500);
	return result;
}

} // namespace

namespace {

// A connection just made that the server closed, or refused, before letting it in: one too many, when others are in.
bool notLetIn(CURL *curl, CURLcode code)
{
	if(code == CURLE_OK || code == CURLE_ABORTED_BY_CALLBACK)
		return false;
	long made = 0;
	curl_easy_getinfo(curl, CURLINFO_NUM_CONNECTS, &made);
	const long reply = lastReply(curl);
	return (code == CURLE_COULDNT_CONNECT && reply == 0) || code == CURLE_LOGIN_DENIED
		|| (made > 0 && (reply == 0 || reply == 220 || reply == 331 || reply == 332 || reply == 421));
}

// The server took the password, and answered something after it: this connection is in.
bool isLetIn(CURL *curl)
{
	const long reply = lastReply(curl);
	return reply >= 125 && reply < 400 && reply != 220 && reply != 331 && reply != 332;
}

// How often whoever waits for its turn looks whether the number changed, or it was cancelled.
constexpr std::chrono::milliseconds kTurnLook(200);
// How long a server that refused a connection is not asked for more than it took.
constexpr int64_t kFewerMs = 10 * 60 * 1000;

// The files under way with each server ("host:port"), whoever's they are, and how many it takes.
struct ServerUse
{
	int files = 0;
	int in = 0; // of those, the ones the server let in
	int mostIn = 0; // the most at the same time
	uint64_t entries = 0; // how often one was let in
	int most = INT_MAX; // what it took when it refused one more, `asked` being the number then
	int asked = 0;
	int64_t until = 0;
};
struct Slots
{
	struct Waiting
	{
		const void *client;
		const std::string *server;
	};
	std::mutex mutex;
	std::condition_variable available;
	std::map<std::string, ServerUse> servers;
	std::list<Waiting> waiting; // the first to come goes first
};
// Never destroyed: a copy may still be ending on its thread as the program closes.
Slots &slots()
{
	static Slots *const all = new Slots;
	return *all;
}

std::string serverOf(const FtpClient::Config &cfg) { return cfg.host + ":" + std::to_string(cfg.port); }

// With the slots' mutex held. At one file at a time no server is asked for fewer.
int mostOf(ServerUse &use, int asked)
{
	if(asked < 2)
		return INT_MAX;
	if(use.asked != asked || monotonicMillis() > use.until)
		use.most = INT_MAX;
	return use.most;
}

} // namespace

int FtpClient::filesAtOnce(const Config &config)
{
	return config.atOnce ? std::clamp(config.atOnce->load(), 1, kMostAtOnce) : 1;
}

int FtpClient::mostLetIn(const Config &config)
{
	std::lock_guard<std::mutex> lock(slots().mutex);
	return slots().servers[serverOf(config)].mostIn;
}

// Room for one more transfer (upload or download). Listing, renaming and
// the other short commands do not wait for it: with one connection allowed,
// browsing would otherwise freeze for as long as an upload lasts.
struct FtpClient::Slot
{
	FtpClient *owner;
	std::string server;
	bool held = false; // false: `stop` said so first
	bool in = false;

	Slot(FtpClient *client, const std::function<bool()> &stop) : owner(client)
	{
		std::unique_lock<std::mutex> lock(slots().mutex);
		server = serverOf(owner->config());
		const auto me = slots().waiting.insert(slots().waiting.end(), { owner, &server });
		const auto myTurn = [&]() {
			const int asked = filesAtOnce(owner->config());
			ServerUse &use = slots().servers[server];
			const int most = mostOf(use, asked);
			if(owner->slotsInUse_ >= asked || use.files >= most)
				return false;
			return std::none_of(slots().waiting.begin(), me, [&](const Slots::Waiting &other) {
				return other.client == owner || (most != INT_MAX && *other.server == server);
			});
		};
		while(!(held = myTurn()))
		{
			slots().available.wait_for(lock, kTurnLook);
			if(stop)
			{
				lock.unlock(); // it may ask anything
				const bool over = stop();
				lock.lock();
				if(over)
					break;
			}
		}
		slots().waiting.erase(me);
		if(held)
		{
			++owner->slotsInUse_;
			++slots().servers[server].files;
		}
		slots().available.notify_all(); // whoever came after may be next
	}
	~Slot()
	{
		if(!held)
			return;
		std::lock_guard<std::mutex> lock(slots().mutex);
		--owner->slotsInUse_;
		ServerUse &use = slots().servers[server];
		--use.files;
		use.in -= in ? 1 : 0;
		slots().available.notify_all();
	}
	void look(CURL *curl)
	{
		if(in || !isLetIn(curl))
			return;
		in = true;
		std::lock_guard<std::mutex> lock(slots().mutex);
		ServerUse &use = slots().servers[server];
		use.mostIn = std::max(use.mostIn, ++use.in);
		++use.entries;
		slots().available.notify_all(); // see askForFewer
	}
	Slot(const Slot &) = delete;
	Slot &operator=(const Slot &) = delete;
};

int64_t FtpClient::lastAnsweredMs() const
{
	const Config cfg = config();
	if(filesAtOnce(cfg) > 1)
	{
		// Files under way fill the server, whichever client's they are: it may let nobody else in.
		std::lock_guard<std::mutex> lock(slots().mutex);
		if(slots().servers[serverOf(cfg)].files > 0)
			return monotonicMillis();
	}
	return lastAnsweredMs_.load();
}

uint64_t FtpClient::timesLetIn() const
{
	const std::string server = serverOf(config());
	std::lock_guard<std::mutex> lock(slots().mutex);
	return slots().servers[server].entries;
}

bool FtpClient::askForFewer(int refusals, uint64_t since)
{
	const Config cfg = config();
	const int asked = filesAtOnce(cfg);
	int most = 0;
	{
		std::unique_lock<std::mutex> lock(slots().mutex);
		ServerUse &use = slots().servers[serverOf(cfg)];
		if(asked < 2)
			return false;
		// The others may be only arriving, between two files, or done while this one waited for an answer.
		const auto oneIn = [&] { return use.in > 0 || use.entries != since; };
		if(use.files == 0 && !oneIn())
			return false;
		slots().available.wait_for(lock, std::chrono::seconds(1), [&] { return oneIn() || use.files == 0; });
		if(!oneIn())
		{
			// None is in: fewer would not help. What it took before still holds, as all may only be pausing between two tries.
			use.most = use.mostIn > 0 ? use.mostIn : INT_MAX;
			return false;
		}
		const int now = std::min(mostOf(use, asked), asked);
		// One less for each refusal, and no fewer than it took a moment ago: a place it did not free yet, or another's short
		// command in it, is no reason to stay at fewer. Refused again and again, it is.
		const int fits = refusals == 0 ? std::max(1, use.files - 1)
			: refusals > 3 ? std::max(1, use.files) : std::max({ use.files, std::min(use.mostIn, now), now - 1 });
		if(fits < now)
		{
			most = use.most = fits;
			use.asked = asked;
			use.until = monotonicMillis() + kFewerMs;
		}
	}
	if(refusals > 1)
		std::this_thread::sleep_for(std::chrono::milliseconds(500));
	if(most == 0)
		return true;
	logInfo("FTP: the server refused one more connection: " + std::to_string(most) + " file(s) at a time.");
	if(refusals > 0 && cfg.tookFewer) // room made for a short command is not a file refused
		cfg.tookFewer();
	return true;
}

FtpClient::FtpClient(Config config) : config_(std::move(config))
{
	ensureCurlGlobal();
	if(config_.port == 0)
		config_.port = 2121;
}

FtpClient::~FtpClient() { dropIdleHandles(); }

void FtpClient::setConfig(const Config &config)
{
	bool otherServer = false;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		otherServer = config.host != config_.host || config.port != config_.port || config.user != config_.user;
		config_ = config;
		if(config_.port == 0)
			config_.port = 2121;
	}
	// Another console (or port): what was kept open, and what was learned,
	// belonged to the one before.
	if(otherServer)
	{
		dropIdleHandles();
		std::lock_guard<std::mutex> lock(featureMutex_);
		featuresKnown_ = false;
		features_.clear();
		mlsdBroken_.store(false);
		noDecryption_.store(false);
	}
}

namespace {

// How long a connection at rest is kept for the next operation. Short: the
// consoles' servers close idle ones themselves, and holding them would
// keep sessions other programs (FileZilla) may need.
constexpr int64_t kIdleKeepMs = 20000;
constexpr size_t kIdleHandles = 2;
// Why takeHandle() last gave this thread none (asStored).
thread_local FtpResult notReady;

// What the server answered to the last command of `replies`: the code, then
// the words of every line of the answer.
std::string lastAnswer(const std::string &replies)
{
	std::string code, said, text;
	bool ended = true;
	std::istringstream lines(replies);
	while(std::getline(lines, text))
	{
		// The line's end alone: a space before it may be a name's.
		if(!text.empty() && text.back() == '\r')
			text.pop_back();
		const bool coded = std::regex_search(text, std::regex("^[0-9]{3}[ -]"));
		const std::string words = coded ? text.substr(4) : text;
		said = coded && ended ? words : said + "\n" + words;
		if(coded)
		{
			code = text.substr(0, 3);
			ended = text[3] == ' ';
		}
	}
	return code.empty() ? code : code + " " + said;
}

// libcurl makes a connection again by itself when the one at rest was closed: nobody told the new one SELF, so nothing is
// asked on it. Whoever asked tries again, on one that is told.
int onlyTheConnectionTold(void *curl, char *, char *, int, int)
{
	long made = 0;
	curl_easy_getinfo(static_cast<CURL *>(curl), CURLINFO_NUM_CONNECTS, &made);
	return made > 0 ? CURL_PREREQFUNC_ABORT : CURL_PREREQFUNC_OK;
}

} // namespace

bool isProgramFile(const std::string &path)
{
	char magic[4] = { 0, 0, 0, 0 };
	std::ifstream(std::filesystem::u8path(path), std::ios::binary).read(magic, sizeof(magic));
	const std::string bytes(magic, sizeof(magic));
	return bytes == "\x4F\x15\x3D\x1D" || bytes == "\x54\x14\xF5\xEE" || bytes == "\x7F" "ELF";
}

FtpResult FtpClient::turnDecryptionOff(void *handle, const std::function<bool()> &stop)
{
	CURL *curl = static_cast<CURL *>(handle);
	const Config cfg = config();
	if(std::string why; cfg.mayChange && !cfg.mayChange(&why))
		return FtpResult::failure(why);
	std::string said;
	// ftpsrv does not read the OFF: SELF turns it over there, so one that began with it off (drakmor's) is told twice. The one
	// of nexHEN reads it, and has one switch for all its connections: turned over there, another one's copy would change.
	for(int told = 0; told < 2; ++told)
	{
		char errorBuffer[CURL_ERROR_SIZE] = { 0 };
		std::string replies;
		struct curl_slist *commands = curl_slist_append(nullptr, "*SELF OFF"); // "*": most other servers refuse it
		applyCommonOptions(curl, cfg, errorBuffer, &stopped_);
		curl_easy_setopt(curl, CURLOPT_URL, ("ftp://" + cfg.host + ":" + std::to_string(cfg.port) + "/").c_str());
		curl_easy_setopt(curl, CURLOPT_POSTQUOTE, commands);
		curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
		curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, appendToString);
		curl_easy_setopt(curl, CURLOPT_HEADERDATA, &replies);
		curl_easy_setopt(curl, CURLOPT_TIMEOUT, 20L);
		bool stopped = false;
		const CURLcode code = runCurl(curl, [&] { return stopped = over() || (stop && stop()); });
		const long reply = lastReply(curl);
		const bool turnedAway = notLetIn(curl, code);
		resetCurl(curl);
		curl_slist_free_all(commands);
		if(stopped)
		{
			FtpResult result = FtpResult::failure(QT_TRANSLATE_NOOP("Messages", "Operation cancelled."));
			result.cancelled = true;
			return result;
		}
		if(code != CURLE_OK)
		{
			FtpResult result = readFailure(code, errorBuffer, reply);
			result.turnedAway = turnedAway;
			return result;
		}
		said = lastAnswer(replies);
		if(told == 0 && (startsWith(said, "5") || startsWith(said, "202")))
		{
			logDebug("FTP: the server does not know SELF: it is taken to send files as they are.");
			noDecryption_.store(true);
			return FtpResult::success();
		}
		if(startsWith(said, "4"))
			return FtpResult::failure(said);
		const std::string words = startsWith(said, "2") ? toLower(said) : std::string();
		if(words.find("disabled") != std::string::npos)
			return FtpResult::success();
		if(words.find("enabled") == std::string::npos)
			break;
	}
	FtpResult result = FtpResult::failure(std::string(QT_TRANSLATE_NOOP("Messages", "The console's FTP server may send programs "
		"decrypted, and it did not say that this is off now: nothing was copied, as the copy might not be the same as the original"))
		+ " (" + std::regex_replace(said, std::regex("\n"), " ") + ")");
	result.final = true;
	return result;
}

FtpResult FtpClient::ready(const FtpProgressCallback &progress)
{
	if(!config().asStored || noDecryption_.load())
		return FtpResult::success();
	return withRetries("connect", [&]() -> FtpResult {
		void *handle = takeHandle([&] { return progress && !progress(0, 0); });
		giveBack(handle, true);
		return handle ? FtpResult::success() : notStarted();
	});
}

void *FtpClient::takeHandle(const std::function<bool()> &stop)
{
	notReady = FtpResult();
	if(over())
		return nullptr; // a connection for each question left would take its time, and be of no use
	CURL *handle = nullptr;
	std::vector<CURL *> stale;
	{
		std::lock_guard<std::mutex> lock(poolMutex_);
		const int64_t now = monotonicMillis();
		while(!idle_.empty())
		{
			auto entry = idle_.back();
			idle_.pop_back();
			if(now - entry.second > kIdleKeepMs)
			{
				stale.push_back(static_cast<CURL *>(entry.first));
				continue;
			}
			handle = static_cast<CURL *>(entry.first);
			break;
		}
	}
	for(CURL *old : stale)
		endCurl(old);
	const bool told = handle != nullptr;
	if(handle)
		resetCurl(handle);
	else
		handle = newCurl();
	if(!handle || !config().asStored)
		return handle;
	if(!told && !noDecryption_.load())
	{
		const FtpResult off = turnDecryptionOff(handle, stop);
		if(!off.ok)
		{
			endCurl(handle);
			notReady = off;
			return nullptr;
		}
	}
	if(!noDecryption_.load())
	{
		curl_easy_setopt(handle, CURLOPT_PREREQFUNCTION, onlyTheConnectionTold);
		curl_easy_setopt(handle, CURLOPT_PREREQDATA, handle);
	}
	return handle;
}

void FtpClient::giveBack(void *handle, bool reusable, bool slot)
{
	if(!handle)
		return;
	if(reusable)
	{
		lastAnsweredMs_.store(monotonicMillis());
		const Config cfg = config();
		const int asked = filesAtOnce(cfg);
		size_t keep = std::max<size_t>(kIdleHandles, static_cast<size_t>(asked));
		{
			// A server that takes no more than so many: one at rest would keep another out.
			std::lock_guard<std::mutex> lock(slots().mutex);
			ServerUse &use = slots().servers[serverOf(cfg)];
			if(const int most = mostOf(use, asked); most != INT_MAX)
				keep = static_cast<size_t>(std::max(0, most - use.files + (slot ? 1 : 0)));
		}
		std::lock_guard<std::mutex> lock(poolMutex_);
		if(idle_.size() < keep)
		{
			idle_.emplace_back(handle, monotonicMillis());
			return;
		}
	}
	// After a failure the connection may be in any state: not kept.
	endCurl(static_cast<CURL *>(handle));
}

void FtpClient::dropIdleHandles(int64_t restedMs)
{
	std::vector<std::pair<void *, int64_t>> idle;
	{
		std::lock_guard<std::mutex> lock(poolMutex_);
		const auto rested = std::stable_partition(idle_.begin(), idle_.end(),
			[before = monotonicMillis() - restedMs](const auto &entry) { return entry.second > before; });
		idle.assign(rested, idle_.end());
		idle_.erase(rested, idle_.end());
	}
	for(const auto &entry : idle)
		endCurl(static_cast<CURL *>(entry.first));
}

FtpClient::Config FtpClient::config() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return config_;
}

void FtpClient::cancel() { ++cancelGeneration_; }

void FtpClient::stop()
{
	stopped_.store(true);
	cancel();
}

bool FtpClient::over() const { return stopped_.load() || thisThreadsWorkIsOver(); }

FtpResult FtpClient::notStarted()
{
	if(!over() && !notReady.message.empty())
		return notReady;
	FtpResult result = FtpResult::failure(over() ? QT_TRANSLATE_NOOP("Messages", "Operation cancelled.")
												 : "could not initialise libcurl");
	result.cancelled = over();
	return result;
}

std::vector<std::string> FtpClient::shortcutPaths()
{
	return { "/data/", "/data/pkg/", "/data/GoldHEN/", "/user/app/", "/mnt/usb0/" };
}

bool FtpClient::isProtectedPath(const std::string &remotePath)
{
	static const char *protectedRoots[] = { "/system", "/system_ex", "/system_data", "/preinst",
		"/preinst2", "/adm", "/dev", "/update", "/hostapp", "/vnn" };
	const std::string path = normalizeRemotePath(remotePath);
	for(const char *root : protectedRoots)
	{
		const std::string prefix(root);
		if(path == prefix || startsWith(path, prefix + "/"))
			return true;
	}
	return false;
}

bool FtpClient::isWriteAllowed(const std::string &remotePath) const
{
	if(!isProtectedPath(remotePath))
		return true;
	std::lock_guard<std::mutex> lock(mutex_);
	return config_.advancedMode;
}

std::string FtpClient::urlFor(const std::string &remotePath) const
{
	Config cfg = config();
	std::string path = remotePath;
	if(path.empty() || path.front() != '/')
		path = "/" + path;
	return "ftp://" + cfg.host + ":" + std::to_string(cfg.port) + urlEncodePath(path);
}

std::vector<FtpEntry> FtpClient::parseListing(const std::string &listing, const std::string &baseDir)
{
	std::vector<FtpEntry> entries;
	std::istringstream stream(listing);
	std::string line;
	const std::string base = normalizeRemotePath(baseDir);
	while(std::getline(stream, line))
	{
		if(!line.empty() && line.back() == '\r')
			line.pop_back();
		if(trim(line).empty())
			continue;

		FtpEntry entry;
		if(!parseUnixLine(line, &entry) && !parseDosLine(line, &entry))
		{
			// Unusual server: takes the line as a plain name instead of losing it.
			entry = FtpEntry();
			entry.name = line;
		}
		if(entry.name == "." || entry.name == "..")
			continue;
		entry.rawLine = line;
		entry.path = normalizeRemotePath(base + "/" + entry.name);
		entries.push_back(entry);
	}
	sortEntries(entries);
	return entries;
}

std::vector<FtpEntry> FtpClient::parseMachineListing(const std::string &listing, const std::string &baseDir,
	int64_t nowUnix, bool *unread)
{
	bool other = false;
	std::vector<FtpEntry> entries;
	std::istringstream stream(listing);
	std::string line;
	const std::string base = normalizeRemotePath(baseDir);
	while(std::getline(stream, line))
	{
		if(!line.empty() && line.back() == '\r')
			line.pop_back();
		if(line.empty())
			continue;
		// "fact=value;fact=value; name": the facts, one space, the name.
		const size_t space = line.find(' ');
		if(space == std::string::npos || space == 0 || space + 1 >= line.size())
		{
			other = true;
			continue;
		}
		const std::string name = line.substr(space + 1);
		FtpEntry entry;
		std::string type;
		std::string mode;
		bool typed = false;
		for(const std::string &fact : split(line.substr(0, space), ';', false))
		{
			const size_t equals = fact.find('=');
			if(equals == std::string::npos)
				continue;
			const std::string key = toLower(fact.substr(0, equals));
			const std::string value = fact.substr(equals + 1);
			if(key == "type")
			{
				type = toLower(value);
				typed = true;
			}
			else if(key == "size" || key == "sizd")
			{
				try { entry.size = static_cast<int64_t>(std::stoll(value)); }
				catch(...) { entry.size = 0; }
			}
			else if(key == "modify")
			{
				const int64_t when = machineTime(value);
				if(when > 0)
					entry.modified = listStyleTime(when, nowUnix);
			}
			else if(key == "unix.mode")
				mode = value;
		}
		// Without a type it is not an MLSD line.
		if(!typed)
		{
			other = true;
			continue;
		}
		if(type == "cdir" || type == "pdir" || name == "." || name == "..")
			continue;
		entry.isDirectory = type == "dir";
		entry.isSymlink = type.find("slink") != std::string::npos || type.find("symlink") != std::string::npos;
		if(entry.isDirectory)
			entry.size = 0;
		entry.permissions = permissionText(mode, entry.isDirectory);
		entry.name = name;
		entry.rawLine = line;
		entry.path = normalizeRemotePath(base + "/" + name);
		entries.push_back(entry);
	}
	if(unread)
		*unread = other;
	sortEntries(entries);
	return entries;
}

FtpResult FtpClient::withRetries(const std::string &what, const std::function<FtpResult()> &operation)
{
	const Config cfg = config();
	FtpResult result;
	uint64_t since = 0;
	for(int attempt = 0; attempt < std::max(1, cfg.maxRetries); ++attempt)
	{
		if(attempt > 0)
		{
			if(result.turnedAway)
				askForFewer(0, since);
			const int delayMs = 500 * (1 << (attempt - 1));
			logWarning("FTP: " + what + " failed (" + result.message + "); retrying in "
				+ std::to_string(delayMs) + " ms.");
			std::this_thread::sleep_for(std::chrono::milliseconds(delayMs));
			if(const Config now = config(); now.connectionLost)
				now.connectionLost();
		}
		since = timesLetIn();
		result = operation();
		result.cancelled = result.cancelled || (!result.ok && over());
		if(result.ok || result.cancelled || result.final)
			break;
	}
	if(result.turnedAway && filesAtOnce(cfg) > 1)
	{
		std::lock_guard<std::mutex> lock(slots().mutex);
		if(slots().servers[serverOf(cfg)].in > 0)
			result.message = std::string(QT_TRANSLATE_NOOP("Messages", "The copies under way are using all the places the "
				"console has. Fewer files at the same time leave room for the rest")) + " (" + result.message + ")";
	}
	// The server saying the file or folder is not there is its answer, often
	// an expected one (a game without metadata, a folder another console
	// has, a drive not plugged in): whoever asked decides whether it is an
	// error and says so. Only the detailed log keeps it.
	if(!result.ok && !result.cancelled)
	{
		if(result.final)
			logDebug("FTP: " + what + ": the console answered \"" + result.message + "\"");
		else
			logError("FTP: " + what + " failed: " + result.message);
	}
	return result;
}

static int stopWhenAsked(void *stopped, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
	return static_cast<const std::atomic<bool> *>(stopped)->load() || thisThreadsWorkIsOver() ? 1 : 0;
}

void applyCommonOptions(CURL *curl, const FtpClient::Config &cfg, char *errorBuffer, const std::atomic<bool> *stopped)
{
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, stopWhenAsked);
	curl_easy_setopt(curl, CURLOPT_XFERINFODATA, const_cast<std::atomic<bool> *>(stopped));
	curl_easy_setopt(curl, CURLOPT_USERNAME, cfg.user.c_str());
	curl_easy_setopt(curl, CURLOPT_PASSWORD, cfg.password.c_str());
	curl_easy_setopt(curl, CURLOPT_FTP_USE_EPSV, cfg.passive ? 1L : 0L);
	curl_easy_setopt(curl, CURLOPT_FTPPORT, cfg.passive ? nullptr : "-");
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, static_cast<long>(cfg.connectTimeoutSeconds));
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, static_cast<long>(cfg.idleTimeoutSeconds));
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errorBuffer);
	curl_easy_setopt(curl, CURLOPT_PROXY, "");
	// A connection kept from an earlier operation is only reused while
	// fresh; an older one is closed and a new one made.
	curl_easy_setopt(curl, CURLOPT_MAXAGE_CONN, 20L);
}

bool FtpClient::probe(std::string *detail)
{
	const Config cfg = config();
	// ConsoleManager confirms the "220" with a TCP probe; here the anonymous
	// login is confirmed with a PWD.
	CURL *curl = newCurl();
	if(!curl)
		return false;
	char errorBuffer[CURL_ERROR_SIZE] = { 0 };
	std::string response;
	const std::string url = "ftp://" + cfg.host + ":" + std::to_string(cfg.port) + "/";
	applyCommonOptions(curl, cfg, errorBuffer, &stopped_);
	curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
	curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
	curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, appendToString);
	curl_easy_setopt(curl, CURLOPT_HEADERDATA, &response);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 5L);
	const CURLcode code = runCurl(curl, [this] { return over(); });
	endCurl(curl);
	if(detail)
		*detail = code == CURLE_OK ? trim(response) : curlMessage(code, errorBuffer);
	return code == CURLE_OK;
}

FtpResult FtpClient::list(const std::string &remoteDir, std::vector<FtpEntry> *entries)
{
	const std::string dir = normalizeRemotePath(remoteDir);
	return withRetries("list " + dir, [&]() -> FtpResult {
		const Config cfg = config();
		// The machine-readable listing when the server has it: exact sizes,
		// times and types, whatever the server's LIST looks like.
		const bool machine = !mlsdBroken_.load() && hasFeature("MLSD");
		CURL *curl = static_cast<CURL *>(takeHandle());
		if(!curl)
			return notStarted();

		char errorBuffer[CURL_ERROR_SIZE] = { 0 };
		std::string listing;
		std::string url = "ftp://" + cfg.host + ":" + std::to_string(cfg.port) + urlEncodePath(dir);
		if(url.back() != '/')
			url += '/';

		applyCommonOptions(curl, cfg, errorBuffer, &stopped_);
		curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
		curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, appendToString);
		curl_easy_setopt(curl, CURLOPT_WRITEDATA, &listing);
		// Asks for the full LIST (not just names), to get type and size.
		curl_easy_setopt(curl, CURLOPT_DIRLISTONLY, 0L);
		if(machine)
			curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "MLSD");

		const CURLcode code = runCurl(curl, [this] { return over(); });
		const long reply = lastReply(curl);
		const bool turnedAway = notLetIn(curl, code);
		giveBack(curl, code == CURLE_OK);
		if(turnedAway)
		{
			FtpResult result = readFailure(code, errorBuffer, reply);
			result.turnedAway = true;
			return result;
		}
		if(code != CURLE_OK)
		{
			// MLSD refused outright: LIST next time, and now.
			if(machine && code != CURLE_REMOTE_ACCESS_DENIED && code != CURLE_REMOTE_FILE_NOT_FOUND
				&& code != CURLE_ABORTED_BY_CALLBACK)
			{
				mlsdBroken_.store(true);
				logInfo("FTP: the server offers MLSD but did not answer it; listing with LIST.");
			}
			return readFailure(code, errorBuffer, reply);
		}
		bool unread = false;
		std::vector<FtpEntry> parsed = machine ? parseMachineListing(listing, dir, nowUnixSeconds(), &unread)
											   : parseListing(listing, dir);
		// Nothing in it, and not because the folder is empty: this server's MLSD
		// is not what it says. LIST from now on.
		if(machine && parsed.empty() && unread)
		{
			mlsdBroken_.store(true);
			logInfo("FTP: the server's MLSD reply could not be read; listing with LIST.");
			return FtpResult::failure("MLSD reply not understood");
		}
		if(entries)
			*entries = std::move(parsed);
		return FtpResult::success();
	});
}

bool FtpClient::isDirectory(const std::string &remotePath)
{
	const Config cfg = config();
	CURL *curl = static_cast<CURL *>(takeHandle());
	if(!curl)
		return false;
	char errorBuffer[CURL_ERROR_SIZE] = { 0 };
	std::string url = urlFor(normalizeRemotePath(remotePath));
	if(url.back() != '/')
		url += '/';
	applyCommonOptions(curl, cfg, errorBuffer, &stopped_);
	curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
	// A folder URL with no body: libcurl only goes into it (CWD), which a
	// file refuses.
	curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 5L);
	const CURLcode code = runCurl(curl, [this] { return over(); });
	giveBack(curl, code == CURLE_OK);
	return code == CURLE_OK;
}

FtpResult FtpClient::remoteSize(const std::string &remotePath, int64_t *size, bool waitForRoom)
{
	const std::string path = normalizeRemotePath(remotePath);
	for(;;)
	{
		const uint64_t since = timesLetIn();
		const FtpResult result = withRetries("get size of " + path, [&]() -> FtpResult { return querySize(path, size); });
		if(!waitForRoom || !result.turnedAway || result.cancelled || !askForFewer(0, since))
			return result;
	}
}

FtpResult FtpClient::upload(const std::string &localPath, const std::string &remotePath,
	FtpProgressCallback progress, bool resume)
{
	const std::string path = normalizeRemotePath(remotePath);
	if(!isWriteAllowed(path))
		return FtpResult::failure(QT_TRANSLATE_NOOP("Messages", "Protected system area: turn on Advanced "
			"mode in the settings."));
	const int64_t localSize = fileSize(localPath);
	if(localSize < 0)
		return FtpResult::failure(std::string(QT_TRANSLATE_NOOP("Messages", "Local file not accessible")) + ": " + localPath);

	// Resume: only makes sense if the server already has part of the file.
	int64_t alreadyThere = 0;
	// The size said of a program may be of it decrypted (Config::asStored): what is there is not gone on from.
	bool appendWorks = !(config().asStored && isProgramFile(localPath));
	if(resume && appendWorks)
	{
		int64_t remote = -1;
		if(remoteSize(path, &remote).ok && remote > 0 && remote < localSize)
			alreadyThere = remote;
	}

	// A large package can lose its connection more than once (Wi-Fi, the
	// console's server); each new try goes on from what the console already
	// has, and tries keep coming while they make headway.
	const uint64_t generation = cancelGeneration_.load();
	const std::string what = "upload " + baseName(localPath);
	FtpResult result;
	int failuresWithoutHeadway = 0;
	// Tries in a row that left no more there than the one before: what was handed over is not what arrived (a full console).
	int nothingMoreThere = 0;
	int sizeMismatches = 0;
	// Going on from what the console has is only right once those bytes are
	// this file's: asked to resume, or written by an attempt of this call.
	// Before that, what is there may be the file being replaced — appending
	// to it would leave the right size and the wrong content.
	bool remoteIsOurs = resume;
	for(int attempt = 0;; ++attempt)
	{
		if(attempt > 0)
		{
			const int delayMs = 500 * (1 << std::min(failuresWithoutHeadway, 4));
			logWarning("FTP: " + what + " failed (" + result.message + "); retrying in "
				+ std::to_string(delayMs) + " ms.");
			std::this_thread::sleep_for(std::chrono::milliseconds(delayMs));
			if(const Config now = config(); now.connectionLost)
				now.connectionLost();
			if(cancelledSince(generation))
			{
				result.cancelled = true;
				result.ok = false;
				result.message = QT_TRANSLATE_NOOP("Messages", "Operation cancelled.");
				break;
			}
			int64_t remote = -1;
			const int64_t before = alreadyThere;
			alreadyThere = 0;
			bool told = remoteIsOurs; // beginning again from nothing is no more there; no answer says nothing of it
			if(remoteIsOurs && appendWorks)
			{
				const FtpResult asked = querySize(path, &remote);
				told = asked.ok || asked.refused;
				if(asked.ok && remote > 0 && remote < localSize)
					alreadyThere = remote;
			}
			if(told)
				nothingMoreThere = alreadyThere <= before ? nothingMoreThere + 1 : 0;
			if(nothingMoreThere >= std::max(1, config().maxRetries))
				break;
			if(alreadyThere > 0)
				logInfo("FTP: " + what + " goes on from " + std::to_string(alreadyThere) + " bytes.");
		}

		int64_t reached = alreadyThere;
		int refusals = 0;
		uint64_t since = 0;
		do
		{
			since = timesLetIn();
			result = uploadOnce(localPath, path, progress, localSize, alreadyThere, &reached, generation);
		} while(result.turnedAway && askForFewer(++refusals, since)); // not a try: it waits for one of the others to end
		if(result.ok)
		{
			// The console's own count of what it got: a data connection that
			// closed early can still end in a "226 Transfer complete". A
			// server that does not say (no SIZE) is taken at its word.
			int64_t remote = -1;
			const bool told = querySize(path, &remote).ok;
			if(over()) // cut short, that says nothing of the server
			{
				result = FtpResult::failure(QT_TRANSLATE_NOOP("Messages", "Operation cancelled."));
				result.cancelled = true;
				break;
			}
			if(!told || remote < 0 || remote == localSize)
			{
				if(progress)
					progress(localSize, localSize);
				break;
			}
			logWarning("FTP: " + what + " ended with " + std::to_string(remote) + " of "
				+ std::to_string(localSize) + " bytes on the console.");
			result = FtpResult::failure(QT_TRANSLATE_NOOP("Messages", "The copy on the console came out a "
				"different size from the file sent."));
			remoteIsOurs = true;
			if(remote > localSize)
				appendWorks = false; // more than the file: only starting over mends it
			if(++sizeMismatches >= 3)
				break;
			continue;
		}
		if(result.cancelled)
			break;
		// `reached` counts bytes handed to the socket, which the console may
		// never have written (a full disk): its own SIZE counts as headway, and
		// the progress shown goes back to it. A console that cannot answer yet
		// (the Wi-Fi that cut the transfer still down) says nothing against the
		// bytes sent; one that will not say (no SIZE) gives no headway.
		int64_t remote = -1;
		const FtpResult asked = querySize(path, &remote);
		const bool sized = asked.ok && remote >= 0;
		const int64_t confirmed = sized ? std::min(reached, remote) : !asked.ok && !asked.final ? reached : alreadyThere;
		if(sized && progress)
			progress(confirmed, localSize);
		if(result.final)
			break;
		if(alreadyThere > 0 && reached == alreadyThere)
			appendWorks = false; // the server may not take APPE: start over next time
		if(confirmed > alreadyThere)
			remoteIsOurs = true;
		const bool headway = confirmed > alreadyThere + (1 << 20);
		failuresWithoutHeadway = headway ? 0 : failuresWithoutHeadway + 1;
		if(failuresWithoutHeadway >= std::max(1, config().maxRetries) || attempt >= 50)
			break;
	}
	if(!result.ok && !result.cancelled)
		logError("FTP: " + what + " failed: " + result.message);
	return result;
}

FtpResult FtpClient::querySize(const std::string &path, int64_t *size)
{
	const Config cfg = config();
	CURL *curl = static_cast<CURL *>(takeHandle());
	if(!curl)
		return notStarted();
	char errorBuffer[CURL_ERROR_SIZE] = { 0 };
	applyCommonOptions(curl, cfg, errorBuffer, &stopped_);
	curl_easy_setopt(curl, CURLOPT_URL, urlFor(path).c_str());
	curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
	std::string headers;
	curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, appendToString);
	curl_easy_setopt(curl, CURLOPT_HEADERDATA, &headers);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, appendToString);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &headers);
	const CURLcode code = runCurl(curl, [this] { return over(); });
	curl_off_t remote = -1;
	if(code == CURLE_OK)
		curl_easy_getinfo(curl, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &remote);
	const bool turnedAway = notLetIn(curl, code);
	giveBack(curl, code == CURLE_OK);
	if(code != CURLE_OK)
	{
		FtpResult result = readFailure(code, errorBuffer);
		result.turnedAway = turnedAway;
		return result;
	}
	if(size)
		*size = static_cast<int64_t>(remote);
	return FtpResult::success();
}

FtpResult FtpClient::uploadOnce(const std::string &localPath, const std::string &path,
	const FtpProgressCallback &progress, int64_t localSize, int64_t from, int64_t *reached, uint64_t generation)
{
	Slot slot(this, [&]() {
		return over() || cancelledSince(generation) || (progress && !progress(from, localSize));
	});
	if(!slot.held)
		return cancelledResult();
	const Config cfg = config();
	if(std::string why; cfg.mayChange && !cfg.mayChange(&why))
		return FtpResult::failure(why);
	// u8path: the path is UTF-8, and on Windows a narrow string would be
	// read in the ANSI code page.
	std::ifstream input(std::filesystem::u8path(localPath), std::ios::binary);
	if(!input)
		return FtpResult::failure(std::string(QT_TRANSLATE_NOOP("Messages", "Could not open the file")) + ": " + localPath);
	if(from > 0)
		input.seekg(static_cast<std::streamoff>(from), std::ios::beg);

	CURL *curl = static_cast<CURL *>(takeHandle());
	if(!curl)
		return notStarted();

	char errorBuffer[CURL_ERROR_SIZE] = { 0 };
	ProgressState state;
	state.answered = &lastAnsweredMs_;
	state.generation = &cancelGeneration_;
	state.startedAt = generation;
	state.knownTotal = localSize;
	state.offset = from;
	state.callback = [&](int64_t done, int64_t total) {
		*reached = std::max(*reached, done);
		// All of it handed to the socket is not all of it written: whole only
		// once the server says so (upload() reports it then).
		if(localSize > 0)
			done = std::min(done, localSize - 1);
		return progress ? progress(done, total) : true;
	};

	applyCommonOptions(curl, cfg, errorBuffer, &stopped_);
	curl_easy_setopt(curl, CURLOPT_URL, urlFor(path).c_str());
	curl_easy_setopt(curl, CURLOPT_UPLOAD, 1L);
	curl_easy_setopt(curl, CURLOPT_READFUNCTION, readFromStream);
	curl_easy_setopt(curl, CURLOPT_READDATA, &input);
	curl_easy_setopt(curl, CURLOPT_INFILESIZE_LARGE, static_cast<curl_off_t>(localSize - from));
	curl_easy_setopt(curl, CURLOPT_FTP_CREATE_MISSING_DIRS, CURLFTP_CREATE_DIR);
	// Bigger writes: fewer system calls on a fast network.
	curl_easy_setopt(curl, CURLOPT_UPLOAD_BUFFERSIZE, 2L * 1024 * 1024);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progressCallback);
	curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &state);
	// APPE after what is already there (the server has to support it); the
	// stream already starts at that point.
	if(from > 0)
		curl_easy_setopt(curl, CURLOPT_APPEND, 1L);

	sendBudget().began();
	const CURLcode code = runCurl(curl, [&] {
		slot.look(curl);
		state.cancelled = state.cancelled || cancelGeneration_.load() != generation;
		return state.cancelled || over();
	});
	sendBudget().ended();
	long response = 0;
	curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response);
	const bool turnedAway = notLetIn(curl, code);
	giveBack(curl, code == CURLE_OK, true);
	if(state.cancelled)
		return cancelledResult();
	if(code != CURLE_OK)
	{
		// 452/552: the console's disk is full; asking again will not change that.
		if(code == CURLE_REMOTE_DISK_FULL || response == 452 || response == 552)
		{
			FtpResult full = FtpResult::failure(QT_TRANSLATE_NOOP("Messages", "The console's disk is full: "
				"free some space on it and try again."));
			full.final = true;
			return full;
		}
		FtpResult result = FtpResult::failure(curlMessage(code, errorBuffer));
		result.turnedAway = turnedAway;
		return result;
	}
	return FtpResult::success();
}

namespace {

// A download's progress: `carried` bytes came in earlier tries of the same
// call, and this try started with `start` bytes in the file.
struct DownloadState
{
	FtpProgressCallback callback;
	const std::atomic<uint64_t> *generation = nullptr;
	uint64_t startedAt = 0;
	int64_t carried = 0;
	int64_t start = 0;
	int64_t *reached = nullptr;
	bool cancelled = false;
	std::atomic<int64_t> *answered = nullptr;
};

int downloadProgress(void *userdata, curl_off_t dlTotal, curl_off_t dlNow, curl_off_t, curl_off_t)
{
	auto *state = static_cast<DownloadState *>(userdata);
	if(state->generation && state->generation->load() != state->startedAt)
	{
		state->cancelled = true;
		return 1;
	}
	if(state->answered && dlNow > 0)
		state->answered->store(monotonicMillis());
	*state->reached = std::max(*state->reached, state->start + static_cast<int64_t>(dlNow));
	const int64_t done = std::max<int64_t>(0, state->carried + static_cast<int64_t>(dlNow));
	const int64_t total = dlTotal > 0 ? std::max<int64_t>(0, state->carried + static_cast<int64_t>(dlTotal)) : 0;
	if(state->callback && !state->callback(done, total))
	{
		state->cancelled = true;
		return 1;
	}
	return 0;
}

} // namespace

FtpResult FtpClient::download(const std::string &remotePath, const std::string &localPath,
	FtpProgressCallback progress, bool resume)
{
	const std::string path = normalizeRemotePath(remotePath);
	// What is here already counts only when asked to go on from it.
	const auto here = [&]() -> int64_t {
		// Two halves of a program may be of two kinds (Config::asStored), and add up to its size: it comes in one go.
		return config().asStored && isProgramFile(localPath) ? 0 : std::max<int64_t>(0, fileSize(localPath));
	};
	const int64_t initial = resume ? here() : 0;
	int64_t from = initial;
	const uint64_t generation = cancelGeneration_.load();
	const std::string what = "download " + baseName(path);
	FtpResult result;
	int failuresWithoutHeadway = 0;
	bool restWorks = true;
	for(int attempt = 0;; ++attempt)
	{
		if(attempt > 0)
		{
			const int delayMs = 500 * (1 << std::min(failuresWithoutHeadway, 4));
			logWarning("FTP: " + what + " failed (" + result.message + "); retrying in "
				+ std::to_string(delayMs) + " ms.");
			std::this_thread::sleep_for(std::chrono::milliseconds(delayMs));
			if(const Config now = config(); now.connectionLost)
				now.connectionLost();
			if(cancelledSince(generation))
			{
				result.cancelled = true;
				result.ok = false;
				result.message = QT_TRANSLATE_NOOP("Messages", "Operation cancelled.");
				break;
			}
			// What the tries before brought is this file's: the next one goes
			// on from there, when the server takes REST.
			from = restWorks ? here() : 0;
			if(from > 0)
				logInfo("FTP: " + what + " goes on from " + std::to_string(from) + " bytes.");
		}
		// The rest of what is here comes from the same console, or from none; so does all of it, after a lost connection.
		if(std::string why; (from > 0 || attempt > 0) && config().mayChange && !config().mayChange(&why))
		{
			result = FtpResult::failure(why);
			break;
		}
		int64_t reached = from;
		bool restRefused = false;
		int refusals = 0;
		uint64_t since = 0;
		do
		{
			since = timesLetIn();
			result = downloadOnce(path, localPath, progress, from, from - initial, &reached, &restRefused, generation);
		} while(result.turnedAway && askForFewer(++refusals, since)); // not a try: it waits for one of the others to end
		if(result.ok || result.cancelled || result.final)
			break;
		if(restRefused)
			restWorks = false;
		const bool headway = reached > from + (1 << 20);
		failuresWithoutHeadway = headway ? 0 : failuresWithoutHeadway + 1;
		if(failuresWithoutHeadway >= std::max(1, config().maxRetries) || attempt >= 50)
			break;
	}
	// The server saying the file is not there (or not readable) is its
	// answer: whoever asked decides whether it is an error.
	if(!result.ok && !result.cancelled)
	{
		if(result.final)
			logDebug("FTP: " + what + ": the console answered \"" + result.message + "\"");
		else
			logError("FTP: " + what + " failed: " + result.message);
	}
	return result;
}

FtpResult FtpClient::downloadOnce(const std::string &path, const std::string &localPath,
	const FtpProgressCallback &progress, int64_t from, int64_t carried, int64_t *reached, bool *restRefused,
	uint64_t generation)
{
	const auto stop = [&]() {
		return over() || cancelledSince(generation) || (progress && !progress(std::max<int64_t>(0, carried), 0));
	};
	Slot slot(this, stop);
	if(!slot.held)
		return cancelledResult();
	const Config cfg = config();
	// Big writes to the disk too, set before the file is opened.
	std::vector<char> diskBuffer(1024 * 1024);
	std::ofstream output;
	output.rdbuf()->pubsetbuf(diskBuffer.data(), static_cast<std::streamsize>(diskBuffer.size()));
	output.open(std::filesystem::u8path(localPath), std::ios::binary | (from > 0 ? std::ios::app : std::ios::trunc));
	if(!output)
		return FtpResult::failure(std::string(QT_TRANSLATE_NOOP("Messages", "Could not write to the file")) + ": " + localPath);

	CURL *curl = static_cast<CURL *>(takeHandle(stop));
	if(!curl)
		return notStarted();

	char errorBuffer[CURL_ERROR_SIZE] = { 0 };
	DownloadState state;
	state.answered = &lastAnsweredMs_;
	state.callback = progress;
	state.generation = &cancelGeneration_;
	state.startedAt = generation;
	state.carried = carried;
	state.start = from;
	state.reached = reached;

	applyCommonOptions(curl, cfg, errorBuffer, &stopped_);
	curl_easy_setopt(curl, CURLOPT_URL, urlFor(path).c_str());
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeToStream);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &output);
	// Bigger reads: fewer system calls on a fast network (512 KB is the
	// most every libcurl takes).
	curl_easy_setopt(curl, CURLOPT_BUFFERSIZE, 512L * 1024);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, downloadProgress);
	curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &state);
	if(from > 0)
		curl_easy_setopt(curl, CURLOPT_RESUME_FROM_LARGE, static_cast<curl_off_t>(from));

	const CURLcode code = runCurl(curl, [&] {
		slot.look(curl);
		state.cancelled = state.cancelled || cancelGeneration_.load() != generation;
		return state.cancelled || over();
	});
	const bool turnedAway = notLetIn(curl, code);
	giveBack(curl, code == CURLE_OK, true);
	output.close();
	if(state.cancelled)
		return cancelledResult();
	if(code == CURLE_FTP_COULDNT_USE_REST)
		*restRefused = true;
	if(code != CURLE_OK)
	{
		FtpResult result = readFailure(code, errorBuffer);
		result.turnedAway = turnedAway;
		return result;
	}
	if(!output) // the last bytes wait in the buffer until close(): this disk had no room for them
		return FtpResult::failure(std::string(QT_TRANSLATE_NOOP("Messages", "Could not write to the file")) + ": " + localPath);
	return FtpResult::success();
}

bool FtpClient::freeSpace(const std::string &remoteDir, int64_t *bytes)
{
	if(noFreeSpace_.load() || !safeInCommand(remoteDir))
		return false;
	const Config cfg = config();
	CURL *curl = static_cast<CURL *>(takeHandle());
	if(!curl)
		return false;
	char errorBuffer[CURL_ERROR_SIZE] = { 0 };
	std::string replies;
	// "*": a server without AVBL answers with an error, and that is no failure.
	struct curl_slist *commands = curl_slist_append(nullptr, ("*AVBL " + normalizeRemotePath(remoteDir)).c_str());
	applyCommonOptions(curl, cfg, errorBuffer, &stopped_);
	curl_easy_setopt(curl, CURLOPT_URL, ("ftp://" + cfg.host + ":" + std::to_string(cfg.port) + "/").c_str());
	curl_easy_setopt(curl, CURLOPT_QUOTE, commands);
	curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
	curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, appendToString);
	curl_easy_setopt(curl, CURLOPT_HEADERDATA, &replies);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 10L);
	const CURLcode code = runCurl(curl, [this] { return over(); });
	curl_slist_free_all(commands);
	giveBack(curl, code == CURLE_OK);
	if(code != CURLE_OK)
		return false;
	// "213 123456789": the bytes free.
	std::istringstream lines(replies);
	std::string line;
	while(std::getline(lines, line))
	{
		if(line.size() < 5 || line.compare(0, 4, "213 ") != 0)
			continue;
		const std::string number = trim(line.substr(4));
		if(number.empty() || number.find_first_not_of("0123456789") != std::string::npos)
			continue;
		try
		{
			*bytes = static_cast<int64_t>(std::stoll(number));
			return true;
		}
		catch(...)
		{
		}
	}
	logInfo("FTP: the server does not say how much room is left (AVBL).");
	noFreeSpace_.store(true);
	return false;
}

namespace {

struct RangeState
{
	std::vector<uint8_t> *bytes = nullptr;
	size_t wanted = 0;
};

// Keeps what was asked for, then stops the transfer: a server that ignores
// the end of the range would otherwise send the rest of the file.
size_t appendRange(char *data, size_t size, size_t count, void *userdata)
{
	auto *state = static_cast<RangeState *>(userdata);
	const size_t bytes = size * count;
	const size_t room = state->wanted - std::min(state->wanted, state->bytes->size());
	const size_t taken = std::min(room, bytes);
	state->bytes->insert(state->bytes->end(), reinterpret_cast<const uint8_t *>(data),
		reinterpret_cast<const uint8_t *>(data) + taken);
	return state->bytes->size() >= state->wanted ? 0 : bytes;
}

} // namespace

FtpResult FtpClient::read(const std::string &remotePath, int64_t offset, size_t length, std::vector<uint8_t> *bytes)
{
	const std::string path = normalizeRemotePath(remotePath);
	bytes->clear();
	if(length == 0)
		return FtpResult::success();
	return withRetries("read " + baseName(path), [&]() -> FtpResult {
		const Slot slot(this, [this]() { return over(); });
		if(!slot.held)
			return cancelledResult();
		const Config cfg = config();
		bytes->clear();
		CURL *curl = static_cast<CURL *>(takeHandle());
		if(!curl)
			return notStarted();
		char errorBuffer[CURL_ERROR_SIZE] = { 0 };
		RangeState state;
		state.bytes = bytes;
		state.wanted = length;
		// Open-ended: appendRange stops at `length`. Newer libcurl (8.11.1, not
		// 8.5.0) fails a closed range that a shorter file ends inside (error 18).
		const std::string range = std::to_string(offset) + "-";
		applyCommonOptions(curl, cfg, errorBuffer, &stopped_);
		curl_easy_setopt(curl, CURLOPT_URL, urlFor(path).c_str());
		curl_easy_setopt(curl, CURLOPT_RANGE, range.c_str());
		curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, appendRange);
		curl_easy_setopt(curl, CURLOPT_WRITEDATA, &state);
		const CURLcode code = runCurl(curl, [this] { return over(); });
		const long reply = lastReply(curl);
		const bool turnedAway = notLetIn(curl, code);
		giveBack(curl, code == CURLE_OK, true);
		// Stopped on purpose once it had everything.
		if(bytes->size() >= length || code == CURLE_OK)
			return FtpResult::success();
		FtpResult result = readFailure(code, errorBuffer, reply);
		result.turnedAway = turnedAway;
		return result;
	});
}

namespace {

std::string parentFolder(const std::string &path)
{
	return path.substr(0, std::max<size_t>(path.find_last_of('/'), 1));
}

std::string asideOf(const std::string &path, int number)
{
	return path + ".orbislink-" + installationId() + (number > 1 ? "-" + std::to_string(number) : "") + "-old";
}

bool listed(const std::vector<FtpEntry> &entries, const std::string &path)
{
	return std::any_of(entries.begin(), entries.end(), [&](const FtpEntry &entry) { return entry.path == path; });
}

} // namespace

bool FtpClient::isThere(const std::string &remotePath)
{
	int64_t size = -1;
	std::vector<uint8_t> byte;
	return (remoteSize(remotePath, &size).ok && size > 0) || !read(remotePath, 0, 1, &byte).final;
}

bool FtpClient::isMissing(const std::string &path)
{
	if(int64_t size = -1; remoteSize(path, &size).ok && size > 0) // a listing may leave out what is there
		return false;
	for(std::string at = path; at.size() > 1;)
	{
		const size_t slash = at.find_last_of('/');
		const std::string name = at.substr(slash + 1);
		at.resize(std::max<size_t>(slash, 1));
		std::vector<FtpEntry> entries;
		const FtpResult listed = list(at, &entries);
		if(listed.ok)
			return std::none_of(entries.begin(), entries.end(), [&name](const FtpEntry &e) { return e.name == name; });
		if(!listed.final)
			return false;
	}
	return false;
}

FtpResult FtpClient::readText(const std::string &remotePath, std::string *text)
{
	constexpr size_t kMost = size_t(8) << 20;
	const std::string path = normalizeRemotePath(remotePath);
	text->clear();
	std::vector<uint8_t> bytes;
	FtpResult result = read(path, 0, kMost, &bytes);
	// A refusal alone does not say that the file is not there.
	if(result.final && isMissing(path))
	{
		std::vector<FtpEntry> beside;
		if(const FtpResult looked = list(parentFolder(path), &beside); !looked.ok && !isMissing(parentFolder(path)))
			return looked;
		const int last = lastAside(beside, path);
		for(const FtpEntry &entry : beside)
			if(startsWith(entry.path, path + ".orbislink-") && endsWith(entry.path, "-old") && (!last || entry.path == asideOf(path, last)))
				return FtpResult::failure(std::string(QT_TRANSLATE_NOOP("Messages", "The file is missing, and a copy of it was left "
					"aside, perhaps by a change that was cut. In Files, give that copy the file's name, or delete it to begin "
					"without one. It is in")) + ": " + entry.path);
		return FtpResult::success();
	}
	if(result.ok && bytes.size() >= kMost)
		result = FtpResult::failure(QT_TRANSLATE_NOOP("Messages", "The file is too big to be changed here."));
	if(result.ok)
		text->assign(bytes.begin(), bytes.end());
	return result;
}

FtpResult FtpClient::editText(const std::string &remotePath,
	const std::function<std::string(const std::string &)> &change)
{
	std::string text;
	FtpResult result = readText(remotePath, &text);
	if(!result.ok)
		return result;
	const std::string changed = change(text);
	if(changed == text)
		return result;
	std::error_code ignored;
	const std::filesystem::path local = std::filesystem::temp_directory_path(ignored) / ("orbislink-" + randomToken() + ".txt");
	if(writeFileReplacing(local.u8string(), changed))
		result = replaceFile(local.u8string(), remotePath);
	else
		result = FtpResult::failure(QT_TRANSLATE_NOOP("Messages", "Could not write a file on this PC."));
	std::filesystem::remove(local, ignored);
	return result;
}

FtpResult FtpClient::runCommands(const std::vector<std::string> &commands, std::string *replies)
{
	// A line break in a path would end the command there and send the rest
	// as a command of its own; a NUL would cut it short (DELE of another
	// file). Refused before anything is sent.
	for(const std::string &command : commands)
	{
		if(!safeInCommand(command))
		{
			FtpResult refused = FtpResult::failure(QT_TRANSLATE_NOOP("Messages", "The path contains a line "
				"break or a null character, which an FTP command cannot carry."));
			refused.final = true;
			return refused;
		}
	}

	const Config cfg = config();
	if(std::string why; cfg.mayChange && !cfg.mayChange(&why))
		return FtpResult::failure(why);
	CURL *curl = static_cast<CURL *>(takeHandle());
	if(!curl)
		return notStarted();

	char errorBuffer[CURL_ERROR_SIZE] = { 0 };
	struct curl_slist *list = nullptr;
	for(const std::string &command : commands)
		list = curl_slist_append(list, command.c_str());

	std::string answers;
	applyCommonOptions(curl, cfg, errorBuffer, &stopped_);
	curl_easy_setopt(curl, CURLOPT_URL, ("ftp://" + cfg.host + ":" + std::to_string(cfg.port) + "/").c_str());
	curl_easy_setopt(curl, CURLOPT_POSTQUOTE, list);
	curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
	curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, appendToString);
	curl_easy_setopt(curl, CURLOPT_HEADERDATA, &answers);

	const CURLcode code = runCurl(curl, [this] { return over(); });
	curl_slist_free_all(list);
	const bool turnedAway = notLetIn(curl, code);
	giveBack(curl, code == CURLE_OK);
	if(replies)
		*replies = answers;
	if(code != CURLE_OK)
	{
		FtpResult result = FtpResult::failure(curlMessage(code, errorBuffer));
		// The server refusing the command is its answer (a folder that is
		// not empty, a rename across disks): asking again changes nothing.
		result.final = code == CURLE_QUOTE_ERROR;
		result.refused = result.final || code == CURLE_LOGIN_DENIED;
		result.turnedAway = turnedAway;
		return result;
	}
	return FtpResult::success();
}

FtpResult FtpClient::makeDirectory(const std::string &remotePath)
{
	const std::string path = normalizeRemotePath(remotePath);
	if(!isWriteAllowed(path))
		return FtpResult::failure(QT_TRANSLATE_NOOP("Messages", "Protected system area: turn on Advanced "
			"mode in the settings."));
	return withRetries("create folder " + path, [&]() -> FtpResult {
		const FtpResult made = runCommands({ "MKD " + path });
		// A folder that is there already is what was asked for. Some servers
		// (the PS5's ftpsrv) refuse MKD for it; going into it tells.
		if(!made.ok && runCommands({ "CWD " + path }).ok)
			return FtpResult::success();
		return made;
	});
}

FtpResult FtpClient::removeFile(const std::string &remotePath)
{
	const std::string path = normalizeRemotePath(remotePath);
	if(!isWriteAllowed(path))
		return FtpResult::failure(QT_TRANSLATE_NOOP("Messages", "Protected system area: turn on Advanced "
			"mode in the settings."));
	return withRetries("delete " + path, [&]() -> FtpResult {
		return runCommands({ "DELE " + path });
	});
}

FtpResult FtpClient::removeDirectory(const std::string &remotePath)
{
	const std::string path = normalizeRemotePath(remotePath);
	if(!isWriteAllowed(path))
		return FtpResult::failure(QT_TRANSLATE_NOOP("Messages", "Protected system area: turn on Advanced "
			"mode in the settings."));
	return withRetries("delete folder " + path, [&]() -> FtpResult {
		return runCommands({ "RMD " + path });
	});
}

FtpResult FtpClient::tryRemoval(const std::string &verb, const std::string &path, std::string *said)
{
	if(!isWriteAllowed(path))
		return FtpResult::failure(std::string(QT_TRANSLATE_NOOP("Messages", "Protected system area: turn on Advanced "
			"mode in the settings.")) + " (" + path + ")");
	bool answered = false;
	// The log gets the answer's form alone, with no path nor name; whoever asked, its words.
	FtpResult result = withRetries(verb, [&]() -> FtpResult {
		// "*": a refusal, the usual answer here, does not cost the connection.
		const FtpResult sent = command("*" + verb + " " + path, said);
		answered = sent.ok;
		if(!sent.ok || startsWith(*said, "2"))
			return sent;
		FtpResult refused = FtpResult::failure(answerShape(*said, path));
		refused.final = startsWith(*said, "5");
		return refused;
	});
	if(!result.ok && answered)
		result.message = std::regex_replace(*said, std::regex("\n"), " ");
	if(!result.ok)
		result.message += " (" + path + ")";
	return result;
}

namespace {

// What a refused RMD says of the folder `path`. The words that tell a folder
// from a link may also be in a name: that of a folder in the path, or in the
// real one of a folder reached through a link, which a server that follows it
// says instead. Anything read wrongly here is files deleted.
struct Refusal
{
	bool full = false;  // "not empty", and nothing else
	bool link = false;  // "not a directory", and nothing else
	bool busy = false;
	bool other = false; // perhaps about another path
};

Refusal readRefusal(const std::string &answer, const std::string &path)
{
	std::string said = std::regex_replace(answer, std::regex("^[0-9]{3}[ -]"), "");
	// The very path asked for, which some servers repeat, becomes one sign.
	const char sign = '\x01';
	const bool strange = said.find(sign) != std::string::npos;
	for(size_t at = 0; (at = said.find(path, at)) != std::string::npos; ++at)
		said.replace(at, path.size(), 1, sign);
	said = toLower(said);
	const auto has = [&said](const char *words) { return said.find(words) != std::string::npos; };
	const bool saysFull = has("not empty"), saysLink = has("not a directory");
	// Only the forms servers are known to use count, the whole answer to the
	// letter: "Directory not empty", "PATH: Directory not empty", "ENOTEMPTY:
	// directory not empty, rmdir 'PATH'"... Any other word may be a name or
	// another path: "PATH: Two: Directory not empty" is about "PATH: Two".
	static const std::regex known("(?:(?:enotempty|enotdir|error|\\[errno [0-9]+\\]|rmd|rmdir|remove|directory delete failed"
		"|(?:can't|cannot|could not) (?:remove|delete)(?: (?:the )?(?:directory|dir))?|(?:the )?directory):? ){0,4}"
		"(?:(?:\\x01/?(?::|,| -)|[\"'`(<\\[]\\x01/?[\"')>\\]](?::|,| -)?) (?:remove \\x01: )?(?:directory not empty|not a directory)"
		"|(?:(?:\\x01/?|[\"'`(<\\[]\\x01/?[\"')>\\]]) is |is )?(?:not empty|not a directory))"
		"\\.?(?: \\((?:os error |errno )?[0-9]+\\))?"
		"(?: *|(?::|,)? (?:rmd |rmdir )?(?:\\x01/?|[\"'`(<\\[]\\x01/?[\"')>\\]]))");
	const bool clear = !strange && said.size() < 200 && std::regex_match(said, known);
	Refusal is;
	is.full = clear && saysFull;
	is.link = clear && saysLink;
	is.busy = has("busy");
	// For the message alone: a slash that starts a path ("Input/output error" has none), or the words in no known form.
	for(size_t at = 0; (at = said.find_first_of("/\\", at)) != std::string::npos; ++at)
		is.other = is.other || at == 0 || (said[at - 1] != sign && !std::isalnum(static_cast<unsigned char>(said[at - 1])));
	is.other = is.other || (!clear && saysFull != saysLink);
	return is;
}

} // namespace

std::string answerShape(const std::string &answer, const std::string &path)
{
	// Only these words are written; any other may be part of a name.
	static const std::string known = " a action already an and are at be been busy but by can cannot can't contains could "
		"couldn't delete deleted denied device dir directory does doesn't ebusy empty enoent enotdir enotempty eperm errno "
		"error exist exists fail failed failure file files folder for found has have in input is it link mounted no not of on "
		"only operation or os output permission permitted refused remove removed requested resource rmd rmdir still such taken "
		"that the there this to unable unavailable unknown unlink unlinkat use was with ";
	std::string text = answer, shape, word;
	for(size_t at = 0; (at = text.find(path, at)) != std::string::npos; ++at)
		text.replace(at, path.size(), "/");
	const auto letter = [](char c) { return static_cast<unsigned char>(c) >= 0x80 || std::isalpha(static_cast<unsigned char>(c)); };
	for(size_t at = 0; at <= text.size() && shape.size() < 200; ++at)
	{
		const char c = at < text.size() ? text[at] : ' ';
		if(letter(c) || std::isdigit(static_cast<unsigned char>(c)) || c == '/' || c == '\\' || c == '_'
			|| (c == '\'' && !word.empty() && at + 1 < text.size() && letter(text[at + 1])))
		{
			word += c;
			continue;
		}
		if(!word.empty())
			shape += word.find_first_of("/\\") != std::string::npos ? "<path>"
				: at == 3 || known.find(" " + toLower(word) + " ") != std::string::npos ? word // at 3: the code
				: word.find_first_not_of("0123456789") == std::string::npos ? "<number>" : "<name>";
		word.clear();
		shape += static_cast<unsigned char>(c) < 0x20 ? ' ' : c;
	}
	return trim(shape);
}

std::string deletedSoFar(bool some)
{
	return std::string(some ? QT_TRANSLATE_NOOP("Messages", "Part of it was already deleted")
							: QT_TRANSLATE_NOOP("Messages", "Nothing was deleted")) + ": ";
}

FtpClient::FolderIs FtpClient::askFolder(const std::string &remotePath, FtpResult *why, bool emptied)
{
	const std::string path = normalizeRemotePath(remotePath);
	std::string said;
	*why = tryRemoval("RMD", path, &said);
	if(why->ok)
		return FolderIs::Gone;
	if(!why->final || said.empty()) // empty: never asked, a line break in the name
		return FolderIs::Unsure;
	// Never when the path itself has the words: they could be the name repeated.
	const std::string name = toLower(path);
	const bool named = name.find("not empty") != std::string::npos || name.find("not a directory") != std::string::npos;
	const Refusal is = readRefusal(said, path);
	const bool full = is.full && !named;
	const bool link = is.link && !named;
	const std::string text = full
		? QT_TRANSLATE_NOOP("Messages", "Something the listing does not show is still in it, perhaps a link to a "
			"drive that is not connected")
		: emptied
		? QT_TRANSLATE_NOOP("Messages", "What was in it was deleted, but the console did not delete the folder itself")
		: link
		? QT_TRANSLATE_NOOP("Messages", "It is a link the console did not delete; what it leads to was not touched")
		: is.other
		? QT_TRANSLATE_NOOP("Messages", "Stopped for safety: this app is not sure what the console's answer means. "
			"It may be about another path, perhaps the real one of a folder reached through a link: nothing in it was "
			"touched. If so, open the folder by its real path and delete, move or change it there")
		: is.busy
		? QT_TRANSLATE_NOOP("Messages", "It is in use, or a mounted folder (ShadowMountPlus, a USB drive): nothing "
			"in it was touched. Unmount it first")
		: named
		? QT_TRANSLATE_NOOP("Messages", "Its name, or that of a folder it is in, has the words the console answers "
			"with (\"not empty\", \"not a directory\"), so the answer cannot be trusted: nothing in it was touched. "
			"Rename that folder first")
		: QT_TRANSLATE_NOOP("Messages", "Stopped for safety: the console did not say whether it is a folder or a "
			"link: nothing in it was touched");
	if(!full && !link)
		logWarning("FTP: a folder was left as it was, for safety; the console's answer to RMD: " + answerShape(said, path));
	why->message = text + ": " + path + " (" + said + ")";
	return full ? FolderIs::Full : link ? FolderIs::Link : FolderIs::Unsure;
}

FtpResult FtpClient::removeFolderOrLink(const std::string &remotePath, bool *full, bool emptied)
{
	*full = false;
	std::string said;
	const FtpResult link = tryRemoval("DELE", normalizeRemotePath(remotePath), &said);
	if(link.ok || !link.final)
		return link;
	FtpResult why;
	*full = askFolder(remotePath, &why, emptied) == FolderIs::Full;
	return why;
}

FtpResult FtpClient::rename(const std::string &fromPath, const std::string &toPath)
{
	const std::string from = normalizeRemotePath(fromPath);
	const std::string to = normalizeRemotePath(toPath);
	if(!isWriteAllowed(from) || !isWriteAllowed(to))
		return FtpResult::failure(QT_TRANSLATE_NOOP("Messages", "Protected system area: turn on Advanced "
			"mode in the settings."));
	return withRetries("rename " + from, [&]() -> FtpResult {
		return runCommands({ "RNFR " + from, "RNTO " + to });
	});
}

FtpResult FtpClient::moveThere(const std::string &fromPath, const std::string &toPath)
{
	const FtpResult moved = rename(fromPath, toPath);
	if(moved.ok)
		return moved;
	const std::string from = normalizeRemotePath(fromPath), to = normalizeRemotePath(toPath);
	std::vector<FtpEntry> entries;
	if(const FtpResult looked = list(parentFolder(from), &entries); !looked.ok)
		return looked;
	if(int64_t size = -1; listed(entries, from) || (remoteSize(from, &size).ok && size > 0)) // a listing may leave it out
		return moved;
	entries.clear();
	const FtpResult looked = list(parentFolder(to), &entries);
	return !looked.ok ? looked : listed(entries, to) ? FtpResult::success() : moved;
}

int lastAside(const std::vector<FtpEntry> &entries, const std::string &path)
{
	int last = 0;
	for(const FtpEntry &entry : entries)
	{
		const std::string start = path + ".orbislink-" + installationId() + "-";
		if(!startsWith(entry.path, start) || !endsWith(entry.path, "old"))
			continue;
		const int number = std::max(std::atoi(entry.path.c_str() + start.size()), 1);
		if(entry.path == asideOf(path, number))
			last = std::max(last, number);
	}
	return last;
}

std::string FtpClient::keptAside(const std::string &path)
{
	const std::string of = normalizeRemotePath(path);
	std::vector<FtpEntry> entries;
	list(parentFolder(of), &entries);
	const int last = lastAside(entries, of);
	return last > 0 ? asideOf(of, last) : std::string();
}

FtpResult FtpClient::renameOver(const std::string &fromPath, const std::string &toPath)
{
	const std::string to = normalizeRemotePath(toPath), folder = parentFolder(to);
	FtpResult put = moveThere(fromPath, to);
	if(put.ok || !put.final)
		return put;
	// Refused: perhaps over the file that is there.
	std::vector<FtpEntry> entries;
	if(!list(folder, &entries).ok || !listed(entries, to))
		return put;
	for(const FtpEntry &entry : entries)
		if(entry.path == to && entry.isDirectory)
			return FtpResult::failure(QT_TRANSLATE_NOOP("Messages", "There is a folder with that name on the console: nothing "
				"was put in its place."));
	const std::string aside = asideOf(to, lastAside(entries, to) + 1);
	if(const FtpResult away = moveThere(to, aside); !away.ok)
		return away.final ? put : FtpResult::failure(std::string(QT_TRANSLATE_NOOP("Messages", "The connection was lost "
			"while a file was being replaced. If it is not in its place, it is in")) + ": " + aside);
	put = moveThere(fromPath, to);
	if(!put.ok && !moveThere(aside, to).ok)
		return FtpResult::failure(std::string(QT_TRANSLATE_NOOP("Messages", "The new file did not take the old one's "
			"place, and the old one could not go back to it. It is in")) + ": " + aside);
	entries.clear();
	if(!put.ok || !list(folder, &entries).ok)
		return put;
	if(!listed(entries, to))
		return FtpResult::failure(std::string(QT_TRANSLATE_NOOP("Messages", "The console says that the new file took the old one's "
			"place, but it is not there. The old one is in")) + ": " + aside);
	removeFile(aside);
	return put;
}

FtpResult FtpClient::replaceFile(const std::string &localPath, const std::string &remotePath)
{
	const std::string path = normalizeRemotePath(remotePath), part = path + ".orbislink-" + installationId() + "-new";
	FtpResult put = upload(localPath, part);
	if(put.ok)
		put = renameOver(part, path);
	if(!put.ok)
		removeFile(part);
	return put;
}

FtpResult FtpClient::setPermissions(const std::string &remotePath, const std::string &mode)
{
	const std::string path = normalizeRemotePath(remotePath);
	if(mode.empty() || mode.size() > 4 || mode.find_first_not_of("01234567") != std::string::npos)
		return FtpResult::failure("not an octal mode: " + mode);
	if(!isWriteAllowed(path))
		return FtpResult::failure(QT_TRANSLATE_NOOP("Messages", "Protected system area: turn on Advanced "
			"mode in the settings."));
	return runCommands({ "SITE CHMOD " + mode + " " + path });
}

bool FtpClient::hasFeature(const std::string &feature)
{
	{
		std::lock_guard<std::mutex> lock(featureMutex_);
		if(featuresKnown_)
			return std::find(features_.begin(), features_.end(), toUpper(feature)) != features_.end();
	}
	// "*": a server without FEAT answers with an error, and that is no failure.
	std::string replies;
	const FtpResult asked = runCommands({ "*FEAT" }, &replies);
	std::vector<std::string> found;
	// "211-Features:", then one feature a line, each line starting with a
	// space ("␠MLSD", "␠REST STREAM"), then "211 End".
	std::istringstream lines(replies);
	std::string line;
	while(std::getline(lines, line))
	{
		if(line.size() < 2 || line[0] != ' ')
			continue;
		std::istringstream words(trim(line));
		std::string word;
		if(words >> word)
			found.push_back(toUpper(word));
	}
	std::lock_guard<std::mutex> lock(featureMutex_);
	// Not reached at all (the console away): asked again next time.
	if(!asked.ok && found.empty())
		return false;
	features_ = found;
	featuresKnown_ = true;
	if(!found.empty())
	{
		std::string list;
		for(const std::string &name : found)
			list += (list.empty() ? "" : " ") + name;
		logDebug("FTP: the server offers " + list);
	}
	return std::find(features_.begin(), features_.end(), toUpper(feature)) != features_.end();
}

FtpResult FtpClient::command(const std::string &line, std::string *reply)
{
	std::string replies;
	const FtpResult result = runCommands({ line }, &replies);
	if(reply)
		*reply = lastAnswer(replies); // not the login's lines before it
	return result;
}

} // namespace orbislink
