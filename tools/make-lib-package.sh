#!/bin/sh
# Packs the headers and static libraries of a build.
# usage: make-lib-package.sh <build folder> <package name> <output folder>
set -e
root=$(cd "$(dirname "$0")/.." && pwd)
build=$1
name=$2
mkdir -p "$3"
out=$(cd "$3" && pwd)
stage=$(mktemp -d)
package=$stage/$name
mkdir -p "$package/include" "$package/lib"
cp -r "$root/libprisma/include/." "$root/external/containers/include/." "$package/include/"
cp "$build/libprisma/libprisma.a" "$package/lib/"
# With Direct3D 12 the library also needs SPIRV-Cross.
if grep -q '^PRISMA_D3D12:BOOL=ON' "$build/CMakeCache.txt"; then
    for part in hlsl glsl core; do
        cp "$build/spirv-cross/libspirv-cross-$part.a" "$package/lib/"
    done
    cp "$root/external/SPIRV-Cross/LICENSE" "$package/LICENSE-SPIRV-Cross.txt"
fi
# The import library that the Windows cross build makes for vulkan-1.dll, named so that
# a static link finds it too.
if [ -f "$build/vulkan-windows/libvulkan-1.dll.a" ]; then
    cp "$build/vulkan-windows/libvulkan-1.dll.a" "$package/lib/libvulkan-1.a"
fi
cp "$root/LICENSE" "$root/README.rst" "$package/"
(cd "$stage" && zip -r -q "$out/$name.zip" "$name")
rm -rf "$stage"
