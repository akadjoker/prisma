# D3D12 stage 4 review fixes (2026-12-19)

Work in /media/projectos/projects/cpp/prisma, branch `d3d12`, nothing committed, only `build/` used (toggled to
`-DPRISMA_D3D12=OFF`, rebuilt, switched back to ON). Findings: d3d12-stage-4-review.md.
Logs: d3d12-stage-4-fixes-{d3d12,vulkan,gl}.log, d3d12-stage-4-fixes-vkd3d-err.log (empty).

## Counts (run-d3d12.sh, hidden, rc 0)
| | before | after |
|---|---|---|
| d3d12 | 1128 / 0 / 3 skipped | 1144 / 0 / 3 |
| vulkan | 1240 / 0 / 0 | 1252 / 0 / 0 |
| gl (`headless`) | 1198 / 0 / 0 | 1206 / 0 / 0 |
`example_triangle` d3d12 and vulkan byte-identical. `-DPRISMA_D3D12=OFF` builds prisma, test_driver, test_null_driver,
example_triangle. test_null_driver and test_free_ranges pass. clang-format clean. `example_bench deferred` d3d12 vs vulkan:
2 pixels differ, max delta 1 (before: 620k pixels, up to 18).

## Findings
- Critical, `drawSignature` race: fixed (`SharedLock(createMutex_, listsOpen_)` around the whole lookup and insert).
  Test `checkWorkerIndirect` (all backends): two worker lists on two threads, released together, each 200 strides of
  `drawIndirect` and `drawIndexedIndirect` (strides 20+8k and 24+8k, so 400 new signatures). Without the lock vkd3d fails
  5 runs of 6 (segfault or "ct::Vector: tamanho invalido"); with it 8 of 8 pass.
- Mip and depth-resolve pipelines built lazily on workers: fixed, the 3 mip and 2 depth-resolve pipelines are built at the
  end of device creation (init fails if one cannot be built); no lock, no blob cache use off the render thread.
- Cache identity: fixed. dxc version (`IDxcVersionInfo2`: major, minor, commit count, commit hash) is in the key hash and in
  the header (magic bumped); other versions are rejected; no version information turns the cache off. The interface is
  declared in `prisma::d3d12`, NOT in the anonymous namespace (GCC devirtualized the call to a pure virtual there and the
  driver aborted at creation). Windows links ole32 for `CoTaskMemFree`.
- Per-recording tables: fixed with implicit promotion and decay (rules in PORTING.md). COMMON -> read states or COPY_DEST is
  promoted with no barrier and not returned to COMMON when the entry decays; other transitions stay explicit; a segment
  that relied on decay closes its `ExecuteCommandLists` batch (decay does not happen between lists of one call); depth
  textures never promote; a texture promoted to COPY_DEST on a non-copy list still gets its barrier back. Applied to all
  list types, not only compute and copy, because a direct segment doing COMMON->SRV->COMMON on a texture another queue reads
  has the same problem. vkd3d cannot show wrong state tracking here; GBV on Windows is still needed.
- Minor, null cmd: fixed. `endFrame`, `flushFrame` and `createCommandList` no longer use a null list; `waitCommandList` on
  the frame list keeps the +2 reserve. Test `checkListLimit` (d3d12 only: Vulkan's `waitCommandList` has the same missing
  reserve and would crash; not changed): creates lists until refused, then 40 rounds of update + wait on the frame list.
  Without the reserve vkd3d crashes (rc 139).
- Minor, `listOf` threading: documented in Driver.h (`setCommandList`): the table is not locked, lists are created before the
  workers use them.
- Minor, memoryUsage: usage = max(own, DXGI CurrentUsage); buffers count `GetResourceAllocationInfo` size; 80% of adapter
  capacity as budget when DXGI gives none. Windows part not compiled or run here.
- Minor, dxgi.dll: freed in the destructor after the adapter is released (Windows, not compiled here).
- Minor, `fitState`: documented in PORTING.md (NON_PIXEL instead of Wicked's COMMON on compute lists).
- Minor, vector capacity: `RecordingState::clearState` keeps the capacity of the vectors and the hash map across frames.
- Minor, `settleGlobals`: no longer walks every image and buffer. Buffers use the existing touched list; images got the same
  (`touchedImages_`, set where a global state changes, cleared when settled). Vulkan has no equivalent walk (rest layouts).
- Minor, `stageCode`: the SPIR-V constant ids are kept in the shader's reflection; a stage whose ids match none of the
  pipeline's constants uses the base (or flipped) bytecode.
- Cache pruning: left as a note (D3D12_DRIVER.md). Entries are owned by the user's callbacks; old-version entries are skipped.

## Added from the benchmark agent (2 bugs)
- Crash at creation ("pure virtual method called"): the same devirtualization issue above, fixed. Final runs use the normal
  build.
- `generateMipmaps` on odd sizes: the 2D mip shader averaged `GatherRed/Green/Blue/Alpha` (equal weights of the 2x2 texels
  under the sample point), right only when the source is twice the destination. Replaced by one `SampleLevel` with the
  linear clamp sampler, which weights as `vkCmdBlitImage` does (change from Wicked documented in PORTING.md). Test
  `checkOddMipmaps` (all backends): 45x45 and 80x45, mip 1 against a CPU bilinear filter within 1.5; with the old shader it
  fails on d3d12 (206 and 160 wrong channels), passes now. GL differs from Vulkan in the deferred scene (4904 pixels, delta
  69); not looked at.

## Not done
- Vulkan: `waitCommandList` on the frame list without the segment reserve (D3D12 only was asked).
- Windows paths (DXGI memory, FreeLibrary, CoTaskMemFree, ole32) and GBV validation of the promotion tables.
