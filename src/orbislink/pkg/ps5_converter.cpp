// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/pkg/ps5_converter.h"

#include "orbislink/common/log.h"
#include "orbislink/common/tr.h"
#include "orbislink/net/http_client.h"
#include "orbislink/update/sha256.h"

#include <chrono>
#include <filesystem>
#include <thread>

namespace fs = std::filesystem;

namespace orbislink {

const std::vector<ConverterRelease> &converterReleases()
{
#define ORBISLINK_CONVERTER(version, system, sha256, size) \
	{ version, "https://github.com/phantomptr/ps5upload/releases/download/v" version "/ps5upload-engine-" version "-" system, sha256, size }
	static const std::vector<ConverterRelease> releases {
#if defined(_WIN32) && defined(_M_ARM64)
		ORBISLINK_CONVERTER("14.0.25", "windows-arm64.exe", "38678f75d6a78e6eb2029bc5f098a9833c4482eb760af103979ea26b41fd5d55", 140079104),
#elif defined(_WIN32)
		ORBISLINK_CONVERTER("14.0.25", "windows-x64.exe", "2af26e0853e471f1bc2e98d563f2e6a9ba40a4fb96bd75e6f7043ed7a2fff32b", 157873152),
#elif defined(__APPLE__) && defined(__aarch64__)
		ORBISLINK_CONVERTER("14.0.25", "macos-arm64", "d6e71117021f2278433c7c11171be9beec7001a0ae273258def1c38cee94bc53", 156768256),
#elif defined(__APPLE__)
		ORBISLINK_CONVERTER("14.0.25", "macos-x64", "f34b756d9a6d48d315b1ab183f18456992eeac67d752333e57e321fa3665df87", 165284688),
#elif defined(__linux__) && defined(__aarch64__)
		ORBISLINK_CONVERTER("14.0.25", "linux-arm64", "ec5579c35a2530b52f7d13c260c2026f9bdf2738d364dede171df549ca526f08", 168026248),
#elif defined(__linux__) && defined(__x86_64__)
		ORBISLINK_CONVERTER("14.0.25", "linux-x64", "ad8989013f24d82b1029db0cc1d1359b5d5605e9b72f6f2f922da15055568571", 174735144),
#endif
	};
#undef ORBISLINK_CONVERTER
	return releases;
}

std::string converterPath(const std::string &folder, const ConverterRelease &release)
{
#ifdef _WIN32
	const char *name = "ps5upload-engine.exe";
#else
	const char *name = "ps5upload-engine";
#endif
	return (fs::u8path(folder) / fs::u8path(release.version) / name).u8string();
}

ConverterFile converterFile(const std::string &path, const ConverterRelease &release)
{
	for(int tries = 12; tries > 0; --tries)
	{
		std::error_code ec;
		const fs::file_status status = fs::status(fs::u8path(path), ec);
		if(status.type() == fs::file_type::not_found)
			return ConverterFile::Missing;
		if(!ec && !fs::is_regular_file(status))
			return ConverterFile::Other;
		const uintmax_t size = ec ? 0 : fs::file_size(fs::u8path(path), ec);
		if(!ec && size != static_cast<uintmax_t>(release.size))
			return ConverterFile::Other;
		const std::string sum = ec ? std::string() : sha256File(path);
		if(!sum.empty())
			return sum == release.sha256 ? ConverterFile::Right : ConverterFile::Other;
		std::this_thread::sleep_for(std::chrono::milliseconds(250));
	}
	return ConverterFile::Unread;
}

bool fetchConverter(const std::string &folder, const ConverterRelease &release,
	const std::function<bool(int64_t done, int64_t total)> &progress, std::string *error, int silenceSeconds)
{
	const std::string place = converterPath(folder, release);
	const std::string part = place + ".part";
	const fs::path home = fs::u8path(place).parent_path();
	std::error_code ec;
	fs::create_directories(home, ec);
	const ConverterFile there = converterFile(place, release);
	if(there == ConverterFile::Unread)
	{
		*error = kConverterInUse;
		return false;
	}
	if(there != ConverterFile::Right)
	{
		const fs::space_info room = fs::space(home, ec);
		const int64_t needed = release.size + (64 << 20);
		if(!ec && room.available < static_cast<uintmax_t>(needed))
		{
			*error = std::string(QT_TRANSLATE_NOOP("Messages", "there is not enough free space on this PC")) + " ("
				+ std::to_string(room.available >> 20) + " / " + std::to_string(needed >> 20) + " MB)";
			return false;
		}
		ConverterFile came = converterFile(part, release);
		if(came == ConverterFile::Missing || came == ConverterFile::Other)
		{
			HttpClient::DownloadOptions options;
			options.resume = true;
			options.httpsRedirectsOnly = true;
			options.silenceSeconds = silenceSeconds;
			bool tooLong = false;
			const HttpClient::DownloadResult got = HttpClient(silenceSeconds * 1000).download(release.url, part,
				[&](int64_t done, int64_t) {
					tooLong = done > release.size;
					return !tooLong && (!progress || progress(done, release.size));
				}, options);
			if(!got.ok && !tooLong)
			{
				*error = got.error == "cancelled" ? got.error
					: got.error.rfind("could not write", 0) == 0
					? std::string(QT_TRANSLATE_NOOP("Messages", "it could not be written on this PC; is the disk full?")) + " (" + part + ")"
					: std::string(got.status >= 400 ? QT_TRANSLATE_NOOP("Messages", "its author's GitHub did not give it")
						: QT_TRANSLATE_NOOP("Messages", "the connection failed or was cut, so see that this PC is on the internet"))
						+ " (" + got.error + ")";
				return false;
			}
			came = converterFile(part, release);
		}
		// Seen before it gets its name, and again where it is run from, each time it is.
		if(came == ConverterFile::Unread || came == ConverterFile::Missing)
		{
			*error = came == ConverterFile::Unread ? kConverterInUse : kConverterTaken;
			return false;
		}
		if(came == ConverterFile::Other)
		{
			logWarning("Converter: " + release.url + " gave a file with another SHA-256; deleted.");
			fs::remove(fs::u8path(part), ec);
			*error = QT_TRANSLATE_NOOP("Messages", "what came is not the file OrbisLink knows, so it was not used");
			return false;
		}
		fs::permissions(fs::u8path(part), fs::perms::owner_exec, fs::perm_options::add, ec);
		fs::rename(fs::u8path(part), fs::u8path(place), ec);
		if(ec)
		{
			*error = std::string(QT_TRANSLATE_NOOP("Messages", "it could not be put in its folder")) + " (" + ec.message() + ")";
			return false;
		}
	}
	// The versions before: one still at work on Windows stays, and goes the next time.
	std::error_code inUse;
	for(fs::directory_iterator it(fs::u8path(folder), ec), end; !ec && it != end; it.increment(ec))
		if(it->path().filename() != home.filename())
			fs::remove_all(it->path(), inUse);
	logInfo("Converter: ps5upload's " + release.version + " is in " + place);
	return true;
}

} // namespace orbislink
