// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The console health and safety panel: nexHEN's services from its
// config.ini (made-up files), and the redaction of a report to share.

#include "orbislink/common/log.h"
#include "orbislink/console/activator_safety.h"
#include "fake_ftp_server.h"
#include "test_support.h"

using namespace orbislink;

namespace {

const ActivatorService *find(const std::vector<ActivatorService> &services, const std::string &key)
{
	for(const ActivatorService &service : services)
		if(service.key == key)
			return &service;
	return nullptr;
}

bool has(const std::string &text, const std::string &part) { return text.find(part) != std::string::npos; }

} // namespace

ORBISLINK_TEST(nexhen_services_at_their_defaults_flag_only_the_command_ipc_red)
{
	const std::vector<ActivatorService> services = nexHenServices("", false);
	for(const ActivatorService &service : services)
	{
		CHECK_EQ(service.warn, service.port == 9028);
		CHECK_EQ(service.caution, service.enabled && service.port != 9028);
	}
	CHECK(find(services, "elfldr")->enabled);
	CHECK(find(services, "elfldr")->fromDefault);
	CHECK(find(services, "binsrv") != nullptr); // the PS4's BIN loader
	CHECK(!find(services, "shsrv")->enabled);
	// The two it always runs come last, not as settings.
	CHECK(services.back().alwaysOn);
	CHECK_EQ(services.back().port, static_cast<uint16_t>(9028));
	CHECK_EQ(services[services.size() - 2].port, static_cast<uint16_t>(12800));
	CHECK(find(nexHenServices("", true), "binsrv") == nullptr);
	CHECK_EQ(nexHenServices("", true)[nexHenServices("", true).size() - 2].port, static_cast<uint16_t>(9090));
}

ORBISLINK_TEST(nexhen_services_turned_on_are_flagged)
{
	const std::string ini = "; made-up settings\n"
							"[overlay]\nshsrv=true\n"
							"[Services]\n"
							"  websrv = TRUE\n"
							"shsrv=1\n"
							"gdbsrv=false\n"
							"rpcsrv=on\n"
							"ftpsrv=false\r\n"
							"[other]\ngdbsrv=true\n";
	const std::vector<ActivatorService> services = nexHenServices(ini, false);
	// Red only for a shell or a debugger; the other services on are amber.
	CHECK(find(services, "shsrv")->warn);
	CHECK(!find(services, "websrv")->warn && find(services, "websrv")->caution);
	CHECK(!find(services, "rpcsrv")->warn && find(services, "rpcsrv")->caution);
	CHECK(!find(services, "gdbsrv")->enabled); // another section's key is not its
	CHECK(!find(services, "gdbsrv")->fromDefault);
	CHECK(!find(services, "ftpsrv")->enabled);
	CHECK(!find(services, "ftpsrv")->warn);
	CHECK(find(services, "elfldr")->enabled && !find(services, "elfldr")->warn);
}

ORBISLINK_TEST(etahen_services_from_its_settings)
{
	std::vector<ActivatorService> services = etaHenServices("");
	CHECK(find(services, "FTP")->enabled && find(services, "FTP")->fromDefault && find(services, "FTP")->caution);
	CHECK_EQ(find(services, "FTP")->port, static_cast<uint16_t>(1337));
	CHECK_EQ(find(services, "Klog")->port, static_cast<uint16_t>(9081));
	for(const char *off : { "Klog", "DPI", "DPI_v2", "discord_rpc" })
		CHECK(!find(services, off)->enabled && !find(services, off)->caution);
	// Always on: the ELF loader (amber) and the command IPC (red), as labels only.
	CHECK_EQ(services[services.size() - 2].port, static_cast<uint16_t>(9021));
	CHECK(services[services.size() - 2].alwaysOn && services[services.size() - 2].caution);
	CHECK_EQ(services.back().port, static_cast<uint16_t>(9028));
	CHECK(services.back().warn);
	services = etaHenServices("; made-up\n[Settings]\nFTP=0\nklog = 1\nDPI_v2=1\ndiscord_rpc=0\r\n");
	CHECK(!find(services, "FTP")->enabled && !find(services, "FTP")->fromDefault);
	CHECK(find(services, "Klog")->enabled && find(services, "Klog")->caution && !find(services, "Klog")->warn);
	CHECK(find(services, "DPI_v2")->enabled);
	CHECK(!find(services, "DPI")->enabled && find(services, "DPI")->fromDefault);
}

// etaHEN 3.0's file has sections, and says which layout it is.
ORBISLINK_TEST(etahen_3_services_from_its_settings)
{
	const std::string meta = "# etaHEN configuration\n\n[meta]\nschema_version=1\n\n";
	CHECK(etaHen3Settings(meta));
	CHECK(!etaHen3Settings("") && !etaHen3Settings("[Settings]\nFTP=1\nschema_version=1\n"));

	// Nothing said: every service off, FTP too.
	std::vector<ActivatorService> services = etaHenServices(meta);
	for(const char *off : { "ftp.autoload", "services.klog_autoload", "services.package_installer_autoload",
			 "services.package_installer_v2_autoload", "app_jailbreak.legacy_cmd_server" })
		CHECK(!find(services, off)->enabled && find(services, off)->fromDefault && !find(services, off)->caution);
	CHECK_EQ(find(services, "ftp.autoload")->port, static_cast<uint16_t>(1337));
	CHECK_EQ(find(services, "services.klog_autoload")->port, static_cast<uint16_t>(9081));
	CHECK_EQ(find(services, "services.package_installer_autoload")->port, static_cast<uint16_t>(9090));
	CHECK_EQ(find(services, "services.package_installer_v2_autoload")->port, static_cast<uint16_t>(12800));
	CHECK(find(services, "services.package_installer_v2_autoload")->what.find("read files") != std::string::npos);
	CHECK_EQ(find(services, "app_jailbreak.legacy_cmd_server")->port, static_cast<uint16_t>(9028));
	CHECK(find(services, "discord_rpc") == nullptr);
	// Always on: the ELF loader it relies on, and the port that shuts it down.
	CHECK_EQ(services.size(), size_t(7));
	CHECK(services[5].alwaysOn && services[5].port == 9021);
	CHECK(services[6].alwaysOn && services[6].caution && services[6].port == 9048);

	services = etaHenServices(meta + "[app_jailbreak]\nenabled=true\nlegacy_cmd_server=true\n[ftp]\nautoload=true\nport=2100\n"
		"[services]\r\nklog_autoload=true\r\npackage_installer_autoload=false\r\npackage_installer_v2_autoload=true\r\n");
	CHECK(find(services, "ftp.autoload")->enabled && !find(services, "ftp.autoload")->fromDefault);
	CHECK_EQ(find(services, "ftp.autoload")->port, static_cast<uint16_t>(2100));
	CHECK(find(services, "services.klog_autoload")->enabled);
	CHECK(!find(services, "services.package_installer_autoload")->enabled);
	CHECK(find(services, "services.package_installer_v2_autoload")->enabled);
	// It answers the console alone: never red.
	CHECK(find(services, "app_jailbreak.legacy_cmd_server")->enabled);
	for(const ActivatorService &service : services)
		CHECK(!service.warn);

	// The old file's keys say nothing here, nor does a port that is none.
	for(const char *port : { "0", "65536", "-1", "x", "" })
	{
		services = etaHenServices(meta + "[Settings]\nFTP=1\nDPI_v2=1\n[ftp]\nport=" + port + "\n");
		CHECK(!find(services, "ftp.autoload")->enabled);
		CHECK_EQ(find(services, "ftp.autoload")->port, static_cast<uint16_t>(1337));
		CHECK(!find(services, "services.package_installer_v2_autoload")->enabled);
	}
}

ORBISLINK_TEST(a_report_to_share_hides_addresses_ids_and_names)
{
	const std::string report =
		"Address          192.0.2.10\n"
		"  eth0  198.51.100.7  mask 255.255.255.0\n"
		"  lo  127.0.0.1\n"
		"  v6  2001:db8::1 and 2001:db8:0:0:0:0:0:2\n"
		"bind 0.0.0.0\n"
		"mac 00:11:22:33:44:55 and 00-11-22-33-44-66\n"
		"host-id 1122334455AA, psid 0123456789abcdef0123456789abcdef\n"
		"account 1234567890123456789 and AAECAwQFBgc=\n"
		"mail someone@example.com\n"
		"Log              /" "home/someone/.local/share/orbislink/orbislink.log\n"
		"Data             C:\\" "Users\\someone\\AppData\\Roaming\\OrbisLink\n"
		"Name             Living Room PS4\n"
		"\"rp_key\":\"abcdef\"\n"
		"Qt 6.4.2, kernel 10.0.19045.1234, at 12:34:56, orbislink::AppController, sha 3f2a\n";
	const std::string out = redactForSharing(report, { "Living Room PS4", "someone", "x" });
	for(const char *secret : { "192.0.2.10", "198.51.100.7", "2001:db8", "00:11:22", "00-11-22", "1122334455AA",
			 "0123456789abcdef", "1234567890123456789", "AAECAwQFBgc=", "example.com", "someone", "Living Room",
			 "abcdef\"" })
	{
		if(has(out, secret))
			std::fprintf(stderr, "  still there: %s\n", secret);
		CHECK(!has(out, secret));
	}
	// What says nothing about anyone stays.
	for(const char *kept : { "127.0.0.1", "255.255.255.0", "0.0.0.0", "Qt 6.4.2", "10.0.19045.1234", "12:34:56",
			 "orbislink::AppController", "/" "home/[user]/.local", "\\[user]\\AppData", "[mac]", "[ip]", "[id]", "[name]", "[email]" })
	{
		if(!has(out, kept))
			std::fprintf(stderr, "  missing: %s\n", kept);
		CHECK(has(out, kept));
	}
}

// Redacted line by line: a long line next to a short one does not take the short one's redaction with it.
ORBISLINK_TEST(redact_for_sharing_goes_line_by_line)
{
	// Long enough to overflow a recursive regex even on an 8 MB stack.
	const std::string report = std::string(65536, 'a') + "@\naddress 192.0.2.10\n";
	const std::string out = redactForSharing(report);
	CHECK(!has(out, "192.0.2.10"));
	CHECK(has(out, "address [ip]\n"));
	CHECK(has(out, "(line left out: it could not be redacted)\n"));
}

// etaHEN's own settings file first, its multi-firmware port's when that one
// is not there; a read that fails stops there. Through a real FtpClient,
// with and without SIZE on the server.
ORBISLINK_TEST(an_activator_settings_file_is_read_from_the_one_in_use)
{
	for(const bool noSize : { false, true })
	{
		test::FakeFtpServer server;
		server.start();
		test::FakeFtpServer::Faults faults;
		faults.noSize = noSize;
		server.setFaults(faults);
		FtpClient::Config config;
		config.host = "127.0.0.1";
		config.port = server.port();
		config.maxRetries = 1;
		FtpClient ftp(config);
		const std::vector<std::string> files = { kEtaHenConfigPath, kEtaHenPortConfigPath };
		std::vector<uint8_t> bytes;
		std::string readPath;

		// Neither there: "not there", about the last one asked.
		FtpResult read = readActivatorSettings(ftp, files, &bytes, &readPath);
		CHECK(!read.ok && read.final);
		CHECK_EQ(readPath, std::string(kEtaHenPortConfigPath));

		server.makeFolder("/data/etaHEN");
		server.putFile(kEtaHenPortConfigPath, "[Settings]\nFTP=0\n");
		read = readActivatorSettings(ftp, files, &bytes, &readPath);
		CHECK(read.ok);
		CHECK_EQ(readPath, std::string(kEtaHenPortConfigPath));
		CHECK_EQ(std::string(bytes.begin(), bytes.end()), std::string("[Settings]\nFTP=0\n"));

		server.putFile(kEtaHenConfigPath, "[Settings]\nFTP=1\n");
		read = readActivatorSettings(ftp, files, &bytes, &readPath);
		CHECK(read.ok);
		CHECK_EQ(readPath, std::string(kEtaHenConfigPath));
		CHECK_EQ(std::string(bytes.begin(), bytes.end()), std::string("[Settings]\nFTP=1\n"));

		// There, and unreadable: not taken for missing, so the port's file is not read in its place.
		faults.brokenRead = true;
		server.setFaults(faults);
		read = readActivatorSettings(ftp, files, &bytes, &readPath);
		CHECK(!read.ok && !read.final);
		CHECK_EQ(readPath, std::string(kEtaHenConfigPath));
	}
}

TEST_MAIN()
