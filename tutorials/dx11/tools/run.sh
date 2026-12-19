#!/bin/sh
here=$(cd "$(dirname "$0")/.." && pwd)
root=$(cd "$here/../.." && pwd)
host=${PRISMA_CS:-$root/build/bindings/zenc/prisma_cs}
if [ $# -lt 2 ]; then
    echo "usage: run.sh <1-14|BasicCompute11|ComputeShaderSort11|NBodyGravityCS11|FluidCS11|CascadedShadowMaps11|VarianceShadows11|ContactHardeningShadows11|HDRToneMappingCS11> <gl|vulkan|d3d12> [frames N] [time T] [--shot file.png]" >&2
    exit 1
fi
case "$1" in
    BasicCompute11|ComputeShaderSort11|NBodyGravityCS11|FluidCS11)
        script="$here/compute/$1/$1.cs"
        ;;
    CascadedShadowMaps11|VarianceShadows11|ContactHardeningShadows11)
        script="$here/shadows/$1/$1.cs"
        ;;
    HDRToneMappingCS11)
        script="$here/hdr/$1/$1.cs"
        ;;
    [1-9]|0[1-9]|1[0-4])
        number=$(printf '%02d' "${1#0}")
        script="$here/Tutorial$number/Tutorial$number.cs"
        ;;
    *)
        echo "run.sh: unknown sample '$1': use 1-14, BasicCompute11, ComputeShaderSort11, NBodyGravityCS11, FluidCS11, CascadedShadowMaps11, VarianceShadows11, ContactHardeningShadows11 or HDRToneMappingCS11" >&2
        exit 1
        ;;
esac
shift
libs="--lib $root/bindings/zenc/ZPrisma.cs --lib $here/common/DxMath.cs --lib $here/common/Dds.cs --lib $here/common/SdkMesh.cs --lib $here/common/Camera.cs --lib $here/common/Controls.cs --lib $here/common/SrgbTarget.cs --lib $here/common/XnaCollision.cs --lib $here/common/Jpeg.cs"
exec "$host" run $libs "$script" "$@"
