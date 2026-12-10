cmake_minimum_required(VERSION 3.22)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(guition_boards_test)
spiffs_create_partition_image(audio assets/audio FLASH_IN_PROJECT)
