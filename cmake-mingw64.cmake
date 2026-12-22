# SPDX-License-Identifier: GPL-3.0-or-later
# Кросс-компіляція під Windows x64 з Linux за допомогою MinGW-w64:
#   cmake -S . -B build-win -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake-mingw64.cmake \
#         -DCMAKE_PREFIX_PATH="<ffmpeg>;<sdl2>" 
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_C_COMPILER x86_64-w64-mingw32-gcc)
set(CMAKE_RC_COMPILER x86_64-w64-mingw32-windres)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# Якщо є Wine, ctest запускає тести через нього (кросс-збірка на Linux)
find_program(WSOSD_WINE NAMES wine64 wine PATHS /usr/lib/wine /usr/bin)
if(WSOSD_WINE)
  set(CMAKE_CROSSCOMPILING_EMULATOR ${WSOSD_WINE})
endif()
