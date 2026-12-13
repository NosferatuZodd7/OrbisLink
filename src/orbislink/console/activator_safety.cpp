// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/console/activator_safety.h"

#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"

#include <map>
#include <sstream>

namespace orbislink {

std::vector<ActivatorService> nexHenServices(const std::string &ini, bool ps5)
{
	// [services] of its config.ini, keys lower-cased.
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
		if(section == "services" && equals != std::string::npos)
			values[toLower(trim(line.substr(0, equals)))] = toLower(trim(line.substr(equals + 1)));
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
	static const Known kKnown[] = {
		{ "elfldr", QT_TRANSLATE_NOOP("Messages", "ELF loader"), 9021, true, false,
			QT_TRANSLATE_NOOP("Messages", "runs any payload sent to it") },
		{ "binsrv", QT_TRANSLATE_NOOP("Messages", "BIN loader"), 9090, true, false,
			QT_TRANSLATE_NOOP("Messages", "runs any payload sent to it") },
		{ "ftpsrv", QT_TRANSLATE_NOOP("Messages", "FTP server"), 2121, true, false,
			QT_TRANSLATE_NOOP("Messages", "reads and writes the console's files") },
		{ "klogsrv", QT_TRANSLATE_NOOP("Messages", "Kernel log"), 3232, true, false,
			QT_TRANSLATE_NOOP("Messages", "shows the console's log") },
		{ "websrv", QT_TRANSLATE_NOOP("Messages", "Web server"), 8080, false, true,
			QT_TRANSLATE_NOOP("Messages", "starts ELFs, and lets anyone on the network browse and download any file") },
		{ "shsrv", QT_TRANSLATE_NOOP("Messages", "Shell server"), 2323, false, true,
			QT_TRANSLATE_NOOP("Messages", "a shell on the console that runs commands and payloads") },
		{ "gdbsrv", QT_TRANSLATE_NOOP("Messages", "Debug server"), 2159, false, true,
			QT_TRANSLATE_NOOP("Messages", "a debugger that attaches to the console's processes") },
		{ "rpcsrv", QT_TRANSLATE_NOOP("Messages", "Discord RPC server"), 8000, false, true,
			QT_TRANSLATE_NOOP("Messages", "tells anyone who asks which game is running") },
	};
	std::vector<ActivatorService> services;
	for(const Known &known : kKnown)
	{
		if(ps5 && std::string(known.key) == "binsrv")
			continue; // the PS4's only
		ActivatorService service;
		service.key = known.key;
		service.name = known.name;
		service.port = known.port;
		service.what = known.what;
		const auto found = values.find(known.key);
		service.fromDefault = found == values.end();
		service.enabled = service.fromDefault ? known.byDefault
			: found->second == "true" || found->second == "1" || found->second == "yes" || found->second == "on";
		service.warn = known.risky && service.enabled;
		services.push_back(service);
	}
	ActivatorService packages;
	packages.name = QT_TRANSLATE_NOOP("Messages", "Package server");
	packages.port = ps5 ? 9090 : 12800;
	packages.enabled = packages.alwaysOn = true;
	packages.what = QT_TRANSLATE_NOOP("Messages", "installs packages it is sent; not a setting");
	services.push_back(packages);
	ActivatorService ipc;
	ipc.name = QT_TRANSLATE_NOOP("Messages", "Daemon IPC");
	ipc.port = 9028;
	ipc.enabled = ipc.alwaysOn = true;
	ipc.what = QT_TRANSLATE_NOOP("Messages", "installs packages and controls nexHEN; it cannot be turned off");
	services.push_back(ipc);
	return services;
}

} // namespace orbislink
