# SPDX-License-Identifier: AGPL-3.0-or-later
set(ORBISLINK_TESTS
	test_json
	test_sfo
	test_pkg_inspector
	test_pkg_parts
	test_archive_set
	test_local_http_server
	test_web_remote_server
	test_install_queue
	test_upload_staging
	test_ftp_listing
	test_remote_move
	test_providers
	test_settings
	test_console_probe
	test_link_rate
	test_console_locator
	test_update
	test_pcm_convert
	test_save_vault
	test_stored_zip
	test_garlic_helper
	test_save_platform
	test_save_sealed_key
	test_save_sfo_edit
	test_save_decrypted
	test_payload
	test_library
	test_shelf
	test_organizer
	test_cheats
	test_klog_client
	test_nova_probe
	test_display_block
	test_nova_credentials
	test_activator_safety
	test_http_client
	test_compat_table
	test_shadowmount
)

# The Remote Play tests need the stream library.
if(ORBISLINK_ENABLE_STREAM AND TARGET orbislink_stream)
	list(APPEND ORBISLINK_STREAM_TESTS test_stream_discovery test_stream_credentials
		test_account_id test_dualsense)
	foreach(test_name ${ORBISLINK_STREAM_TESTS})
		add_executable(${test_name} ${test_name}.cpp)
		target_link_libraries(${test_name} PRIVATE orbislink_stream)
		target_include_directories(${test_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
		add_test(NAME ${test_name} COMMAND ${test_name})
	endforeach()
endif()

# Recording the Remote Play stream: a small H.264 stream into Matroska, read
# back with libavformat (no chiaki, no console).
if(TARGET orbislink_capture)
	add_executable(test_stream_recorder test_stream_recorder.cpp)
	target_link_libraries(test_stream_recorder PRIVATE orbislink_capture)
	target_include_directories(test_stream_recorder PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	add_test(NAME test_stream_recorder COMMAND test_stream_recorder)
endif()

# Pairing and login with NOVA-SDK, against its mock Bridge.
if(TARGET orbislink_nova AND TARGET nova::mock_bridge)
	add_executable(test_nova_link test_nova_link.cpp)
	target_link_libraries(test_nova_link PRIVATE orbislink_nova nova::mock_bridge)
	target_include_directories(test_nova_link PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	target_compile_definitions(test_nova_link PRIVATE NOVA_SDK_FIXTURES="${ORBISLINK_NOVA_SDK_SOURCE}/fixtures")
	add_test(NAME test_nova_link COMMAND test_nova_link)
	# Connect NOVA: the mock Bridge behind a fake ELF loader.
	add_executable(test_nova_setup test_nova_setup.cpp)
	target_link_libraries(test_nova_setup PRIVATE orbislink_nova nova::mock_bridge)
	target_include_directories(test_nova_setup PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	target_compile_definitions(test_nova_setup PRIVATE NOVA_SDK_FIXTURES="${ORBISLINK_NOVA_SDK_SOURCE}/fixtures")
	add_test(NAME test_nova_setup COMMAND test_nova_setup)
endif()

# The fake PKG builder, when OpenSSL is there to build it.
if(TARGET orbislink_fpkg)
	add_executable(test_fpkg test_fpkg.cpp)
	target_link_libraries(test_fpkg PRIVATE orbislink_fpkg orbislink_core)
	target_include_directories(test_fpkg PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	target_compile_definitions(test_fpkg PRIVATE EXPECTED_SHA="aa809a8c16a99d553f5891efcd50dc3d9ff36adf82a69b4827c439266905ead4")
	add_test(NAME test_fpkg COMMAND test_fpkg)
	add_executable(test_discs test_discs.cpp)
	target_link_libraries(test_discs PRIVATE orbislink_fpkg orbislink_core)
	target_include_directories(test_discs PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	add_test(NAME test_discs COMMAND test_discs)

	add_executable(test_classic_settings test_classic_settings.cpp)
	target_link_libraries(test_classic_settings PRIVATE orbislink_fpkg orbislink_core)
	target_include_directories(test_classic_settings PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	add_test(NAME test_classic_settings COMMAND test_classic_settings)

	add_executable(test_fpkg_images test_fpkg_images.cpp)
	target_link_libraries(test_fpkg_images PRIVATE orbislink_fpkg orbislink_core)
	target_include_directories(test_fpkg_images PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	add_test(NAME test_fpkg_images COMMAND test_fpkg_images)

	add_executable(test_targz test_targz.cpp)
	target_link_libraries(test_targz PRIVATE orbislink_fpkg orbislink_core)
	target_include_directories(test_targz PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	add_test(NAME test_targz COMMAND test_targz)
endif()

# The PCM queue lives on the Qt side, but what matters to test in it — the
# accounting of how much went in and how much came out — needs no sound card
# at all, and that is what tells "the sound did not arrive" from "the sound did not come out".
if(ORBISLINK_BUILD_GUI AND Qt6_FOUND AND TARGET Qt6::Multimedia)
	set(CMAKE_AUTOMOC ON)
	add_executable(test_pcm_queue
		test_pcm_queue.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/audio_output.cpp)
	target_link_libraries(test_pcm_queue PRIVATE orbislink_core Qt6::Core Qt6::Multimedia)
	target_include_directories(test_pcm_queue PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	add_test(NAME test_pcm_queue COMMAND test_pcm_queue)
endif()

# Screenshots of the Remote Play picture: YUV frames to RGB and PNG.
if(ORBISLINK_BUILD_GUI AND Qt6_FOUND AND TARGET Qt6::Multimedia AND TARGET orbislink_stream)
	add_executable(test_frame_image
		test_frame_image.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/frame_image.cpp)
	target_link_libraries(test_frame_image PRIVATE orbislink_core Qt6::Core Qt6::Gui Qt6::Multimedia)
	target_include_directories(test_frame_image PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)
	add_test(NAME test_frame_image COMMAND test_frame_image)
endif()

# The homebrew store: signed catalog, ZIP apps, install into place.
if(TARGET orbislink_store)
	add_executable(test_store test_store.cpp)
	target_link_libraries(test_store PRIVATE orbislink_store)
	target_include_directories(test_store PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	add_test(NAME test_store COMMAND test_store)
endif()

# orbislink-transfer/1, the sender: the NOVA-SDK test vectors and a TV test
# double over TCP on loopback.
if(TARGET orbislink_transfer)
	add_executable(test_transfer test_transfer.cpp)
	target_link_libraries(test_transfer PRIVATE orbislink_transfer)
	target_include_directories(test_transfer PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	target_compile_definitions(test_transfer PRIVATE TRANSFER_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/transfer")
	add_test(NAME test_transfer COMMAND test_transfer)
endif()

# The common network failures in plain words (translate_message.h).
if(ORBISLINK_BUILD_GUI AND Qt6_FOUND)
	add_executable(test_plain_network_error test_plain_network_error.cpp)
	target_link_libraries(test_plain_network_error PRIVATE orbislink_core Qt6::Core)
	target_include_directories(test_plain_network_error PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)
	add_test(NAME test_plain_network_error COMMAND test_plain_network_error)
endif()

# A Homebrew Store's database (store.db, SQLite through Qt Sql): what the
# store page lists from it.
if(ORBISLINK_BUILD_GUI AND Qt6_FOUND AND TARGET Qt6::Sql AND TARGET orbislink_store)
	add_executable(test_hb_store_db
		test_hb_store_db.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/hb_store_db.cpp)
	target_link_libraries(test_hb_store_db PRIVATE orbislink_store Qt6::Core Qt6::Sql)
	target_include_directories(test_hb_store_db PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	add_test(NAME test_hb_store_db COMMAND test_hb_store_db)
endif()

# Adding a lost save's row to a copy of the PS4's list of saves (SQLite,
# through Qt Sql): what goes back to the console must be whole.
if(ORBISLINK_BUILD_GUI AND Qt6_FOUND AND TARGET Qt6::Sql)
	add_executable(test_save_database
		test_save_database.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/save_database.cpp)
	target_link_libraries(test_save_database PRIVATE orbislink_core Qt6::Core Qt6::Sql)
	target_include_directories(test_save_database PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	add_test(NAME test_save_database COMMAND test_save_database)
endif()

# A picture of one's own behind the glass: its colours and its blur.
if(ORBISLINK_BUILD_GUI AND Qt6_FOUND)
	add_executable(test_backdrop
		test_backdrop.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/backdrop.cpp)
	target_link_libraries(test_backdrop PRIVATE orbislink_core Qt6::Core Qt6::Gui)
	target_include_directories(test_backdrop PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	add_test(NAME test_backdrop COMMAND test_backdrop)
endif()

# The Files tab's list: order, filter and dates.
if(ORBISLINK_BUILD_GUI AND Qt6_FOUND)
	add_executable(test_ftp_model
		test_ftp_model.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/ftp_model.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/ftp_model.h)
	set_target_properties(test_ftp_model PROPERTIES AUTOMOC ON)
	target_link_libraries(test_ftp_model PRIVATE orbislink_core Qt6::Core)
	target_include_directories(test_ftp_model PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	target_compile_definitions(test_ftp_model PRIVATE ORBISLINK_TRANSLATIONS="${CMAKE_SOURCE_DIR}/translations")
	add_test(NAME test_ftp_model COMMAND test_ftp_model)
endif()

# The Orbit background: the scene, its bounds, when it stops, and the still
# frame rendered offscreen.
if(ORBISLINK_BUILD_GUI AND Qt6_FOUND)
	add_executable(test_orbit test_orbit.cpp)
	target_link_libraries(test_orbit PRIVATE orbislink_core Qt6::Gui Qt6::Qml Qt6::Quick)
	target_include_directories(test_orbit PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	target_compile_definitions(test_orbit PRIVATE ORBIT_QML_DIR="${CMAKE_SOURCE_DIR}/qml/orbislink")
	add_test(NAME test_orbit COMMAND test_orbit)
endif()

# The pairing as the window drives it; against the SDK's mock Bridge when
# built with NOVA, else the "no NOVA support" answer.
if(ORBISLINK_BUILD_GUI AND Qt6_FOUND)
	add_executable(test_nova_controller
		test_nova_controller.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/nova_controller.cpp)
	set_target_properties(test_nova_controller PROPERTIES AUTOMOC ON)
	target_link_libraries(test_nova_controller PRIVATE orbislink_core Qt6::Core)
	target_include_directories(test_nova_controller PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	if(TARGET orbislink_nova AND TARGET nova::mock_bridge)
		target_link_libraries(test_nova_controller PRIVATE orbislink_nova nova::mock_bridge)
		target_compile_definitions(test_nova_controller PRIVATE
			NOVA_SDK_FIXTURES="${ORBISLINK_NOVA_SDK_SOURCE}/fixtures")
	endif()
	add_test(NAME test_nova_controller COMMAND test_nova_controller)
endif()

# Keyboard as controller: the key swap rules live on the Qt side
# (the codes are Qt::Key) and use chiaki's buttons.
if(ORBISLINK_BUILD_GUI AND Qt6_FOUND AND TARGET orbislink_stream)
	add_executable(test_keyboard_map
		test_keyboard_map.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/input_map.cpp)
	target_link_libraries(test_keyboard_map PRIVATE orbislink_stream Qt6::Core)
	target_include_directories(test_keyboard_map PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	add_test(NAME test_keyboard_map COMMAND test_keyboard_map)
endif()

# The window as built, without a display: it offers "Send the registration to
# a TV…" exactly when ORBISLINK_WITH_TRANSFER is on (the testing builds).
if(TARGET orbislink-gui)
	if(TARGET orbislink_transfer AND ORBISLINK_WITH_TRANSFER)
		set(send_to_tv "offered")
	else()
		set(send_to_tv "not in this build")
	endif()
	set(gui_home "${CMAKE_CURRENT_BINARY_DIR}/gui_send_to_tv")
	# The tests that draw something run once per theme (the saved "theme"),
	# and fail on a QML warning in any of them.
	set(gui_themes dark glass light orbit-graphite orbit-indigo)
	set(qml_warnings "TypeError|ReferenceError|Cannot assign|Unable to assign|is not a function|Binding loop|QML [A-Za-z]+: ")
	add_test(NAME gui_send_to_tv COMMAND orbislink-gui --software --print-diagnostics)
	set_tests_properties(gui_send_to_tv PROPERTIES
		ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${gui_home};XDG_CONFIG_HOME=${gui_home}/config"
		PASS_REGULAR_EXPRESSION "Send the registration to a TV: ${send_to_tv}\n"
		TIMEOUT 60)
	# Connect NOVA likewise: exactly when ORBISLINK_WITH_NOVA is on (the testing builds).
	if(TARGET orbislink_nova)
		set(connect_nova "offered")
	else()
		set(connect_nova "not in this build")
	endif()
	add_test(NAME gui_connect_nova COMMAND orbislink-gui --software --print-diagnostics)
	set_tests_properties(gui_connect_nova PROPERTIES
		ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${gui_home}-nova;XDG_CONFIG_HOME=${gui_home}-nova/config"
		PASS_REGULAR_EXPRESSION "Connect NOVA: ${connect_nova}\n"
		TIMEOUT 60)
	# The console's environment likewise: exactly when ORBISLINK_WITH_CONSOLE_ENV is on.
	if(ORBISLINK_WITH_CONSOLE_ENV)
		set(console_env "offered")
	else()
		set(console_env "not in this build")
	endif()
	add_test(NAME gui_console_env COMMAND orbislink-gui --software --print-diagnostics)
	set_tests_properties(gui_console_env PROPERTIES
		ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${gui_home}-env;XDG_CONFIG_HOME=${gui_home}-env/config"
		PASS_REGULAR_EXPRESSION "Console environment: ${console_env}\n"
		TIMEOUT 60)
	# ShadowMountPlus's page likewise: exactly when ORBISLINK_WITH_SHADOWMOUNT is on.
	if(ORBISLINK_WITH_SHADOWMOUNT)
		set(shadowmount_page "offered")
	else()
		set(shadowmount_page "not in this build")
	endif()
	add_test(NAME gui_shadowmount_page COMMAND orbislink-gui --software --print-diagnostics)
	set_tests_properties(gui_shadowmount_page PROPERTIES
		ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${gui_home}-smp;XDG_CONFIG_HOME=${gui_home}-smp/config"
		PASS_REGULAR_EXPRESSION "ShadowMountPlus page: ${shadowmount_page}\n"
		TIMEOUT 60)
	# Titan Core, kstuff-lite and etaHEN from their authors' releases likewise: exactly
	# when ORBISLINK_WITH_PAYLOAD_FETCH is on; a stable build has none of it.
	if(ORBISLINK_WITH_PAYLOAD_FETCH)
		set(payload_fetch "offered \\(TITAN-CORE, kstuff-lite, etaHEN\\)")
	else()
		set(payload_fetch "not in this build")
	endif()
	add_test(NAME gui_payload_fetch COMMAND orbislink-gui --software --print-diagnostics)
	set_tests_properties(gui_payload_fetch PROPERTIES
		ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${gui_home}-fetch;XDG_CONFIG_HOME=${gui_home}-fetch/config"
		PASS_REGULAR_EXPRESSION "Payloads from their authors' releases: ${payload_fetch}\n"
		TIMEOUT 60)
	if(NOT ORBISLINK_WITH_PAYLOAD_FETCH)
		add_test(NAME gui_payload_fetch_compiled_out COMMAND ${CMAKE_COMMAND}
			-DBINARY=$<TARGET_FILE:orbislink-gui> -P ${CMAKE_CURRENT_SOURCE_DIR}/no_payload_fetch.cmake)
	endif()
	# The page clicked through against a made-up PS5 on 127.0.0.1, in both
	# languages: console text holding <img> (name, version, a drive, the
	# notice, and the shared header, menu and drop-down pieces) fetches
	# nothing; the drive box shows no drive it has not chosen; no action is
	# sent without its C++ `confirmed`; the first Mount and a move to the
	# internal drive warn first; Esc sends nothing and gives the keyboard
	# back with its focus ring; a move followed across a change of console
	# ends as moved; a piece left in staging is listed and, once confirmed,
	# deleted alone, and a refusal is translated; and Settings' way to the page saves what was typed
	# (the services then restart and log in between).
	if(ORBISLINK_WITH_SHADOWMOUNT)
		set(smp_steps "ShadowMountPlus page: found, 1 game\\(s\\), 2 drive\\(s\\)\nShadowMountPlus network warning: shown\nShadowMountPlus game name and version: plain text, 0 picture request\\(s\\)\nShadowMountPlus drive box: nothing chosen\nShadowMountPlus actions without confirmed: 0 sent\nShadowMountPlus first mount: asked first, with the warning, 0 sent\nShadowMountPlus mount after Confirm: 1 sent\nShadowMountPlus uninstall question: open, focus on Cancel\nShadowMountPlus uninstall after Esc: 0 sent, focus back on Uninstall\nShadowMountPlus Move menu: 1 drive\\(s\\)\nShadowMountPlus move question after Esc: 0 sent, focus back on Move\nShadowMountPlus move to the internal drive: warning shown, backup switch required\nShadowMountPlus move across a console switch: followed to the end, 1 move request\\(s\\)\nShadowMountPlus notice: plain text\nShadowMountPlus uninstall after Confirm: 1 sent, [{]\"title_id\":\"PPSA00000\"[}]\nShared text pieces given markup: shown\nShadowMountPlus pictures fetched: 0\nShadowMountPlus leftovers: 1 found, asked first, kept after Esc, 0 left after Delete, other files kept\nShadowMountPlus leftovers refusal: translated\n.*ShadowMountPlus from Settings: changes saved, Settings closed, page shadowmount\n")
		foreach(smp_case en pt)
			set(smp_home "${gui_home}-smp-${smp_case}")
			if(smp_case STREQUAL "pt")
				file(WRITE "${smp_home}/config/orbislink/settings.json" "{\"check_for_updates\": false, \"first_run_done\": true, \"language\": \"pt_PT\"}\n")
			else()
				file(WRITE "${smp_home}/config/orbislink/settings.json" "{\"check_for_updates\": false, \"first_run_done\": true}\n")
			endif()
			add_test(NAME gui_shadowmount_${smp_case} COMMAND orbislink-gui --software --selftest-shadowmount)
			set_tests_properties(gui_shadowmount_${smp_case} PROPERTIES
				ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${smp_home};XDG_CONFIG_HOME=${smp_home}/config"
				PASS_REGULAR_EXPRESSION "${smp_steps}"
				TIMEOUT 60)
		endforeach()
	endif()
	# The console picker opened: no item cut short, in English and in
	# Portuguese, in each theme.
	foreach(theme ${gui_themes})
		foreach(menu_case en pt)
			set(menu_home "${gui_home}-menu-${menu_case}-${theme}")
			if(menu_case STREQUAL "pt")
				file(WRITE "${menu_home}/config/orbislink/settings.json" "{\"language\": \"pt_PT\", \"theme\": \"${theme}\"}\n")
			else()
				file(WRITE "${menu_home}/config/orbislink/settings.json" "{\"theme\": \"${theme}\"}\n")
			endif()
			add_test(NAME gui_console_menu_${menu_case}_${theme} COMMAND orbislink-gui --software --print-diagnostics)
			set_tests_properties(gui_console_menu_${menu_case}_${theme} PROPERTIES
				ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${menu_home};XDG_CONFIG_HOME=${menu_home}/config"
				PASS_REGULAR_EXPRESSION "Console menu: every item whole\n"
				FAIL_REGULAR_EXPRESSION "${qml_warnings}"
				TIMEOUT 60)
		endforeach()
	endforeach()
	# The Store's removal question (ConfirmDialog): focus on Cancel, Esc and
	# Enter on Cancel confirm nothing, Confirm confirms once, and the C++
	# side refuses a removal without `confirmed`; in both languages.
	if(TARGET orbislink_store)
		set(confirm_steps "Confirm dialog: open, focus on Cancel\nConfirm dialog after Esc: closed, 0 confirmed\nConfirm dialog after Enter on Cancel: closed, 0 confirmed\nConfirm dialog after Confirm: closed, 1 confirmed\nConfirm dialog consent: off until ticked\nStore removal without confirmed: refused\n")
		set(payload_warning_en "This runs code on the console, at your own risk\\.")
		set(payload_warning_pt "Isto corre código na consola, por tua conta e risco\\.")
		foreach(theme ${gui_themes})
		foreach(confirm_case en pt)
			set(confirm_home "${gui_home}-confirm-${confirm_case}-${theme}")
			if(confirm_case STREQUAL "pt")
				file(WRITE "${confirm_home}/config/orbislink/settings.json" "{\"check_for_updates\": false, \"theme\": \"${theme}\", \"language\": \"pt_PT\"}\n")
			else()
				file(WRITE "${confirm_home}/config/orbislink/settings.json" "{\"check_for_updates\": false, \"theme\": \"${theme}\"}\n")
			endif()
			# A payload of this PC: the warning whatever the file's name, Send never off for one.
			set(warned "${payload_warning_${confirm_case}}")
			set(payload_steps "Payload from this PC \"\": ${warned}, Send off\n")
			foreach(file Relapse.js y2jb.lua byepervisor.elf umtx.jar payload.bin)
				string(APPEND payload_steps "Payload from this PC \"${file}\": ${warned}, Send on\n")
			endforeach()
			string(APPEND payload_steps "Payload from the library: ${warned}, Run on\n"
				"First download of etaHEN: asked, its origin, version and licence said\n")
			add_test(NAME gui_confirm_${confirm_case}_${theme} COMMAND orbislink-gui --software --selftest-confirm)
			set_tests_properties(gui_confirm_${confirm_case}_${theme} PROPERTIES
				ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${confirm_home};XDG_CONFIG_HOME=${confirm_home}/config"
				PASS_REGULAR_EXPRESSION "${confirm_steps}${payload_steps}"
				FAIL_REGULAR_EXPRESSION "${qml_warnings}"
				TIMEOUT 60)
		endforeach()
		endforeach()
	endif()
	# The main screens and two dialogs, with two made-up consoles, in both
	# languages: no control outgrows its card or the window, none drawn over
	# another or covered by anything (a floating pane), none cut by a page or
	# a list it cannot be scrolled into, no text cut, one height per control
	# size (src/orbislink/qt/layout_report.h). Each list or page that scrolls
	# is measured down to its end.
	#   gui_layout_<lang>_<theme>         consoles that never answer (192.0.2.x)
	#   gui_layout_live_<lang>_<theme>    consoles that answer (FTP, the
	#                                     installer: tools/mock-console through
	#                                     with-mock-consoles.py), so the pages
	#                                     and Settings' sections read them and the
	#                                     transfers pane opens (floating under
	#                                     1440 px, docked from it); the Store
	#                                     with a catalog (mock_store.py)
	#   gui_layout_scaled_<lang>_<theme>  1280x800 at a real 150 % (QT_SCALE_FACTOR)
	#   gui_layout_store_error_<lang>     the Store when its catalog cannot be read
	#                                     (a proxy that refuses, on this machine)
	#   gui_layout_no_outbound            the settings of the first and the third
	#                                     ask the internet for nothing
	#   gui_layout_rules                  each rule fires on a broken fixture and
	#                                     stays quiet on a correct one
	# "toast" in the pages: the app's own notice shown over the page before it;
	# "toast:long": a long one, which must stay clear of the transfers pane.
	# ORBISLINK_LAYOUT_MATRIX: "full" (the default; CI on beta and by hand):
	# the five themes at 900x480 (the window's minimum), 1280x800, 1440x900
	# and 1920x1080, and the 150 % runs; "subset" (CI's other pushes): dark and
	# light at 1280x800 and 900x480, without the 150 % runs. Both languages
	# either way.
	# A fault the app has today is listed in layout-known-faults.txt with the
	# package that is to fix it: printed as known, not counted. Nothing else
	# lets a fault through.
	set(ORBISLINK_LAYOUT_MATRIX "full" CACHE STRING "Layout tests: full (5 themes, 4 sizes, 150 %) or subset")
	set_property(CACHE ORBISLINK_LAYOUT_MATRIX PROPERTY STRINGS full subset)
	if(ORBISLINK_LAYOUT_MATRIX STREQUAL "subset")
		set(layout_themes dark light)
		set(layout_sizes "size=1280x800" "size=900x480")
	else()
		set(layout_themes ${gui_themes})
		set(layout_sizes "size=900x480" "size=1280x800" "size=1440x900" "size=1920x1080")
	endif()
	set(layout_known "ORBISLINK_LAYOUT_KNOWN_FAULTS=${CMAKE_CURRENT_SOURCE_DIR}/layout-known-faults.txt")
	set(layout_fail "fault\\(s\\)|missing|no window|${qml_warnings}")
	add_test(NAME gui_layout_rules COMMAND orbislink-gui --software --selftest-layout-rules)
	set_tests_properties(gui_layout_rules PROPERTIES
		ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${gui_home}-layout-rules;XDG_CONFIG_HOME=${gui_home}-layout-rules/config"
		PASS_REGULAR_EXPRESSION "Layout rules: all hold\n"
		FAIL_REGULAR_EXPRESSION "FAILED"
		TIMEOUT 120)
	set(layout_pages "home,toast,games,toast,store,toast,payloads,toast,saves,toast,trophies,toast,settings,settings:1,settings:2,settings:3,settings:4,settings:5,settings:6,diagnostics,confirm")
	set(layout_live_pages "home,toast,games,toast,payloads,toast,saves,toast,trophies,toast,store,toast,settings,settings:1,settings:2,settings:3,settings:4,settings:5,settings:6,pane=on,home,toast,toast:long,games,toast,payloads,toast,saves,toast,trophies,toast,pane=off")
	set(layout_run "")
	set(layout_live_run "")
	foreach(layout_size ${layout_sizes})
		string(APPEND layout_run "${layout_size},${layout_pages},")
		string(APPEND layout_live_run "${layout_size},${layout_live_pages},")
	endforeach()
	# The built-in stores off (Settings puts back one that is missing), so
	# nothing leaves this machine and the Store is always in the same state.
	set(layout_stores "\"stores\": [{\"name\": \"prosperostore.net\", \"url\": \"https://prosperostore.net/api/v1/\", \"kind\": \"catalog\", \"enabled\": false}, {\"name\": \"PKG-Zone\", \"url\": \"https://api.pkg-zone.com\", \"kind\": \"hb-store\", \"enabled\": false}]")
	set(layout_console "${layout_stores}, \"first_run_done\": true, \"console_name\": \"Sala PS4\", \"console_address\": \"192.0.2.10\", \"consoles\": [{\"name\": \"Sala PS4\", \"address\": \"192.0.2.10\", \"type\": \"ps4\"}, {\"name\": \"Quarto PS5\", \"address\": \"192.0.2.24\", \"type\": \"ps5\"}]")
	# The longest resolution (1080p) chosen and the console's technical
	# details unfolded, so both are measured too.
	set(layout_looks "\"stream_resolution\": 1080, \"show_technical_details\": true")
	find_package(Python3 COMPONENTS Interpreter)
	set(layout_block 10)
	foreach(theme ${gui_themes})
	foreach(layout_case en pt)
		set(layout_home "${gui_home}-layout-${layout_case}-${theme}")
		if(layout_case STREQUAL "pt")
			set(layout_language "\"language\": \"pt_PT\", ")
		else()
			set(layout_language "")
		endif()
		file(WRITE "${layout_home}/config/orbislink/settings.json" "{\"check_for_updates\": false, \"theme\": \"${theme}\", ${layout_language}${layout_looks}, ${layout_console}}\n")
		if(theme STREQUAL "dark")
			set(error_home "${gui_home}-layout-store-error-${layout_case}")
			file(READ "${layout_home}/config/orbislink/settings.json" error_settings)
			string(REPLACE "\"enabled\": false" "\"enabled\": true" error_settings "${error_settings}")
			file(WRITE "${error_home}/config/orbislink/settings.json" "${error_settings}")
			add_test(NAME gui_layout_store_error_${layout_case} COMMAND orbislink-gui --software
				--selftest-layout "size=900x480,store,toast,size=1280x800,store,toast")
			set_tests_properties(gui_layout_store_error_${layout_case} PROPERTIES
				ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${error_home};XDG_CONFIG_HOME=${error_home}/config;https_proxy=http://127.0.0.1:9;no_proxy=;${layout_known}"
				PASS_REGULAR_EXPRESSION "Layout: every page measured\n"
				FAIL_REGULAR_EXPRESSION "${layout_fail}"
				TIMEOUT 120)
			if(layout_case STREQUAL "en" AND Python3_Interpreter_FOUND)
				set(outbound_home "${gui_home}-layout-outbound")
				file(READ "${layout_home}/config/orbislink/settings.json" outbound_settings)
				file(WRITE "${outbound_home}/config/orbislink/settings.json" "${outbound_settings}")
				add_test(NAME gui_layout_no_outbound COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/no-outbound.py
					-- $<TARGET_FILE:orbislink-gui> --software --selftest-layout "size=1280x800,${layout_pages}")
				set_tests_properties(gui_layout_no_outbound PROPERTIES
					ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${outbound_home};XDG_CONFIG_HOME=${outbound_home}/config;${layout_known}"
					PASS_REGULAR_EXPRESSION "Layout: every page measured\nOutbound: none\n"
					TIMEOUT 300)
			endif()
		endif()
		if(theme IN_LIST layout_themes)
			add_test(NAME gui_layout_${layout_case}_${theme} COMMAND orbislink-gui --software
				--selftest-layout "${layout_run}")
			set_tests_properties(gui_layout_${layout_case}_${theme} PROPERTIES
				ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${layout_home};XDG_CONFIG_HOME=${layout_home}/config;${layout_known}"
				PASS_REGULAR_EXPRESSION "Layout: every page measured\n"
				FAIL_REGULAR_EXPRESSION "${layout_fail}"
				TIMEOUT 900)
			if(ORBISLINK_LAYOUT_MATRIX STREQUAL "full")
				set(scaled_home "${gui_home}-layout-scaled-${layout_case}-${theme}")
				file(READ "${layout_home}/config/orbislink/settings.json" scaled_settings)
				file(WRITE "${scaled_home}/config/orbislink/settings.json" "${scaled_settings}")
				add_test(NAME gui_layout_scaled_${layout_case}_${theme} COMMAND orbislink-gui --software
					--selftest-layout "size=1280x800,${layout_pages}")
				set_tests_properties(gui_layout_scaled_${layout_case}_${theme} PROPERTIES
					ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5;HOME=${scaled_home};XDG_CONFIG_HOME=${scaled_home}/config;${layout_known}"
					PASS_REGULAR_EXPRESSION "Layout: every page measured\n"
					FAIL_REGULAR_EXPRESSION "${layout_fail}"
					TIMEOUT 300)
			endif()
			if(Python3_Interpreter_FOUND)
				# Each run its own 127.0.<block>.x, so they can run side by side.
				math(EXPR layout_block "${layout_block} + 1")
				set(live_home "${gui_home}-layout-live-${layout_case}-${theme}")
				file(WRITE "${live_home}/settings.template.json" "{\"check_for_updates\": false, \"theme\": \"${theme}\", ${layout_language}${layout_looks}, \"first_run_done\": true}\n")
				add_test(NAME gui_layout_live_${layout_case}_${theme} COMMAND ${Python3_EXECUTABLE}
					${CMAKE_CURRENT_SOURCE_DIR}/with-mock-consoles.py "${live_home}/settings.template.json" ${layout_block}
					-- $<TARGET_FILE:orbislink-gui> --software --selftest-layout "${layout_live_run}")
				set_tests_properties(gui_layout_live_${layout_case}_${theme} PROPERTIES
					ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${live_home};XDG_CONFIG_HOME=${live_home}/config;${layout_known}"
					PASS_REGULAR_EXPRESSION "Layout: every page measured\n"
					FAIL_REGULAR_EXPRESSION "${layout_fail}"
					TIMEOUT 900)
			endif()
		endif()
		# The keyboard alone: Tab round the window, the sidebar, the console
		# cards, Settings' rail and a dialog, Esc back to the opener, a ring
		# at every stop (design_selftest.h).
		set(focus_home "${gui_home}-focus-${layout_case}-${theme}")
		file(READ "${layout_home}/config/orbislink/settings.json" focus_settings)
		file(WRITE "${focus_home}/config/orbislink/settings.json" "${focus_settings}")
		add_test(NAME gui_focus_${layout_case}_${theme} COMMAND orbislink-gui --software --selftest-focus)
		set_tests_properties(gui_focus_${layout_case}_${theme} PROPERTIES
			ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${focus_home};XDG_CONFIG_HOME=${focus_home}/config"
			PASS_REGULAR_EXPRESSION "Focus: clean\n"
			FAIL_REGULAR_EXPRESSION "fault\\(s\\)|missing|no window|${qml_warnings}"
			TIMEOUT 120)
	endforeach()
	# Started in this theme, the five switched live under each Motion
	# setting, with Settings, a dialog and a menu opened in each.
	set(cycle_home "${gui_home}-themes-${theme}")
	file(WRITE "${cycle_home}/config/orbislink/settings.json" "{\"check_for_updates\": false, \"theme\": \"${theme}\", ${layout_console}}\n")
	add_test(NAME gui_theme_cycle_${theme} COMMAND orbislink-gui --software --selftest-themes)
	set_tests_properties(gui_theme_cycle_${theme} PROPERTIES
		ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${cycle_home};XDG_CONFIG_HOME=${cycle_home}/config"
		PASS_REGULAR_EXPRESSION "Themes: 15 switched, the Orbit scene still under Motion Off in 2\n"
		FAIL_REGULAR_EXPRESSION "missing|not taken|drew|no Orbit|${qml_warnings}"
		TIMEOUT 180)
	endforeach()
	# Forgetting a console from its card: the trash arms, the armed button
	# hides the card and keeps the console until the notice goes, Undo
	# brings it back (ConsoleCard.qml, StreamArea.qml).
	# The settings are written afresh before each run, since the run forgets one.
	set(forget_home "${gui_home}-forget")
	file(MAKE_DIRECTORY "${forget_home}/config/orbislink")
	file(WRITE "${forget_home}-settings.json" "{\"check_for_updates\": false, ${layout_console}}\n")
	add_test(NAME gui_forget_console_seed COMMAND ${CMAKE_COMMAND} -E copy
		"${forget_home}-settings.json" "${forget_home}/config/orbislink/settings.json")
	set_tests_properties(gui_forget_console_seed PROPERTIES FIXTURES_SETUP gui_forget_console)
	add_test(NAME gui_forget_console COMMAND orbislink-gui --software --selftest-forget)
	set_tests_properties(gui_forget_console PROPERTIES
		FIXTURES_REQUIRED gui_forget_console
		ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${forget_home};XDG_CONFIG_HOME=${forget_home}/config"
		PASS_REGULAR_EXPRESSION "Forget: armed yes\nForget: card hidden, 2 saved\nForget after Undo: card shown, 2 saved\nForget after the notice: 1 saved\n"
		TIMEOUT 60)
	# The card about OrbisLink TV, with a made-up console: clicked through in
	# English and in Portuguese (details, the releases URL, "Don't show again",
	# the switch in Settings, the "×"); absent with no console, and absent
	# when it was dismissed before. The settings are written afresh before
	# each run, since the run itself changes them.
	set(tip_console "\"console_name\": \"PS4 Sala\", \"console_address\": \"192.0.2.10\", \"consoles\": [{\"name\": \"PS4 Sala\", \"address\": \"192.0.2.10\", \"type\": \"ps4\"}]")
	set(tip_steps "Sibling tip: shown\nSibling tip details: open\nSibling tip link: https://github\\.com/NosferatuZodd7/OrbisLinkTV/releases\nSibling tip after \"Don't show again\": hidden, saved off\nSibling tip after the setting: shown, saved on\nSibling tip after the close button: hidden, saved off\n")
	set(tip_settings_en "{\"check_for_updates\": false, ${tip_console}}")
	set(tip_settings_pt "{\"check_for_updates\": false, \"language\": \"pt_PT\", ${tip_console}}")
	set(tip_settings_no_console "{\"check_for_updates\": false}")
	set(tip_settings_dismissed "{\"check_for_updates\": false, \"show_sibling_tip\": false, ${tip_console}}")
	set(tip_expect_en "${tip_steps}")
	set(tip_expect_pt "${tip_steps}")
	set(tip_expect_no_console "Sibling tip: hidden\n")
	set(tip_expect_dismissed "Sibling tip: hidden\n")
	# English and Portuguese in each theme; the two hidden cases once.
	set(tip_cases no_console dismissed)
	foreach(theme ${gui_themes})
		foreach(lang en pt)
			list(APPEND tip_cases ${lang}_${theme})
			string(REGEX REPLACE "^{" "{\"theme\": \"${theme}\", " tip_settings_${lang}_${theme} "${tip_settings_${lang}}")
			set(tip_expect_${lang}_${theme} "${tip_expect_${lang}}")
		endforeach()
	endforeach()
	foreach(tip_case ${tip_cases})
		set(tip_home "${gui_home}-tip-${tip_case}")
		file(MAKE_DIRECTORY "${tip_home}/config/orbislink")
		file(WRITE "${tip_home}-settings.json" "${tip_settings_${tip_case}}\n")
		set(tip_test "gui_sibling_tip_${tip_case}")
		add_test(NAME ${tip_test}_seed COMMAND ${CMAKE_COMMAND} -E copy
			"${tip_home}-settings.json" "${tip_home}/config/orbislink/settings.json")
		set_tests_properties(${tip_test}_seed PROPERTIES FIXTURES_SETUP ${tip_test})
		add_test(NAME ${tip_test} COMMAND orbislink-gui --software --selftest-sibling-tip)
		set_tests_properties(${tip_test} PROPERTIES
			FIXTURES_REQUIRED ${tip_test}
			ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${tip_home};XDG_CONFIG_HOME=${tip_home}/config"
			PASS_REGULAR_EXPRESSION "${tip_expect_${tip_case}}"
			FAIL_REGULAR_EXPRESSION "${qml_warnings}"
			TIMEOUT 60)
	endforeach()
endif()

# The old logo, which carried a console maker's symbol, stays out.
add_test(NAME no_old_logo COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/no_old_logo.cmake)
# Recorded data and test consoles hold made-up values only.
add_test(NAME no_private_data COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/no_private_data.cmake)
# Exploits are named at most: no link to one anywhere outside third-party/.
add_test(NAME no_exploit_links COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/no_exploit_links.cmake)
# Every string has its translation in every language.
add_test(NAME translations_complete COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/translations_complete.cmake)

foreach(test_name ${ORBISLINK_TESTS})
	add_executable(${test_name} ${test_name}.cpp)
	target_link_libraries(${test_name} PRIVATE orbislink_core)
	target_include_directories(${test_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	add_test(NAME ${test_name} COMMAND ${test_name})
endforeach()
# Each payload's recorded interface (anonymized).
target_compile_definitions(test_providers PRIVATE PROVIDER_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/providers")
# The firmware table as shipped.
target_compile_definitions(test_compat_table PRIVATE COMPAT_DIR="${CMAKE_SOURCE_DIR}/compat")
# ShadowMountPlus's API, 1.7 and 1.7beta1 (made-up answers).
target_compile_definitions(test_shadowmount PRIVATE SMP_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/shadowmount")

find_package(Python3 COMPONENTS Interpreter)
# The QML read as text: dialogs with their own background, and the design
# guard (no colour, type, radius, grid or motion literal and no old Theme
# name beyond scripts/design-allowlist.txt; counts only go down).
if(Python3_Interpreter_FOUND)
	add_test(NAME qml_checks COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/scripts/check-qml.py)
	# WCAG 2.2 AA for the five themes' tokens, and, through the window's own
	# Theme.apply(), for hostile custom colours in each of them.
	if(TARGET orbislink-gui)
		set(contrast_gui --gui $<TARGET_FILE:orbislink-gui>)
	endif()
	add_test(NAME design_contrast COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/scripts/check-contrast.py ${contrast_gui})
	set_tests_properties(design_contrast PROPERTIES PASS_REGULAR_EXPRESSION "every pair at WCAG 2.2 AA" TIMEOUT 120)
	# The reader of the layout reports beside the captures (screenshots.sh
	# runs it in CI): clean and known faults pass; a fault, a fault known at
	# another window size, or a capture without its report, fails.
	foreach(reports_case clean faulty missing other_size)
		set(reports_folder ${reports_case})
		set(reports_size 900x480)
		if(reports_case STREQUAL "other_size")
			set(reports_folder clean)
			set(reports_size 1280x800)
		endif()
		add_test(NAME design_layout_reports_${reports_case} COMMAND ${Python3_EXECUTABLE}
			${CMAKE_SOURCE_DIR}/scripts/check-layout-reports.py
			${CMAKE_CURRENT_SOURCE_DIR}/fixtures/layout-reports/${reports_folder} --size ${reports_size}
			--known ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/layout-reports/known.txt)
	endforeach()
	# A pass regex makes ctest ignore the exit code: the counts say it.
	set_tests_properties(design_layout_reports_clean PROPERTIES PASS_REGULAR_EXPRESSION "Layout reports: 2 read, clean\n")
	set_tests_properties(design_layout_reports_faulty PROPERTIES
		PASS_REGULAR_EXPRESSION "shot 03-files 900x480: clip: [^\n]*\nLayout reports: 2 read, 1 fault\\(s\\)\n")
	set_tests_properties(design_layout_reports_missing PROPERTIES
		PASS_REGULAR_EXPRESSION "shot 02-drop 900x480: no layout report\nLayout reports: 1 read, 1 fault\\(s\\)\n")
	set_tests_properties(design_layout_reports_other_size PROPERTIES
		PASS_REGULAR_EXPRESSION "shot 06-home-known 1280x800: cover: [^\n]*\nLayout reports: 2 read, 1 fault\\(s\\)\n")
endif()

# Integration test with the fake console (tools/mock-console).
if(TARGET orbislink_nova)
	set(nova_built_flag --nova-built)
endif()
if(Python3_Interpreter_FOUND AND ORBISLINK_BUILD_CLI)
	add_test(NAME integration_mock_console
		COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_integration.py
			--cli $<TARGET_FILE:orbislink-cli>
			--mock ${CMAKE_SOURCE_DIR}/tools/mock-console/mock_console.py
			${nova_built_flag})
	set_tests_properties(integration_mock_console PROPERTIES TIMEOUT 180)
endif()

# Pairing with NOVA-HEN's nova-bridge-host (simulated platform), when built.
set(ORBISLINK_NOVA_BRIDGE_HOST "" CACHE FILEPATH "NOVA-HEN's nova-bridge-host, for the NOVA pairing integration test")
if(Python3_Interpreter_FOUND AND ORBISLINK_BUILD_CLI AND TARGET orbislink_nova AND ORBISLINK_NOVA_BRIDGE_HOST)
	add_test(NAME integration_nova_bridge
		COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_nova_bridge.py
			--cli $<TARGET_FILE:orbislink-cli>
			--bridge ${ORBISLINK_NOVA_BRIDGE_HOST})
	set_tests_properties(integration_nova_bridge PROPERTIES TIMEOUT 120)
endif()

# The testing-only options are refused in a stable release by the configure
# itself (CMakeLists.txt): one by one, and none of them in a testing build
# ("-dev.N") or a local one (no version given), which may have them all. On
# Linux and macOS only: a Windows configure needs the toolchain this one got.
if(UNIX)
	set(stable_refuses_options CONSOLE_ENV SHADOWMOUNT TRANSFER PAYLOAD_FETCH)
	if(ORBISLINK_NOVA_SDK_SOURCE)
		# NOVA on needs its SDK: only where this build has it, never fetched for a test.
		list(APPEND stable_refuses_options NOVA)
	endif()
	string(REPLACE ";" "," stable_refuses_all "${stable_refuses_options}")
	set(stable_refuses_run ${CMAKE_COMMAND} -DSOURCE=${CMAKE_SOURCE_DIR} -DNOVA_SDK_DIR=${ORBISLINK_NOVA_SDK_SOURCE})
	foreach(option CONSOLE_ENV SHADOWMOUNT TRANSFER PAYLOAD_FETCH NOVA)
		string(TOLOWER "stable_refuses_${option}" name)
		add_test(NAME ${name} COMMAND ${stable_refuses_run} -DWORK=${CMAKE_CURRENT_BINARY_DIR}/${name}
			-DOPTIONS=${option} -DVERSION=v9.8.7 -DREFUSED=ON -P ${CMAKE_CURRENT_SOURCE_DIR}/stable_refuses.cmake)
	endforeach()
	add_test(NAME stable_refuses_nothing_in_dev COMMAND ${stable_refuses_run}
		-DWORK=${CMAKE_CURRENT_BINARY_DIR}/stable_refuses_nothing_in_dev -DOPTIONS=${stable_refuses_all}
		-DVERSION=v9.8.7-dev.6 -DREFUSED=OFF -P ${CMAKE_CURRENT_SOURCE_DIR}/stable_refuses.cmake)
	add_test(NAME stable_refuses_nothing_in_local COMMAND ${stable_refuses_run}
		-DWORK=${CMAKE_CURRENT_BINARY_DIR}/stable_refuses_nothing_in_local -DOPTIONS=${stable_refuses_all}
		-DVERSION= -DREFUSED=OFF -P ${CMAKE_CURRENT_SOURCE_DIR}/stable_refuses.cmake)
	add_test(NAME stable_refuses_scripts COMMAND ${CMAKE_COMMAND} -DSOURCE=${CMAKE_SOURCE_DIR}
		-DWORK=${CMAKE_CURRENT_BINARY_DIR}/stable_refuses_scripts -P ${CMAKE_CURRENT_SOURCE_DIR}/stable_refuses_scripts.cmake)
endif()
