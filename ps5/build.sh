#!/bin/bash
# ./build.sh        build the PS5 homebrew into build/homebrew/Coverline
# ./build.sh send <ps5-ip>   build, then start it on the console through elfldr
# ./build.sh release         build, then zip the game and its source into build/release
# ./build.sh test   build the same code against fake console libraries for this PC
set -euo pipefail
cd "$(dirname "$0")"
SRC=(render aim audio stage game platform_ps5)
FLAGS=(-std=c++17 -O2 -march=znver2 -fno-exceptions -fno-rtti -fno-threadsafe-statics -Wall -Wextra -Wno-missing-field-initializers)

build() { # out-dir compiler flags...
  local out=$1 cxx=$2; shift 2
  mkdir -p "$out"
  local jobs=()
  for f in "${SRC[@]}"; do "$cxx" "${FLAGS[@]}" "$@" -c "src/$f.cpp" -o "$out/$f.o" & jobs+=($!); done
  for j in "${jobs[@]}"; do wait "$j"; done
  "$cxx" -c src/font.S -o "$out/font.o"
}

if [[ ${1:-} == test ]]; then
  read -ra EXTRA <<<"${SANITIZE:+-fsanitize=$SANITIZE -g}"
  OUT=build/test${SANITIZE:+-sanitize}
  build "$OUT" g++ -DHOST_TEST "${EXTRA[@]}"
  g++ "${FLAGS[@]}" -DHOST_TEST "${EXTRA[@]}" test/fake_sce.cpp "$OUT"/*.o -lpthread -lm -o "$OUT/coverline-test"
  echo "$OUT/coverline-test"
  exit
fi

[[ -f .toolchain/env.sh ]] || ./setup.sh
source .toolchain/env.sh
CXX=$PS5_PAYLOAD_SDK/bin/prospero-clang++
VERSION=$(<dist/VERSION)
build build/ps5 "$CXX" -DVERSION="\"$VERSION\""
APP=build/homebrew/Coverline
mkdir -p "$APP/sce_sys"
"$CXX" -nostdlib++ build/ps5/*.o -lScePad -lSceVideoOut -lSceAudioOut -lSceUserService -lSceSystemService -o "$APP/eboot.elf"
"$PS5_PAYLOAD_SDK/bin/prospero-strip" "$APP/eboot.elf"
cp assets/icon0.png "$APP/sce_sys/icon0.png"
ls -l "$APP/eboot.elf"
if [[ ${1:-} == release ]]; then
  NAME=Coverline-PS5-$VERSION R=$PWD/build/release
  rm -rf "$R"
  mkdir -p "$R/game/homebrew/Coverline" "$R/source/$NAME-source/assets"
  cp -r "$APP"/{eboot.elf,sce_sys} dist/LICENSES.txt dist/GPL-3.0.txt "$R/game/homebrew/Coverline/"
  cp dist/INSTALL.txt "$R/game/"
  cp -r ../README.md "$R/source/$NAME-source/"
  cp -r ../assets/{fonts,icon.svg} "$R/source/$NAME-source/assets/"
  mkdir "$R/source/$NAME-source/ps5"
  cp -r build.sh setup.sh src test tools assets dist "$R/source/$NAME-source/ps5/"
  (cd "$R/game" && zip -qrX9 "$R/$NAME.zip" .)
  (cd "$R/source" && zip -qrX9 "$R/$NAME-source.zip" .)
  rm -r "$R/game" "$R/source"
  (cd "$R" && sha256sum -- *.zip >SHA256SUMS && ls -l)
fi
[[ ${1:-} == send ]] && cat "$APP/eboot.elf" >"/dev/tcp/$2/9021" && echo "sent to $2"
exit 0
