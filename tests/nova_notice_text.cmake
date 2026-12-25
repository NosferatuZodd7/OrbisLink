# SPDX-License-Identifier: AGPL-3.0-or-later
#
# What this app shows on a console's screen is a fixed sentence, never a name:
# NovaLink::sendNotice() takes an enum, and nothing else in the sources calls
# console.notify or could, the SDK's client being in nova_link.cpp only.
#   cmake -DROOT=<source> -P nova_notice_text.cmake
file(GLOB_RECURSE sources "${ROOT}/src/*.cpp" "${ROOT}/src/*.h" "${ROOT}/qml/*.qml" "${ROOT}/qml/*.js")
foreach(source ${sources})
	file(READ "${source}" text)
	if(source STREQUAL "${ROOT}/src/orbislink/nova/nova_link.cpp")
		string(REGEX MATCHALL "[>.]call\\(" calls "${text}")
		string(REGEX MATCHALL "notice_text|[>.]notify\\(" others "${text}")
		string(FIND "${text}" "->call(\"console.notify\", { { \"text\", novaNoticeText(notice, portuguese) } })" fixed)
		list(LENGTH calls count)
		if(NOT count EQUAL 1 OR others OR fixed EQUAL -1)
			message(FATAL_ERROR "nova_link.cpp calls NOVA with something else than novaNoticeText().")
		endif()
	elseif(text MATCHES "nova/(client|mock_bridge)\\.hpp|nova::Client")
		message(FATAL_ERROR "${source}: only nova_link.cpp talks to NOVA through the SDK.")
	endif()
endforeach()
message(STATUS "Only the fixed sentences reach console.notify.")
