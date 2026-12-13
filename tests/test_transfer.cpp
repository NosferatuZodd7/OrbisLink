// SPDX-License-Identifier: AGPL-3.0-or-later
// orbislink-transfer/1, the PC side, against the NOVA-SDK test vectors
// (fixtures/transfer/transfer-v1.json, see the README there) and over TCP
// against a TV test double made from the vectors' fixed keys. No real TV.

#include "test_support.h"

#include "orbislink/net/socket_compat.h"
#include "orbislink/transfer/strict_json.h"
#include "orbislink/transfer/transfer_client.h"
#include "orbislink/transfer/transfer_crypto.h"
#include "orbislink/transfer/transfer_names.h"
#include "orbislink/transfer/transfer_payload.h"
#include "orbislink/transfer/transfer_protocol.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <fstream>
#include <memory>
#include <sstream>
#include <thread>
#include <vector>

using namespace orbislink;
using namespace orbislink::transfer;

namespace {

const StrictJson &vectors()
{
	static StrictJson doc = [] {
		std::ifstream in(std::string(TRANSFER_FIXTURES) + "/transfer-v1.json", std::ios::binary);
		std::stringstream text;
		text << in.rdbuf();
		StrictJson parsed;
		if(!parseStrictJson(text.str(), &parsed))
			throw std::runtime_error("cannot read transfer-v1.json");
		return parsed;
	}();
	return doc;
}

const StrictJson &section(const char *name)
{
	const StrictJson *s = vectors().member(name);
	if(!s)
		throw std::runtime_error(std::string("no section ") + name);
	return *s;
}

std::string str(const StrictJson &object, const char *name)
{
	const StrictJson *v = object.member(name);
	return v && v->type == StrictJson::Type::String ? v->text : std::string();
}

Bytes hex(const std::string &text)
{
	Bytes out;
	for(size_t i = 0; i + 1 < text.size(); i += 2)
		out.push_back(static_cast<uint8_t>(std::stoi(text.substr(i, 2), nullptr, 16)));
	return out;
}

std::string toHex(const Bytes &bytes)
{
	static const char digits[] = "0123456789abcdef";
	std::string out;
	for(uint8_t b : bytes)
	{
		out += digits[b >> 4];
		out += digits[b & 0x0F];
	}
	return out;
}

std::string text(const Bytes &bytes) { return std::string(bytes.begin(), bytes.end()); }

std::unique_ptr<KeyPair> fixedKey(const std::string &scalarHex)
{
	auto key = std::make_unique<KeyPair>();
	if(!key->fromPrivateScalar(hex(scalarHex)))
		throw std::runtime_error("bad fixed key");
	return key;
}

std::array<uint8_t, 32> fixedNonce(const std::string &nonceHex)
{
	std::array<uint8_t, 32> nonce {};
	const Bytes bytes = hex(nonceHex);
	std::memcpy(nonce.data(), bytes.data(), std::min<size_t>(bytes.size(), 32));
	return nonce;
}

// The test-side check of spec 8.2 (what the TV accepts), for the `payloads` section.
bool depthOk(const StrictJson &v, int depth)
{
	const bool container = v.type == StrictJson::Type::Array || v.type == StrictJson::Type::Object;
	if((container && depth > 4) || v.type == StrictJson::Type::Null || v.loneSurrogate || v.memberNameLoneSurrogate)
		return false;
	for(const StrictJson &item : v.items)
		if(!depthOk(item, depth + 1))
			return false;
	for(const auto &member : v.members)
		if(!depthOk(member.second, depth + 1))
			return false;
	return true;
}

bool isInt(const StrictJson *v) { return v && v->type == StrictJson::Type::Number && v->isInteger && v->fits; }

bool lowerHex(const std::string &s, size_t n)
{
	if(s.size() != n)
		return false;
	for(char c : s)
		if(!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
			return false;
	return true;
}

bool tvAcceptsPlaintext(const std::string &plaintext)
{
	std::string t = plaintext;
	while(!t.empty() && t.back() == ' ')
		t.pop_back();
	if(t.empty() || t.front() != '{' || t.back() != '}')
		return false;
	StrictJson doc;
	if(!parseStrictJson(t, &doc, 4) || doc.type != StrictJson::Type::Object || !depthOk(doc, 1))
		return false;
	const StrictJson *v = doc.member("v");
	const StrictJson *console = doc.member("console");
	const StrictJson *account = doc.member("account");
	if(!isInt(v) || v->integer != 1 || !console || console->type != StrictJson::Type::Object || !account
		|| account->type != StrictJson::Type::Object)
		return false;
	auto string = [](const StrictJson *o, const char *name) -> const StrictJson * {
		const StrictJson *m = o->member(name);
		return m && m->type == StrictJson::Type::String ? m : nullptr;
	};
	const StrictJson *name = string(console, "name");
	const StrictJson *hostId = string(console, "host_id");
	const StrictJson *ps5 = console->member("ps5");
	const StrictJson *target = console->member("target");
	const StrictJson *regist = string(console, "regist_key");
	const StrictJson *rpKey = string(console, "rp_key");
	const StrictJson *rpType = console->member("rp_key_type");
	const StrictJson *accountName = string(account, "name");
	const StrictJson *accountId = string(account, "id");
	if(!name || !nameOk(name->text, 0, 32, true) || !hostId || hostId->text.size() != 12)
		return false;
	for(char c : hostId->text)
		if(!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F')))
			return false;
	if(!isInt(target))
		return false;
	const int64_t tg = target->integer;
	if(tg != 800 && tg != 900 && tg != 1000 && tg != 1000000 && tg != 1000100)
		return false;
	if(!ps5 || ps5->type != StrictJson::Type::Bool || ps5->boolean != (tg >= 1000000))
		return false;
	if(!regist || !lowerHex(regist->text, 32) || !rpKey || !lowerHex(rpKey->text, 32))
		return false;
	const Bytes key = hex(regist->text);
	if(key[0] == 0)
		return false;
	bool zero = false;
	for(uint8_t b : key)
	{
		if(zero && b != 0)
			return false;
		zero = zero || b == 0;
	}
	if(!isInt(rpType) || rpType->integer < 0 || rpType->integer > 4294967295LL)
		return false;
	if(!accountName || !nameOk(accountName->text, 1, 96, true) || !accountId || !accountIdCanonical(accountId->text))
		return false;
	if(const StrictJson *hint = doc.member("address_hint"))
		if(hint->type != StrictJson::Type::String || !ipLiteralOk(hint->text))
			return false;
	if(const StrictJson *passcode = doc.member("passcode"))
	{
		if(passcode->type != StrictJson::Type::String || passcode->text.size() != 4)
			return false;
		for(char c : passcode->text)
			if(c < '0' || c > '9')
				return false;
	}
	return true;
}

// A stored registration and settings that give a vector's payload.
void registrationFor(const std::string &payload, StoredRegistration *reg, Settings *settings)
{
	StrictJson doc;
	if(!parseStrictJson(payload, &doc))
		throw std::runtime_error("bad payload");
	const StrictJson &console = *doc.member("console");
	const StrictJson &account = *doc.member("account");
	reg->nickname = str(console, "name");
	std::string host = str(console, "host_id");
	for(char &c : host)
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); // stored in either case
	reg->hostId = host;
	reg->target = static_cast<int>(console.member("target")->integer);
	reg->ps5 = false; // older files saved false: the target decides
	const Bytes key = hex(str(console, "regist_key"));
	reg->registKey.clear();
	for(uint8_t b : key)
		if(b != 0)
			reg->registKey += static_cast<char>(b);
	std::string rp = str(console, "rp_key");
	for(char &c : rp)
		c = static_cast<char>(std::toupper(static_cast<unsigned char>(c))); // OrbisLink stores uppercase
	reg->rpKeyHex = rp;
	reg->rpKeyType = static_cast<uint32_t>(console.member("rp_key_type")->integer);
	reg->accountId = str(account, "id");

	ConsoleEntry entry;
	entry.name = "Shelf";
	entry.hostId = str(console, "host_id");
	entry.address = str(doc, "address_hint");
	entry.remotePlayPin = str(doc, "passcode");
	settings->consoles = { entry };
	SavedAccount saved;
	saved.label = str(account, "name");
	saved.accountId = reg->accountId;
	saved.remotePlayPin = "12345678"; // a pairing PIN: never sent
	settings->accounts = { saved };
}

} // namespace

ORBISLINK_TEST(names_follow_the_vectors)
{
	for(const StrictJson &v : section("names").items)
		CHECK_EQ(deviceNameOk(text(hex(str(v, "utf8_hex")))), v.member("valid")->boolean);
	CHECK(deviceNameOk("Desk PC"));
	CHECK(!deviceNameOk("PC 2"));
	CHECK(deviceNameOk("OrbisLink PC"));
}

ORBISLINK_TEST(payload_names_follow_the_vectors)
{
	for(const StrictJson &v : section("pc_payload_names").items)
	{
		const std::string stored = str(v, "stored");
		const std::string sent = str(v, "member") == "console.name" ? payloadConsoleName(stored)
																	 : payloadAccountName(stored);
		CHECK_EQ(sent, str(v, "sent"));
	}
}

ORBISLINK_TEST(announcements_follow_the_vectors)
{
	for(const StrictJson &v : section("announcements").items)
	{
		Announcement a;
		CHECK_EQ(parseAnnouncement(text(hex(str(v, "hex"))), &a), v.member("listed")->boolean);
	}
	Announcement a;
	CHECK(parseAnnouncement(str(*vectors().member("announcement"), "text"), &a));
	CHECK_EQ(a.name, std::string("Living Room TV"));
	CHECK_EQ(a.port, 7721);
}

ORBISLINK_TEST(codes_follow_the_vectors)
{
	for(const StrictJson &v : section("codes").items)
	{
		const CodeVerdict verdict = codeVerdict(str(v, "typed"), str(v, "expected"));
		const char *name = verdict == CodeVerdict::Match ? "match" : verdict == CodeVerdict::Wrong ? "wrong" : "malformed";
		CHECK_EQ(std::string(name), str(v, "verdict"));
	}
}

ORBISLINK_TEST(address_hints_follow_the_vectors)
{
	const std::string payload = str(section("success").items[0], "payload");
	for(const StrictJson &v : section("address_hints").items)
	{
		const std::string hint = str(v, "address_hint");
		const bool accepted = v.member("payload_accepted")->boolean;
		CHECK_EQ(ipLiteralOk(hint), accepted);
		StoredRegistration reg;
		Settings settings;
		registrationFor(payload, &reg, &settings);
		settings.consoles[0].address = hint;
		std::string json;
		CHECK(buildPayload(reg, settings, false, &json));
		CHECK_EQ(json.find("\"address_hint\"") != std::string::npos, accepted);
		CHECK(tvAcceptsPlaintext(json));
	}
}

ORBISLINK_TEST(payload_rules_follow_the_vectors)
{
	for(const StrictJson &v : section("payloads").items)
		CHECK_EQ(tvAcceptsPlaintext(text(hex(str(v, "text_hex")))), v.member("accept")->boolean);
}

ORBISLINK_TEST(account_id_and_offer_rules)
{
	const StrictJson &example = *vectors().member("account_id_example");
	CHECK(accountIdCanonical(str(example, "base64")));
	CHECK(accountIdCanonical(str(example, "wrong_base64_if_big_endian"))); // canonical, but another account
	StoredRegistration reg;
	Settings settings;
	registrationFor(str(section("success").items[0], "payload"), &reg, &settings);
	CHECK(canOffer(reg));
	StoredRegistration noAccount = reg;
	noAccount.accountId.clear();
	CHECK(!canOffer(noAccount));
	StoredRegistration noTarget = reg;
	noTarget.target = 0;
	CHECK(!canOffer(noTarget));
	StoredRegistration longKey = reg;
	longKey.registKey = std::string(17, 'a');
	CHECK(!canOffer(longKey));
	// No account label: "PSN account".
	settings.accounts.clear();
	std::string json;
	CHECK(buildPayload(reg, settings, false, &json));
	CHECK(json.find("\"account\":{\"name\":\"PSN account\"") != std::string::npos);
}

ORBISLINK_TEST(passcode_precedence)
{
	StoredRegistration reg;
	Settings settings;
	registrationFor(str(section("success").items[0], "payload"), &reg, &settings);
	CHECK_EQ(passcodeFor(reg, settings), std::string()); // only an 8-digit pairing PIN
	settings.accounts[0].remotePlayPin = "1234";
	CHECK_EQ(passcodeFor(reg, settings), std::string("1234"));
	settings.consoles[0].remotePlayPin = "0472";
	CHECK_EQ(passcodeFor(reg, settings), std::string("0472"));
	std::string json;
	CHECK(buildPayload(reg, settings, false, &json));
	CHECK(json.find("passcode") == std::string::npos); // not ticked
	CHECK(buildPayload(reg, settings, true, &json));
	CHECK(json.find("\"passcode\":\"0472\"}") != std::string::npos);
}

ORBISLINK_TEST(success_vectors_byte_for_byte)
{
	for(const StrictJson &v : section("success").items)
	{
		auto key = fixedKey(str(v, "pc_private_key"));
		CHECK_EQ(toHex(key->publicKey()), str(v, "pc_public_key"));
		CHECK(peerPublicKeyValid(hex(str(v, "tv_public_key"))));
		Bytes in = hex(str(v, "tv_commit"));
		for(const char *f : { "tv_reveal", "tv_result" })
		{
			const Bytes b = hex(str(v, f));
			in.insert(in.end(), b.begin(), b.end());
		}
		BufferSource source(in);
		PcSession session(std::move(key), fixedNonce(str(v, "pc_nonce")), str(v, "pc_name"));

		Received r = readFrame(source, kTvCommit);
		CHECK(r.kind == Received::Kind::Frame);
		CHECK(session.onCommit(r).ok);
		CHECK_EQ(toHex(session.hello()), str(v, "pc_hello"));
		r = readFrame(source, kTvReveal);
		CHECK(session.onReveal(r).ok);
		const SessionKeys &k = session.keys();
		CHECK_EQ(toHex(k.th), str(v, "th"));
		// Z and PRK are wiped once the keys are expanded: recomputed here.
		CHECK(k.z.empty());
		CHECK(k.prk.empty());
		Bytes z;
		CHECK(fixedKey(str(v, "pc_private_key"))->sharedSecret(hex(str(v, "tv_public_key")), &z));
		CHECK_EQ(toHex(z), str(v, "z"));
		CHECK_EQ(toHex(hkdfExtract(k.th, z)), str(v, "prk"));
		CHECK_EQ(toHex(k.kPc), str(v, "k_pc"));
		CHECK_EQ(toHex(k.kTv), str(v, "k_tv"));
		CHECK_EQ(toHex(k.sas8), str(v, "sas8"));
		CHECK_EQ(toHex(k.conf8), str(v, "conf8"));
		CHECK_EQ(k.sas, str(v, "sas"));
		CHECK_EQ(k.conf, str(v, "conf"));
		if(const StrictJson *pitfalls = v.member("pitfalls"))
		{
			CHECK_EQ(toHex(hkdfExtract(z, k.th)), str(*pitfalls, "prk_if_salt_and_ikm_swapped"));
			CHECK(k.sas != str(*pitfalls, "sas_if_sas8_read_little_endian"));
		}

		// Nothing about the TV before the SAS matched.
		CHECK_EQ(session.tvName(), std::string());
		CHECK_EQ(session.confirmationCode(), std::string());
		const auto &typed = v.member("pc_typed_codes")->items;
		const auto &verdicts = v.member("pc_code_verdicts")->items;
		for(size_t i = 0; i < typed.size(); ++i)
		{
			const PcSession::Entry e = session.enterCode(typed[i].text);
			const char *name = e == PcSession::Entry::Match ? "match"
				: e == PcSession::Entry::Malformed           ? "malformed"
															 : "wrong";
			CHECK_EQ(std::string(name), verdicts[i].text);
		}
		CHECK(session.matched());
		CHECK_EQ(session.tvName(), str(v, "tv_name"));
		CHECK_EQ(session.confirmationCode(), str(v, "conf"));

		const std::string payload = text(hex(str(v, "payload_hex")));
		CHECK_EQ(payload, str(v, "payload"));
		CHECK_EQ(static_cast<int64_t>(kPaddedPayloadSize - payload.size()), v.member("padding_spaces")->integer);
		if(str(v, "name") != "unknown-members-declined") // members the builder never writes
		{
			StoredRegistration reg;
			Settings settings;
			registrationFor(payload, &reg, &settings);
			std::string built;
			CHECK(buildPayload(reg, settings, payload.find("passcode") != std::string::npos, &built));
			CHECK_EQ(built, payload);
		}
		CHECK(tvAcceptsPlaintext(payload));
		Bytes sealed;
		CHECK(session.seal(payload, &sealed));
		CHECK_EQ(toHex(sealed), str(v, "pc_sealed"));
		CHECK(!session.seal(payload, &sealed)); // once only

		r = readFrame(source, kTvResult);
		uint8_t status = 0;
		CHECK(session.onResult(r, &status).ok);
		CHECK_EQ(static_cast<int64_t>(status), v.member("status")->integer);
	}
}

ORBISLINK_TEST(pc_negative_vectors)
{
	int count = 0;
	for(const StrictJson &v : section("negative").items)
	{
		if(str(v, "receiver") != "pc")
		{
			// The TV-side vectors with a bad PC key: the same key check.
			if(str(v, "error") == "invalid_public_key")
				CHECK(!peerPublicKeyValid(hex(str(v, "pc_public_key"))));
			continue;
		}
		++count;
		Bytes in;
		for(const StrictJson &f : v.member("frames_in")->items)
		{
			const Bytes b = hex(f.text);
			in.insert(in.end(), b.begin(), b.end());
		}
		BufferSource source(in);
		PcSession session(fixedKey(str(v, "pc_private_key")), fixedNonce(str(v, "pc_nonce")), str(v, "pc_name"));
		std::string failAt, error, abortSent;
		const uint8_t expected[] = { kTvCommit, kTvReveal };
		for(int i = 0; i < 2 && failAt.empty(); ++i)
		{
			const Received r = readFrame(source, expected[i]);
			PcSession::Step step;
			if(r.kind == Received::Kind::Frame)
				step = i == 0 ? session.onCommit(r) : session.onReveal(r);
			else if(r.kind == Received::Kind::PeerAborted)
				error = "peer_aborted";
			else if(r.kind == Received::Kind::AbortMalformed)
				error = "abort_malformed";
			else
				step = { false, r.reason };
			if(!step.ok)
			{
				error = abortName(static_cast<uint8_t>(step.reason));
				abortSent = toHex(abortFrame(step.reason));
			}
			if(!error.empty())
				failAt = std::to_string(i);
		}
		if(failAt.empty())
		{
			for(const StrictJson &code : v.member("typed_codes")->items)
				if(session.enterCode(code.text) == PcSession::Entry::WrongThird)
				{
					failAt = "code_entry";
					error = "wrong_code";
					abortSent = toHex(abortFrame(Abort::WrongCode));
				}
		}
		const StrictJson *fail = v.member("fail_at");
		const std::string wantFail = fail->type == StrictJson::Type::String ? fail->text : std::to_string(fail->integer);
		CHECK_EQ(failAt, wantFail);
		CHECK_EQ(error, str(v, "error"));
		CHECK_EQ(abortSent, str(v, "abort_sent"));
		CHECK(!session.matched());
	}
	CHECK_EQ(count, 14);
}

ORBISLINK_TEST(tv_address_entry)
{
	std::string host;
	uint16_t port = 0;
	CHECK(parseTvAddress("192.0.2.20", &host, &port));
	CHECK_EQ(host, std::string("192.0.2.20"));
	CHECK_EQ(port, 7721);
	CHECK(parseTvAddress(" 192.0.2.20:7722 ", &host, &port));
	CHECK_EQ(port, 7722);
	CHECK(parseTvAddress("[2001:db8::20]:7723", &host, &port));
	CHECK_EQ(host, std::string("2001:db8::20"));
	CHECK_EQ(port, 7723);
	CHECK(parseTvAddress("2001:db8::20", &host, &port));
	CHECK_EQ(port, 7721);
	CHECK(!parseTvAddress("192.0.2.20:0", &host, &port));
	CHECK(!parseTvAddress("192.0.2.20:65536", &host, &port));
	CHECK(!parseTvAddress("[192.0.2.20]:7721", &host, &port));
	CHECK(!parseTvAddress("tv.example", &host, &port));
	CHECK(!parseTvAddress("", &host, &port));
}

ORBISLINK_TEST(announcement_listener_lists_each_tv_once)
{
	AnnouncementListener listener;
	CHECK(listener.start(0));
	initSocketsOnce();
	const socket_t sock = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	struct sockaddr_in to {};
	to.sin_family = AF_INET;
	to.sin_port = htons(listener.port());
	to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	auto send = [&](const std::string &d) {
		::sendto(sock, d.data(), static_cast<int>(d.size()), 0, reinterpret_cast<const sockaddr *>(&to), sizeof to);
	};
	const std::string good = str(*vectors().member("announcement"), "text");
	send(good);
	send(good);
	send("{\"oltr\":2,\"name\":\"Other TV\",\"port\":7721}");
	send("{\"oltr\":1,\"name\":\"Other TV\",\"port\":7724}");
	std::this_thread::sleep_for(std::chrono::milliseconds(400));
	auto tvs = listener.current();
	CHECK_EQ(tvs.size(), size_t(2));
	CHECK_EQ(tvs[0].address, std::string("127.0.0.1"));
	CHECK_EQ(tvs[0].port, 7721);
	CHECK_EQ(tvs[0].name, std::string("Living Room TV"));
	std::this_thread::sleep_for(std::chrono::milliseconds(3200));
	CHECK(listener.current().empty()); // not heard for 3 s

	// Spoofed announcements from many sources do not grow the list without bound.
	for(int i = 0; i < 40; ++i)
		send("{\"oltr\":1,\"name\":\"TV\",\"port\":" + std::to_string(7730 + i) + "}");
	std::this_thread::sleep_for(std::chrono::milliseconds(400));
	tvs = listener.current();
	CHECK_EQ(tvs.size(), AnnouncementListener::kMaxTvs);
	CHECK_EQ(tvs.front().port, 7730); // the first ones heard stay
	closeSocketHandle(sock);
	listener.stop();
}

ORBISLINK_TEST(connecting_sees_a_cancel)
{
	initSocketsOnce();
	std::atomic<bool> cancel { true };
	// Cancelled before: nothing is tried, even where something listens.
	const socket_t listener = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	struct sockaddr_in addr {};
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	CHECK(::bind(listener, reinterpret_cast<const sockaddr *>(&addr), sizeof addr) == 0);
	CHECK(::listen(listener, 0) == 0);
	socklen_t length = sizeof addr;
	::getsockname(listener, reinterpret_cast<sockaddr *>(&addr), &length);
	const uint16_t port = ntohs(addr.sin_port);
	CHECK(connectTcp("127.0.0.1", port, 2000, &cancel) == ORBISLINK_INVALID_SOCKET);

	// Cancelled while waiting: given up at once, not after the 10 s limit.
	// The listener's queue is filled first so that a further connect waits
	// (Linux drops the SYN); where it does not wait, it connects at once.
	std::vector<socket_t> filling;
	for(int i = 0; i < 4; ++i)
		filling.push_back(connectTcp("127.0.0.1", port, 300));
	cancel = false;
	std::thread canceller([&cancel] {
		std::this_thread::sleep_for(std::chrono::milliseconds(200));
		cancel = true;
	});
	const auto started = std::chrono::steady_clock::now();
	const socket_t sock = connectTcp("127.0.0.1", port, 10000, &cancel);
	CHECK(std::chrono::steady_clock::now() - started < std::chrono::seconds(2));
	canceller.join();
	if(sock != ORBISLINK_INVALID_SOCKET)
		closeSocketHandle(sock);
	for(socket_t s : filling)
		if(s != ORBISLINK_INVALID_SOCKET)
			closeSocketHandle(s);
	closeSocketHandle(listener);
}

// ---- Over TCP, against a TV test double -------------------------------------

namespace {

bool recvAll(socket_t sock, Bytes *out, size_t size)
{
	out->assign(size, 0);
	size_t got = 0;
	while(got < size)
	{
		const auto n = ::recv(sock, reinterpret_cast<char *>(out->data() + got), static_cast<int>(size - got), 0);
		if(n <= 0)
			return false;
		got += static_cast<size_t>(n);
	}
	return true;
}

void sendBytes(socket_t sock, const Bytes &b) { ::send(sock, reinterpret_cast<const char *>(b.data()), static_cast<int>(b.size()), 0); }

// A minimal receiver from the vector's fixed TV key and nonce: it computes
// its own frames and keys, opens PC_SEALED and answers with `status`.
struct TvDouble
{
	enum class Mode
	{
		Full,          // answer with the vector's status
		CloseAtOnce,   // accept and close before TV_COMMIT (busy)
		ExpectAbort,   // after TV_REVEAL, read the PC's ABORT
		NoResult,      // read PC_SEALED, never answer, read the PC's ABORT
		AbortAfterReveal, // send ABORT cancelled after TV_REVEAL
		PartialAfterReveal, // send the first header byte of an ABORT after TV_REVEAL, then answer as Full
	};

	const StrictJson &v;
	Mode mode;
	socket_t listener = ORBISLINK_INVALID_SOCKET;
	uint16_t port = 0;
	std::thread thread;
	// What it saw.
	bool helloMatched = false;
	bool commitMatched = false;
	bool resultMatched = false;
	std::string payload;
	Bytes abortReceived;

	TvDouble(const StrictJson &vector, Mode m) : v(vector), mode(m)
	{
		initSocketsOnce();
		listener = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
		struct sockaddr_in addr {};
		addr.sin_family = AF_INET;
		addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		::bind(listener, reinterpret_cast<sockaddr *>(&addr), sizeof addr);
		::listen(listener, 1);
		socklen_t len = sizeof addr;
		::getsockname(listener, reinterpret_cast<sockaddr *>(&addr), &len);
		port = ntohs(addr.sin_port);
		thread = std::thread([this] { serve(); });
	}
	~TvDouble()
	{
		if(thread.joinable())
			thread.join();
		closeSocketHandle(listener);
	}

	void serve()
	{
		const socket_t sock = ::accept(listener, nullptr, nullptr);
		if(sock == ORBISLINK_INVALID_SOCKET)
			return;
		if(mode == Mode::CloseAtOnce)
			return closeSocketHandle(sock);
		KeyPair tv;
		tv.fromPrivateScalar(hex(str(v, "tv_private_key")));
		const Bytes nonce = hex(str(v, "tv_nonce"));
		const Bytes label = { 'O', 'L', 'T', 'R', '1', ' ', 'c', 'o', 'm', 'm', 'i', 't' };
		const Bytes commit = sha256({ &label, &tv.publicKey(), &nonce });
		const std::string name = str(v, "tv_name");
		Bytes body = { 'O', 'L', 'T', 'R', 0x01 };
		body.insert(body.end(), commit.begin(), commit.end());
		body.push_back(static_cast<uint8_t>(name.size()));
		body.insert(body.end(), name.begin(), name.end());
		const Bytes f1 = makeFrame(kTvCommit, body);
		commitMatched = toHex(f1) == str(v, "tv_commit");
		sendBytes(sock, f1);

		Bytes f2;
		const std::string pcName = str(v, "pc_name");
		if(!recvAll(sock, &f2, 3 + 65 + 32 + 1 + pcName.size()))
			return closeSocketHandle(sock);
		helloMatched = toHex(f2) == str(v, "pc_hello");
		Bytes revealBody = tv.publicKey();
		revealBody.insert(revealBody.end(), nonce.begin(), nonce.end());
		const Bytes f3 = makeFrame(kTvReveal, revealBody);
		sendBytes(sock, f3);
		if(mode == Mode::PartialAfterReveal)
			sendBytes(sock, { kAbort });
		if(mode == Mode::AbortAfterReveal)
		{
			sendBytes(sock, abortFrame(Abort::Cancelled));
			Bytes rest;
			if(recvAll(sock, &rest, 1)) // the PC must close without answering
				abortReceived = rest;
			return closeSocketHandle(sock);
		}
		if(mode == Mode::ExpectAbort)
		{
			recvAll(sock, &abortReceived, 4);
			return closeSocketHandle(sock);
		}
		SessionKeys keys;
		const Bytes pcPub(f2.begin() + 3, f2.begin() + 68);
		deriveSessionKeys(tv, pcPub, f1, f2, f3, &keys);
		Bytes f4;
		if(!recvAll(sock, &f4, 3 + 2064))
			return closeSocketHandle(sock);
		Bytes aad = keys.th;
		aad.push_back(kPcSealed);
		Bytes plain;
		if(openGcm(keys.kPc, aad, Bytes(f4.begin() + 3, f4.end()), &plain))
		{
			payload = text(plain);
			while(!payload.empty() && payload.back() == ' ')
				payload.pop_back();
		}
		if(mode == Mode::NoResult)
		{
			recvAll(sock, &abortReceived, 4);
			return closeSocketHandle(sock);
		}
		Bytes resultAad = keys.th;
		resultAad.push_back(kTvResult);
		Bytes sealed;
		sealGcm(keys.kTv, resultAad, { static_cast<uint8_t>(v.member("status")->integer) }, &sealed);
		const Bytes f5 = makeFrame(kTvResult, sealed);
		resultMatched = toHex(f5) == str(v, "tv_result");
		sendBytes(sock, f5);
		closeSocketHandle(sock);
	}
};

struct PcRun
{
	TransferClient::Result result;
	std::vector<std::pair<PcSession::Entry, int>> rejected;
	std::string tvName, conf;
	bool codeNeeded = false;
};

// Runs the PC session against `tv`, typing `codes` once asked (or cancelling).
PcRun runPc(TvDouble &tv, const StrictJson &v, std::vector<std::string> codes, bool cancel = false,
	TransferLimits limits = TransferLimits(), int codeDelayMs = 0)
{
	PcRun run;
	TransferClient client;
	TransferClient *c = &client;
	std::thread typist;
	TransferClient::Events events;
	events.codeNeeded = [&run, &typist, c, codes, cancel, codeDelayMs] {
		run.codeNeeded = true;
		if(cancel)
			c->cancel();
		// Typed later, as a person would: after what the TV sent meanwhile.
		typist = std::thread([c, codes, codeDelayMs] {
			std::this_thread::sleep_for(std::chrono::milliseconds(codeDelayMs));
			for(const std::string &code : codes)
				c->submitCode(code);
		});
	};
	events.codeRejected = [&run](PcSession::Entry e, int left) { run.rejected.push_back({ e, left }); };
	events.confirming = [&run](const std::string &name, const std::string &conf) {
		run.tvName = name;
		run.conf = conf;
	};
	events.finished = [&run](const TransferClient::Result &r) { run.result = r; };
	const std::string payload = text(hex(str(v, "payload_hex")));
	auto key = fixedKey(str(v, "pc_private_key"));
	const auto nonce = fixedNonce(str(v, "pc_nonce"));
	client.start("127.0.0.1", tv.port, str(v, "pc_name"), [payload](std::string *json) {
		*json = payload;
		return true;
	}, events, limits, std::move(key), &nonce);
	client.wait();
	if(typist.joinable())
		typist.join();
	return run;
}

} // namespace

ORBISLINK_TEST(loopback_sessions_against_a_tv_double)
{
	for(const StrictJson &v : section("success").items)
	{
		TvDouble tv(v, TvDouble::Mode::Full);
		std::vector<std::string> codes;
		for(const StrictJson &c : v.member("pc_typed_codes")->items)
			codes.push_back(c.text);
		const PcRun run = runPc(tv, v, codes);
		tv.thread.join();
		CHECK(tv.commitMatched);
		CHECK(tv.helloMatched);
		CHECK(tv.resultMatched);
		CHECK_EQ(tv.payload, str(v, "payload"));
		CHECK_EQ(run.tvName, str(v, "tv_name"));
		CHECK_EQ(run.conf, str(v, "conf"));
		const bool saved = v.member("status")->integer == 1;
		CHECK(run.result.outcome == (saved ? TransferClient::Outcome::Saved : TransferClient::Outcome::Declined));
		// The rejected entries before the match: wrong (2 tries left), then malformed.
		if(str(v, "name") == "wrong-confirm-code-declined")
		{
			CHECK_EQ(run.rejected.size(), size_t(2));
			CHECK(run.rejected[0].first == PcSession::Entry::Wrong && run.rejected[0].second == 2);
			CHECK(run.rejected[1].first == PcSession::Entry::Malformed && run.rejected[1].second == 2);
		}
	}
}

ORBISLINK_TEST(loopback_failures)
{
	const StrictJson &v = section("success").items[0];
	{
		// Three wrong codes: ABORT wrong_code, and no tv_name or conf shown.
		TvDouble tv(v, TvDouble::Mode::ExpectAbort);
		const PcRun run = runPc(tv, v, { "000001", "000002", "000003" });
		tv.thread.join();
		CHECK(run.result.outcome == TransferClient::Outcome::WrongCodeThrice);
		CHECK_EQ(toHex(tv.abortReceived), std::string("7f000107"));
		CHECK_EQ(run.tvName, std::string());
		CHECK_EQ(run.conf, std::string());
	}
	{
		// Cancelled while the code is asked: ABORT cancelled.
		TvDouble tv(v, TvDouble::Mode::ExpectAbort);
		const PcRun run = runPc(tv, v, {}, true);
		tv.thread.join();
		CHECK(run.result.outcome == TransferClient::Outcome::Cancelled);
		CHECK_EQ(toHex(tv.abortReceived), std::string("7f000101"));
	}
	{
		// No code within the session limit: ABORT timeout.
		TvDouble tv(v, TvDouble::Mode::ExpectAbort);
		TransferLimits limits;
		limits.sessionMs = 300;
		const PcRun run = runPc(tv, v, {}, false, limits);
		tv.thread.join();
		CHECK(run.result.outcome == TransferClient::Outcome::Aborted);
		CHECK(run.result.reason == Abort::Timeout);
		CHECK_EQ(toHex(tv.abortReceived), std::string("7f000102"));
	}
	{
		// PC_SEALED sent, no answer: "no valid answer", ABORT timeout.
		TvDouble tv(v, TvDouble::Mode::NoResult);
		TransferLimits limits;
		limits.resultMs = 300;
		const PcRun run = runPc(tv, v, { "969544" }, false, limits);
		tv.thread.join();
		CHECK(run.result.outcome == TransferClient::Outcome::NoValidAnswer);
		CHECK_EQ(tv.payload, str(v, "payload"));
		CHECK_EQ(toHex(tv.abortReceived), std::string("7f000102"));
	}
	{
		// The TV aborts while the code is asked: closed, nothing sent back.
		TvDouble tv(v, TvDouble::Mode::AbortAfterReveal);
		const PcRun run = runPc(tv, v, {});
		tv.thread.join();
		CHECK(run.result.outcome == TransferClient::Outcome::PeerAborted);
		CHECK_EQ(run.result.peerReason, 0x01);
		CHECK(tv.abortReceived.empty());
	}
	{
		// Part of a frame arrives while the code is asked: the code still
		// counts at once (not after the session limit), and the PC goes on.
		// The frame then completes as an ABORT that cannot prove the outcome.
		TvDouble tv(v, TvDouble::Mode::PartialAfterReveal);
		TransferLimits limits;
		limits.sessionMs = 5000;
		const auto started = std::chrono::steady_clock::now();
		const PcRun run = runPc(tv, v, { "969 544" }, false, limits, 300);
		tv.thread.join();
		CHECK(std::chrono::steady_clock::now() - started < std::chrono::seconds(4));
		CHECK_EQ(run.conf, str(v, "conf"));
		CHECK_EQ(tv.payload, str(v, "payload"));
		CHECK(run.result.outcome == TransferClient::Outcome::NoValidAnswer);
	}
	{
		// Busy TV: closed before TV_COMMIT.
		TvDouble tv(v, TvDouble::Mode::CloseAtOnce);
		const PcRun run = runPc(tv, v, {});
		tv.thread.join();
		CHECK(run.result.outcome == TransferClient::Outcome::NotAccepted);
	}
}

TEST_MAIN()
