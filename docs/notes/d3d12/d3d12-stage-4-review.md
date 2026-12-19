# D3D12 stage 4 review (Opus, 2026-12-19): FIX NEEDED

Critical
- drawSignature(): drawSignatures_ (ct::Vector) created lazily and push_back without a lock, reached from worker graphics
  lists (drawIndirect/drawIndexedIndirect) -> reallocation race. Fix: SharedLock(createMutex_, listsOpen_) as
  ensureMipPipeline. Test: worker-list drawIndirect with two strides from two threads.
Important
- ensureMipPipeline / ensureDepthResolvePipeline build lazily on worker threads and call blobs_.retrieve/insert off the
  render thread (Types.h:59 says insert on the render thread). Build the 3 mip + 2 depth-resolve pipelines at init, or bypass
  the blob cache when !onFrameThread().
- Cache identity (makeKey, ours): mirror VulkanDriver compatiblePipelineCache (1134-1145): put the dxc version
  (IDxcVersionInfo major/minor + IDxcVersionInfo2 commit hash) into the key/header and reject on mismatch.
- Per-recording tables: two segments on different queues without waitCommandList both doing COMMON->SRV->COMMON on one
  texture at the same time is outside D3D12 rules (Vulkan avoids it with CONCURRENT + SHADER_READ_ONLY rest layout).
  Prefer implicit promotion from COMMON for read states / COPY_* on compute and copy segments. Verify with GBV on Windows.
Minor: cmd(main_) null at kMaxSegments then dereferenced; waitCommandList on main list lacks the +2 reserve; listOf reads
segmentCount_/segments_ from workers (document or atomic); memoryUsage vs D3D12MA (CurrentUsage dropped, 64 KB committed
size, no 80% fallback on Linux like Vulkan); dxgi.dll never freed; fitState PIXEL-only -> NON_PIXEL vs Wicked COMMON
(document); resetLists drops vector capacity each frame; settleGlobals walks everything each list frame; stageCode recompiles
stages without matching spec ids; cache entries never pruned.
