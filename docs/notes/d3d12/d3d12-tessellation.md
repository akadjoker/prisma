# D3D12 tessellation (2026-12-20, branch d3d12)

`caps.tessellation` is true on d3d12, with `maxPatchControlPoints` 32. The HLSL hull and domain shaders come from the
upstream SPIRV-Cross we already had (`41c2648c`, `spirv_hlsl.cpp`); no change to the submodule.

## What the driver does

- **Each stage needs the other's execution modes.** SPIR-V from GLSL puts `OutputVertices` on the control stage and
  the domain, spacing, vertex order and point mode on the evaluation stage. An HLSL hull shader needs all of them
  (`[domain]`, `[partitioning]`, `[outputtopology]`, `[outputcontrolpoints]`), and a domain shader needs the patch size
  (`OutputPatch<T, N>`). SPIRV-Cross only completes them from a second entry point in the same module
  (`complete_tessellation_execution_modes`); ours are separate modules. So `createShader` only reflects a tessellation
  shader (`HlslOptions::reflectOnly`) and records its modes (`ShaderReflection::tessellationModes`,
  `tessellationVertices`). `createPipeline` writes each stage with the modes its partner has and it lacks
  (`completeTessellation`, one choice per group as in SPIRV-Cross), plus `tess_input_control_points` =
  `PipelineDesc::patchControlPoints` for the hull's `InputPatch`.
- **Cache per shader.** The DXIL of a tessellation stage is kept in `D3D12Shader::variants`, keyed by flip, patch
  control points and the partner's modes, so pipelines that share the shaders (depth on/off, other targets) compile once.
  With specialization constants or unread outputs the pipeline compiles its own copy, as for the other stages.
- **Unread outputs between every pair of stages.** D3D12 links stages by register. A vertex shader that writes
  `TEXCOORD0, TEXCOORD1, SV_Position` and a hull shader that reads `TEXCOORD0, SV_Position` put `SV_Position` in
  registers 2 and 1, and `CreateGraphicsPipelineState` fails with E_INVALIDARG (vkd3d-proton:
  `vkd3d_validate_shader_io_signatures: Input signature element SV_Position0 (reg 1, mask 0xf) not compatible with
  SV_Position0 (reg 2, mask 0xf)`). The fix of docs/notes/d3d12/d3d12-pipeline-fixes.md (unread outputs become private
  variables) only ran between the last stage and the fragment shader; it now runs between each stage and the next one
  in pipeline order: vertex, hull, domain, geometry, pixel.
- **Domain origin.** prisma's clip space is OpenGL's (y up; Vulkan flips the viewport). The tessellator's domain has to
  follow, or `ccw` in an evaluation shader gives clockwise triangles. The new test showed that Vulkan was wrong already
  (it used the default upper-left origin) and d3d12 behaved the same way; OpenGL was right. Fixes:
  - Vulkan: `VkPipelineTessellationDomainOriginStateCreateInfo` with `VK_TESSELLATION_DOMAIN_ORIGIN_LOWER_LEFT` (core
    1.1, VK_KHR_maintenance2; the state the Vulkan spec added for OpenGL-style clip space, as Zink uses it).
  - d3d12: SPIRV-Cross `tess_domain_origin_lower_left` (reverses `[outputtopology]` for triangles and quads).
- `D3D12Common.h`: `kMaxPatchControlPoints` = 32 (`D3D12_IA_PATCH_MAX_CONTROL_POINT_COUNT` is missing in MinGW's
  headers; the cross build failed on it).

## Test

`tests/test_driver.cpp`, after the notch test (which now also runs on d3d12): triangle patches (3 points) and quad
patches (4 points, `quads` domain), one counter-clockwise shape and one clockwise, back faces culled, to the window and
to an RGBA8 texture (flip path). Each image is compared with the same triangles drawn without tessellation: level 1
pixel for pixel (colour within 2), level 2 the same except pixels on the shape's edge. The plain image must have the
left shapes and nothing on the right. Unread outputs: the vertex shader's `vUnread`, the quad control shader's
`tUnread`, the triangle evaluation shader's `vUnread`. Shaders: `tests/shaders/vary.vert`, `vary_tri.tesc/.tese`,
`vary_quad.tesc/.tese`.

Before the fixes the test failed on Vulkan and d3d12 (front shapes culled, back shapes drawn) and on d3d12 the
pipelines were refused (E_INVALIDARG above).

## Results

- `build` ctest 6/6: gl 1239/0/0, gl web 942/0/1, vulkan 1266/0/0, d3d12 1224/0/1 (the skip is multiple windows).
  Log d3d12-tessellation-ctest.log.
- `build-gles` ctest 4/4: gles 1196/0/1, gles web 942/0/1. Log d3d12-tessellation-gles.log.
- `build-windows` (MinGW): `prisma` builds. Not run on Windows.
