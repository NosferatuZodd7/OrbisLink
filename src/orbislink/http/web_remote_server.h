// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/common/json.h"
#include "orbislink/net/socket_compat.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace orbislink {

// The phone page: a small web server so a phone on the same network can see
// the queue, upload files to this PC and send them on with the app's own
// flows (install or FTP).
//
// It is a separate listener from LocalHttpServer on purpose. That one serves
// packages to the console: no cookies, no uploads, only the console's IP. This
// one talks to people's browsers, so it has the opposite needs — pairing,
// sessions, CSRF, uploads — and mixing both on one port would mean loosening
// the console's strict rules for requests that are not the console's. Here,
// every rule is its own:
//
// - off unless asked for; bound to one LAN interface (never 0.0.0.0);
// - only clients on private, link-local or loopback addresses;
// - the Host header must name this server's address (DNS rebinding);
// - a pairing code (6–8 digits) gives a session: a 256-bit random cookie,
//   HttpOnly and SameSite=Strict, that expires and can be revoked; wrong codes
//   lock the pairing for the address they came from for a while, longer each
//   time, and too many wrong codes from everywhere together lock it for all;
// - every request but the page itself and the login needs that session; every
//   change is a POST with the session's CSRF token in a header and a strict
//   Content-Type;
// - uploads have a size limit checked before and while reading, safe names,
//   no way out of the incoming folder, a free-space check, a temporary file
//   renamed at the end, and never take the place of a file already there;
// - requests with broken or huge headers, or that take too long to send
//   them, are answered 4xx and closed; small requests have a deadline for the
//   whole of them, uploads a minimum pace; the number of connections is
//   capped, in all and for each address;
// - a request refused before its body was read is answered at once, and what
//   still comes of it is dropped for a while: a browser that is still sending
//   when the connection closes shows a network error instead of the answer;
// - what a paired device may do is turned on and off here, the same for every
//   device, and looked at on every request and while an upload comes in (`can`
//   in GET /api/state, which names no game while Library is off);
// - GET /api/library and POST /api/library/install ({"console", "items"}, one
//   console at a time) need
//   the Library permission: things are named by identifiers, never by a path,
//   and a request that does not name its console is refused;
// - GET /api/library/cover?id=&v= needs it too: a PNG or a JPEG by its first
//   bytes, whatever the file is called, or nothing;
// - GET /api/captures?console=, /api/captures/thumb?console=&id= and
//   /api/captures/file?console=&id=[&save=1] need the Captures permission, off
//   unless turned on. A file is read from the console piece by piece as the
//   phone takes it, with one Range at most, never kept here, and is cut off when
//   the permission is turned off or the device removed. Captures never take every place an
//   address has, so the page's other requests go on.
//
// The app's side (what the queue holds, what a button does) comes through the
// callbacks in Backend, called from the server's threads.
class WebRemoteServer
{
public:
	struct Config
	{
		std::string bindAddress;           // empty = 127.0.0.1
		uint16_t port = 8800;
		bool autoSelectPort = true;
		// Where uploads land (made if missing). Required to accept uploads.
		std::string incomingDirectory;
		int64_t maxUploadBytes = int64_t(64) * 1024 * 1024 * 1024;
		// Free space kept on the disk after an upload.
		int64_t keepFreeBytes = int64_t(256) * 1024 * 1024;
		int64_t sessionLifetimeSeconds = 12 * 60 * 60;
		size_t maxSessions = 16;
		int pairingCodeDigits = 6;          // 6–8
		int maxFailedLogins = 5;            // wrong codes in a row from one address before a lockout
		int64_t lockoutMs = 30 * 1000;      // the first lockout; doubles each time
		int64_t maxLockoutMs = 15 * 60 * 1000;
		// Wrong codes from every address together: past this many within the
		// window, nobody can pair until the oldest of them is out of it. It
		// bounds guessing from many addresses at once.
		int maxFailedLoginsTotal = 50;
		int64_t failedLoginWindowMs = 15 * 60 * 1000;
		int headerTimeoutMs = 10 * 1000;    // the whole request head
		// The login and the other small JSON requests: head and body together,
		// from the moment the connection is taken.
		int smallRequestTimeoutMs = 5 * 1000;
		int bodyIdleTimeoutMs = 30 * 1000;  // silence while a body comes in, or nothing of an answer read
		// An upload slower than this on average (over the last window, once
		// the grace time is over) is cut off: it would hold a connection for
		// days with a few bytes now and then.
		int64_t minUploadBytesPerSecond = 16 * 1024;
		int uploadGraceMs = 10 * 1000;
		int uploadRateWindowMs = 30 * 1000;
		size_t maxHeaderBytes = 16 * 1024;
		// An answer given before the body was read whole: what still comes is
		// dropped for this long, up to this many bytes, and only then is the
		// connection closed. It keeps its place until then.
		int refusedDrainMs = 10 * 1000;
		int64_t refusedDrainBytes = int64_t(256) * 1024 * 1024;
		int maxConnections = 16;
		int maxConnectionsPerClient = 4;    // from one address at once
		int backlog = 16;
	};

	// The page's files, by path ("/", "/app.js"…). Public: they hold no data.
	struct Asset
	{
		std::string contentType;
		std::string body;
	};

	// What came in: a file, or a folder (its files sent together).
	struct Upload
	{
		std::string id;
		std::string name;    // the file or folder name, as on disk
		std::string path;    // its local path (never sent to the browser)
		bool folder = false;
		int64_t bytes = 0;
		int files = 0;
		bool hasPkg = false; // a .pkg, or a folder with one inside
		int64_t addedAtUnix = 0;
	};

	enum class Permission
	{
		Library, // "library" in `can`: see, send and install, and the queue's buttons
		Captures, // "captures"
		StoreCheats, // "store"
		Payloads, // "payloads"
		Delete, // "delete"
	};
	// Those codes, as the settings keep them; one not known allows nothing.
	static std::set<Permission> permissionsOf(const std::vector<std::string> &codes);

	struct LibraryAnswer
	{
		enum class Result
		{
			Accepted,
			Unknown, // no such console or item
			Question, // refused, or to be answered first: `code` says which, `error` in words
		};
		Result result = Result::Unknown;
		std::string code;
		std::string error;
		int queued = -1; // how many of the things asked for go, when not all of them do
		std::function<void()> then; // what sends them, called once and only while it is still allowed
	};

	// A capture opened to be read. `read` is called by one thread at a time.
	struct CaptureFile
	{
		int64_t size = 0;
		std::string contentType; // one not known here is sent as application/octet-stream
		std::string name;        // the one to save it with
		// From 1 to `length` bytes from `offset`; false when they cannot be read.
		std::function<bool(int64_t offset, size_t length, std::vector<uint8_t> *bytes)> read;
	};

	// What these say goes to the browser as it is: no path of this PC in it.
	struct Backend
	{
		// The app's state as a JSON object (console, services, queue).
		std::function<Json()> state;
		// "cancel", "retry" (with the jobs), "pause", "resume", "clear"
		// (takes what has ended off the list; with none). `console` is the one
		// a retry is for, and empty for the others.
		// Returns false with `error` set when it does not apply.
		std::function<bool(const std::string &action, const std::vector<std::string> &ids, const std::string &console,
			std::string *error)>
			queueAction;
		// Sends uploaded files or folders on to that console: `install` true installs them
		// (their .pkg), false uploads them over FTP to `directory` (empty:
		// the app's upload folder). The paths are ones this server wrote.
		// Runs as installShared does.
		std::function<LibraryAnswer(const std::string &console, const std::vector<std::string> &paths, bool install,
			const std::string &directory)>
			send;
		// More of what came in, for GET /api/state (an object, every second for
		// every device): what it is and how it stands on the console.
		std::function<Json(const Upload &upload)> aboutUpload;
		// What of this PC can be installed.
		std::function<Json()> library;
		// `library` in GET /api/state: how much there is and whether it changed.
		// Asked every second by every device: it must not touch the disk.
		std::function<Json()> librarySummary;
		// The picture of one of them and the version it has now; false when it
		// has none. One at a time, and never more than a cover's bytes. It may
		// still be running after stop(), so it must own whatever it uses.
		std::function<bool(const std::string &id, std::string *bytes, std::string *version)> libraryCover;
		// What of it can be installed on that console (its identifier: 8 lowercase
		// hex digits). It may wait for a disk and still be running after stop(), so
		// it must own whatever it uses; the answer's `then` is never called after stop().
		std::function<LibraryAnswer(const std::string &console, const std::vector<std::string> &items)> installShared;
		// A console's captures, all three or none. They may take a while (FTP),
		// but stop() waits for one under way: cancel what they wait for first.
		// Of a Question only `code` is sent on ("off"), never `error`.
		std::function<LibraryAnswer(const std::string &console, Json *list)> captures;
		// Its small picture, a JPEG or a PNG. Unknown when it has none.
		std::function<LibraryAnswer(const std::string &console, const std::string &id, Asset *picture)> captureThumb;
		// Asked for every request, so also at each jump inside a video.
		std::function<LibraryAnswer(const std::string &console, const std::string &id, CaptureFile *file)> captureOpen;
	};

	WebRemoteServer();
	~WebRemoteServer();
	WebRemoteServer(const WebRemoteServer &) = delete;
	WebRemoteServer &operator=(const WebRemoteServer &) = delete;

	bool start(const Config &config, std::string *error = nullptr);
	void stop();
	bool running() const { return running_.load(); }
	uint16_t port() const { return boundPort_; }
	std::string bindAddress() const;
	std::string url() const;

	void setBackend(Backend backend);
	void setAssets(std::map<std::string, Asset> assets);
	// What every paired device may do, from the next request on. Library alone
	// until this is called.
	void setPermissions(std::set<Permission> permissions);

	// The pairing code shown on the PC; a new one on every start.
	std::string pairingCode() const;
	std::string rotatePairingCode();
	// "Disconnect devices": every session ends now.
	void revokeAllSessions();
	int sessionCount() const;
	std::vector<Upload> uploads() const;
	// Bytes the uploads on their way still expect, held back from the free
	// space each new upload is checked against.
	int64_t reservedUploadBytes() const;

	// The rules, exposed for the tests.
	// Private (10/8, 172.16/12, 192.168/16), link-local (169.254/16) or
	// loopback (127/8) IPv4 addresses.
	static bool isLanClient(const std::string &address);
	// A path relative to the incoming folder as the browser sent it
	// ("folder/sub/file.pkg"), made into safe parts. False when it tries to
	// leave the folder or cannot be made safe: "..", an absolute path, a
	// drive letter, a colon, a NUL or other control character, a backslash,
	// text that is not UTF-8, invisible format characters (bidi overrides,
	// zero-width spaces) or names Windows would act on (desktop.ini,
	// shortcuts: .lnk, .url, .scf).
	static bool sanitizeRelativePath(const std::string &relative, std::vector<std::string> *parts);
	// "Host: 192.0.2.10:8800" names this server bound at that address.
	static bool hostMatches(const std::string &host, const std::string &bindAddress, uint16_t port);

private:
	// An install asked for, remembered so that a second tap gets its answer.
	struct Install
	{
		std::string key; // the hash of what it asks for
		std::shared_future<LibraryAnswer> answer;
		int64_t forgetAtMs = INT64_MAX;
	};
	struct Session
	{
		std::string csrf;
		int64_t expiresAtMs = 0;
		int64_t createdAtMs = 0;
		std::vector<Install> installs; // oldest first
		// Set when the device is disconnected or signs out, which ends what is on
		// its way too; its time being up does not.
		std::shared_ptr<std::atomic<bool>> removed = std::make_shared<std::atomic<bool>>(false);
	};
	struct Request;
	struct Response;
	// Wrong pairing codes from one address.
	struct LoginGuard
	{
		int failed = 0;            // in a row, since the last lockout or success
		int lockouts = 0;          // since the last success
		int64_t lockedUntilMs = 0;
		int64_t lastFailureMs = 0;
	};

	void acceptLoop(socket_t listener);
	// Forgets an address with no connection left (mutex_ held).
	void forgetIfGoneLocked(const std::string &peerAddress);
	// True when it was answered with some of its body not read.
	bool handleConnection(socket_t client, const std::string &peerAddress);
	void route(socket_t client, Request &request, Response *response);
	void handleLogin(const Request &request, const std::string &body, Response *response);
	void handleUpload(socket_t client, Request &request, Response *response);
	void handleSend(const Request &request, const Json &body, Response *response);
	void handleLibrary(const Request &request, const Json &body, Response *response);
	void handleCaptures(socket_t client, const Request &request, Response *response);
	bool sessionFor(const Request &request, Session *out);
	bool allowed(Permission permission) const;
	// After any wait: closing, the device removed, or the permission it needs
	// (`library`) turned off. The answer is then written.
	bool noLongerAllowed(const Request &request, bool library, Response *response) const;
	// What looks at files may wait for a disk, which stop() does not: it runs apart.
	static void lookApart(const std::shared_ptr<std::promise<LibraryAnswer>> &promise, std::function<LibraryAnswer()> look);
	// Waits for that; false when it is no longer allowed, with the answer written.
	bool awaited(const Request &request, const std::shared_future<LibraryAnswer> &answer, Response *response) const;
	std::string newPairingCode() const;
	// Claims a name in `directory` no file has: "name", then "name (2)"…
	std::string claimFreeName(const std::string &directory, const std::string &name, bool folder);
	// The same, with mutex_ already held.
	std::string claimFreeNameLocked(const std::string &directory, const std::string &name, bool folder);
	// Forgets the oldest uploads and folder batches past the limit (mutex_ held).
	void trimRememberedLocked();

	Config config_;
	Backend backend_;
	std::set<Permission> permissions_ { Permission::Library };
	std::map<std::string, Asset> assets_;

	std::atomic<bool> running_ { false };
	std::atomic<bool> stopping_ { false };
	socket_t listenSocket_ = ORBISLINK_INVALID_SOCKET;
	uint16_t boundPort_ = 0;
	std::thread acceptThread_;

	// The disk is read for one cover at a time, on a thread that shares only this:
	// one that does not answer holds neither the request nor stop().
	struct CoverReads
	{
		std::mutex mutex;
		std::condition_variable changed;
		bool busy = false;
	};
	const std::shared_ptr<CoverReads> coverReads_ = std::make_shared<CoverReads>();
	mutable std::mutex mutex_;
	std::condition_variable workersDone_;
	std::set<socket_t> clients_;
	int workers_ = 0; // threads still running
	int places_ = 0;  // connections taking a place, of config_.maxConnections
	struct Client
	{
		int places = 0;                // of config_.maxConnectionsPerClient
		int refused = 0;               // told "too many connections", not closed yet
		std::deque<socket_t> answered; // of those: answered, the other side has not closed yet (oldest first)
		int captures = 0;              // of its places, those asking for captures
		int captureFiles = 0;          // of those, the ones sending a file
	};
	std::map<std::string, Client> connectionsByClient_; // by address

	std::string pairingCode_;
	std::map<std::string, Session> sessions_;
	std::map<std::string, LoginGuard> loginGuards_;
	// When each recent wrong code came, from any address (oldest first).
	std::deque<int64_t> recentFailedLogins_;

	std::vector<Upload> uploads_;
	// A folder upload's top folder, by the browser's batch id and the name it
	// asked for → the name it got (another, when that one was taken).
	std::map<std::string, std::map<std::string, std::string>> batchFolders_;
	std::deque<std::string> batchOrder_; // batch ids, oldest first
	// What the uploads on their way still expect to write.
	int64_t reservedBytes_ = 0;
	// Names claimed by uploads still on their way (not on disk yet).
	std::set<std::string> claimed_;
};

} // namespace orbislink
