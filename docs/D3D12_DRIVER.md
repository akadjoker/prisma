# D3D12 driver for prisma (2026-12-19)

A fourth prisma backend, `DriverType::D3D12`, next to Null, OpenGL and Vulkan, behind the same `Driver.h`.
The D3D12 calls are ported from Wicked Engine `WickedEngine/wiGraphicsDevice_DX12.cpp` (7871 lines) and
`wiShaderCompiler.cpp`; the behaviour (what each `Driver` call promises: barriers the driver makes itself, uploads,
readbacks, command lists) follows our `rhi/vulkan/VulkanDriver.cpp`, because Wicked leaves barriers to the caller and
prisma does not.

## Where the work is

In the prisma project's own checkout, `/media/projectos/projects/cpp/prisma`, branch `d3d12` (from `limpar-remendos`
6676264): it has the build folder with `tests/test_driver` (zengine builds prisma with its tests off, and new build
folders are not allowed). When a stage is done the branch is pushed and zengine's `external/prisma` moves to it (stage 6),
so there are no copies of files, only two clones of one git history.

## Testing on Linux without Wine

- **vkd3d-proton built natively** (D3D12 on top of Vulkan as a Linux `.so`), at `~/tools/vkd3d-proton`, built with
  `meson setup build --buildtype=release -Denable_tests=true` and `ninja -C build -j2`. It needs `widl`: taken out of
  the `mingw-w64-tools` .deb with `apt download` + `dpkg -x` into `~/tools/mingw-tools` (nothing installed system-wide).
  Library: `~/tools/vkd3d-proton/build/libs/d3d12/libvkd3d-proton-d3d12.so` (and `.../d3d12core`).
  Headers for a native build: `~/tools/vkd3d-proton/include` (`vkd3d_windows.h`) and `~/tools/vkd3d-proton/build/include`
  (`vkd3d_d3d12.h`, with `#define INITGUID` in one file for the IIDs).
- **dxc** for Linux, Microsoft's release v1.10.2611 at `~/tools/dxc` (`lib/libdxcompiler.so`, `lib/libdxil.so`).
- What the device reports (`~/tools/probe/probe.cpp`):

  | | radv, Renoir | radv, `RADV_PERFTEST=emulate_rt` | lavapipe |
  |---|---|---|---|
  | device | yes | yes | no (E_INVALIDARG) |
  | shader model | 6.8 | 6.8 | |
  | resource binding tier | 3 | 3 | |
  | raytracing tier | 0 | 1.1 (ray queries) | |
  | mesh shader tier | 0 | 0 | |

  So the tests run on the real card, hidden (no window: D3D12 renders offscreen and reads back), with
  `RADV_PERFTEST=emulate_rt`; mesh shaders cannot be tested here. Set `VKD3D_SHADER_CACHE_PATH=0` (it writes
  `vkd3d-proton.cache` in the working folder otherwise) and `VKD3D_DEBUG=none` to quiet it.
- Windows (MinGW has `d3d12.h`; cross build with `cmake/mingw-w64.cmake`, see docs/notes/d3d12/d3d12-stage-6.md): the same code loads `d3d12.dll`, `dxcompiler.dll`. `dxil.dll` must sit next to
  `dxcompiler.dll` (on Linux `libdxil.so` next to `libdxcompiler.so`): without it dxc still produces DXIL but unsigned,
  and the runtime refuses unsigned shaders outside developer mode. The dxc IIDs come from `vkd3d_dxcapi.h` with `INITGUID`
  in `D3D12Driver.cpp` on every platform, so `PRISMA_D3D12_HEADERS` must hold that header on Windows too. The final check
  is a real Windows machine with the D3D12 debug layer and GPU-based validation.

## Design

- **Loading**: no link-time dependency. `dlopen`/`LoadLibrary` of the D3D12 library (Linux: `libvkd3d-proton-d3d12.so`,
  path from `PRISMA_D3D12_LIBRARY` or the loader path) and of dxcompiler (`libdxcompiler.so` / `dxcompiler.dll`, path from
  `PRISMA_DXC_LIBRARY`); `D3D12CreateDevice` and `DxcCreateInstance` by `dlsym`. CMake option `PRISMA_D3D12`, with
  `PRISMA_D3D12_HEADERS` (the vkd3d-proton include folders on Linux; MinGW's own headers on Windows). No absolute
  paths in the repo: they come from the cache variables.
- **Shaders at runtime** (Wicked `wiShaderCompiler.cpp` does runtime dxc too): `createShader` takes the SPIR-V every pack
  already has, SPIRV-Cross (the library, `external/SPIRV-Cross`, `spirv_hlsl.hpp`) writes HLSL, dxcompiler makes DXIL
  (shader model 6.0 base; 6.5 for ray queries, mesh and task; 6.6 for bindless). Every zengine `.zps` works unchanged.
  SPIRV-Cross options: `force_storage_buffer_as_uav` (every storage buffer is a UAV), vertex inputs as `TEXCOORD<location>`
  (its default), push constants as root constants in their own register space.
- **One root signature for every pipeline**, as Wicked does (`globals.hlsli`, the default root signature), with the
  prisma sets as register spaces: set 0 uniforms `b<slot>, space0`; set 1 textures `t<slot>` + samplers `s<slot>, space1`;
  set 2 storage buffers `u<slot>, space2`; set 3 storage textures `u<slot>, space3`; set 4 bindless (unbounded `t` and `s`
  tables, space4); set 5 acceleration structures `t<slot>, space5`; push constants root constants. Descriptor tables are
  copied per draw/dispatch from CPU-only heaps into a shader-visible ring per frame: Wicked's `DescriptorBinder::flush`.
- **Base vertex and base instance**: D3D12's `SV_VertexID` and `SV_InstanceID` start at 0 whatever the draw's first
  vertex, base vertex or first instance, while `gl_VertexIndex`/`gl_InstanceIndex` include them. SPIRV-Cross
  `support_nonzero_base_vertex_base_instance` makes the HLSL add `SPIRV_Cross_BaseVertex`/`SPIRV_Cross_BaseInstance`;
  that cbuffer is bound with `set_hlsl_aux_buffer_binding` to `b1, space15` and fed by a two-dword root constant
  (root parameter 6, vertex stage only) that each draw sets from `firstVertex` (or `baseVertex`) and `firstInstance`.
  With shader model 6.8 (queried at device creation) a vertex shader that reads those built-ins is compiled as `vs_6_8`
  and SPIRV-Cross reads `SV_StartVertexLocation`/`SV_StartInstanceLocation` instead: direct and indirect draws both
  work, and root parameter 6 is left out of the root signature. Below 6.8 only direct draws feed the root constants.
- **Null UAV tables**: root parameters 4 and 5 (storage buffers, storage textures) always point at 24 null UAV
  descriptors that sit at the start of every shader-visible view heap (frame heaps and the immediate heap) whenever the
  root signature is set, so a draw or dispatch without storage has every table bound (tier 2 hardware needs it). A
  pipeline that uses storage replaces them with its own tables.
- **Indirect draws**: one command signature per kind (`DRAW`, `DRAW_INDEXED`) and stride, created on first use and cached;
  `ExecuteIndirect` reads the user's buffer directly. An indirect draw or dispatch whose argument or count buffer is also
  bound as a storage buffer of the current pipeline is refused with a log (the buffer cannot be in the UAV and the
  indirect-argument state at once). Graphics shaders with storage images are refused at `createPipeline`: the pipeline
  description has no storage textures to bind and the null table would drop their writes silently.
- **Barriers made by the driver**: each buffer and texture subresource keeps its current `D3D12_RESOURCE_STATES`; before a
  pass, draw, dispatch, copy or readback the driver transitions what it uses (Vulkan's `imageBarrier`/`trackDispatch`
  logic); UAV barriers between dispatches that write and read the same resource.
- **Command lists and queues** (stage 4): behaviour as `VulkanDriver` (segments, one thread per list, `waitCommandList`).
  Compute and copy queues exist only when `DriverDesc::asyncQueues` is set; otherwise a Compute or Transfer list runs on
  the direct queue. In a frame without command lists the driver keeps its global resource states. When the first list is
  created in a frame, every resource not in COMMON is transitioned to COMMON, and from then on each segment tracks
  states in its own table starting from COMMON and returns everything to COMMON when it closes, so a resource can move
  between queues (copy queues only accept COMMON, COPY_SOURCE and COPY_DEST; compute lists never use PIXEL_SHADER_RESOURCE).
  The last direct batch of a frame waits for every async queue used in the frame, so the direct fence still means the
  whole frame is done.
- **Specialization constants**: written into the SPIR-V by SPIRV-Cross before it makes HLSL; one variant per pipeline.
- **Shader cache**: `DriverDesc::blobCache` stores compiled DXIL keyed by a hash of the HLSL and flags (D3D12 has no
  pipeline cache the driver can serialise through vkd3d here); a damaged blob is discarded and rebuilt.
- **Memory usage**: the driver's own byte count; on Windows the budget comes from DXGI. vkd3d has no DXGI, so there the
  budget is 0 and `caps.memoryBudget` is false.
- **Frames**: N frames in flight with a fence each, as the Vulkan driver; uploads through an UPLOAD-heap ring, readbacks
  through READBACK-heap buffers.
- **Y**: prisma's Vulkan driver flips the viewport (negative height) to get GL's y-up clip space; D3D12's clip space is
  already y-up, so its viewport is not flipped. Readback rows: as the Vulkan driver (the test checks it).
- **Window**: DXGI swapchain only on Windows (stage 6, `D3D12Platform::window` = HWND, flip-discard, two buffers,
  resize on `framebufferSize`, `setVSync`); on Linux, and on Windows with a null window, the driver renders into its own
  images (headless tests, `readPixels`).

## Decided by the user

- 2026-12-19: exceptions and `std::string`/`std::vector` are allowed **only in `libprisma/src/prisma/rhi/d3d12/D3D12Hlsl.cpp`**
  (compiled with `-fexceptions`), because SPIRV-Cross reports errors only by throwing; every exception is caught there and
  none leaves the file, so a bad shader is a logged error, not an abort. Everywhere else the CLAUDE.md rules stand.
- 2026-12-19: shader model 6.8 for the base vertex and base instance of indirect draws (`SV_StartVertexLocation`,
  `SV_StartInstanceLocation` through SPIRV-Cross), command signatures plain `DRAW`/`DRAW_INDEXED` one per stride, and no
  rewrite compute pass or scratch ring (it was not from a reference). Below 6.8 an indirect draw whose vertex shader
  reads `gl_VertexIndex` or `gl_InstanceIndex` is refused with a log; direct draws keep the root-constant path there.

## Where D3D12 differs from Vulkan (stage 2 review, 2026-12-19)

- `StoreOp::Discard` is ignored: the contents are kept (the passes use `OMSetRenderTargets`, which has no discard).
  Not a bug; a possible later saving on tile-based GPUs.
- Colour and depth textures get one fixed optimized clear value (colour 0,0,0,1, depth 1, stencil 0), the defaults of
  `RenderPassDesc`. Clearing with another value is correct; the optimized value is only a hint for the driver.
- Anisotropic samplers (`maxAnisotropy > 1`) use `D3D12_ENCODE_ANISOTROPIC_FILTER`, which is linear in min, mag and
  mip whatever `minFilter`, `magFilter` and `mipFilter` say; D3D12 has no anisotropic filter with a point mip.
- `bindTexture` (all mips) transitions every mip and layer of the texture to shader resource before the draw. A mip of
  that texture that is a render target of the pass in progress leaves `RENDER_TARGET` and the draw writes into a
  texture it samples, which is invalid in every API; bind one mip with `bindTextureMip` when drawing to another mip of
  the same texture.
- `ALLOW_UNORDERED_ACCESS` (needed by `generateMipmaps`) is set on mipmapped colour textures that are not render
  targets, and on render targets only with `kTextureStorage`; `generateMipmaps` on another render target is refused
  with a message. (A UAV flag on a render target turns off colour compression on some GPUs.)
- `copyTexture` of a depth format must cover whole levels of the same size (D3D12 copies depth only as a whole
  subresource); other rectangles are refused with a message. Copying a subresource onto itself (same image through two
  views, same mip and layer) is refused on every backend.
- The depth of an MSAA pass is resolved by a full-screen draw that writes sample 0 (Vulkan's `SAMPLE_ZERO`), not by
  `ResolveSubresource`; see docs/PORTING.md.

- Command-list tables (stage 4 fixes): resources are promoted from COMMON and decay back as Microsoft's implicit state transition rules allow instead of two explicit barriers per use; see PORTING.md. A segment that relied on decay is submitted in its own `ExecuteCommandLists`. Vulkan's `waitCommandList` on the frame list has no segment reserve as D3D12's now has (a main-list wait near 255 segments); not changed here.
- The shader cache (`blobCache`) entries are never pruned by the driver: the callbacks own the storage, and an entry of an older dxc version is only skipped, never deleted.

## Stages

Each stage is checked by `tests/test_driver.cpp` in a new `d3d12` mode (as `headless vulkan`), run hidden on the Renoir.

1. Skeleton: `DriverType::D3D12`, CMake, loading, device, queue, fences, frames; buffers; shaders (SPIR-V → HLSL → DXIL);
   root signature; graphics pipelines; offscreen render pass (RTV/DSV, clear); `draw`, `drawIndexed`; `readPixels`,
   `readBuffer`. Goal: `examples/triangle.cpp` and the first `test_driver` cases pass on D3D12.
2. Textures and samplers, `updateTexture(Region)`, `copyTexture`, `copyBuffer`, `fillBuffer`, mipmaps (a compute shader:
   D3D12 has no blit), texture views, depth and stencil.
3. Compute: storage buffers and textures, UAV barriers, `dispatchIndirect`, indirect draws (command signatures),
   indirect count, queries.
4. Parity with Vulkan: command lists on queues, async readbacks, memory usage, deferred pipelines, device lost.
5. Ray queries (DXR 1.1 inline), bindless (SM 6.6), dual-source and constant blending, transform feedback (stream output).
   Mesh shaders written but untestable here.
6. Windows: DXGI swapchain with zen_plataform's HWND; prisma examples (triangle_window, bench) on D3D12. DONE as code on
   2026-12-19, built with MinGW, not run (no Windows here). (zengine stopped on
   2026-12-19: no zengine stage; validation is prisma's own examples and test_driver.)
7. A real Windows machine: debug layer, GPU-based validation, `samples/all`.

## Status

- 2026-12-19: tools installed and probed (above). Stage 1 not started.
- 2026-12-19: stage 3 done on branch `d3d12` (uncommitted): compute, indirect draws and count, queries.
  Geometry shaders and tessellation stay off (SPIRV-Cross HLSL limits); see docs/notes/d3d12/d3d12-stage-3.md.
- 2026-12-19: stage 4 done on branch `d3d12` (uncommitted): command lists on direct, compute and copy queues,
  memoryUsage, specialization constants, shader (DXIL) cache, dual-source blending, deviceLost. Sample shading, multiple
  windows, geometry shaders and tessellation stay off; see docs/notes/d3d12/d3d12-stage-4.md.
- 2026-12-19: stage 6 done as code on branch `d3d12` (uncommitted): DXGI swapchain (Windows), `d3d12 window` in
  `example_bench` and `example_window`, MinGW cross build in `build-windows` and `prisma-bench-win64.zip`. Compiled and
  linked with MinGW, never run on Windows; see docs/notes/d3d12/d3d12-stage-6.md.
- 2026-12-19: geometry shaders on (uncommitted): SPIRV-Cross bumped to upstream `41c2648c`, which resolves
  `gl_in[i].gl_Position`; `caps.geometryShaders` true; flip of texture targets before each `Append`. test_driver d3d12
  1165/0/2 (geometry runs), vulkan 1252/0/0, gl 1206/0/0; see docs/notes/d3d12/d3d12-geometry.md. Tessellation and
  multiple windows stay off (tessellation on since 2026-12-20).
- 2026-12-19: pipeline fixes (uncommitted): a fragment shader that reads fewer vertex outputs than the vertex shader
  writes no longer fails `CreateGraphicsPipelineState` (E_INVALIDARG): the last pre-raster stage is rebuilt with the
  unread outputs as private variables. The fragment shader is optional on gl, vulkan and d3d12 (depth-only pipelines).
  test_driver d3d12 1175/0/2, vulkan 1262/0/0, gl 1216/0/0, gl web 942/0/1, gles 1173/0/1; see
  docs/notes/d3d12/d3d12-pipeline-fixes.md.
- 2026-12-20: tessellation on: hull and domain shaders written at pipeline creation with the other stage's
  execution modes; unread outputs left out between every pair of stages; tessellator domain origin lower-left on d3d12
  and Vulkan (Vulkan was wrong too). test_driver d3d12 1224/0/1, vulkan 1266/0/0, gl 1239/0/0, gl web 942/0/1, gles
  1196/0/1; see docs/notes/d3d12/d3d12-tessellation.md. Multiple windows stay off.
