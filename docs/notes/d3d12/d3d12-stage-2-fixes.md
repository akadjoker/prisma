# D3D12 stage 2 review fixes (2026-12-19)

Work in /media/projectos/projects/cpp/prisma, branch `d3d12`, nothing committed, only `build/` used (toggled to
`-DPRISMA_D3D12=OFF`, rebuilt, switched back to ON). Findings: d3d12-stage-2-review.md. Logs: d3d12-stage-2-fixes-*.log.

## Counts (run-d3d12.sh, hidden, rc 0)
| | before | after |
|---|---|---|
| d3d12 | 989 / 0 failed / 8 skipped | 1040 / 0 / 8 |
| vulkan | 1175 / 0 / 0 | 1226 / 0 / 0 |
| gl (`headless`) | 1133 / 0 / 0 | 1184 / 0 / 0 |
51 new checks on every backend. `example_triangle d3d12` and `vulkan` byte-identical (`cmp`). `VKD3D_DEBUG=err`: no error
lines (d3d12-stage-2-fixes-vkd3d-err.log). `-DPRISMA_D3D12=OFF` builds prisma, test_driver, test_null_driver,
example_triangle. test_null_driver and test_free_ranges pass.

## Findings
- Critical, createBuffer + uploadNow: fixed. The buffer is inserted in the slot map and `self` set before `uploadNow`
  (so `touchedBuffers_` holds a live handle and `resetTouchedBuffers` returns it to COMMON); on upload failure the slot
  is erased and the resource retired. Not visible on vkd3d (it ignores StateBefore); no test beyond the existing ones.
- Important, uploadRegion: fixed. The offset of each layer or face is `alignUp(rowPitch * rows, 512)`; the slices of a 3D
  texture stay `rowPitch * rows` inside one footprint. Test `checkRegionHeights` (2D array, cube, 3D; height 1 and 3,
  depth 2). vkd3d cannot show it failing: reverting the fix gives 1031/0 (also with VKD3D_DEBUG=warn). Windows only.
- Important, sRGB mips of cube and 3D: fixed by adding Wicked's `ApplySRGBCurve_Fast` branch (`mipgen_options` bit 1,
  already pushed for every kind) to `kMipgenCube` and `kMipgen3D`; documented in PORTING.md. Test `checkSrgbMipmaps`
  (2D, cube, 3D; mip 1 against the exact sRGB curve, +-1; colours chosen where the fast curve is within 0.3 of exact).
  Reverting the branch fails on d3d12 for cube and 3D (94 against 163), so vkd3d shows it.
- Important, MSAA depth resolve: fixed. Depth pairs no longer use `ResolveSubresource`; a full-screen triangle with a
  pixel shader that writes `SV_Depth` from sample 0 of a `Texture2DMS<float>` (Vulkan's SAMPLE_ZERO). Sources named in
  PORTING.md (screenVS, copyDepthPS, resolveMSAADepthStencilCS with the max loop replaced by sample 0, PSO_copyDepth).
  Two PSOs (D32 and D24S8), compiled on first use. Test `checkDepthResolve` for Depth32F and Depth24Stencil8: every pixel
  of the resolved depth is the drawn depth or the cleared one (4 samples, a wedge, 64x64). Reverting to
  `ResolveSubresource` fails on d3d12 (128 averaged pixels), so vkd3d shows it. Passes on vulkan and gl.
- Important, SM 6.7: fixed. At device creation `D3D12_FEATURE_SHADER_MODEL` (6.7 or more) and
  `D3D12_FEATURE_DATA_D3D12_OPTIONS14::AdvancedTextureOpsSupported` are queried; `ShaderCompiler::setShaderModel67`.
  Without them the 6.7 retry is not done and `createShader` fails with "the shader samples an integer texture, which
  needs shader model 6.7 with advanced texture operations, and this device does not support them". vkd3d reports both,
  so the refusal cannot be exercised here.
- Important, copyTexture of depth: fixed by refusing (log) anything but a whole level copied to a whole level of the same
  size. Test `checkDepthCopy` accepts "refused (destination unchanged)" or "copied right (only the rectangle)". vkd3d
  accepts the partial copy, so it cannot show the refusal failing; the test passes with and without it.
- Important, PORTING.md: fixed. "three HLSL sources" plus the two helpers, a list of what kMipgen2D changed (array
  layers, dropped preserve-coverage branch and `sum`), the sRGB branch added to cube and 3D, depth resolve, upload
  alignment, SM 6.7 condition. `docs/` is in `.gitignore` (line 4): PORTING.md and these notes are not versioned. Not
  changed, the user has to decide (un-ignore `docs/` or move the files).
- Minor, same-image self copy through two views: refused on d3d12 (image, mip and layer compared, volumes by mip), and,
  so the test can run everywhere, the same rule (same storage, same mip, same layer) added to Vulkan
  (`source->image == destination->image`) and GL (new `GLTexture::storage`, set at creation, copied into views).
  Test `checkSameImageCopy` (needs caps.textureViews). Reverting the Vulkan and GL change fails the test on both.
  Reverting d3d12's fails on d3d12.
- Minor, optimized clear value and `StoreOp::Discard`: notes only (docs/D3D12_DRIVER.md, "Where D3D12 differs").
- Minor, anisotropic forces linear mip: D3D12 has no anisotropic filter with a point mip; note in D3D12_DRIVER.md.
- Minor, `bindTexture` of all mips and a bound target mip: the rule is written in D3D12_DRIVER.md (no code change).
- Minor, ALLOW_UNORDERED_ACCESS on every mipmapped colour texture: changed. Render targets get the flag only with
  kTextureStorage; other mipmapped colour textures still get it (generateMipmaps needs it). `generateMipmaps` on a mipmapped
  render target without kTextureStorage is now refused with a message on d3d12 (Vulkan and GL generate them). No test
  or example uses it. This is a behaviour choice to confirm.
- Minor, dead ternary `depth ? plain : plain`: removed.

## New tests (tests/test_driver.cpp, every backend, no skips)
checkRegionHeights, checkSrgbMipmaps, checkDepthTextures (checkDepthResolve x2 formats, checkDepthCopy),
checkSameImageCopy. checkRegionHeights, checkSrgbMipmaps and checkSameImageCopy run next to checkPitchedUploads;
checkDepthTextures next to checkAliasing (it opens its own frames).
Which fail with the fix reverted on vkd3d: sRGB cube/3D (yes), depth resolve (yes), self copy (yes), region heights
(no, Windows alignment only), partial depth copy (no, vkd3d accepts it).

## Files
libprisma/src/prisma/rhi/d3d12/D3D12Driver.cpp, D3D12Compiler.cpp, D3D12Compiler.h; libprisma/src/prisma/rhi/vulkan/VulkanDriver.cpp
(self copy, 4 lines); libprisma/src/prisma/rhi/gl/GLDriver.cpp (self copy, 7 lines); tests/test_driver.cpp;
docs/PORTING.md, docs/D3D12_DRIVER.md. VulkanDriver.cpp and GLDriver.cpp were not reformatted (they already differ from
clang-format outside these hunks).
