# SPDX-License-Identifier: AGPL-3.0-or-later
# Bench only, never merged. src/ holds the install server as it was; new/ the
# corrected one, taken before the core library's by the linker.
set(NEW_SERVER new/orbislink/http/local_http_server.cpp)
add_executable(bench_base bench.cpp)
add_executable(bench_new bench.cpp ${NEW_SERVER})
target_compile_definitions(bench_base PRIVATE BENCH_VARIANT="old")
target_compile_definitions(bench_new PRIVATE BENCH_VARIANT="new")

# The servers' own tests, against the new and the old code.
set(T ${CMAKE_SOURCE_DIR}/tests)
add_executable(test_install_new ${T}/test_local_http_server.cpp ${NEW_SERVER})
add_executable(test_install_old ${T}/test_local_http_server.cpp)
add_executable(test_page_new ${T}/test_web_remote_server.cpp)
add_executable(test_page_old ${T}/test_web_remote_server.cpp web_remote_server_8edb949.cpp)
foreach(name bench_base bench_new test_install_new test_install_old test_page_new test_page_old)
	target_link_libraries(${name} PRIVATE orbislink_core)
	target_include_directories(${name} PRIVATE ${T})
endforeach()
target_include_directories(bench_new BEFORE PRIVATE new)
target_include_directories(test_install_new BEFORE PRIVATE new)
