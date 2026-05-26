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
