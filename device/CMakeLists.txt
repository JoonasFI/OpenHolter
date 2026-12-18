cmake_minimum_required(VERSION 3.16)
project(openholter_band C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED sdl2)
find_package(ZLIB REQUIRED)

# LVGL 9.5 with the simulator's lv_conf.h
set(LV_BUILD_CONF_DIR ${CMAKE_SOURCE_DIR}/sim CACHE PATH "" FORCE)
set(LV_CONF_BUILD_DISABLE_EXAMPLES ON CACHE BOOL "" FORCE)
set(LV_CONF_BUILD_DISABLE_DEMOS ON CACHE BOOL "" FORCE)
set(LV_CONF_BUILD_DISABLE_THORVG_INTERNAL ON CACHE BOOL "" FORCE)
add_subdirectory(third_party/lvgl EXCLUDE_FROM_ALL)
get_filename_component(SDL2_PARENT_INC "${SDL2_INCLUDE_DIRS}" DIRECTORY)
target_include_directories(lvgl PUBLIC ${SDL2_INCLUDE_DIRS} ${SDL2_PARENT_INC})
target_compile_definitions(lvgl PUBLIC LV_CONF_INCLUDE_SIMPLE)
target_include_directories(lvgl PUBLIC ${CMAKE_SOURCE_DIR}/sim)

# Portable core + UI (shared with the ESP-IDF firmware later)
add_library(holter_core STATIC
  core/pmd.c core/recorder.c core/session_store.c core/synth_h10.c core/app.c core/settings.c core/activity.c
  ui/ui.c ui/ui_theme.c ui/ui_live.c ui/ui_sheets.c ui/ui_lock.c ui/ui_list.c ui/ui_device.c ui/ui_scene.c
  ui/fonts/montserrat_medium_ttf.c)
target_include_directories(holter_core PUBLIC core ui)
target_link_libraries(holter_core PUBLIC lvgl ZLIB::ZLIB m)
target_compile_options(holter_core PRIVATE -Wall -Wextra -Wno-unused-parameter)

add_executable(holter_sim sim/main.c)
target_link_directories(holter_sim PRIVATE ${SDL2_LIBRARY_DIRS})
target_link_libraries(holter_sim PRIVATE holter_core ${SDL2_LIBRARIES})
if(APPLE)
  target_link_libraries(holter_sim PRIVATE "-framework CoreGraphics")   # --real-size
endif()
