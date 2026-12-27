#!/usr/bin/env bash
# Fetches everything needed to build for PS5 into ps5/.toolchain. No root needed.
# Uses an installed LLVM 15+ if there is one, else unpacks Ubuntu/Debian's packages locally.
set -euo pipefail
cd "$(dirname "$0")"
SDK_VERSION=v0.50
SDK_SHA256=2993a69e52fea04a32bf1753318fc60b3f918ab635bdf946870e7d1849557bb2
T="$PWD/.toolchain"
mkdir -p "$T"

if [ ! -d "$T/ps5-payload-sdk" ]; then
  echo "Downloading ps5-payload-sdk $SDK_VERSION"
  curl -fsSL "https://github.com/ps5-payload-dev/sdk/releases/download/$SDK_VERSION/ps5-payload-sdk.zip" -o "$T/sdk.zip"
  echo "$SDK_SHA256  $T/sdk.zip" | sha256sum -c -
  unzip -q "$T/sdk.zip" -d "$T"
  rm "$T/sdk.zip"
fi

LLVM_CONFIG=""
for v in 20 19 18 17 16 15; do
  if command -v "llvm-config-$v" >/dev/null && [ -x "$("llvm-config-$v" --bindir)/clang" ] && [ -x "$("llvm-config-$v" --bindir)/ld.lld" ]; then
    LLVM_CONFIG="$(command -v "llvm-config-$v")"; break
  fi
done
LIBS=""
if [ -z "$LLVM_CONFIG" ]; then
  if [ ! -x "$T/llvm/usr/lib/llvm-18/bin/clang" ]; then
    echo "Unpacking clang/lld 18 locally"
    mkdir -p "$T/debs" "$T/llvm"
    (cd "$T/debs" && apt-get download clang-18 lld-18 llvm-18 llvm-18-linker-tools libclang-cpp18 libclang-common-18-dev libllvm18 libclang1-18)
    for d in "$T"/debs/*.deb; do dpkg-deb -x "$d" "$T/llvm"; done
    rm -r "$T/debs"
  fi
  LLVM_CONFIG="$T/llvm/usr/lib/llvm-18/bin/llvm-config"
  LIBS="$T/llvm/usr/lib/x86_64-linux-gnu:$T/llvm/usr/lib/llvm-18/lib"
fi
{
  printf 'export PS5_PAYLOAD_SDK=%q\n' "$T/ps5-payload-sdk"
  printf 'export LLVM_CONFIG=%q\n' "$LLVM_CONFIG"
  if [ -n "$LIBS" ]; then printf 'export LD_LIBRARY_PATH=%q\n' "$LIBS"; fi
} > "$T/env.sh"
echo "Toolchain ready"

# ---- the GPU driver (Mesa RADV, ported to PS5) and what it needs. Ubuntu 24.04 packages are unpacked, not installed.
V="$T/vk"
mkdir -p "$V/debs" "$V/host" "$V/bin"
at() { # folder, commit
  [ -d "$V/$1/.git" ] || { git init -q "$V/$1"; git -C "$V/$1" remote add origin "https://github.com/mihawk-99/$1.git"; }
  [ "$(git -C "$V/$1" rev-parse -q --verify HEAD || true)" = "$2" ] || { git -C "$V/$1" fetch -q --depth 1 origin "$2"; git -C "$V/$1" checkout -q FETCH_HEAD; }
}
at PS5_Vulkan 7f492b4c6f67a4e8c8c67a4272cfeef22abea9cc
at PS5_Mesa 1ba9874f478657ccf6da72ce55f0260164cc0bd0
at PS5_PayloadSDK b83202be73e930050e00de0f1b4d9ec46c0391bf
[ -x "$T/py/bin/python" ] || python3 -m venv "$T/py"
"$T/py/bin/pip" -q install meson ninja mako numpy scipy pillow packaging pyyaml fonttools brotli soundfile py7zr uv
if [ ! -x "$V/bin/glslangValidator" ]; then
  (cd "$V/debs" && apt-get download clang-18 lld-18 llvm-18 llvm-18-linker-tools libclang-cpp18 libclang-cpp18-dev libllvm18 libclang1-18 llvm-18-dev libclang-18-dev \
    libclang-common-18-dev libclc-18 libclc-18-dev llvm-spirv-18 libllvmspirvlib-18-dev libllvmspirvlib18.1 spirv-tools glslang-tools libclang-rt-18-dev libffi-dev libxml2-dev \
    zlib1g-dev libzstd-dev libtinfo6 libncurses-dev libedit-dev libdrm-dev libdrm2 vulkan-tools vulkan-validationlayers libvulkan-dev libvulkan1 libelf-dev libudev-dev)
  for d in "$V"/debs/*.deb; do dpkg-deb -x "$d" "$V/host"; done
  grep -rlE '^(prefix|exec_prefix|libdir|includedir|libexecdir)=/usr' "$V/host" --include='*.pc' | xargs sed -i -E "s#=/usr#=$V/host/usr#"
  for f in "$V"/host/usr/lib/llvm-18/bin/*; do ln -sf "$f" "$V/bin/"; done
  for t in glslang spirv-as spirv-val spirv-opt spirv-link spirv-dis llvm-spirv-18 glslangValidator; do ln -sf "$V/host/usr/bin/$t" "$V/bin/"; done
  ln -sf llvm-spirv-18 "$V/bin/llvm-spirv"
  ln -sf "$T/py/bin/meson" "$T/py/bin/ninja" "$V/bin/"
fi
cat > "$V/env.sh" <<X
V=$V
export PATH="\$V/bin:$T/py/bin:\$PATH"
export LD_LIBRARY_PATH="\$V/host/usr/lib/x86_64-linux-gnu:\$V/host/usr/lib/llvm-18/lib"
export PKG_CONFIG_PATH="\$V/host/usr/lib/x86_64-linux-gnu/pkgconfig:\$V/host/usr/lib/pkgconfig:\$V/host/usr/share/pkgconfig"
export LLVM_CONFIG="\$V/host/usr/lib/llvm-18/bin/llvm-config"
export CPATH="\$V/host/usr/include:\$V/host/usr/include/x86_64-linux-gnu" LIBRARY_PATH="\$V/host/usr/lib/x86_64-linux-gnu"
X
if [ ! -f "$V/PS5_Vulkan/.deps/native/radv-release/lib/libvulkan_radeon.ps5.a" ]; then
  echo "Building the GPU driver"
  (. "$V/env.sh"; cd "$V/PS5_Vulkan"; env -u CPATH -u LIBRARY_PATH bash tools/setup-native-dependencies.sh; bash tools/build-radv.sh release)
fi

# ---- the phone page's body tracking, and TLS for the page
mkdir -p "$T/web" "$T/bear"
if [ ! -f "$T/web/package/vision_bundle.mjs" ]; then
  curl -fsSL https://registry.npmjs.org/@mediapipe/tasks-vision/-/tasks-vision-1.5.0.tgz | tar xz -C "$T/web"
  curl -fsSL https://storage.googleapis.com/mediapipe-models/pose_landmarker/pose_landmarker_lite/float16/1/pose_landmarker_lite.task -o "$T/web/pose_landmarker_lite.task"
fi
[ -d "$T/bear/bearssl-0.6" ] || curl -fsSL https://bearssl.org/bearssl-0.6.tar.gz | tar xz -C "$T/bear"

# ---- the art. The game's data file is not in the source; this makes it again (./build.sh assets).
if [ "${1:-}" = --art ]; then
  [ -x "$T/blender/bin/python" ] || { "$T/py/bin/uv" venv -q --python 3.13 "$T/blender"
    "$T/py/bin/uv" pip install -q --python "$T/blender/bin/python" --index-url https://pypi.org/simple --extra-index-url https://download.blender.org/pypi/ "bpy==5.2.6" pillow; }
  "$T/py/bin/python" art/fetch.py
fi
echo "Everything ready"
