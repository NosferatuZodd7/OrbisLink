// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// orbislink-transfer/1, cryptography (spec section 5) on OpenSSL's EVP
// interfaces: P-256 ECDH, SHA-256, HKDF-SHA256 and AES-256-GCM.

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace orbislink::transfer {

using Bytes = std::vector<uint8_t>;

// Overwrites with zeros in a way the compiler cannot remove (OPENSSL_cleanse).
void wipe(void *data, size_t size);
void wipe(Bytes &data);
void wipe(std::string &text);

// A fresh 32-byte nonce from the system's secure generator; false (and
// nothing usable) when the generator fails (spec 5.2).
bool randomNonce(std::array<uint8_t, 32> *out);

// An ephemeral P-256 key pair.
class KeyPair
{
public:
	KeyPair();
	~KeyPair();
	KeyPair(const KeyPair &) = delete;
	KeyPair &operator=(const KeyPair &) = delete;

	// A fresh pair; false when the generator fails.
	bool generate();
	// The pair of a fixed scalar (32 bytes, big-endian): for the test vectors only.
	bool fromPrivateScalar(const Bytes &scalar);
	// 0x04 || x || y.
	const Bytes &publicKey() const { return public_; }
	// ECDH with a peer key that passed peerPublicKeyValid: the 32-byte x-coordinate.
	bool sharedSecret(const Bytes &peerPublic, Bytes *z) const;

private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
	Bytes public_;
};

// Spec 5.2: 65 bytes, 0x04, x < p, y < p, and on the curve.
bool peerPublicKeyValid(const Bytes &key);

Bytes sha256(const std::vector<const Bytes *> &parts);
Bytes hkdfExtract(const Bytes &salt, const Bytes &ikm);
Bytes hkdfExpand(const Bytes &prk, const std::string &info, size_t length);

// AES-256-GCM with a 12-byte zero IV: ciphertext || 16-byte tag.
bool sealGcm(const Bytes &key, const Bytes &aad, const Bytes &plain, Bytes *out);
// False, with nothing in `plain`, when the tag does not verify.
bool openGcm(const Bytes &key, const Bytes &aad, const Bytes &sealed, Bytes *plain);

// Spec 5.4.
struct SessionKeys
{
	// z and prk are wiped by deriveSessionKeys once the keys are expanded.
	Bytes th, z, prk, kPc, kTv, sas8, conf8;
	std::string sas;  // 6 ASCII digits
	std::string conf; // 4 ASCII digits

	void wipeAll();
};

bool deriveSessionKeys(const KeyPair &own, const Bytes &peerPublic, const Bytes &frame1, const Bytes &frame2,
	const Bytes &frame3, SessionKeys *out);

// Constant-time comparison of two equal-length byte strings.
bool constantTimeEqual(const std::string &a, const std::string &b);
bool constantTimeEqual(const Bytes &a, const Bytes &b);

} // namespace orbislink::transfer
