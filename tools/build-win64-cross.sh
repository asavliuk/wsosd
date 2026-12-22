#!/usr/bin/env bash
# Збирає готовий до запуску пакет для Windows x64 на Linux (кросс-компілятор MinGW-w64).
# Завантажує FFmpeg (BtbN gpl-shared) у DEPS_DIR.
#
#   sudo apt install gcc-mingw-w64-x86-64 cmake ninja-build pkg-config unzip curl
#   tools/build-win64-cross.sh [OUT_DIR]
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="${1:-$ROOT/dist/wsosd-win64}"
DEPS="${DEPS_DIR:-$ROOT/build-deps-win64}"
FF_URL="${FF_URL:-https://github.com/BtbN/FFmpeg-Builds/releases/download/latest/ffmpeg-master-latest-win64-gpl-shared.zip}"

mkdir -p "$DEPS"
if [ ! -d "$DEPS/ffmpeg" ]; then
  curl -fSL -o "$DEPS/ff.zip" "$FF_URL"
  mkdir -p "$DEPS/ff-tmp" && unzip -q "$DEPS/ff.zip" -d "$DEPS/ff-tmp"
  mv "$DEPS"/ff-tmp/* "$DEPS/ffmpeg" && rmdir "$DEPS/ff-tmp"
fi
FF="$DEPS/ffmpeg"
sed -i "s|^prefix=.*|prefix=$FF|" "$FF"/lib/pkgconfig/*.pc

PKG_CONFIG_LIBDIR="$FF/lib/pkgconfig" \
cmake -S "$ROOT" -B "$ROOT/build-win" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE="$ROOT/cmake-mingw64.cmake" \
  -DCMAKE_FIND_ROOT_PATH="$FF" \
  -DCMAKE_EXE_LINKER_FLAGS="-static-libgcc"
cmake --build "$ROOT/build-win"

# Макет пакета: зверху лише запускач і README, усе інше — у службовій папці app\
rm -rf "$OUT" && mkdir -p "$OUT/app"
APP="$OUT/app"
x86_64-w64-mingw32-strip -o "$OUT/UA_OSD.exe" "$ROOT/build-win/UA_OSD.exe"
for e in wsosd wsosd-gui; do x86_64-w64-mingw32-strip -o "$APP/$e.exe" "$ROOT/build-win/$e.exe"; done
[ -f "$ROOT/build-win/wsosd_tests.exe" ] && x86_64-w64-mingw32-strip -o "$APP/wsosd_tests.exe" "$ROOT/build-win/wsosd_tests.exe"
# копіюємо лише ті DLL FFmpeg, які справді потрібні (за таблицями імпорту)
need=$(for f in "$APP"/*.exe; do x86_64-w64-mingw32-objdump -p "$f" | awk '/DLL Name/{print $3}'; done)
while :; do
  added=0
  for d in $need; do
    if [ -f "$FF/bin/$d" ] && [ ! -f "$APP/$d" ]; then cp "$FF/bin/$d" "$APP/"; added=1; fi
  done
  [ $added = 0 ] && break
  need=$(for f in "$APP"/*.dll; do x86_64-w64-mingw32-objdump -p "$f" | awk '/DLL Name/{print $3}'; done)
done
cp "$FF/LICENSE.txt" "$APP/FFMPEG-LICENSE.txt"
cp "$ROOT/packaging/README.txt" "$OUT/README.txt"
mkdir -p "$APP/guide" && cp "$ROOT/docs/guide/index.html" "$APP/guide/index.html"   # інструкція (F1)
cp "$ROOT/packaging/FONTS-LICENSE.txt" "$ROOT/packaging/self-test.bat" "$APP/"
cp "$ROOT/LICENSE" "$APP/LICENSE.txt"                # ліцензія UA_OSD (GPL-3.0)
cp "$ROOT/THIRD_PARTY.md" "$APP/THIRD_PARTY.txt"     # перелік сторонніх компонентів
# тестовий набір (кліп, .osd, .srt, шрифт) — якщо задано TESTKIT_DIR
if [ -n "${TESTKIT_DIR:-}" ] && [ -d "$TESTKIT_DIR" ]; then cp -r "$TESTKIT_DIR" "$APP/test-kit"; fi
echo "готово: $OUT"
ls -la "$OUT" "$APP"
