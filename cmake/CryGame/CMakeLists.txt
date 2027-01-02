# CryGame and CryCommon from the official CryENGINE MOD SDK 1.4 (ModSDK/), which match
# the retail 1.4 engine DLLs. The leaked engine tree's headers do not, and crash the game.
set(SRC ${PROJECT_SOURCE_DIR}/ModSDK/CryGame)

file(GLOB CRYGAME_SOURCES CONFIGURE_DEPENDS ${SRC}/*.cpp)
# Not in the original project.
list(REMOVE_ITEM CRYGAME_SOURCES ${SRC}/UIMenu.cpp ${SRC}/XGUIControl.cpp)
file(GLOB CRYGAME_COOP_SOURCES CONFIGURE_DEPENDS ${SRC}/Coop/*.cpp)

add_library(CryGame SHARED ${CRYGAME_SOURCES} ${CRYGAME_COOP_SOURCES})
set_target_properties(CryGame PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
  PDB_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

target_include_directories(CryGame PRIVATE
  ${SRC}
  ${PROJECT_SOURCE_DIR}/ModSDK/CryCommon
  ${PROJECT_SOURCE_DIR}/BinkSDK)

file(READ ${PROJECT_SOURCE_DIR}/docs/coop/VERSION COOP_VERSION)
string(STRIP "${COOP_VERSION}" COOP_VERSION)
if(COOP_VERSION STREQUAL "")
  message(FATAL_ERROR "docs/coop/VERSION is empty")
endif()
target_compile_definitions(CryGame PRIVATE
  COOP_VERSION_STR="${COOP_VERSION}"
  WIN32 _WINDOWS _USRDLL CRYGAME_EXPORTS FC_MODERN_MSVC
  $<$<CONFIG:Release,RelWithDebInfo>:_RELEASE NDEBUG USE_GAME_DLL>
  $<$<CONFIG:Debug>:_DEBUG>
  _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_DEPRECATE _SCL_SECURE_NO_WARNINGS
  _WINSOCK_DEPRECATED_NO_WARNINGS _USE_32BIT_TIME_T
  _HAS_STD_BYTE=0 _SILENCE_ALL_CXX17_DEPRECATION_WARNINGS _SILENCE_STDEXT_HASH_DEPRECATION_WARNINGS
  _SILENCE_STDEXT_ARR_ITERS_DEPRECATION_WARNING _CRT_NO_VA_START_VALIDATION _HAS_AUTO_PTR_ETC=1
  $<$<BOOL:${FC_LOCAL_COOP}>:FC_LOCAL_COOP>
  $<$<BOOL:${FC_LOCAL_COOP_QA}>:FC_LOCAL_COOP_QA>)

# 2004-era code: keep the old language rules where the new compiler would refuse it.
target_compile_options(CryGame PRIVATE
  /MP /W1 /EHsc /GR /arch:IA32 /fp:fast
  /permissive /Zc:forScope- /Zc:wchar_t- /Zc:strictStrings-
  /std:c++14 /bigobj /Zi /FS
  /wd4996 /wd4005 /wd4244 /wd4267 /wd4305 /wd4838 /wd4091)

option(FC_USE_PCH "Use the precompiled header" OFF)
if(FC_USE_PCH)
  target_precompile_headers(CryGame PRIVATE ${SRC}/StdAfx.h)
endif()

target_link_directories(CryGame PRIVATE ${PROJECT_SOURCE_DIR}/BinkSDK ${SRC})
target_link_libraries(CryGame PRIVATE
  Shlwapi wininet Ws2_32 Winmm dbghelp version comctl32 dsound dxguid)
target_link_options(CryGame PRIVATE /SAFESEH:NO /LARGEADDRESSAWARE /DEBUG /OPT:REF /OPT:ICF)
