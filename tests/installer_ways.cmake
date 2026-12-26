# SPDX-License-Identifier: AGPL-3.0-or-later
#
# How to turn an installer or FTP on depends on the jailbreak that runs: a page
# shows AppController::installerWays() or ftpWays(), never one jailbreak's way
# of its own.
#   cmake -DROOT=<source> -P installer_ways.cmake
file(GLOB_RECURSE pages "${ROOT}/qml/*.qml")
foreach(page ${pages})
	file(READ "${page}" text)
	# A sentence split over lines is one.
	string(REGEX REPLACE "\"[ \r\n]*\\+[ \r\n]*\"" "" text "${text}")
	if(text MATCHES "DPI[ _]v2|[Oo]pen Remote Package Installer")
		message(FATAL_ERROR "${page}: names one jailbreak's installer; use app.installerWays.")
	endif()
	if(text MATCHES "FTP=1")
		message(FATAL_ERROR "${page}: names one jailbreak's FTP setting; use app.ftpWays.")
	endif()
endforeach()
message(STATUS "No page has a way to an installer or to FTP of its own.")
