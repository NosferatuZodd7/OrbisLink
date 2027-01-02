# SPDX-License-Identifier: AGPL-3.0-or-later
set(ORBISLINK_TESTS
	test_json
	test_sfo
	test_pkg_inspector
	test_pkg_parts
	test_ps5_converter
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
	test_activity
	test_activity_keeper
	test_send_budget
	test_game_parts
	test_ascii_scene
	test_install_rules
	test_phone_library
	test_console_reading
	test_providers
	test_settings
	test_console_probe
	test_console_said
	test_link_rate
	test_console_locator
	test_update
	test_pcm_convert
	test_qr_code
	test_sound_level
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
	test_prepare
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
	add_executable(test_stream_stage test_stream_stage.cpp ${CMAKE_SOURCE_DIR}/qml/orbislink/orbislink.qrc
		${CMAKE_SOURCE_DIR}/third-party/figtree/fonts.qrc)
	set_target_properties(test_stream_stage PROPERTIES AUTORCC ON)
	target_link_libraries(test_stream_stage PRIVATE orbislink_core Qt6::Gui Qt6::Qml Qt6::Quick)
	target_include_directories(test_stream_stage PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	add_test(NAME test_stream_stage COMMAND test_stream_stage)
endif()

# The light that follows the game's sound, from the sound output to the window.
if(ORBISLINK_BUILD_GUI AND Qt6_FOUND AND TARGET Qt6::Multimedia)
	add_executable(test_sound_light test_sound_light.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/audio_output.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/audio_output.h
		${CMAKE_SOURCE_DIR}/qml/orbislink/orbislink.qrc)
	set_target_properties(test_sound_light PROPERTIES AUTOMOC ON AUTORCC ON)
	target_link_libraries(test_sound_light PRIVATE orbislink_core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Multimedia)
	target_include_directories(test_sound_light PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)
	add_test(NAME test_sound_light COMMAND test_sound_light)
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

# The pictures of payloads: what of them is decoded, and how.
if(ORBISLINK_BUILD_GUI AND Qt6_FOUND)
	add_executable(test_payload_picture
		test_payload_picture.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/payload_picture.cpp)
	target_link_libraries(test_payload_picture PRIVATE orbislink_core Qt6::Core Qt6::Gui)
	target_include_directories(test_payload_picture PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	add_test(NAME test_payload_picture COMMAND test_payload_picture)
	set_tests_properties(test_payload_picture PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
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
	# The scene drawn with letters, on screen.
	add_executable(test_ascii_item test_ascii_item.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/ascii_item.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/ascii_item.h)
	set_target_properties(test_ascii_item PROPERTIES AUTOMOC ON)
	target_link_libraries(test_ascii_item PRIVATE orbislink_core Qt6::Gui Qt6::Qml Qt6::Quick)
	target_include_directories(test_ascii_item PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	target_compile_definitions(test_ascii_item PRIVATE
		ASCII_FONT="${CMAKE_SOURCE_DIR}/third-party/jetbrains-mono/JetBrainsMono-Regular.ttf")
	add_test(NAME test_ascii_item COMMAND test_ascii_item)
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
	target_link_libraries(test_phone_page_controller PRIVATE orbislink_core Qt6::Gui)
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
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/archive_tool.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/backdrop.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/converter_tool.cpp)
	set_target_properties(test_games_controller PROPERTIES AUTOMOC ON)
	# ps5upload's converter is one file and no other: the test gives its own.
	target_compile_definitions(test_games_controller PRIVATE converterReleases=testConverterReleases
		PORTUGUESE="${CMAKE_SOURCE_DIR}/translations/orbislink_pt_PT.qm")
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
	set_tests_properties(test_nova_controller PROPERTIES RESOURCE_LOCK nova_port) # Connect NOVA looks for one there first
	if(TARGET orbislink_nova AND TARGET nova::mock_bridge)
		add_executable(test_nova_console test_nova_console.cpp
			${CMAKE_SOURCE_DIR}/src/orbislink/qt/nova_console_controller.cpp)
		set_target_properties(test_nova_console PROPERTIES AUTOMOC ON)
		target_link_libraries(test_nova_console PRIVATE orbislink_core Qt6::Core orbislink_nova nova::mock_bridge)
		target_include_directories(test_nova_console PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
		target_compile_definitions(test_nova_console PRIVATE
			NOVA_SDK_FIXTURES="${ORBISLINK_NOVA_SDK_SOURCE}/fixtures")
		add_test(NAME test_nova_console COMMAND test_nova_console)
	endif()
	# The screen "Prepare the console": the registration through NOVA, from its first question to the PIN forgotten.
	add_executable(test_prepare_controller test_prepare_controller.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/prepare_controller.cpp)
	set_target_properties(test_prepare_controller PROPERTIES AUTOMOC ON)
	target_link_libraries(test_prepare_controller PRIVATE orbislink_core Qt6::Core)
	target_include_directories(test_prepare_controller PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	if(TARGET orbislink_nova AND TARGET nova::mock_bridge)
		target_link_libraries(test_prepare_controller PRIVATE orbislink_nova nova::mock_bridge)
		target_compile_definitions(test_prepare_controller PRIVATE
			NOVA_SDK_FIXTURES="${ORBISLINK_NOVA_SDK_SOURCE}/fixtures")
	endif()
	add_test(NAME test_prepare_controller COMMAND test_prepare_controller)
	# What that screen knows and does, with the app's own controllers: only Remote Play is stood in for.
	add_executable(test_prepare_host test_prepare_host.cpp
		prepare_host/orbislink/qt/stream_controller.h
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/prepare_host.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/prepare_controller.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/nova_controller.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/app_controller.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/backdrop.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/ftp_model.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/queue_model.cpp
		${CMAKE_SOURCE_DIR}/src/orbislink/qt/shadowmount_control.cpp)
	set_target_properties(test_prepare_host PROPERTIES AUTOMOC ON)
	set_source_files_properties(${CMAKE_SOURCE_DIR}/src/orbislink/qt/prepare_host.cpp PROPERTIES
		COMPILE_DEFINITIONS ORBISLINK_HAS_STREAM=1) # of this folder's targets only
	target_link_libraries(test_prepare_host PRIVATE orbislink_core Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick)
	target_include_directories(test_prepare_host BEFORE PRIVATE
		${CMAKE_CURRENT_SOURCE_DIR}/prepare_host ${CMAKE_CURRENT_SOURCE_DIR})
	target_compile_definitions(test_prepare_host PRIVATE ORBISLINK_VERSION_STRING="test")
	if(TARGET orbislink_nova)
		target_link_libraries(test_prepare_host PRIVATE orbislink_nova)
	endif()
	add_test(NAME test_prepare_host COMMAND test_prepare_host)
	set_tests_properties(test_prepare_host PROPERTIES RESOURCE_LOCK nova_port) # the app looks for a NOVA at its console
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
	# The tests that draw something run once per theme (the saved "theme"),
	# and fail on a QML warning in any of them.
	set(gui_themes dark glass light orbit-graphite orbit-indigo tactical ember bloom)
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
	# NOVA's entry, indicator and page: exactly when ORBISLINK_WITH_NOVA is on.
	if(TARGET orbislink_nova)
		set(nova_ways "win:nova-entry,win:nova-indicator")
	else()
		set(nova_ways "win:nova-none,win:nova-none-entry,win:nova-none-indicator")
	endif()
	file(WRITE "${gui_home}-nova-page/config/orbislink/settings.json" "{\"check_for_updates\": false, \"first_run_done\": true, \"console_name\": \"Sala PS4\", \"console_address\": \"192.0.2.10\", \"consoles\": [{\"name\": \"Sala PS4\", \"address\": \"192.0.2.10\", \"type\": \"ps4\"}]}\n")
	add_test(NAME gui_nova_page COMMAND orbislink-gui --software --selftest-layout "size=1280x800,home,${nova_ways},size=900x480,${nova_ways}")
	set_tests_properties(gui_nova_page PROPERTIES
		ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${gui_home}-nova-page;XDG_CONFIG_HOME=${gui_home}-nova-page/config"
		PASS_REGULAR_EXPRESSION "Layout: every page measured\n"
		FAIL_REGULAR_EXPRESSION "fault\\(s\\)|missing|no window"
		TIMEOUT 60)
	# Titan Core, the kstuffs, etaHEN and nexHEN from their authors' releases likewise: exactly
	# when ORBISLINK_WITH_PAYLOAD_FETCH is on; a stable build has none of it.
	if(ORBISLINK_WITH_PAYLOAD_FETCH)
		set(payload_fetch "offered \\(TITAN-CORE, kstuff-lite, kstuff-ng, kstuff-14xx, kstuff-ng-p2k, etaHEN, nexHEN\\)")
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
	# ends as moved; and Settings' way to the page saves what was typed
	# (the services then restart and log in between).
	if(ORBISLINK_WITH_SHADOWMOUNT)
		set(smp_steps "ShadowMountPlus page: found, 1 game\\(s\\), 2 drive\\(s\\)\nShadowMountPlus network warning: shown\nShadowMountPlus game name and version: plain text, 0 picture request\\(s\\)\nShadowMountPlus drive box: nothing chosen\nShadowMountPlus actions without confirmed: 0 sent\nShadowMountPlus first mount: asked first, with the warning, 0 sent\nShadowMountPlus mount after Confirm: 1 sent\nShadowMountPlus uninstall question: open, focus on Cancel\nShadowMountPlus uninstall after Esc: 0 sent, focus back on Uninstall\nShadowMountPlus Move menu: 1 drive\\(s\\)\nShadowMountPlus move question after Esc: 0 sent, focus back on Move\nShadowMountPlus move to the internal drive: warning shown, backup switch required\nShadowMountPlus move across a console switch: followed to the end, 1 move request\\(s\\)\nShadowMountPlus notice: plain text\nShadowMountPlus uninstall after Confirm: 1 sent, [{]\"title_id\":\"PPSA00000\"[}]\nShared text pieces given markup: shown\nShadowMountPlus pictures fetched: 0\n.*ShadowMountPlus from Settings: changes saved, Settings closed, page shadowmount\n")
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
		set(confirm_steps "Confirm dialog: open, focus on Cancel\nConfirm dialog after Esc: closed, 0 confirmed\nConfirm dialog noted by the app: yes while open, no once closed\nConfirm dialog after Enter on Cancel: closed, 0 confirmed\nConfirm dialog after Confirm: closed, 1 confirmed\nConfirm dialog consent: off until ticked\nStore removal without confirmed: refused\n")
		set(payload_warning_en "This runs code on the console, at your own risk\\.")
		set(payload_warning_pt "Isto corre código na consola, por tua conta e risco\\.")
		foreach(theme ${gui_themes})
		foreach(confirm_case en pt)
			set(confirm_home "${gui_home}-confirm-${confirm_case}-${theme}")
			if(confirm_case STREQUAL "pt")
				file(WRITE "${confirm_home}/config/orbislink/settings.json" "{\"check_for_updates\": false, \"first_run_done\": true, \"theme\": \"${theme}\", \"language\": \"pt_PT\"}\n")
			else()
				file(WRITE "${confirm_home}/config/orbislink/settings.json" "{\"check_for_updates\": false, \"first_run_done\": true, \"theme\": \"${theme}\"}\n")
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
	# another or covered by anything (a pane), none cut by a page or
	# a list it cannot be scrolled into, no text cut, one height per control
	# size (src/orbislink/qt/layout_report.h). Each list or page that scrolls
	# is measured down to its end.
	#   gui_layout_<lang>_<theme>         consoles that never answer (192.0.2.x)
	#   gui_layout_live_<lang>_<theme>    consoles that answer (FTP, the
	#                                     installer: tools/mock-console through
	#                                     with-mock-consoles.py), so the pages
	#                                     and Settings' sections read them and the
	#                                     transfers pane opens beside each page;
	#                                     the Store with a catalog (mock_store.py)
	#   gui_layout_pane_<lang>_<theme>    every surface of the transfers pane in
	#                                     one run: the files, their menus and
	#                                     dialogs, the queue in each state, the
	#                                     column left when the pane closes; and
	#                                     the menus of Remote Play's bar beside it,
	#                                     of the games and of the saves
	#                                     (kPaneSurfaces in layout_report.cpp)
	#   gui_layout_pane_scaled_<lang>_<theme>  the same at a real 150 %
	#   gui_layout_win_<lang>_<theme>     every other surface of the window, forced
	#                                     open against the same consoles: the cards
	#                                     in each state, their menus, tooltips, the
	#                                     dialogs of Remote Play, the TV, the first
	#                                     run, updates and Settings, both logs,
	#                                     sessions with no console, the queue over
	#                                     the picture ("win:" in kPaneSurfaces);
	#                                     "combos": each list of the page before it
	#   gui_layout_pages_<lang>_<theme>   Games, the converter, Captures, the Store,
	#                                     Payloads, Saves, Trophies and ShadowMountPlus
	#                                     with nothing yet, then full: each state,
	#                                     menu and dialog of theirs, against made-up
	#                                     libraries on both consoles and this PC
	#                                     (layout_pages_data.py, --pages)
	#   gui_layout_nova_<lang>_<theme>    NOVA's page in each state, its dialogs and
	#                                     its line in Settings (builds with it);
	#                                     at 900x480 beside the transfers pane too
	#   gui_layout_first_<lang>_<theme>   the pages with no console saved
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
	set(ORBISLINK_LAYOUT_MATRIX "full" CACHE STRING "Layout tests: full (5 themes, 4 sizes, 150 %) or subset")
	set_property(CACHE ORBISLINK_LAYOUT_MATRIX PROPERTY STRINGS full subset)
	if(ORBISLINK_LAYOUT_MATRIX STREQUAL "subset")
		set(layout_themes dark light)
		set(layout_sizes "size=1280x800" "size=900x480")
	else()
		set(layout_themes ${gui_themes})
		# Ember with other colours: the same measures, letter by letter.
		list(REMOVE_ITEM layout_themes bloom)
		set(layout_sizes "size=900x480" "size=1280x800" "size=1440x900" "size=1920x1080")
	endif()
	set(layout_fail "fault\\(s\\)|missing|no window|${qml_warnings}")
	add_test(NAME gui_layout_rules COMMAND orbislink-gui --software --selftest-layout-rules)
	set_tests_properties(gui_layout_rules PROPERTIES
		ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${gui_home}-layout-rules;XDG_CONFIG_HOME=${gui_home}-layout-rules/config"
		PASS_REGULAR_EXPRESSION "Layout rules: all hold\n"
		FAIL_REGULAR_EXPRESSION "FAILED"
		TIMEOUT 120)
	set(layout_pages "home,toast,games,toast,store,toast,payloads,toast,saves,toast,trophies,toast,settings,settings:1,settings:2,settings:3,settings:4,settings:5,settings:6,settings:7,diagnostics,confirm")
	set(layout_first_pages "home,toast,toast:long,games,store,payloads,saves,win:save-resign-no-ps5,win:decrypted-prepare-no-ps5,win:decrypted-none,trophies,settings,settings:2,settings:3")
	set(layout_live_pages "home,toast,toast:long,games,toast,payloads,toast,toast:long,saves,toast,toast:long,trophies,toast,store,toast,toast:long,settings,settings:1,settings:2,settings:3,settings:4,settings:5,settings:6,settings:7,pane=on,home,toast,toast:long,games,toast,payloads,toast,toast:long,saves,toast,toast:long,trophies,toast,store,toast,toast:long,pane=off")
	set(layout_kinds pane win pages pane_scaled)
	if(TARGET orbislink_nova)
		string(APPEND layout_pages ",win:nova-page,win:nova-page-end")
		string(APPEND layout_first_pages ",win:nova-page,win:nova-no-console")
		list(APPEND layout_kinds nova)
		set(layout_nova nova-off nova-off-end nova-to-pair nova-working nova-first-reading nova-on nova-details nova-end
			nova-console nova-console-end nova-power nova-control nova-toolbox nova-console-allow nova-console-again
			nova-permission nova-restart nova-restarted nova-update nova-install nova-unclear nova-silent nova-forget
			nova-remove nova-connect nova-connect-yes nova-file nova-refused nova-differ nova-load-again nova-load-again-yes nova-pair nova-pair-again nova-error
			nova-last)
		list(JOIN layout_nova ",pane:" layout_nova_pane)
		list(JOIN layout_nova ",win:" layout_nova)
		set(layout_nova_run "home")
		foreach(layout_size ${layout_sizes})
			string(APPEND layout_nova_run ",${layout_size},win:nova-settings,win:nova-line,win:${layout_nova}")
		endforeach()
		string(APPEND layout_nova_run ",size=900x480,pane:${layout_nova_pane}")
	endif()
	# In the order they can be reached: at every size the files, then the
	# queue under way, then the installer gone and last the FTP gone too.
	set(layout_pane_hud hud-more hud-more-closed hud-quality hud-end
		games-filter-menu games-sort-menu games-place-menu saves-platform-menu saves-sort-menu)
	set(layout_pane_files files files-picked files-filtered files-download pinned-menu sort-menu server-menu picked-menu
		row-menu folder-menu rename permissions editor delete delete-many server-stop server-writable move-to
		move-new-folder console-menu files-empty files-loading files-error files-error-details)
	set(layout_pane_done queue-done)
	set(layout_pane_queue queue queue-paused queue-cancel-all files-tabs password conflict rail)
	set(layout_pane_waiting queue-waiting installer-help nexhen-ask files-waiting)
	set(layout_pane_gone ftp-gone ftp-help)
	set(layout_pane_empty queue-empty)
	set(layout_pane_run "home,")
	set(layout_pane_scaled_run "home,size=1280x800,")
	foreach(layout_phase hud files done queue waiting gone empty)
		list(TRANSFORM layout_pane_${layout_phase} PREPEND "pane:")
		list(JOIN layout_pane_${layout_phase} "," layout_surfaces)
		foreach(layout_size ${layout_sizes})
			string(APPEND layout_pane_run "${layout_size},${layout_surfaces},")
		endforeach()
		string(APPEND layout_pane_scaled_run "${layout_surfaces},")
	endforeach()
	# Each after what it opens over; "+" after a name: the lists of its drop-downs too.
	set(layout_win_run "")
	set(layout_win
		card-ready card-unregistered card-standby card-direct card-offline card-off card-connecting card-waking
		card-locating card-spotlight card-armed notice-undo card-more card-more-other card-accounts
		tip-shared tip-card tip-service tip-page tip-page-last chip-menu chip-add
		add-console+ add-console-none add-console-found register+ register-details account-picker login-pin
		login-pin-wrong launch launch-connecting keys keys-editing tv-details tv-notice tv-send tv-code tv-confirm
		prepare prepare-choose prepare-lines update update-downloading update-error
		settings-consoles settings-edit+ settings-add settings-accounts settings-account-new settings-account-edit
		settings-phone settings-phone-on settings-phone-alone settings-play+ settings-look settings-colour settings-testing settings-stable
		log-empty log-console-empty log-console log-console-paused store-replace store-replace-package notice-left-behind notice-over-window
		session notice-session session-second session-lost session-again rest-mode rest-mode-ps5 settings-session
		over-games over-store over-saves over-trophies over-payloads
		session-connecting session-two session-two-stacked session-two-corner session-layout
		full-screen full-screen-queue notice-full-screen session-end queue-rail queue-clear)
	if(NOT TARGET orbislink_transfer)
		list(FILTER layout_win EXCLUDE REGEX "^tv-(notice|send|code|confirm)")
	endif()
	if(TARGET orbislink_nova)
		list(TRANSFORM layout_win REPLACE "^over-payloads$" "over-nova;over-payloads")
		list(TRANSFORM layout_win REPLACE "^prepare-lines$"
			"prepare-lines;prepare-allow;prepare-connect;prepare-kind;prepare-warn;prepare-who;prepare-working;prepare-failed;prepare-done")
	endif()
	list(TRANSFORM layout_win PREPEND "win:")
	list(TRANSFORM layout_win REPLACE "\\+$" ",combos")
	list(JOIN layout_win "," layout_win)
	foreach(layout_size "size=900x480" "size=1280x800")
		string(APPEND layout_win_run "${layout_size},home,${layout_win},")
	endforeach()
	# The folded sidebar with the looks one under the other.
	string(APPEND layout_win_run "size=1090x800,home,win:tip-page-last")
	# Before the consoles and this PC have anything, and after ("full").
	set(layout_bare_pages
		notice-locked library-home library-empty library-reading library-refused library-gone library-no-games
		library-place library-pick-none library-picked library-filter library-sort library-add
		details-package details-more details-ps5 details-payload run-payload console-folder places
		organise-reading organise organise-parts archive-password cheats-reading cheats-failed cheats-details converter
		converter-empty captures-offline captures-refused captures-details captures-empty
		payload-library-reading payload-library-failed payload-library-details decrypted-none
		trophies-offline trophies-none)
	set(layout_full_pages
		library-place library-pick-none library-picked library-filter library-sort library-add
		details-package details-more library-read details-whole details-consoles details-ps5 details-payload run-payload console-folder places
		organise-reading organise organise-parts archive-password installed details-installed installed-picked uninstall
		uninstall-update copy copy-many copy-full cheats cheats-patches cheats-reading cheats-none
		library-pkg remove-file remove-many converter-discs converter-picked game-many game game-settings
		game-discs game-settings-ps1 game-problem discs-dropped converter-failed store-offline store
		store-counted store-details store-checked store-row store-target store-replace store-update store-source
		store-stores store-catalog store-nothing store-local store-scan-silent queue-scan-silent
		queue-others queue-others-end queue-conversions queue-nexhen store-local-empty store-error store-error-details store-all-off payloads-offline payloads payloads-ps5
		payload-file payload-consoles payload-rename payload-delete payload-editor payload-order
		payload-add-step payload-pc payload-pc-file payload-firmware payload-autostart payload-consent saves-offline saves-reading saves
		saves-picked save-target save-source save-accounts save-platform save-sort save-pick save-details
		save-details-gone save-link save-send save-send-copies save-send-offline save-resign save-resigned saves-kept
		save-delete trophies-ps5 smp-not-ps5 smp-silent smp smp-move smp-move-confirm smp-uninstall
		smp-mount smp-moving smp-moved smp-elsewhere smp-upload smp-upload-picked smp-upload-problem
		smp-internal smp-settings settings-storage-reading settings-storage settings-storage-delete
		settings-storage-silent settings-storage-empty drop drop-silent drop-off captures captures-picked
		captures-delete capture capture-clip captures-ps5 payload-library payload-library-none
		payload-install decrypted decrypted-name decrypted-delete decrypted-resign decrypted-resigned
		decrypted-failed decrypted-prepare decrypted-preparing decrypted-prepared trophies trophies-users
		trophies-options trophies-game trophies-game-options trophy trophies-compare)
	list(TRANSFORM layout_bare_pages PREPEND "win:")
	list(TRANSFORM layout_full_pages PREPEND "win:")
	list(JOIN layout_bare_pages "," layout_bare_pages)
	list(JOIN layout_full_pages "," layout_full_pages)
	# At 1280 the details stand beside the lists, at 900 they are a dialog.
	set(layout_pages_run "size=900x480,home,${layout_bare_pages},size=1280x800,${layout_bare_pages},win:full")
	foreach(layout_size "size=900x480" "size=1280x800")
		string(APPEND layout_pages_run ",${layout_size},${layout_full_pages}")
	endforeach()
	set(layout_run "")
	set(layout_live_run "")
	foreach(layout_size ${layout_sizes})
		string(APPEND layout_run "${layout_size},${layout_pages},")
		string(APPEND layout_live_run "${layout_size},${layout_live_pages},")
	endforeach()
	# Where the sidebar's nine items fit, and the rule between them does not.
	string(APPEND layout_run "size=900x840,home")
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
				ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${error_home};XDG_CONFIG_HOME=${error_home}/config;https_proxy=http://127.0.0.1:9;no_proxy="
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
					ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${outbound_home};XDG_CONFIG_HOME=${outbound_home}/config"
					PASS_REGULAR_EXPRESSION "Layout: every page measured\nOutbound: none\n"
					TIMEOUT 300)
			endif()
		endif()
		if(theme IN_LIST layout_themes)
			add_test(NAME gui_layout_${layout_case}_${theme} COMMAND orbislink-gui --software
				--selftest-layout "${layout_run}")
			set_tests_properties(gui_layout_${layout_case}_${theme} PROPERTIES
				ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${layout_home};XDG_CONFIG_HOME=${layout_home}/config"
				PASS_REGULAR_EXPRESSION "Layout: every page measured\n"
				FAIL_REGULAR_EXPRESSION "${layout_fail}"
				TIMEOUT 900)
			set(first_home "${gui_home}-layout-first-${layout_case}-${theme}")
			file(WRITE "${first_home}/config/orbislink/settings.json" "{\"check_for_updates\": false, \"theme\": \"${theme}\", ${layout_language}${layout_looks}, ${layout_stores}, \"first_run_done\": true}\n")
			add_test(NAME gui_layout_first_${layout_case}_${theme} COMMAND orbislink-gui --software
				--selftest-layout "size=900x480,${layout_first_pages},size=1280x800,${layout_first_pages}")
			set_tests_properties(gui_layout_first_${layout_case}_${theme} PROPERTIES
				ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${first_home};XDG_CONFIG_HOME=${first_home}/config"
				PASS_REGULAR_EXPRESSION "Layout: every page measured\n"
				FAIL_REGULAR_EXPRESSION "${layout_fail}"
				TIMEOUT 300)
			if(ORBISLINK_LAYOUT_MATRIX STREQUAL "full")
				set(scaled_home "${gui_home}-layout-scaled-${layout_case}-${theme}")
				file(READ "${layout_home}/config/orbislink/settings.json" scaled_settings)
				file(WRITE "${scaled_home}/config/orbislink/settings.json" "${scaled_settings}")
				add_test(NAME gui_layout_scaled_${layout_case}_${theme} COMMAND orbislink-gui --software
					--selftest-layout "size=1280x800,${layout_pages}")
				set_tests_properties(gui_layout_scaled_${layout_case}_${theme} PROPERTIES
					ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5;HOME=${scaled_home};XDG_CONFIG_HOME=${scaled_home}/config"
					PASS_REGULAR_EXPRESSION "Layout: every page measured\n"
					FAIL_REGULAR_EXPRESSION "${layout_fail}"
					TIMEOUT 300)
			endif()
			if(Python3_Interpreter_FOUND)
				# Each run its own 127.100.<100 + block>.x, so they can run side by side.
				math(EXPR layout_block "${layout_block} + 1")
				set(live_home "${gui_home}-layout-live-${layout_case}-${theme}")
				file(WRITE "${live_home}/settings.template.json" "{\"check_for_updates\": false, \"theme\": \"${theme}\", ${layout_language}${layout_looks}, \"first_run_done\": true}\n")
				add_test(NAME gui_layout_live_${layout_case}_${theme} COMMAND ${Python3_EXECUTABLE}
					${CMAKE_CURRENT_SOURCE_DIR}/with-mock-consoles.py "${live_home}/settings.template.json" ${layout_block}
					-- $<TARGET_FILE:orbislink-gui> --software --selftest-layout "${layout_live_run}")
				set_tests_properties(gui_layout_live_${layout_case}_${theme} PROPERTIES
					ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${live_home};XDG_CONFIG_HOME=${live_home}/config"
					PASS_REGULAR_EXPRESSION "Layout: every page measured\n"
					FAIL_REGULAR_EXPRESSION "${layout_fail}"
					TIMEOUT 1200)
				foreach(pane_case ${layout_kinds})
					if(pane_case STREQUAL "pane_scaled" AND NOT ORBISLINK_LAYOUT_MATRIX STREQUAL "full")
						continue()
					endif()
					math(EXPR layout_block "${layout_block} + 1")
					set(pane_home "${gui_home}-layout-${pane_case}-${layout_case}-${theme}")
					file(WRITE "${pane_home}/settings.template.json" "{\"check_for_updates\": false, \"theme\": \"${theme}\", ${layout_language}${layout_looks}, \"first_run_done\": true, \"ftp_advanced_mode\": true, \"background_animation\": \"off\"}\n")
					set(pane_mocks --pane)
					set(pane_timeout 600)
					if(pane_case STREQUAL "pages")
						set(pane_mocks --pages)
						set(pane_timeout 1200)
					endif()
					set(pane_scale "")
					if(pane_case STREQUAL "pane_scaled")
						set(pane_scale "QT_SCALE_FACTOR=1.5;")
					endif()
					add_test(NAME gui_layout_${pane_case}_${layout_case}_${theme} COMMAND ${Python3_EXECUTABLE}
						${CMAKE_CURRENT_SOURCE_DIR}/with-mock-consoles.py ${pane_mocks} "${pane_home}/settings.template.json" ${layout_block}
						-- $<TARGET_FILE:orbislink-gui> --software --demo-stream --selftest-layout "${layout_${pane_case}_run}")
					set_tests_properties(gui_layout_${pane_case}_${layout_case}_${theme} PROPERTIES
						ENVIRONMENT "QT_QPA_PLATFORM=offscreen;${pane_scale}HOME=${pane_home};XDG_CONFIG_HOME=${pane_home}/config"
						PASS_REGULAR_EXPRESSION "Layout: every page measured\n"
						FAIL_REGULAR_EXPRESSION "${layout_fail}"
						TIMEOUT ${pane_timeout})
				endforeach()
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
	# Started in this theme, all of them switched live under each Motion
	# setting, with Settings, a dialog and a menu opened in each.
	set(cycle_home "${gui_home}-themes-${theme}")
	file(WRITE "${cycle_home}/config/orbislink/settings.json" "{\"check_for_updates\": false, \"theme\": \"${theme}\", ${layout_console}}\n")
	add_test(NAME gui_theme_cycle_${theme} COMMAND orbislink-gui --software --selftest-themes)
	set_tests_properties(gui_theme_cycle_${theme} PROPERTIES
		ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${cycle_home};XDG_CONFIG_HOME=${cycle_home}/config"
		PASS_REGULAR_EXPRESSION "Themes: 24 switched, the Orbit scene still under Motion Off in 2\n"
		FAIL_REGULAR_EXPRESSION "missing|not taken|drew|no Orbit|${qml_warnings}"
		TIMEOUT 180)
	endforeach()
	# Forgetting a console from its card: the trash arms, the armed button
	# hides the card and keeps the console until the notice goes, Undo
	# brings it back (ConsoleCard.qml, StreamArea.qml). First a click on the
	# other card puts it in use.
	# The settings are written afresh before each run, since the run forgets one.
	set(forget_home "${gui_home}-forget")
	file(MAKE_DIRECTORY "${forget_home}/config/orbislink")
	string(REPLACE "\"type\": \"ps5\"}]" "\"type\": \"ps5\"}, {\"name\": \"Example PS4\", \"address\": \"192.0.2.25\", \"type\": \"ps4\"}]"
		forget_consoles "${layout_console}")
	file(WRITE "${forget_home}-settings.json" "{\"check_for_updates\": false, ${forget_consoles}}\n")
	add_test(NAME gui_forget_console_seed COMMAND ${CMAKE_COMMAND} -E copy
		"${forget_home}-settings.json" "${forget_home}/config/orbislink/settings.json")
	set_tests_properties(gui_forget_console_seed PROPERTIES FIXTURES_SETUP gui_forget_console)
	add_test(NAME gui_forget_console COMMAND orbislink-gui --software --selftest-forget)
	set_tests_properties(gui_forget_console PROPERTIES
		FIXTURES_REQUIRED gui_forget_console
		ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${forget_home};XDG_CONFIG_HOME=${forget_home}/config"
		PASS_REGULAR_EXPRESSION "Use once: in use\n.*Use twice: in use\n.*Chosen in the library: t.elf at 1 of 2, then t.elf at 2 of 3\nIts places told again: t.elf at 2 of 3\nRead again without it: t.elf, waiting, then a.elf at 0 of 3, the one chosen now\nRead again in a search: m.elf, waiting. other words: m.elf, to use\n.*Back to the places: on the one left\n.*Another console, and the choice is kept on this PC, kept on a place, left in a search\n.*Forget: armed yes\n.*Forget: card hidden, 3 saved\n.*Forget after Undo: card shown, 3 saved\n.*Undo over a window: card shown, 3 saved, the window open\n.*Forget, and choose it: in use, 3 saved\n.*Forget, and choose it under a notice: 3 saved, Example error\n.*Forget, and another takes its address: [^\n]*Newcomer\n.*Settings, and another console chosen: as it was\n.*Delete asked of another console: Delete — Another console is in use by now, or its address changed: nothing was deleted.\n.*Forget, and open Settings: 2 saved\n.*Forget, and add it again: 2 saved, then 3\n.*Another notice: the action \"\"\n.*Forget under a window: 3 saved, 3 under a menu, 3 under a row.s, 2 once it closed\n.*Forget: the card had the keys, the window has them\nForget after the notice: 1 saved\n.*Forget with a file on its way: in use, 2 saved, Example error, then Example PS4 stays in the list. [^\n]+ And removed in Settings: Consoles — Example PS4 stays in the list. [^\n]+\n.*And with another in use: Example PS4 stays in the list. It has jobs in the queue: finish or remove them first.\n.*Forget two in a row: Example PS4 stays in the list. [^\n]+ Second was forgotten.\n"
		TIMEOUT 240)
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
# Many small files, one after the other: 83 s there on a good day.
set_tests_properties(test_save_vault PROPERTIES TIMEOUT 300)
# It listens on 9090, which test_prepare_host may ask.
set_tests_properties(test_console_said PROPERTIES RESOURCE_LOCK nova_port)
# Each payload's recorded interface (anonymized).
target_compile_definitions(test_title_groups PRIVATE GROUP_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
target_compile_definitions(test_payload PRIVATE NAME_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
foreach(test_name test_install_rules test_activity)
	target_compile_definitions(${test_name} PRIVATE RULES_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
endforeach()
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
	# runs it in CI): clean ones pass; a fault, or a capture without its
	# report, fails.
	foreach(reports_case clean faulty missing)
		add_test(NAME design_layout_reports_${reports_case} COMMAND ${Python3_EXECUTABLE}
			${CMAKE_SOURCE_DIR}/scripts/check-layout-reports.py
			${CMAKE_CURRENT_SOURCE_DIR}/fixtures/layout-reports/${reports_case} --size 900x480)
	endforeach()
	# A pass regex makes ctest ignore the exit code: the counts say it.
	set_tests_properties(design_layout_reports_clean PROPERTIES PASS_REGULAR_EXPRESSION "Layout reports: 1 read, clean\n")
	set_tests_properties(design_layout_reports_faulty PROPERTIES
		PASS_REGULAR_EXPRESSION "shot 03-files 900x480: clip: [^\n]*\nLayout reports: 2 read, 1 fault\\(s\\)\n")
	set_tests_properties(design_layout_reports_missing PROPERTIES
		PASS_REGULAR_EXPRESSION "shot 02-drop 900x480: no layout report\nLayout reports: 1 read, 1 fault\\(s\\)\n")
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
	# An install on a PS5 whose nexHEN is off: asked about, sent once, and the install goes on.
	if(NOT ORBISLINK_WITH_PAYLOAD_FETCH)
		set(nexhen_without_authors --without-authors)
	endif()
	add_test(NAME integration_nexhen
		COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_nexhen.py
			--gui $<TARGET_FILE:orbislink-gui>
			--mock ${CMAKE_SOURCE_DIR}/tools/mock-console/mock_console.py ${nexhen_without_authors})
	set_tests_properties(integration_nexhen PROPERTIES TIMEOUT 900 RESOURCE_LOCK mock_consoles)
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
	add_test(NAME integration_library
		COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_library.py
			--gui $<TARGET_FILE:orbislink-gui>
			--mock ${CMAKE_SOURCE_DIR}/tools/mock-console/mock_console.py)
	set_tests_properties(integration_library PROPERTIES TIMEOUT 300 RESOURCE_LOCK mock_consoles)
	add_test(NAME integration_library_games
		COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_library_games.py
			--gui $<TARGET_FILE:orbislink-gui>
			--mock ${CMAKE_SOURCE_DIR}/tools/mock-console/mock_console.py)
	set_tests_properties(integration_library_games PROPERTIES TIMEOUT 300 RESOURCE_LOCK mock_consoles)
	# Two computers on one console.
	add_test(NAME integration_two_apps
		COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/integration/run_two_apps.py
			--gui $<TARGET_FILE:orbislink-gui>
			--mock ${CMAKE_SOURCE_DIR}/tools/mock-console/mock_console.py)
	set_tests_properties(integration_two_apps PROPERTIES TIMEOUT 400 RESOURCE_LOCK mock_consoles)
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
