# D3D12 pipeline fixes (2026-12-19, uncommitted, branch d3d12)

Two problems found by the DirectX SDK sample ports.

## 1. Fragment shader that reads fewer vertex outputs

`CreateGraphicsPipelineState` returned E_INVALIDARG (0x80070057) when the vertex shader wrote an output that the
fragment shader did not declare. Example: `QuadVS.vert` writes `oTex` (location 0), and a dump shader that reads only
`gl_FragCoord`. SPIRV-Cross writes the vertex output struct as `TEXCOORD0, SV_Position` and the pixel input struct as
`SV_Position` alone. Both structs list location variables sorted by location and then the built-ins
(`spirv_hlsl.cpp`, `emit_resources`), so `SV_Position` lands in a different register in each stage and the two
signatures do not link. Vulkan and GL accept an output nobody reads.

Fix (`libprisma/src/prisma/rhi/d3d12/D3D12Hlsl.cpp`, `D3D12Driver.cpp`):
- `spirvToHlsl` reflects the location and component of every linked input and output (`ShaderReflection::inputs`,
  `outputs`), with the same filter `emit_resources` uses.
- At `createPipeline`, if the last pre-raster stage (vertex or geometry) writes an output the fragment shader has no
  input for, that stage is compiled again with `HlslOptions::readInputs` = the fragment inputs. Before `compile()`
  each unread output becomes a private variable (`StorageClassPrivate`), so SPIRV-Cross declares it `static` and leaves
  it out of `SPIRV_Cross_Output`. The vertex output signature is then the fragment input list in the same order, with
  `SV_Position` after it.
- This is SPIRV-Cross's own `mask_stage_output_by_location` idea (outputs not consumed by the next stage are "treated
  as a private variable"), which only the MSL backend implements; and the per-pipeline linking Godot does on D3D12
  (`dxil_spirv_nir_link` of each stage with the previous one). Sources in docs/PORTING.md, section "Backend D3D12
  (pipeline fixes ...)".
- No change when every output is read (the plain or flipped bytecode is used as before) or when there is no fragment
  shader.

Limits left:
- An output block whose members are only partly read is kept whole (a single member cannot be made private).
- A fragment shader that reads both `gl_FragCoord` and a built-in written by the geometry shader (`gl_Layer`,
  `gl_PrimitiveID`) gets them in built-in enum order, which can differ from the order of the geometry outputs. Not
  hit by any test.
- The vertex to geometry link is not touched.
- The variant is compiled at each `createPipeline` that needs it (the DXIL blob cache, when on, avoids the dxc run).

Repro and check: `test_driver` `checkUnreadVaryings` (`textured.vert` writes `vUv`, new `tests/shaders/frag_coord.frag`
reads only `gl_FragCoord`, offscreen RGBA8, red left half and green right half). With the masking switched off for one
build, d3d12 fails with `CreateGraphicsPipelineState failed (0x80070057)` (log
`pipeline-fixes-d3d12-before.log`); with it on, it passes.

HDRToneMappingCS11 on d3d12 without the `Tex * 0.0` workaround: a copy of the sample in the session scratch folder,
with `DumpToTexture.frag` minus the `Tex * 0.0` term and minus the `in vec2 Tex` declaration, packed again with
`bindings/zenc/tools/shaderpack.py`, and `media` linked to `tutorials/dx11/media`. Run headless d3d12,
`frames 30 time 1.0 bloom 1 blur 1 --shot`: no error in the log, the dump pass runs, and the PNG is byte-identical to
the unmodified sample's. The tutorial files were not changed; the workaround can be removed from
`DumpToTexture.frag` and its note in docs/PORTING.md ("driver limitation, not changed") updated by whoever owns the
tutorials.

## 2. Pipelines without a fragment shader

GL and Vulkan refused a pipeline with no fragment shader; D3D12 accepted it. Depth-only pipelines (shadow maps,
depth pre-pass) are legal on all three.
- `PipelineDesc::fragmentShader` documented as optional in `Types.h`.
- Vulkan: the fragment stage is added to `pStages` only when there is one; a given handle that is not valid is still
  refused.
- GL: only an invalid given handle is refused; a missing one links with the empty fragment shader that feedback
  pipelines already used (ES 3.0 and WebGL need a fragment shader). On ES the empty shader now uses the version of the
  context's shaders (300, 310 or 320 es): ES links only shaders of one version, and the GLES build failed with "all
  shaders must use same shading language version".
- `test_driver` `checkDepthOnly`: a pipeline with no fragment shader and no colour target draws a half-screen wedge at
  z 0.5 into a cleared `Depth32F`; the depth is read back through the depth probe (0.5 inside, 1.0 outside, nothing
  in between).

## Results

test_driver headless (logs `pipeline-fixes-*.log`; d3d12 and vulkan through `run-d3d12.sh`):

| backend | before | after |
|---|---|---|
| d3d12 | 1165/0/2 | 1175/0/2 |
| vulkan | 1252/0/0 | 1262/0/0 |
| gl | 1206/0/0 | 1216/0/0 |
| gl web | (not recorded) | 942/0/1 |
| gles (`build-gles`) | (not recorded) | 1173/0/1 |
