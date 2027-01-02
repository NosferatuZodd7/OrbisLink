// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace orbislink {

struct FtpEntry
{
	std::string name;
	std::string path;          // absolute path on the console
	int64_t size = 0;
	bool isDirectory = false;
	bool isSymlink = false;
	std::string permissions;   // "drwxr-xr-x", when the server gives it
	std::string modified;      // raw date text, as it comes from LIST
	std::string rawLine;
};

struct FtpResult
{
	bool ok = false;
	std::string message;
	bool cancelled = false;
	// The server's own answer, which asking again will not change: access
	// refused, or no such file. Not retried.
	bool final = false;
	// The server said no for good (5xx) when reading, or to the login for a command: it is there.
	// Wider than `final`: it says nothing of whether the file is there.
	bool refused = false;
	// The server did not let one more connection in: nothing was asked on it.
	bool turnedAway = false;

	static FtpResult success() { FtpResult r; r.ok = true; return r; }
	static FtpResult failure(std::string message)
	{
		FtpResult r;
		r.message = std::move(message);
		return r;
	}
};

// For the log, so that a new form of answer can be added: `answer`, about
// `path`, with no path, name or number in it.
std::string answerShape(const std::string &answer, const std::string &path);
// What a deletion that stopped inside a folder says before the reason.
std::string deletedSoFar(bool some);

// Which of the files this installation set aside for `path` is the newest, of
// a listing of its folder: 1 for "-old", 2 for "-2-old"; 0 when there is none.
int lastAside(const std::vector<FtpEntry> &entries, const std::string &path);

// Return false to cancel the operation.
using FtpProgressCallback = std::function<bool(int64_t done, int64_t total)>;

// Whether a file on this PC begins as a program of a console: a SELF (of a PS4 or of a PS5), or the ELF it is once decrypted.
bool isProgramFile(const std::string &path);

// FTP client on top of libcurl for GoldHEN's server (port 2121, anonymous
// login, passive mode) — §5.5 — and etaHEN's on the PS5 (port 1337).
//
// One file at a time by default: HEN FTP servers are fragile with parallel
// connections. The person may ask for more of each console (Config::atOnce).
class FtpClient
{
public:
	struct Config
	{
		std::string host;
		uint16_t port = 2121;
		std::string user = "anonymous";
		std::string password = "anonymous@orbislink";
		bool passive = true;
		int idleTimeoutSeconds = 30; // §5.5
		int connectTimeoutSeconds = 10;
		int maxRetries = 3;          // automatic reconnection
		// How many files at the same time: none is 1. Shared with whoever keeps it, and looked at before each file: more
		// begin at once when it goes up; when it goes down those under way end, and no other begins.
		std::shared_ptr<const std::atomic<int>> atOnce;
		// The server refused one file more while it took others: mostLetIn() says how many, a moment later. From any thread.
		std::function<void()> tookFewer;
		bool advancedMode = false;   // desbloqueia as zonas protegidas
		// For copies, and only of a console known to be a PS5: its files as they are on its disk. ftpsrv, the FTP server
		// of most PS5 jailbreaks, sends a program (a SELF: eboot.bin, .prx) decrypted, and says that size, until it is told
		// SELF. Each connection of the client tells it before anything else, and is not used unless the server says that
		// it is off; a server without that command is taken to send files as they are.
		bool asStored = false;
		// Asked before each command and each file sent, and before a file read goes on from what is here already
		// (net/who_answers.h); false, with why: nothing goes. Other reading is not asked about.
		std::function<bool(std::string *why)> mayChange;
		// The connection was lost, and is about to be made again: whoever answered may not be who answers now.
		std::function<void()> connectionLost;
	};

	static constexpr int kMostAtOnce = 10;
	// What `config` asks for, from 1 to that.
	static int filesAtOnce(const Config &config);
	// The most files its server had under way at the same time, since the program started.
	static int mostLetIn(const Config &config);

	explicit FtpClient(Config config);
	~FtpClient();

	void setConfig(const Config &config);
	Config config() const;

	// With asStored: whether the server sends files as they are, and why not. Without it nothing is asked. `progress` is
	// only asked whether to go on, while the server does not answer.
	FtpResult ready(const FtpProgressCallback &progress = nullptr);
	// Checks whether the server answers (used by ConsoleManager).
	bool probe(std::string *detail = nullptr);
	// When the server last answered this client (monotonicMillis(); -1:
	// never). A transfer under way counts: a server busy with it may not
	// greet another connection.
	int64_t lastAnsweredMs() const;

	FtpResult list(const std::string &remoteDir, std::vector<FtpEntry> *entries);
	// Whether the server can go into `remotePath` as a folder. A listing does
	// not say where a symbolic link points; this asks.
	bool isDirectory(const std::string &remotePath);
	// Whether the server names `feature` ("MLSD", "MDTM", "UTF8") in its
	// FEAT reply. Asked once per server; a server without FEAT has none.
	bool hasFeature(const std::string &feature);
	// One command as it is — a server's own, like ftpsrv's MTRW — and what
	// the server answered (the reply lines).
	FtpResult command(const std::string &line, std::string *reply = nullptr);
	FtpResult upload(const std::string &localPath, const std::string &remotePath,
		FtpProgressCallback progress = nullptr, bool resume = false);
	// A dropped transfer (the console's "426", a lost connection) goes on
	// from the byte it reached, again and again while each try makes
	// headway. `progress` counts the bytes this call brings (not those
	// already here when resuming).
	FtpResult download(const std::string &remotePath, const std::string &localPath,
		FtpProgressCallback progress = nullptr, bool resume = false);
	// `waitForRoom`: turned away while files are under way, it asks again as they end.
	FtpResult remoteSize(const std::string &remotePath, int64_t *size, bool waitForRoom = false);
	// Whether a file is there, asked of itself: false only when the server refuses to read it too, as some do not do SIZE.
	bool isThere(const std::string &remotePath);
	// Whether a listing shows that the path, or a folder on its way, is not there.
	bool isMissing(const std::string &path);
	// The room left on the disk `remoteDir` is on (AVBL), from a server that
	// says; false when it does not (the consoles' servers mostly do not):
	// it is not asked again then.
	bool freeSpace(const std::string &remoteDir, int64_t *bytes);
	// The server answered AVBL with an error (or without a number): it does
	// not say how much room is left.
	bool refusedFreeSpace() const { return noFreeSpace_.load(); }
	// `length` bytes of a file from `offset` (fewer at its end), into memory:
	// enough to read a package's or a disc's header without fetching it.
	FtpResult read(const std::string &remotePath, int64_t offset, size_t length, std::vector<uint8_t> *bytes);
	// A small text file, whole. One the console says is not there reads as
	// empty; any other failure to read it is a failure, never an empty file.
	// So is one that is missing while a copy of it is left aside: perhaps a change
	// was cut halfway, perhaps a person deleted it, and only a person knows.
	FtpResult readText(const std::string &remotePath, std::string *text);
	// Writes what `change` makes of that text, when it is something else, as
	// replaceFile() does. Nothing is written when the text could not be read.
	FtpResult editText(const std::string &remotePath, const std::function<std::string(const std::string &)> &change);
	FtpResult makeDirectory(const std::string &remotePath);
	FtpResult removeFile(const std::string &remotePath);
	FtpResult removeDirectory(const std::string &remotePath);
	// What a listing calls a folder may be a symbolic link to one, or a folder
	// mounted there: the PS5's servers list with stat(), LIST and MLSD alike,
	// and nothing in the listing tells. Whoever is about to delete or move what
	// is in a listed folder asks first, or it is what the link leads to that
	// goes. Asked with RMD, which takes an empty folder (Gone) and changes
	// nothing else: "not empty" is a real folder (Full), "not a directory" a
	// link. A mounted folder is refused as busy; that, and any other answer, is
	// Unsure, and nothing in it may be touched. So is any answer about a path
	// with those words in it, or in no form servers are known to use: it may be
	// about another path. `why` says it, and where; of a Full one, or `emptied`,
	// for whoever has already deleted all that is listed in it.
	enum class FolderIs { Full, Gone, Link, Unsure };
	FolderIs askFolder(const std::string &remotePath, FtpResult *why, bool emptied = false);
	// Deletes what a listing calls a folder, when it is a link (as a link: DELE,
	// which never takes a folder with something in it) or an empty folder.
	// Refused with `full`, it is a real folder: only then may the caller delete
	// what is in it, and ask again, with `emptied`.
	FtpResult removeFolderOrLink(const std::string &remotePath, bool *full, bool emptied = false);
	FtpResult rename(const std::string &fromPath, const std::string &toPath);
	// Of something known to be there. When the answer is lost, or asking again
	// finds nothing to rename, what is there by now says whether it was done.
	FtpResult moveThere(const std::string &fromPath, const std::string &toPath);
	// Gives `fromPath` the name `toPath`, over the file that has it. A server that
	// does not rename over a file gets that one moved aside first
	// (<name>.orbislink-<installation>-old): deleted once the new one is seen in
	// its place, and put back when it cannot go there. One left aside before is
	// never touched, not even with the file missing: a person may have deleted it.
	// Never over a folder.
	FtpResult renameOver(const std::string &fromPath, const std::string &toPath);
	// The last copy of `path` that renameOver() left aside there; empty when there is none, or no answer.
	std::string keptAside(const std::string &path);
	// Puts a small file on the console without ever writing into the one that is
	// there: up as <name>.orbislink-<installation>-new, then renamed over it.
	FtpResult replaceFile(const std::string &localPath, const std::string &remotePath);
	// SITE CHMOD, once: a server without it says so at the first try. `mode`
	// is octal, "777".
	FtpResult setPermissions(const std::string &remotePath, const std::string &mode);

	// Stops every transfer under way at this moment (closing the app, the
	// queue stopping). One transfer alone is stopped by its own progress
	// callback returning false: the queue and the file browser share this
	// client, and stopping one must never stop the other. Operations that
	// start afterwards are not touched — there is no flag to put back.
	void cancel();
	// Ends whatever this client is doing, listings too, and all that is asked
	// of it after: for one made for a single errand.
	void stop();

	// Protected areas (§5.5): read-only unless "Advanced mode" is on.
	static bool isProtectedPath(const std::string &remotePath);
	bool isWriteAllowed(const std::string &remotePath) const;

	// Shortcuts suggested in FtpBrowser.
	static std::vector<std::string> shortcutPaths();

	std::string urlFor(const std::string &remotePath) const;

	// Exposed for tests: lenient parser of the LIST reply.
	static std::vector<FtpEntry> parseListing(const std::string &listing, const std::string &baseDir);
	// Exposed for tests: the MLSD reply ("type=dir;size=0;modify=…; name").
	// Its exact time is kept, and written as LIST writes it too, so code that
	// reads either kind of listing reads the same thing.
	// `unread`: whether a line in it was not MLSD. The folder's own (cdir) and
	// the one above it (pdir) are, and all there is in an empty folder's.
	static std::vector<FtpEntry> parseMachineListing(const std::string &listing, const std::string &baseDir,
		int64_t nowUnix, bool *unread = nullptr);

	// Lets go of the connections kept open for the next operation, those put down at least so long ago: some servers take only
	// one at a time, and another of this app's may be waiting for it.
	void dropIdleHandles(int64_t restedMs = 0);

private:
	struct Slot;
	FtpResult withRetries(const std::string &what, const std::function<FtpResult()> &operation);
	// One SIZE, without retries: remoteSize() and the upload's own retries use it.
	FtpResult querySize(const std::string &path, int64_t *size);
	FtpResult uploadOnce(const std::string &localPath, const std::string &path,
		const FtpProgressCallback &progress, int64_t localSize, int64_t from, int64_t *reached, uint64_t generation);
	FtpResult downloadOnce(const std::string &path, const std::string &localPath,
		const FtpProgressCallback &progress, int64_t from, int64_t carried, int64_t *reached, bool *restRefused,
		uint64_t generation);
	bool cancelledSince(uint64_t generation) const { return cancelGeneration_.load() != generation; }
	// Quote commands (MKD, DELE, RNFR/RNTO, SITE…), on a connection of the pool.
	FtpResult runCommands(const std::vector<std::string> &commands, std::string *replies = nullptr);
	// DELE or RMD of `path`, and the server's own words to it.
	FtpResult tryRemoval(const std::string &verb, const std::string &path, std::string *said);
	// Whether this client, or the thread that asks, was stopped for good.
	bool over() const;
	// What an operation without a connection answers.
	FtpResult notStarted();
	// Tells the server SELF on a connection just made (Config::asStored).
	FtpResult turnDecryptionOff(void *handle, const std::function<bool()> &stop);
	// The connections kept open between operations (see takeHandle).
	void *takeHandle(const std::function<bool()> &stop = nullptr); // `stop`: asked while SELF waits for its answer
	void giveBack(void *handle, bool reusable, bool slot = false); // `slot`: whoever calls holds one
	// A server that lets no more in is asked for no more than it takes, for a while, and the one turned away waits its turn:
	// true when to try again. `refusals`: how many in a row this file had; 0 is not a file, and the next one leaves room.
	// With none of the others let in since `since` (timesLetIn() before this one tried), it is not for lack of room that
	// nothing answers: false.
	bool askForFewer(int refusals, uint64_t since);
	uint64_t timesLetIn() const;

	mutable std::mutex mutex_;
	Config config_;
	// Goes up with each cancel(): a transfer stops when it changed since it began.
	std::atomic<uint64_t> cancelGeneration_ { 0 };
	std::atomic<bool> stopped_ { false };
	// AVBL was answered with an error once: the server has no such command.
	std::atomic<bool> noFreeSpace_ { false };
	// Easy handles at rest, each keeping its connection (and login) to the
	// console, with when each was put down. Reused for the next operation
	// instead of a new connection each time; let go after a short while.
	std::mutex poolMutex_;
	std::vector<std::pair<void *, int64_t>> idle_;
	std::atomic<bool> noDecryption_ { false }; // the server does not know SELF: it is not told again
	// FEAT, asked once per server.
	std::mutex featureMutex_;
	bool featuresKnown_ = false;
	std::vector<std::string> features_;
	// MLSD offered but answered with nothing usable: LIST from then on.
	std::atomic<bool> mlsdBroken_ { false };
	// When the server last answered an operation of this client (or moved
	// bytes of a transfer), on monotonicMillis(); -1 before that.
	std::atomic<int64_t> lastAnsweredMs_ { -1 };
	int slotsInUse_ = 0; // files under way; under the mutex the slots of all clients share
};

} // namespace orbislink
