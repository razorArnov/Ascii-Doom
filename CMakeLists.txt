cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
add_compile_options(-fdiagnostics-color=always -Wno-attributes)
project(esp32_ascii_doom)

esptool_py_flash_to_partition(flash "wad" "${CMAKE_CURRENT_SOURCE_DIR}/doom1.wad")
