# SPDX-License-Identifier: AGPL-3.0-or-later
#
# A build without ORBISLINK_WITH_PAYLOAD_FETCH (the stable releases) has none
# of it: the app holds no address of Titan Core's, a kstuff's, etaHEN's or nexHEN's
# releases. Nor of NOVA-HEN's (REPOSITORIES), without ORBISLINK_WITH_NOVA.
#   cmake -DBINARY=<orbislink-gui> [-DREPOSITORIES=<regex>] -P no_payload_fetch.cmake
if(NOT REPOSITORIES)
	set(REPOSITORIES "EchoStretch/kstuff|Pharaoh2k/kstuff|devchmod/TITAN-CORE|ItsJokerZz/nexHEN|etaHEN/etaHEN")
endif()
file(STRINGS "${BINARY}" found REGEX "api\\.github\\.com/repos/(${REPOSITORIES})")
if(found)
	message(FATAL_ERROR "The app holds the tools' release addresses, so it was built with them: ${found}")
endif()
# NOVA's functions neither: free space and notices on the console's screen, by
# their names on the wire and a text of the controller's. (The interface's QML
# is the same file in every build, and nothing there opens NOVA's parts.)
if(NOVA_FUNCTIONS)
	foreach(encoding UTF-8 UTF-16LE)
		file(STRINGS "${BINARY}" found ENCODING ${encoding} REGEX "storage\\.getSpace|storage\\.space|console\\.notify|This NOVA has the function")
		if(found)
			message(FATAL_ERROR "The app holds NOVA's free space or notices, so it was built with them: ${found}")
		endif()
	endforeach()
endif()
message(STATUS "No tool release address in ${BINARY}.")
