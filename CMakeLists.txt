cmake_minimum_required(VERSION 3.20)
project(sniplite VERSION 2.0.0 LANGUAGES CXX)

if(NOT MSVC)
    message(WARNING "This CMakeLists.txt is configured for MSVC (Visual Studio 2022+).")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Product edition options matching original sniplite
set(SNIP_EDITION "installer" CACHE STRING "Product edition: installer, portable_full, portable_standard, portable_extreme")
set_property(CACHE SNIP_EDITION PROPERTY STRINGS installer portable_full portable_standard portable_extreme)

set(SNIP_HAS_OCR 0)
set(SNIP_HAS_RECORD 0)
set(SNIP_HAS_MCP 0)
set(SNIP_HAS_UPDATE 0)

if(SNIP_EDITION STREQUAL "installer")
    set(SNIP_HAS_OCR 1)
    set(SNIP_HAS_RECORD 1)
    set(SNIP_HAS_MCP 1)
    set(SNIP_HAS_UPDATE 1)
elseif(SNIP_EDITION STREQUAL "portable_full")
    set(SNIP_HAS_OCR 1)
    set(SNIP_HAS_RECORD 1)
    set(SNIP_HAS_MCP 1)
elseif(SNIP_EDITION STREQUAL "portable_standard")
    set(SNIP_HAS_RECORD 1)
endif()

set(GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/gen")
file(MAKE_DIRECTORY "${GEN_DIR}")

# Generate snip_version.h for Win32 resources
if(PROJECT_VERSION_PATCH EQUAL 0)
    set(SNIP_VERSION_STR "${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}")
else()
    set(SNIP_VERSION_STR "${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}.${PROJECT_VERSION_PATCH}")
endif()
if(SNIP_EDITION STREQUAL "installer")
    set(SNIP_ORIGINAL_STR "sniplite.exe")
    set(SNIP_DESC_STR "sniplite")
else()
    set(SNIP_ORIGINAL_STR "sniplite_${SNIP_VERSION_STR}_${SNIP_EDITION}.exe")
    set(SNIP_DESC_STR "sniplite ${SNIP_EDITION}")
endif()

file(WRITE "${GEN_DIR}/snip_version.h"
"#define SNIP_VERSION \"${SNIP_VERSION_STR}\"\n"
"#define SNIP_FILE_VERSION ${PROJECT_VERSION_MAJOR},${PROJECT_VERSION_MINOR},${PROJECT_VERSION_PATCH},0\n"
"#define SNIP_ORIGINAL \"${SNIP_ORIGINAL_STR}\"\n"
"#define SNIP_DESCRIPTION \"${SNIP_DESC_STR}\"\n"
)

# Host tool: gen_labels
add_executable(gen_labels tools/gen_labels.cpp)
target_compile_options(gen_labels PRIVATE /utf-8 /EHsc /O2)

set(GEN_LABEL_ARGS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cpp/core/labels.tsv"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/windows/labels.tsv"
    "${GEN_DIR}/win_labels.h"
    "${GEN_DIR}/labels_data.hpp"
    "${GEN_DIR}/labels_data.cpp"
)
if(NOT SNIP_HAS_OCR)
    list(APPEND GEN_LABEL_ARGS "--without-ocr")
endif()
if(NOT SNIP_HAS_RECORD)
    list(APPEND GEN_LABEL_ARGS "--without-record")
endif()
if(NOT SNIP_HAS_MCP)
    list(APPEND GEN_LABEL_ARGS "--without-mcp")
endif()
if(NOT SNIP_HAS_UPDATE)
    list(APPEND GEN_LABEL_ARGS "--without-update")
endif()

add_custom_command(
    OUTPUT
        "${GEN_DIR}/win_labels.h"
        "${GEN_DIR}/labels_data.hpp"
        "${GEN_DIR}/labels_data.cpp"
    COMMAND gen_labels ${GEN_LABEL_ARGS}
    DEPENDS
        gen_labels
        "${CMAKE_CURRENT_SOURCE_DIR}/src/cpp/core/labels.tsv"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/windows/labels.tsv"
    COMMENT "Generating multi-language label catalog"
)

# Common MSVC compile definitions and flags
set(SNIP_COMMON_DEFS
    _WIN32_WINNT=0x0A00
    WINVER=0x0A00
    NOMINMAX
    _CRT_SECURE_NO_WARNINGS
    SNIP_HAS_OCR=${SNIP_HAS_OCR}
    SNIP_HAS_RECORD=${SNIP_HAS_RECORD}
    SNIP_HAS_MCP=${SNIP_HAS_MCP}
    SNIP_HAS_UPDATE=${SNIP_HAS_UPDATE}
    SNIP_EDITION_NAME="${SNIP_EDITION}"
)

set(SNIP_MSVC_FLAGS
    /utf-8
    /EHsc
    /Zc:__cplusplus
    /W3
    /wd4244
    /wd4267
    /wd4305
    /wd4996
    /wd4100
    /wd4189
    /wd4201
    /wd4324
    $<$<CONFIG:Release>:/O2 /Oi /Gy /GL>
)

# Windows platform library (compiled as pure C++20 with MSVC)
set(WIN_PLATFORM_SOURCES
    src/platform/windows/win_main.cpp
    src/platform/windows/win_priority.cpp
    src/platform/windows/win_config.cpp
    src/platform/windows/win_cli.cpp
    src/platform/windows/win_capture.cpp
    src/platform/windows/win_bitmap.cpp
    src/platform/windows/win_compositor.cpp
    src/platform/windows/win_present.cpp
    src/platform/windows/win_text.cpp
    src/platform/windows/win_io.cpp
    src/platform/windows/win_preferences.cpp
    src/platform/windows/win_wgc.cpp
    src/platform/windows/win_hdr.cpp
)
if(SNIP_HAS_RECORD)
    list(APPEND WIN_PLATFORM_SOURCES
        src/platform/windows/win_record.cpp
        src/platform/windows/win_record_ui.cpp
    )
endif()
if(SNIP_HAS_UPDATE)
    list(APPEND WIN_PLATFORM_SOURCES
        src/platform/windows/win_update.cpp
    )
endif()
if(SNIP_HAS_OCR)
    list(APPEND WIN_PLATFORM_SOURCES
        src/platform/windows/win_http.cpp
        src/platform/windows/win_ocr.cpp
        src/platform/windows/win_offline.cpp
        src/platform/windows/ocr/module.cpp
    )
endif()

add_library(sniplite_win OBJECT ${WIN_PLATFORM_SOURCES} "${GEN_DIR}/win_labels.h")
target_include_directories(sniplite_win PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/windows"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/platform"
    "${GEN_DIR}"
)
target_compile_definitions(sniplite_win PRIVATE
    _WIN32_WINNT=0x0A00
    WINVER=0x0A00
    _CRT_SECURE_NO_WARNINGS
    SNIP_HAS_OCR=${SNIP_HAS_OCR}
    SNIP_HAS_RECORD=${SNIP_HAS_RECORD}
    SNIP_HAS_MCP=${SNIP_HAS_MCP}
    SNIP_HAS_UPDATE=${SNIP_HAS_UPDATE}
    SNIP_EDITION_NAME="${SNIP_EDITION}"
)
target_compile_options(sniplite_win PRIVATE ${SNIP_MSVC_FLAGS})

# Core C++ library and final sniplite.exe
file(GLOB_RECURSE CORE_SOURCES CONFIGURE_DEPENDS "src/cpp/*.cpp")
add_library(sniplite_core STATIC ${CORE_SOURCES} "${GEN_DIR}/labels_data.cpp" "${GEN_DIR}/labels_data.hpp")
target_include_directories(sniplite_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cpp"
    "${GEN_DIR}"
)
target_compile_definitions(sniplite_core PRIVATE ${SNIP_COMMON_DEFS})
target_compile_options(sniplite_core PRIVATE ${SNIP_MSVC_FLAGS})

add_executable(sniplite WIN32
    $<TARGET_OBJECTS:sniplite_win>
    src/platform/windows/sniplite.rc
)
target_include_directories(sniplite PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/res"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/windows"
    "${GEN_DIR}"
)
target_link_libraries(sniplite PRIVATE
    sniplite_core
    kernel32 user32 gdi32 dwmapi uxtheme shell32 comdlg32 advapi32 imm32 ole32 uuid
    runtimeobject
)
if(SNIP_HAS_OCR)
    target_link_libraries(sniplite PRIVATE winhttp bcrypt)
endif()
target_link_options(sniplite PRIVATE
    /SUBSYSTEM:WINDOWS
    $<$<CONFIG:Release>:/OPT:REF /OPT:ICF /LTCG>
)

enable_testing()
add_executable(sniplite_tests
    tests/core_tests.cpp
)
target_include_directories(sniplite_tests PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/platform"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/windows"
    "${GEN_DIR}"
)
target_compile_definitions(sniplite_tests PRIVATE ${SNIP_COMMON_DEFS})
target_compile_options(sniplite_tests PRIVATE ${SNIP_MSVC_FLAGS})
target_link_libraries(sniplite_tests PRIVATE sniplite_core user32 gdi32 ole32 uuid)
add_test(NAME sniplite_tests COMMAND sniplite_tests)

add_executable(recall_test src/platform/recall_test.cpp)
target_include_directories(recall_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/platform"
)
target_compile_definitions(recall_test PRIVATE _WIN32_WINNT=0x0A00 WINVER=0x0A00 _CRT_SECURE_NO_WARNINGS)
target_compile_options(recall_test PRIVATE ${SNIP_MSVC_FLAGS})
target_link_libraries(recall_test PRIVATE user32)
add_test(NAME recall_test COMMAND recall_test)

add_executable(win_hdr_test
    src/platform/windows/win_hdr.cpp
    src/platform/windows/win_hdr_test.cpp
)
target_include_directories(win_hdr_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/windows"
    "${GEN_DIR}"
)
target_compile_definitions(win_hdr_test PRIVATE _WIN32_WINNT=0x0A00 WINVER=0x0A00 _CRT_SECURE_NO_WARNINGS)
target_compile_options(win_hdr_test PRIVATE ${SNIP_MSVC_FLAGS})
target_link_libraries(win_hdr_test PRIVATE user32 gdi32)
add_test(NAME win_hdr_test COMMAND win_hdr_test)
