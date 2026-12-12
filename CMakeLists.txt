# ESP32 Weather Station (ideaspark ESP32 0.96" OLED board)
cmake_minimum_required(VERSION 3.22)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# Firmware version (FR-10.4, sys, web page): the latest station tag v*.
# ESP-IDF's default, `git describe --tags`, takes the nearest tag of any kind,
# so a build after a frontend release reported e.g. "frontend-v1.1.0-dirty".
# Read when CMake configures the project, as ESP-IDF's default.
execute_process(COMMAND git describe --tags --match "v[0-9]*" --dirty
                WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}"
                OUTPUT_VARIABLE station_version OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(station_version)
    set(PROJECT_VER "${station_version}")
endif()
# Only build the components actually required by "main"
idf_build_set_property(MINIMAL_BUILD ON)
project(weather_station)
