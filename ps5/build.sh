#!/bin/bash
# ./build.sh                    build the PS5 app into build/PPSA97119
# ./build.sh install <ps5-ip>   build, then install it on the console through elfldr
# ./build.sh test               build the same code against fake console libraries for this PC
# ./build.sh assets             make the models, textures, sounds and baked light (needs setup.sh --art)
# ./build.sh release            build, then zip the app and its source into build/release
# TOUR=1 builds a fly-through of the areas instead of the game, to try the graphics.
set -euo pipefail
cd "$(dirname "$0")"
TITLE=PPSA97119 VERSION=$(<dist/VERSION) VK=$PWD/.toolchain/vk
SRC=(render aim audio stage platform_ps5)
if [[ -n ${TOUR:-} ]]; then SRC+=(../test/tour); else SRC+=(actor track game); fi
BEAR=.toolchain/bear/bearssl-0.6
FLAGS=(-std=c++17 -O2 -march=znver2 -fno-exceptions -fno-rtti -fno-threadsafe-statics -Wall -Wextra -Wno-missing-field-initializers -DVERSION="\"$VERSION\"")

# ---- pieces every build needs
shaders() {
  mkdir -p build/spv
  local f o jobs=()
  for f in src/shaders/*.{vert,frag,comp}; do
    o=build/spv/$(basename "$f").spv
    [[ $o -nt $f && $o -nt src/shaders/common.glsl ]] && continue
    (LD_LIBRARY_PATH=$VK/host/usr/lib/x86_64-linux-gnu "$VK/bin/glslangValidator" -V --quiet --target-env vulkan1.3 "$f" -o "$o") & jobs+=($!)
  done
  for f in "${jobs[@]}"; do wait "$f"; done
}
compile() { # out-dir cc cxx flags...
  local out=$1 cc=$2 cxx=$3 f o jobs=(); shift 3
  mkdir -p "$out/bear"
  local newest; newest=$(ls -t src/*.h test/*.h build.sh | head -1) # unchanged files keep their objects
  for f in "${SRC[@]}"; do
    o=$out/$(basename "$f").o
    [[ $o -nt src/$f.cpp && $o -nt $newest ]] && continue
    $cxx "${FLAGS[@]}" -I"$BEAR/inc" "$@" -c "src/$f.cpp" -o "$o" & jobs+=($!)
  done
  $cxx "$@" -c src/shaders.S -o "$out/shaders.o" & jobs+=($!)
  for f in "${jobs[@]}"; do wait "$f"; done
  [[ -n ${TOUR:-} ]] && return
  $cc -O2 "$@" -w -c src/vendor/qrcodegen.c -o "$out/qrcodegen.o"
  if [[ ! -f $out/bear/done ]]; then
    find "$BEAR/src" -name '*.c' -print0 | xargs -0 -P 12 -n 12 sh -c 'cc=$1; o=$2; shift 2; for f; do $cc -O2 -I"$BEAR/src" -I"$BEAR/inc" -w -c "$f" -o "$o/$(basename "$f" .c).o" || exit 1; done' _ "$cc" "$out/bear"
    touch "$out/bear/done"
  fi
}
phone_page() { # what the phone downloads from the console
  mkdir -p "$1"
  cp web/index.html .toolchain/web/package/vision_bundle.mjs .toolchain/web/package/wasm/vision_wasm_internal.{js,wasm} .toolchain/web/pose_landmarker_lite.task "$1/"
  cp .toolchain/web/package/LICENSE "$1/LICENSE-MediaPipe.txt"
}
export BEAR
shaders

if [[ ${1:-} == assets ]]; then
  [[ -x .toolchain/art/texc ]] || g++ -O2 -march=native -std=c++17 art/texc.cpp art/bc/bc7enc.cpp -lpthread -o .toolchain/art/texc
  (cd .toolchain/art && ../blender/bin/python ../../art/models.py)
  .toolchain/py/bin/python art/pack.py
  g++ "${FLAGS[@]}" -DHOST_TEST -fopenmp -I"$VK/PS5_Mesa/include" test/viewer.cpp src/{render,stage,actor,aim}.cpp src/shaders.S -ldl -lpthread -o build/viewer
  build/viewer bake build/coverline.gi
  exit
fi
if [[ ${1:-} == test ]]; then
  read -ra EXTRA <<<"${SANITIZE:+-fsanitize=$SANITIZE -g}"
  OUT=build/test${SANITIZE:+-sanitize}${TOUR:+-tour}
  compile "$OUT" gcc g++ -DHOST_TEST -I"$VK/PS5_Mesa/include" "${EXTRA[@]}"
  [[ -n ${TOUR:-} ]] && LIBS=() || LIBS=("$OUT"/bear/*.o)
  g++ "${FLAGS[@]}" -DHOST_TEST "${EXTRA[@]}" test/fake_sce.cpp "$OUT"/*.o "${LIBS[@]}" -ldl -lpthread -lm -o "$OUT/coverline-test"
  phone_page build/web
  echo "$OUT/coverline-test"
  exit
fi

# ---- the PS5 app: our code plus Mesa's RADV driver, linked the way PS5_Vulkan links its titles
V=$VK/PS5_Vulkan N=$V/tooling/native OUT=build/ps5${TOUR:+-tour} L=build/link
SDK=$V/.deps/native/ps5-payload-sdk TOOL=$V/build/host/ps5-native-tool
export PS5_PAYLOAD_SDK=$SDK PS5_CLANG=$VK/bin/clang-18 LD_LIBRARY_PATH=$VK/host/usr/lib/x86_64-linux-gnu:$VK/host/usr/lib/llvm-18/lib PATH=$VK/bin:$PATH
[[ -x $PS5_CLANG ]] || PS5_CLANG=$(command -v clang-18 || command -v clang)
CC="sh $V/tooling/prospero-clang18"
CC_PAYLOAD=.toolchain/ps5-payload-sdk/bin/prospero-clang
mkdir -p "$L"
compile "$OUT" "$CC" "$CC" -DPS5_APP -ffunction-sections -fdata-sections -I"$VK/PS5_Mesa/include"
$CC -std=c++20 -O2 -fno-exceptions -fno-rtti -c "$N/app_crt.cpp" -o "$L/crt.o"
for s in "libSceAgc agc_canary_link_stub" "libSceAgcDriver agc_driver_canary_link_stub"; do
  read -r lib src <<<"$s"
  $CC -std=c11 -O2 -fPIC -c "$V/vendor/ps5/sdk/stubs/$src.c" -o "$L/$lib.o"
  "$SDK/bin/prospero-lld" --shared -soname "$lib.prx" -o "$L/$lib.so" "$L/$lib.o"
done
source "$V/tools/radv-link.sh"
radv_link_recipe "$V" "$SDK" "$V/.deps/native/radv-release/lib/libvulkan_radeon.ps5.a"
[[ -n ${TOUR:-} ]] && LIBS=() || LIBS=("$OUT"/bear/*.o)
"$SDK/bin/prospero-lld" "${radv_linker_script[@]}" --eh-frame-hdr "${radv_link_flags[@]}" --version-script "$N/app-symbols.map" --exclude-libs=ALL --no-dynamic-linker --version-script <(echo "{ local: __wrap_*; };") --wrap=mkstemp --wrap=readlink \
  -e _start -o "$L/pie.elf" "$L/crt.o" "$OUT"/*.o "${LIBS[@]}" "$L/libSceAgc.so" "$L/libSceAgcDriver.so" "${radv_link_inputs[@]}" --as-needed "$SDK"/target/lib/*.so
# Imports that only modules an app never loads would provide are null at run time.
[[ -s $L/exports.txt ]] || for f in "$SDK"/target/lib/*.so "$L"/libSceAgc{,Driver}.so; do
  case ${f##*/} in libkernel_sys.so | libScePosixForWebKit.so) continue ;; esac
  "$SDK/bin/llvm-nm" -D --defined-only "$f" 2>/dev/null | awk '{ print $NF }'
done | sort -u >"$L/exports.txt"
missing=$(comm -23 <("$SDK/bin/llvm-nm" -D --undefined-only "$L/pie.elf" | awk '$1 == "U" { sub(/@.*/, "", $2); print $2 }' | sort -u) "$L/exports.txt")
[[ -z $missing ]] || { echo "these functions don't exist in an app: ${missing//$'\n'/ }" >&2; exit 1; }
"$TOOL" link --in "$L/pie.elf" --out "$L/eboot.elf" --stub-dir "$SDK/target/lib" --stub "$L/libSceAgc.so" --stub "$L/libSceAgcDriver.so" \
  --module-sdk 0x02000009 --companion-sdk 0x08050001 --file-name eboot.elf
APP=build/$TITLE
mkdir -p "$APP/sce_sys" "$APP/sce_module"
"$TOOL" self --sign --in "$L/eboot.elf" --out "$APP/eboot.bin" --magic 0x1D3D154F
"$TOOL" self --inspect --file "$APP/eboot.bin" >/dev/null
cp "$V/runtime/libc.prx" "$APP/sce_module/"
cp app/param.json assets/icon0.png "$APP/sce_sys/"
ln -f build/coverline.pak build/coverline.gi "$APP/"
if [[ -z ${TOUR:-} ]]; then phone_page "$APP/web"; fi
ls -lL "$APP"
(source .toolchain/env.sh && "$CC_PAYLOAD" -O2 -Wall -DTITLE="\"$TITLE\"" app/installer.c -o build/install.elf)

if [[ ${1:-} == install ]]; then
  # The payload opens a port on the console; the files follow through it.
  exec 3<>"/dev/tcp/$2/9021"
  cat build/install.elf >&3
  python3 -I app/send.py "$2" "$APP" & sender=$!
  timeout 600 cat <&3 || true
  wait "$sender"
fi

if [[ ${1:-} == release ]]; then
  NAME=Coverline-PS5-$VERSION R=$PWD/build/release G=$PWD/build/release/game S=$PWD/build/release/source/Coverline-PS5-$VERSION-source
  rm -rf "$R"
  mkdir -p "$G/homebrew" "$S/ps5" "$S/assets"
  cp -rl "$APP" "$G/homebrew/"
  cp dist/LICENSES.txt dist/GPL-3.0.txt "$G/homebrew/$TITLE/"
  cp dist/INSTALL.txt "$G/"
  cp ../README.md "$S/"
  cp -r ../assets/{fonts,icon.svg} "$S/assets/"
  cp -r build.sh setup.sh src app art test web assets dist "$S/ps5/"
  (cd "$G" && zip -qrX6 "$R/$NAME.zip" .) & zipped=$!
  (cd "$R/source" && zip -qrX9 "$R/$NAME-source.zip" .)
  wait "$zipped"
  rm -r "$G" "$R/source"
  (cd "$R" && sha256sum -- *.zip >SHA256SUMS && ls -l)
fi
