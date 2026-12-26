// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/saves/garlic_helper.h"

#include "orbislink/common/log.h"
#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"
#include "orbislink/net/http_client.h"
#include "orbislink/net/payload_sender.h"
#include "orbislink/net/socket_compat.h"
#include "orbislink/saves/save_platform.h"
#include "orbislink/saves/save_sealed_key.h"
#include "orbislink/update/sha256.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <thread>
#include <atomic>

namespace fs = std::filesystem;

namespace orbislink {
namespace garlic {

namespace {

bool fail(std::string *error, const std::string &why)
{
	if(error)
		*error = why;
	return false;
}

// One connection to the helper: whole messages and whole runs of bytes,
// each wait cut into short slices so a cancel is seen at once and a console
// that stops answering is given up on.
class Connection
{
public:
	explicit Connection(const ClientOptions &options) : options_(options) {}
	~Connection() { closeSocketHandle(sock_); }

	bool open(const std::string &host, uint16_t port, std::string *error)
	{
		initSocketsOnce();
		sock_ = connectTcp(host, port, options_.connectTimeoutMs);
		if(sock_ == ORBISLINK_INVALID_SOCKET)
			return fail(error, QT_TRANSLATE_NOOP("Messages", "The PS5's save helper did not answer."));
		return true;
	}

	bool cancelled() const { return options_.cancel && options_.cancel(); }

	// Waits until the socket can be read (or written), the timeout passes
	// or the job is cancelled.
	bool wait(bool forWriting, std::string *error)
	{
		using Clock = std::chrono::steady_clock;
		const auto deadline = Clock::now() + std::chrono::milliseconds(options_.ioTimeoutMs);
		while(true)
		{
			if(cancelled())
				return fail(error, QT_TRANSLATE_NOOP("Messages", "Cancelled."));
			if(Clock::now() >= deadline)
				return fail(error, QT_TRANSLATE_NOOP("Messages", "The PS5's save helper stopped answering."));
			fd_set set;
			FD_ZERO(&set);
			FD_SET(sock_, &set);
			struct timeval tv {};
			tv.tv_usec = 200 * 1000;
			const int ready = select(selectFirstArgument(sock_), forWriting ? nullptr : &set,
				forWriting ? &set : nullptr, nullptr, &tv);
			if(ready < 0)
				return fail(error, QT_TRANSLATE_NOOP("Messages", "The connection to the PS5's save helper failed."));
			if(ready > 0)
				return true;
		}
	}

	bool readExact(uint8_t *out, size_t size, std::string *error)
	{
		size_t got = 0;
		while(got < size)
		{
			if(!wait(false, error))
				return false;
			const size_t want = std::min<size_t>(size - got, 1 << 20);
			const auto n = ::recv(sock_, reinterpret_cast<char *>(out + got), static_cast<int>(want), 0);
			if(n <= 0)
			{
				closed_ = true;
				return fail(error, QT_TRANSLATE_NOOP("Messages",
					"The PS5's save helper closed the connection before the job ended."));
			}
			got += static_cast<size_t>(n);
		}
		return true;
	}

	bool sendAll(const uint8_t *data, size_t size, std::string *error)
	{
		size_t sent = 0;
		while(sent < size)
		{
			if(!wait(true, error))
				return false;
			const size_t chunk = std::min<size_t>(size - sent, 65536);
#ifdef MSG_NOSIGNAL
			// A console that drops the connection must not take the app with it.
			const int flags = MSG_NOSIGNAL;
#else
			const int flags = 0;
#endif
			const auto n = ::send(sock_, reinterpret_cast<const char *>(data + sent), static_cast<int>(chunk), flags);
			if(n <= 0)
				return fail(error, QT_TRANSLATE_NOOP("Messages",
					"The PS5's save helper closed the connection before the job ended."));
			sent += static_cast<size_t>(n);
		}
		return true;
	}

	// A message: its length (4 bytes, big-endian) and that much JSON.
	bool sendMessage(const Json &message, std::string *error)
	{
		const std::string text = message.dump();
		std::vector<uint8_t> frame(4 + text.size());
		const uint32_t size = static_cast<uint32_t>(text.size());
		frame[0] = static_cast<uint8_t>(size >> 24);
		frame[1] = static_cast<uint8_t>(size >> 16);
		frame[2] = static_cast<uint8_t>(size >> 8);
		frame[3] = static_cast<uint8_t>(size);
		std::copy(text.begin(), text.end(), frame.begin() + 4);
		return sendAll(frame.data(), frame.size(), error);
	}

	bool readMessage(Json *message, std::string *error)
	{
		uint8_t head[4];
		if(!readExact(head, sizeof(head), error))
			return false;
		const uint32_t size = (static_cast<uint32_t>(head[0]) << 24) | (static_cast<uint32_t>(head[1]) << 16)
			| (static_cast<uint32_t>(head[2]) << 8) | static_cast<uint32_t>(head[3]);
		if(size == 0 || size > options_.maxMessageBytes)
			return fail(error, QT_TRANSLATE_NOOP("Messages", "The PS5's save helper sent a message of an impossible size."));
		std::string text(size, '\0');
		if(!readExact(reinterpret_cast<uint8_t *>(&text[0]), size, error))
			return false;
		std::string parseError;
		*message = Json::parse(text, &parseError);
		if(!message->isObject())
			return fail(error, QT_TRANSLATE_NOOP("Messages", "The PS5's save helper sent a message that is not JSON."));
		return true;
	}

	bool closed() const { return closed_; }

private:
	const ClientOptions &options_;
	socket_t sock_ = ORBISLINK_INVALID_SOCKET;
	bool closed_ = false;
};

bool checkHello(const Json &hello, Hello *out, std::string *error)
{
	if(hello["type"].toString() != "hello")
		return fail(error, QT_TRANSLATE_NOOP("Messages", "What answers on that port is not GarlicTransfer's save helper."));
	const std::string protocol = hello["protocol"].toString();
	if(protocol != kProtocol)
		return fail(error, std::string(QT_TRANSLATE_NOOP("Messages",
			"The save helper on the PS5 speaks another protocol than this app knows")) + " (" + protocol + ").");
	if(out)
	{
		out->protocol = protocol;
		out->platform = hello["platform"].toString();
		out->instanceId = hello["instance_id"].toString();
		out->capabilities.clear();
		for(const Json &item : hello["capabilities"].items())
			out->capabilities.push_back(item.toString());
	}
	return true;
}

} // namespace

bool helperBytesValid(const std::vector<uint8_t> &bytes)
{
	if(static_cast<int64_t>(bytes.size()) != kHelperSize)
		return false;
	Sha256 hash;
	hash.update(bytes.data(), bytes.size());
	return hash.hex() == kHelperSha256;
}

bool readHelperBytes(const std::string &path, std::vector<uint8_t> *bytes)
{
	bytes->clear();
	// Never more than the helper's size plus one byte is read: a bigger file
	// is not the helper, whatever its start.
	if(fileSize(path) != kHelperSize)
		return false;
	std::ifstream in(fs::u8path(path), std::ios::binary);
	if(!in)
		return false;
	std::vector<uint8_t> data(static_cast<size_t>(kHelperSize) + 1);
	in.read(reinterpret_cast<char *>(data.data()), static_cast<std::streamsize>(data.size()));
	data.resize(static_cast<size_t>(in.gcount()));
	if(!helperBytesValid(data))
		return false;
	*bytes = std::move(data);
	return true;
}

bool helperFileValid(const std::string &path)
{
	std::vector<uint8_t> bytes;
	return readHelperBytes(path, &bytes);
}

bool downloadHelper(const std::string &destination, const std::function<bool()> &cancel, std::string *error)
{
	const std::string part = destination + ".part";
	std::error_code ignored;
	fs::create_directories(fs::u8path(destination).parent_path(), ignored);
	fs::remove(fs::u8path(part), ignored);
	HttpClient http(120000);
	bool tooBig = false;
	const HttpClient::DownloadResult got = http.download(kHelperUrl, part, [&cancel, &tooBig](int64_t done, int64_t total) {
		// Bigger than the file: not the file. The server says the size
		// beforehand (Content-Length) or not at all, so the bytes that have
		// already arrived are checked too: a server that keeps sending is
		// stopped as soon as it has sent more than the helper's size.
		if(total > kHelperSize || done > kHelperSize)
		{
			tooBig = true;
			return false;
		}
		return !(cancel && cancel());
	});
	if(!got.ok || tooBig)
	{
		fs::remove(fs::u8path(part), ignored);
		if(cancel && cancel())
			return fail(error, QT_TRANSLATE_NOOP("Messages", "Cancelled."));
		if(tooBig)
			return fail(error, QT_TRANSLATE_NOOP("Messages",
				"The downloaded save helper is not the expected file (its size or checksum differs); it was not used."));
		return fail(error, std::string(QT_TRANSLATE_NOOP("Messages", "The save helper could not be downloaded"))
			+ (got.error.empty() ? std::string(".") : ": " + got.error));
	}
	if(!helperFileValid(part))
	{
		logWarning("Saves: the downloaded " + std::string(kHelperName) + " is not the expected file ("
			+ std::to_string(fileSize(part)) + " bytes, SHA-256 " + sha256File(part) + "); not used.");
		fs::remove(fs::u8path(part), ignored);
		return fail(error, QT_TRANSLATE_NOOP("Messages",
			"The downloaded save helper is not the expected file (its size or checksum differs); it was not used."));
	}
	std::error_code moved;
	fs::rename(fs::u8path(part), fs::u8path(destination), moved);
	if(moved)
	{
		fs::remove(fs::u8path(part), ignored);
		return fail(error, "Could not keep the save helper: " + moved.message());
	}
	logInfo("Saves: downloaded and checked " + std::string(kHelperName) + " (SHA-256 " + kHelperSha256 + ").");
	return true;
}

bool validAccountHex(const std::string &hex)
{
	return hex.size() == 16 && std::all_of(hex.begin(), hex.end(), [](char c) {
		return std::isxdigit(static_cast<unsigned char>(c)) != 0;
	}) && hex != std::string(16, '0');
}

std::string newJobId()
{
	std::string hex = randomToken(16);
	// Version 4 (random), variant 10xx.
	hex[12] = '4';
	static const char *variant = "89ab";
	hex[16] = variant[std::stoi(hex.substr(16, 1), nullptr, 16) & 3];
	return hex.substr(0, 8) + "-" + hex.substr(8, 4) + "-" + hex.substr(12, 4) + "-" + hex.substr(16, 4) + "-"
		+ hex.substr(20, 12);
}

bool probeHelper(const std::string &host, uint16_t port, int timeoutMs, Hello *hello, std::string *error,
	const std::function<bool()> &cancel)
{
	ClientOptions options;
	options.connectTimeoutMs = timeoutMs;
	options.ioTimeoutMs = timeoutMs;
	// The wait for the greeting looks at this between its short slices.
	options.cancel = cancel;
	Connection connection(options);
	if(!connection.open(host, port, error))
		return false;
	Json greeting;
	if(!connection.readMessage(&greeting, error))
		return false;
	return checkHello(greeting, hello, error);
}

bool startHelper(const std::string &host, const std::string &elfPath, int waitMs,
	const std::function<bool(std::string *why)> &mayChange, const std::function<bool()> &cancel,
	const std::function<void(const std::string &line)> &onLine, bool *started, std::string *error)
{
	if(started)
		*started = false;
	// Something listens there already: the helper (perhaps busy with
	// another job, so its greeting may take a moment), or something else.
	// Either way a second copy would not help.
	std::string probeError;
	const socket_t listening = connectTcp(host, kHelperPort, 3000);
	if(listening != ORBISLINK_INVALID_SOCKET)
	{
		closeSocketHandle(listening);
		if(probeHelper(host, kHelperPort, 15000, nullptr, &probeError, cancel))
			return true;
		return fail(error, probeError);
	}
	// Read once into memory, and the bytes that are checked are the bytes
	// that are sent: the file could change between a check and a second read.
	std::vector<uint8_t> bytes;
	if(!readHelperBytes(elfPath, &bytes))
		return fail(error, QT_TRANSLATE_NOOP("Messages",
			"The save helper kept on this PC is not the expected file; download it again."));

	if(cancel && cancel())
		return fail(error, QT_TRANSLATE_NOOP("Messages", "Cancelled."));
	std::atomic<bool> stop { false };
	PayloadSender::Options send;
	// Long enough for the loader to say what went wrong; it goes on running
	// the payload after the connection closes.
	send.listenMs = 3000;
	send.mayChange = mayChange;
	send.cancel = &stop;
	// Cancelling is seen while the loader is quiet too, not only when it
	// prints a line.
	send.cancelled = cancel;
	send.onLine = [&](const std::string &line) {
		if(cancel && cancel())
			stop = true;
		if(onLine && !line.empty())
			onLine(line);
		return true;
	};
	const PayloadSender::Result sent = PayloadSender::send(host, kLoaderPort, bytes, send);
	if(!sent.sent)
		return fail(error, std::string(QT_TRANSLATE_NOOP("Messages",
			"The PS5's ELF loader (port 9021) did not take the save helper")) + ": " + sent.error);
	logInfo("Saves: sent " + std::string(kHelperName) + " to " + host + ":" + std::to_string(kLoaderPort) + ".");
	if(started)
		*started = true;

	// Its greeting, once it has started.
	using Clock = std::chrono::steady_clock;
	const auto deadline = Clock::now() + std::chrono::milliseconds(waitMs);
	while(Clock::now() < deadline)
	{
		if(cancel && cancel())
			return fail(error, QT_TRANSLATE_NOOP("Messages", "Cancelled."));
		if(probeHelper(host, kHelperPort, 1500, nullptr, &probeError, cancel))
			return true;
		// A refused connection returns at once: not a busy loop.
		for(int i = 0; i < 10 && !(cancel && cancel()); ++i)
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
	}
	return fail(error, QT_TRANSLATE_NOOP("Messages",
		"The save helper was sent to the PS5 but does not answer on port 9023."));
}

bool runJob(const std::string &host, uint16_t port, const ClientOptions &options, const std::string &operation,
	const Json &params, const std::vector<ZipInput> &inputs, const std::string &resultZip, std::string *error)
{
	// The archive is measured before anything goes out: a file that cannot
	// be read stops here, not halfway through a job.
	StoredZipPlan plan;
	if(!planStoredZip(inputs, &plan, error))
		return false;

	Connection connection(options);
	if(!connection.open(host, port, error))
		return false;
	Json greeting;
	if(!connection.readMessage(&greeting, error) || !checkHello(greeting, nullptr, error))
		return false;

	const std::string id = newJobId();
	Json job = Json::makeObject();
	job.set("type", Json::fromString("job"));
	job.set("id", Json::fromString(id));
	job.set("operation", Json::fromString(operation));
	job.set("params", params);
	if(!connection.sendMessage(job, error))
		return false;
	logInfo("Saves: helper job " + id + " (" + operation + ") started on " + host + ".");

	std::error_code ignored;
	const fs::path resultPath = fs::u8path(resultZip);
	const fs::path resultPart = fs::u8path(resultZip + ".part");
	auto dropResult = [&]() {
		fs::remove(resultPart, ignored);
		fs::remove(resultPath, ignored);
	};
	dropResult();
	bool sentFiles = false;
	bool gotResult = false;
	while(true)
	{
		Json message;
		if(!connection.readMessage(&message, error))
		{
			dropResult();
			return false;
		}
		const std::string type = message["type"].toString();
		if(message["job_id"].toString() != id)
		{
			dropResult();
			return fail(error, QT_TRANSLATE_NOOP("Messages", "The PS5's save helper answered for another job."));
		}
		if(type == "log")
		{
			const std::string text = message["msg"].toString();
			const std::string level = message["level"].toString("INFO");
			logInfo("Saves: helper [" + level + "] " + text);
			if(options.onLog)
				options.onLog(level, text);
		}
		else if(type == "status")
		{
			const std::string status = message["status"].toString();
			if(status == "failed")
			{
				dropResult();
				const std::string why = message["error"].toString();
				return fail(error, std::string(QT_TRANSLATE_NOOP("Messages", "The PS5's save helper could not do it"))
					+ (why.empty() ? std::string(".") : ": " + why));
			}
			if(status == "done")
			{
				if(!gotResult)
					return fail(error, QT_TRANSLATE_NOOP("Messages", "The PS5's save helper finished without a result."));
				logInfo("Saves: helper job " + id + " done.");
				return true;
			}
			// "running", or another step: nothing to do.
		}
		else if(type == "file_request")
		{
			if(sentFiles)
			{
				dropResult();
				return fail(error, QT_TRANSLATE_NOOP("Messages", "The PS5's save helper asked for the files twice."));
			}
			sentFiles = true;
			Json head = Json::makeObject();
			head.set("type", Json::fromString("file_data"));
			head.set("job_id", Json::fromString(id));
			head.set("size", Json::fromInt(static_cast<int64_t>(plan.totalSize)));
			if(!connection.sendMessage(head, error))
				return false;
			std::string socketError;
			const bool written = writeStoredZip(plan, [&](const uint8_t *data, size_t size) {
				return connection.sendAll(data, size, &socketError);
			}, error, [&](uint64_t done) {
				if(options.onTransfer)
					options.onTransfer(true, done, plan.totalSize);
			});
			if(!written)
			{
				if(!socketError.empty() && error)
					*error = socketError;
				return false;
			}
		}
		else if(type == "result_start")
		{
			const int64_t size = message["size"].toInt(-1);
			if(!sentFiles || gotResult)
			{
				dropResult();
				return fail(error, QT_TRANSLATE_NOOP("Messages", "The PS5's save helper sent a result out of turn."));
			}
			if(size <= 0 || static_cast<uint64_t>(size) > options.maxResultBytes
				|| static_cast<uint64_t>(size) > kStoredZipMax)
				return fail(error, QT_TRANSLATE_NOOP("Messages", "The PS5's save helper announced a result of an impossible size."));
			std::ofstream out(resultPart, std::ios::binary | std::ios::trunc);
			if(!out)
				return fail(error, "Could not write " + resultZip + ".");
			std::vector<uint8_t> buffer(64 * 1024);
			uint64_t left = static_cast<uint64_t>(size);
			while(left > 0)
			{
				const size_t want = static_cast<size_t>(std::min<uint64_t>(left, buffer.size()));
				if(!connection.readExact(buffer.data(), want, error))
				{
					out.close();
					dropResult();
					return false;
				}
				out.write(reinterpret_cast<const char *>(buffer.data()), static_cast<std::streamsize>(want));
				left -= want;
				if(options.onTransfer)
					options.onTransfer(false, static_cast<uint64_t>(size) - left, static_cast<uint64_t>(size));
			}
			out.close();
			if(!out)
			{
				dropResult();
				return fail(error, "Could not write " + resultZip + ".");
			}
			std::error_code moved;
			fs::rename(resultPart, resultPath, moved);
			if(moved)
			{
				dropResult();
				return fail(error, "Could not write " + resultZip + ": " + moved.message());
			}
			gotResult = true;
			Json ok = Json::makeObject();
			ok.set("type", Json::fromString("result_ok"));
			ok.set("job_id", Json::fromString(id));
			if(!connection.sendMessage(ok, error))
			{
				dropResult();
				return false;
			}
		}
		else
		{
			// A message this app does not know: noted, not acted on.
			logInfo("Saves: helper message of type \"" + type + "\" ignored.");
		}
	}
}

bool resignPs4Save(const std::string &host, uint16_t port, const ClientOptions &options,
	const std::string &accountHex, const std::string &dir, const std::string &image, const std::string &key,
	const std::string &workDir, const std::string &outImage, const std::string &outKey, std::string *error)
{
	if(!validAccountHex(accountHex))
		return fail(error, QT_TRANSLATE_NOOP("Messages", "Not an Account ID: 16 hexadecimal digits are needed."));
	// The helper takes a ".bin" beside a file of the same name as its key;
	// a save named so would read as a key.
	if(dir.empty() || !safeZipName(dir) || dir.find('/') != std::string::npos || endsWith(toLower(dir), ".bin"))
		return fail(error, "Not a save name the helper can take: " + dir);
	std::error_code ignored;
	fs::create_directories(fs::u8path(workDir), ignored);
	const std::string resultZip = joinPath(workDir, "result.zip");

	Json params = Json::makeObject();
	params.set("account_id", Json::fromString(toLower(accountHex)));
	if(!runJob(host, port, options, "resign", params, { { dir, image }, { dir + ".bin", key } }, resultZip, error))
		return false;

	// What came back: the image and its key under the names sent, nothing else.
	StoredZipReader reader;
	bool ok = reader.open(resultZip, error);
	const StoredZipReader::Entry *newImage = ok ? reader.find(dir) : nullptr;
	const StoredZipReader::Entry *newKey = ok ? reader.find(dir + ".bin") : nullptr;
	if(ok && (!newImage || !newKey || reader.entries().size() != 2))
		ok = fail(error, QT_TRANSLATE_NOOP("Messages", "The PS5's save helper sent back something else than the save."));
	if(ok && newImage->size == 0)
		ok = fail(error, QT_TRANSLATE_NOOP("Messages", "The PS5's save helper sent back an empty save."));
	if(ok)
		ok = reader.extract(*newImage, outImage, error) && reader.extract(*newKey, outKey, error);
	fs::remove(fs::u8path(resultZip), ignored);
	if(!ok)
	{
		fs::remove(fs::u8path(outImage), ignored);
		fs::remove(fs::u8path(outKey), ignored);
		return false;
	}
	// Re-signing rewrites the account inside the image; its size and its
	// key stay as they were. Anything else is noted, not refused.
	if(fileSize(outImage) != fileSize(image))
		logWarning("Saves: the re-signed " + dir + " is " + std::to_string(fileSize(outImage)) + " bytes, the original "
			+ std::to_string(fileSize(image)) + ".");
	if(sha256File(outKey) != sha256File(key))
		logWarning("Saves: the re-signed " + dir + " came back with another key file.");
	return true;
}

bool folderZipInputs(const std::string &folder, std::vector<ZipInput> *inputs, std::string *error)
{
	inputs->clear();
	const fs::path root = fs::u8path(folder);
	std::error_code walkError;
	if(!fs::is_directory(fs::symlink_status(root, walkError)))
		return fail(error, "Not a folder: " + folder);
	// The helper puts the archive's files in its job folder,
	// "/data/garlic/local-work/<job id>-XXXXXX/files" (local_loop.inc), and
	// refuses a name that, with that folder, reaches 1024 bytes
	// (local_validation.c, MAX_PATH_LEN in util.h).
	constexpr size_t kConsoleFolder = sizeof("/data/garlic/local-work/") - 1 + 36 + sizeof("-XXXXXX/files/") - 1;
	constexpr size_t kNameLimit = 1024 - kConsoleFolder - 2;
	for(fs::recursive_directory_iterator it(root, fs::directory_options::none, walkError), end; !walkError && it != end;
		it.increment(walkError))
	{
		const fs::file_status status = it->symlink_status();
		const std::string name = fs::relative(it->path(), root, walkError).generic_u8string();
		if(walkError)
			break;
		if(fs::is_symlink(status))
			return fail(error, "A link is not sent to the console: " + name);
		if(fs::is_directory(status))
			continue;
		if(!fs::is_regular_file(status))
			return fail(error, "Not a plain file: " + name);
		if(!safeZipName(name) || name.size() >= kNameLimit)
			return fail(error, "Not a name the console's save helper takes: " + name);
		inputs->push_back({ name, it->path().u8string() });
	}
	if(walkError)
		return fail(error, "Could not read " + folder + ": " + walkError.message());
	if(inputs->empty())
		return fail(error, "The folder is empty: " + folder);
	std::sort(inputs->begin(), inputs->end(), [](const ZipInput &a, const ZipInput &b) { return a.name < b.name; });
	return true;
}

int64_t saveBlocksFor(uint64_t totalBytes)
{
	constexpr uint64_t kBlock = 65536;
	constexpr uint64_t kSpare = 1024 * 1024;
	constexpr int64_t kHelperMinimum = 32 * 1024 * 1024 / kBlock;
	const int64_t blocks = static_cast<int64_t>((totalBytes + kSpare + kBlock - 1) / kBlock);
	return std::max(blocks, kHelperMinimum);
}

bool encryptDecryptedSave(const std::string &host, uint16_t port, const ClientOptions &options,
	const std::string &folder, const std::string &savename, int64_t saveblocks, const std::string &accountHex,
	const std::string &workDir, const std::string &outDir, EncryptedSave *result, std::string *error)
{
	// The helper requires an account for every job but "decrypt"
	// (local_loop.inc), and writes it into the save's param.sfo.
	if(!validAccountHex(accountHex))
		return fail(error, QT_TRANSLATE_NOOP("Messages", "Not an Account ID: 16 hexadecimal digits are needed."));
	// The name becomes a file on the console ("/data/save_files/_work_<name>",
	// worker.c:1110-1111) and the result's names; one ending ".bin" would be
	// taken for a key.
	if(savename.empty() || savename.size() > 200 || !safeZipName(savename) || savename.find('/') != std::string::npos
		|| endsWith(toLower(savename), ".bin"))
		return fail(error, "Not a save name the helper can take: " + savename);
	if(!fileExists(joinPath(joinPath(folder, "sce_sys"), "param.sfo")))
		return fail(error, QT_TRANSLATE_NOOP("Messages", "This folder has no sce_sys/param.sfo: it is not a decrypted save."));
	std::vector<ZipInput> inputs;
	if(!folderZipInputs(folder, &inputs, error))
		return false;

	std::error_code ignored;
	fs::create_directories(fs::u8path(workDir), ignored);
	const std::string resultZip = joinPath(workDir, "result.zip");
	Json params = Json::makeObject();
	params.set("savename", Json::fromString(savename));
	if(saveblocks > 0)
		params.set("saveblocks", Json::fromInt(saveblocks));
	params.set("account_id", Json::fromString(toLower(accountHex)));
	logInfo("Saves: encrypting " + folder + " as " + savename + " (" + std::to_string(inputs.size()) + " files"
		+ (saveblocks > 0 ? ", " + std::to_string(saveblocks) + " blocks" : std::string()) + ") on " + host + ".");
	if(!runJob(host, port, options, "encrypt", params, inputs, resultZip, error))
		return false;

	// What came back: the image, and for a PS4 save its key; nothing else.
	const std::string image = joinPath(outDir, savename);
	const std::string key = image + ".bin";
	fs::remove(fs::u8path(image), ignored);
	fs::remove(fs::u8path(key), ignored);
	StoredZipReader reader;
	bool ok = reader.open(resultZip, error);
	const StoredZipReader::Entry *newImage = ok ? reader.find(savename) : nullptr;
	const StoredZipReader::Entry *newKey = ok ? reader.find(savename + ".bin") : nullptr;
	const size_t expected = newKey ? 2 : 1;
	if(ok && (!newImage || reader.entries().size() != expected))
		ok = fail(error, QT_TRANSLATE_NOOP("Messages", "The PS5's save helper sent back something else than the save."));
	if(ok && newImage->size < 0x1000)
		ok = fail(error, QT_TRANSLATE_NOOP("Messages", "The PS5's save helper sent back an empty save."));
	if(ok)
		ok = reader.extract(*newImage, image, error) && (!newKey || reader.extract(*newKey, key, error));
	fs::remove(fs::u8path(resultZip), ignored);

	// What it is: a PS4 image starts with 0x01 and has its 96-byte key
	// beside it, a PS5 image starts with 0x02 and carries its key at 0x800.
	// The platform detector reads both, and must agree.
	if(ok)
	{
		uint8_t first = 0;
		{
			std::ifstream in(fs::u8path(image), std::ios::binary);
			in.read(reinterpret_cast<char *>(&first), 1);
		}
		const bool ps4 = newKey != nullptr;
		SealedKeyInfo sealed;
		std::string why;
		SavePlatformInputs signs;
		signs.imagePath = image;
		if(ps4)
			signs.companionKeyPath = key;
		const SavePlatformResult detected = SavePlatformDetector::detect(signs);
		if(ps4 && (first != 0x01 || !readSealedKeyFile(key, &sealed, &why) || !detected.isPs4()))
			ok = fail(error, QT_TRANSLATE_NOOP("Messages",
				"What the PS5's save helper sent back is not an encrypted PS4 save (an image and its 96-byte key)."));
		else if(!ps4 && (first != 0x02 || !readEmbeddedSealedKey(image, &sealed, &why) || !detected.isPs5()))
			ok = fail(error, QT_TRANSLATE_NOOP("Messages",
				"What the PS5's save helper sent back is not an encrypted save: a PS4 save needs its key file, a "
				"PS5 save starts otherwise."));
		if(!ok)
			logWarning("Saves: the helper's result for " + savename + " was refused: first byte "
				+ std::to_string(first) + ", key " + (ps4 ? "beside" : "inside") + ", " + detected.summary
				+ (why.empty() ? std::string() : ", " + why) + ".");
		else if(result)
		{
			result->ps4 = ps4;
			result->image = image;
			result->key = ps4 ? key : std::string();
			logInfo("Saves: the helper encrypted " + savename + " as a " + (ps4 ? "PS4" : "PS5") + " save ("
				+ std::to_string(fileSize(image)) + " bytes, keyset " + std::to_string(sealed.keysetVersion) + ").");
		}
	}
	if(!ok)
	{
		fs::remove(fs::u8path(image), ignored);
		fs::remove(fs::u8path(key), ignored);
	}
	return ok;
}

} // namespace garlic
} // namespace orbislink
