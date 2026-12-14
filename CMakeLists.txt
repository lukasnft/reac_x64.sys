cmake_minimum_required(VERSION 3.22)
project(RolandReacAsio LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(REAC_BUILD_TESTS "Build C++20 unit tests for REAC protocol and ring buffers" ON)
option(REAC_FETCH_NPCAP_SDK "Optionally fetch Npcap SDK headers for reference (wpcap.dll is loaded dynamically)" OFF)

if(REAC_FETCH_NPCAP_SDK)
    include(FetchContent)
    FetchContent_Declare(
        npcap_sdk
        URL https://npcap.com/dist/npcap-sdk-1.13.zip
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(npcap_sdk)
endif()

# Platform-independent REAC wire protocol, braid codec, and SPSC ring buffer core
add_library(reac_core STATIC
    native/src/reac_protocol.cpp
    native/src/reac_config.cpp
)
target_include_directories(reac_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/native/include
)
if(MSVC)
    target_compile_options(reac_core PRIVATE /W4 /O2 /EHsc /permissive-)
    target_compile_definitions(reac_core PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
else()
    target_compile_options(reac_core PRIVATE -Wall -Wextra -Wpedantic -O3)
endif()

if(WIN32)
    # Windows Npcap Layer-2 Engine + MMCSS Pro Audio Thread
    add_library(reac_engine STATIC
        native/src/wpcap_loader.cpp
        native/src/reac_network_engine.cpp
    )
    target_include_directories(reac_engine PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/native/include
    )
    target_link_libraries(reac_engine PUBLIC
        reac_core
        avrt
        winmm
        iphlpapi
        ws2_32
        advapi32
        shell32
    )
    if(MSVC)
        target_compile_options(reac_engine PRIVATE /W4 /O2 /EHsc /permissive-)
        target_compile_definitions(reac_engine PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    endif()

    # 1. Steinberg ASIO COM Driver DLL (x64)
    add_library(REAC_ASIO SHARED
        native/src/asio_driver.cpp
        native/src/dll_main.cpp
        native/src/REAC_ASIO.def
    )
    set_target_properties(REAC_ASIO PROPERTIES
        OUTPUT_NAME "REAC_ASIO"
        PREFIX ""
        SUFFIX ".dll"
    )
    target_link_libraries(REAC_ASIO PRIVATE
        reac_engine
        reac_core
        ole32
        uuid
        advapi32
        shell32
    )
    if(MSVC)
        target_compile_options(REAC_ASIO PRIVATE /W4 /O2 /EHsc /permissive-)
        target_compile_definitions(REAC_ASIO PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN REAC_ASIO_EXPORTS)
    endif()

    # 2. Companion Control Panel & Diagnostics Utility (REACControlPanel.exe)
    add_executable(REACControlPanel WIN32
        native/src/control_panel_main.cpp
    )
    set_target_properties(REACControlPanel PROPERTIES
        OUTPUT_NAME "REACControlPanel"
    )
    target_link_libraries(REACControlPanel PRIVATE
        reac_engine
        reac_core
        comctl32
        dwmapi
        uxtheme
        ole32
        shell32
        advapi32
    )
    if(MSVC)
        target_compile_options(REACControlPanel PRIVATE /W4 /O2 /EHsc /permissive-)
        target_compile_definitions(REACControlPanel PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    endif()

    # 3. Offline Pcap Replay CLI diagnostic tool (optional standalone tester)
    add_executable(reac_pcap_probe
        native/src/pcap_probe_main.cpp
    )
    target_link_libraries(reac_pcap_probe PRIVATE reac_engine reac_core)
    if(MSVC)
        target_compile_options(reac_pcap_probe PRIVATE /W4 /O2 /EHsc /permissive-)
        target_compile_definitions(reac_pcap_probe PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    endif()
endif()

if(REAC_BUILD_TESTS)
    enable_testing()
    add_executable(reac_protocol_tests
        native/tests/reac_protocol_tests.cpp
    )
    target_link_libraries(reac_protocol_tests PRIVATE reac_core)
    if(MSVC)
        target_compile_options(reac_protocol_tests PRIVATE /W4 /O2 /EHsc /permissive-)
    else()
        target_compile_options(reac_protocol_tests PRIVATE -Wall -Wextra -O2)
    endif()
    add_test(NAME reac_protocol_tests COMMAND reac_protocol_tests)
endif()
