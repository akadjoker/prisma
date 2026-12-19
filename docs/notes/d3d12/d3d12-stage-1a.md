# D3D12 stage 1a (2026-12-19)

Work in /media/projectos/projects/cpp/prisma, branch `d3d12`, nothing committed.

## Result
`example_triangle d3d12` writes triangle-d3d12.ppm through native vkd3d-proton on the Renoir (radv), no window,
and it is pixel-identical to `example_triangle vulkan`: 76800 pixels, 0 differing, max channel difference 0
(`cmp` of the two files: identical).

## Build (build/ only)
    cmake -S . -B build -DPRISMA_D3D12=ON "-DPRISMA_D3D12_HEADERS=$HOME/tools/vkd3d-proton/include;$HOME/tools/vkd3d-proton/build/include"
    cmake --build build --target example_triangle -j2
Also configured with -DPRISMA_D3D12=OFF and rebuilt prisma + example_triangle + test_null_driver: compiles, `gl` and
`vulkan` triangles still run, `d3d12` then reports "could not create the driver" (NotCompiled).

## Run
    LD_LIBRARY_PATH=$HOME/tools/vkd3d-proton/build/libs/d3d12:$HOME/tools/vkd3d-proton/build/libs/d3d12core:$HOME/tools/dxc/lib \
    VKD3D_SHADER_CACHE_PATH=0 VKD3D_DEBUG=none RADV_PERFTEST=emulate_rt env -u DISPLAY build/examples/example_triangle d3d12

## Extra check (throw-away program in the scratchpad, not in the repo)
Same driver, window pass: indexed draw, uniform buffer with offsets 0 and 256 (flat.vert/flat.frag), mapBuffer/unmapBuffer,
updateBuffer, push constants (push.vert/push.frag, offsets 0 and 4), LoadOp::Load pass, readPixels full and sub-rect,
readBuffer, two frames in a row, garbage SPIR-V refused with a log. 16 checks, 0 failures.

## Decisions the plan did not make
- `D3D12Platform` in Types.h (`window` for the future HWND, `framebufferSize` for the off-screen size); `DriverDesc::d3d12`.
  Without `framebufferSize` the driver refuses with `MissingPlatform` (as Vulkan needs its framebufferSize).
- Root signature built in C++ (D3D12SerializeRootSignature v1.0), not embedded in the shaders: param 0 = 32 root constants
  b0 space15 (push), 1 = CBV table 12 (b0.., space0), 2 = SRV table 32 (t, space1), 3 = sampler table 32 (s, space1),
  4 = UAV table 16 (u, space2), 5 = UAV table 8 (u, space3). Only 0 and 1 are filled now. Bindless (space4) and acceleration
  structures (space5) are not in the signature yet.
- Plain `CreateGraphicsPipelineState` (not the PSO stream) and `OMSetRenderTargets`+Clear (Wicked's DISABLE_RENDERPASS
  branch), because vkd3d needs no render-pass API for this; the stream is needed for mesh shaders (stage 5).
- Committed resources instead of D3D12MA. Buffers are created in COMMON and the driver tracks the state of each one.
- Initial data and out-of-frame updateBuffer: staging upload buffer + own immediate list, waits for the GPU.
  In-frame updateBuffer/mapBuffer: 8 MB upload ring per frame.
- Per-frame shader-visible CBV/SRV/UAV heap (262144 descriptors); each draw allocates 12 (the whole CBV table).
- Resources destroyed are kept until the fence reaches the next submit (`retired_`).
- SPIRV-Cross needs exceptions: D3D12Hlsl.cpp is the only file compiled with -fexceptions (CMake source property) and
  catches everything; the rest of the driver is -fno-exceptions. The SPIRV-Cross API takes std::string/std::vector, used
  only inside that file.
- INITGUID lives in D3D12Driver.cpp, which also includes vkd3d_dxcapi.h so the dxc IIDs are defined once.
  dxc arguments are `wchar_t` (4 bytes on Linux; vkd3d's WCHAR is 16 bits, so the pointer is cast).
- Window = 2 RGBA8_UNORM images (rotated per frame) + D32_FLOAT_S8X24 depth, like the Vulkan off-screen window.
- FrontCounterClockwise = (FrontFace == CounterClockwise), viewport and scissor not flipped.
- The task asked for "a short comment naming the Wicked function"; CLAUDE.md forbids comments and references to other
  engines in code, so the origin map is in docs/PORTING.md (section "Backend D3D12 (stage 1a)"). docs/ is in .gitignore
  in this repo, so that edit is local and not part of any commit.

## Known gaps / things to watch
- `VertexFormat::Int1010102Norm` has no D3D12 vertex format (A2B10G10R10 SNORM): pipeline creation refuses it.
- `SV_VertexID` in D3D12 does not include BaseVertexLocation; Vulkan's gl_VertexIndex does. Shaders that use gl_VertexIndex
  with a nonzero baseVertex differ (stage 2/3).
- Textures as render targets (beginRenderPass with colours) are "not done yet": prisma's texture targets use the GL
  orientation (row 0 = bottom); in D3D12 that needs the vertex shader y flip (SPIRV-Cross `flip_vert_y`) for texture passes.
- Specialization constants, feedback, mesh/task shaders: createPipeline refuses them with a log.
- DXIL is signed because libdxil.so is found next to libdxcompiler.so (LD_LIBRARY_PATH).
- gcc 13 prints a -Warray-bounds false positive from ct::String::append in createShader (SSO); harmless.
- test_driver (GL/Vulkan) was not rebuilt after the Types.h change (only prisma, example_triangle, test_null_driver).
