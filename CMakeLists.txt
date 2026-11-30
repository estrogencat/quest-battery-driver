cmake_minimum_required(VERSION 3.20)
project(quest_battery CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# static runtime, so people don't need the vc++ redistributable
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_library(driver_quest_battery SHARED
    src/driver.cpp
    src/adb.cpp
    src/address_dialog.cpp
    src/headset_finder.cpp
    src/util.cpp
)
target_include_directories(driver_quest_battery SYSTEM PRIVATE third_party/openvr)
target_compile_definitions(driver_quest_battery PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(driver_quest_battery PRIVATE /W4 /utf-8 /permissive-)
target_link_libraries(driver_quest_battery PRIVATE iphlpapi ws2_32 shell32 ole32 user32)

# drop the dll straight into the driver folder steamvr loads
set(OUT_DIR ${CMAKE_SOURCE_DIR}/quest_battery/bin/win64)
set_target_properties(driver_quest_battery PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${OUT_DIR}
    RUNTIME_OUTPUT_DIRECTORY_RELEASE ${OUT_DIR}
    RUNTIME_OUTPUT_DIRECTORY_DEBUG ${OUT_DIR}
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${OUT_DIR}
)

# console tool for checking adb and the headset without steamvr
add_executable(quest_battery_check
    tools/check.cpp
    src/adb.cpp
    src/headset_finder.cpp
    src/util.cpp
)
target_include_directories(quest_battery_check SYSTEM PRIVATE third_party/openvr)
target_compile_definitions(quest_battery_check PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(quest_battery_check PRIVATE /W4 /utf-8 /permissive-)
target_link_libraries(quest_battery_check PRIVATE iphlpapi ws2_32 shell32 ole32)
set_target_properties(quest_battery_check PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
