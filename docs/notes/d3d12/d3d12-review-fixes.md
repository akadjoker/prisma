# D3D12 review fixes (2026-12-19)

Work in /media/projectos/projects/cpp/prisma, branch `d3d12`, nothing committed, only `build/` used (toggled to
`-DPRISMA_D3D12=OFF`, rebuilt, and switched back to ON). Logs of this round: `review-fixes-*.log` in this folder.

## Findings
1. Fixed (checked, no change needed beyond stage 2's pending marker). `retire()` stamps `kPendingFence` while a frame is
   open and `stampPending()` turns it into the value that is really signalled. Every place that signals the fence
   was walked: `endFrame` (stamps right after Signal), `flushFrame` (waitIdle then stamp), `endImmediate` (frame closed:
   `fenceValue_ + 1`, taken by its own waitIdle; frame open: flushFrame), `endOperation` immediate (waitIdle, nothing
   pending because the frame is closed; in a frame the staging is retired pending), `uploadNow` (its signal does not
   stamp, the marker stays until the frame is submitted), `rebuildWindow` and the destructor (frame closed).
2. Fixed. `transitionBuffer()` is the only way a buffer changes state; when a buffer leaves the vertex/constant or the
   index state it marks vertex, index and uniform bindings dirty, so the next draw rewrites the CBV and moves the buffer
   back. All ten call sites (updates, maps, copyBuffer, fillBuffer, readbacks, uploadNow, draw binding) use it.
3. Fixed. The destructor resets every COM member (frames, window, immediate list and allocator, null heap, root
   signature, queue, fence, device) before `dlclose`.
4. Fixed. `waitIdle()` only when `queue_` and `fence_` exist (a failed init after the device was created).
5. Fixed for buffers. Each buffer moved by `transitionBuffer` is kept in `touchedBuffers_`; `endFrame`, `flushFrame`,
   `endImmediate`, `endOperation` (immediate) and `uploadNow` set them back to COMMON after the submit. `uploadNow` in an
   open frame resets only its own buffer (the frame list is not submitted yet, so the other buffers keep the state the
   recorded barriers assume). Textures need nothing: they are created without ALLOW_SIMULTANEOUS_ACCESS, every use has
   an explicit barrier, and only simultaneous-access textures, promoted resources and copy queues decay; the window
   colour images are explicitly returned to COMMON at `endFrame`. The decay is not observable with vkd3d (it ignores
   StateBefore); it matters on Windows with the debug layer.
6. Fixed, caps stay true. SPIRV-Cross `support_nonzero_base_vertex_base_instance` plus `set_hlsl_aux_buffer_binding`
   to `b1, space15`, root parameter 6 (two 32-bit constants, vertex stage), set on each draw from `firstVertex` (or
   `baseVertex`) and `firstInstance` when they changed or the root signature was rebound. `SV_VertexID` is 0-based in
   D3D12 for both draw kinds, so the sum equals Vulkan's `gl_VertexIndex`.
7. Fixed. `D3D12Driver.cpp` includes `vkd3d_dxcapi.h` on every platform (INITGUID is defined there, as it already was).
   `dxil.dll` next to `dxcompiler.dll` documented in docs/D3D12_DRIVER.md. Not compiled on Windows here.
8. Fixed. Per-buffer map state existed; added: `mapBuffer` works outside a frame (dedicated upload buffer, copied at
   unmap), falls back to a dedicated upload buffer when the ring is full, remembers the frame it was mapped in;
   `unmapBuffer` refuses inside a render pass (the map stays open), records straight from the ring when still in the
   same frame, otherwise copies the data (`writeBuffer`) when the ring of that frame is still intact (less than
   `kFrames` frames old) and drops it with a log when it is not.
9. Not touched (waits for the user).

## Minors
- `dlerror()` (Linux) and `GetLastError()` (Windows) are in the log when d3d12 or dxcompiler cannot be loaded.
- Full upload ring: `updateBuffer` (in a frame) goes to a dedicated upload buffer recorded in the frame list
  (`allocateStaging`), not to `uploadNow`: the immediate path would run before the frame's recorded commands and
  reorder the update. Same for `mapBuffer`.
- Window colour and depth images get an optimized clear value (RenderPassDesc defaults: 0,0,0,1; depth 1; stencil 0).
- The destructor loops over `kFrames`.
- `examples/triangle.cpp` comment names D3D12; the unused `PRISMA_TEST_D3D12` define was removed from
  `examples/CMakeLists.txt`.
- Not done (not asked): push blocks with arrays in SPIRV-Cross, committed upload + wait per createBuffer.

## New checks (tests/test_driver.cpp, every backend; new shader tests/shaders/index_probe.vert)
- (a) bound uniform buffer updated between two passes (`updateBuffer` and `mapBuffer`/`unmapBuffer`, two texture
  targets and a window pass, no rebind): 7 checks per round.
- (b) buffers (vertex and uniform) destroyed after a draw and new ones created with initial data in the same frame,
  then four more frames, three rounds; messages == 0, device not lost, last frame draws the right colour.
- (b2, extra) 12 MB of `updateBuffer` in one frame (ring overflow) read back with `readBuffer`; `mapBuffer` outside a frame.
- (c) cull Back/Front/None with CCW/CW front face and CCW/CW triangles, on the window and on a texture target (14 cases).
- (d) `gl_VertexIndex`/`gl_InstanceIndex` with `draw(firstVertex, firstInstance)` and `drawIndexed(baseVertex,
  firstInstance)`, skipped through `skipIf` when the caps say no base vertex/instance.

## Results (run through run-d3d12.sh, hidden)
| | before | after |
|---|---|---|
| d3d12 | 734 checks, 0 failed, 8 skipped | 819, 0, 8 |
| vulkan | 1087, 0, 0 | 1172, 0, 0 |
| gl (headless) | 1045 (not run before; 1123 measured with the first 78 new checks) | 1130, 0, 0 |

`example_triangle d3d12` and `vulkan` are byte-identical (`cmp`). `VKD3D_DEBUG=err`: no output; warn: only device init
lines. Reverting a fix and running d3d12 (not kept):
- (a) fails without finding 2 (stale CBV: both targets and the window show the first value): 3 checks.
- (d) fails without finding 6 (values 0 instead of the first vertex/instance): 3 checks.
- (b) does not fail without finding 1 on vkd3d (the freed resource is not touched by the GPU in time to show);
  it only documents the sequence for the Windows debug layer.
- Finding 5 (decay) and 3/4 cannot be seen on vkd3d; (c) passed before the fixes too (cull is correct since stage 2).
