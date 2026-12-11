// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/providers/nova_probe.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace orbislink {

struct ConsoleStatus;

// Which homebrew environment the console in use runs, as far as this app's
// own checks can tell (no check of its own: it reads what the service checks
// already found). See docs/NOVA_INTEGRATION.md.
enum class ProviderId { Nova, GoldHen, EtaHen, NexHen, Generic };

// "nova", "goldhen", "etahen", "nexhen", "generic".
const char *providerIdName(ProviderId id);

struct ProviderInfo
{
	ProviderId id = ProviderId::Generic;
	std::string name;       // "GoldHEN", "NOVA Bridge", …
	std::string version;    // "" when nothing said it
	std::string detectedBy; // which check told it apart (English, for the log and the panel)
};

// Available: checked, and it answered. Unavailable: the environment has it,
// but it did not answer (or is not usable yet). Unsupported: this
// environment does not offer it. Unchecked: the environment is known to
// offer it, but the status check does not knock on it.
enum class CapabilityStatus { Available, Unavailable, Unsupported, Unchecked };

const char *capabilityStatusName(CapabilityStatus status);

struct Capability
{
	std::string id;    // "ftp", "rpi_install", "etahen_dpi_install", "nexhen_install", "klog",
	                   // "elf_loader", "nova_bridge", "nova_pairing"
	CapabilityStatus status = CapabilityStatus::Unsupported;
	uint16_t port = 0; // where it listens, when known
	std::string reason; // why it is not available (English, marked for translation)

	bool supported() const { return status != CapabilityStatus::Unsupported; }
	bool available() const { return status == CapabilityStatus::Available; }
};

struct CapabilityManifest
{
	std::vector<Capability> items;
	// nullptr when the manifest does not list it.
	const Capability *find(const std::string &id) const;
};

// What a caller gets when it asks to use a capability: never a success the
// environment did not show.
struct CapabilityResult
{
	enum class Status { Ok, Unsupported, Unavailable, Unchecked };
	Status status = Status::Unsupported;
	std::string reason;
	bool ok() const { return status == Status::Ok; }
};

// What the existing checks found, the only input of the detection.
struct ProviderFacts
{
	bool ps5 = false;
	bool ftpOk = false;
	uint16_t ftpPort = 0;
	std::string ftpGreeting;
	bool installerOk = false;
	uint16_t installerPort = 0;
	std::string installerKind; // RpiClient::kindName(): "rpi", "dpi_v2", "prospero", "nexhen", ""
	std::string henFolder;     // the enabler's folder found in /data over FTP ("GoldHEN", "etaHEN"), or ""
	NovaHello nova;
	bool novaPairingBuilt = false; // this build pairs with the Bridge (ORBISLINK_WITH_NOVA)
};

// The facts a console's status carries; `henFolder` comes from the FTP listing.
ProviderFacts providerFactsFrom(const ConsoleStatus &status, bool ps5, uint16_t installerPort,
	const std::string &henFolder);

class IHenProvider
{
public:
	virtual ~IHenProvider() = default;
	virtual ProviderInfo info() const = 0;
	virtual CapabilityManifest capabilities() const = 0;

	// Ok only when the manifest has it available.
	CapabilityResult require(const std::string &capability) const;
};

// The adapter for what the facts show: NOVA Bridge (it said hello), nexHEN
// (its package server answered), etaHEN, GoldHEN (FTP greeting, /data folder
// or etaHEN's DPI v2), else the generic one.
std::unique_ptr<IHenProvider> detectProvider(const ProviderFacts &facts);

} // namespace orbislink
