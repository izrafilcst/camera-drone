cmake_minimum_required(VERSION 3.16)
project(camera_drone_host_tests C)

set(CMAKE_C_STANDARD 11)

include(FetchContent)
FetchContent_Declare(
    Unity
    GIT_REPOSITORY https://github.com/ThrowTheSwitch/Unity.git
    GIT_TAG        v2.6.0
)
FetchContent_MakeAvailable(Unity)

enable_testing()

# app_state
add_executable(test_app_state
    test_app_state.c
    ${CMAKE_SOURCE_DIR}/../components/app_state/src/app_state.c
)
target_include_directories(test_app_state PRIVATE
    ${CMAKE_SOURCE_DIR}/../components/app_state/include
)
target_link_libraries(test_app_state PRIVATE unity)
add_test(NAME app_state COMMAND test_app_state)

# metrics
add_executable(test_metrics
    test_metrics.c
    ${CMAKE_SOURCE_DIR}/../components/metrics/src/metrics.c
)
target_include_directories(test_metrics PRIVATE
    ${CMAKE_SOURCE_DIR}/../components/metrics/include
)
target_link_libraries(test_metrics PRIVATE unity)
add_test(NAME metrics COMMAND test_metrics)

# frag_codec
add_executable(test_frag_codec
    test_frag_codec.c
    ${CMAKE_SOURCE_DIR}/../components/frag_codec/src/frag_codec.c
)
target_include_directories(test_frag_codec PRIVATE
    ${CMAKE_SOURCE_DIR}/../components/frag_codec/include
)
target_link_libraries(test_frag_codec PRIVATE unity)
add_test(NAME frag_codec COMMAND test_frag_codec)

# control_bus
add_executable(test_control_bus
    test_control_bus.c
    ${CMAKE_SOURCE_DIR}/../components/control_bus/src/control_bus.c
)
target_include_directories(test_control_bus PRIVATE
    ${CMAKE_SOURCE_DIR}/../components/control_bus/include
)
target_link_libraries(test_control_bus PRIVATE unity)
add_test(NAME control_bus COMMAND test_control_bus)

# body_log (core puro)
add_executable(test_body_log
    test_body_log.c
    ${CMAKE_SOURCE_DIR}/../components/body/src/body_log_core.c
)
target_include_directories(test_body_log PRIVATE
    ${CMAKE_SOURCE_DIR}/../components/body/include
    ${CMAKE_SOURCE_DIR}/../components/control_bus/include
)
target_link_libraries(test_body_log PRIVATE unity)
add_test(NAME body_log COMMAND test_body_log)
