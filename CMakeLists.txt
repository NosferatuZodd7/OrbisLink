# SPDX-License-Identifier: AGPL-3.0-or-later
cmake_minimum_required(VERSION 3.16)
project(OrbisLink VERSION 1.4.5 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(ORBISLINK_VERSION_NAME "${PROJECT_VERSION}" CACHE STRING
	"Version shown by the application and written to the log")

# Where the application fetches updates from, as "owner/name".
#
# It is empty on purpose. CI passes -DORBISLINK_REPOSITORY with the
# repository the build is running in, so whoever forks this project
# automatically points at their own copy, without editing a line — and
# no name is written in the code.
#
# Without this set, the update check says it is not configured, instead
# of hitting a repository that is not its own.
set(ORBISLINK_REPOSITORY "" CACHE STRING
	"GitHub repository \"owner/name\" the updates come from")

option(ORBISLINK_BUILD_TESTS "Build the core tests" ON)
option(ORBISLINK_BUILD_GUI "Build the graphical interface (needs Qt 6)" ON)
option(ORBISLINK_BUILD_CLI "Build the command-line tool" ON)
option(ORBISLINK_WARNINGS_AS_ERRORS "Treat warnings as errors" OFF)
option(ORBISLINK_ENABLE_STREAM "Build Remote Play (needs the chiaki-ng submodule)" ON)
# Pairing with and logging in to a console's NOVA Bridge, through NOVA-SDK,
# and Connect NOVA. Off by default and in the stable releases; the testing
# builds (release.yml, beta) turn it on, marked experimental, with NOVA-SDK
# fetched at NOVA_SDK_COMMIT. Without it the app only detects a Bridge
# (providers/nova_probe), it does not talk to one.
option(ORBISLINK_WITH_NOVA "Pair with a NOVA Bridge (needs NOVA-SDK)" OFF)
# "Send the registration to a TV" (orbislink-transfer/1) in the app. Off by
# default and in the stable releases until it has been tried with a real
# OrbisLinkTV: the registration it hands over opens console sessions. The
# testing builds (release.yml, beta) turn it on, marked experimental. The
# library and its tests are built either way.
option(ORBISLINK_WITH_TRANSFER "Offer sending a Remote Play registration to OrbisLinkTV" OFF)
# The console's environment in "Health and safety": etaHEN's and
# ShadowMountPlus's settings read like nexHEN's, ShadowMountPlus's API asked
# for its version, and the firmware advice from compat/. Read only. Off by
# default and in the stable releases until it has been tried on real
# consoles; the testing builds (release.yml, beta) turn it on.
option(ORBISLINK_WITH_CONSOLE_ENV "Show the console's environment (activator settings, ShadowMountPlus, firmware advice)" OFF)
# ShadowMountPlus's own page: its games (mount, move, uninstall where its API
# allows them), uploads to the drives it offers and its settings, read only.
# Experimental: off by default and in the stable releases until it has been
# tried on a real PS5; the testing builds (release.yml, beta) turn it on,
# marked experimental.
option(ORBISLINK_WITH_SHADOWMOUNT "Offer ShadowMountPlus's page (games, moves, uploads)" OFF)
# Titan Core, the kstuffs, etaHEN and nexHEN in the payload library: downloaded when used,
# only from their authors' own GitHub releases, checked by SHA-256, after the
# user agrees to each. Off by default and in the stable releases; the testing
# builds (release.yml, beta) turn it on. The community list never offers them,
# whatever this says.
option(ORBISLINK_WITH_PAYLOAD_FETCH "Offer Titan Core, the kstuffs, etaHEN and nexHEN from their authors' releases" OFF)

# The five options above are for testing builds only: a stable release with
# any of them on is refused here, whatever the workflow or a script asks for.
# A release is named by its tag, as release.yml and scripts/build-*.sh pass
# it: "vX.Y.Z-dev.N" is a testing build, any other "v…" a stable one.
# A name with no "v" (the default, CI's "0.0.0-ci-<commit>") is a local
# build, never a release: it may turn them on.
foreach(testing_option NOVA TRANSFER CONSOLE_ENV SHADOWMOUNT PAYLOAD_FETCH)
	if(ORBISLINK_WITH_${testing_option} AND ORBISLINK_VERSION_NAME MATCHES "^[vV]"
			AND NOT ORBISLINK_VERSION_NAME MATCHES "^v[0-9]+\\.[0-9]+\\.[0-9]+-dev\\.[0-9]+$")
		message(FATAL_ERROR "ORBISLINK_WITH_${testing_option} is only for testing builds (vX.Y.Z-dev.N): "
			"${ORBISLINK_VERSION_NAME} is a stable release.")
	endif()
endforeach()
set(NOVA_SDK_DIR "" CACHE PATH "A NOVA-SDK checkout; empty: fetched at NOVA_SDK_COMMIT")
# The NOVA-SDK commit this tree is tested with (a full SHA, never a branch);
# NOVA-HEN pins the same one, since a Bridge and a client on different SDKs may
# not accept each other's message signatures. Keep NOVA_SDK_REF in
# .github/workflows/ci.yml equal. Not a cache entry: a bump here moves every build.
set(NOVA_SDK_COMMIT "688a9f8b41f35ee479796a2232a152dbd0351ef1")

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
find_package(CURL REQUIRED)
find_package(Threads REQUIRED)

if(WIN32)
	# The resources (.rc) put the application icon inside the executable.
	enable_language(RC)
	# NOMINMAX is required: <windows.h> defines min/max macros that break
	# std::min/std::max. WIN32_LEAN_AND_MEAN trims unneeded headers and
	# _WIN32_WINNT sets the minimum at Windows 7 (GetAdaptersAddresses and co.).
	add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0601 WINVER=0x0601)
endif()

if(MSVC)
	# Without /utf-8 MSVC reads non-ASCII literals in the system codepage and
	# the messages come out garbled (and the tests fail comparing strings).
	add_compile_options(/utf-8)
	add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
endif()

# Remote Play lives in a separate library: the core, the CLI and the tests
# still build without chiaki and without FFmpeg.
if(ORBISLINK_ENABLE_STREAM)
	include(ChiakiLib)
endif()

add_library(orbislink_core STATIC
	src/orbislink/captures/console_captures.cpp
	src/orbislink/cheats/cheats.cpp
	src/orbislink/common/disk.cpp
	src/orbislink/common/installation.cpp
	src/orbislink/common/json.cpp
	src/orbislink/common/log.cpp
	src/orbislink/common/pcm_convert.cpp
	src/orbislink/common/qr_code.cpp
	src/orbislink/common/util.cpp
	src/orbislink/console/activator_safety.cpp
	src/orbislink/console/compat_table.cpp
	src/orbislink/console/console_manager.cpp
	src/orbislink/console/prepare_lines.cpp
	src/orbislink/ftp/ftp_client.cpp
	src/orbislink/ftp/ftp_stream.cpp
	src/orbislink/ftp/at_once.cpp
	src/orbislink/ftp/remote_move.cpp
	src/orbislink/http/local_http_server.cpp
	src/orbislink/http/web_remote_server.cpp
	src/orbislink/installer/error_codes.cpp
	src/orbislink/library/archive_set.cpp
	src/orbislink/library/console_leftovers.cpp
	src/orbislink/library/console_library.cpp
	src/orbislink/library/folder_package.cpp
	src/orbislink/ascii/ascii_scene.cpp
	src/orbislink/ascii/bloom.cpp
	src/orbislink/ascii/bonfire.cpp
	src/orbislink/library/activity.cpp
	src/orbislink/library/activity_keeper.cpp
	src/orbislink/library/game_parts.cpp
	src/orbislink/library/install_rules.cpp
	src/orbislink/library/installed_titles.cpp
	src/orbislink/library/phone_library.cpp
	src/orbislink/library/pkg_organizer.cpp
	src/orbislink/library/shared_folders.cpp
	src/orbislink/library/shelf.cpp
	src/orbislink/library/title_groups.cpp
	src/orbislink/net/curl_global.cpp
	src/orbislink/net/send_budget.cpp
	src/orbislink/net/http_client.cpp
	src/orbislink/net/klog_client.cpp
	src/orbislink/net/console_locator.cpp
	src/orbislink/net/lan_scan.cpp
	src/orbislink/net/link_rate.cpp
	src/orbislink/net/net_utils.cpp
	src/orbislink/net/who_answers.cpp
	src/orbislink/net/payload_sender.cpp
	src/orbislink/nova/nova_credentials.cpp
	src/orbislink/payloads/payload_catalog.cpp
	src/orbislink/payloads/payload_firmware.cpp
	src/orbislink/payloads/payload_layout.cpp
	src/orbislink/net/socket_compat.cpp
	src/orbislink/pkg/pkg_inspector.cpp
	src/orbislink/pkg/pkg_parts.cpp
	src/orbislink/pkg/ps5_converter.cpp
	src/orbislink/pkg/sfo_parser.cpp
	src/orbislink/providers/console_provider.cpp
	src/orbislink/providers/console_said.cpp
	src/orbislink/providers/etahen_provider.cpp
	src/orbislink/providers/generic_provider.cpp
	src/orbislink/providers/goldhen_rpi_provider.cpp
	src/orbislink/providers/nexhen_provider.cpp
	src/orbislink/providers/nova_probe.cpp
	src/orbislink/providers/nova_provider.cpp
	src/orbislink/providers/prospero_provider.cpp
	src/orbislink/providers/provider_router.cpp
	src/orbislink/queue/install_queue.cpp
	src/orbislink/queue/queue_activity.cpp
	src/orbislink/queue/saved_queues.cpp
	src/orbislink/saves/garlic_helper.cpp
	src/orbislink/saves/save_decrypted.cpp
	src/orbislink/saves/save_platform.cpp
	src/orbislink/saves/save_sealed_key.cpp
	src/orbislink/saves/save_sfo_params.cpp
	src/orbislink/saves/save_vault.cpp
	src/orbislink/saves/stored_zip.cpp
	src/orbislink/settings/settings_store.cpp
	src/orbislink/shadowmount/smp_api.cpp
	src/orbislink/shadowmount/smp_client.cpp
	src/orbislink/update/sha256.cpp
	src/orbislink/update/update_checker.cpp
	src/orbislink/update/version.cpp
)

if(ORBISLINK_ENABLE_STREAM)
	add_library(orbislink_stream STATIC
		src/orbislink/stream/chiaki_log_bridge.cpp
		src/orbislink/stream/credentials.cpp
		src/orbislink/stream/account_id.cpp
		src/orbislink/stream/discovery.cpp
		src/orbislink/stream/dualsense.cpp
		src/orbislink/stream/registration.cpp
		src/orbislink/stream/session.cpp
		src/orbislink/stream/stream_trace.cpp
		src/orbislink/stream/stream_types.cpp
	)
	target_include_directories(orbislink_stream PUBLIC src)
	target_link_libraries(orbislink_stream PUBLIC orbislink_core chiaki-lib)
	target_compile_definitions(orbislink_stream PUBLIC ORBISLINK_HAS_STREAM=1)

	# Recording the Remote Play picture: the stream as it arrives, remuxed
	# into Matroska with libavformat (found with chiaki's FFmpeg, ChiakiLib.cmake).
	add_library(orbislink_capture STATIC
		src/orbislink/capture/annexb.cpp
		src/orbislink/capture/stream_recorder.cpp
	)
	target_include_directories(orbislink_capture PUBLIC src)
	target_link_libraries(orbislink_capture PUBLIC orbislink_core FFMPEG::avformat FFMPEG::avcodec FFMPEG::avutil)
endif()

if(ORBISLINK_WITH_NOVA)
	# Only the client library (and the mock Bridge for the tests); NOVA-SDK's
	# own tests, examples, C API and install rules stay out of this build.
	set(NOVA_BUILD_CLIENT ON)
	set(NOVA_BUILD_C_API OFF)
	set(NOVA_BUILD_MOCK_BRIDGE ${ORBISLINK_BUILD_TESTS})
	set(NOVA_BUILD_TESTS OFF)
	set(NOVA_BUILD_EXAMPLES OFF)
	set(NOVA_INSTALL OFF)
	if(NOVA_SDK_DIR)
		add_subdirectory(${NOVA_SDK_DIR} ${CMAKE_BINARY_DIR}/nova-sdk EXCLUDE_FROM_ALL)
		set(ORBISLINK_NOVA_SDK_SOURCE ${NOVA_SDK_DIR})
		execute_process(COMMAND git -C "${NOVA_SDK_DIR}" describe --always --dirty --abbrev=40 --exclude=*
			OUTPUT_VARIABLE nova_sdk_head OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
		if(nova_sdk_head AND NOT nova_sdk_head STREQUAL NOVA_SDK_COMMIT)
			message(WARNING "NOVA-SDK checkout is at ${nova_sdk_head}; OrbisLink is tested with ${NOVA_SDK_COMMIT}")
		endif()
	else()
		include(FetchContent)
		FetchContent_Declare(nova_sdk
			GIT_REPOSITORY https://github.com/NosferatuZodd7/NOVA-SDK.git
			GIT_TAG ${NOVA_SDK_COMMIT})
		FetchContent_GetProperties(nova_sdk)
		if(NOT nova_sdk_POPULATED)
			FetchContent_Populate(nova_sdk)
			add_subdirectory(${nova_sdk_SOURCE_DIR} ${nova_sdk_BINARY_DIR} EXCLUDE_FROM_ALL)
		endif()
		set(ORBISLINK_NOVA_SDK_SOURCE ${nova_sdk_SOURCE_DIR})
	endif()
	add_library(orbislink_nova STATIC src/orbislink/nova/nova_installer.cpp src/orbislink/nova/nova_link.cpp
		src/orbislink/nova/nova_panel.cpp src/orbislink/nova/nova_release.cpp src/orbislink/nova/nova_setup.cpp)
	target_include_directories(orbislink_nova PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
	target_link_libraries(orbislink_nova PUBLIC orbislink_core PRIVATE nova::client)
	target_compile_definitions(orbislink_nova PUBLIC ORBISLINK_HAS_NOVA=1)
	if(MSVC)
		target_compile_options(orbislink_nova PRIVATE /W4)
	else()
		target_compile_options(orbislink_nova PRIVATE -Wall -Wextra)
		if(ORBISLINK_WARNINGS_AS_ERRORS)
			target_compile_options(orbislink_nova PRIVATE -Werror)
		endif()
	endif()
	message(STATUS "OrbisLink: NOVA Bridge pairing enabled (NOVA-SDK from ${ORBISLINK_NOVA_SDK_SOURCE})")
endif()

# PS1/PS2 discs into PS4 packages: the fake PKG builder (ported from
# LibOrbisPkg, LGPL-3.0) needs OpenSSL, which Remote Play already brings.
find_package(OpenSSL QUIET)
if(OpenSSL_FOUND)
	add_library(orbislink_fpkg STATIC
		src/orbislink/fpkg/classic_converter.cpp
		src/orbislink/fpkg/classic_settings.cpp
		src/orbislink/fpkg/classics_assets.cpp
		src/orbislink/fpkg/cue_sheet.cpp
		src/orbislink/fpkg/disc_scanner.cpp
		src/orbislink/fpkg/fpkg_crypto.cpp
		src/orbislink/fpkg/fpkg_keys.cpp
		src/orbislink/fpkg/game_patch.cpp
		src/orbislink/fpkg/libcrypt.cpp
		src/orbislink/fpkg/param_sfo.cpp
		src/orbislink/fpkg/pfs_builder.cpp
		src/orbislink/fpkg/pkg_builder.cpp
		src/orbislink/fpkg/targz.cpp
	)
	target_include_directories(orbislink_fpkg PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
	target_link_libraries(orbislink_fpkg PUBLIC OpenSSL::Crypto Threads::Threads)
	target_compile_definitions(orbislink_fpkg PUBLIC ORBISLINK_HAS_FPKG=1)
	if(MSVC)
		target_compile_options(orbislink_fpkg PRIVATE /W4)
	else()
		target_compile_options(orbislink_fpkg PRIVATE -Wall -Wextra)
		if(ORBISLINK_WARNINGS_AS_ERRORS)
			target_compile_options(orbislink_fpkg PRIVATE -Werror)
		endif()
	endif()
	add_executable(orbislink-fpkg tools/fpkg/main.cpp)
	target_link_libraries(orbislink-fpkg PRIVATE orbislink_fpkg)
endif()

# The PS5 homebrew store: the signed catalog of homebrew.page (Ed25519,
# through OpenSSL) and its ZIP apps (the inflater of the fpkg library).
if(TARGET orbislink_fpkg)
	add_library(orbislink_store STATIC
		src/orbislink/store/store_catalog.cpp
		src/orbislink/store/hb_store.cpp
		src/orbislink/store/shadowmount_log.cpp
		src/orbislink/store/store_installer.cpp
		src/orbislink/store/zip_reader.cpp
	)
	target_include_directories(orbislink_store PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
	target_link_libraries(orbislink_store PUBLIC orbislink_core orbislink_fpkg OpenSSL::Crypto)
	target_compile_definitions(orbislink_store PUBLIC ORBISLINK_HAS_STORE=1)
	if(MSVC)
		target_compile_options(orbislink_store PRIVATE /W4)
	else()
		target_compile_options(orbislink_store PRIVATE -Wall -Wextra)
		if(ORBISLINK_WARNINGS_AS_ERRORS)
			target_compile_options(orbislink_store PRIVATE -Werror)
		endif()
	endif()
endif()

# orbislink-transfer/1, the sender: hands a Remote Play registration to
# OrbisLinkTV over the LAN (P-256, HKDF and AES-GCM through OpenSSL).
if(OpenSSL_FOUND)
	add_library(orbislink_transfer STATIC
		src/orbislink/transfer/strict_json.cpp
		src/orbislink/transfer/transfer_names.cpp
		src/orbislink/transfer/transfer_crypto.cpp
		src/orbislink/transfer/transfer_protocol.cpp
		src/orbislink/transfer/transfer_payload.cpp
		src/orbislink/transfer/transfer_client.cpp
	)
	target_include_directories(orbislink_transfer PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
	target_link_libraries(orbislink_transfer PUBLIC orbislink_core OpenSSL::Crypto Threads::Threads)
	target_compile_definitions(orbislink_transfer PUBLIC ORBISLINK_HAS_TRANSFER=1)
	if(MSVC)
		target_compile_options(orbislink_transfer PRIVATE /W4)
	else()
		target_compile_options(orbislink_transfer PRIVATE -Wall -Wextra)
		if(ORBISLINK_WARNINGS_AS_ERRORS)
			target_compile_options(orbislink_transfer PRIVATE -Werror)
		endif()
	endif()
endif()

target_compile_definitions(orbislink_core PUBLIC
	ORBISLINK_REPOSITORY_STRING="${ORBISLINK_REPOSITORY}")
if(ORBISLINK_WITH_PAYLOAD_FETCH)
	# PUBLIC: the core, the window and the tests see one value.
	target_compile_definitions(orbislink_core PUBLIC ORBISLINK_HAS_PAYLOAD_FETCH=1)
endif()
target_include_directories(orbislink_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(orbislink_core PUBLIC CURL::libcurl Threads::Threads)

if(WIN32)
	target_link_libraries(orbislink_core PUBLIC ws2_32 iphlpapi)
endif()

if(MSVC)
	target_compile_options(orbislink_core PRIVATE /W4)
	if(ORBISLINK_WARNINGS_AS_ERRORS)
		target_compile_options(orbislink_core PRIVATE /WX)
	endif()
else()
	target_compile_options(orbislink_core PRIVATE -Wall -Wextra)
	if(ORBISLINK_WARNINGS_AS_ERRORS)
		target_compile_options(orbislink_core PRIVATE -Werror)
	endif()
endif()

if(ORBISLINK_BUILD_CLI)
	add_executable(orbislink-cli tools/cli/main.cpp
		$<$<BOOL:${WIN32}>:${CMAKE_CURRENT_SOURCE_DIR}/src/icons/orbislink.rc>)
	target_link_libraries(orbislink-cli PRIVATE orbislink_core)
	if(TARGET orbislink_nova)
		target_link_libraries(orbislink-cli PRIVATE orbislink_nova)
	endif()
	if(WIN32 AND CMAKE_VERSION VERSION_GREATER_EQUAL 3.21)
		add_custom_command(TARGET orbislink-cli POST_BUILD
			COMMAND ${CMAKE_COMMAND} -E
				$<IF:$<BOOL:$<TARGET_RUNTIME_DLLS:orbislink-cli>>,copy_if_different,true>
				$<TARGET_RUNTIME_DLLS:orbislink-cli> "$<TARGET_FILE_DIR:orbislink-cli>"
			COMMAND_EXPAND_LISTS
			VERBATIM)
	endif()
endif()

if(ORBISLINK_BUILD_GUI)
	# Sql (its SQLite driver) edits a copy of the PS4's list of saves when a
	# save it lost is put back.
	# Network: a second window asks the first one to come to the front.
	set(ORBISLINK_QT_COMPONENTS Core Gui Network Qml Quick QuickControls2 Sql)
	if(ORBISLINK_ENABLE_STREAM)
		# The Remote Play video goes through QML's VideoOutput: Qt converts
		# the YUV on the GPU, instead of us doing it on the CPU.
		# Only the Multimedia module is needed to build; VideoOutput comes from
		# the plugin at runtime (qml6-module-qtmultimedia on Debian/
		# Ubuntu, handled by windeployqt on Windows).
		list(APPEND ORBISLINK_QT_COMPONENTS Multimedia)
	endif()
	find_package(Qt6 6.2 COMPONENTS ${ORBISLINK_QT_COMPONENTS} QUIET)
	if(Qt6_FOUND)
		set(CMAKE_AUTOMOC ON)
		set(CMAKE_AUTORCC ON)
		qt_add_executable(orbislink-gui
			src/orbislink/qt/main.cpp
			src/orbislink/qt/app_controller.cpp
			src/orbislink/qt/backdrop.cpp
			src/orbislink/qt/captures_controller.cpp
			src/orbislink/qt/leftovers_controller.cpp
			src/orbislink/qt/klog_controller.cpp
			src/orbislink/qt/trophies_controller.cpp
			src/orbislink/qt/cheats_controller.cpp
			src/orbislink/qt/cover_provider.cpp
			src/orbislink/qt/archive_tool.cpp
			src/orbislink/qt/converter_tool.cpp
			src/orbislink/qt/games_controller.cpp
			src/orbislink/qt/saves_controller.cpp
			src/orbislink/qt/payload_picture.cpp
			src/orbislink/qt/payloads_controller.cpp
			src/orbislink/qt/shadowmount_control.cpp
			src/orbislink/qt/library_controller.cpp
			src/orbislink/qt/shelf_controller.cpp
			src/orbislink/qt/save_database.cpp
			src/orbislink/qt/queue_model.cpp
			src/orbislink/qt/ftp_model.cpp
			src/orbislink/qt/startup.cpp
			src/orbislink/qt/dragselftest.cpp
			src/orbislink/qt/sibling_tip_selftest.cpp
			src/orbislink/qt/forget_selftest.cpp
			src/orbislink/qt/confirm_selftest.cpp
			src/orbislink/qt/design_selftest.cpp
			src/orbislink/qt/layout_report.cpp
			src/orbislink/qt/ascii_item.cpp
			src/orbislink/qt/consoles_selftest.cpp
			src/orbislink/qt/one_window.cpp
			src/orbislink/qt/diagnostics.cpp
			src/orbislink/qt/notifier.cpp
			src/orbislink/qt/stay_awake.cpp
			src/orbislink/qt/window_chrome.cpp
			src/orbislink/qt/web_remote_controller.cpp
			src/orbislink/qt/nova_controller.cpp
			src/orbislink/qt/nova_console_controller.cpp
			src/orbislink/qt/prepare_controller.cpp
			src/orbislink/qt/prepare_host.cpp
			$<$<BOOL:${ORBISLINK_ENABLE_STREAM}>:${CMAKE_CURRENT_SOURCE_DIR}/src/orbislink/qt/audio_output.cpp>
			$<$<BOOL:${ORBISLINK_ENABLE_STREAM}>:${CMAKE_CURRENT_SOURCE_DIR}/src/orbislink/qt/audio_input.cpp>
			$<$<BOOL:${ORBISLINK_ENABLE_STREAM}>:${CMAKE_CURRENT_SOURCE_DIR}/src/orbislink/qt/gamepad.cpp>
			$<$<BOOL:${ORBISLINK_ENABLE_STREAM}>:${CMAKE_CURRENT_SOURCE_DIR}/src/orbislink/qt/input_map.cpp>
			$<$<BOOL:${ORBISLINK_ENABLE_STREAM}>:${CMAKE_CURRENT_SOURCE_DIR}/src/orbislink/qt/stream_controller.cpp>
			$<$<BOOL:${ORBISLINK_ENABLE_STREAM}>:${CMAKE_CURRENT_SOURCE_DIR}/src/orbislink/qt/video_bridge.cpp>
			$<$<BOOL:${ORBISLINK_ENABLE_STREAM}>:${CMAKE_CURRENT_SOURCE_DIR}/src/orbislink/qt/frame_image.cpp>
			$<$<BOOL:${ORBISLINK_ENABLE_STREAM}>:${CMAKE_CURRENT_SOURCE_DIR}/src/orbislink/qt/stream_capture.cpp>
			qml/orbislink/orbislink.qrc
			src/orbislink/http/web/web.qrc
			src/icons/icons.qrc
			third-party/figtree/fonts.qrc
			third-party/jetbrains-mono/fonts.qrc
			third-party/theme-fonts/fonts.qrc
			translations/translations.qrc
			$<$<BOOL:${WIN32}>:${CMAKE_CURRENT_SOURCE_DIR}/src/icons/orbislink.rc>
		)
		target_compile_definitions(orbislink-gui PRIVATE
			ORBISLINK_VERSION_STRING="${ORBISLINK_VERSION_NAME}")
		target_link_libraries(orbislink-gui PRIVATE
			orbislink_core Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Sql)
		if(TARGET orbislink_fpkg)
			target_link_libraries(orbislink-gui PRIVATE orbislink_fpkg)
		endif()
		if(TARGET orbislink_nova)
			target_link_libraries(orbislink-gui PRIVATE orbislink_nova)
		endif()
		# The desktop's notifications on Linux and the like (org.freedesktop.Notifications), and its sleep held back.
		# Optional: without Qt D-Bus the window flashes instead, and the PC sleeps when it is set to.
		if(UNIX AND NOT APPLE)
			find_package(Qt6 COMPONENTS DBus QUIET)
			if(TARGET Qt6::DBus)
				target_link_libraries(orbislink-gui PRIVATE Qt6::DBus)
				target_compile_definitions(orbislink-gui PRIVATE ORBISLINK_HAS_DBUS=1)
			endif()
		endif()
		if(TARGET orbislink_transfer AND ORBISLINK_WITH_TRANSFER)
			target_sources(orbislink-gui PRIVATE src/orbislink/qt/transfer_controller.cpp)
			target_link_libraries(orbislink-gui PRIVATE orbislink_transfer)
		endif()
		if(ORBISLINK_WITH_CONSOLE_ENV)
			target_sources(orbislink-gui PRIVATE compat/compat.qrc)
			target_compile_definitions(orbislink-gui PRIVATE ORBISLINK_HAS_CONSOLE_ENV=1)
		endif()
		if(ORBISLINK_WITH_SHADOWMOUNT)
			target_sources(orbislink-gui PRIVATE src/orbislink/qt/shadowmount_controller.cpp
				src/orbislink/qt/shadowmount_selftest.cpp)
			# The self-test's made-up console is the tests' own HTTP server.
			set_source_files_properties(src/orbislink/qt/shadowmount_selftest.cpp PROPERTIES
				INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/tests")
			target_compile_definitions(orbislink-gui PRIVATE ORBISLINK_HAS_SHADOWMOUNT=1)
		endif()
		if(TARGET orbislink_store)
			target_sources(orbislink-gui PRIVATE src/orbislink/qt/store_controller.cpp
				src/orbislink/qt/hb_store_db.cpp)
			target_link_libraries(orbislink-gui PRIVATE orbislink_store)
		endif()
		if(ORBISLINK_ENABLE_STREAM)
			target_link_libraries(orbislink-gui PRIVATE orbislink_stream orbislink_capture Qt6::Multimedia)
			target_compile_definitions(orbislink-gui PRIVATE ORBISLINK_HAS_STREAM=1)
			# The physical controller comes in through SDL. It is optional: without
			# it the application builds and the keyboard still acts as the controller.
			find_package(SDL2 QUIET)
			if(SDL2_FOUND)
				target_compile_definitions(orbislink-gui PRIVATE ORBISLINK_HAS_GAMEPAD=1)
				if(TARGET SDL2::SDL2)
					target_link_libraries(orbislink-gui PRIVATE SDL2::SDL2)
				else()
					target_include_directories(orbislink-gui PRIVATE ${SDL2_INCLUDE_DIRS})
					target_link_libraries(orbislink-gui PRIVATE ${SDL2_LIBRARIES})
				endif()
				message(STATUS "OrbisLink: physical controller enabled (SDL2)")
			else()
				message(STATUS "OrbisLink: SDL2 not found — only the keyboard acts as the controller")
			endif()
		endif()
		set_target_properties(orbislink-gui PROPERTIES WIN32_EXECUTABLE ON MACOSX_BUNDLE ON)

		# On Windows, puts the DLLs it depends on (libcurl and co., from vcpkg)
		# next to the .exe. Without this the program starts and dies at once
		# with "libcurl.dll was not found". The MSVC runtime is handled
		# separately, by windeployqt --compiler-runtime.
		if(WIN32 AND CMAKE_VERSION VERSION_GREATER_EQUAL 3.21)
			add_custom_command(TARGET orbislink-gui POST_BUILD
				COMMAND ${CMAKE_COMMAND} -E
					$<IF:$<BOOL:$<TARGET_RUNTIME_DLLS:orbislink-gui>>,copy_if_different,true>
					$<TARGET_RUNTIME_DLLS:orbislink-gui> "$<TARGET_FILE_DIR:orbislink-gui>"
				COMMAND_EXPAND_LISTS
				VERBATIM)
		endif()

		message(STATUS "OrbisLink: graphical interface enabled (Qt ${Qt6_VERSION})")
	else()
		message(STATUS "OrbisLink: Qt 6 not found — only the core and the CLI are built")
	endif()
endif()

if(ORBISLINK_BUILD_TESTS)
	enable_testing()
	add_subdirectory(tests)
endif()
