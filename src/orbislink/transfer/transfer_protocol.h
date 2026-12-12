// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// orbislink-transfer/1 (NOVA-SDK docs/REGISTRATION_TRANSFER.md), the PC side:
// frames (spec 4), the sender's session (spec 5, 6.2) and the codes the user
// types (spec 5.6). No sockets and no Qt here: transfer_client.h runs a
// session over the network.
//
// Nothing from a session is logged (spec 9): no keys, codes, frames, names
// or addresses.

#include "orbislink/transfer/transfer_crypto.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>

namespace orbislink::transfer {

constexpr uint16_t kAnnouncePort = 7720;
constexpr uint16_t kDefaultTvPort = 7721;
constexpr size_t kMaxFrameBody = 4096;
constexpr size_t kPaddedPayloadSize = 2048;

enum FrameType : uint8_t
{
	kTvCommit = 0x01,
	kPcHello = 0x02,
	kTvReveal = 0x03,
	kPcSealed = 0x04,
	kTvResult = 0x05,
	kAbort = 0x7F,
};

// Spec 4.3.
enum class Abort : uint8_t
{
	Unspecified = 0x00,
	Cancelled = 0x01,
	Timeout = 0x02,
	Protocol = 0x03,
	UnsupportedVersion = 0x04,
	CommitmentMismatch = 0x05,
	InvalidPublicKey = 0x06,
	WrongCode = 0x07,
	DecryptionFailed = 0x08,
	InvalidPayload = 0x09,
	StorageFailed = 0x0A,
};

// The spec's name of a reason ("wrong_code"); an unknown one is "unspecified".
const char *abortName(uint8_t reason);

constexpr uint8_t kStatusSaved = 0x01;
constexpr uint8_t kStatusDeclined = 0x02;

Bytes makeFrame(uint8_t type, const Bytes &body);
Bytes abortFrame(Abort reason);

// Where frames are read from: a socket (transfer_client.cpp) or a buffer.
class ByteSource
{
public:
	enum class Status
	{
		Ok,
		Closed, // the connection ended (or failed)
		Timeout,
		Cancelled,
	};
	virtual ~ByteSource() = default;
	// Exactly `size` bytes into `out`, or why not.
	virtual Status read(uint8_t *out, size_t size) = 0;
};

// The bytes of frames received in one go; the connection ends after them.
class BufferSource : public ByteSource
{
public:
	explicit BufferSource(Bytes data) : data_(std::move(data)) {}
	Status read(uint8_t *out, size_t size) override;

private:
	Bytes data_;
	size_t at_ = 0;
};

// One received frame, after spec 4.2 steps 1-5.
struct Received
{
	enum class Kind
	{
		Frame,          // the type expected: `frame` and `body`
		Fail,           // close, after ABORT `reason`
		PeerAborted,    // a valid ABORT arrived (its reason in `peerReason`): close, send nothing
		AbortMalformed, // an ABORT with len other than 1: close, send nothing
		Cancelled,      // the user cancelled while it waited: ABORT cancelled
	};
	Kind kind = Kind::Fail;
	Abort reason = Abort::Unspecified;
	uint8_t peerReason = 0;
	Bytes frame; // complete: header included, byte for byte
	Bytes body;
};

Received readFrame(ByteSource &source, uint8_t expected);

// Spec 5.6.
enum class CodeVerdict
{
	Match,
	Wrong,
	Malformed, // not compared, not counted
};
CodeVerdict codeVerdict(const std::string &typed, const std::string &expected);

// The sender's session (spec 6.2), one per connection and per typed code.
class PcSession
{
public:
	struct Step
	{
		bool ok = true;
		Abort reason = Abort::Unspecified; // when !ok: the ABORT to send before closing
	};

	// `pcName` must pass deviceNameOk; `key` and `nonce` are fresh (fixed
	// only in the tests).
	PcSession(std::unique_ptr<KeyPair> key, const std::array<uint8_t, 32> &nonce, const std::string &pcName);
	~PcSession();
	PcSession(const PcSession &) = delete;
	PcSession &operator=(const PcSession &) = delete;

	// TV_COMMIT (a Received frame): checks it and makes PC_HELLO.
	Step onCommit(const Received &commit);
	const Bytes &hello() const { return hello_; }
	// TV_REVEAL: opens the commitment, checks tv_pub and derives the keys.
	Step onReveal(const Received &reveal);

	// The code the user typed. The third wrong one ends the session (ABORT
	// wrong_code); before a match nothing is sent.
	enum class Entry
	{
		Match,
		Wrong,
		Malformed,
		WrongThird,
	};
	Entry enterCode(const std::string &typed);
	int wrongTries() const { return wrong_; }
	bool matched() const { return matched_; }

	// PC_SEALED for the payload's JSON text (padded here to 2048 bytes), only
	// after a match and only once; the plaintext and k_pc are wiped.
	bool seal(const std::string &payloadJson, Bytes *frame);
	// After a match only: the confirmation code and the TV's name (checked by the SAS).
	std::string confirmationCode() const;
	std::string tvName() const;

	// TV_RESULT: the status (saved or declined) in `status`.
	Step onResult(const Received &result, uint8_t *status);

	// Every secret of the session, overwritten (also done on destruction).
	void wipeSecrets();

	// For the test vectors.
	const SessionKeys &keys() const { return keys_; }

private:
	std::unique_ptr<KeyPair> key_;
	Bytes nonce_;
	std::string pcName_;
	Bytes commit_;
	std::string tvName_;
	Bytes frame1_, hello_;
	SessionKeys keys_;
	bool revealed_ = false;
	bool matched_ = false;
	bool sealed_ = false;
	int wrong_ = 0;
};

} // namespace orbislink::transfer
