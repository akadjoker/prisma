#!/bin/sh
here=$(cd "$(dirname "$0")/.." && pwd)
root=$(cd "$here/../.." && pwd)
host=${PRISMA_CS:-$root/build/bindings/zenc/prisma_cs}
if [ $# -lt 2 ]; then
    echo "usage: run.sh <1-7> <gl|vulkan|d3d12> [frames N] [time T] [--shot file.png]" >&2
    exit 1
fi
number=$(printf '%02d' "$1")
shift
libs="--lib $root/bindings/zenc/ZPrisma.cs --lib $here/common/DxMath.cs --lib $here/common/Dds.cs"
exec "$host" run $libs "$here/Tutorial$number/Tutorial$number.cs" "$@"
