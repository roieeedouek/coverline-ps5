#!/bin/bash
# ./build.sh        build the PS5 homebrew into build/homebrew/Coverline
# ./build.sh install <ps5-ip>  build, then install the app on the console through elfldr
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
# The same game as an installable app: what ShadowMount puts on the home screen.
TITLE=PPSA97119 N=app/native H=build/host
mkdir -p "$H"
(cd "$N" && [[ ../../$H/tool -nt native_app_builder.cpp ]] || g++ -std=c++20 -O2 native_app_builder.cpp self_container.cpp elf_object.cpp sce_module_writer.cpp -lz -o ../../$H/tool)
[[ $H/libc-builder -nt $N/libc_builder.cpp ]] || g++ -std=c++20 -O2 "$N/libc_builder.cpp" -o "$H/libc-builder"
"$H/libc-builder" "$N/runtime/api-surface.txt" "$N/runtime/imports.txt" "$H/libc.elf" >/dev/null
echo "8ee6e124993e1af26420cb455890fd002f5d6c7e78883c860ce45734e7d002bb  $H/libc.elf" | sha256sum -c --quiet
build build/app "$CXX" -DPS5_APP -DVERSION="\"$VERSION\"" -ffunction-sections -fdata-sections
"$CXX" -std=c++20 -O2 -fno-exceptions -fno-rtti -c "$N/app_crt.cpp" -o build/app/app_crt.o
"$PS5_PAYLOAD_SDK/bin/prospero-lld" -T "$N/ps5-pie.ld" --eh-frame-hdr --version-script "$N/app-symbols.map" --exclude-libs=ALL \
  -e _start -o "$H/pie.elf" build/app/*.o --as-needed "$PS5_PAYLOAD_SDK"/target/lib/*.so
"$H/tool" link --in "$H/pie.elf" --out "$H/eboot.elf" --stub-dir "$PS5_PAYLOAD_SDK/target/lib" \
  --module-sdk 0x02000009 --companion-sdk 0x08050001 --file-name eboot.elf
SM=build/shadowmount/$TITLE
mkdir -p "$SM/sce_sys" "$SM/sce_module"
"$H/tool" self --sign --in "$H/eboot.elf" --out "$SM/eboot.bin" --magic 0x1D3D154F
"$H/tool" self --sign --in "$H/libc.elf" --out "$SM/sce_module/libc.prx"
"$H/tool" self --inspect --file "$SM/eboot.bin"
cp app/param.json assets/icon0.png "$SM/sce_sys/"
"$PS5_PAYLOAD_SDK/bin/prospero-clang" -O2 -Wall -DTITLE="\"$TITLE\"" -DAPP="\"$SM\"" app/installer.c -o build/install.elf
if [[ ${1:-} == install ]]; then
  exec 3<>"/dev/tcp/$2/9021"
  cat build/install.elf >&3
  timeout 30 cat <&3 || true
fi

if [[ ${1:-} == release ]]; then
  NAME=Coverline-PS5-$VERSION R=$PWD/build/release
  rm -rf "$R"
  mkdir -p "$R/game/homebrew/Coverline" "$R/source/$NAME-source/assets"
  cp -r "$APP"/{eboot.elf,sce_sys} dist/LICENSES.txt dist/GPL-3.0.txt "$R/game/homebrew/Coverline/"
  cp -r "$SM" "$R/game/homebrew/"
  cp dist/LICENSES.txt dist/GPL-3.0.txt "$R/game/homebrew/$TITLE/"
  cp dist/INSTALL.txt "$R/game/"
  cp -r ../README.md "$R/source/$NAME-source/"
  cp -r ../assets/{fonts,icon.svg} "$R/source/$NAME-source/assets/"
  mkdir "$R/source/$NAME-source/ps5"
  cp -r build.sh setup.sh src app test tools assets dist "$R/source/$NAME-source/ps5/"
  (cd "$R/game" && zip -qrX9 "$R/$NAME.zip" .)
  (cd "$R/source" && zip -qrX9 "$R/$NAME-source.zip" .)
  rm -r "$R/game" "$R/source"
  (cd "$R" && sha256sum -- *.zip >SHA256SUMS && ls -l)
fi
[[ ${1:-} == send ]] && cat "$APP/eboot.elf" >"/dev/tcp/$2/9021" && echo "sent to $2"
exit 0
