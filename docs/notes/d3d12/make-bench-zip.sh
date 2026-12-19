#!/bin/sh
set -e
root=$(cd "$(dirname "$0")/../../.." && pwd)
build=$root/build-windows
dxc=${DXC_WINDOWS:-$HOME/tools/dxc-windows/x64}
stage=$build/prisma-bench-win64
rm -rf "$stage" "$build/prisma-bench-win64.zip"
mkdir -p "$stage"
cp "$build/examples/example_bench.exe" "$build/examples/example_window.exe" "$stage/"
cp "$dxc/dxcompiler.dll" "$dxc/dxil.dll" "$stage/"
cp "$root/docs/notes/d3d12/bench-win64-README.txt" "$stage/README.txt"
(cd "$build" && zip -r -q prisma-bench-win64.zip prisma-bench-win64)
unzip -l "$build/prisma-bench-win64.zip"
