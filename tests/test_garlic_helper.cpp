// SPDX-License-Identifier: AGPL-3.0-or-later
// The client of GarlicTransfer's save helper against a fake helper: a
// thread with a socket that plays the console's side of the protocol.
#include "orbislink/common/json.h"
#include "orbislink/net/socket_compat.h"
#include "orbislink/saves/garlic_helper.h"
#include "orbislink/saves/stored_zip.h"

#include "save_fixtures.h"
#include "test_support.h"

#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <thread>

using namespace orbislink;
namespace fs = std::filesystem;

namespace {

const std::string kAccount = "0123456789abcdef";

struct Folder
{
	fs::path path;
	Folder()
	{
		path = fs::temp_directory_path() / ("orbislink-garlic-" + std::to_string(std::rand()));
		fs::remove_all(path);
		fs::create_directories(path);
	}
	~Folder()
	{
		std::error_code ignored;
		fs::remove_all(path, ignored);
	}
};

void writeText(const fs::path &path, const std::string &text)
{
	std::ofstream(path, std::ios::binary) << text;
}

std::string readText(const fs::path &path)
{
	std::ifstream in(path, std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// The console's end of one connection.
class Peer
{
public:
	explicit Peer(socket_t sock) : sock_(sock) {}

	bool sendRaw(const std::string &bytes)
	{
		size_t sent = 0;
		while(sent < bytes.size())
		{
#ifdef MSG_NOSIGNAL
			const int flags = MSG_NOSIGNAL;
#else
			const int flags = 0;
#endif
			const auto n = ::send(sock_, bytes.data() + sent, static_cast<int>(bytes.size() - sent), flags);
			if(n <= 0)
				return false;
			sent += static_cast<size_t>(n);
		}
		return true;
	}
	static std::string frame(const std::string &json)
	{
		const uint32_t size = static_cast<uint32_t>(json.size());
		std::string out;
		out.push_back(static_cast<char>(size >> 24));
		out.push_back(static_cast<char>((size >> 16) & 0xFF));
		out.push_back(static_cast<char>((size >> 8) & 0xFF));
		out.push_back(static_cast<char>(size & 0xFF));
		return out + json;
	}
	bool send(const std::string &json) { return sendRaw(frame(json)); }
	bool readRaw(std::string *out, size_t size)
	{
		out->assign(size, '\0');
		size_t got = 0;
		while(got < size)
		{
			const auto n = ::recv(sock_, &(*out)[got], static_cast<int>(size - got), 0);
			if(n <= 0)
				return false;
			got += static_cast<size_t>(n);
		}
		return true;
	}
	Json read()
	{
		std::string head;
		if(!readRaw(&head, 4))
			return Json();
		const uint32_t size = (static_cast<uint32_t>(static_cast<uint8_t>(head[0])) << 24)
			| (static_cast<uint32_t>(static_cast<uint8_t>(head[1])) << 16)
			| (static_cast<uint32_t>(static_cast<uint8_t>(head[2])) << 8) | static_cast<uint8_t>(head[3]);
		std::string body;
		if(size > 8192 || !readRaw(&body, size))
			return Json();
		return Json::parse(body);
	}
	// Waits until the client closes its end (or a second passes).
	void drain()
	{
		std::string ignored;
		for(int i = 0; i < 10 && readRaw(&ignored, 1); ++i)
		{
		}
	}

private:
	socket_t sock_;
};

// A fake helper listening on a free port of this machine, playing one
// script per connection it accepts.
class FakeHelper
{
public:
	using Script = std::function<void(Peer &)>;

	explicit FakeHelper(std::vector<Script> scripts) : scripts_(std::move(scripts))
	{
		initSocketsOnce();
		listener_ = socket(AF_INET, SOCK_STREAM, 0);
		int yes = 1;
		setsockopt(listener_, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&yes), sizeof(yes));
		sockaddr_in address {};
		address.sin_family = AF_INET;
		address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		address.sin_port = 0;
		bind(listener_, reinterpret_cast<sockaddr *>(&address), sizeof(address));
		listen(listener_, 4);
		socklen_t length = sizeof(address);
		getsockname(listener_, reinterpret_cast<sockaddr *>(&address), &length);
		port_ = ntohs(address.sin_port);
		thread_ = std::thread([this]() {
			for(Script &script : scripts_)
			{
				const socket_t client = accept(listener_, nullptr, nullptr);
				if(client == ORBISLINK_INVALID_SOCKET)
					return;
				Peer peer(client);
				script(peer);
				closeSocketHandle(client);
			}
		});
	}
	~FakeHelper()
	{
		if(thread_.joinable())
			thread_.join();
		closeSocketHandle(listener_);
	}
	uint16_t port() const { return port_; }

private:
	std::vector<Script> scripts_;
	socket_t listener_ = ORBISLINK_INVALID_SOCKET;
	uint16_t port_ = 0;
	std::thread thread_;
};

const std::string kHello = R"({"type":"hello","protocol":"garlic-local-v1","platform":"ps5",)"
						   R"("instance_id":"test","shutdown_port":9024,"owns_ppr":true,"capabilities":["target_title_id"]})";

std::string message(const std::string &type, const std::string &job, const std::string &rest = std::string())
{
	return "{\"type\":\"" + type + "\",\"job_id\":\"" + job + "\"" + rest + "}";
}

garlic::ClientOptions quickOptions()
{
	garlic::ClientOptions options;
	options.connectTimeoutMs = 2000;
	options.ioTimeoutMs = 5000;
	return options;
}

// A save in the vault's layout, and where its re-signed copy goes.
struct Save
{
	Folder folder;
	fs::path image;
	fs::path key;
	fs::path outImage;
	fs::path outKey;
	fs::path work;
	Save()
	{
		image = folder.path / "SAVE0";
		key = folder.path / "SAVE0.bin";
		writeText(image, std::string(5000, 'i'));
		writeText(key, std::string(96, 'k'));
		outImage = folder.path / "new" / "SAVE0";
		outKey = folder.path / "new" / "SAVE0.bin";
		work = folder.path / "work";
		fs::create_directories(outImage.parent_path());
	}
	bool resign(uint16_t port, std::string *error, const garlic::ClientOptions &options = quickOptions())
	{
		return garlic::resignPs4Save("127.0.0.1", port, options, kAccount, "SAVE0", image.string(), key.string(),
			work.string(), outImage.string(), outKey.string(), error);
	}
};

bool isUuid(const std::string &id)
{
	if(id.size() != 36)
		return false;
	for(size_t i = 0; i < id.size(); ++i)
	{
		const bool dash = i == 8 || i == 13 || i == 18 || i == 23;
		if(dash != (id[i] == '-'))
			return false;
		if(!dash && !std::isxdigit(static_cast<unsigned char>(id[i])))
			return false;
		if(std::isupper(static_cast<unsigned char>(id[i])))
			return false;
	}
	return true;
}

// The helper's side up to its file request: greeting, job, "running".
std::string acceptJob(Peer &peer, Json *jobOut = nullptr)
{
	peer.send(kHello);
	const Json job = peer.read();
	if(jobOut)
		*jobOut = job;
	const std::string id = job["id"].toString();
	peer.send(message("status", id, R"(,"status":"running")"));
	return id;
}

// Receives the client's archive into `zipPath`; its size.
int64_t receiveFiles(Peer &peer, const std::string &id, const fs::path &zipPath)
{
	peer.send(message("file_request", id));
	const Json head = peer.read();
	if(head["type"].toString() != "file_data" || head["job_id"].toString() != id)
		return -1;
	const int64_t size = head["size"].toInt();
	std::string bytes;
	if(!peer.readRaw(&bytes, static_cast<size_t>(size)))
		return -1;
	writeText(zipPath, bytes);
	return size;
}

} // namespace

ORBISLINK_TEST(job_ids_are_lowercase_uuids)
{
	for(int i = 0; i < 20; ++i)
		CHECK(isUuid(garlic::newJobId()));
	CHECK(garlic::newJobId() != garlic::newJobId());
	CHECK(garlic::validAccountHex(kAccount));
	CHECK(!garlic::validAccountHex("0123456789abcde"));
	CHECK(!garlic::validAccountHex("0123456789abcdeg"));
	CHECK(!garlic::validAccountHex("0000000000000000"));
}

// The whole exchange: the archive the console gets holds the image and key
// at its root, and what it sends back ends up in place.
ORBISLINK_TEST(a_save_goes_to_the_helper_and_comes_back_resigned)
{
	Save save;
	Json job;
	std::string received;
	std::vector<std::string> sentNames;
	std::string sentImage;
	FakeHelper helper({ [&](Peer &peer) {
		const std::string id = acceptJob(peer, &job);
		peer.send(message("log", id, R"(,"level":"INFO","msg":"Downloading files...")"));
		const fs::path in = save.folder.path / "console-in.zip";
		if(receiveFiles(peer, id, in) < 0)
			return;
		StoredZipReader reader;
		std::string error;
		if(reader.open(in.string(), &error))
		{
			for(const auto &entry : reader.entries())
				sentNames.push_back(entry.name);
			if(const auto *entry = reader.find("SAVE0"))
			{
				reader.extract(*entry, (save.folder.path / "console-image").string(), &error);
				sentImage = readText(save.folder.path / "console-image");
			}
		}
		// The re-signed copy: another image, the same key.
		writeText(save.folder.path / "r-SAVE0", std::string(5000, 'r'));
		writeText(save.folder.path / "r-SAVE0.bin", std::string(96, 'k'));
		const fs::path out = save.folder.path / "console-out.zip";
		writeStoredZipFile({ { "SAVE0", (save.folder.path / "r-SAVE0").string() },
							   { "SAVE0.bin", (save.folder.path / "r-SAVE0.bin").string() } },
			out.string(), &error);
		const std::string bytes = readText(out);
		peer.send(message("log", id, R"(,"level":"INFO","msg":"Resigning SAVE0 (1/1)...")"));
		peer.send(message("result_start", id, ",\"size\":" + std::to_string(bytes.size())));
		peer.sendRaw(bytes);
		const Json ok = peer.read();
		received = ok["type"].toString() + "/" + ok["job_id"].toString();
		peer.send(message("status", id, R"(,"status":"done")"));
	} });

	std::vector<std::string> logs;
	uint64_t sentBytes = 0;
	uint64_t gotBytes = 0;
	garlic::ClientOptions options = quickOptions();
	options.onLog = [&logs](const std::string &level, const std::string &text) { logs.push_back(level + " " + text); };
	options.onTransfer = [&](bool sending, uint64_t done, uint64_t) { (sending ? sentBytes : gotBytes) = done; };
	std::string error;
	const bool ok = save.resign(helper.port(), &error, options);
	if(!ok)
		std::fprintf(stderr, "        %s\n", error.c_str());
	CHECK(ok);
	CHECK_EQ(job["type"].toString(), std::string("job"));
	CHECK_EQ(job["operation"].toString(), std::string("resign"));
	CHECK_EQ(job["params"]["account_id"].toString(), kAccount);
	CHECK(isUuid(job["id"].toString()));
	CHECK_EQ(received, "result_ok/" + job["id"].toString());
	CHECK_EQ(sentNames.size(), static_cast<size_t>(2));
	CHECK(sentImage == std::string(5000, 'i'));
	CHECK(readText(save.outImage) == std::string(5000, 'r'));
	CHECK_EQ(readText(save.outKey), std::string(96, 'k'));
	CHECK_EQ(logs.size(), static_cast<size_t>(2));
	CHECK_EQ(logs[0], std::string("INFO Downloading files..."));
	CHECK(sentBytes > 5000);
	CHECK(gotBytes > 5000);
	// The original is untouched, and nothing is left in the work folder.
	CHECK(readText(save.image) == std::string(5000, 'i'));
	CHECK(!fs::exists(save.work / "result.zip"));
}

ORBISLINK_TEST(a_failed_job_says_why)
{
	Save save;
	FakeHelper helper({ [&](Peer &peer) {
		const std::string id = acceptJob(peer);
		peer.send(message("log", id, R"(,"level":"ERROR","msg":"No saves could be resigned")"));
		peer.send(message("status", id, R"(,"status":"failed","error":"No saves could be resigned")"));
		peer.drain();
	} });
	std::string error;
	CHECK(!save.resign(helper.port(), &error));
	CHECK(error.find("No saves could be resigned") != std::string::npos);
	CHECK(!fs::exists(save.outImage));
}

ORBISLINK_TEST(another_protocol_is_refused)
{
	Save save;
	FakeHelper helper({ [&](Peer &peer) {
		peer.send(R"({"type":"hello","protocol":"garlic-local-v9","platform":"ps5"})");
		peer.drain();
	},
		[&](Peer &peer) {
			peer.send(R"({"type":"welcome"})");
			peer.drain();
		} });
	std::string error;
	CHECK(!save.resign(helper.port(), &error));
	CHECK(error.find("garlic-local-v9") != std::string::npos);
	CHECK(!garlic::probeHelper("127.0.0.1", helper.port(), 2000, nullptr, &error));
}

ORBISLINK_TEST(the_greeting_is_read_by_a_probe)
{
	FakeHelper helper({ [&](Peer &peer) {
		peer.send(kHello);
		peer.drain();
	} });
	garlic::Hello hello;
	std::string error;
	CHECK(garlic::probeHelper("127.0.0.1", helper.port(), 2000, &hello, &error));
	CHECK_EQ(hello.protocol, std::string("garlic-local-v1"));
	CHECK_EQ(hello.platform, std::string("ps5"));
	CHECK_EQ(hello.capabilities.size(), static_cast<size_t>(1));
}

// A probe waiting for a greeting that does not come stops when cancelled,
// well before its timeout.
ORBISLINK_TEST(a_cancel_stops_a_probe_at_once)
{
	FakeHelper helper({ [&](Peer &peer) {
		// Never greets.
		peer.drain();
	} });
	std::atomic<bool> stop { false };
	std::thread canceller([&stop]() {
		std::this_thread::sleep_for(std::chrono::milliseconds(300));
		stop = true;
	});
	const auto start = std::chrono::steady_clock::now();
	std::string error;
	CHECK(!garlic::probeHelper("127.0.0.1", helper.port(), 60000, nullptr, &error, [&stop]() { return stop.load(); }));
	canceller.join();
	CHECK_EQ(error, std::string("Cancelled."));
	CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(5));
}

// The helper is read once: the bytes checked are the bytes sent. Wrong size
// or wrong content is refused, and nothing is handed out.
ORBISLINK_TEST(the_helper_is_checked_in_memory)
{
	std::vector<uint8_t> bytes(static_cast<size_t>(garlic::kHelperSize), 0x7f);
	CHECK(!garlic::helperBytesValid(bytes));
	bytes.pop_back();
	CHECK(!garlic::helperBytesValid(bytes));
	Folder folder;
	const fs::path elf = folder.path / "helper.elf";
	{
		std::ofstream out(elf, std::ios::binary);
		out << std::string(static_cast<size_t>(garlic::kHelperSize), 'x');
	}
	std::vector<uint8_t> read = { 1, 2, 3 };
	CHECK(!garlic::readHelperBytes(elf.string(), &read));
	CHECK(read.empty());
	CHECK(!garlic::readHelperBytes((folder.path / "missing.elf").string(), &read));
	// startHelper refuses it before anything is sent (nothing listens on
	// the helper's port of this address).
	std::string error;
	bool started = true;
	CHECK(!garlic::startHelper("127.0.0.1", elf.string(), 100, {}, {}, {}, &started, &error));
	CHECK(!started);
	CHECK(error.find("not the expected file") != std::string::npos);
}

ORBISLINK_TEST(oversized_and_malformed_messages_are_refused)
{
	Save save;
	FakeHelper helper({ [&](Peer &peer) {
		// A length far over any message.
		peer.sendRaw(std::string("\x00\x10\x00\x00", 4));
		peer.drain();
	},
		[&](Peer &peer) {
			peer.send("{not json");
			peer.drain();
		},
		[&](Peer &peer) {
			// An empty message.
			peer.sendRaw(std::string("\0\0\0\0", 4));
			peer.drain();
		} });
	std::string error;
	CHECK(!save.resign(helper.port(), &error));
	CHECK(error.find("size") != std::string::npos);
	CHECK(!save.resign(helper.port(), &error));
	CHECK(error.find("JSON") != std::string::npos);
	CHECK(!save.resign(helper.port(), &error));
}

ORBISLINK_TEST(a_message_for_another_job_stops_it)
{
	Save save;
	FakeHelper helper({ [&](Peer &peer) {
		acceptJob(peer);
		peer.send(message("file_request", "00000000-0000-4000-8000-000000000000"));
		peer.drain();
	} });
	std::string error;
	CHECK(!save.resign(helper.port(), &error));
	CHECK(error.find("another job") != std::string::npos);
}

ORBISLINK_TEST(a_connection_closed_mid_transfer_leaves_nothing)
{
	Save save;
	FakeHelper helper({ [&](Peer &peer) {
		const std::string id = acceptJob(peer);
		if(receiveFiles(peer, id, save.folder.path / "in.zip") < 0)
			return;
		peer.send(message("result_start", id, R"(,"size":100000)"));
		peer.sendRaw(std::string(1000, 'x'));
		// Closed here, 99000 bytes short.
	} });
	std::string error;
	CHECK(!save.resign(helper.port(), &error));
	CHECK(error.find("closed the connection") != std::string::npos);
	CHECK(!fs::exists(save.outImage));
	CHECK(!fs::exists(save.work / "result.zip"));
	CHECK(!fs::exists(save.work / "result.zip.part"));
}

ORBISLINK_TEST(results_out_of_bounds_or_out_of_turn_are_refused)
{
	Save save;
	FakeHelper helper({ [&](Peer &peer) {
		// Too big.
		const std::string id = acceptJob(peer);
		receiveFiles(peer, id, save.folder.path / "in.zip");
		peer.send(message("result_start", id, R"(,"size":5000000000)"));
		peer.drain();
	},
		[&](Peer &peer) {
			// Before the files were asked for.
			const std::string id = acceptJob(peer);
			peer.send(message("result_start", id, R"(,"size":10)"));
			peer.drain();
		},
		[&](Peer &peer) {
			// Done, with no result.
			const std::string id = acceptJob(peer);
			receiveFiles(peer, id, save.folder.path / "in.zip");
			peer.send(message("status", id, R"(,"status":"done")"));
			peer.drain();
		},
		[&](Peer &peer) {
			// A result that is not the save: only the key.
			const std::string id = acceptJob(peer);
			receiveFiles(peer, id, save.folder.path / "in.zip");
			std::string error;
			writeStoredZipFile({ { "SAVE0.bin", save.key.string() } }, (save.folder.path / "o.zip").string(), &error);
			const std::string bytes = readText(save.folder.path / "o.zip");
			peer.send(message("result_start", id, ",\"size\":" + std::to_string(bytes.size())));
			peer.sendRaw(bytes);
			peer.read();
			peer.send(message("status", id, R"(,"status":"done")"));
			peer.drain();
		} });
	std::string error;
	CHECK(!save.resign(helper.port(), &error));
	CHECK(error.find("impossible size") != std::string::npos);
	CHECK(!save.resign(helper.port(), &error));
	CHECK(error.find("out of turn") != std::string::npos);
	CHECK(!save.resign(helper.port(), &error));
	CHECK(error.find("without a result") != std::string::npos);
	CHECK(!save.resign(helper.port(), &error));
	CHECK(error.find("something else") != std::string::npos);
	CHECK(!fs::exists(save.outImage));
	CHECK(!fs::exists(save.outKey));
}

ORBISLINK_TEST(a_cancel_stops_the_wait_at_once)
{
	Save save;
	std::atomic<bool> stop { false };
	FakeHelper helper({ [&](Peer &peer) {
		acceptJob(peer);
		// Says nothing more until the client goes.
		peer.drain();
	} });
	garlic::ClientOptions options = quickOptions();
	options.ioTimeoutMs = 60000;
	options.cancel = [&stop]() { return stop.load(); };
	std::thread canceller([&stop]() {
		std::this_thread::sleep_for(std::chrono::milliseconds(300));
		stop = true;
	});
	const auto start = std::chrono::steady_clock::now();
	std::string error;
	CHECK(!save.resign(helper.port(), &error, options));
	canceller.join();
	CHECK_EQ(error, std::string("Cancelled."));
	CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(5));
}

// A bad account or a bad save name stop before anything is connected to.
ORBISLINK_TEST(bad_input_stops_before_connecting)
{
	Save save;
	std::string error;
	CHECK(!garlic::resignPs4Save("127.0.0.1", 1, quickOptions(), "xyz", "SAVE0", save.image.string(),
		save.key.string(), save.work.string(), save.outImage.string(), save.outKey.string(), &error));
	CHECK(!garlic::resignPs4Save("127.0.0.1", 1, quickOptions(), kAccount, "../SAVE0", save.image.string(),
		save.key.string(), save.work.string(), save.outImage.string(), save.outKey.string(), &error));
	CHECK(!garlic::resignPs4Save("127.0.0.1", 1, quickOptions(), kAccount, "SAVE0.bin", save.image.string(),
		save.key.string(), save.work.string(), save.outImage.string(), save.outKey.string(), &error));
	// The ELF kept on this PC is checked before anything is sent.
	CHECK(!garlic::helperFileValid(save.image.string()));
}

// A decrypted save with folders inside folders, as Apollo exports one.
struct DecryptedFolder
{
	Folder base;
	fs::path folder;
	fs::path out;
	fs::path work;
	explicit DecryptedFolder(bool ps5 = false)
	{
		folder = base.path / "Orbis Racing";
		out = base.path / "out";
		work = base.path / "work";
		fs::create_directories(out);
		orbislink_test::writeBytes(folder / "sce_sys/param.sfo",
			orbislink_test::saveSfo(ps5, ps5 ? "PPSA01234" : "CUSA00001", { 1, 2, 3, 4, 5, 6, 7, 8 }, "Orbis Racing"));
		orbislink_test::writeBytes(folder / "sce_sys/icon0.png", std::vector<uint8_t>(300, 0x89));
		orbislink_test::writeBytes(folder / "sce_sys/keystone", std::vector<uint8_t>(96, 0x4b));
		orbislink_test::writeBytes(folder / "data/slots/slot1.bin", std::vector<uint8_t>(7000, 0x31));
		orbislink_test::writeBytes(folder / "data/slots/deeper/slot2.bin", std::vector<uint8_t>(10, 0x32));
		orbislink_test::writeBytes(folder / "memory.dat", std::vector<uint8_t>(4000, 0x6d));
	}
	bool encrypt(uint16_t port, garlic::EncryptedSave *result, std::string *error, int64_t blocks = 0)
	{
		return garlic::encryptDecryptedSave("127.0.0.1", port, quickOptions(), folder.u8string(), "SAVEDATA00", blocks,
			kAccount, work.u8string(), out.u8string(), result, error);
	}
};

// The helper's side of an "encrypt" job: takes the archive (its names and
// the job's params kept for the test) and sends back `files`.
FakeHelper::Script encryptScript(const fs::path &scratch, Json *job, std::vector<std::string> *names,
	std::vector<std::pair<std::string, std::vector<uint8_t>>> files)
{
	return [=](Peer &peer) {
		const std::string id = acceptJob(peer, job);
		const fs::path in = scratch / "console-in.zip";
		if(receiveFiles(peer, id, in) < 0)
			return;
		StoredZipReader reader;
		std::string error;
		if(reader.open(in.string(), &error))
			for(const auto &entry : reader.entries())
				names->push_back(entry.name);
		std::vector<ZipInput> back;
		for(const auto &file : files)
		{
			const fs::path local = scratch / ("result-" + file.first);
			orbislink_test::writeBytes(local, file.second);
			back.push_back({ file.first, local.string() });
		}
		const fs::path zip = scratch / "console-out.zip";
		writeStoredZipFile(back, zip.string(), &error);
		const std::string bytes = readText(zip);
		peer.send(message("log", id, R"(,"level":"INFO","msg":"Creating PS4 PFS image (33554432 bytes)...")"));
		peer.send(message("result_start", id, ",\"size\":" + std::to_string(bytes.size())));
		peer.sendRaw(bytes);
		peer.read();
		peer.send(message("status", id, R"(,"status":"done")"));
		peer.drain();
	};
}

ORBISLINK_TEST(a_decrypted_save_goes_whole_and_comes_back_encrypted)
{
	DecryptedFolder save;
	Json job;
	std::vector<std::string> names;
	FakeHelper helper({ encryptScript(save.base.path, &job, &names,
		{ { "SAVEDATA00", orbislink_test::pfsImage(1, false) }, { "SAVEDATA00.bin", orbislink_test::sealedKeyBytes(5) } }) });
	garlic::EncryptedSave result;
	std::string error;
	const bool ok = save.encrypt(helper.port(), &result, &error, 600);
	if(!ok)
		std::fprintf(stderr, "        %s\n", error.c_str());
	CHECK(ok);
	CHECK_EQ(job["operation"].toString(), std::string("encrypt"));
	CHECK_EQ(job["params"]["savename"].toString(), std::string("SAVEDATA00"));
	CHECK_EQ(job["params"]["saveblocks"].toInt(), static_cast<int64_t>(600));
	CHECK_EQ(job["params"]["account_id"].toString(), kAccount);
	// Every file, at its place in the tree, sce_sys included.
	const std::vector<std::string> expected = { "data/slots/deeper/slot2.bin", "data/slots/slot1.bin", "memory.dat",
		"sce_sys/icon0.png", "sce_sys/keystone", "sce_sys/param.sfo" };
	CHECK(names == expected);
	CHECK(result.ps4);
	CHECK_EQ(fs::path(result.image), save.out / "SAVEDATA00");
	CHECK_EQ(fs::path(result.key), save.out / "SAVEDATA00.bin");
	CHECK_EQ(fs::file_size(result.key), static_cast<uintmax_t>(96));
	CHECK(!fs::exists(save.work / "result.zip"));
	// The folder sent is not touched.
	CHECK_EQ(fs::file_size(save.folder / "data/slots/slot1.bin"), static_cast<uintmax_t>(7000));
}

ORBISLINK_TEST(no_saveblocks_is_left_to_the_helper_and_a_ps5_image_is_taken)
{
	DecryptedFolder save(true);
	Json job;
	std::vector<std::string> names;
	FakeHelper helper({ encryptScript(save.base.path, &job, &names,
		{ { "SAVEDATA00", orbislink_test::pfsImage(2, true) } }) });
	garlic::EncryptedSave result;
	std::string error;
	CHECK(save.encrypt(helper.port(), &result, &error));
	CHECK(!job["params"].contains("saveblocks"));
	CHECK(!result.ps4);
	CHECK(result.key.empty());
	CHECK(fs::exists(save.out / "SAVEDATA00"));
}

ORBISLINK_TEST(a_result_that_is_not_an_encrypted_save_is_refused)
{
	DecryptedFolder save;
	Json job;
	std::vector<std::string> names;
	std::vector<uint8_t> badKey = orbislink_test::sealedKeyBytes(5);
	badKey[0] = 'x';
	FakeHelper helper({
		// A PS4 image without its key.
		encryptScript(save.base.path, &job, &names, { { "SAVEDATA00", orbislink_test::pfsImage(1, false) } }),
		// A key that is not a sealed key.
		encryptScript(save.base.path, &job, &names,
			{ { "SAVEDATA00", orbislink_test::pfsImage(1, false) }, { "SAVEDATA00.bin", badKey } }),
		// A PS5 image with a key beside it.
		encryptScript(save.base.path, &job, &names,
			{ { "SAVEDATA00", orbislink_test::pfsImage(2, true) }, { "SAVEDATA00.bin", orbislink_test::sealedKeyBytes(5) } }),
		// The decrypted files sent straight back.
		encryptScript(save.base.path, &job, &names, { { "SAVEDATA00", std::vector<uint8_t>(9000, 0x31) },
			{ "SAVEDATA00.bin", orbislink_test::sealedKeyBytes(5) } }),
		// Something more than the save.
		encryptScript(save.base.path, &job, &names, { { "SAVEDATA00", orbislink_test::pfsImage(1, false) },
			{ "SAVEDATA00.bin", orbislink_test::sealedKeyBytes(5) }, { "extra", std::vector<uint8_t>(10, 1) } }),
	});
	for(int i = 0; i < 5; ++i)
	{
		garlic::EncryptedSave result;
		std::string error;
		CHECK(!save.encrypt(helper.port(), &result, &error));
		CHECK(!error.empty());
		CHECK(!fs::exists(save.out / "SAVEDATA00"));
		CHECK(!fs::exists(save.out / "SAVEDATA00.bin"));
	}
}

ORBISLINK_TEST(what_cannot_be_sent_stops_before_connecting)
{
	DecryptedFolder save;
	garlic::EncryptedSave result;
	std::string error;
	// No helper listens on port 1: each of these must stop before trying.
	CHECK(!garlic::encryptDecryptedSave("127.0.0.1", 1, quickOptions(), save.folder.u8string(), "SAVEDATA00", 0, "xyz",
		save.work.u8string(), save.out.u8string(), &result, &error));
	CHECK(error.find("Account ID") != std::string::npos);
	CHECK(!garlic::encryptDecryptedSave("127.0.0.1", 1, quickOptions(), save.folder.u8string(), "../x", 0, kAccount,
		save.work.u8string(), save.out.u8string(), &result, &error));
	CHECK(!garlic::encryptDecryptedSave("127.0.0.1", 1, quickOptions(), save.folder.u8string(), "SAVE.bin", 0, kAccount,
		save.work.u8string(), save.out.u8string(), &result, &error));
	CHECK(!garlic::encryptDecryptedSave("127.0.0.1", 1, quickOptions(), save.base.path.u8string(), "SAVEDATA00", 0,
		kAccount, save.work.u8string(), save.out.u8string(), &result, &error));
	CHECK(error.find("param.sfo") != std::string::npos);
#ifndef _WIN32
	// A link inside is not followed, nor sent.
	fs::create_symlink(save.base.path / "out", save.folder / "data/link");
	std::vector<ZipInput> inputs;
	CHECK(!garlic::folderZipInputs(save.folder.u8string(), &inputs, &error));
	CHECK(error.find("link") != std::string::npos);
#endif
}

ORBISLINK_TEST(saveblocks_are_counted_as_the_helper_counts_them)
{
	// 64 KiB blocks, 1 MiB spare, never below the helper's 32 MiB.
	CHECK_EQ(garlic::saveBlocksFor(0), static_cast<int64_t>(512));
	CHECK_EQ(garlic::saveBlocksFor(31ull * 1024 * 1024), static_cast<int64_t>(512));
	CHECK_EQ(garlic::saveBlocksFor(100ull * 1024 * 1024), static_cast<int64_t>(1616));
	CHECK_EQ(garlic::saveBlocksFor(100ull * 1024 * 1024 + 1), static_cast<int64_t>(1617));
}

TEST_MAIN()
