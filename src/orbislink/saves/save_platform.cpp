// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/saves/save_platform.h"

#include "orbislink/common/bytes.h"
#include "orbislink/common/tr.h"
#include "orbislink/pkg/sfo_parser.h"
#include "orbislink/saves/save_sealed_key.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace orbislink {

namespace {

// The PFS superblock magic, a u64 at offset 8 (GarlicTransfer
// poc/local_worker/src/ps5/chives.c:33, garlic-worker v1.6.6).
constexpr uint64_t kPfsMagic = 20130315;
constexpr size_t kSuperblockSize = 0x40;
// The PS5 sealed key at 0x800 (0x60 bytes); GarlicTransfer reads 0x80 bytes
// there and looks for the magic in the first 0x20 + 1 positions, to tell a
// key moved by a text-mode transfer from no key at all (savedata.c:170-198).
constexpr size_t kKeyWindow = 0x80;
// "PS5PARAM" at 0xC00 (GarlicTransfer poc/local_worker/src/ps5/savedata.c:
// 643-646, garlic-worker v1.6.6).
constexpr uint64_t kPs5ParamOffset = 0xC00;
const char kPs5ParamMagic[8] = { 'P', 'S', '5', 'P', 'A', 'R', 'A', 'M' };
// How much of the image is read: enough for all of the above.
constexpr size_t kHeaderReadSize = kPs5ParamOffset + sizeof(kPs5ParamMagic);

PlatformIndicator sign(const char *source, PlatformSign says, bool strong, const std::string &detail)
{
	PlatformIndicator indicator;
	indicator.source = source;
	indicator.says = says;
	indicator.strong = strong;
	indicator.detail = detail;
	return indicator;
}

std::string withValue(const char *text, const std::string &value)
{
	return std::string(text) + ": " + value;
}

std::string hex(uint64_t value)
{
	static const char digits[] = "0123456789abcdef";
	std::string out;
	do
	{
		out.insert(out.begin(), digits[value & 0xF]);
		value >>= 4;
	} while(value != 0);
	return "0x" + out;
}

bool powerOfTwo(uint32_t value)
{
	return value != 0 && (value & (value - 1)) == 0;
}

void inspectImage(const std::string &path, std::vector<PlatformIndicator> &out)
{
	std::error_code ec;
	const fs::path file = fs::u8path(path);
	const auto status = fs::status(file, ec);
	if(ec || !fs::is_regular_file(status))
	{
		out.push_back(sign("image header", PlatformSign::Damaged, true,
			withValue(QT_TRANSLATE_NOOP("Messages", "The save image cannot be read"), path)));
		return;
	}
	const uint64_t size = fs::file_size(file, ec);
	std::vector<uint8_t> head(static_cast<size_t>(std::min<uint64_t>(ec ? 0 : size, kHeaderReadSize)));
	std::ifstream in(file, std::ios::binary);
	if(ec || !in || (!head.empty() && !in.read(reinterpret_cast<char *>(head.data()), static_cast<std::streamsize>(head.size()))))
	{
		out.push_back(sign("image header", PlatformSign::Damaged, true,
			withValue(QT_TRANSLATE_NOOP("Messages", "The save image cannot be read"), path)));
		return;
	}
	if(head.size() < kSuperblockSize)
	{
		out.push_back(sign("image header", PlatformSign::Damaged, true,
			withValue(QT_TRANSLATE_NOOP("Messages", "The save image is too short to be a save (bytes)"),
				std::to_string(size))));
		return;
	}

	// The superblock: version, magic, block size.
	const uint64_t version = readLE64(head.data());
	const uint64_t magic = readLE64(head.data() + 8);
	const uint32_t blockSize = readLE32(head.data() + 0x20);
	if(magic != kPfsMagic)
	{
		out.push_back(sign("image header", PlatformSign::Damaged, true,
			withValue(QT_TRANSLATE_NOOP("Messages", "The save image has no PFS header (first byte)"),
				hex(head[0]))));
		return;
	}
	if(version == 1)
		out.push_back(sign("image header", PlatformSign::Ps4, true,
			QT_TRANSLATE_NOOP("Messages", "The image header is a PS4 save's (PFS version 1).")));
	else if(version == 2)
		out.push_back(sign("image header", PlatformSign::Ps5, true,
			QT_TRANSLATE_NOOP("Messages", "The image header is a PS5 save's (PFS version 2).")));
	else
	{
		out.push_back(sign("image header", PlatformSign::Unsupported, true,
			withValue(QT_TRANSLATE_NOOP("Messages", "The image is a PFS version this does not know"), hex(version))));
		return;
	}
	// A save image is at least two blocks (chives.c:19-29 checks the same
	// for PS5 images). Block sizes seen are 32 and 64 KiB; anything that is
	// not a power of two between 4 KiB and 1 MiB is a damaged header.
	if(!powerOfTwo(blockSize) || blockSize < 0x1000 || blockSize > 0x100000)
	{
		out.push_back(sign("image size", PlatformSign::Damaged, true,
			withValue(QT_TRANSLATE_NOOP("Messages", "The image header gives an impossible block size"),
				hex(blockSize))));
		return;
	}
	if(size < 2ull * blockSize)
	{
		out.push_back(sign("image size", PlatformSign::Damaged, true,
			withValue(QT_TRANSLATE_NOOP("Messages", "The save image is cut short (bytes)"), std::to_string(size))));
		return;
	}

	// The sealed key inside the image, at 0x800.
	const size_t keyStart = static_cast<size_t>(kPs5SealedKeyOffset);
	int found = -1;
	if(head.size() >= keyStart + kSealedKeySize)
	{
		const size_t window = std::min(kKeyWindow, head.size() - keyStart);
		for(size_t i = 0; i + kSealedKeySize <= window; ++i)
			if(sealedKeyHasMagic(head.data() + keyStart + i, kSealedKeySize))
			{
				found = static_cast<int>(i);
				break;
			}
	}
	if(found == 0)
	{
		SealedKeyInfo key;
		parseSealedKey(head.data() + keyStart, kSealedKeySize, &key, nullptr);
		out.push_back(sign("sealed key", PlatformSign::Ps5, true,
			withValue(QT_TRANSLATE_NOOP("Messages", "The sealed key is inside the image at 0x800, as on PS5 (keyset)"),
				std::to_string(key.keysetVersion))));
	}
	else if(found > 0)
		out.push_back(sign("sealed key", PlatformSign::Damaged, true,
			withValue(QT_TRANSLATE_NOOP("Messages", "The sealed key inside the image has moved: the file was "
				"changed in transfer (text mode?). Found at"), hex(keyStart + static_cast<size_t>(found)))));
	else if(version == 2)
		out.push_back(sign("sealed key", PlatformSign::Damaged, true,
			QT_TRANSLATE_NOOP("Messages", "A PS5 save image without its sealed key at 0x800: it is damaged.")));
	else
		out.push_back(sign("sealed key", PlatformSign::Ps4, false,
			QT_TRANSLATE_NOOP("Messages", "No sealed key inside the image, as on PS4.")));

	if(head.size() >= kPs5ParamOffset + sizeof(kPs5ParamMagic)
		&& std::memcmp(head.data() + kPs5ParamOffset, kPs5ParamMagic, sizeof(kPs5ParamMagic)) == 0)
		out.push_back(sign("PS5PARAM", PlatformSign::Ps5, false,
			QT_TRANSLATE_NOOP("Messages", "A PS5PARAM block in the clear at 0xC00.")));
}

void inspectCompanion(const std::string &path, std::vector<PlatformIndicator> &out)
{
	std::error_code ec;
	if(!fs::exists(fs::u8path(path), ec))
	{
		out.push_back(sign("key file", PlatformSign::Neutral, false,
			withValue(QT_TRANSLATE_NOOP("Messages", "No key file beside the image"), path)));
		return;
	}
	SealedKeyInfo key;
	std::string error;
	if(!readSealedKeyFile(path, &key, &error))
	{
		out.push_back(sign("key file", PlatformSign::Damaged, true, error));
		return;
	}
	const std::string firmware = key.minimumPs4Firmware.empty() ? std::string("?") : key.minimumPs4Firmware;
	out.push_back(sign("key file", PlatformSign::Ps4, true,
		withValue(QT_TRANSLATE_NOOP("Messages", "The sealed key is a separate 96-byte file, as on PS4 (keyset, "
			"oldest firmware)"), std::to_string(key.keysetVersion) + ", " + firmware)));
}

void inspectSfo(const std::vector<uint8_t> &data, std::vector<PlatformIndicator> &out, std::string *titleId)
{
	SfoEditor sfo;
	std::string error;
	if(!sfo.load(data, &error))
	{
		out.push_back(sign("param.sfo", PlatformSign::Damaged, true,
			withValue(QT_TRANSLATE_NOOP("Messages", "The save's param.sfo cannot be read"), error)));
		return;
	}
	std::string format;
	if(sfo.getString("FORMAT", &format) && format == "obs")
		out.push_back(sign("param.sfo FORMAT", PlatformSign::Ps4, true,
			QT_TRANSLATE_NOOP("Messages", "param.sfo says FORMAT \"obs\", a PS4 save.")));
	else if(format == "ppr")
		out.push_back(sign("param.sfo FORMAT", PlatformSign::Ps5, true,
			QT_TRANSLATE_NOOP("Messages", "param.sfo says FORMAT \"ppr\", a PS5 save.")));
	else
		out.push_back(sign("param.sfo FORMAT", PlatformSign::Neutral, false,
			withValue(QT_TRANSLATE_NOOP("Messages", "param.sfo has no known FORMAT"), format)));

	switch(sfo.accountIdFormat())
	{
	case SfoAccountFormat::Ps4Integer:
		out.push_back(sign("param.sfo ACCOUNT_ID", PlatformSign::Ps4, true,
			QT_TRANSLATE_NOOP("Messages", "ACCOUNT_ID is stored as an integer (0x0404), as on PS4.")));
		break;
	case SfoAccountFormat::Ps5Binary:
		out.push_back(sign("param.sfo ACCOUNT_ID", PlatformSign::Ps5, true,
			QT_TRANSLATE_NOOP("Messages", "ACCOUNT_ID is stored as raw bytes (0x0004), as on PS5.")));
		break;
	case SfoAccountFormat::Unexpected:
		out.push_back(sign("param.sfo ACCOUNT_ID", PlatformSign::Neutral, false,
			QT_TRANSLATE_NOOP("Messages", "ACCOUNT_ID is not 8 bytes in a known format.")));
		break;
	case SfoAccountFormat::Missing:
		out.push_back(sign("param.sfo ACCOUNT_ID", PlatformSign::Neutral, false,
			QT_TRANSLATE_NOOP("Messages", "param.sfo has no ACCOUNT_ID.")));
		break;
	}
	if(titleId)
		sfo.getString("TITLE_ID", titleId);
}

void inspectTitleId(const std::string &titleId, const char *source, std::vector<PlatformIndicator> &out)
{
	const PlatformSign says = SavePlatformDetector::titleIdSign(titleId);
	const char *text = says == PlatformSign::Ps4 ? QT_TRANSLATE_NOOP("Messages", "The title id is a PS4 one")
		: says == PlatformSign::Ps5            ? QT_TRANSLATE_NOOP("Messages", "The title id is a PS5 one")
											   : QT_TRANSLATE_NOOP("Messages", "The title id is used on both consoles or unknown");
	out.push_back(sign(source, says, false, withValue(text, titleId)));
}

} // namespace

PlatformSign SavePlatformDetector::titleIdSign(const std::string &titleId)
{
	if(titleId.size() != 9)
		return PlatformSign::Neutral;
	for(size_t i = 0; i < 4; ++i)
		if(titleId[i] < 'A' || titleId[i] > 'Z')
			return PlatformSign::Neutral;
	for(size_t i = 4; i < 9; ++i)
		if(!std::isdigit(static_cast<unsigned char>(titleId[i])))
			return PlatformSign::Neutral;
	const std::string prefix = titleId.substr(0, 4);
	if(prefix == "CUSA")
		return PlatformSign::Ps4;
	for(const char *ps5 : { "PPSA", "ECAS", "ELAS", "ELJM", "ELJS" })
		if(prefix == ps5)
			return PlatformSign::Ps5;
	return PlatformSign::Neutral;
}

SaveFolderKind SavePlatformDetector::folderKindFromPath(const std::string &consolePath)
{
	// Whole folder names only: "savedata_prospero" must not read as "savedata".
	size_t start = 0;
	SaveFolderKind kind = SaveFolderKind::Unknown;
	while(start <= consolePath.size())
	{
		size_t end = consolePath.find('/', start);
		if(end == std::string::npos)
			end = consolePath.size();
		const std::string part = consolePath.substr(start, end - start);
		if(part == "savedata")
			kind = SaveFolderKind::Savedata;
		else if(part == "savedata_prospero")
			kind = SaveFolderKind::SavedataProspero;
		start = end + 1;
	}
	return kind;
}

SavePlatformResult SavePlatformDetector::detect(const SavePlatformInputs &inputs)
{
	SavePlatformResult result;
	auto &indicators = result.indicators;

	if(!inputs.imagePath.empty())
		inspectImage(inputs.imagePath, indicators);
	if(!inputs.companionKeyPath.empty())
		inspectCompanion(inputs.companionKeyPath, indicators);
	std::string sfoTitleId;
	if(!inputs.paramSfo.empty())
		inspectSfo(inputs.paramSfo, indicators, &sfoTitleId);
	if(!inputs.titleId.empty())
		inspectTitleId(inputs.titleId, "title id", indicators);
	if(!sfoTitleId.empty() && sfoTitleId != inputs.titleId)
	{
		inspectTitleId(sfoTitleId, "param.sfo TITLE_ID", indicators);
		if(!inputs.titleId.empty())
			indicators.push_back(sign("title id", PlatformSign::Neutral, false,
				withValue(QT_TRANSLATE_NOOP("Messages", "param.sfo names another title"),
					sfoTitleId + " / " + inputs.titleId)));
	}
	if(inputs.folderKind == SaveFolderKind::Savedata)
		indicators.push_back(sign("console folder", PlatformSign::Ps4, false,
			QT_TRANSLATE_NOOP("Messages", "It sits in the console's savedata folder (PS4 saves).")));
	else if(inputs.folderKind == SaveFolderKind::SavedataProspero)
		indicators.push_back(sign("console folder", PlatformSign::Ps5, false,
			QT_TRANSLATE_NOOP("Messages", "It sits in the console's savedata_prospero folder (PS5 saves).")));
	if(inputs.hasChivesJson)
		indicators.push_back(sign("chives.json", PlatformSign::Ps5, false,
			QT_TRANSLATE_NOOP("Messages", "A chives.json is beside it, as in PS5 exports.")));

	int strong4 = 0, strong5 = 0, weak4 = 0, weak5 = 0;
	bool damaged = false, unsupported = false;
	for(const PlatformIndicator &i : indicators)
	{
		switch(i.says)
		{
		case PlatformSign::Ps4: (i.strong ? strong4 : weak4)++; break;
		case PlatformSign::Ps5: (i.strong ? strong5 : weak5)++; break;
		case PlatformSign::Damaged: damaged = true; break;
		case PlatformSign::Unsupported: unsupported = true; break;
		case PlatformSign::Neutral: break;
		}
	}

	if(damaged)
	{
		result.platform = DetectedSavePlatform::Corrupted;
		result.summary = QT_TRANSLATE_NOOP("Messages", "This save looks damaged: see the details before using it.");
	}
	else if(unsupported)
	{
		result.platform = DetectedSavePlatform::UnsupportedFormat;
		result.summary = QT_TRANSLATE_NOOP("Messages", "This save is in a format OrbisLink does not know.");
	}
	else if((strong4 + weak4) > 0 && (strong5 + weak5) > 0)
	{
		result.platform = DetectedSavePlatform::Ambiguous;
		result.summary = QT_TRANSLATE_NOOP("Messages", "PS4 and PS5 signs disagree on this save: OrbisLink will "
			"not guess. Check the details.");
	}
	else
	{
		const bool ps4 = strong4 + weak4 > 0;
		const int strong = ps4 ? strong4 : strong5;
		const int weak = ps4 ? weak4 : weak5;
		if(strong >= 2)
		{
			result.platform = ps4 ? DetectedSavePlatform::Ps4Confirmed : DetectedSavePlatform::Ps5Confirmed;
			result.confidence = std::min(99, 70 + 10 * strong + 3 * weak);
			result.lean = ps4 ? PlatformSign::Ps4 : PlatformSign::Ps5;
			result.summary = ps4 ? QT_TRANSLATE_NOOP("Messages", "A PS4 save (confirmed).")
								 : QT_TRANSLATE_NOOP("Messages", "A PS5 save (confirmed).");
		}
		else if(strong + weak > 0)
		{
			result.platform = DetectedSavePlatform::Unknown;
			result.confidence = strong == 1 ? std::min(75, 55 + 5 * weak) : std::min(45, 20 + 10 * weak);
			result.lean = ps4 ? PlatformSign::Ps4 : PlatformSign::Ps5;
			result.summary = ps4 ? QT_TRANSLATE_NOOP("Messages", "Probably a PS4 save, not confirmed.")
								 : QT_TRANSLATE_NOOP("Messages", "Probably a PS5 save, not confirmed.");
		}
		else
		{
			result.platform = DetectedSavePlatform::Unknown;
			result.summary = QT_TRANSLATE_NOOP("Messages", "Nothing tells whether this is a PS4 or a PS5 save.");
		}
	}
	return result;
}

const char *savePlatformName(DetectedSavePlatform platform)
{
	switch(platform)
	{
	case DetectedSavePlatform::Ps4Confirmed: return "PS4";
	case DetectedSavePlatform::Ps5Confirmed: return "PS5";
	case DetectedSavePlatform::Unknown: return "unknown";
	case DetectedSavePlatform::Ambiguous: return "ambiguous";
	case DetectedSavePlatform::Corrupted: return "corrupted";
	case DetectedSavePlatform::UnsupportedFormat: return "unsupported";
	}
	return "unknown";
}

} // namespace orbislink
