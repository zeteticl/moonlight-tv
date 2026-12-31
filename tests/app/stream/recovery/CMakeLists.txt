cmake_minimum_required(VERSION 3.19)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(stream_recovery C)
    enable_testing()
endif()

# These two replays need only the pinned common-c and ENet sources.
get_filename_component(tv "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
set(core "${tv}/core/moonlight-common-c")
include("${tv}/cmake/LimitIdrRetries.cmake")
set(limited_source "${CMAKE_CURRENT_BINARY_DIR}/VideoDepacketizerLimited.c")
moonlight_make_limited_source("${core}" "${limited_source}")

function(add_recovery_replay name source limited)
    add_executable(${name} ../test_video_recovery.c "${core}/src/ByteBuffer.c" "${source}")
    target_compile_features(${name} PRIVATE c_std_11)
    target_compile_definitions(${name} PRIVATE LIMITED_RETRIES=${limited})
    target_include_directories(${name} PRIVATE "${core}/src" "${core}/enet/include" "${tv}/src/app/stream/video")
    if(WIN32)
        target_link_libraries(${name} PRIVATE ws2_32)
    endif()
    add_test(NAME ${name} COMMAND ${name})
endfunction()

add_recovery_replay(test_recovery_stock "${core}/src/VideoDepacketizer.c" 0)
add_recovery_replay(test_recovery_limited "${limited_source}" 1)

add_recovery_replay(test_recovery_switched_off "${limited_source}" 0)
target_compile_definitions(test_recovery_switched_off PRIVATE RUNTIME_OFF=1)

add_recovery_replay(test_recovery_queued "${limited_source}" 1)
target_compile_definitions(test_recovery_queued PRIVATE QUEUED_TEST=1)
