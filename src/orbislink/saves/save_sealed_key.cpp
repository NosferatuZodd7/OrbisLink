// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/saves/save_sealed_key.h"

#include "orbislink/common/bytes.h"
#include "orbislink/common/tr.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace orbislink {

const char kSealedKeyMagic[8] = { 'p', 'f', 's', 'S', 'K', 'K', 'e', 'y' };

namespace {

bool fail(std::string *error, const std::string &message)
{
	if(error)
		*error = message;
	return false;
}

// Reads `size` bytes at `offset` of a file; false when the file is shorter.
bool readAt(const std::string &path, uint64_t offset, size_t size, uint8_t *out, uint64_t *fileSize)
{
	std::ifstream in(fs::u8path(path), std::ios::binary);
	if(!in)
		return false;
	in.seekg(0, std::ios::end);
	const std::streamoff end = in.tellg();
	if(end < 0)
		return false;
	if(fileSize)
		*fileSize = static_cast<uint64_t>(end);
	if(static_cast<uint64_t>(end) < offset + size)
		return false;
	in.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
	in.read(reinterpret_cast<char *>(out), static_cast<std::streamsize>(size));
	return static_cast<size_t>(in.gcount()) == size;
}

} // namespace

bool sealedKeyHasMagic(const uint8_t *data, size_t size)
{
	return data && size >= sizeof(kSealedKeyMagic) && std::memcmp(data, kSealedKeyMagic, sizeof(kSealedKeyMagic)) == 0;
}

std::string sealedKeyMinimumPs4Firmware(uint16_t keysetVersion)
{
	// Apollo's get_fw_by_pfskey_ver (source/orbis_jbc.c:217-223), index 0
	// ("???") and anything over 10 left out: we say "unknown" instead.
	static const char *const table[] = { "Any", "4.50+", "4.70+", "5.00+", "5.50+", "6.00+", "6.50+", "7.00+",
		"7.50+", "8.00+" };
	if(keysetVersion < 1 || keysetVersion > 10)
		return std::string();
	return table[keysetVersion - 1];
}

bool parseSealedKey(const uint8_t *data, size_t size, SealedKeyInfo *info, std::string *error)
{
	if(!data || size < kSealedKeySize)
		return fail(error, QT_TRANSLATE_NOOP("Messages", "The save's sealed key is cut short (it needs 96 bytes)."));
	if(!sealedKeyHasMagic(data, size))
		return fail(error, QT_TRANSLATE_NOOP("Messages", "Not a save sealed key: the \"pfsSKKey\" mark is missing."));
	SealedKeyInfo parsed;
	parsed.keysetVersion = readLE16(data + 0x08);
	parsed.minimumPs4Firmware = sealedKeyMinimumPs4Firmware(parsed.keysetVersion);
	parsed.reservedBytesSet = std::any_of(data + 0x0A, data + 0x10, [](uint8_t b) { return b != 0; });
	std::copy(data + 0x10, data + 0x20, parsed.iv.begin());
	std::copy(data + 0x20, data + 0x40, parsed.encryptedKey.begin());
	std::copy(data + 0x40, data + 0x60, parsed.sha256.begin());
	if(info)
		*info = parsed;
	return true;
}

bool readSealedKeyFile(const std::string &path, SealedKeyInfo *info, std::string *error)
{
	std::error_code ec;
	const fs::path file = fs::u8path(path);
	const auto status = fs::status(file, ec);
	if(ec || !fs::is_regular_file(status))
		return fail(error, std::string(QT_TRANSLATE_NOOP("Messages", "The save's key file cannot be read")) + ": " + path);
	const auto size = fs::file_size(file, ec);
	if(ec || size != kSealedKeySize)
		return fail(error, QT_TRANSLATE_NOOP("Messages", "The save's key file is not 96 bytes long: it is damaged or "
			"not a key."));
	uint8_t buffer[kSealedKeySize];
	if(!readAt(path, 0, kSealedKeySize, buffer, nullptr))
		return fail(error, std::string(QT_TRANSLATE_NOOP("Messages", "The save's key file cannot be read")) + ": " + path);
	return parseSealedKey(buffer, sizeof(buffer), info, error);
}

bool readEmbeddedSealedKey(const std::string &imagePath, SealedKeyInfo *info, std::string *error)
{
	uint8_t buffer[kSealedKeySize];
	uint64_t fileSize = 0;
	if(!readAt(imagePath, kPs5SealedKeyOffset, kSealedKeySize, buffer, &fileSize))
		return fail(error, QT_TRANSLATE_NOOP("Messages", "The save image is too short to hold a sealed key at 0x800."));
	return parseSealedKey(buffer, sizeof(buffer), info, error);
}

} // namespace orbislink
