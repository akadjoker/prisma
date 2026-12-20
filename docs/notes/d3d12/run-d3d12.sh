#!/bin/sh
export LD_LIBRARY_PATH=$HOME/tools/vkd3d-proton/build/libs/d3d12:$HOME/tools/vkd3d-proton/build/libs/d3d12core:$HOME/tools/dxc/lib
export VKD3D_SHADER_CACHE_PATH=0 VKD3D_DEBUG=none RADV_PERFTEST=emulate_rt
exec env -u DISPLAY nice -n 19 "$@"
