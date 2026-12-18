# SPDX-License-Identifier: AGPL-3.0-or-later
#
# The old logos left the app: src/icons/planet.png carried a console maker's
# symbol, and the aurora discs (2026-12-13) drew the controller shapes. This
# fails if one of them, or any copy under another name, comes back into the
# sources, if anything still refers to planet.png, or if an app logo file is
# not the same bytes as its source in branding/logo (branding/logo/README.md).
#   cmake -DROOT=<source dir> -P no_old_logo.cmake
set(old_logo_sha256
	"2928e92653e70fb15e9181d9cbca7e226e1f8aaa05bb0e5f79f9259f9ac0f65a"   # planet.png
	"cf808a38db74f10e4be106391801d7eb14453a3110c71bfd9de09a6139e82b30"   # aurora, 512
	"37b17b68da40a2c5a634410496d4efe8d5786cc746177b5db272c385faa7ef6c"   # aurora, 256
	"b6aa716c59d151ae127698da53dc815323349eedcd8296d9eb91442ffce1030b"   # aurora TV, 48
	"8956a1ae2c91fc04d54ea80de60c71a703e698a868c79385ebe205bf81d992d6")  # aurora TV, 96
file(GLOB_RECURSE pictures LIST_DIRECTORIES false
	"${ROOT}/src/*.png" "${ROOT}/qml/*.png" "${ROOT}/packaging/*.png" "${ROOT}/docs/*.png")
foreach(picture ${pictures})
	file(SHA256 "${picture}" sum)
	list(FIND old_logo_sha256 "${sum}" old)
	if(old GREATER -1)
		message(FATAL_ERROR "An old logo is back: ${picture}")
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
foreach(pair
		"src/icons/logoorbis.png=orbislink-logo-256.png"
		"src/icons/orbisDDM.png=orbislink-logo-512.png"
		"src/icons/orbisDDM.ico=orbislink.ico"
		"docs/images/logo.png=orbislink-logo-512.png"
		"src/icons/sibling/tv-logo.png=orbislinktv-logo-48.png"
		"src/icons/sibling/tv-logo@2x.png=orbislinktv-logo-96.png")
	string(REPLACE "=" ";" pair "${pair}")
	list(GET pair 0 copy)
	list(GET pair 1 source)
	file(SHA256 "${ROOT}/${copy}" copy_sum)
	file(SHA256 "${ROOT}/branding/logo/${source}" source_sum)
	if(NOT copy_sum STREQUAL source_sum)
		message(FATAL_ERROR "${copy} is not branding/logo/${source}")
	endif()
endforeach()
message(STATUS "No trace of the old logos; the app's logo files match branding/logo.")
