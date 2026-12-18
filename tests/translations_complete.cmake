# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Every string the app shows has its translation: no entry in the .ts files
# is left unfinished, and none is a leftover the sources no longer use.
#   cmake -DROOT=<source dir> -P translations_complete.cmake
file(GLOB catalogues "${ROOT}/translations/*.ts")
set(failures "")
foreach(catalogue ${catalogues})
	file(STRINGS "${catalogue}" open REGEX "type=\"(unfinished|vanished|obsolete)\"")
	list(LENGTH open count)
	if(count GREATER 0)
		get_filename_component(name "${catalogue}" NAME)
		list(APPEND failures "${name}: ${count}")
	endif()
endforeach()
if(failures)
	list(JOIN failures ", " report)
	message(FATAL_ERROR "Untranslated or vanished strings (${report}). Run lupdate and translate them.")
endif()
list(LENGTH catalogues count)
message(STATUS "${count} translation catalogues complete.")
