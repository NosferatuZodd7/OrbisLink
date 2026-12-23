# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Every string the app shows has its translation: no entry in the .ts files
# is left unfinished, and none is a leftover the sources no longer use. The
# Portuguese one speaks to the person as "tu", never the formal "você": none
# of the formal imperatives, and no "seu"/"sua" (a thing's own is "dele",
# "dela" or "respetivo", so the formal "your" never slips back in). What the
# app says of a console is "jailbreak", never "exploit".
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
	file(STRINGS "${catalogue}" texts ENCODING UTF-8 REGEX "[Ee]xploit")
	foreach(text IN LISTS texts)
		list(APPEND failures "\"exploit\", not \"jailbreak\", in: ${text}")
	endforeach()
	if(catalogue MATCHES "_pt_PT\\.ts$")
		# Lower case only where a third person's "que a consola ligue" cannot be meant.
		set(formal "Tente|tente|Introduza|introduza|Prima|prima|Confirme|confirme|Ligue|Verifique|verifique|Aguarde|aguarde|Clique|clique|Reinicie|reinicie|Adicione|adicione|Selecione|selecione|Instale|Descarregue|descarregue|Execute|Envie|Use|use|Carregue|carregue|Abra|Volte|Escreva|Experimente|experimente|Desligue|Pressione|pressione|seu|sua|seus|suas|por si|você|Você")
		file(STRINGS "${catalogue}" texts ENCODING UTF-8 REGEX "<(translation|numerusform)[^>]*>")
		foreach(text IN LISTS texts)
			if(text MATCHES "(^|[ >(\"'])(${formal})([ .,:;!?)<'\"-]|$)")
				list(APPEND failures "formal pt-PT \"${CMAKE_MATCH_2}\" in: ${text}")
			endif()
		endforeach()
	endif()
endforeach()
if(failures)
	list(JOIN failures ", " report)
	message(FATAL_ERROR "Untranslated, vanished, formal or misworded strings (${report}). Run lupdate and translate them, as \"tu\" in pt-PT.")
endif()
list(LENGTH catalogues count)
message(STATUS "${count} translation catalogues complete.")
