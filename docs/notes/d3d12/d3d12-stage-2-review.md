# D3D12 stage 2 + review fixes, review (Opus, 2026-12-19): FIX NEEDED, apply after stage 3

Critical
- createBuffer -> uploadNow: transitionBuffer on the local D3D12Buffer before insert (self unset): touchedBuffers_ gets a
  dead handle, buffer.touched stays true forever, never reset to COMMON after submit -> wrong StateBefore on Windows debug
  layer for every buffer created with data. Fix: insert + set self before uploadNow, or state=COMMON, touched=false after wait.
Important
- uploadRegion: per-layer offset slicePitch = rowPitch*rows only 256-aligned; must be 512 (PLACEMENT_ALIGNMENT) for
  non-volume textures. Test: updateTextureRegion height 1 (or 3), depth 2 on an array.
- Mip generation sRGB: kMipgenCube / kMipgen3D lack the sRGB encode (only 2D has ApplySRGBCurve_Fast); RGBA8Srgb cube/3D
  mips too dark vs Vulkan blit. Add the branch (document the change from Wicked) or refuse. Test: sRGB cube mip 1 vs Vulkan +-1.
- resolvePass depth: ResolveSubresource averages (R32_FLOAT) on depth; Vulkan uses SAMPLE_ZERO. Possibly illegal on Windows
  (R24_UNORM_X8 surely). Fix: shader copying sample 0 (or ResolveSubresourceRegion MIN/MAX with caps), document. Test edge value.
- D3D12Compiler SM 6.7 retry (integer texture + sampler): query D3D12_FEATURE_SHADER_MODEL and OPTIONS14
  AdvancedTextureOpsSupported at device creation; refuse clearly when missing.
- copyTexture: partial rectangles of depth formats must be refused/handled (D3D needs whole subresource).
- PORTING.md: kMipgen2D dropped preserve-coverage branch and `sum` without saying; "four sources" lists three; docs/ ignored.
Minor: same-image self copy via two views (compare images); optimized clear value fixed (0,0,0,1)/1; anisotropic forces
linear mip; bindTexture all mips pulls a bound target mip out of RENDER_TARGET (write the rule); ALLOW_UNORDERED_ACCESS on
every mipmapped colour texture; dead ternary at depth?plain:plain; StoreOp::Discard ignored.
Checked OK: y-flip variant, subresource states, BC/3D footprints, sampler tables, descriptor lifetime, test skips, 1a items.
