# SPDX-License-Identifier: AGPL-3.0-or-later
#
# The release a NOVA Bridge announces (bridge_release) is the console's word: it may be shown, and nothing decides
# permissions, compatibility or security by it. Only the files named here may use it, so that a new use is looked at.
#   cmake -DROOT=<source> -P nova_release_only_informs.cmake
# nova_panel: which version runs, and whether a newer one is offered; app_controller hands it the status check's, and NovaState passes it on to the panel;
# nova_setup: only for the words of "NOVA %1 is already running".
set(allowed
	qml/orbislink/NovaState.qml
	src/orbislink/nova/nova_panel.cpp
	src/orbislink/nova/nova_panel.h
	src/orbislink/nova/nova_setup.cpp
	src/orbislink/providers/nova_probe.cpp
	src/orbislink/providers/nova_probe.h
	src/orbislink/qt/app_controller.cpp
	src/orbislink/qt/app_controller.h)
file(GLOB_RECURSE sources RELATIVE "${ROOT}" "${ROOT}/src/*.cpp" "${ROOT}/src/*.h" "${ROOT}/tools/*.cpp" "${ROOT}/qml/*.qml" "${ROOT}/qml/*.js")
set(used "")
foreach(source ${sources})
	file(READ "${ROOT}/${source}" text)
	if(text MATCHES "bridgeRelease|bridge_release|[^A-Za-z]novaRelease[^A-Za-z]|[nN]ovaRelease(Check|Kind|Order)|checkNovaRelease")
		list(APPEND used ${source})
	endif()
endforeach()
list(SORT used)
if(NOT used STREQUAL allowed)
	message(FATAL_ERROR "bridge_release is used in: ${used}. Expected: ${allowed}. It only informs: a place that shows it is "
		"added here, one that decides by it is not (docs/NOVA_INTEGRATION.md, \"Which NOVA runs\").")
endif()
message(STATUS "bridge_release is only read and compared.")
