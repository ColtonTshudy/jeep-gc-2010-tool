# ESP-IDF project boilerplate: these lines must stay in this order.
cmake_minimum_required(VERSION 3.22)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# Only build components that `main` (transitively) depends on. Add drivers you
# use (e.g. esp_driver_twai, esp_driver_gpio) to main/CMakeLists.txt REQUIRES.
idf_build_set_property(MINIMAL_BUILD ON)
project(jeep_gc_tool)
