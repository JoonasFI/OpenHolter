# OpenHolter band firmware for the Waveshare ESP32-S3-Touch-AMOLED-1.75C.
# The same core/ and ui/ as the simulator; only the platform layer (main/) differs.
#   . ~/esp/esp-idf-v5.5/export.sh && idf.py -C firmware build flash monitor
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(openholter_band)
