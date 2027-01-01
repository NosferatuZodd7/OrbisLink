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
	test_saved_queues
	test_who_answers
	test_upload_staging
	test_ftp_listing
	test_ftp_stream
	test_console_captures
	test_remote_move
	test_console_leftovers
	test_title_groups
	test_install_rules
	test_phone_library
	test_console_reading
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
	test_shared_folders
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
	# A console that hangs up: a signal ends a program only outside Windows.
	if(NOT WIN32)
		list(APPEND ORBISLINK_STREAM_TESTS test_stream_dropped)
	endif()
	# A session's picture and sound without a console: --wrap (GNU ld, lld)
	# puts the test in the place of chiaki's network threads.
	if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
		list(APPEND ORBISLINK_STREAM_TESTS test_stream_video)
	endif()
	foreach(test_name ${ORBISLINK_STREAM_TESTS})
		add_executable(${test_name} ${test_name}.cpp)
		target_link_libraries(${test_name} PRIVATE orbislink_stream)
		target_include_directories(${test_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
		add_test(NAME ${test_name} COMMAND ${test_name})
	endforeach()
	if(TARGET test_stream_video)
		foreach(name chiaki_session_start chiaki_session_stop chiaki_session_join chiaki_connect_video_profile_preset)
			target_link_options(test_stream_video PRIVATE "LINKER:--wrap=${name}")
		endforeach()
		# On to the window's own frames, where it is built.
		if(ORBISLINK_BUILD_GUI AND Qt6_FOUND AND TARGET Qt6::Multimedia)
			target_sources(test_stream_video PRIVATE
				${CMAKE_SOURCE_DIR}/src/orbislink/qt/video_bridge.cpp
				${CMAKE_SOURCE_DIR}/src/orbislink/qt/video_bridge.h)
			set_target_properties(test_stream_video PROPERTIES AUTOMOC ON)
			target_link_libraries(test_stream_video PRIVATE Qt6::Gui Qt6::Multimedia)
			target_compile_definitions(test_stream_video PRIVATE ORBISLINK_TEST_VIDEO_BRIDGE=1)
		endif()
	endif()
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

# The connection lost in the middle of a game, with the window's own controller and made up consoles.
if(TARGET test_stream_video AND ORBISLINK_BUILD_GUI AND Qt6_FOUND AND TARGET Qt6::Multimedia AND TARGET orbislink_capture)
	set(ORBISLINK_QT ${CMAKE_SOURCE_DIR}/src/orbislink/qt)
	set(ORBISLINK_RETURN_SOURCES)
	foreach(name stream_controller stream_capture video_bridge audio_output audio_input gamepad)
		list(APPEND ORBISLINK_RETURN_SOURCES ${ORBISLINK_QT}/${name}.cpp ${ORBISLINK_QT}/${name}.h)
	endforeach()
	add_executable(test_stream_return test_stream_return.cpp ${ORBISLINK_RETURN_SOURCES}
		${ORBISLINK_QT}/input_map.cpp ${ORBISLINK_QT}/frame_image.cpp)
	set_target_properties(test_stream_return PROPERTIES AUTOMOC ON)
	target_include_directories(test_stream_return PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)
	target_link_libraries(test_stream_return PRIVATE orbislink_stream orbislink_capture Qt6::Core Qt6::Gui Qt6::Multimedia)
	foreach(name chiaki_session_start chiaki_session_stop chiaki_session_join)
		target_link_options(test_stream_return PRIVATE "LINKER:--wrap=${name}")
	endforeach()
	add_test(NAME test_stream_return COMMAND test_stream_return)
	# The same on screen, with sessions stood in for.
	add_executable(test_stream_stage test_stream_stage.cpp ${CMAKE_SOURCE_DIR}/qml/orbislink/orbislink.qrc)
	set_target_properties(test_stream_stage PROPERTIES AUTORCC ON)
	target_link_libraries(test_stream_stage PRIVATE orbislink_core Qt6::Gui Qt6::Qml Qt6::Quick)
	target_include_directories(test_stream_stage PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	add_test(NAME test_stream_stage COMMAND test_stream_stage)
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
	# It fails each step of an update in turn: 84 s on a good day of the Windows runners.
	set_tests_properties(test_store PROPERTIES TIMEOUT 300)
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

# The Files tab's list (order, filter and dates), and the queue's cards.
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
	add_executable(test_queue_model
		test_queue_model.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/queue_model.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/queue_model.h)
	set_target_properties(test_queue_model PROPERTIES AUTOMOC ON)
	target_link_libraries(test_queue_model PRIVATE orbislink_core Qt6::Core)
	target_include_directories(test_queue_model PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	add_test(NAME test_queue_model COMMAND test_queue_model)
endif()

# The Orbit background: the scene, its bounds, when it stops, and the still
# frame rendered offscreen.
if(ORBISLINK_BUILD_GUI AND Qt6_FOUND)
	add_executable(test_orbit test_orbit.cpp)
	target_link_libraries(test_orbit PRIVATE orbislink_core Qt6::Gui Qt6::Qml Qt6::Quick)
	target_include_directories(test_orbit PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	target_compile_definitions(test_orbit PRIVATE ORBIT_QML_DIR="${CMAKE_SOURCE_DIR}/qml/orbislink")
	add_test(NAME test_orbit COMMAND test_orbit)
	add_executable(test_folder_picker test_folder_picker.cpp)
	target_link_libraries(test_folder_picker PRIVATE orbislink_core Qt6::Gui Qt6::Qml Qt6::Quick)
	target_include_directories(test_folder_picker PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	target_compile_definitions(test_folder_picker PRIVATE ORBISLINK_QML_FOLDER="${CMAKE_SOURCE_DIR}/qml/orbislink")
	add_test(NAME test_folder_picker COMMAND test_folder_picker)
endif()

# The phone page as the app runs it, with the window's controllers stood in for.
if(ORBISLINK_BUILD_GUI AND Qt6_FOUND)
	add_executable(test_phone_page_controller
		test_phone_page_controller.cpp
		phone_page/orbislink/qt/app_controller.h
		phone_page/orbislink/qt/games_controller.h
		phone_page/orbislink/qt/library_controller.h
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/web_remote_controller.cpp)
	set_target_properties(test_phone_page_controller PROPERTIES AUTOMOC ON)
	target_link_libraries(test_phone_page_controller PRIVATE orbislink_core Qt6::Core)
	if(TARGET orbislink_fpkg)
		target_link_libraries(test_phone_page_controller PRIVATE orbislink_fpkg)
	endif()
	target_include_directories(test_phone_page_controller BEFORE PRIVATE
		${CMAKE_CURRENT_SOURCE_DIR}/phone_page ${CMAKE_CURRENT_SOURCE_DIR})
	add_test(NAME test_phone_page_controller COMMAND test_phone_page_controller)
endif()

# The PC kept awake while the app works, on a bus of the test's own.
find_program(ORBISLINK_DBUS_RUN dbus-run-session)
if(ORBISLINK_BUILD_GUI AND TARGET Qt6::DBus AND ORBISLINK_DBUS_RUN)
	add_executable(test_stay_awake test_stay_awake.cpp ${CMAKE_SOURCE_DIR}/src/orbislink/qt/stay_awake.cpp)
	set_target_properties(test_stay_awake PROPERTIES AUTOMOC ON)
	target_link_libraries(test_stay_awake PRIVATE orbislink_core Qt6::Core Qt6::DBus)
	target_compile_definitions(test_stay_awake PRIVATE ORBISLINK_HAS_DBUS=1)
	target_include_directories(test_stay_awake PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	add_test(NAME test_stay_awake COMMAND ${ORBISLINK_DBUS_RUN} -- $<TARGET_FILE:test_stay_awake>)
endif()

# The PS1/PS2 converter as the window drives it, with the app stood in for.
if(ORBISLINK_BUILD_GUI AND Qt6_FOUND AND TARGET orbislink_fpkg)
	add_executable(test_games_controller
		test_games_controller.cpp
		games_controller/orbislink/qt/app_controller.h
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/games_controller.h
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/games_controller.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/archive_tool.cpp)
	set_target_properties(test_games_controller PROPERTIES AUTOMOC ON)
	target_link_libraries(test_games_controller PRIVATE orbislink_core orbislink_fpkg Qt6::Core Qt6::Gui)
	target_include_directories(test_games_controller BEFORE PRIVATE
		${CMAKE_CURRENT_SOURCE_DIR}/games_controller ${CMAKE_CURRENT_SOURCE_DIR})
	add_test(NAME test_games_controller COMMAND test_games_controller)
	add_executable(test_game_dialog test_game_dialog.cpp)
	target_link_libraries(test_game_dialog PRIVATE orbislink_core Qt6::Gui Qt6::Qml Qt6::Quick)
	target_include_directories(test_game_dialog PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	target_compile_definitions(test_game_dialog PRIVATE ORBISLINK_QML_FOLDER="${CMAKE_SOURCE_DIR}/qml/orbislink")
	add_test(NAME test_game_dialog COMMAND test_game_dialog)
endif()

# The copies to this PC as the window drives them, with the app stood in for.
if(ORBISLINK_BUILD_GUI AND Qt6_FOUND)
	add_executable(test_library_controller
		test_library_controller.cpp
		library_page/orbislink/qt/app_controller.h
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/library_controller.h
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/library_controller.cpp)
	set_target_properties(test_library_controller PROPERTIES AUTOMOC ON)
	target_link_libraries(test_library_controller PRIVATE orbislink_core Qt6::Core Qt6::Gui)
	target_include_directories(test_library_controller BEFORE PRIVATE
		${CMAKE_CURRENT_SOURCE_DIR}/library_page ${CMAKE_CURRENT_SOURCE_DIR})
	add_test(NAME test_library_controller COMMAND test_library_controller)
endif()

# The save vault as the window drives it, against an FTP server in memory.
if(ORBISLINK_BUILD_GUI AND Qt6_FOUND AND TARGET Qt6::Sql)
	add_executable(test_saves_controller
		test_saves_controller.cpp
		saves_page/orbislink/qt/app_controller.h
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/saves_controller.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/save_database.cpp)
	set_target_properties(test_saves_controller PROPERTIES AUTOMOC ON)
	target_link_libraries(test_saves_controller PRIVATE orbislink_core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Sql)
	target_include_directories(test_saves_controller BEFORE PRIVATE
		${CMAKE_CURRENT_SOURCE_DIR}/saves_page ${CMAKE_CURRENT_SOURCE_DIR})
	# The save helper's file is one and no other: the test gives its own answers about it.
	target_compile_definitions(test_saves_controller PRIVATE helperFileValid=testHelperFileValid
		readHelperBytes=testReadHelperBytes newestFirmware=testNewestFirmware)
	add_test(NAME test_saves_controller COMMAND test_saves_controller)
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
	add_executable(test_nova_dialog test_nova_dialog.cpp)
	target_link_libraries(test_nova_dialog PRIVATE orbislink_core Qt6::Gui Qt6::Qml Qt6::Quick)
	target_include_directories(test_nova_dialog PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	target_compile_definitions(test_nova_dialog PRIVATE NOVA_QML_DIR="${CMAKE_SOURCE_DIR}/qml/orbislink")
	add_test(NAME test_nova_dialog COMMAND test_nova_dialog)
	if(TARGET orbislink_nova AND TARGET nova::mock_bridge AND UNIX)
		# The whole window: NOVA's own port on 127.0.0.1, so one at a time.
		add_executable(test_nova_gui test_nova_gui.cpp)
		add_dependencies(test_nova_gui orbislink-gui)
		target_link_libraries(test_nova_gui PRIVATE orbislink_nova nova::mock_bridge Qt6::Core)
		target_include_directories(test_nova_gui PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
		target_compile_definitions(test_nova_gui PRIVATE ORBISLINK_GUI="$<TARGET_FILE:orbislink-gui>"
			NOVA_SDK_FIXTURES="${ORBISLINK_NOVA_SDK_SOURCE}/fixtures")
		add_test(NAME test_nova_gui COMMAND test_nova_gui)
		set_tests_properties(test_nova_gui PROPERTIES TIMEOUT 300 RESOURCE_LOCK nova_port)
	endif()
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
	if(NOT TARGET orbislink_nova)
		add_test(NAME gui_connect_nova_compiled_out COMMAND ${CMAKE_COMMAND} -DBINARY=$<TARGET_FILE:orbislink-gui>
			-DREPOSITORIES=NosferatuZodd7/NOVA-HEN -DNOVA_FUNCTIONS=ON -P ${CMAKE_CURRENT_SOURCE_DIR}/no_payload_fetch.cmake)
	endif()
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
	# Titan Core and kstuff-lite from their authors' releases likewise: exactly
	# when ORBISLINK_WITH_PAYLOAD_FETCH is on; a stable build has none of it.
	if(ORBISLINK_WITH_PAYLOAD_FETCH)
		set(payload_fetch "offered")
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
	# back with its focus ring; and a move followed across a change of
	# console ends as moved.
	if(ORBISLINK_WITH_SHADOWMOUNT)
		set(smp_steps "ShadowMountPlus page: found, 1 game\\(s\\), 2 drive\\(s\\)\nShadowMountPlus network warning: shown\nShadowMountPlus game name and version: plain text, 0 picture request\\(s\\)\nShadowMountPlus drive box: nothing chosen\nShadowMountPlus actions without confirmed: 0 sent\nShadowMountPlus first mount: asked first, with the warning, 0 sent\nShadowMountPlus mount after Confirm: 1 sent\nShadowMountPlus uninstall question: open, focus on Cancel\nShadowMountPlus uninstall after Esc: 0 sent, focus back on Uninstall\nShadowMountPlus Move menu: 1 drive\\(s\\)\nShadowMountPlus move question after Esc: 0 sent, focus back on Move\nShadowMountPlus move to the internal drive: warning shown, backup switch required\nShadowMountPlus move across a console switch: followed to the end, 1 move request\\(s\\)\nShadowMountPlus notice: plain text\nShadowMountPlus uninstall after Confirm: 1 sent, [{]\"title_id\":\"PPSA00000\"[}]\nShared text pieces given markup: shown\nShadowMountPlus pictures fetched: 0\n")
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
	# The console picker opened: no item cut short, in English and in Portuguese.
	add_test(NAME gui_console_menu COMMAND orbislink-gui --software --print-diagnostics)
	set_tests_properties(gui_console_menu PROPERTIES
		ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${gui_home}-menu;XDG_CONFIG_HOME=${gui_home}-menu/config"
		PASS_REGULAR_EXPRESSION "Console menu: every item whole\n"
		TIMEOUT 60)
	file(WRITE "${gui_home}-menu-pt/config/orbislink/settings.json" "{\"language\": \"pt_PT\"}\n")
	add_test(NAME gui_console_menu_pt COMMAND orbislink-gui --software --print-diagnostics)
	set_tests_properties(gui_console_menu_pt PROPERTIES
		ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${gui_home}-menu-pt;XDG_CONFIG_HOME=${gui_home}-menu-pt/config"
		PASS_REGULAR_EXPRESSION "Console menu: every item whole\n"
		TIMEOUT 60)
	# The Store's removal question (ConfirmDialog): focus on Cancel, Esc and
	# Enter on Cancel confirm nothing, Confirm confirms once, and the C++
	# side refuses a removal without `confirmed`; in both languages.
	if(TARGET orbislink_store)
		set(confirm_steps "Confirm dialog: open, focus on Cancel\nConfirm dialog after Esc: closed, 0 confirmed\nConfirm dialog noted by the app: yes while open, no once closed\nConfirm dialog after Enter on Cancel: closed, 0 confirmed\nConfirm dialog after Confirm: closed, 1 confirmed\nConfirm dialog consent: off until ticked\nStore removal without confirmed: refused\n")
		foreach(confirm_case en pt)
			set(confirm_home "${gui_home}-confirm-${confirm_case}")
			if(confirm_case STREQUAL "pt")
				file(WRITE "${confirm_home}/config/orbislink/settings.json" "{\"check_for_updates\": false, \"first_run_done\": true, \"language\": \"pt_PT\"}\n")
			else()
				file(WRITE "${confirm_home}/config/orbislink/settings.json" "{\"check_for_updates\": false, \"first_run_done\": true}\n")
			endif()
			add_test(NAME gui_confirm_${confirm_case} COMMAND orbislink-gui --software --selftest-confirm)
			set_tests_properties(gui_confirm_${confirm_case} PROPERTIES
				ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${confirm_home};XDG_CONFIG_HOME=${confirm_home}/config"
				PASS_REGULAR_EXPRESSION "${confirm_steps}"
				TIMEOUT 60)
		endforeach()
	endif()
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
	foreach(tip_case en pt no_console dismissed)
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
			TIMEOUT 60)
	endforeach()
	# Damaged settings: the window opens with the copy in their place, and tells it.
	set(damaged_home "${gui_home}-damaged")
	file(WRITE "${damaged_home}-settings.json" "{\"check_for_updates\": fal")
	file(WRITE "${damaged_home}/config/orbislink/settings.json.copy-2026-01-02" "{\"check_for_updates\": false, \"first_run_done\": true}\n")
	add_test(NAME gui_damaged_settings_seed COMMAND ${CMAKE_COMMAND} -E copy
		"${damaged_home}-settings.json" "${damaged_home}/config/orbislink/settings.json")
	set_tests_properties(gui_damaged_settings_seed PROPERTIES FIXTURES_SETUP gui_damaged_settings)
	# "." where the log has ";": here that would make several expressions, any of them enough.
	add_test(NAME gui_damaged_settings COMMAND orbislink-gui --software --print-diagnostics)
	set_tests_properties(gui_damaged_settings PROPERTIES
		FIXTURES_REQUIRED gui_damaged_settings
		ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${damaged_home};XDG_CONFIG_HOME=${damaged_home}/config"
		PASS_REGULAR_EXPRESSION "Damaged: settings\\.json. kept as settings\\.json\\.damaged-[0-9-]+. using the copy from 20"
		TIMEOUT 60)
	# Settings that cannot be read (a folder, here): the same with the copy, and that nothing is saved.
	set(unread_home "${gui_home}-unread")
	file(MAKE_DIRECTORY "${unread_home}/config/orbislink/settings.json")
	file(WRITE "${unread_home}/config/orbislink/settings.json.copy-2026-01-02" "{\"check_for_updates\": false, \"first_run_done\": true}\n")
	add_test(NAME gui_unread_settings COMMAND orbislink-gui --software --print-diagnostics)
	set_tests_properties(gui_unread_settings PROPERTIES
		ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${unread_home};XDG_CONFIG_HOME=${unread_home}/config"
		PASS_REGULAR_EXPRESSION "Could not be read, so nothing is saved: settings\\.json. using the copy from 2026-01-02"
		TIMEOUT 60)
endif()

# The old logo, which carried a console maker's symbol, stays out.
add_test(NAME no_old_logo COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/no_old_logo.cmake)
# Recorded data and test consoles hold made-up values only.
add_test(NAME no_private_data COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/no_private_data.cmake)
# Exploits are named at most: no link to one anywhere outside third-party/.
add_test(NAME no_exploit_links COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/no_exploit_links.cmake)
# Only NovaNotice's fixed sentences are ever shown on a console's screen.
add_test(NAME nova_notice_text COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/nova_notice_text.cmake)
# The release a NOVA Bridge announces only informs: nothing decides by it.
add_test(NAME nova_release_only_informs COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/nova_release_only_informs.cmake)
# The pages take the way to an installer from AppController::installerWays().
add_test(NAME installer_ways COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/installer_ways.cmake)
# Every string has its translation in every language.
add_test(NAME translations_complete COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/translations_complete.cmake)

foreach(test_name ${ORBISLINK_TESTS})
	add_executable(${test_name} ${test_name}.cpp)
	target_link_libraries(${test_name} PRIVATE orbislink_core)
	target_include_directories(${test_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	add_test(NAME ${test_name} COMMAND ${test_name})
endforeach()
# It lets consoles go silent, and waits: 84 s on the Windows runners.
set_tests_properties(test_install_queue PROPERTIES TIMEOUT 300)
# Each payload's recorded interface (anonymized).
target_compile_definitions(test_title_groups PRIVATE GROUP_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
target_compile_definitions(test_install_rules PRIVATE RULES_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
target_compile_definitions(test_providers PRIVATE PROVIDER_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/providers")
# The firmware table as shipped.
target_compile_definitions(test_compat_table PRIVATE COMPAT_DIR="${CMAKE_SOURCE_DIR}/compat")
# ShadowMountPlus's API, 1.7 and 1.7beta1 (made-up answers).
target_compile_definitions(test_shadowmount PRIVATE SMP_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/shadowmount")

# Integration test with the fake console (tools/mock-console).
find_package(Python3 COMPONENTS Interpreter)
if(TARGET orbislink_nova)
	set(nova_built_flag --nova-built)
endif()
if(Python3_Interpreter_FOUND AND ORBISLINK_BUILD_CLI)
	add_test(NAME integration_mock_console
		COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_integration.py
			--cli $<TARGET_FILE:orbislink-cli>
			--mock ${CMAKE_SOURCE_DIR}/tools/mock-console/mock_console.py
			${nova_built_flag})
	set_tests_properties(integration_mock_console PROPERTIES TIMEOUT 180 RESOURCE_LOCK mock_consoles)
endif()

# How the CI gets its packages: the real apt, in a folder of its own.
find_program(APT_GET apt-get)
if(Python3_Interpreter_FOUND AND APT_GET AND NOT CMAKE_CROSSCOMPILING)
	add_test(NAME ci_packages
		COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_ci_packages.py
			${CMAKE_SOURCE_DIR}/scripts/ci-packages.sh)
	set_tests_properties(ci_packages PROPERTIES TIMEOUT 120)
endif()

# The FFmpeg the Windows builds are made with: this file and no other.
if(Python3_Interpreter_FOUND AND UNIX AND NOT CMAKE_CROSSCOMPILING)
	add_test(NAME fetch_ffmpeg
		COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_fetch_ffmpeg.py ${CMAKE_SOURCE_DIR})
endif()

# The window as built against the fake console: which jailbreak and which
# installer it shows as the console restarts with another.
if(Python3_Interpreter_FOUND AND TARGET orbislink-gui)
	add_test(NAME integration_jailbreak
		COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_jailbreak.py
			--gui $<TARGET_FILE:orbislink-gui>
			--mock ${CMAKE_SOURCE_DIR}/tools/mock-console/mock_console.py)
	# One at a time: a mock of one would answer on a port where the other has nobody.
	set_tests_properties(integration_jailbreak PROPERTIES TIMEOUT 480 RESOURCE_LOCK mock_consoles)
	# Cheats, Payloads and the help texts, for each enabler a console may run.
	add_test(NAME integration_enablers
		COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_enablers.py
			--gui $<TARGET_FILE:orbislink-gui>
			--mock ${CMAKE_SOURCE_DIR}/tools/mock-console/mock_console.py)
	set_tests_properties(integration_enablers PROPERTIES TIMEOUT 480 RESOURCE_LOCK mock_consoles)
	# Two consoles, and the one in use changed at every moment: each gets its own jobs only.
	add_test(NAME integration_consoles
		COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_consoles.py
			--gui $<TARGET_FILE:orbislink-gui>
			--mock ${CMAKE_SOURCE_DIR}/tools/mock-console/mock_console.py)
	set_tests_properties(integration_consoles PROPERTIES TIMEOUT 900 RESOURCE_LOCK mock_consoles)
	add_test(NAME integration_ps5_install
		COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_ps5_install.py
			--gui $<TARGET_FILE:orbislink-gui>
			--mock ${CMAKE_SOURCE_DIR}/tools/mock-console/mock_console.py)
	set_tests_properties(integration_ps5_install PROPERTIES TIMEOUT 240 RESOURCE_LOCK mock_consoles)
	add_test(NAME integration_ps5_programs
		COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_ps5_programs.py
			--gui $<TARGET_FILE:orbislink-gui>
			--mock ${CMAKE_SOURCE_DIR}/tools/mock-console/mock_console.py)
	set_tests_properties(integration_ps5_programs PROPERTIES TIMEOUT 120 RESOURCE_LOCK mock_consoles)
	add_test(NAME integration_one_window
		COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_one_window.py
			--gui $<TARGET_FILE:orbislink-gui>)
	set_tests_properties(integration_one_window PROPERTIES TIMEOUT 240 RESOURCE_LOCK mock_consoles)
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
