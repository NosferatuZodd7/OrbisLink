// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/saves/save_decrypted.h"
#include "save_fixtures.h"
#include "test_support.h"

#include <map>

using namespace orbislink;
using namespace orbislink_test;

namespace {

const std::vector<uint8_t> kAccount = { 0x10, 0x32, 0x54, 0x76, 0x98, 0xba, 0xdc, 0xfe };

// A decrypted save as Apollo exports it: game files and sce_sys.
save_fs::path makeSave(const SaveTempDir &dir, const std::string &name, bool ps5, bool keystone = true)
{
	const save_fs::path root = dir.path / name;
	writeBytes(root / "sce_sys" / "param.sfo", saveSfo(ps5, ps5 ? "PPSA04609" : "CUSA28863", kAccount));
	if(keystone)
		writeBytes(root / "sce_sys" / "keystone", std::vector<uint8_t>(0x60, 0x4B));
	writeBytes(root / "sce_sys" / "icon0.png", { 0x89, 'P', 'N', 'G', 1, 2, 3 });
	std::vector<uint8_t> big(200000);
	for(size_t i = 0; i < big.size(); ++i)
		big[i] = static_cast<uint8_t>(i * 13 + 7);
	writeBytes(root / "ER0000.sl2", big);
	writeBytes(root / "sub" / "deeper" / "slot.dat", { 1, 2, 3, 4, 5 });
	writeBytes(root / "empty.bin", {});
	save_fs::create_directories(root / "emptydir");
	if(ps5)
		writeBytes(root / "chives.json", { '{', '}' });
	return root;
}

// Every file under a folder, by relative path, with its bytes.
std::map<std::string, std::vector<uint8_t>> snapshot(const save_fs::path &root)
{
	std::map<std::string, std::vector<uint8_t>> files;
	for(const auto &entry : save_fs::recursive_directory_iterator(root))
	{
		const std::string rel = entry.path().lexically_relative(root).generic_u8string();
		files[rel + (entry.is_directory() ? "/" : "")] = entry.is_directory() ? std::vector<uint8_t>()
																				  : readBytes(entry.path());
	}
	return files;
}

size_t entriesIn(const save_fs::path &folder)
{
	size_t n = 0;
	for(auto it = save_fs::directory_iterator(folder); it != save_fs::directory_iterator(); ++it)
		++n;
	return n;
}

} // namespace

ORBISLINK_TEST(inspects_a_decrypted_ps4_save)
{
	SaveTempDir dir;
	const auto root = makeSave(dir, "CUSA28863-SAVEDATA00", false);
	DecryptedSaveInfo info;
	std::string error;
	CHECK(inspectDecryptedSave(root.u8string(), &info, &error));
	CHECK(info.hasParamSfo);
	CHECK(info.hasKeystone);
	CHECK(info.hasIcon);
	CHECK(!info.hasChivesJson);
	CHECK_EQ(info.titleId, std::string("CUSA28863"));
	CHECK_EQ(info.mainTitle, std::string("Synthetic Ring"));
	CHECK_EQ(info.subTitle, std::string("Slot 1"));
	CHECK_EQ(info.detail, std::string("Level 99"));
	CHECK_EQ(info.saveDirectory, std::string("SAVEDATA00"));
	CHECK_EQ(info.accountIdHex, std::string("1032547698badcfe"));
	CHECK(info.accountFormat == SfoAccountFormat::Ps4Integer);
	CHECK(info.platform.platform == DetectedSavePlatform::Ps4Confirmed);
	CHECK_EQ(info.fileCount, uint64_t(6));
	CHECK(info.notes.empty());
}

ORBISLINK_TEST(inspects_a_decrypted_ps5_save_and_reports_no_keystone)
{
	SaveTempDir dir;
	const auto root = makeSave(dir, "ps5", true, false);
	DecryptedSaveInfo info;
	std::string error;
	CHECK(inspectDecryptedSave(root.u8string(), &info, &error));
	CHECK(!info.hasKeystone);
	CHECK(info.hasChivesJson);
	CHECK(info.accountFormat == SfoAccountFormat::Ps5Binary);
	CHECK(info.platform.platform == DetectedSavePlatform::Ps5Confirmed);
	CHECK_EQ(info.notes.size(), size_t(1));
}

ORBISLINK_TEST(missing_sce_sys_is_not_a_save)
{
	SaveTempDir dir;
	writeBytes(dir.path / "plain" / "file.dat", { 1 });
	DecryptedSaveInfo info;
	std::string error;
	CHECK(!inspectDecryptedSave(dir.str("plain"), &info, &error));
	CHECK(!error.empty());
	CHECK(!inspectDecryptedSave(dir.str("nowhere"), &info, &error));
	CHECK(!duplicateDecryptedSave(dir.str("plain"), dir.str("copy"), &error));
	CHECK(!save_fs::exists(dir.path / "copy"));
	OfflineResignRequest request;
	request.accountIdHex = "0123456789abcdef";
	const auto result = resignDecryptedSaveCopy(dir.str("plain"), dir.str("copy2"), request);
	CHECK(!result.ok);
	CHECK(!save_fs::exists(dir.path / "copy2"));
	// A param.sfo that is not one.
	writeBytes(dir.path / "bad" / "sce_sys" / "param.sfo", std::vector<uint8_t>(40, 0x20));
	CHECK(!inspectDecryptedSave(dir.str("bad"), &info, &error));
}

ORBISLINK_TEST(duplicate_preserves_the_original_byte_for_byte)
{
	SaveTempDir dir;
	const auto root = makeSave(dir, "orig", false);
	const auto before = snapshot(root);
	std::string error;
	CHECK(duplicateDecryptedSave(root.u8string(), dir.str("copy"), &error));
	CHECK(snapshot(root) == before);
	CHECK(snapshot(dir.path / "copy") == before);
	// Only the original and the copy: no working folder left.
	CHECK_EQ(entriesIn(dir.path), size_t(2));
	// Never over an existing folder, never into itself.
	CHECK(!duplicateDecryptedSave(root.u8string(), dir.str("copy"), &error));
	CHECK(!duplicateDecryptedSave(root.u8string(), (root / "inner").u8string(), &error));
	CHECK(!save_fs::exists(root / "inner"));
	CHECK(snapshot(root) == before);
}

ORBISLINK_TEST(resign_changes_only_the_intended_bytes)
{
	for(const bool ps5 : { false, true })
	{
		SaveTempDir dir;
		const auto root = makeSave(dir, "orig", ps5);
		const auto before = snapshot(root);
		OfflineResignRequest request;
		request.accountIdHex = "0123456789ABCDEF";
		const auto result = resignDecryptedSaveCopy(root.u8string(), dir.str("resigned"), request);
		CHECK(result.ok);
		CHECK(!result.fullResign);
		CHECK(result.needsConsoleEncryption);
		CHECK_EQ(result.message, std::string(kOfflineResignNotice));
		CHECK_EQ(result.accountIdBefore, std::string("1032547698badcfe"));
		CHECK_EQ(result.accountIdAfter, std::string("0123456789abcdef"));
		CHECK_EQ(result.changed.size(), size_t(1));
		CHECK(snapshot(root) == before); // the original untouched

		auto after = snapshot(dir.path / "resigned");
		const auto newSfo = after["sce_sys/param.sfo"];
		const auto oldSfo = before.at("sce_sys/param.sfo");
		after.erase("sce_sys/param.sfo");
		auto rest = before;
		rest.erase("sce_sys/param.sfo");
		CHECK(after == rest);
		CHECK_EQ(newSfo.size(), oldSfo.size());
		SfoEditor sfo;
		CHECK(sfo.load(newSfo));
		const size_t at = sfo.field("ACCOUNT_ID")->valueOffset;
		for(size_t i = 0; i < newSfo.size(); ++i)
			if(i < at || i >= at + 8)
				CHECK(newSfo[i] == oldSfo[i]);
		CHECK_EQ(static_cast<int>(newSfo[at]), 0x01);
		CHECK(sfo.accountIdFormat() == (ps5 ? SfoAccountFormat::Ps5Binary : SfoAccountFormat::Ps4Integer));
	}
}

ORBISLINK_TEST(resign_with_apollo_fields)
{
	SaveTempDir dir;
	const auto root = makeSave(dir, "orig", false);
	OfflineResignRequest request;
	request.accountIdHex = "0123456789abcdef";
	request.userId = 0x1eadbeef;
	request.setPsid = true;
	for(size_t i = 0; i < request.psid.size(); ++i)
		request.psid[i] = static_cast<uint8_t>(i);
	const auto result = resignDecryptedSaveCopy(root.u8string(), dir.str("resigned"), request);
	CHECK(result.ok);
	CHECK_EQ(result.changed.size(), size_t(3));
	SfoEditor sfo;
	CHECK(sfo.load(readBytes(dir.path / "resigned" / "sce_sys" / "param.sfo")));
	std::vector<uint8_t> params;
	CHECK(sfo.getBytes("PARAMS", &params));
	CHECK_EQ(static_cast<int>(params[4]), 0xef);
	CHECK_EQ(static_cast<int>(params[7]), 0x1e);
	CHECK_EQ(sfoBytesToHex(params.data() + 8, 32),
		std::string("64b42a1c85d77735b452d50c4237e6eaab08594a2e7abd85c78ae68aac269be7"));
}

ORBISLINK_TEST(invalid_account_ids_copy_nothing)
{
	SaveTempDir dir;
	const auto root = makeSave(dir, "orig", false);
	for(const char *bad : { "", "123", "0000000000000000", "zz23456789abcdef", "0123456789abcdef00" })
	{
		OfflineResignRequest request;
		request.accountIdHex = bad;
		const auto result = resignDecryptedSaveCopy(root.u8string(), dir.str("resigned"), request);
		CHECK(!result.ok);
		CHECK(!result.error.empty());
		CHECK(result.message.empty());
		CHECK(!save_fs::exists(dir.path / "resigned"));
	}
	// A PS4 user id on a save with no PARAMS: refused before any copy.
	writeBytes(dir.path / "noparams" / "sce_sys" / "param.sfo",
		buildRawSfo({ sfoRaw("ACCOUNT_ID", 0x0404, kAccount), sfoText("TITLE_ID", "CUSA00001", 0x10) }));
	OfflineResignRequest request;
	request.accountIdHex = "0123456789abcdef";
	request.userId = 5;
	CHECK(!resignDecryptedSaveCopy(dir.str("noparams"), dir.str("resigned"), request).ok);
	CHECK(!save_fs::exists(dir.path / "resigned"));
	CHECK_EQ(entriesIn(dir.path), size_t(2));
}

ORBISLINK_TEST(interrupted_copy_leaves_nothing)
{
	SaveTempDir dir;
	const auto root = makeSave(dir, "orig", false);
	const auto before = snapshot(root);
	int calls = 0;
	DecryptedSaveLimits limits;
	limits.cancel = [&calls]() { return ++calls > 3; };
	std::string error;
	CHECK(!duplicateDecryptedSave(root.u8string(), dir.str("copy"), &error, limits));
	CHECK(!error.empty());
	CHECK(!save_fs::exists(dir.path / "copy"));
	CHECK_EQ(entriesIn(dir.path), size_t(1)); // the original only
	CHECK(snapshot(root) == before);

	calls = 0;
	OfflineResignRequest request;
	request.accountIdHex = "0123456789abcdef";
	CHECK(!resignDecryptedSaveCopy(root.u8string(), dir.str("copy"), request, limits).ok);
	CHECK_EQ(entriesIn(dir.path), size_t(1));
}

ORBISLINK_TEST(size_caps_and_links)
{
	SaveTempDir dir;
	const auto root = makeSave(dir, "orig", false);
	DecryptedSaveLimits small;
	small.maxTotalBytes = 1000;
	std::string error;
	DecryptedSaveInfo info;
	CHECK(!inspectDecryptedSave(root.u8string(), &info, &error, small));
	CHECK(!duplicateDecryptedSave(root.u8string(), dir.str("copy"), &error, small));
	DecryptedSaveLimits few;
	few.maxFiles = 3;
	CHECK(!duplicateDecryptedSave(root.u8string(), dir.str("copy"), &error, few));
	DecryptedSaveLimits shallow;
	shallow.maxDepth = 1;
	CHECK(!duplicateDecryptedSave(root.u8string(), dir.str("copy"), &error, shallow));
	CHECK_EQ(entriesIn(dir.path), size_t(1));

#ifndef _WIN32
	// A link to a file outside, and the save folder itself given as a link.
	writeBytes(dir.path / "secret.txt", { 's' });
	save_fs::create_symlink(dir.path / "secret.txt", root / "link.txt");
	CHECK(!inspectDecryptedSave(root.u8string(), &info, &error));
	CHECK(!duplicateDecryptedSave(root.u8string(), dir.str("copy"), &error));
	CHECK(!save_fs::exists(dir.path / "copy"));
	save_fs::remove(root / "link.txt");
	save_fs::create_directory_symlink(root, dir.path / "alias");
	CHECK(!duplicateDecryptedSave(dir.str("alias"), dir.str("copy"), &error));
	CHECK(!save_fs::exists(dir.path / "copy"));
#endif
}

TEST_MAIN()
