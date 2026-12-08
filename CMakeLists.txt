cmake_minimum_required(VERSION 3.20)
project(ThirdPersonCameraEditor LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static C runtime: the .asi has no extra DLL dependencies.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# The ACO Mod Kit (shared code and libraries): the master copy next to this project on the developer's PC, else the
# copy in kit/ (GitHub; scripts/sync-kit.ps1 refreshes it).
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../ACO Mod Kit/kit.cmake")
    set(ACO_KIT "${CMAKE_CURRENT_SOURCE_DIR}/../ACO Mod Kit")
else()
    set(ACO_KIT "${CMAKE_CURRENT_SOURCE_DIR}/kit")
endif()
include("${ACO_KIT}/kit.cmake")

add_library(ThirdPersonCameraEditor SHARED
    src/main.cpp
    src/settings.cpp
    src/presetfiles.cpp
    src/fov.cpp
    src/camera.cpp)
aco_kit_use(ThirdPersonCameraEditor log sigscan startup overlay gameevents camdata camrecords gamesettings)
target_include_directories(ThirdPersonCameraEditor PRIVATE include)
target_compile_definitions(ThirdPersonCameraEditor PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
target_compile_options(ThirdPersonCameraEditor PRIVATE /W4 /utf-8)
set_target_properties(ThirdPersonCameraEditor PROPERTIES SUFFIX ".asi")
