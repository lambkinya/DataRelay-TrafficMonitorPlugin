cmake_minimum_required(VERSION 3.16)
project(TMFetchPlugin LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT WIN32)
    message(FATAL_ERROR "TMFetchPlugin only builds on Windows (TrafficMonitor target).")
endif()

# Build a 32-bit DLL by default to match TrafficMonitor.exe (which is shipped as x86).
# Configure with: cmake -A Win32 -B build
# For x64 TrafficMonitor: cmake -A x64 -B build64

# nlohmann/json (single header) - downloaded once on first configure
set(JSON_INCLUDE_DIR ${CMAKE_BINARY_DIR}/_deps/json)
set(JSON_HPP ${JSON_INCLUDE_DIR}/nlohmann/json.hpp)
if(NOT EXISTS ${JSON_HPP})
    file(MAKE_DIRECTORY ${JSON_INCLUDE_DIR}/nlohmann)
    message(STATUS "Downloading nlohmann/json single header...")
    file(DOWNLOAD
        https://github.com/nlohmann/json/releases/download/v3.11.3/json.hpp
        ${JSON_HPP}
        SHOW_PROGRESS
        STATUS _json_dl_status
    )
    list(GET _json_dl_status 0 _json_dl_code)
    if(NOT _json_dl_code EQUAL 0)
        message(FATAL_ERROR "Failed to download nlohmann/json: ${_json_dl_status}")
    endif()
endif()

enable_language(RC)

# Scintilla is downloaded on first configure and is not part of this repository.
set(SCINTILLA_DIR ${CMAKE_BINARY_DIR}/_deps/scintilla)
if(NOT EXISTS ${SCINTILLA_DIR}/include/Scintilla.h)
    set(SCINTILLA_ZIP ${CMAKE_BINARY_DIR}/_deps/scintilla557.zip)
    file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/_deps)
    message(STATUS "Downloading Scintilla 5.5.7...")
    file(DOWNLOAD
        https://www.scintilla.org/scintilla557.zip
        ${SCINTILLA_ZIP}
        SHOW_PROGRESS
        STATUS _sci_dl_status
    )
    list(GET _sci_dl_status 0 _sci_dl_code)
    if(NOT _sci_dl_code EQUAL 0)
        message(FATAL_ERROR "Failed to download Scintilla: ${_sci_dl_status}")
    endif()
    execute_process(
        COMMAND ${CMAKE_COMMAND} -E tar xf ${SCINTILLA_ZIP}
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}/_deps
        RESULT_VARIABLE _sci_unzip
    )
    if(NOT _sci_unzip EQUAL 0 OR NOT EXISTS ${SCINTILLA_DIR}/include/Scintilla.h)
        message(FATAL_ERROR "Failed to unpack Scintilla")
    endif()
endif()

set(SCINTILLA_SRC
    ${SCINTILLA_DIR}/src/AutoComplete.cxx
    ${SCINTILLA_DIR}/src/CallTip.cxx
    ${SCINTILLA_DIR}/src/CaseConvert.cxx
    ${SCINTILLA_DIR}/src/CaseFolder.cxx
    ${SCINTILLA_DIR}/src/CellBuffer.cxx
    ${SCINTILLA_DIR}/src/ChangeHistory.cxx
    ${SCINTILLA_DIR}/src/CharacterCategoryMap.cxx
    ${SCINTILLA_DIR}/src/CharacterType.cxx
    ${SCINTILLA_DIR}/src/CharClassify.cxx
    ${SCINTILLA_DIR}/src/ContractionState.cxx
    ${SCINTILLA_DIR}/src/DBCS.cxx
    ${SCINTILLA_DIR}/src/Decoration.cxx
    ${SCINTILLA_DIR}/src/Document.cxx
    ${SCINTILLA_DIR}/src/EditModel.cxx
    ${SCINTILLA_DIR}/src/Editor.cxx
    ${SCINTILLA_DIR}/src/EditView.cxx
    ${SCINTILLA_DIR}/src/Geometry.cxx
    ${SCINTILLA_DIR}/src/Indicator.cxx
    ${SCINTILLA_DIR}/src/KeyMap.cxx
    ${SCINTILLA_DIR}/src/LineMarker.cxx
    ${SCINTILLA_DIR}/src/MarginView.cxx
    ${SCINTILLA_DIR}/src/PerLine.cxx
    ${SCINTILLA_DIR}/src/PositionCache.cxx
    ${SCINTILLA_DIR}/src/RESearch.cxx
    ${SCINTILLA_DIR}/src/RunStyles.cxx
    ${SCINTILLA_DIR}/src/ScintillaBase.cxx
    ${SCINTILLA_DIR}/src/Selection.cxx
    ${SCINTILLA_DIR}/src/Style.cxx
    ${SCINTILLA_DIR}/src/UndoHistory.cxx
    ${SCINTILLA_DIR}/src/UniConversion.cxx
    ${SCINTILLA_DIR}/src/UniqueString.cxx
    ${SCINTILLA_DIR}/src/ViewStyle.cxx
    ${SCINTILLA_DIR}/src/XPM.cxx
    ${SCINTILLA_DIR}/win32/HanjaDic.cxx
    ${SCINTILLA_DIR}/win32/PlatWin.cxx
    ${SCINTILLA_DIR}/win32/ListBox.cxx
    ${SCINTILLA_DIR}/win32/SurfaceGDI.cxx
    ${SCINTILLA_DIR}/win32/SurfaceD2D.cxx
    ${SCINTILLA_DIR}/win32/ScintillaWin.cxx
)
add_library(scintilla STATIC ${SCINTILLA_SRC})
target_include_directories(scintilla PUBLIC
    ${SCINTILLA_DIR}/include
    ${SCINTILLA_DIR}/src
)
target_compile_definitions(scintilla PRIVATE
    UNICODE
    _UNICODE
    _CRT_SECURE_NO_WARNINGS
    NDEBUG
)
target_link_libraries(scintilla PUBLIC
    imm32 ole32 oleaut32 uuid advapi32 gdi32 user32 d2d1 dwrite
)
if(MSVC)
    target_compile_options(scintilla PRIVATE /W0 /EHsc /utf-8)
endif()

add_library(TMFetchPlugin SHARED
    src/dllmain.cpp
    src/HttpFetchPlugin.cpp
    src/HttpFetchItem.cpp
    src/HttpClient.cpp
    src/JsonPath.cpp
    src/Expr.cpp
    src/CurlImport.cpp
    src/Config.cpp
    src/StringUtil.cpp
    src/CodeEdit.cpp
    src/OptionsDialog.cpp
    src/Dialogs.rc
    src/TMFetchPlugin.def
)

target_include_directories(TMFetchPlugin PRIVATE
    include
    ${JSON_INCLUDE_DIR}
)

target_compile_definitions(TMFetchPlugin PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

target_link_libraries(TMFetchPlugin PRIVATE
    winhttp
    shlwapi
    comctl32
    scintilla
)

if(MSVC)
    target_compile_options(TMFetchPlugin PRIVATE /W3 /utf-8 /EHsc)
endif()

# Print the bitness so a mismatch with TrafficMonitor.exe is obvious at configure time.
if(CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(STATUS "TMFetchPlugin: building 32-bit (x86) DLL  -- matches official TrafficMonitor.exe")
else()
    message(WARNING "TMFetchPlugin: building 64-bit DLL. Official TrafficMonitor.exe is 32-bit; "
                    "loading this DLL will fail with '不是有效的 Win32 程序'. "
                    "Use a 32-bit toolchain (MSVC -A Win32, or i686-mingw).")
endif()

set_target_properties(TMFetchPlugin PROPERTIES
    OUTPUT_NAME "DataRelay"
    PREFIX ""
    SUFFIX ".dll"
)
