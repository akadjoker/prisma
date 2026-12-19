# D3D12: geometry shaders (2026-12-19, branch d3d12, uncommitted)

## Approach
- Upstream SPIRV-Cross fixed the `gl_in` problem: `f522b9b3` "HLSL: Resolve gl_in[i].gl_Position in geometry shaders"
  (PR #2692, merged in `89a02c19`). `gl_in[i].gl_Position` is now written as `gl_PositionIn[i]`, the static array the
  HLSL entry point fills from `stage_input[i]`. Related upstream commits taken with it: `5997436b` (input struct of a
  geometry shader that reads no input), `ebc18cc7` (one copy loop for per-vertex inputs).
- `external/SPIRV-Cross` bumped from `f11ba9f0` (vulkan-sdk-1.4.363.0) to `41c2648c` (upstream `main`, 140 commits,
  `vulkan-sdk-1.4.370.0-3-g41c2648c`). No fork, no SPIR-V rewrite. The bump also brings HLSL hull/domain shader output
  (tessellation); not enabled here, `createShader` still refuses tesc/tese.
- `D3D12Driver.cpp`: `caps_.geometryShaders = true` (device at feature level 12.0). Root signature unchanged: all tables
  are `VISIBILITY_ALL`, no `DENY_GEOMETRY_SHADER_ROOT_ACCESS`; only the base vertex/instance constants are vertex-only,
  which a geometry shader does not read. `createPipeline` already set `state.GS` and the flip on the last stage.
- `D3D12Hlsl.cpp`: upstream still flips `gl_Position.y` for `flip_vert_y` only at the return of `geom_main`, after every
  `Append`, so a geometry shader drawing to a texture target came out unflipped. The generated text now gets
  `stage_output.gl_Position.y = -stage_output.gl_Position.y;` before each `geometry_stream.Append(stage_output);`, only
  for geometry shaders with `flipY` that write `gl_Position` (same rule as the ES clip-space fix before `EmitVertex()` in
  `cmake/ShaderHeader.cmake`). `CompilerHLSL::emit_instruction` is private, so there is no hook for a subclass.
- `tests/test_driver.cpp`: the d3d12 skip of the geometry block is removed.

## HLSL checked (build/spirv-cross/spirv-cross --hlsl --shader-model 60)
- points.geom: `point SPIRV_Cross_Input stage_input[1]`, `TriangleStream`, `[maxvertexcount(4)]`, `RestartStrip()`.
- adjacency.geom: `triangleadj ... stage_input[6]`, `gl_PositionIn[i]` in a loop, `[maxvertexcount(3)]`.
- Tutorial13.geom: `triangle ... stage_input[3]`, `gl_PositionIn`, `gTex[3]`, `gNorm[3]` in one copy loop,
  `[maxvertexcount(12)]`, outputs `TEXCOORD0/1` + `SV_Position`.
- Not used by prisma tests: line input/output, `gl_PrimitiveIDIn`, `gl_Layer`, `gl_ViewportIndex` (not checked).

## Results
- test_driver headless d3d12: 1165 checks, 0 failed, 2 skipped (before 1144/0/3); the geometry block runs and passes.
  Skips left: multiple windows, tessellation. Log d3d12-geometry-d3d12.log.
- vulkan: 1252/0/0 (unchanged), log d3d12-geometry-vulkan.log. gl: 1206/0/0 (unchanged), log d3d12-geometry-gl.log.
- Tutorial 13 (zenc, `frames 1 time 1.0`, 800x600, into an sRGB texture target then copied to the window), PIL:
  - d3d12 vs vulkan, explode 0: max delta 220, 34 pixels differ (32 above 8) of 480000.
  - d3d12 vs vulkan, explode 5: max delta 187, 98 pixels differ (49 above 8).
  - vulkan explode 0 vs explode 5: 44813 pixels differ (the geometry shader moves the faces).
  - gl vs vulkan (older shot of the tutorials agent): max 168, 984 pixels differ.
  Shots: docs/notes/tutorials/t13-d3d12.png, t13-vulkan.png, t13-explode5-d3d12.png, t13-explode5-vulkan.png.
- Tutorial13.cs still has a SKIP message for backends without a geometry stage that names Direct3D 12; it is not hit any
  more (the check is on the cap). Not edited here (tutorials belong to the tutorials work).
