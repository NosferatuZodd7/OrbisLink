// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <map>

namespace orbislink::provider {

// NOVA-SDK's ConsoleProvider vocabulary (its docs/PROVIDER.md), mirrored word
// for word until the SDK publishes the interface; then the SDK's replaces it.
enum class Capability : uint8_t { Install, Uninstall, InstallQueue, Status, Events, RestMode, Klog, Saves, Files, Notify };
inline constexpr std::array<Capability, 10> kAllCapabilities = { Capability::Install, Capability::Uninstall,
	Capability::InstallQueue, Capability::Status, Capability::Events, Capability::RestMode, Capability::Klog,
	Capability::Saves, Capability::Files, Capability::Notify };
// "install", "uninstall", "installQueue", "status", "events", "restMode", "klog", "saves", "files", "notify".
const char *toString(Capability capability);

// Untested: the payload's version is not one OrbisLink was checked against.
enum class Support : uint8_t { Supported, Unsupported, Untested };
// "supported", "unsupported", "untested".
const char *toString(Support support);

enum class ErrorKind : uint8_t { NotSupported, VersionUntested, Unreachable, AuthRequired, ProviderChanged, Failed };
// "notSupported", "versionUntested", "unreachable", "authRequired", "providerChanged", "failed".
const char *toString(ErrorKind kind);

using CapabilityMap = std::map<Capability, Support>; // always all ten

} // namespace orbislink::provider
