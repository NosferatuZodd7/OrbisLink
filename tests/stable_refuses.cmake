# SPDX-License-Identifier: AGPL-3.0-or-later
#
# The build itself refuses the testing-only options in a stable release
# (CMakeLists.txt). Configures the project afresh, options on, and passes
# only if that ends as it should:
#   OPTIONS   which of them are on, "," between them ("NOVA,TRANSFER")
#   VERSION   the version name ("" for a build that gives none)
#   REFUSED   ON: the configure must fail, naming the option and the version
#   cmake -DSOURCE=<source dir> -DWORK=<empty folder> -DOPTIONS=... -DVERSION=... -DREFUSED=ON|OFF
#         [-DNOVA_SDK_DIR=...] -P stable_refuses.cmake
set(args -DORBISLINK_BUILD_TESTS=OFF -DORBISLINK_ENABLE_STREAM=OFF)
if(VERSION)
	list(APPEND args -DORBISLINK_VERSION_NAME=${VERSION})
endif()
if(NOVA_SDK_DIR)
	list(APPEND args -DNOVA_SDK_DIR=${NOVA_SDK_DIR})
endif()
string(REPLACE "," ";" options "${OPTIONS}")
foreach(option ${options})
	list(APPEND args -DORBISLINK_WITH_${option}=ON)
endforeach()
file(REMOVE_RECURSE "${WORK}")
execute_process(COMMAND ${CMAKE_COMMAND} -S "${SOURCE}" -B "${WORK}" ${args}
	RESULT_VARIABLE result OUTPUT_VARIABLE said ERROR_VARIABLE said)
file(REMOVE_RECURSE "${WORK}")
if(NOT REFUSED)
	if(NOT result EQUAL 0)
		message(FATAL_ERROR "\"${VERSION}\" with ${OPTIONS} on was to configure, and did not:\n${said}")
	endif()
	message(STATUS "\"${VERSION}\" with ${OPTIONS} on configures.")
	return()
endif()
if(result EQUAL 0)
	message(FATAL_ERROR "${VERSION}, a stable release, was configured with ${OPTIONS} on.")
endif()
# CMake wraps its messages.
string(REGEX REPLACE "[ \t\r\n]+" " " said "${said}")
set(expected "ORBISLINK_WITH_${OPTIONS} is only for testing builds (vX.Y.Z-dev.N): ${VERSION} is a stable release.")
string(FIND "${said}" "${expected}" at)
if(at EQUAL -1)
	message(FATAL_ERROR "The configure failed, but not with \"${expected}\":\n${said}")
endif()
message(STATUS "${VERSION} with ${OPTIONS} on is refused.")
