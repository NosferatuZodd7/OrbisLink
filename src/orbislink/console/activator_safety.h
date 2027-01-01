// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What an activator leaves listening on the network, from its own settings
// file, read only (docs/NEXHEN_STUDY.md §2 and §5). No service found there
// asks who connects: none of them was found to authenticate, so the ones
// that run code, open a shell or hand out files are flagged.

#include "orbislink/ftp/ftp_client.h"

#include <cstdint>
#include <string>
#include <vector>

namespace orbislink {

struct ActivatorService
{
	std::string key;   // its key in the settings file ("shsrv"); "" for a service the file does not list
	std::string name;  // English, marked for translation
	uint16_t port = 0;
	bool enabled = false;
	bool fromDefault = false; // not in the file: its default
	bool alwaysOn = false;    // not a setting: it always runs
	// Red: on, and it gives anyone on the network a shell, a debugger or the
	// command channel that launches and stops apps. Amber (caution): any
	// other service that is on; none of them asks who connects.
	bool warn = false;
	bool caution = false;
	std::string what;         // what it gives anyone on the network (English, marked for translation)
};

// Where nexHEN keeps its settings (/data is /user/data on a PS5).
constexpr const char *kNexHenConfigPath = "/data/nexHEN/config.ini";
// etaHEN's settings, and the file its multi-firmware port uses instead.
constexpr const char *kEtaHenConfigPath = "/data/etaHEN/config.ini";
constexpr const char *kEtaHenPortConfigPath = "/data/etaHEN/config-multifw-experimental.ini";

// nexHEN's network services from its config.ini ([services]: elfldr,
// binsrv on a PS4, ftpsrv, klogsrv, websrv, shsrv, gdbsrv, rpcsrv; a key
// that is missing is its default), then the two it always runs (its package
// server and its daemon's IPC). `true`, `1`, `yes` and `on` are on.
std::vector<ActivatorService> nexHenServices(const std::string &ini, bool ps5);

// Whether etaHEN's config.ini is 3.0's, with sections ([meta] schema_version).
bool etaHen3Settings(const std::string &ini);

// etaHEN's network services from its config.ini (FTP, Klog, DPI, DPI_v2,
// discord_rpc; `1` is on, a key that is missing is its default), then the
// two it always runs (the ELF loader it relies on and its command IPC). From
// 3.0's: "<section>.<key>" each, all off by default, its command IPC one of
// them; then the ELF loader and the port that shuts it down.
std::vector<ActivatorService> etaHenServices(const std::string &ini);

// The first of `paths` that is on the console, at most 64 KiB of it read into
// memory (etaHEN's file, then its multi-firmware port's). A failure other
// than "not there" stops it: that file may be the one in use. `readPath` is
// the file the result is about.
FtpResult readActivatorSettings(FtpClient &ftp, const std::vector<std::string> &paths,
	std::vector<uint8_t> *bytes, std::string *readPath);

} // namespace orbislink
