# D3D12 stage 4 (2026-12-19)

Work in /media/projectos/projects/cpp/prisma, branch `d3d12`, nothing committed. Only `build/` was used.

## Result (all runs through run-d3d12.sh, hidden, rc 0)
| backend | before | after |
|---|---|---|
| d3d12 | 1054 checks, 0 failed, 8 skipped | 1128 / 0 / 3 |
| vulkan | 1240 / 0 / 0 | 1240 / 0 / 0 |
| gl (`headless`) | 1198 / 0 / 0 | 1198 / 0 / 0 |
d3d12 was run three more times after clang-format (same result each time). `VKD3D_DEBUG=err` prints nothing
(d3d12-stage-4-d3d12-err.log). `example_triangle d3d12` is byte-identical to `example_triangle vulkan` (`cmp`).
`-DPRISMA_D3D12=OFF` builds prisma, test_driver, test_null_driver and example_triangle; build/ is back to ON.
test_null_driver and test_free_ranges pass. clang-format is clean on d3d12/.
Logs: d3d12-stage-4-{d3d12,vulkan,gl}-before.log, -after.log, d3d12-stage-4-d3d12-err.log.

## Skips
Removed: checkMemoryUsage, checkPipelineExtras, "specialization constants", "compute specialization constants",
checkBlobCache. checkCommandLists had no skip (it already ran everywhere); it now runs with real lists, including the
two worker threads and the compute list on the compute queue.
Remain: "multiple windows" (one offscreen window), "geometry shaders" and "tessellation" (SPIRV-Cross HLSL limits, as in
stage 3). No check was weakened. The test file changed only by deleting the five `skipIf` calls.

## What was done
- Command lists: `createCommandList` (Graphics, Compute, Transfer), `setCommandList`, `waitCommandList`, behaviour as the
  Vulkan driver (segments, main list across frames, one thread per list, passes refused on the wrong list type, queries
  and readbacks only on the frame list). Compute and copy queues exist only with `DriverDesc::asyncQueues`; without them
  a Compute or Transfer list runs on the direct queue. Fences between queues with `ID3D12CommandQueue::Wait`. The last
  direct batch of a frame waits for the async queues used in the frame.
- Resource states: frames without lists keep the old global states. At the first `createCommandList` of a frame every
  resource goes to COMMON, then each segment tracks states in its own table from COMMON and returns to COMMON at close.
  Copy lists only use COMMON/COPY_SOURCE/COPY_DEST, compute lists never use PIXEL_SHADER_RESOURCE.
- Per-frame structures that lists touch (view heaps, upload ring, sampler tables, retire list, lazily created mip and
  depth pipelines) are behind mutexes.
- `memoryUsage`: own accounting of buffers and textures (exact add and subtract); budget from DXGI on Windows only.
- Specialization constants (graphics and compute): SPIRV-Cross sets the constants before `compile()`, one variant per
  pipeline, validity through `specializationFits`.
- Shader cache: compiled DXIL stored through `DriverDesc::blobCache`, key = 128-bit hash of HLSL + profile + flags.
- Dual-source blending (`caps.dualSourceBlend`), `deviceLost` (`GetDeviceRemovedReason`, also checked after each
  submission), `caps.commandLists`, `asyncCompute`, `asyncTransfer`, `pipelineCache`.

## Decisions not in the plan, and what is not from a reference
- Per-recording state tables and the COMMON rest state: the discipline is the Vulkan driver's rest layouts, the table is
  ours. The queue-type state rules follow Wicked's `Barrier`. Flag: not literally from either.
- Shader cache: NOT from a reference. Wicked keeps no `ID3D12PipelineLibrary`; it saves compiled shader files keyed by
  source. The key, the header (magic, size, payload hash) and the use of the user's blob callbacks are ours, so that
  `checkBlobCache` (hits on round 1, rebuild after tampering on round 2) can be met. `savePipelineCache` is the default
  no-op (inserts are immediate); `createPipelineDeferred`/`pipelineStatus` keep the synchronous defaults from Driver.h.
- `memoryUsage().usage` is our own byte count on every platform, so the test's exact checks hold; DXGI only supplies the
  budget. `caps.memoryBudget` is true only when the DXGI adapter was found.
- `releaseSurface` left as the default no-op: the offscreen driver has no surface and there is no swapchain on Linux.

## Not done
- `caps.sampleShading` stays false. A D3D12 pipeline has no minimum sample-shading rate; shading per sample needs the
  shader to read `SV_SampleIndex` or use `sample` interpolation, and no reference does this from a pipeline flag.
  checkPipelineExtras checks that the refusal is reported and passes.
- Multiple windows, geometry shaders, tessellation (see Skips).

## What vkd3d cannot show
- The Windows DXGI budget path (`#ifdef _WIN32`, `IDXGIAdapter3`) is written but was neither compiled nor run here.
- Resource state promotion and decay across queues, and copy-queue state rules, are checked by vkd3d-proton's own
  validation only loosely; the D3D12 debug layer and GPU-based validation on Windows are needed to prove the barriers
  (stage 7 of docs/D3D12_DRIVER.md).
- Real concurrency between queues on separate hardware engines: the Renoir exposes compute and copy queues through radv,
  but vkd3d-proton may map them onto the same queue family; the test shows the ordering and results, not the overlap.
- The ID3D12PipelineLibrary and the DXGI memory budget are not available.

## Failures
None left. The first compile of the whole stage had a single error (`ComPtr != nullptr`).
