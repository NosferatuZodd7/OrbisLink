// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/transfer/transfer_protocol.h"

#include "orbislink/transfer/transfer_names.h"

#include <cstring>

namespace orbislink::transfer {

namespace {

const uint8_t kMagic[4] = { 'O', 'L', 'T', 'R' };

PcSession::Step fail(Abort reason) { return { false, reason }; }

} // namespace

const char *abortName(uint8_t reason)
{
	switch(reason)
	{
		case 0x01: return "cancelled";
		case 0x02: return "timeout";
		case 0x03: return "protocol";
		case 0x04: return "unsupported_version";
		case 0x05: return "commitment_mismatch";
		case 0x06: return "invalid_public_key";
		case 0x07: return "wrong_code";
		case 0x08: return "decryption_failed";
		case 0x09: return "invalid_payload";
		case 0x0A: return "storage_failed";
		default: return "unspecified";
	}
}

Bytes makeFrame(uint8_t type, const Bytes &body)
{
	Bytes out;
	out.reserve(body.size() + 3);
	out.push_back(type);
	out.push_back(static_cast<uint8_t>(body.size() >> 8));
	out.push_back(static_cast<uint8_t>(body.size() & 0xFF));
	out.insert(out.end(), body.begin(), body.end());
	return out;
}

Bytes abortFrame(Abort reason) { return makeFrame(kAbort, { static_cast<uint8_t>(reason) }); }

ByteSource::Status BufferSource::read(uint8_t *out, size_t size)
{
	if(data_.size() - at_ < size)
	{
		at_ = data_.size();
		return Status::Closed;
	}
	std::memcpy(out, data_.data() + at_, size);
	at_ += size;
	return Status::Ok;
}

Received readFrame(ByteSource &source, uint8_t expected)
{
	Received r;
	auto interrupted = [&r](ByteSource::Status status) {
		r.kind = status == ByteSource::Status::Cancelled ? Received::Kind::Cancelled : Received::Kind::Fail;
		r.reason = status == ByteSource::Status::Timeout ? Abort::Timeout
			: status == ByteSource::Status::Cancelled  ? Abort::Cancelled
													   : Abort::Protocol;
		return r;
	};
	uint8_t header[3];
	const ByteSource::Status got = source.read(header, sizeof header);
	if(got != ByteSource::Status::Ok)
		return interrupted(got); // closed inside the header: protocol
	const size_t length = (static_cast<size_t>(header[1]) << 8) | header[2];
	if(length > kMaxFrameBody)
	{
		r.reason = Abort::Protocol;
		return r;
	}
	if(header[0] == kAbort && length != 1)
	{
		r.kind = Received::Kind::AbortMalformed;
		return r;
	}
	if(header[0] != kAbort && header[0] != expected)
	{
		r.reason = Abort::Protocol;
		return r;
	}
	r.body.assign(length, 0);
	if(length > 0)
	{
		const ByteSource::Status body = source.read(r.body.data(), length);
		if(body != ByteSource::Status::Ok)
		{
			r.body.clear();
			return interrupted(body);
		}
	}
	if(header[0] == kAbort)
	{
		r.kind = Received::Kind::PeerAborted;
		r.peerReason = r.body[0];
		return r;
	}
	r.kind = Received::Kind::Frame;
	r.frame.assign(header, header + 3);
	r.frame.insert(r.frame.end(), r.body.begin(), r.body.end());
	return r;
}

CodeVerdict codeVerdict(const std::string &typed, const std::string &expected)
{
	std::string digits;
	for(char c : typed)
		if(c != ' ')
			digits += c;
	bool wellFormed = digits.size() == expected.size();
	for(char c : digits)
		wellFormed = wellFormed && c >= '0' && c <= '9';
	CodeVerdict verdict = CodeVerdict::Malformed;
	if(wellFormed)
		verdict = constantTimeEqual(digits, expected) ? CodeVerdict::Match : CodeVerdict::Wrong;
	wipe(digits);
	return verdict;
}

PcSession::PcSession(std::unique_ptr<KeyPair> key, const std::array<uint8_t, 32> &nonce, const std::string &pcName)
	: key_(std::move(key)), nonce_(nonce.begin(), nonce.end()), pcName_(pcName)
{
}

PcSession::~PcSession() { wipeSecrets(); }

PcSession::Step PcSession::onCommit(const Received &commit)
{
	const Bytes &body = commit.body;
	if(body.size() < 5 || std::memcmp(body.data(), kMagic, 4) != 0)
		return fail(Abort::Protocol);
	if(body[4] != 0x01)
		return fail(Abort::UnsupportedVersion);
	if(body.size() < 39 || body[37] < 1 || body[37] > 96 || body.size() != 38u + body[37])
		return fail(Abort::Protocol);
	const std::string name(body.begin() + 38, body.end());
	if(!deviceNameOk(name))
		return fail(Abort::Protocol);
	tvName_ = name;
	commit_.assign(body.begin() + 5, body.begin() + 37);
	frame1_ = commit.frame;
	Bytes hello = key_->publicKey();
	hello.insert(hello.end(), nonce_.begin(), nonce_.end());
	hello.push_back(static_cast<uint8_t>(pcName_.size()));
	hello.insert(hello.end(), pcName_.begin(), pcName_.end());
	hello_ = makeFrame(kPcHello, hello);
	return {};
}

PcSession::Step PcSession::onReveal(const Received &reveal)
{
	const Bytes &body = reveal.body;
	if(body.size() != 97)
		return fail(Abort::Protocol);
	static const Bytes label = { 'O', 'L', 'T', 'R', '1', ' ', 'c', 'o', 'm', 'm', 'i', 't' };
	const Bytes tvPub(body.begin(), body.begin() + 65);
	const Bytes tvNonce(body.begin() + 65, body.end());
	const Bytes opened = sha256({ &label, &tvPub, &tvNonce });
	if(opened.size() != 32 || !constantTimeEqual(opened, commit_))
		return fail(Abort::CommitmentMismatch);
	if(!peerPublicKeyValid(tvPub))
		return fail(Abort::InvalidPublicKey);
	if(!deriveSessionKeys(*key_, tvPub, frame1_, hello_, reveal.frame, &keys_))
		return fail(Abort::Unspecified);
	key_.reset(); // the private key is not needed any more
	revealed_ = true;
	return {};
}

PcSession::Entry PcSession::enterCode(const std::string &typed)
{
	if(!revealed_ || matched_ || wrong_ >= 3)
		return Entry::Malformed;
	switch(codeVerdict(typed, keys_.sas))
	{
		case CodeVerdict::Match: matched_ = true; return Entry::Match;
		case CodeVerdict::Malformed: return Entry::Malformed;
		case CodeVerdict::Wrong: break;
	}
	return ++wrong_ >= 3 ? Entry::WrongThird : Entry::Wrong;
}

bool PcSession::seal(const std::string &payloadJson, Bytes *frame)
{
	if(!matched_ || sealed_ || payloadJson.size() > kPaddedPayloadSize)
		return false;
	Bytes plain;
	plain.reserve(kPaddedPayloadSize); // one buffer, wiped below: no stray copy of the plaintext
	plain.assign(payloadJson.begin(), payloadJson.end());
	plain.resize(kPaddedPayloadSize, ' ');
	Bytes aad = keys_.th;
	aad.push_back(kPcSealed);
	Bytes body;
	const bool ok = sealGcm(keys_.kPc, aad, plain, &body);
	wipe(plain);
	wipe(keys_.kPc); // one message per key (spec 5.5)
	keys_.kPc.clear();
	sealed_ = true;
	if(!ok)
		return false;
	*frame = makeFrame(kPcSealed, body);
	return true;
}

std::string PcSession::confirmationCode() const { return matched_ ? keys_.conf : std::string(); }

std::string PcSession::tvName() const { return matched_ ? tvName_ : std::string(); }

PcSession::Step PcSession::onResult(const Received &result, uint8_t *status)
{
	if(result.body.size() != 17)
		return fail(Abort::Protocol);
	Bytes aad = keys_.th;
	aad.push_back(kTvResult);
	Bytes plain;
	if(!openGcm(keys_.kTv, aad, result.body, &plain))
		return fail(Abort::DecryptionFailed);
	const uint8_t value = plain.empty() ? 0 : plain[0];
	wipe(plain);
	if(value != kStatusSaved && value != kStatusDeclined)
		return fail(Abort::Protocol);
	*status = value;
	return {};
}

void PcSession::wipeSecrets()
{
	keys_.wipeAll();
	key_.reset();
	wipe(nonce_);
}

} // namespace orbislink::transfer
