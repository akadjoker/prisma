#!/bin/sh
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
glslang=${GLSLANG:-glslangValidator}
spirvcross=${SPIRV_CROSS:-$root/build/spirv-cross/spirv-cross}
for source in "$here"/../Tutorial*/shaders/*.vert "$here"/../Tutorial*/shaders/*.frag "$here"/../Tutorial*/shaders/*.geom "$here"/../compute/*/shaders/*.comp "$here"/../compute/*/shaders/*.vert "$here"/../compute/*/shaders/*.geom "$here"/../compute/*/shaders/*.frag "$here"/../common/shaders/*.vert "$here"/../common/shaders/*.frag; do
    python3 -I "$root/bindings/zenc/tools/shaderpack.py" --glslang "$glslang" --spirv-cross "$spirvcross" "$source" "$source.zps" || exit 1
done
