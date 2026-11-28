#!/usr/bin/env bash
# Cross-compile ChildAgent.exe trên Linux:  bash build_mingw.sh
set -e
cd "$(dirname "$0")"
cmake -S . -B build-mingw -DCMAKE_TOOLCHAIN_FILE=mingw-w64.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-mingw -j"$(nproc)"
cp -f agent.ini.example build-mingw/agent.ini 2>/dev/null || true
echo "==> Xong: $(pwd)/build-mingw/ChildAgent.exe  (kèm agent.ini mẫu)"
