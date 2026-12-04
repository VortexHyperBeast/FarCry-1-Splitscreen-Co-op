# Far Cry 1 Splitscreen Co-op: modern build for CryGame.dll (VS2022, 32-bit).
# The original VS2003 projects (Game01.sln) are left as they are.
cmake_minimum_required(VERSION 3.20)
project(FarCryCoop CXX C)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
  message(FATAL_ERROR "Build 32-bit: cmake -A Win32")
endif()

option(FC_LOCAL_COOP    "Build the local splitscreen co-op code" ON)
option(FC_LOCAL_COOP_QA "Build QA-only commands and logging"     OFF)

add_subdirectory(cmake/CryGame)
