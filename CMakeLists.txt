# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.16)
project(wsosd VERSION 0.4.21 LANGUAGES C)

# wsosd — програма лише для Windows x64.
# Збирати: MSYS2 (UCRT64), Visual Studio (MSVC) або кросс-компілятором MinGW із Linux
# (tools/build-win64-cross.sh, cmake-mingw64.cmake).
option(WSOSD_BUILD_TESTS "Збирати юніт-тести" ON)
set(FFMPEG_ROOT "" CACHE PATH "Папка FFmpeg (include/, lib/) для MSVC, якщо немає pkg-config")

if(NOT WIN32)
  message(FATAL_ERROR
    "wsosd — програма лише для Windows.\n"
    "Збирайте в MSYS2/Visual Studio або кросс-компілятором: tools/build-win64-cross.sh")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# ---------------------------------------------------------------- FFmpeg
# 1) pkg-config (MSYS2, кросс-збірка)
# 2) FFMPEG_ROOT — розпакована збірка FFmpeg (наприклад BtbN *-shared) для MSVC
find_package(PkgConfig QUIET)
if(PKG_CONFIG_FOUND)
  pkg_check_modules(LIBAV IMPORTED_TARGET libavformat libavcodec libavutil libswscale libswresample)
endif()
add_library(wsosd_ffmpeg INTERFACE)
if(LIBAV_FOUND)
  target_link_libraries(wsosd_ffmpeg INTERFACE PkgConfig::LIBAV)
elseif(FFMPEG_ROOT)
  target_include_directories(wsosd_ffmpeg INTERFACE "${FFMPEG_ROOT}/include")
  foreach(lib avformat avcodec avutil swscale swresample)
    find_library(FF_${lib} NAMES ${lib} PATHS "${FFMPEG_ROOT}/lib" NO_DEFAULT_PATH REQUIRED)
    target_link_libraries(wsosd_ffmpeg INTERFACE ${FF_${lib}})
  endforeach()
else()
  message(FATAL_ERROR "FFmpeg не знайдено: потрібен pkg-config (MSYS2) або -DFFMPEG_ROOT=<папка FFmpeg>")
endif()

# ---------------------------------------------------------------- попередження / оптимізація
if(MSVC)
  add_compile_options(/W3 /utf-8)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
  add_compile_options(-Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
endif()
# Windows 10+, Unicode-версії API
add_compile_definitions(_WIN32_WINNT=0x0A00 WINVER=0x0A00 UNICODE _UNICODE)

# ---------------------------------------------------------------- бібліотека-ядро
set(CORE_SOURCES
  core/src/osd_file.c
  core/src/srt_file.c
  core/src/font.c
  core/src/overlay.c
  core/src/draw.c
  core/src/settings.c
  core/src/encoders.c
  core/src/media.c
  core/src/render.c
  core/src/preview.c
  core/src/batch.c
  core/src/bench.c
  core/src/flight_info.c
  core/src/platform.c
  core/src/logo.c
  core/src/join.c
  core/src/unzip.c
  ${CMAKE_CURRENT_BINARY_DIR}/builtin_fonts.c)

# вбудовані шрифти OSD: PNG -> C-масиви
file(GLOB WSOSD_BUILTIN_FONTS "${CMAKE_CURRENT_SOURCE_DIR}/fonts/builtin/*.png")
add_custom_command(
  OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/builtin_fonts.c
  COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/fonts/builtin
          -DOUT=${CMAKE_CURRENT_BINARY_DIR}/builtin_fonts.c -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_fonts.cmake
  DEPENDS ${WSOSD_BUILTIN_FONTS} ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_fonts.cmake
  COMMENT "Вбудовую шрифти OSD")
add_library(wsosd_core STATIC ${CORE_SOURCES})
target_include_directories(wsosd_core PUBLIC core/include PRIVATE core/src third_party)
target_link_libraries(wsosd_core PUBLIC wsosd_ffmpeg)
target_link_libraries(wsosd_core PUBLIC kernel32)
# stb_image — сторонній заголовок; його попередження в нашу збірку не пускаємо
set_source_files_properties(core/src/font.c PROPERTIES COMPILE_OPTIONS
  "$<$<NOT:$<C_COMPILER_ID:MSVC>>:-Wno-sign-compare;-Wno-unused-function;-Wno-maybe-uninitialized>")

# ---------------------------------------------------------------- консольна програма
add_executable(wsosd cli/main.c)
target_link_libraries(wsosd PRIVATE wsosd_core shell32)
install(TARGETS wsosd RUNTIME DESTINATION .)

# ---------------------------------------------------------------- графічний інтерфейс (Win32)
enable_language(RC)
add_executable(wsosd-gui WIN32
  gui/win_main.c gui/win_settings.c gui/win_preview.c gui/win_util.c gui/win_theme.c gui/win_queue.c gui/win_trim.c gui/win_setwnd.c gui/win_update.c gui/i18n.c gui/wsosd.rc)
target_include_directories(wsosd-gui PRIVATE gui core/src)
target_link_libraries(wsosd-gui PRIVATE wsosd_core
  comctl32 comdlg32 shell32 ole32 uuid gdi32 user32 uxtheme advapi32 msimg32 winhttp)
if(MINGW)
  target_link_options(wsosd-gui PRIVATE -municode)   # точка входу wWinMain
endif()
install(TARGETS wsosd-gui RUNTIME DESTINATION .)

# запускач у корені пакета (сама програма лежить у службовій папці app\)
add_executable(wsosd-launcher WIN32 launcher/launcher.c launcher/launcher.rc)
set_target_properties(wsosd-launcher PROPERTIES OUTPUT_NAME "UA_OSD")
target_link_libraries(wsosd-launcher PRIVATE user32 kernel32)
if(MINGW)
  target_link_options(wsosd-launcher PRIVATE -municode -static-libgcc)
endif()

# ---------------------------------------------------------------- тести
if(WSOSD_BUILD_TESTS)
  enable_testing()
  add_executable(wsosd_tests tests/test_core.c)
  target_include_directories(wsosd_tests PRIVATE core/src)
  target_link_libraries(wsosd_tests PRIVATE wsosd_core)
  add_test(NAME core COMMAND wsosd_tests ${CMAKE_CURRENT_BINARY_DIR})
endif()
