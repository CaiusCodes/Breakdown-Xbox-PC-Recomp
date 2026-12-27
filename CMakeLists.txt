# Breakdown (original Xbox), statically recompiled

cmake_minimum_required(VERSION 3.25)
# breakdown-recomp: the C runtime linked in, so a release's root holds only Breakdown.exe (no VC runtime DLLs)
option(BREAKDOWN_STATIC_CRT "Link the C runtime statically" ON)
if(BREAKDOWN_STATIC_CRT)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
project(game LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# the SDK: sdk/ here, two folders up inside the SDK's templates, a checkout beside this repository, else downloaded
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/sdk/cmake/XbeRecomp.cmake)
    set(SDK ${CMAKE_CURRENT_SOURCE_DIR}/sdk)
elseif(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/XbeRecomp.cmake)
    set(SDK ${CMAKE_CURRENT_SOURCE_DIR}/../..)
elseif(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/../XboxXBE-Recomp/cmake/XbeRecomp.cmake)
    set(SDK ${CMAKE_CURRENT_SOURCE_DIR}/../XboxXBE-Recomp)
else()
    include(FetchContent)
    FetchContent_Declare(xbe_sdk GIT_REPOSITORY https://github.com/TGP482/XboxXBE-Recomp.git GIT_TAG main)
    FetchContent_MakeAvailable(xbe_sdk)
    set(SDK ${xbe_sdk_SOURCE_DIR})
endif()
include(${SDK}/cmake/XbeRecomp.cmake)

file(GLOB XBE_HOST_SOURCES CONFIGURE_DEPENDS src/*/*.cpp)
list(FILTER XBE_HOST_SOURCES EXCLUDE REGEX "/src/game/")

# partitions as xbe_symbols wrote them into config/game.toml
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS config/game.toml)
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/config/game.toml)
    file(STRINGS config/game.toml GAME_PARTITIONS REGEX "^partitions *=")
    string(REGEX MATCH "[0-9]+" GAME_PARTITIONS "${GAME_PARTITIONS}")
endif()
# no config yet: build.bat writes it with xbe_symbols, the change reconfigures
if(NOT GAME_PARTITIONS)
    set(GAME_PARTITIONS 8)
endif()

# target name = GAME_EXE in build.bat, xbe = GAME_XBE
# breakdown-recomp: target must match library = "Breakdown.dll" in game.toml, and main.toml pulls in breakdown.toml
add_xbe_image(Breakdown default.xbe main.toml ${GAME_PARTITIONS} game)

# breakdown-recomp: the version the installer's header shows (git describe: v0.4 on the tag, v0.4+3 (abc1234) three
# commits after it). Written into a header of its own only when it changes, so a new commit rebuilds game_info.cpp
# alone, never the game code.
set(BREAKDOWN_VERSION "")
find_package(Git QUIET)
if(GIT_FOUND)
    execute_process(COMMAND ${GIT_EXECUTABLE} describe --tags --match "v*" WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
                    OUTPUT_VARIABLE BREAKDOWN_VERSION OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE GIT_RC)
    if(GIT_RC EQUAL 0)
        string(REGEX REPLACE "^(v[^-]+)-([0-9]+)-g([0-9a-f]+)$" "\\1+\\2 (\\3)" BREAKDOWN_VERSION "${BREAKDOWN_VERSION}")
    else()
        execute_process(COMMAND ${GIT_EXECUTABLE} rev-parse --short HEAD WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
                        OUTPUT_VARIABLE BREAKDOWN_VERSION OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE GIT_RC)
        if(GIT_RC EQUAL 0)
            set(BREAKDOWN_VERSION "build ${BREAKDOWN_VERSION}")
        else()
            set(BREAKDOWN_VERSION "")
        endif()
    endif()
endif()
# breakdown-recomp: a copy of the sources without git (the Linux build machine gets a git archive) takes the version
# from version.txt, which the copy's maker writes (git describe, as above); the updater offers nothing without one
if(BREAKDOWN_VERSION STREQUAL "" AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/version.txt)
    file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/version.txt BREAKDOWN_VERSION LIMIT_COUNT 1)
    string(STRIP "${BREAKDOWN_VERSION}" BREAKDOWN_VERSION)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/version.txt)
endif()
configure_file(src/common/version.h.in ${CMAKE_CURRENT_BINARY_DIR}/version/breakdown_version.h @ONLY)
set_source_files_properties(src/common/game_info.cpp PROPERTIES INCLUDE_DIRECTORIES ${CMAKE_CURRENT_BINARY_DIR}/version)
message(STATUS "Breakdown version: ${BREAKDOWN_VERSION}")

# breakdown-recomp patch (GitHub issue #4, j, 2026-12-09): Kenney's Input Prompts 1.5A (CC0, res/prompts/kenney), the
# icon fonts the button prompts are drawn with (src/game/kenney_icons.h), built into the executable: each font and its
# map as a byte array (the map ends in a 0), written again only when one changes
set(KENNEY_DIR ${CMAKE_CURRENT_SOURCE_DIR}/res/prompts/kenney)
set(KENNEY_CPP ${CMAKE_CURRENT_BINARY_DIR}/kenney/kenney_icons_data.cpp)
set(kenney_out "// generated from res/prompts/kenney by CMakeLists.txt\n#include <cstddef>\nnamespace breakdown::kenney::data {\n")
string(REPEAT "[0-9a-f]" 64 kenney_row)
foreach(kenney_set keyboard_mouse xbox_series playstation_series nintendo_switch steam_deck)
    foreach(kenney_kind ttf map)
        if(kenney_kind STREQUAL "ttf")
            set(kenney_file ${KENNEY_DIR}/${kenney_set}.ttf)
        else()
            set(kenney_file ${KENNEY_DIR}/${kenney_set}_map.txt)
        endif()
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${kenney_file})
        file(READ ${kenney_file} kenney_hex HEX)
        string(REGEX REPLACE "(${kenney_row})" "\\1\n" kenney_hex "${kenney_hex}")
        string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," kenney_hex "${kenney_hex}")
        set(kenney_name ${kenney_set}_${kenney_kind})
        string(APPEND kenney_out "extern const unsigned char ${kenney_name}[] = {\n${kenney_hex}0};\n"
                                 "extern const size_t ${kenney_name}_size = sizeof(${kenney_name}) - 1;\n")
    endforeach()
endforeach()
string(APPEND kenney_out "}  // namespace breakdown::kenney::data\n")
file(WRITE ${KENNEY_CPP}.new "${kenney_out}")
configure_file(${KENNEY_CPP}.new ${KENNEY_CPP} COPYONLY)
target_sources(Breakdown PRIVATE ${KENNEY_CPP})

# breakdown-recomp: the icon (res/breakdown.rc), with llvm-rc beside clang or rc.exe through CMake's RC support; a build
# without a resource compiler still works, without the icon
include(CheckLanguage)
check_language(RC)
if(CMAKE_RC_COMPILER)
    enable_language(RC)
    target_sources(Breakdown PRIVATE res/breakdown.rc)
    # the .rc only names the icon, so a changed icon alone would not rebuild it
    set_source_files_properties(res/breakdown.rc PROPERTIES OBJECT_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/res/breakdown.ico)
else()
    message(WARNING "No resource compiler found: Breakdown.exe is built without its icon")
endif()
# breakdown-recomp patch (bug hunt 2026-12-27): UTF-8 as the process code page (res/breakdown.manifest), so a Breakdown
# folder whose path has characters outside the system's ANSI code page starts (main.cpp's log start threw there) and
# its game code builds (xbe_recomp opened game.toml through the ANSI code page). Listed as a source, CMake passes it to
# the linker with /MANIFESTINPUT, merged with the one it embeds itself (an RT_MANIFEST in the .rc clashed with that).
# Checked on Windows 2026-12-27 with a folder named bd-ユニコード-test: both crashed without it, reached the title with it.
if(WIN32)
    target_sources(Breakdown PRIVATE res/breakdown.manifest)
    target_sources(xbe_recomp PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/res/breakdown.manifest)
endif()
