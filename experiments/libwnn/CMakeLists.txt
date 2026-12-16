cmake_minimum_required(VERSION 3.20)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
project(wnn_windows_port LANGUAGES C)
if(NOT MSVC OR NOT WIN32)
    message(FATAL_ERROR "This experiment targets MSVC on Windows")
endif()
set(WNN_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/upstream" CACHE PATH "Prepared and patched FreeWnn source")
add_library(wnn_port STATIC
    ${WNN_SOURCE}/Wnn/jlib/js.c
    ${WNN_SOURCE}/Wnn/jlib/jl.c
    ${WNN_SOURCE}/Wnn/jlib/wnnerrmsg.c
    ${WNN_SOURCE}/Wnn/etc/msg.c
    ${WNN_SOURCE}/Wnn/etc/strings.c
    win32.c)
target_include_directories(wnn_port PUBLIC "${WNN_SOURCE}/Wnn/include" "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(wnn_port PRIVATE HAVE_CONFIG_H _CRT_SECURE_NO_WARNINGS _WINSOCK_DEPRECATED_NO_WARNINGS)
# 入力・実行文字集合を同じ一対一写像とし、元の文字列のバイトを維持する。
target_compile_options(wnn_port PUBLIC /source-charset:.28591 /execution-charset:.28591)
target_compile_options(wnn_port PRIVATE /W3 /we4311 /we4302)
target_link_libraries(wnn_port PUBLIC ws2_32 advapi32)
add_executable(wnn_port_probe probe.c)
target_compile_definitions(wnn_port_probe PRIVATE HAVE_CONFIG_H _CRT_SECURE_NO_WARNINGS)
target_link_libraries(wnn_port_probe PRIVATE wnn_port)
enable_testing()
add_test(NAME port_local COMMAND wnn_port_probe --self-test)
set_tests_properties(port_local PROPERTIES TIMEOUT 20)
add_executable(wnn_transport_test transport_test.c)
target_compile_definitions(wnn_transport_test PRIVATE HAVE_CONFIG_H _CRT_SECURE_NO_WARNINGS)
target_link_libraries(wnn_transport_test PRIVATE wnn_port)
add_test(NAME port_transport COMMAND wnn_transport_test)
set_tests_properties(port_transport PROPERTIES TIMEOUT 20)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/catalog.h")
    add_executable(wnn_conversion_test conversion_test.c)
    target_compile_definitions(wnn_conversion_test PRIVATE HAVE_CONFIG_H _CRT_SECURE_NO_WARNINGS)
    target_link_libraries(wnn_conversion_test PRIVATE wnn_port)
    # 実サーバーの試験は明示的な --run-readonly でだけ実行する。
endif()
