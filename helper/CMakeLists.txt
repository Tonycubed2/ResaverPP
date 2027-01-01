cmake_minimum_required(VERSION 3.21)

# DLL name: ReSaverHelper.dll - the live-game companion of ReSaver++ (ReSaver Plus)
project(ReSaverHelper VERSION 34.0.0 LANGUAGES C CXX)

if("${PROJECT_SOURCE_DIR}" STREQUAL "${PROJECT_BINARY_DIR}")
	message(FATAL_ERROR "in-source builds are not allowed")
endif()

# Build output stays in the build folder only (build\release-msvc or build\debug-msvc).
# Nothing is copied anywhere else; copy ReSaverHelper.dll, ReSaverHelper.pdb and ReSaverHelper.ini yourself.

# CommonLibSSE-NG source tree (the same copy The Watcher and Precision Animal Excluder build against).
# Override the location with the CommonLibSSEPath_NG environment variable.
if(DEFINED ENV{CommonLibSSEPath_NG} AND IS_DIRECTORY "$ENV{CommonLibSSEPath_NG}")
	set(COMMONLIB_DIR "$ENV{CommonLibSSEPath_NG}")
else()
	set(COMMONLIB_DIR "C:/dllmaker/CommonLibSSE-NG")
endif()
message(STATUS "Using CommonLibSSE-NG from: ${COMMONLIB_DIR}")

set(ENABLE_SKYRIM_SE ON CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_AE ON CACHE BOOL "" FORCE)
# VR needs the OpenVR SDK headers and import library in CommonLibSSE-NG\extern\openvr (as for The Watcher).
# The helper calls no OpenVR function, so the DLL does not load openvr_api.dll on SE or AE.
set(ENABLE_SKYRIM_VR ON CACHE BOOL "" FORCE)
if(NOT EXISTS "${COMMONLIB_DIR}/extern/openvr/headers/openvr.h" OR NOT EXISTS "${COMMONLIB_DIR}/extern/openvr/lib/win64/openvr_api.lib")
	message(FATAL_ERROR "Skyrim VR support needs ${COMMONLIB_DIR}/extern/openvr/headers/openvr.h and lib/win64/openvr_api.lib (OpenVR SDK)")
endif()
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(SKSE_SUPPORT_PATCH_SAFETY OFF CACHE BOOL "" FORCE)

add_subdirectory("${COMMONLIB_DIR}" CommonLibSSE EXCLUDE_FROM_ALL)
if(NOT COMMAND add_commonlibsse_plugin)
	include("${COMMONLIB_DIR}/cmake/CommonLibSSE.cmake")
endif()

include(cmake/headerlist.cmake)
include(cmake/sourcelist.cmake)
add_commonlibsse_plugin(${PROJECT_NAME} SOURCES ${headers} ${sources})

target_compile_features(${PROJECT_NAME} PRIVATE cxx_std_23)
target_precompile_headers(${PROJECT_NAME} PRIVATE src/PCH.h)
target_include_directories(${PROJECT_NAME} PRIVATE src)
target_compile_options(${PROJECT_NAME} PRIVATE /utf-8)
target_compile_options(${PROJECT_NAME} PRIVATE $<$<CONFIG:Release>:/Z7>)
target_link_options(${PROJECT_NAME} PRIVATE $<$<CONFIG:Release>:/DEBUG /OPT:REF /OPT:ICF>)

# named pipe security (owner-only access): advapi32; "Open it" for the report on the F1 page (ShellExecuteW): shell32;
# the F1 page's Save As dialog (SaveDialog.cpp: IFileSaveDialog, SHGetKnownFolderPath FOLDERID_Desktop): ole32, uuid.
# SKSE Menu Framework is NOT linked: src/SKSEMenuFramework.h finds SKSEMenuFramework.dll at run time, so the helper
# loads and works the same without it.
# the menu load guard's process state (GetProcessMemoryInfo): psapi
target_link_libraries(${PROJECT_NAME} PRIVATE advapi32 shell32 ole32 uuid psapi)

# version 23: "Ask the AI" on the F1 page (AiPage.cpp) builds ReSaver Plus's own AI chat from the main source tree
# (../src: gui/Ai.cpp, gui/Net.cpp, core/Json.cpp, core/Text.cpp, core/AiGame.cpp). They do not use CommonLib, so they skip
# the plugin's precompiled header; src/aishim stands in for ReSaver Plus's translations (core/Lang.h). HTTPS: winhttp;
# the API key kept with DPAPI: crypt32.
# in the ReSaverPP repository: the main tree next to helper/; a helper folder on its own (C:\dllmaker\ReSaverHelper): a copy of
# just these files in rspp-src/ (gui/Ai.*, gui/Net.*, core/Json.*, core/Text.*, core/AiGame.*)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/Ai.cpp")
	set(RESAVERPP_SRC "${CMAKE_CURRENT_SOURCE_DIR}/../src")
else()
	set(RESAVERPP_SRC "${CMAKE_CURRENT_SOURCE_DIR}/rspp-src")
endif()
set(HELPER_AI_SOURCES
	"${RESAVERPP_SRC}/gui/Ai.cpp"
	"${RESAVERPP_SRC}/gui/Net.cpp"
	"${RESAVERPP_SRC}/core/Json.cpp"
	"${RESAVERPP_SRC}/core/Text.cpp"
	"${RESAVERPP_SRC}/core/AiGame.cpp"
	"${RESAVERPP_SRC}/core/SnapshotDigest.cpp"
	"${RESAVERPP_SRC}/gui/AiPicture.cpp")
target_sources(${PROJECT_NAME} PRIVATE ${HELPER_AI_SOURCES})
set_source_files_properties(${HELPER_AI_SOURCES} PROPERTIES SKIP_PRECOMPILE_HEADERS ON COMPILE_DEFINITIONS "RESAVERPP_VERSION=\"helper\"")
target_include_directories(${PROJECT_NAME} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/aishim" "${RESAVERPP_SRC}")
target_link_libraries(${PROJECT_NAME} PRIVATE winhttp crypt32 windowscodecs)

# miniz (deflate) for the F1 page's "Save all game data" zip (Collect.cpp, Zip.cpp): a small C library of its own, so the
# plugin's C++ settings and precompiled header do not touch it
add_library(helper_miniz STATIC third_party/miniz/miniz.c third_party/miniz/miniz_tdef.c third_party/miniz/miniz_tinfl.c)
target_include_directories(helper_miniz PUBLIC third_party/miniz)
target_compile_definitions(helper_miniz PUBLIC MINIZ_NO_ARCHIVE_APIS MINIZ_NO_STDIO MINIZ_NO_TIME)
target_link_libraries(${PROJECT_NAME} PRIVATE helper_miniz)
# version 32: ReSaver Plus's core (../src/core) as a library, for quest_info in the game (QuestBook.cpp). The linker takes only
# what is used. Lang.cpp (the translations) stays out, as do the files built into the plugin above.
file(GLOB HELPER_CORE_SOURCES CONFIGURE_DEPENDS "${RESAVERPP_SRC}/core/*.cpp")
list(FILTER HELPER_CORE_SOURCES EXCLUDE REGEX "/(Lang|LangEmbedded|Json|Text|AiGame|SnapshotDigest)\\.cpp$")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/lz4/lz4.c")
	set(HELPER_LZ4 "${CMAKE_CURRENT_SOURCE_DIR}/third_party/lz4")
else()
	set(HELPER_LZ4 "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/lz4")
endif()
add_library(helper_rscore STATIC ${HELPER_CORE_SOURCES} "${HELPER_LZ4}/lz4.c")
target_compile_features(helper_rscore PRIVATE cxx_std_20)
target_compile_options(helper_rscore PRIVATE /utf-8 /EHsc)
target_compile_definitions(helper_rscore PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN RESAVERPP_VERSION="helper")
target_include_directories(helper_rscore PRIVATE "${RESAVERPP_SRC}/core" "${RESAVERPP_SRC}" "${HELPER_LZ4}" third_party/miniz)
target_link_libraries(${PROJECT_NAME} PRIVATE helper_rscore)
target_link_libraries(helper_rscore PRIVATE helper_miniz)
# the same C runtime as the plugin (CommonLibSSE-NG may pick the static one)
get_target_property(_helper_rt ${PROJECT_NAME} MSVC_RUNTIME_LIBRARY)
if(_helper_rt)
	set_target_properties(helper_miniz helper_rscore PROPERTIES MSVC_RUNTIME_LIBRARY "${_helper_rt}")
endif()
