// SPDX-License-Identifier: AGPL-3.0-or-later
//
// What any jailbroken console with an FTP server offers, always there and
// the last step of every fallback: files over FTP (a package sent there is
// installed on the console by hand), and the kernel log on the Logs page's
// port. It asks nothing of the console: FTP's state comes from the status
// check.

#include "orbislink/common/tr.h"
#include "orbislink/console/console_manager.h"
#include "orbislink/providers/console_provider.h"

namespace orbislink::provider {
namespace {

class GenericProvider : public ConsoleProvider
{
public:
	std::string id() const override { return "generic"; }
	std::string displayName() const override { return QT_TRANSLATE_NOOP("Messages", "FTP and install by hand"); }
	std::string versionsChecked() const override { return std::string(); }

	ProviderReport detect(const ProviderFacts &facts) override
	{
		ProviderReport report = emptyReport(id(), displayName());
		report.present = true;
		const FtpServerInfo server = ftpServerFromGreeting(facts.ftpGreeting);
		report.version = server.name.empty() ? std::string() : server.name
				+ (server.version.empty() ? std::string() : " " + server.version);
		report.detectedBy = QT_TRANSLATE_NOOP("Messages", "Always there: the last step of every fallback.");
		CapabilityInfo &files = report.capabilities[Capability::Files];
		files.support = Support::Supported;
		files.port = facts.ftpPort;
		files.reach = facts.ftpOk ? Reach::Answered : Reach::Silent;
		files.note = facts.ftpOk ? std::string() : QT_TRANSLATE_NOOP("Messages", "FTP did not answer.");
		CapabilityInfo &klog = report.capabilities[Capability::Klog];
		klog.support = Support::Supported;
		klog.port = facts.klogPort;
		report.capabilities[Capability::Install].note = QT_TRANSLATE_NOOP("Messages",
			"By hand: send the package over FTP and install it on the console.");
		return report;
	}
};

} // namespace

std::unique_ptr<ConsoleProvider> makeGenericProvider(const ProviderTarget &)
{
	return std::make_unique<GenericProvider>();
}

} // namespace orbislink::provider
