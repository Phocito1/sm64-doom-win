#!/usr/bin/env bash
# Builds the changed ares v148 core: build/n64.dll. Windows, in an MSYS2 UCRT64 shell with
#   pacman -S git patch mingw-w64-ucrt-x86_64-{clang,cmake,ninja}
set -euo pipefail
export PATH=/ucrt64/bin:/usr/bin:$PATH
cd "$(dirname "$0")/.."
if [ ! -d external/ares ]; then
  git -c core.autocrlf=false clone --depth 1 --branch v148 https://github.com/ares-emulator/ares external/ares
  # the exact source this patch was made for
  if [ "$(git -C external/ares rev-parse HEAD)" != 0aafd85789215e84e1e43415c07d4c88461b7899 ]; then
    echo "ares v148 is not the expected commit, stopped"; rm -rf external/ares; exit 1
  fi
  patch -d external/ares -p1 --binary < emulator/ares-v148.patch
fi
mkdir -p build
cmake -G Ninja -S emulator -B build/n64 -DARES="$(cygpath -m "$PWD/external/ares")" -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
nice -n 10 cmake --build build/n64 -j "${JOBS:-10}"
cp build/n64/libn64.dll build/n64.dll
ls -la build/n64.dll
