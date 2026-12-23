# SPDX-License-Identifier: AGPL-3.0-or-later
# Bench only, never merged. Each program holds its own copy of the server it
# measures, which the linker takes before the core library's.
function(add_bench name variant)
	add_executable(${name} bench.cpp ${ARGN})
	target_link_libraries(${name} PRIVATE orbislink_core)
	target_compile_definitions(${name} PRIVATE BENCH_VARIANT="${variant}")
endfunction()
add_bench(bench_base "ad2f2ca")
add_bench(bench_nonblocking "nonblocking" local_http_server_trial.cpp)
target_compile_definitions(bench_nonblocking PRIVATE TRIAL_NONBLOCKING)
add_bench(bench_wake "wake" local_http_server_trial.cpp)
target_compile_definitions(bench_wake PRIVATE TRIAL_WAKE)
add_bench(bench_phone_old "8edb949" web_remote_server_8edb949.cpp)
