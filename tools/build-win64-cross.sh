#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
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
# ліцензії — усі в app\licenses (кнопка «Ліцензії…» у вкладці «Програма»)
rm -rf "$APP/licenses" "$APP/FFMPEG-LICENSE.txt" "$APP/FONTS-LICENSE.txt" "$APP/LICENSE.txt" "$APP/THIRD_PARTY.txt"
mkdir -p "$APP/licenses"
cp "$ROOT/LICENSE" "$APP/licenses/UA_OSD-GPL-3.0.txt"
cp "$ROOT/LICENSE" "$OUT/LICENSE.txt"
cp "$ROOT/THIRD_PARTY.md" "$APP/licenses/THIRD_PARTY.txt"
cp "$ROOT/packaging/FONTS-LICENSE.txt" "$APP/licenses/fonts-msp-osd.txt"
cp "$ROOT"/licenses/*.txt "$APP/licenses/"
cp "$FF/LICENSE.txt" "$APP/licenses/FFmpeg-LICENSE.txt"
FFS=$(strings -a "$FF"/bin/avutil-*.dll); FFVER=$(grep -m1 -oE 'N-[0-9]+-g[0-9a-f]+(-[0-9]+)?' <<<"$FFS" || true)
FFS=$(strings -a "$FF"/bin/avcodec-*.dll); FFCFG=$(grep -m1 -- '--enable-gpl' <<<"$FFS" || true)
FFC=${FFVER#*-g}; FFC=${FFC%%-*}; [ -n "$FFVER" ] || { FFVER=невідома; FFC=невідомий; }
{
  echo "FFmpeg у цьому пакеті / FFmpeg in this package"
  echo
  echo "Версія / version: $FFVER (збірка BtbN FFmpeg-Builds, win64 gpl-shared)"
  echo "Ліцензія / license: GNU GPL v3 (збірка з --enable-gpl --enable-version3), див. FFmpeg-LICENSE.txt"
  echo
  echo "Вихідний код / source code:"
  echo "  FFmpeg:  https://git.ffmpeg.org/ffmpeg.git  (коміт / commit: $FFC)"
  echo "  Скрипти збірки й сторонні бібліотеки / build scripts and bundled libraries:"
  echo "           https://github.com/BtbN/FFmpeg-Builds"
  echo "  Якщо посилання стануть недоступні — напишіть автору UA_OSD через"
  echo "  https://github.com/asavliuk/wsosd/issues, і вихідний код буде надано."
  echo
  echo "Конфігурація / configuration:"
  echo "  $FFCFG"
} > "$APP/licenses/FFmpeg-SOURCE.txt"
cp "$ROOT/packaging/README.txt" "$OUT/README.txt"
mkdir -p "$APP/guide" && cp "$ROOT/docs/guide/index.html" "$APP/guide/index.html"   # інструкція (F1)
cp "$ROOT/packaging/self-test.bat" "$APP/"
# тестовий набір (кліп, .osd, .srt, шрифт) — якщо задано TESTKIT_DIR
if [ -n "${TESTKIT_DIR:-}" ] && [ -d "$TESTKIT_DIR" ]; then cp -r "$TESTKIT_DIR" "$APP/test-kit"; fi
echo "готово: $OUT"
ls -la "$OUT" "$APP"
