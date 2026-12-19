# D3D12 stage 3 review fixes (2026-12-19)

Work in /media/projectos/projects/cpp/prisma, branch `d3d12`, nothing committed, only `build/` used (toggled to
`-DPRISMA_D3D12=OFF`, rebuilt prisma, test_driver, test_null_driver, example_triangle, switched back to ON). Findings:
d3d12-stage-3-review.md. Logs: d3d12-stage-3-fixes-*-after.log, d3d12-stage-3-fixes-vkd3d-err.log (no `err:` line).

## Counts (run-d3d12.sh, hidden, rc 0)
| | before | after |
|---|---|---|
| d3d12 | 1040 / 0 failed / 8 skipped | 1054 / 0 / 8 |
| vulkan | 1226 / 0 / 0 | 1240 / 0 / 0 |
| gl (`headless`) | 1184 / 0 / 0 | 1198 / 0 / 0 |
14 new checks on every backend (the 2-command indirect probe, 12; the indirect-dispatch-with-storage-arguments test, 2).
`example_triangle d3d12` and `vulkan` byte-identical (`cmp`). `-DPRISMA_D3D12=OFF` builds. test_null_driver passes.

## Findings
- Important 1, null UAV tables: fixed. Every shader-visible view heap (the two frame heaps and the immediate heap) starts
  with 24 null UAV descriptors (`kNullUavViews`, copied from `nullUav_` at creation; the allocators start after them).
  `bindNullUavTables` points root parameters 4 and 5 at them whenever a root signature is set: prepareDraw,
  prepareDispatch, the depth-resolve draw and generateMipmaps. The tier 1 log no longer says unbound descriptors are
  filled with null ones; it says the 24 UAV descriptors are more than tier 1 allows. vkd3d (no debug layer) cannot show it
  failing; it needs the Windows debug layer.
- Important 2, argument or count buffer also bound as storage: fixed. `indirectDraw` and `dispatchIndirect` refuse with a
  log when the buffer is bound (slots the current pipeline uses) as a storage buffer. Test: indirect dispatch whose
  argument buffer is also the storage target; d3d12 expects exactly one message and the following dispatch still right,
  the others expect none. vkd3d shows it failing (reverting the check gives 0 messages). The draw version uses the same
  helper but has no test.
- Important 3 and 5, indirect rewrite pass: done as the user decided. SM 6.8 (`SV_StartVertexLocation` /
  `SV_StartInstanceLocation` through SPIRV-Cross); command signatures `DRAW`/`DRAW_INDEXED`, no root constants, one per
  stride, cached; the rewrite compute pass, its root signature, the scratch ring and `kIndirectTransform` are removed.
  A vertex shader that reads `gl_VertexIndex`, `gl_InstanceIndex`, `gl_BaseVertex` or `gl_BaseInstance` (SPIR-V
  reflection, `ShaderReflection::vertexBase`) is compiled again as `vs_6_8` when the device reports 6.8; root parameter 6
  (the two base root constants) is then left out of the root signature and prepareDraw does not feed it. Below 6.8: direct
  draws keep the root constants, an indirect draw with such a vertex shader is refused with a log.
  Checked by forcing the device to 6.7 for one run (temporary env hack, removed): the direct probes pass, and the 12 indirect
  probe checks fail with the refusal message, as expected. On the real run (vkd3d reports 6.8) every probe passes, so
  vkd3d-proton translates `SV_StartVertexLocation` right.
- Important 4, scratch ring growth: moot, the ring is gone.
- Minor, raw UAV rounding: Storage buffers are created with the resource size rounded up to 4 and the UAV has
  `(size + 3) / 4` elements, so the last 1 to 3 bytes of a binding are no longer cut off. No test (odd sized storage
  buffers are not exercised); vkd3d would not show a difference either.
- Minor, Dispatch over 65535 groups: moot, the rewrite pass is gone (dispatch of the user is the user's).
- Minor, graphics shaders with storage images: refused at `createPipeline` with a log. Decision: with fix 1 table 5 is bound
  to nulls, so the draw would run, but reads would give 0 and writes would vanish silently; `PipelineDesc` has no storage
  textures to bind, so the shader cannot work on any backend path of ours. Refusing is the correct answer. No test (no
  graphics shader with a storage image in tests/shaders, and no new assets).
- Minor, typed UAV load: `bindStorageTexture` with `Read` or `ReadWrite` is refused (log) when
  `D3D12_FORMAT_SUPPORT2_UAV_TYPED_LOAD` is missing for the UAV format; `Write` needs only the store support checked at
  texture creation. No test: no shader in tests reads a storage image; vkd3d would accept the formats tested.
- Minor, 2-command indirect probe: added in the "base vertex and base instance" block, runs on every backend with
  `caps.indirectDraw` (and baseVertex/baseInstance): `drawIndirect` and `drawIndexedIndirect` with two commands of
  different `firstVertex` (6 and 3) / `baseVertex` (9 and 3), `instanceCount` (1 and 2) and `firstInstance` (1 and 3), the
  two commands drawing in the left and right halves so both are read back; strides 0 and 32. vkd3d shows it failing (it
  failed 12 checks with the refusal in the 6.7 run).
- Minor, clang-format: D3D12Driver.cpp, D3D12Compiler.*, D3D12Hlsl.* are clean (`--dry-run -Werror`); it already was
  after the stage 2 fixes.

## Files
libprisma/src/prisma/rhi/d3d12/D3D12Driver.cpp, D3D12Compiler.cpp, D3D12Compiler.h, D3D12Hlsl.cpp, D3D12Hlsl.h;
tests/test_driver.cpp; docs/D3D12_DRIVER.md (design, "Decided by the user"), docs/PORTING.md (stage 3 notes).
