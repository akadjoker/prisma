#!/bin/sh
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
glslang=${GLSLANG:-glslangValidator}
spirvcross=${SPIRV_CROSS:-$root/build/spirv-cross/spirv-cross}
for source in "$here"/../Tutorial*/shaders/*.vert "$here"/../Tutorial*/shaders/*.frag "$here"/../Tutorial*/shaders/*.geom "$here"/../compute/*/shaders/*.comp "$here"/../compute/*/shaders/*.vert "$here"/../compute/*/shaders/*.geom "$here"/../compute/*/shaders/*.frag "$here"/../shadows/*/shaders/*.vert "$here"/../shadows/*/shaders/*.frag "$here"/../hdr/*/shaders/*.vert "$here"/../hdr/*/shaders/*.frag "$here"/../hdr/*/shaders/*.comp "$here"/../common/shaders/*.vert "$here"/../common/shaders/*.frag; do
    [ -f "$source" ] || continue
    python3 -I "$root/bindings/zenc/tools/shaderpack.py" --glslang "$glslang" --spirv-cross "$spirvcross" "$source" "$source.zps" || exit 1
done
