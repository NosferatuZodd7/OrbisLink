# SPDX-License-Identifier: AGPL-3.0-or-later
#
# A build without ORBISLINK_WITH_PAYLOAD_FETCH (the stable releases) has none
# of it: the app holds no address of Titan Core's, kstuff-lite's or etaHEN's
# releases.
#   cmake -DBINARY=<orbislink-gui> -P no_payload_fetch.cmake
file(STRINGS "${BINARY}" found REGEX "api\\.github\\.com/repos/(EchoStretch/kstuff-lite|devchmod/TITAN-CORE|etaHEN/etaHEN)")
if(found)
	message(FATAL_ERROR "The app holds the tools' release addresses, so it was built with them: ${found}")
endif()
message(STATUS "No tool release address in ${BINARY}.")
