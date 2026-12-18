// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/console/activator_safety.h"

#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"

#include <map>
#include <sstream>

namespace orbislink {

namespace {

// The keys of an ini file, lower-cased: those of `wanted` ("" for any section).
std::map<std::string, std::string> iniValues(const std::string &ini, const std::string &wanted)
{
	std::map<std::string, std::string> values;
	std::istringstream lines(ini);
	std::string line, section;
	while(std::getline(lines, line))
	{
		line = trim(line);
		if(line.empty() || line[0] == ';' || line[0] == '#')
			continue;
		if(line.front() == '[' && line.back() == ']')
		{
			section = toLower(trim(line.substr(1, line.size() - 2)));
			continue;
		}
		const size_t equals = line.find('=');
		if((wanted.empty() || section == wanted) && equals != std::string::npos)
			values[toLower(trim(line.substr(0, equals)))] = toLower(trim(line.substr(equals + 1)));
	}
	return values;
}

struct Known
{
	const char *key;
	const char *name;
	uint16_t port;
	bool byDefault;
	bool risky;
	const char *what;
};

ActivatorService fromSetting(const Known &known, const std::map<std::string, std::string> &values)
{
	ActivatorService service;
	service.key = known.key;
	service.name = known.name;
	service.port = known.port;
	service.what = known.what;
	const auto found = values.find(toLower(known.key));
	service.fromDefault = found == values.end();
	service.enabled = service.fromDefault ? known.byDefault
		: found->second == "true" || found->second == "1" || found->second == "yes" || found->second == "on";
	service.warn = known.risky && service.enabled;
	service.caution = service.enabled && !service.warn;
	return service;
}

ActivatorService alwaysOn(const char *name, uint16_t port, bool risky, const char *what)
{
	ActivatorService service;
	service.name = name;
	service.port = port;
	service.enabled = service.alwaysOn = true;
	service.warn = risky;
	service.caution = !risky;
	service.what = what;
	return service;
}

} // namespace

std::vector<ActivatorService> nexHenServices(const std::string &ini, bool ps5)
{
	const std::map<std::string, std::string> values = iniValues(ini, "services");
	static const Known kKnown[] = {
		{ "elfldr", QT_TRANSLATE_NOOP("Messages", "ELF loader"), 9021, true, false,
			QT_TRANSLATE_NOOP("Messages", "runs any payload sent to it") },
		{ "binsrv", QT_TRANSLATE_NOOP("Messages", "BIN loader"), 9090, true, false,
			QT_TRANSLATE_NOOP("Messages", "runs any payload sent to it") },
		{ "ftpsrv", QT_TRANSLATE_NOOP("Messages", "FTP server"), 2121, true, false,
			QT_TRANSLATE_NOOP("Messages", "reads and writes the console's files") },
		{ "klogsrv", QT_TRANSLATE_NOOP("Messages", "Kernel log"), 3232, true, false,
			QT_TRANSLATE_NOOP("Messages", "shows the console's log") },
		{ "websrv", QT_TRANSLATE_NOOP("Messages", "Web server"), 8080, false, false,
			QT_TRANSLATE_NOOP("Messages", "starts ELFs, and lets anyone on the network browse and download any file") },
		{ "shsrv", QT_TRANSLATE_NOOP("Messages", "Shell server"), 2323, false, true,
			QT_TRANSLATE_NOOP("Messages", "a shell on the console that runs commands and payloads") },
		{ "gdbsrv", QT_TRANSLATE_NOOP("Messages", "Debug server"), 2159, false, true,
			QT_TRANSLATE_NOOP("Messages", "a debugger that attaches to the console's processes") },
		{ "rpcsrv", QT_TRANSLATE_NOOP("Messages", "Discord RPC server"), 8000, false, false,
			QT_TRANSLATE_NOOP("Messages", "tells anyone who asks which game is running") },
	};
	std::vector<ActivatorService> services;
	for(const Known &known : kKnown)
		if(!(ps5 && std::string(known.key) == "binsrv")) // the PS4's only
			services.push_back(fromSetting(known, values));
	services.push_back(alwaysOn(QT_TRANSLATE_NOOP("Messages", "Package server"), ps5 ? 9090 : 12800, false,
		QT_TRANSLATE_NOOP("Messages", "installs packages it is sent; not a setting")));
	// Red: it launches payloads with no password, on every interface (docs/NEXHEN_STUDY.md §4).
	services.push_back(alwaysOn(QT_TRANSLATE_NOOP("Messages", "Daemon IPC"), 9028, true,
		QT_TRANSLATE_NOOP("Messages", "launches payloads, installs packages and changes nexHEN's settings for anyone "
									  "on the network; it cannot be turned off")));
	return services;
}

std::vector<ActivatorService> etaHenServices(const std::string &ini)
{
	const std::map<std::string, std::string> values = iniValues(ini, "");
	static const Known kKnown[] = {
		{ "FTP", QT_TRANSLATE_NOOP("Messages", "FTP server"), 1337, true, false,
			QT_TRANSLATE_NOOP("Messages", "reads and writes the console's files") },
		{ "Klog", QT_TRANSLATE_NOOP("Messages", "Kernel log"), 9081, false, false,
			QT_TRANSLATE_NOOP("Messages", "shows the console's log") },
		{ "DPI", QT_TRANSLATE_NOOP("Messages", "Package installer"), 9090, false, false,
			QT_TRANSLATE_NOOP("Messages", "installs packages from any address it is sent") },
		{ "DPI_v2", QT_TRANSLATE_NOOP("Messages", "Package installer web page"), 12800, false, false,
			QT_TRANSLATE_NOOP("Messages", "installs packages from a web page anyone on the network can open") },
		{ "discord_rpc", QT_TRANSLATE_NOOP("Messages", "Discord RPC server"), 8000, false, false,
			QT_TRANSLATE_NOOP("Messages", "tells anyone who asks which game is running") },
	};
	std::vector<ActivatorService> services;
	for(const Known &known : kKnown)
		services.push_back(fromSetting(known, values));
	services.push_back(alwaysOn(QT_TRANSLATE_NOOP("Messages", "ELF loader"), 9021, false,
		QT_TRANSLATE_NOOP("Messages", "runs any payload sent to it; not a setting")));
	services.push_back(alwaysOn(QT_TRANSLATE_NOOP("Messages", "Command IPC"), 9028, true,
		QT_TRANSLATE_NOOP("Messages", "launches and stops apps and controls etaHEN; it cannot be turned off")));
	return services;
}

FtpResult readActivatorSettings(FtpClient &ftp, const std::vector<std::string> &paths,
	std::vector<uint8_t> *bytes, std::string *readPath)
{
	FtpResult read = FtpResult::failure("no settings file to read");
	for(const std::string &path : paths)
	{
		*readPath = path;
		// No SIZE first: some console servers do not know it.
		read = ftp.read(path, 0, 64 * 1024, bytes);
		if(read.ok || !read.final)
			break;
	}
	return read;
}

} // namespace orbislink
