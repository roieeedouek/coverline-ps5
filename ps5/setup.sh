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
