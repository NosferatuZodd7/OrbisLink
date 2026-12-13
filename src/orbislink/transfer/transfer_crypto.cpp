// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/transfer/transfer_crypto.h"

#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/ec.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/kdf.h>
#include <openssl/obj_mac.h>
#include <openssl/param_build.h>
#include <openssl/rand.h>

#include <cstring>

namespace orbislink::transfer {

namespace {

constexpr size_t kPublicSize = 65;

// An EC key from OSSL_PARAMs: a key pair (with `scalar`) or a public key.
EVP_PKEY *keyFromData(const Bytes &publicKey, const BIGNUM *scalar)
{
	EVP_PKEY *key = nullptr;
	OSSL_PARAM_BLD *build = OSSL_PARAM_BLD_new();
	OSSL_PARAM *params = nullptr;
	EVP_PKEY_CTX *ctx = nullptr;
	if(build && OSSL_PARAM_BLD_push_utf8_string(build, OSSL_PKEY_PARAM_GROUP_NAME, "prime256v1", 0)
		&& OSSL_PARAM_BLD_push_octet_string(build, OSSL_PKEY_PARAM_PUB_KEY, publicKey.data(), publicKey.size())
		&& (!scalar || OSSL_PARAM_BLD_push_BN(build, OSSL_PKEY_PARAM_PRIV_KEY, scalar)))
		params = OSSL_PARAM_BLD_to_param(build);
	if(params)
		ctx = EVP_PKEY_CTX_new_from_name(nullptr, "EC", nullptr);
	if(ctx && EVP_PKEY_fromdata_init(ctx) > 0)
	{
		if(EVP_PKEY_fromdata(ctx, &key, scalar ? EVP_PKEY_KEYPAIR : EVP_PKEY_PUBLIC_KEY, params) <= 0)
			key = nullptr;
	}
	EVP_PKEY_CTX_free(ctx);
	OSSL_PARAM_free(params); // holds a copy of the scalar when there is one
	OSSL_PARAM_BLD_free(build);
	ERR_clear_error();
	return key;
}

bool hkdf(int mode, const Bytes &key, const Bytes *salt, const std::string *info, uint8_t *out, size_t size)
{
	EVP_KDF *kdf = EVP_KDF_fetch(nullptr, "HKDF", nullptr);
	EVP_KDF_CTX *ctx = kdf ? EVP_KDF_CTX_new(kdf) : nullptr;
	bool ok = false;
	if(ctx)
	{
		OSSL_PARAM params[6];
		OSSL_PARAM *p = params;
		char digest[] = "SHA256";
		*p++ = OSSL_PARAM_construct_utf8_string(OSSL_KDF_PARAM_DIGEST, digest, 0);
		*p++ = OSSL_PARAM_construct_int(OSSL_KDF_PARAM_MODE, &mode);
		*p++ = OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_KEY, const_cast<uint8_t *>(key.data()), key.size());
		if(salt)
			*p++ = OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_SALT, const_cast<uint8_t *>(salt->data()),
				salt->size());
		if(info)
			*p++ = OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_INFO, const_cast<char *>(info->data()),
				info->size());
		*p = OSSL_PARAM_construct_end();
		ok = EVP_KDF_derive(ctx, out, size, params) > 0;
	}
	EVP_KDF_CTX_free(ctx);
	EVP_KDF_free(kdf);
	return ok;
}

uint64_t bigEndian64(const Bytes &b)
{
	uint64_t v = 0;
	for(size_t i = 0; i < 8 && i < b.size(); ++i)
		v = (v << 8) | b[i];
	return v;
}

std::string digits(uint64_t value, int width)
{
	std::string out(static_cast<size_t>(width), '0');
	for(int i = width - 1; i >= 0; --i)
	{
		out[static_cast<size_t>(i)] = static_cast<char>('0' + value % 10);
		value /= 10;
	}
	return out;
}

bool gcm(bool encrypt, const Bytes &key, const Bytes &aad, const uint8_t *in, size_t inSize, Bytes *out,
	const uint8_t *tag)
{
	static const unsigned char iv[12] = {};
	EVP_CIPHER *cipher = EVP_CIPHER_fetch(nullptr, "AES-256-GCM", nullptr);
	EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
	bool ok = false;
	int len = 0;
	out->assign(inSize + (encrypt ? 16 : 0), 0);
	if(cipher && ctx && key.size() == 32 && EVP_CipherInit_ex2(ctx, cipher, key.data(), iv, encrypt ? 1 : 0, nullptr)
		&& EVP_CipherUpdate(ctx, nullptr, &len, aad.data(), static_cast<int>(aad.size()))
		&& EVP_CipherUpdate(ctx, out->data(), &len, in, static_cast<int>(inSize)))
	{
		if(encrypt)
			ok = EVP_CipherFinal_ex(ctx, out->data() + len, &len) > 0
				&& EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, 16, out->data() + inSize) > 0;
		else
			ok = EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, 16, const_cast<uint8_t *>(tag)) > 0
				&& EVP_CipherFinal_ex(ctx, out->data() + len, &len) > 0;
	}
	EVP_CIPHER_CTX_free(ctx);
	EVP_CIPHER_free(cipher);
	ERR_clear_error();
	if(!ok)
	{
		wipe(*out);
		out->clear();
	}
	return ok;
}

} // namespace

void wipe(void *data, size_t size)
{
	if(data && size)
		OPENSSL_cleanse(data, size);
}

void wipe(Bytes &data) { wipe(data.data(), data.size()); }

void wipe(std::string &text) { wipe(text.data(), text.size()); }

bool randomNonce(std::array<uint8_t, 32> *out)
{
	if(RAND_bytes(out->data(), static_cast<int>(out->size())) == 1)
		return true;
	wipe(out->data(), out->size());
	return false;
}

struct KeyPair::Impl
{
	EVP_PKEY *key = nullptr;
	~Impl() { EVP_PKEY_free(key); }
};

KeyPair::KeyPair() : impl_(new Impl) {}

KeyPair::~KeyPair() = default;

bool KeyPair::generate()
{
	EVP_PKEY *key = EVP_PKEY_Q_keygen(nullptr, nullptr, "EC", "P-256");
	Bytes pub(kPublicSize);
	size_t size = 0;
	if(!key || EVP_PKEY_get_octet_string_param(key, OSSL_PKEY_PARAM_ENCODED_PUBLIC_KEY, pub.data(), pub.size(), &size) != 1
		|| size != kPublicSize || pub[0] != 0x04)
	{
		EVP_PKEY_free(key);
		ERR_clear_error();
		return false;
	}
	EVP_PKEY_free(impl_->key);
	impl_->key = key;
	public_ = pub;
	return true;
}

bool KeyPair::fromPrivateScalar(const Bytes &scalar)
{
	EC_GROUP *group = EC_GROUP_new_by_curve_name(NID_X9_62_prime256v1);
	BIGNUM *d = BN_bin2bn(scalar.data(), static_cast<int>(scalar.size()), nullptr);
	EC_POINT *q = group ? EC_POINT_new(group) : nullptr;
	Bytes pub(kPublicSize);
	EVP_PKEY *key = nullptr;
	if(group && d && q && EC_POINT_mul(group, q, d, nullptr, nullptr, nullptr)
		&& EC_POINT_point2oct(group, q, POINT_CONVERSION_UNCOMPRESSED, pub.data(), pub.size(), nullptr) == kPublicSize)
		key = keyFromData(pub, d);
	BN_clear_free(d);
	EC_POINT_free(q);
	EC_GROUP_free(group);
	ERR_clear_error();
	if(!key)
		return false;
	EVP_PKEY_free(impl_->key);
	impl_->key = key;
	public_ = pub;
	return true;
}

bool KeyPair::sharedSecret(const Bytes &peerPublic, Bytes *z) const
{
	if(!impl_->key || !peerPublicKeyValid(peerPublic))
		return false;
	EVP_PKEY *peer = keyFromData(peerPublic, nullptr);
	EVP_PKEY_CTX *ctx = peer ? EVP_PKEY_CTX_new_from_pkey(nullptr, impl_->key, nullptr) : nullptr;
	size_t size = 32;
	z->assign(32, 0);
	const bool ok = ctx && EVP_PKEY_derive_init(ctx) > 0 && EVP_PKEY_derive_set_peer_ex(ctx, peer, 1) > 0
		&& EVP_PKEY_derive(ctx, z->data(), &size) > 0 && size == 32;
	EVP_PKEY_CTX_free(ctx);
	EVP_PKEY_free(peer);
	ERR_clear_error();
	if(!ok)
	{
		wipe(*z);
		z->clear();
	}
	return ok;
}

bool peerPublicKeyValid(const Bytes &key)
{
	if(key.size() != kPublicSize || key[0] != 0x04)
		return false;
	EC_GROUP *group = EC_GROUP_new_by_curve_name(NID_X9_62_prime256v1);
	BIGNUM *x = BN_bin2bn(key.data() + 1, 32, nullptr);
	BIGNUM *y = BN_bin2bn(key.data() + 33, 32, nullptr);
	BIGNUM *p = BN_new();
	BIGNUM *a = BN_new();
	BIGNUM *b = BN_new();
	EC_POINT *point = group ? EC_POINT_new(group) : nullptr;
	bool ok = group && x && y && p && a && b && point && EC_GROUP_get_curve(group, p, a, b, nullptr)
		&& BN_cmp(x, p) < 0 && BN_cmp(y, p) < 0
		&& EC_POINT_set_affine_coordinates(group, point, x, y, nullptr) == 1
		&& EC_POINT_is_on_curve(group, point, nullptr) == 1;
	EC_POINT_free(point);
	BN_free(x);
	BN_free(y);
	BN_free(p);
	BN_free(a);
	BN_free(b);
	EC_GROUP_free(group);
	ERR_clear_error();
	return ok;
}

Bytes sha256(const std::vector<const Bytes *> &parts)
{
	Bytes out(32, 0);
	EVP_MD_CTX *ctx = EVP_MD_CTX_new();
	unsigned int size = 0;
	bool ok = ctx && EVP_DigestInit_ex2(ctx, EVP_sha256(), nullptr);
	for(const Bytes *part : parts)
		ok = ok && EVP_DigestUpdate(ctx, part->data(), part->size());
	ok = ok && EVP_DigestFinal_ex(ctx, out.data(), &size) && size == 32;
	EVP_MD_CTX_free(ctx);
	if(!ok)
		out.clear();
	return out;
}

Bytes hkdfExtract(const Bytes &salt, const Bytes &ikm)
{
	Bytes out(32, 0);
	if(!hkdf(EVP_KDF_HKDF_MODE_EXTRACT_ONLY, ikm, &salt, nullptr, out.data(), out.size()))
		out.clear();
	return out;
}

Bytes hkdfExpand(const Bytes &prk, const std::string &info, size_t length)
{
	Bytes out(length, 0);
	if(!hkdf(EVP_KDF_HKDF_MODE_EXPAND_ONLY, prk, nullptr, &info, out.data(), out.size()))
		out.clear();
	return out;
}

bool sealGcm(const Bytes &key, const Bytes &aad, const Bytes &plain, Bytes *out)
{
	return gcm(true, key, aad, plain.data(), plain.size(), out, nullptr);
}

bool openGcm(const Bytes &key, const Bytes &aad, const Bytes &sealed, Bytes *plain)
{
	if(sealed.size() < 16)
		return false;
	return gcm(false, key, aad, sealed.data(), sealed.size() - 16, plain, sealed.data() + sealed.size() - 16);
}

void SessionKeys::wipeAll()
{
	for(Bytes *b : { &th, &z, &prk, &kPc, &kTv, &sas8, &conf8 })
	{
		wipe(*b);
		b->clear();
	}
	wipe(sas);
	wipe(conf);
	sas.clear();
	conf.clear();
}

bool deriveSessionKeys(const KeyPair &own, const Bytes &peerPublic, const Bytes &frame1, const Bytes &frame2,
	const Bytes &frame3, SessionKeys *out)
{
	static const Bytes transcript = { 'O', 'L', 'T', 'R', '1', ' ', 't', 'r', 'a', 'n', 's', 'c', 'r', 'i', 'p', 't' };
	out->th = sha256({ &transcript, &frame1, &frame2, &frame3 });
	if(out->th.size() != 32 || !own.sharedSecret(peerPublic, &out->z))
	{
		out->wipeAll();
		return false;
	}
	out->prk = hkdfExtract(out->th, out->z);
	if(out->prk.size() == 32)
	{
		out->kPc = hkdfExpand(out->prk, "OLTR1 pc->tv", 32);
		out->kTv = hkdfExpand(out->prk, "OLTR1 tv->pc", 32);
		out->sas8 = hkdfExpand(out->prk, "OLTR1 sas", 8);
		out->conf8 = hkdfExpand(out->prk, "OLTR1 confirm", 8);
	}
	// Z and PRK are needed only for the expansions above: gone now, not at session end.
	for(Bytes *secret : { &out->z, &out->prk })
	{
		wipe(*secret);
		secret->clear();
	}
	if(out->kPc.size() != 32 || out->kTv.size() != 32 || out->sas8.size() != 8 || out->conf8.size() != 8)
	{
		out->wipeAll();
		return false;
	}
	out->sas = digits(bigEndian64(out->sas8) % 1000000u, 6);
	out->conf = digits(bigEndian64(out->conf8) % 10000u, 4);
	return true;
}

bool constantTimeEqual(const std::string &a, const std::string &b)
{
	return a.size() == b.size() && CRYPTO_memcmp(a.data(), b.data(), a.size()) == 0;
}

bool constantTimeEqual(const Bytes &a, const Bytes &b)
{
	return a.size() == b.size() && CRYPTO_memcmp(a.data(), b.data(), a.size()) == 0;
}

} // namespace orbislink::transfer
