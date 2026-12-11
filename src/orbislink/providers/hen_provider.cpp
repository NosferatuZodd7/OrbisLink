// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/providers/hen_provider.h"

#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"
#include "orbislink/console/console_manager.h"
#include "orbislink/net/klog_client.h"

namespace orbislink {

const char *providerIdName(ProviderId id)
{
	switch(id)
	{
		case ProviderId::Nova: return "nova";
		case ProviderId::GoldHen: return "goldhen";
		case ProviderId::EtaHen: return "etahen";
		case ProviderId::NexHen: return "nexhen";
		case ProviderId::Generic: break;
	}
	return "generic";
}

const char *capabilityStatusName(CapabilityStatus status)
{
	switch(status)
	{
		case CapabilityStatus::Available: return "available";
		case CapabilityStatus::Unavailable: return "unavailable";
		case CapabilityStatus::Unchecked: return "unchecked";
		case CapabilityStatus::Unsupported: break;
	}
	return "unsupported";
}

const Capability *CapabilityManifest::find(const std::string &id) const
{
	for(const Capability &item : items)
		if(item.id == id)
			return &item;
	return nullptr;
}

CapabilityResult IHenProvider::require(const std::string &capability) const
{
	CapabilityResult result;
	const CapabilityManifest manifest = capabilities();
	const Capability *item = manifest.find(capability);
	if(!item)
	{
		result.reason = QT_TRANSLATE_NOOP("Messages", "This environment does not offer it.");
		return result;
	}
	result.reason = item->reason;
	switch(item->status)
	{
		case CapabilityStatus::Available: result.status = CapabilityResult::Status::Ok; break;
		case CapabilityStatus::Unavailable: result.status = CapabilityResult::Status::Unavailable; break;
		case CapabilityStatus::Unchecked: result.status = CapabilityResult::Status::Unchecked; break;
		case CapabilityStatus::Unsupported: result.status = CapabilityResult::Status::Unsupported; break;
	}
	return result;
}

ProviderFacts providerFactsFrom(const ConsoleStatus &status, bool ps5, uint16_t installerPort,
	const std::string &henFolder)
{
	ProviderFacts facts;
	facts.ps5 = ps5;
	facts.ftpOk = status.ftp.state == ServiceState::Available;
	facts.ftpPort = facts.ftpOk ? status.ftpPort : 0;
	facts.ftpGreeting = facts.ftpOk ? status.ftp.detail : std::string();
	facts.installerOk = status.installer.state == ServiceState::Available;
	facts.installerPort = installerPort;
	facts.installerKind = status.installerKind;
	facts.henFolder = henFolder;
	facts.nova = status.nova;
	return facts;
}

namespace {

Capability make(const std::string &id, CapabilityStatus status, uint16_t port, const std::string &reason)
{
	Capability item;
	item.id = id;
	item.status = status;
	item.port = port;
	item.reason = reason;
	return item;
}

// Builds the manifest from the facts; each environment says its own ports
// and what it offers on top.
class FactsProvider : public IHenProvider
{
public:
	explicit FactsProvider(ProviderFacts facts) : facts_(std::move(facts)) {}

	CapabilityManifest capabilities() const override
	{
		CapabilityManifest manifest;
		manifest.items.push_back(facts_.ftpOk
			? make("ftp", CapabilityStatus::Available, facts_.ftpPort, std::string())
			: make("ftp", CapabilityStatus::Unavailable, 0, QT_TRANSLATE_NOOP("Messages", "FTP did not answer.")));
		manifest.items.push_back(rpiInstall());
		manifest.items.push_back(make("etahen_dpi_install", CapabilityStatus::Unsupported, 0,
			QT_TRANSLATE_NOOP("Messages", "Only etaHEN offers it.")));
		manifest.items.push_back(make("nexhen_install", CapabilityStatus::Unsupported, 0,
			QT_TRANSLATE_NOOP("Messages", "Only nexHEN offers it.")));
		manifest.items.push_back(klogPort() != 0
			? make("klog", CapabilityStatus::Unchecked, klogPort(),
				QT_TRANSLATE_NOOP("Messages", "Not knocked on by the status check: the Logs page connects to it."))
			: make("klog", CapabilityStatus::Unchecked, 0,
				QT_TRANSLATE_NOOP("Messages", "Its port is not known for this environment.")));
		manifest.items.push_back(loaderPort() != 0
			? make("elf_loader", CapabilityStatus::Unchecked, loaderPort(),
				QT_TRANSLATE_NOOP("Messages", "Not knocked on by the status check: the Payloads page sends to it."))
			: make("elf_loader", CapabilityStatus::Unchecked, 0,
				QT_TRANSLATE_NOOP("Messages", "Its port is not known for this environment.")));
		manifest.items.push_back(make("nova_bridge", CapabilityStatus::Unsupported, kNovaBridgePort,
			QT_TRANSLATE_NOOP("Messages", "No NOVA Bridge answered on its port.")));
		manifest.items.push_back(make("nova_pairing", CapabilityStatus::Unsupported, 0,
			QT_TRANSLATE_NOOP("Messages", "Needs the NOVA Bridge.")));
		adjust(&manifest);
		return manifest;
	}

protected:
	virtual uint16_t klogPort() const { return kKlogDefaultPort; }
	virtual uint16_t loaderPort() const { return facts_.ps5 ? 9021 : 9090; }
	virtual void adjust(CapabilityManifest *) const {}

	// The Remote Package Installer API: what answered on the installer port,
	// unless the probe told it is another installer.
	virtual Capability rpiInstall() const
	{
		const std::string &kind = facts_.installerKind;
		if(facts_.installerOk && (kind == "rpi" || kind.empty()))
			return make("rpi_install", CapabilityStatus::Available, facts_.installerPort,
				kind.empty() ? QT_TRANSLATE_NOOP("Messages", "Something answers on its port; which installer "
					"was not told apart.") : std::string());
		if(facts_.installerOk)
			return make("rpi_install", CapabilityStatus::Unsupported, facts_.installerPort,
				QT_TRANSLATE_NOOP("Messages", "Another installer answers on its port."));
		return make("rpi_install", CapabilityStatus::Unavailable, facts_.installerPort,
			QT_TRANSLATE_NOOP("Messages", "The Remote Package Installer did not answer."));
	}

	static void replace(CapabilityManifest *manifest, Capability item)
	{
		for(Capability &existing : manifest->items)
			if(existing.id == item.id)
			{
				existing = std::move(item);
				return;
			}
		manifest->items.push_back(std::move(item));
	}

	std::string greetingVersion(const char *hen) const { return henVersionInGreeting(facts_.ftpGreeting, hen); }

	ProviderFacts facts_;
};

class GoldHenProvider : public FactsProvider
{
public:
	using FactsProvider::FactsProvider;
	ProviderInfo info() const override
	{
		ProviderInfo info;
		info.id = ProviderId::GoldHen;
		info.name = "GoldHEN";
		info.version = greetingVersion("GoldHEN");
		info.detectedBy = ftpServerFromGreeting(facts_.ftpGreeting).name == "GoldHEN"
			? QT_TRANSLATE_NOOP("Messages", "Its FTP server's greeting.")
			: QT_TRANSLATE_NOOP("Messages", "Its folder in /data, over FTP.");
		return info;
	}

protected:
	// GoldHEN's BinLoader (payload_layout.h).
	uint16_t loaderPort() const override { return 9090; }
};

class EtaHenProvider : public FactsProvider
{
public:
	using FactsProvider::FactsProvider;
	ProviderInfo info() const override
	{
		ProviderInfo info;
		info.id = ProviderId::EtaHen;
		info.name = "etaHEN";
		info.version = greetingVersion("etaHEN");
		info.detectedBy = ftpServerFromGreeting(facts_.ftpGreeting).name == "etaHEN"
			? QT_TRANSLATE_NOOP("Messages", "Its FTP server's greeting.")
			: facts_.henFolder == "etaHEN" ? QT_TRANSLATE_NOOP("Messages", "Its folder in /data, over FTP.")
										   : QT_TRANSLATE_NOOP("Messages", "Its DPI v2 installer answered.");
		return info;
	}

protected:
	uint16_t klogPort() const override { return kKlogEtaHenPort; }
	uint16_t loaderPort() const override { return 9021; }
	void adjust(CapabilityManifest *manifest) const override
	{
		replace(manifest, facts_.installerKind == "dpi_v2"
			? make("etahen_dpi_install", CapabilityStatus::Available, facts_.installerPort, std::string())
			: make("etahen_dpi_install", CapabilityStatus::Unavailable, facts_.installerPort,
				QT_TRANSLATE_NOOP("Messages", "etaHEN's DPI v2 installer did not answer.")));
	}
};

// nexHEN: told apart only by its package server (GET /state answers with its
// queue, and GET elsewhere is refused with 405). Its other services
// (klogsrv on 3232, ftpsrv on 2121) are other payloads' too.
class NexHenProvider : public FactsProvider
{
public:
	using FactsProvider::FactsProvider;
	ProviderInfo info() const override
	{
		ProviderInfo info;
		info.id = ProviderId::NexHen;
		info.name = "nexHEN";
		info.detectedBy = QT_TRANSLATE_NOOP("Messages", "Its package server answered.");
		return info;
	}

protected:
	uint16_t loaderPort() const override { return 0; } // not verified
	Capability rpiInstall() const override
	{
		return make("rpi_install", CapabilityStatus::Unsupported, facts_.installerPort,
			QT_TRANSLATE_NOOP("Messages", "nexHEN does not offer the Remote Package Installer API; its own "
				"package server installs instead."));
	}
	void adjust(CapabilityManifest *manifest) const override
	{
		replace(manifest, make("nexhen_install", CapabilityStatus::Available, facts_.installerPort, std::string()));
	}
};

class GenericProvider : public FactsProvider
{
public:
	using FactsProvider::FactsProvider;
	ProviderInfo info() const override
	{
		ProviderInfo info;
		info.id = ProviderId::Generic;
		info.name = QT_TRANSLATE_NOOP("Messages", "Unknown");
		const FtpServerInfo server = ftpServerFromGreeting(facts_.ftpGreeting);
		info.detectedBy = !facts_.ftpOk && !facts_.installerOk
			? QT_TRANSLATE_NOOP("Messages", "Nothing answered yet.")
			: QT_TRANSLATE_NOOP("Messages", "No check told the environment apart.");
		if(!server.name.empty())
			info.detectedBy += " (FTP: " + server.name + ")";
		return info;
	}
};

// The Bridge said hello: what it runs on (the inner environment) keeps its
// own services; the Bridge's rows say what it adds.
class NovaProvider : public IHenProvider
{
public:
	NovaProvider(NovaHello hello, bool pairingBuilt, std::unique_ptr<IHenProvider> inner)
		: hello_(std::move(hello)), pairingBuilt_(pairingBuilt), inner_(std::move(inner))
	{
	}

	ProviderInfo info() const override
	{
		ProviderInfo info;
		info.id = ProviderId::Nova;
		info.name = "NOVA Bridge";
		info.version = hello_.bridgeVersion;
		info.detectedBy = std::string(QT_TRANSLATE_NOOP("Messages", "Its hello event")) + " (port "
			+ std::to_string(hello_.port) + (hello_.provider.empty() ? "" : ", " + hello_.provider) + ")";
		return info;
	}

	CapabilityManifest capabilities() const override
	{
		CapabilityManifest manifest = inner_->capabilities();
		for(Capability &item : manifest.items)
		{
			if(item.id == "nova_bridge")
			{
				item.status = CapabilityStatus::Available;
				item.port = hello_.port;
				item.reason.clear();
			}
			else if(item.id == "nova_pairing" && pairingBuilt_)
			{
				item.status = CapabilityStatus::Available;
				item.port = hello_.port;
				item.reason.clear();
			}
			else if(item.id == "nova_pairing")
			{
				item.status = CapabilityStatus::Unavailable;
				item.reason = QT_TRANSLATE_NOOP("Messages", "This build of OrbisLink has no NOVA support.");
			}
		}
		return manifest;
	}

private:
	NovaHello hello_;
	bool pairingBuilt_;
	std::unique_ptr<IHenProvider> inner_;
};

} // namespace

std::unique_ptr<IHenProvider> detectProvider(const ProviderFacts &facts)
{
	if(facts.nova.found)
	{
		ProviderFacts underneath = facts;
		underneath.nova = NovaHello();
		return std::make_unique<NovaProvider>(facts.nova, facts.novaPairingBuilt, detectProvider(underneath));
	}
	if(facts.installerKind == "nexhen")
		return std::make_unique<NexHenProvider>(facts);
	const std::string server = ftpServerFromGreeting(facts.ftpGreeting).name;
	if(server == "etaHEN" || facts.henFolder == "etaHEN" || facts.installerKind == "dpi_v2")
		return std::make_unique<EtaHenProvider>(facts);
	if(server == "GoldHEN" || facts.henFolder == "GoldHEN")
		return std::make_unique<GoldHenProvider>(facts);
	return std::make_unique<GenericProvider>(facts);
}

} // namespace orbislink
