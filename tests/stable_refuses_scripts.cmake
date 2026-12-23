# SPDX-License-Identifier: AGPL-3.0-or-later
#
# The scripts release.yml builds with give CMake the release's tag ("v1.2.3",
# whether they were given it with its "v" or not), which is what the refusal
# in CMakeLists.txt goes by; with no version given, a name with no "v".
# Stand-ins for cmake and the Windows compiler: the first says what it was
# asked and stops, so nothing is built.
#   cmake -DSOURCE=<source dir> -DWORK=<empty folder> -P stable_refuses_scripts.cmake
file(REMOVE_RECURSE "${WORK}")
file(WRITE "${WORK}/bin/cmake" "#!/bin/sh\nprintf '%s\\n' \"$@\"\nexit 3\n")
file(WRITE "${WORK}/bin/x86_64-w64-mingw32-g++" "#!/bin/sh\n")
execute_process(COMMAND chmod +x "${WORK}/bin/cmake" "${WORK}/bin/x86_64-w64-mingw32-g++")
# Its libcurl, as if built before.
file(WRITE "${WORK}/build/curl-install/lib/libcurl.a" "")
foreach(script build-linux build-appimage build-windows)
	foreach(given v9.8.7 9.8.7 v9.8.7-dev.6 "")
		execute_process(COMMAND ${CMAKE_COMMAND} -E env --unset=ORBISLINK_PREBUILT "PATH=${WORK}/bin:$ENV{PATH}"
			"ORBISLINK_BUILD_DIR=${WORK}/build" "ORBISLINK_VERSION=${given}" "${SOURCE}/scripts/${script}.sh"
			OUTPUT_VARIABLE said ERROR_VARIABLE said)
		string(REGEX REPLACE "^v" "" bare "${given}")
		set(expected "v${bare}")
		if(NOT given)
			set(expected "0.1.0")
		endif()
		string(FIND "${said}" "\n-DORBISLINK_VERSION_NAME=${expected}\n" at)
		if(at EQUAL -1)
			message(FATAL_ERROR "${script}.sh given \"${given}\" did not name the build \"${expected}\":\n${said}")
		endif()
	endforeach()
endforeach()
file(REMOVE_RECURSE "${WORK}")
message(STATUS "The three build scripts name a release by its tag.")
