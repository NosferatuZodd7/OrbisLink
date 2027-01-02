// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// NOVA-HEN's releases as GitHub would give them, in memory: made up, no
// network. What a test needs different is changed in `releases`, `manifests`
// or `files` before the app asks.

#include "orbislink/net/http_client.h"
#include "orbislink/update/sha256.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace orbislink::test {

struct FakeGitHub
{
	nlohmann::json releases = nlohmann::json::array();
	std::map<std::string, nlohmann::json> manifests; // by tag
	std::map<std::string, std::string> files;        // by address
	std::vector<std::string> asked;
	std::vector<size_t> limits; // each one's size limit
	long listStatus = 200;
	bool offline = false;

	static std::string address(const std::string &tag, const std::string &file)
	{
		return "https://github.com/NosferatuZodd7/NOVA-HEN/releases/download/" + tag + "/" + file;
	}

	// v<version>-dev.<n>, as NOVA-HEN publishes it. Returns its tag.
	std::string publish(const std::string &version, int n, const std::string &ps4, const std::string &ps5,
		const std::string &protocol = "1.0", const std::string &toolbox = std::string())
	{
		const std::string tag = "v" + version + "-dev." + std::to_string(n);
		nlohmann::json assets = nlohmann::json::array();
		const auto add = [&](const std::string &file, const std::string &digest) {
			assets.push_back({ { "name", file }, { "browser_download_url", address(tag, file) }, { "digest", digest } });
		};
		const auto entry = [&](const std::string &file, const std::string &bytes) {
			files[address(tag, file)] = bytes;
			add(file, "sha256:" + sha256Hex(bytes));
			return nlohmann::json { { "name", file }, { "size", bytes.size() }, { "sha256", sha256Hex(bytes) } };
		};
		manifests[tag] = { { "schema", 1 }, { "name", "nova-hen" }, { "tag", tag }, { "version", version },
			{ "commit", std::string(40, 'a') },
			{ "nova_sdk", { { "commit", std::string(40, 'b') }, { "protocol", protocol } } },
			{ "files", { { "ps4", entry("nova-hen-ps4.elf", ps4) }, { "ps5", entry("nova-hen-ps5.elf", ps5) } } } };
		if(!toolbox.empty())
			manifests[tag]["files"]["toolbox-ps5"] = entry("nova-toolbox-ps5.elf", toolbox);
		add("nova-hen-manifest.json", "sha256:" + std::string(64, 'c'));
		add("LICENSE", "sha256:" + std::string(64, 'd'));
		// Newest first, as GitHub lists them.
		const nlohmann::json release = { { "tag_name", tag }, { "draft", false }, { "prerelease", true },
			{ "html_url", "https://github.com/NosferatuZodd7/NOVA-HEN/releases/tag/" + tag },
			{ "published_at", "2026-01-02T03:04:05Z" }, { "assets", assets } };
		releases.insert(releases.begin(), release);
		return tag;
	}

	// An asset of the release at `index` in the list.
	nlohmann::json &asset(const std::string &file, size_t index = 0)
	{
		for(nlohmann::json &one : releases[index]["assets"])
			if(one["name"] == file)
				return one;
		throw std::runtime_error("no asset " + file);
	}

	HttpResponse answer(const std::string &url, size_t maxBytes)
	{
		asked.push_back(url);
		limits.push_back(maxBytes);
		HttpResponse reply;
		if(offline)
		{
			reply.unreachable = true;
			reply.error = "Could not resolve host";
			return reply;
		}
		reply.transportOk = true;
		reply.status = 404;
		if(url.rfind("https://api.github.com/repos/NosferatuZodd7/NOVA-HEN/releases?", 0) == 0)
		{
			reply.status = listStatus;
			reply.body = releases.dump();
		}
		else if(files.count(url))
		{
			reply.status = 200;
			reply.body = files[url];
		}
		else
			for(const auto &[tag, manifest] : manifests)
				if(url == address(tag, "nova-hen-manifest.json"))
				{
					reply.status = 200;
					reply.body = manifest.dump();
				}
		if(reply.body.size() > maxBytes)
		{
			reply = HttpResponse();
			reply.tooLarge = true;
			reply.error = "response too large";
		}
		return reply;
	}

	// How many times an ELF was asked for.
	int elvesAsked() const
	{
		return static_cast<int>(std::count_if(asked.begin(), asked.end(), [](const std::string &url) {
			return url.size() > 4 && url.compare(url.size() - 4, 4, ".elf") == 0;
		}));
	}
};

} // namespace orbislink::test
