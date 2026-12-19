# D3D12 stage 2 (2026-12-19)

Work in /media/projectos/projects/cpp/prisma, branch `d3d12`, nothing committed. Only `build/` was used.

## Result
`test_driver headless d3d12`: 734 checks, 0 failed, 8 skipped, rc 0 (log d3d12-stage-2-run3.log).
`ctest -R d3d12_driver` passes (1.8 s). `VKD3D_DEBUG=err` prints nothing (d3d12-stage-2-vkd3d-err.log).
`test_driver headless vulkan` before: 1087 checks, 0 failed, 0 skipped; after: 1087 checks, 0 failed, 0 skipped
(both through run-d3d12.sh so `RADV_PERFTEST=emulate_rt` is the same; without it the ray-query block is skipped and
the count is 1068 on this card). test_null_driver and test_free_ranges pass. `example_triangle d3d12` is still
byte-identical to `example_triangle vulkan`. `-DPRISMA_D3D12=OFF` configures and builds prisma + test_driver
(`test_driver headless d3d12` then says "d3d12 is not built"); build/ was switched back to ON afterwards.

## Counts at the start (only buffers and pipelines existed, harness without skips)
771 checks, 1059 "failed" (the test also does `++failures` by hand once per failing sub-block, so this is inflated; 291
FAIL lines), 0 skipped (d3d12-stage-2-raw0.log). After the harness work and before the texture code the run was
801 checks, 65 failed (run1), then 746 / 15 failed / 7 skipped (run2), then 734 / 0 / 8 (run3).

## Harness (Part A)
- `test_driver headless d3d12` (needs headless). `PRISMA_TEST_D3D12` is defined when PRISMA_D3D12 is ON; without it the
  mode prints a message and returns 1.
- `d3d12_driver` ctest entry (label gpu). Environment comes from the cache variable `PRISMA_D3D12_TEST_ENV`
  (NAME=value list; library paths of vkd3d-proton and dxc, VKD3D_SHADER_CACHE_PATH=0, VKD3D_DEBUG=none, RADV_PERFTEST=emulate_rt).
- `headless::d3d12Platform(Surface*)` in Headless.h; `CHECK` counts checks (Check.h); `skipIf(condition, name, reason)`
  prints `SKIP name: reason` and counts. Final line: `N checks, F failed, S skipped`.
- Version check: D3D12 expects `versionMajor == 12`.

## Skipped (all `skipIf(useD3D12, ...)`, nothing weakened)
1. checkMemoryUsage: Driver::memoryUsage is stage 4.
2. checkPipelineExtras: specialization constants (createPipeline refuses them), dual source blend, sample shading.
3. specialization constants block in main (same reason).
4. multiple windows: the driver has one offscreen window.
5. geometry shaders: caps.geometryShaders is false (stage 3).
6. tessellation: caps.tessellation is false (stage 3).
7. queries: createQuery is not done (stage 4); the creation, the two frame loops and the destroy lines are guarded by one flag.
8. checkBlobCache: specialization constants and the pipeline cache.
Blocks guarded by caps run or not by themselves: compute/indirect (caps false), bindless, mesh shaders, ray queries,
buffer addresses, command lists (their refusal messages are produced by createShader/createCommandList).

## What was done (Part B)
- Textures 2D, 2D array, cube, cube array, 3D; mip chains; MSAA 2D render targets; transient targets (no memory saving,
  but the same validation); aliasing (own memory, as Vulkan with `memoryAliasing` false); view formats of the same
  typeless family; `createTextureView` shares the resource (`D3D12Image` with owners count).
- Formats: everything with a DXGI twin: R8..RGBA32F, UInt formats, depth (typeless resource, SRV and DSV formats),
  Depth24Stencil8 (two planes, state per plane), BC1-BC7 (caps.textureBC; ETC2/ASTC are refused by caps).
- `createSampler`, `bindTexture`, `bindTextureMip` (SRV table 32 in space1, sampler table 32 in space1; slots come from the
  SPIR-V of the stages, like Vulkan's reflection; a pipeline with `textureCount == 0` still gets its textures).
- `updateTexture`, `updateTextureRegion`, `copyTexture`, `copyBuffer`, `fillBuffer`, `clearDepth`, `generateMipmaps`
  (compute, box filter; sRGB through a UNORM UAV and the curve in the shader), `prepareTexture` (default no-op),
  `destroy` of textures, samplers and read-backs.
- Render passes to textures (colour + depth, MRT, MSAA with resolve); Vulkan's "row 0 at the bottom" orientation.
- `readPixels`, `requestReadback`, `readbackResult`, `requestBufferReadback` for the window and for textures (RGBA8 and
  RGBA8Srgb), in or out of a frame.
- Stage 1a gaps closed because the tests needed them: draw validation as Vulkan's `prepareDraw` (pass/pipeline/instances,
  pipeline targets against pass targets, vertex and instance range, index range), `createPipeline` validation with the
  shared `vertexLayoutFits`, `bindingsFit`, `rasterFits`, per-buffer map state (review item "map/unmap per buffer"),
  `retire()` with a pending marker while a frame is open (part of review item 1), a frame with a zero-size window still
  opens and window passes are skipped silently (Vulkan's `passSkipped_`).
- Storage textures are refused while `caps.compute` is false (the test ties `createTexture(Storage)` to compute).

## Decisions the plan did not make
- Y orientation: texture-target pipelines get a second DXIL variant of the last pre-raster stage compiled with SPIRV-Cross
  `flip_vert_y` (lazy, per shader, SPIR-V copy kept in `D3D12Shader`), `FrontCounterClockwise` toggled, viewport
  `TopLeftY = H - (y + h)`, scissor mirrored. Window passes are untouched.
- Textures and views share a `D3D12Image` (resource + one state per mip/layer/plane). Depth is always typeless.
  Formats with `viewFormats` and RGBA8Srgb are typeless too; a view format of another typeless family is refused
  (message "cannot be used on this device").
- Sampler tables: 64 tables of 32 sampler descriptors in one shader-visible heap, keyed by the 32 sampler ids, recycled
  after two frames; the SRV table is copied into the per-frame heap on each draw that needs it.
- Operations (uploads, copies, mips, reads) record into the frame list when a frame is open, else into an immediate
  list that is submitted and waited for. Staging memory: the frame upload ring, or a dedicated upload buffer retired
  with the frame.
- Mip generation by compute shader on `ALLOW_UNORDERED_ACCESS` textures (only when the UAV store of the format is
  supported); the 2D variant uses `Texture2DArray` for array layers; the cube variant is Wicked's cube-array one.
- Integer textures sampled with a sampler: SPIRV-Cross needs SM 6.7; the compiler retries the shader as 6_7 when it gets
  that error (vkd3d-proton accepts it).
- createShader refuses mesh/task shaders and shaders that use bindless sets or ray queries (one log message each),
  which is what the tests of those features expect.
- `PRISMA_D3D12_TEST_ENV` cache variable for the ctest environment.

## Still stubbed ("not done yet" log)
Compute pipelines and passes, storage buffers/textures binding, dispatch, queries, acceleration structures, indirect
draws, mesh shaders, `drawFeedback`, swapchains, command lists, `Driver::memoryUsage`, specialization constants, geometry
and tessellation caps, `Int1010102Norm` vertex format, real memory aliasing, ETC2/ASTC.

## Not applied from the stage 1a review (for after stage 2)
Retire fence timing in the destructor path, uniform dirty after buffer moves (copyBuffer/fillBuffer only mark dirty),
destructor order and null queue, buffers decaying to COMMON, base vertex/instance in `SV_VertexID`, Windows dxc GUIDs.

## Logs in this folder
d3d12-stage-2-raw0.log, -run1/-run2/-run3.log (d3d12), -vulkan-before.log, -vulkan-after.log, -vkd3d-err.log,
-vkd3d-warn.log; run-d3d12.sh runs a command hidden (no DISPLAY) with the vkd3d-proton and dxc library paths.
