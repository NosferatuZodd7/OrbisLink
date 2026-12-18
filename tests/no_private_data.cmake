# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Recorded data, test consoles and the docs hold made-up values only. This
# fails on an IPv4 address outside loopback and the documentation ranges, an
# email address, a MAC address, a console user folder with a real-looking
# id, or the config canary anywhere but its own fixture and the test that
# reads it.
#   cmake -DROOT=<source dir> -P no_private_data.cmake
file(GLOB_RECURSE files LIST_DIRECTORIES false
	"${ROOT}/compat/*" "${ROOT}/tests/fixtures/*" "${ROOT}/tools/mock-console/*.py" "${ROOT}/docs/*.md")
# These by name (a recursive glob would also take the vendored projects' READMEs).
file(GLOB named LIST_DIRECTORIES false "${ROOT}/README.md"
	"${ROOT}/tests/test_shadowmount.cpp" "${ROOT}/tests/test_compat_table.cpp" "${ROOT}/tests/test_http_client.cpp"
	"${ROOT}/tests/test_upload_staging.cpp" "${ROOT}/tests/fake_ftp_server.h"
	"${ROOT}/src/orbislink/qt/shadowmount_selftest.cpp")
list(APPEND files ${named})
# Loopback, "any", the three documentation ranges (RFC 5737), and the
# broadcast and mDNS group the mock console answers on.
set(allowed_address "^(127\\.|0\\.0\\.0\\.0$|192\\.0\\.2\\.|198\\.51\\.100\\.|203\\.0\\.113\\.|255\\.255\\.255\\.255$|224\\.0\\.0\\.251$)")
set(allowed_email "@(example\\.(com|org|net)|[A-Za-z0-9.-]+\\.(invalid|test))$")
set(hex "[0-9A-Fa-f]")
set(failures "")
foreach(path ${files})
	if(path MATCHES "/__pycache__/")
		continue()
	endif()
	file(RELATIVE_PATH name "${ROOT}" "${path}")
	file(STRINGS "${path}" lines)
	foreach(line IN LISTS lines)
		string(REGEX MATCHALL "[0-9]+\\.[0-9]+\\.[0-9]+\\.[0-9]+" addresses "${line}")
		foreach(address ${addresses})
			if(NOT address MATCHES "${allowed_address}")
				list(APPEND failures "${name}: address ${address}")
			endif()
		endforeach()
		string(REGEX MATCHALL "[A-Za-z0-9._%+-]+@[A-Za-z0-9-]+\\.[A-Za-z0-9.-]*[A-Za-z]" emails "${line}")
		foreach(email ${emails})
			if(NOT email MATCHES "${allowed_email}")
				list(APPEND failures "${name}: email ${email}")
			endif()
		endforeach()
		if(line MATCHES "${hex}${hex}[:-]${hex}${hex}[:-]${hex}${hex}[:-]${hex}${hex}[:-]${hex}${hex}[:-]${hex}${hex}")
			list(APPEND failures "${name}: MAC address ${CMAKE_MATCH_0}")
		endif()
		if(line MATCHES "user/home/${hex}${hex}${hex}${hex}${hex}${hex}${hex}${hex}")
			list(APPEND failures "${name}: console user folder ${CMAKE_MATCH_0}")
		endif()
		if(line MATCHES "CANARY-not-a-password" AND NOT name MATCHES "^tests/(fixtures/shadowmount/config/|test_shadowmount\\.cpp$)")
			list(APPEND failures "${name}: the config canary outside its fixture")
		endif()
	endforeach()
endforeach()
list(LENGTH files count)
if(failures)
	list(JOIN failures "\n  " report)
	message(FATAL_ERROR "Private-looking data in ${count} scanned files:\n  ${report}")
endif()
message(STATUS "No private-looking data in ${count} files.")
