cmake_minimum_required(VERSION 3.20)
project(WirelessBatteryHub VERSION 0.2.0 LANGUAGES CXX RC)

if(NOT WIN32 OR NOT MINGW)
    message(FATAL_ERROR "Build with the MinGW-w64 UCRT64 toolchain on Windows.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
add_compile_definitions(UNICODE _UNICODE WINVER=0x0A00 _WIN32_WINNT=0x0A00 NOMINMAX)
add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-Wall> $<$<COMPILE_LANGUAGE:CXX>:-Wno-missing-field-initializers>)

file(GLOB drivers CONFIGURE_DEPENDS src/drivers/*.cpp)
list(FILTER drivers EXCLUDE REGEX "/(airpods|galaxy_buds|phonelink|headsetcontrol|atk_serial|barracuda_pro|maono)\\.cpp$")

add_executable(WirelessBatteryHub WIN32
    src/main.cpp src/devices.cpp src/hid.cpp
    src/monitoring/model.cpp src/monitoring/monitor.cpp
    src/settings/settings.cpp src/notifications/notifications.cpp
    src/ui/ui.cpp src/tray/tray.cpp res/app.rc
    ${drivers})
target_compile_options(WirelessBatteryHub PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Os;-ffunction-sections;-fdata-sections>)
target_link_options(WirelessBatteryHub PRIVATE -municode -static -Wl,--gc-sections $<$<CONFIG:Release>:-s>)
target_link_libraries(WirelessBatteryHub PRIVATE hid setupapi cfgmgr32 ole32 oleaut32 gdi32 runtimeobject shell32 dwmapi)
set_source_files_properties(res/app.rc PROPERTIES OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/res/app.manifest")
install(TARGETS WirelessBatteryHub RUNTIME DESTINATION .)
install(FILES README.md LICENSE NOTICE.md DESTINATION .)
install(FILES docs/devices.md docs/performance.md DESTINATION docs)
install(FILES res/portable.ini DESTINATION .)

include(CTest)
if(BUILD_TESTING)
    add_executable(monitor_test tests/monitor_test.cpp src/monitoring/model.cpp src/settings/settings.cpp src/notifications/notifications.cpp)
    target_compile_options(monitor_test PRIVATE -UNDEBUG)
    target_link_libraries(monitor_test PRIVATE shell32 ole32)
    add_test(NAME monitor COMMAND monitor_test)
    include(tests/protocol_tests.cmake)
endif()
