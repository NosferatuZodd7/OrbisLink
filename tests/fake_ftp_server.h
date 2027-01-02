// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A minimal FTP server on 127.0.0.1 for the tests, its files in memory: as
// much of the protocol as libcurl uses for FtpClient (passive mode, SIZE,
// REST, STOR, APPE, RETR, LIST, MKD, RNFR/RNTO, DELE, RMD). Faults can be
// set: a SIZE it does not know (as some console servers answer), a file
// name it never takes, a drive that fills after so many bytes, a pause per
// block, a read that fails, a data connection cut every so many bytes
// with the next SIZE refused, a limit of connections.
// Like most servers, RNTO writes over a file already there.

#include "orbislink/net/socket_compat.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace orbislink::test {

// A client that hung up (a cancelled upload) must not end the test with SIGPIPE.
#ifdef MSG_NOSIGNAL
constexpr int kFtpSendFlags = MSG_NOSIGNAL;
#else
constexpr int kFtpSendFlags = 0;
#endif

class FakeFtpServer
{
public:
	std::atomic<int> most { 0 };                   // connections at the same time; 0: any
	std::string tooMany = "421 Too many connections"; // what one more is told; empty: nothing (set before start)

	struct Faults
	{
		bool noSize = false;       // SIZE answered "502 not implemented"
		std::string refusedName;   // STOR/APPE of a file of that name: 550
		// What to answer to that command line instead of doing it: "" goes on, "close" hangs up. Runs on the server's threads.
		std::function<std::string(const std::string &line)> instead;
		std::map<std::string, std::string> listedAs; // a name the listings give in another way
		// A RNTO it is said of is done, and the connection goes before the answer.
		std::function<bool(const std::string &line)> unanswered;
		bool saysDone = false;     // when full, 226 all the same
		int64_t fullAfter = -1;    // once this many bytes were taken: 552
		bool takesTheRest = false; // when full, still reads what comes, and drops it
		int blockDelayMs = 0;      // a pause after each block received
		int64_t dropEvery = -1;    // each STOR/APPE: the data connection cut after this many bytes (426)
		bool busyAfterDrop = false; // the first SIZE after such a cut: 421, and the connection closed
		bool brokenRead = false;   // RETR of a file that is there: `readRefusal`
		std::string readRefusal = "451 read error";
		bool cutRead = false;      // 451 only after its data: the server could not read the rest
		std::string emptyReads;    // RETR of a file of that name sends nothing, with a 226
		int64_t readStopsAt = -1;  // RETR gets to this byte of the file and hangs up, unless it began there
		int lastWordMs = 0;        // RETR's 226 comes that much after its last byte
		int readStallMs = 0;       // having stayed there so long without a word, if the client does not hang up first
		std::string brokenList;    // LIST of that folder: 451
		std::string hidden;        // a name LIST leaves out: its data ended early, with a 226
		bool noRenameOver = false; // RNTO over a file that is there: 550
		bool machine = false;      // offers MLSD, and is then asked it instead of LIST
		bool strangeMachine = false; // its MLSD answer has a line that is not one
		// ftpsrv lists with stat(): a link to a folder is a folder like any
		// other. With this, as a server that uses lstat() lists it.
		bool marksLinks = false;
		bool keepsLinks = false;   // DELE of a link refused
		bool keepsFolders = false; // an empty folder refused too, as in one the server may not write to
		bool entersLinks = false;  // DELE and RMD of a link are of where it leads: a server that resolves paths itself
		bool ownWords = false;     // a refused DELE or RMD does not say why
		bool bothWords = false;    // or says two reasons at once
		// How a refused DELE or RMD says it: "%w" is the reason, "%a" the path as
		// asked, "%r" the real one, through the links on the way. Over several
		// lines: "-first\r\n550 last".
		std::string refusal = "%w";
		bool later = false;        // a refused DELE or RMD answers 450, not 550
		// As ps4-ftp: DELE is unlink(), which takes no folder, not even an empty
		// one; RMD says it is not empty, or only that it could not.
		bool ps4 = false;
		// What ftpsrv does to a program (a file beginning as a SELF): sent decrypted, and its size said so, until SELF turns
		// that over. On and Off: how each connection begins; Whole: one switch for all of them, begun on, which reads ON and
		// OFF; Stuck: always on. No: it does not know SELF.
		enum Decrypts { No, On, Off, Whole, Stuck } decrypts = No;
		int most = 0;              // no more connections than these at a time (0: any number)
		// How the one too many is sent away: this instead of the greeting or, when it is a 530, of the answer to its
		// password; "" hangs up without a word.
		std::string tooMany = "421 too many connections";
		bool awayInSilence = false; // the one too many is left connected, without a word
		const std::atomic<bool> *mute = nullptr; // while true, a new connection gets no word
		int commandDelayMs = 0;    // a pause before each answer, as a console far away
		int readDelayMs = 0;       // a pause before each 64 KB of a RETR
		bool disks = false;        // no rename from one top folder, or mounted folder, to another
	};

	FakeFtpServer()
	{
		initSocketsOnce();
		folders_.insert("/");
	}
	~FakeFtpServer() { stop(); }

	bool start(const char *address = "127.0.0.1")
	{
		address_ = address;
		listen_ = listenOn(&port_);
		if(listen_ == ORBISLINK_INVALID_SOCKET)
			return false;
		running_.store(true);
		thread_ = std::thread(&FakeFtpServer::acceptLoop, this);
		return true;
	}

	void stop()
	{
		if(!running_.exchange(false))
			return;
		wake(port_);
		if(thread_.joinable())
			thread_.join();
		closeSocketHandle(listen_);
		std::vector<std::thread> sessions;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			for(socket_t client : clients_)
				::shutdown(client, 2);
			sessions.swap(sessions_);
		}
		for(std::thread &session : sessions)
			session.join();
	}

	uint16_t port() const { return port_; }
	// The connections at rest are closed, as a server does after a while.
	void hangUp()
	{
		std::lock_guard<std::mutex> lock(mutex_);
		for(socket_t client : clients_)
			::shutdown(client, 2);
	}
	static std::string decrypted(const std::string &bytes)
	{
		return bytes.rfind("\x4F\x15\x3D\x1D", 0) == 0 || bytes.rfind("\x54\x14\xF5\xEE", 0) == 0
			? "\x7f" "ELF" + bytes.substr(8) : bytes;
	}
	void setFaults(const Faults &faults)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		faults_ = faults;
		taken_ = 0;
	}
	void putFile(const std::string &path, const std::string &bytes)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		files_[path] = bytes;
	}
	void makeFolder(const std::string &path)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		for(size_t slash = path.find('/', 1);; slash = path.find('/', slash + 1))
		{
			folders_.insert(path.substr(0, slash));
			if(slash == std::string::npos)
				break;
		}
	}
	// A symbolic link to a folder.
	void putLink(const std::string &path, const std::string &target)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		links_[path] = target;
	}
	bool hasLink(const std::string &path) const
	{
		std::lock_guard<std::mutex> lock(mutex_);
		return links_.count(path) > 0;
	}
	// Something mounted on a folder: no removal takes it, no rename moves it.
	void mountOn(const std::string &path)
	{
		makeFolder(path);
		std::lock_guard<std::mutex> lock(mutex_);
		mounts_.insert(path);
	}
	bool hasFile(const std::string &path) const
	{
		std::lock_guard<std::mutex> lock(mutex_);
		return files_.count(path) > 0;
	}
	bool hasFolder(const std::string &path) const
	{
		std::lock_guard<std::mutex> lock(mutex_);
		return folders_.count(path) > 0;
	}
	std::string file(const std::string &path) const
	{
		std::lock_guard<std::mutex> lock(mutex_);
		const auto found = files_.find(path);
		return found == files_.end() ? std::string() : found->second;
	}
	// Every file and folder under `prefix` (itself excluded).
	std::vector<std::string> under(const std::string &prefix) const
	{
		std::lock_guard<std::mutex> lock(mutex_);
		std::vector<std::string> out;
		for(const auto &[path, bytes] : files_)
			if(path.rfind(prefix + "/", 0) == 0)
				out.push_back(path);
		for(const std::string &path : folders_)
			if(path.rfind(prefix + "/", 0) == 0)
				out.push_back(path + "/");
		return out;
	}
	// The command lines received that start with `verb` ("STOR", "APPE x").
	int count(const std::string &verb) const
	{
		std::lock_guard<std::mutex> lock(mutex_);
		return static_cast<int>(std::count_if(log_.begin(), log_.end(),
			[&verb](const std::string &line) { return line.rfind(verb, 0) == 0; }));
	}
	// Every command line received, in order; all the connections together.
	std::vector<std::string> log() const
	{
		std::lock_guard<std::mutex> lock(mutex_);
		return log_;
	}
	// The most files that were on their way at the same time, and the most connections that were let in.
	int mostFiles() const { return mostFiles_.load(); }
	int mostIn() const { return mostIn_.load(); }
	// The connections sent away (Faults::most), and those made in all.
	int sentAway() const { return sentAway_.load(); }
	int made() const { return made_.load(); }
	void forgetMost() { mostFiles_ = 0; }
	// Each DELE and RMD refused, with what was answered: "RMD /x: 550 ...".
	std::vector<std::string> refusals() const
	{
		std::lock_guard<std::mutex> lock(mutex_);
		return refusals_;
	}
	// What SITE CHMOD set, "" when nothing did.
	std::string mode(const std::string &path) const
	{
		std::lock_guard<std::mutex> lock(mutex_);
		const auto it = modes_.find(path);
		return it == modes_.end() ? std::string() : it->second;
	}
	// Bytes received by STOR and APPE, all files together.
	int64_t received() const { return received_.load(); }
	// Bytes RETR has handed to the network, whether they were read or not.
	int64_t sent() const { return sent_.load(); }

private:
	socket_t listenOn(uint16_t *port)
	{
		socket_t sock = socket(AF_INET, SOCK_STREAM, 0);
		if(sock == ORBISLINK_INVALID_SOCKET)
			return sock;
		struct sockaddr_in addr {};
		addr.sin_family = AF_INET;
		addr.sin_port = 0;
		inet_pton(AF_INET, address_, &addr.sin_addr);
		if(bind(sock, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0 || ::listen(sock, 32) != 0)
		{
			closeSocketHandle(sock);
			return ORBISLINK_INVALID_SOCKET;
		}
		socklen_t length = sizeof(addr);
		getsockname(sock, reinterpret_cast<struct sockaddr *>(&addr), &length);
		*port = ntohs(addr.sin_port);
		return sock;
	}

	void wake(uint16_t port)
	{
		socket_t waker = socket(AF_INET, SOCK_STREAM, 0);
		if(waker == ORBISLINK_INVALID_SOCKET)
			return;
		struct sockaddr_in addr {};
		addr.sin_family = AF_INET;
		addr.sin_port = htons(port);
		inet_pton(AF_INET, address_, &addr.sin_addr);
		connect(waker, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr));
		closeSocketHandle(waker);
	}

	static bool readable(socket_t sock, long ms)
	{
		fd_set set;
		FD_ZERO(&set);
		FD_SET(sock, &set);
		struct timeval wait { ms / 1000, ms % 1000 * 1000 };
		return select(selectFirstArgument(sock), &set, nullptr, nullptr, &wait) > 0;
	}

	// The data connection of a passive listener, waited for up to 5 s.
	static socket_t acceptData(socket_t listener)
	{
		return readable(listener, 5000) ? accept(listener, nullptr, nullptr) : ORBISLINK_INVALID_SOCKET;
	}

	static void reply(socket_t client, const std::string &line)
	{
		const std::string text = line + "\r\n";
		send(client, text.data(), static_cast<int>(text.size()), kFtpSendFlags);
	}

	static std::string normalize(const std::string &cwd, const std::string &argument)
	{
		const std::string joined = !argument.empty() && argument[0] == '/' ? argument : cwd + "/" + argument;
		std::vector<std::string> parts;
		size_t start = 0;
		while(start <= joined.size())
		{
			const size_t slash = std::min(joined.find('/', start), joined.size());
			const std::string part = joined.substr(start, slash - start);
			if(part == "..")
			{
				if(!parts.empty())
					parts.pop_back();
			}
			else if(!part.empty() && part != ".")
				parts.push_back(part);
			start = slash + 1;
		}
		std::string path;
		for(const std::string &part : parts)
			path += "/" + part;
		return path.empty() ? "/" : path;
	}

	// Where `path` is, through the links on the way to it.
	std::string throughLinks(std::string path) const
	{
		std::lock_guard<std::mutex> lock(mutex_);
		for(size_t slash = path.find('/', 1); slash != std::string::npos; slash = path.find('/', slash + 1))
		{
			const auto link = links_.find(path.substr(0, slash));
			if(link == links_.end())
				continue;
			path = link->second + path.substr(slash);
			slash = 0;
		}
		return path;
	}

	// The disk a path is on: its top folder, or the folder mounted there.
	std::string diskOf(const std::string &path) const
	{
		std::string disk = path.substr(0, path.find('/', 1));
		for(const std::string &mount : mounts_)
			if(path == mount || path.rfind(mount + "/", 0) == 0)
				disk = mount;
		return disk;
	}

	// Why the system refuses to delete what is there, "" when it does not:
	// remove() for DELE, which takes a file, a link or an empty folder, and
	// rmdir() for RMD, as ftpsrv has them; the words for a folder with
	// something in it are those of ftpsrv on a PS4.
	std::string deleted(const std::string &path, bool rmdir)
	{
		if(links_.count(path))
			return rmdir ? "Not a directory" : faults_.keepsLinks ? "Operation not permitted"
				: links_.erase(path) ? "" : "No such file or directory";
		if(files_.count(path))
			return rmdir ? "Not a directory" : files_.erase(path) ? "" : "No such file or directory";
		if(!folders_.count(path))
			return "No such file or directory";
		if(path == "/" || mounts_.count(path))
			return "Device busy";
		const auto inside = [&](const std::string &other) { return other.rfind(path + "/", 0) == 0; };
		if(std::any_of(files_.begin(), files_.end(), [&](const auto &entry) { return inside(entry.first); })
			|| std::any_of(links_.begin(), links_.end(), [&](const auto &entry) { return inside(entry.first); })
			|| std::any_of(folders_.begin(), folders_.end(), inside))
			return rmdir ? "Directory not empty" : "Operation not permitted";
		if(faults_.keepsFolders || (faults_.ps4 && !rmdir))
			return "Operation not permitted";
		folders_.erase(path);
		return "";
	}

	static std::string parentOf(const std::string &path)
	{
		const size_t slash = path.find_last_of('/');
		return slash == 0 ? "/" : path.substr(0, slash);
	}

	void acceptLoop()
	{
		while(running_.load())
		{
			socket_t client = accept(listen_, nullptr, nullptr);
			if(client == ORBISLINK_INVALID_SOCKET)
				break;
			if(!running_.load())
			{
				closeSocketHandle(client);
				break;
			}
			// Each answer goes at once: held for the one before, every listing took 40 ms.
			const int now = 1;
			setsockopt(client, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char *>(&now), sizeof(now));
			std::lock_guard<std::mutex> lock(mutex_);
			if(most > 0 && static_cast<int>(clients_.size()) >= most)
			{
				if(!tooMany.empty())
					reply(client, tooMany);
				::shutdown(client, 1);
				closeSocketHandle(client);
				continue;
			}
			clients_.insert(client);
			sessions_.emplace_back(&FakeFtpServer::session, this, client);
		}
	}

	// A file on its way, or a connection let in, counted while it lasts.
	struct Counted
	{
		std::atomic<int> &now;
		Counted(std::atomic<int> &count, std::atomic<int> &most) : now(count)
		{
			const int mine = ++now;
			for(int seen = most.load(); seen < mine && !most.compare_exchange_weak(seen, mine);)
				;
		}
		~Counted() { --now; }
	};

	void session(socket_t client)
	{
		++made_;
		int most = 0;
		std::string tooMany;
		const std::atomic<bool> *mute = nullptr;
		bool silent = false;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			mute = faults_.mute;
			most = faults_.most;
			tooMany = faults_.tooMany;
			silent = faults_.awayInSilence;
		}
		while(mute && *mute && running_ && !readable(client, 50)) // readable: whoever it is hung up
			;
		std::unique_ptr<Counted> in;
		{
			std::lock_guard<std::mutex> lock(mutex_); // two that come together do not both take the last place
			if(most <= 0 || in_.load() < most)
				in = std::make_unique<Counted>(in_, mostIn_);
		}
		const bool away = !in;
		if(away)
			++sentAway_;
		if(away && tooMany.rfind("530", 0) != 0)
		{
			while(silent && running_ && !readable(client, 50)) // readable: whoever it is hung up
				;
			if(!silent && !tooMany.empty())
				reply(client, tooMany);
			std::lock_guard<std::mutex> lock(mutex_);
			clients_.erase(client);
			closeSocketHandle(client);
			return;
		}
		std::string cwd = "/";
		std::string renameFrom;
		bool turned = false; // SELF, on this connection
		int64_t rest = 0;
		socket_t passive = ORBISLINK_INVALID_SOCKET;
		std::string pending;
		reply(client, "220 fake console");
		char buffer[4096];
		for(bool open = true; open;)
		{
			const size_t end = pending.find("\r\n");
			if(end == std::string::npos)
			{
				// Windows' shutdown() does not wake a recv() blocked in another
				// thread, so stop() is seen here while a client keeps its connection.
				if(!readable(client, 50))
				{
					if(!running_.load())
						break;
					continue;
				}
				const int got = static_cast<int>(recv(client, buffer, sizeof(buffer), 0));
				if(got <= 0)
					break;
				pending.append(buffer, static_cast<size_t>(got));
				continue;
			}
			const std::string line = pending.substr(0, end);
			pending.erase(0, end + 2);
			const size_t space = line.find(' ');
			std::string verb = line.substr(0, space);
			std::transform(verb.begin(), verb.end(), verb.begin(), [](unsigned char c) { return std::toupper(c); });
			const std::string argument = space == std::string::npos ? std::string() : line.substr(space + 1);
			std::string path = throughLinks(normalize(cwd, argument));
			// Only these take a link itself, the others what it leads to.
			if(path != "/" && verb != "DELE" && verb != "RMD" && verb != "RNFR" && verb != "RNTO")
			{
				path = throughLinks(path + "/");
				path.pop_back();
			}
			Faults faults;
			{
				std::lock_guard<std::mutex> lock(mutex_);
				log_.push_back(verb + (argument.empty() ? "" : " " + argument));
				faults = faults_;
			}
			const auto asSent = [&](const std::string &bytes) {
				const bool on = faults.decrypts == Faults::Stuck || (faults.decrypts == Faults::On && !turned)
					|| (faults.decrypts == Faults::Off && turned) || (faults.decrypts == Faults::Whole && wholeDecrypts_);
				return on ? decrypted(bytes) : bytes;
			};
			const auto exists = [this](const std::string &where, bool folder) {
				std::lock_guard<std::mutex> lock(mutex_);
				return folder ? folders_.count(where) > 0 : files_.count(where) > 0;
			};
			if(faults.commandDelayMs > 0)
				std::this_thread::sleep_for(std::chrono::milliseconds(faults.commandDelayMs));
			const std::string instead = faults.instead ? faults.instead(line) : std::string();
			if(!instead.empty())
			{
				open = instead != "close";
				if(open)
					reply(client, instead);
				if(verb == "SIZE") // asked between opening the data connection and using it
					continue;
				closeSocketHandle(passive);
				passive = ORBISLINK_INVALID_SOCKET;
			}
			else if(verb == "USER")
				reply(client, "331 any password");
			else if(verb == "PASS")
			{
				reply(client, away ? tooMany : "230 in");
				open = !away;
			}
			else if(verb == "SYST")
				reply(client, "215 UNIX Type: L8");
			else if(verb == "PWD")
				reply(client, "257 \"" + cwd + "\"");
			else if(verb == "CWD")
			{
				if(exists(path, true))
				{
					cwd = path;
					reply(client, "250 ok");
				}
				else
					reply(client, "550 no such folder");
			}
			else if(verb == "CDUP")
			{
				cwd = parentOf(cwd);
				reply(client, "250 ok");
			}
			else if(verb == "TYPE" || verb == "MODE" || verb == "STRU" || verb == "OPTS" || verb == "NOOP")
				reply(client, "200 ok");
			else if(verb == "SELF" && faults.decrypts != Faults::No)
			{
				turned = !turned;
				wholeDecrypts_ = argument == "ON" || (argument != "OFF" && !wholeDecrypts_);
				reply(client, std::string("200 SELF transfer mode ") + (asSent("\x4F\x15\x3D\x1D....")[0] == '\x7f' ? "enabled" : "disabled"));
			}
			else if(verb == "FEAT")
				reply(client, std::string("211-Features:\r\n SIZE\r\n REST STREAM\r\n")
					+ (faults.machine ? " MLSD\r\n" : "") + "211 End");
			else if(verb == "EPSV" || verb == "PASV")
			{
				closeSocketHandle(passive);
				uint16_t dataPort = 0;
				passive = listenOn(&dataPort);
				if(verb == "EPSV")
					reply(client, "229 Entering Extended Passive Mode (|||" + std::to_string(dataPort) + "|)");
				else
					reply(client, "227 Entering Passive Mode (127,0,0,1," + std::to_string(dataPort / 256) + ","
						+ std::to_string(dataPort % 256) + ")");
			}
			else if(verb == "SIZE")
			{
				std::lock_guard<std::mutex> lock(mutex_);
				const auto found = files_.find(path);
				if(sizeBusy_)
				{
					sizeBusy_ = false;
					reply(client, "421 too many connections");
					open = false;
				}
				else if(faults.noSize)
					reply(client, "502 not implemented");
				else if(found == files_.end())
					reply(client, "550 no such file");
				else
					reply(client, "213 " + std::to_string(asSent(found->second).size()));
			}
			else if(verb == "MDTM")
				reply(client, "550 not here");
			else if(verb == "REST")
			{
				rest = std::stoll(argument.empty() ? "0" : argument);
				reply(client, "350 restarting");
			}
			else if(verb == "STOR" || verb == "APPE")
			{
				const std::string name = path.substr(path.find_last_of('/') + 1);
				if(!exists(parentOf(path), true) || name == faults.refusedName)
				{
					reply(client, "550 cannot write there");
					closeSocketHandle(passive);
					passive = ORBISLINK_INVALID_SOCKET;
					continue;
				}
				const Counted file(filesNow_, mostFiles_);
				reply(client, "150 send it");
				socket_t data = acceptData(passive);
				closeSocketHandle(passive);
				passive = ORBISLINK_INVALID_SOCKET;
				{
					std::lock_guard<std::mutex> lock(mutex_);
					std::string &bytes = files_[path];
					if(verb == "STOR")
						bytes.resize(static_cast<size_t>(std::min<int64_t>(rest, static_cast<int64_t>(bytes.size()))));
				}
				rest = 0;
				bool full = false;
				bool cut = false;
				int64_t thisTime = 0;
				for(;;)
				{
					const int got = static_cast<int>(recv(data, buffer, sizeof(buffer), 0));
					if(got <= 0 || !running_)
						break;
					std::lock_guard<std::mutex> lock(mutex_);
					// Deleted while being written (a cancel): gone, as an unlinked file is.
					if(!files_.count(path))
						break;
					int64_t take = got;
					if(faults_.fullAfter >= 0)
						take = std::max<int64_t>(0, std::min<int64_t>(take, faults_.fullAfter - taken_));
					const bool fullNow = take < got;
					if(faults_.dropEvery >= 0)
						take = std::min<int64_t>(take, faults_.dropEvery - thisTime);
					files_[path].append(buffer, static_cast<size_t>(take));
					taken_ += take;
					received_ += take;
					thisTime += take;
					if(fullNow)
					{
						full = true;
						if(!faults_.takesTheRest)
							break;
					}
					if(faults_.dropEvery >= 0 && thisTime >= faults_.dropEvery)
					{
						cut = true;
						sizeBusy_ = faults_.busyAfterDrop;
						break;
					}
					if(faults_.blockDelayMs > 0)
					{
						mutex_.unlock();
						std::this_thread::sleep_for(std::chrono::milliseconds(faults_.blockDelayMs));
						mutex_.lock();
					}
				}
				closeSocketHandle(data);
				reply(client, full && !faults.saysDone ? "552 disk full" : cut ? "426 connection cut" : "226 done");
			}
			else if(verb == "RETR")
			{
				std::string bytes;
				bool found = false;
				const bool stops = faults.readStopsAt > rest;
				{
					std::lock_guard<std::mutex> lock(mutex_);
					const auto file = files_.find(path);
					found = file != files_.end();
					if(found)
						bytes = asSent(file->second);
					bytes = bytes.substr(static_cast<size_t>(std::min<int64_t>(rest, static_cast<int64_t>(bytes.size()))),
						stops ? static_cast<size_t>(faults.readStopsAt - rest) : std::string::npos);
				}
				rest = 0;
				if(!found || faults.brokenRead)
				{
					reply(client, found ? faults.readRefusal : "550 no such file");
					closeSocketHandle(passive);
					passive = ORBISLINK_INVALID_SOCKET;
					continue;
				}
				const Counted file(filesNow_, mostFiles_);
				reply(client, "150 here it comes");
				socket_t data = acceptData(passive);
				closeSocketHandle(passive);
				passive = ORBISLINK_INVALID_SOCKET;
				if(faults.emptyReads.empty() || path.substr(path.find_last_of('/') + 1) != faults.emptyReads)
					for(size_t at = 0; at < bytes.size();)
					{
						if(faults.readDelayMs > 0)
							std::this_thread::sleep_for(std::chrono::milliseconds(faults.readDelayMs));
						const int sent = static_cast<int>(send(data, bytes.data() + at,
							static_cast<int>(std::min<size_t>(bytes.size() - at, 64 * 1024)), kFtpSendFlags));
						if(sent <= 0)
							break;
						at += static_cast<size_t>(sent);
						sent_ += sent;
					}
				for(int left = stops ? faults.readStallMs : 0; left > 0 && running_.load() && !readable(data, 50); left -= 50)
					;
				closeSocketHandle(data);
				for(int left = faults.lastWordMs; left > 0 && running_.load() && !readable(client, 50); left -= 50)
					;
				reply(client, stops ? "426 broken off" : faults.cutRead ? "451 read error" : "226 done");
			}
			else if(verb == "LIST" || verb == "NLST" || (verb == "MLSD" && faults.machine))
			{
				const std::string folder = argument.empty() || argument[0] == '-' ? cwd : path;
				if(!faults.brokenList.empty() && folder == faults.brokenList)
				{
					reply(client, "451 read error");
					closeSocketHandle(passive);
					passive = ORBISLINK_INVALID_SOCKET;
					continue;
				}
				reply(client, "150 here it comes");
				socket_t data = acceptData(passive);
				closeSocketHandle(passive);
				passive = ORBISLINK_INVALID_SOCKET;
				std::string listing;
				{
					std::lock_guard<std::mutex> lock(mutex_);
					const std::string prefix = folder == "/" ? "/" : folder + "/";
					const auto add = [&](const std::string &other, char type, size_t size, const std::string &to) {
						if(other.size() <= prefix.size() || other.rfind(prefix, 0) != 0
							|| other.find('/', prefix.size()) != std::string::npos)
							return;
						std::string name = other.substr(prefix.size());
						if(const auto as = faults.listedAs.find(name); as != faults.listedAs.end())
							name = as->second;
						if(!faults.hidden.empty() && name == faults.hidden)
							return;
						if(verb == "MLSD")
							listing += std::string("type=") + (type == 'd' ? "dir" : type == 'l' ? "OS.unix=slink" : "file")
								+ ";size=" + std::to_string(size) + ";modify=20260101000000;UNIX.mode=0755; " + name;
						else if(verb == "LIST")
							listing += type + std::string("rwxr-xr-x 1 owner group ") + std::to_string(size)
								+ " Jan 01 00:00 " + name + (type == 'l' ? " -> " + to : "");
						else
							listing += name;
						listing += "\r\n";
					};
					if(verb == "MLSD") // as ftpsrv: always these two
						listing += faults.strangeMachine ? "nothing here\r\n" : "type=cdir;UNIX.mode=0755; .\r\ntype=pdir;UNIX.mode=0755; ..\r\n";
					for(const std::string &other : folders_)
						add(other, 'd', 0, "");
					for(const auto &[other, to] : links_)
						if(faults.marksLinks || folders_.count(to)) // stat() of one that leads nowhere fails
							add(other, faults.marksLinks ? 'l' : 'd', 0, to);
					for(const auto &[other, bytes] : files_)
						add(other, '-', asSent(bytes).size(), "");
				}
				send(data, listing.data(), static_cast<int>(listing.size()), kFtpSendFlags);
				closeSocketHandle(data);
				reply(client, "226 done");
			}
			else if(verb == "MKD")
			{
				std::lock_guard<std::mutex> lock(mutex_);
				if(folders_.count(path) || files_.count(path) || !folders_.count(parentOf(path)))
					reply(client, "550 cannot make it");
				else
				{
					folders_.insert(path);
					reply(client, "257 \"" + path + "\" made");
				}
			}
			else if(verb == "RNFR")
			{
				renameFrom = exists(path, false) || exists(path, true) || hasLink(path) ? path : std::string();
				reply(client, renameFrom.empty() ? "550 no such file" : "350 ready");
			}
			else if(verb == "RNTO")
			{
				std::lock_guard<std::mutex> lock(mutex_);
				if(renameFrom.empty() || folders_.count(path) || !folders_.count(parentOf(path))
					|| (faults.noRenameOver && files_.count(path))
					|| (faults.disks && diskOf(renameFrom) != diskOf(path)))
					reply(client, "550 cannot rename");
				else
				{
					// Files and folders under it move with it.
					std::map<std::string, std::string> files;
					for(auto it = files_.begin(); it != files_.end();)
						if(it->first == renameFrom || it->first.rfind(renameFrom + "/", 0) == 0)
						{
							files[path + it->first.substr(renameFrom.size())] = it->second;
							it = files_.erase(it);
						}
						else
							++it;
					std::set<std::string> folders;
					for(auto it = folders_.begin(); it != folders_.end();)
						if(*it == renameFrom || it->rfind(renameFrom + "/", 0) == 0)
						{
							folders.insert(path + it->substr(renameFrom.size()));
							it = folders_.erase(it);
						}
						else
							++it;
					for(auto &[where, bytes] : files)
						files_[where] = bytes;
					folders_.insert(folders.begin(), folders.end());
					open = !faults.unanswered || !faults.unanswered(line);
					if(open)
						reply(client, "250 renamed");
				}
				renameFrom.clear();
			}
			else if(verb == "DELE" || verb == "RMD")
			{
				if(faults.entersLinks)
				{
					path = throughLinks(path + "/");
					path.pop_back();
				}
				std::lock_guard<std::mutex> lock(mutex_);
				std::string why = deleted(path, verb == "RMD");
				const bool refused = !why.empty();
				if(faults.ps4 && !why.empty())
					why = verb == "DELE" ? "Could not delete the file." : why == "Directory not empty"
						? "Directory is not empty." : "Could not delete the directory.";
				why = faults.ownWords ? "no" : faults.bothWords ? "Not a directory, or not empty" : why;
				std::string answer = "250 deleted";
				if(refused)
				{
					answer = std::string(faults.later ? "450" : "550") + (faults.refusal[0] == '-' ? "" : " ") + faults.refusal;
					for(const auto &[what, with] : { std::pair("%w", why), std::pair("%a", argument), std::pair("%r", path) })
						for(size_t at = 0; (at = answer.find(what, at)) != std::string::npos; at += with.size())
							answer.replace(at, 2, with);
				}
				if(refused)
					refusals_.push_back(verb + " " + path + ": " + answer);
				reply(client, answer);
			}
			else if(verb == "SITE" && argument.rfind("CHMOD ", 0) == 0)
			{
				const size_t space = argument.find(' ', 6);
				std::string on = throughLinks(argument.substr(space + 1) + "/");
				on.pop_back();
				std::lock_guard<std::mutex> lock(mutex_);
				modes_[on] = argument.substr(6, space - 6);
				reply(client, "200 mode changed");
			}
			else if(verb == "QUIT")
			{
				reply(client, "221 bye");
				open = false;
			}
			else
				reply(client, "502 not implemented");
		}
		closeSocketHandle(passive);
		std::lock_guard<std::mutex> lock(mutex_);
		clients_.erase(client);
		closeSocketHandle(client);
	}

	socket_t listen_ = ORBISLINK_INVALID_SOCKET;
	const char *address_ = "127.0.0.1";
	uint16_t port_ = 0;
	std::atomic<bool> running_ { false };
	std::atomic<int64_t> received_ { 0 };
	std::atomic<int64_t> sent_ { 0 };
	std::atomic<int> filesNow_ { 0 }, mostFiles_ { 0 }, in_ { 0 }, mostIn_ { 0 }, sentAway_ { 0 }, made_ { 0 };
	std::thread thread_;
	mutable std::mutex mutex_;
	std::vector<std::thread> sessions_;
	std::set<socket_t> clients_;
	Faults faults_;
	std::atomic<bool> wholeDecrypts_ { true };
	int64_t taken_ = 0;
	bool sizeBusy_ = false;
	std::map<std::string, std::string> files_;
	std::set<std::string> folders_;
	std::map<std::string, std::string> links_; // to the folder each leads to
	std::set<std::string> mounts_;             // of folders_, those something is mounted on
	std::map<std::string, std::string> modes_; // what SITE CHMOD set, of what a link leads to
	std::vector<std::string> log_;
	std::vector<std::string> refusals_;
};

} // namespace orbislink::test
