# SPDX-License-Identifier: AGPL-3.0-or-later
#
# The old logo (src/icons/planet.png) carried a console maker's symbol and
# left the app. This fails if it, or any copy of it under another name,
# comes back into the sources, or if anything still refers to it.
#   cmake -DROOT=<source dir> -P no_old_logo.cmake
set(old_logo_sha256 "2928e92653e70fb15e9181d9cbca7e226e1f8aaa05bb0e5f79f9259f9ac0f65a")
file(GLOB_RECURSE pictures LIST_DIRECTORIES false
	"${ROOT}/src/*.png" "${ROOT}/qml/*.png" "${ROOT}/packaging/*.png" "${ROOT}/docs/*.png")
foreach(picture ${pictures})
	file(SHA256 "${picture}" sum)
	if(sum STREQUAL old_logo_sha256)
		message(FATAL_ERROR "The old logo is back: ${picture}")
	endif()
endforeach()
file(GLOB_RECURSE sources LIST_DIRECTORIES false
	"${ROOT}/qml/*.qml" "${ROOT}/qml/*.qrc" "${ROOT}/qml/*.js" "${ROOT}/src/*.qrc" "${ROOT}/src/*.cpp"
	"${ROOT}/src/*.h" "${ROOT}/src/*.rc" "${ROOT}/packaging/*")
foreach(source ${sources})
	file(STRINGS "${source}" hits REGEX "planet\\.png")
	if(hits)
		message(FATAL_ERROR "${source} still refers to planet.png: ${hits}")
	endif()
endforeach()
message(STATUS "No trace of the old logo.")
