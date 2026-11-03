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
