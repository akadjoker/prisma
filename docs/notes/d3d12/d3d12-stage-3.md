# D3D12 stage 3 (2026-12-19)

Work in /media/projectos/projects/cpp/prisma, branch `d3d12`, nothing committed. Only `build/` was used.

## Result (all runs through run-d3d12.sh, hidden, rc 0)
| backend | before | after |
|---|---|---|
| d3d12 | 819 checks, 0 failed, 8 skipped | 989 checks, 0 failed, 8 skipped |
| vulkan | 1172 / 0 / 0 | 1175 / 0 / 0 |
| gl (`headless`) | 1130 / 0 / 0 | 1133 / 0 / 0 |
The three extra checks on each backend are the indirect base-vertex and base-instance probe added to the "base vertex and
base instance" block of test_driver (two checks per draw call, plus one validity check). They pass on all three.
`VKD3D_DEBUG=err` prints nothing (d3d12-stage-3-vkd3d-err.log). `example_triangle d3d12` is byte-identical to
`example_triangle vulkan` (`cmp`). `-DPRISMA_D3D12=OFF` configures and builds prisma, test_driver, test_null_driver and
example_triangle; build/ was switched back to ON.
Logs: d3d12-stage-3-{d3d12,vulkan,gl}-before.log, -after.log, -final.log (final = after the probe was added).

## What works now
- Compute: createComputePipeline, beginComputePass, endComputePass, dispatch, dispatchIndirect, bindStorageBuffer (UAV
  table, u<slot> space2), bindStorageTexture (u<slot> space3), storage access from graphics stages (caps
  storageBuffersInGraphics and storageWritesInGraphics), UAV barriers following VulkanDriver::trackDispatch.
  caps.compute is on.
- Indirect draws: drawIndirect, drawIndexedIndirect and the two Count variants through ExecuteIndirect (caps
  indirectDraw and indirectCount). Base vertex and base instance reach the vertex shader correctly (root parameter 6),
  checked by the new probe.
- Queries: createQuery, destroy, beginQuery, endQuery, queryResult for occlusion (binary occlusion heap) and timestamps
  (timestamp heap, begin and end written with EndQuery). caps.occlusionQueries and timerQueries are on.

## Skips
Removed: queries (`skipIf` and its guard flag).
Remaining (8): checkMemoryUsage (stage 4), checkPipelineExtras (graphics spec constants, dual source, sample shading),
specialization constants block (graphics), compute specialization constants (NEW: that block did not run before because
caps.compute was false; createComputePipeline refuses spec constants with a log), multiple windows, geometry shaders,
tessellation, checkBlobCache.
- Geometry shaders: not removed. SPIRV-Cross HLSL declares `static float4 gl_PositionIn[]` for the input but the body
  from glslang still reads `gl_in[i].gl_Position`, so dxc says "use of undeclared identifier 'gl_in'" (points.geom and
  adjacency.geom). The HLSL backend only handles the non-block form that dxc emits (`backend.force_gl_in_out_block` is
  set for mesh shaders only). caps.geometryShaders is false and createPipeline refuses a geometry stage.
- Tessellation: `CompilerHLSL::emit_hlsl_entry_point` has no tessellation case (no [domain], [outputcontrolpoints],
  patch constant function), so hull and domain shaders cannot be written. createShader refuses tesc and tese with a log;
  caps.tessellation is false.

## Decisions the plan did not make
- Indirect draws: D3D12 SV_VertexID/InstanceID are 0-based, base values come through root parameter 6, and
  ExecuteIndirect can only feed root constants from the argument buffer. A small compute shader (own root signature with
  root SRV, root UAV and 5 root constants, created the first time an indirect draw is used) rewrites the user's arguments
  (any stride) into a per-frame 1 MB scratch ring (internal buffer, dedicated buffer when it does not fit) with the
  layout {firstVertex/baseVertex, firstInstance, D3D12 draw args}, 24 or 28 bytes per command. The command signatures
  are [CONSTANT(root param 6, 2 values), DRAW|DRAW_INDEXED]. `baseDirty_` is set after ExecuteIndirect.
- Storage reflection (which slots a shader uses, which are NonWritable, storage images) comes from the SPIR-V through
  SPIRV-Cross (`ShaderReflection` in D3D12Hlsl.h) instead of ShaderDesc::bindings.
- Storage buffers are raw UAVs with `storageBufferOffsetAlignment = 256`; `maxComputeStorageBuffers` 11,
  `maxComputeStorageTextures` 8 (root table sizes 16 and 8), `maxComputeOutputResources` 19.
- bindStorageBuffer with the same buffer, offset and size as the current binding does not dirty the table (a frame with
  thousands of draws would otherwise overflow the frame descriptor heap).
- Queries: slot freed at once on destroy (in-order queue); resolves recorded at endFrame and flushFrame before Close;
  queryResult(wait) flushes the frame.
- The compute descriptors are created in the frame heap (`allocateFrameViews`), not with `allocateViews`, because
  `operationImmediate_` is only reset in beginOperation.

## Still stubbed
Mesh and task shaders, drawFeedback, ray queries and acceleration structures, bindless, swapchains, command lists,
memoryUsage, specialization constants (graphics and compute), tessellation, geometry shaders, Int1010102Norm, ETC2 and
ASTC, a second window.

## Not tested
Base vertex and base instance through indirect draws are checked with one command per call (drawCount 1). With
drawCount above 1 the existing tests check pixels (halves of a mesh, strides) but not non-zero firstVertex, baseVertex or
firstInstance in each command.

Update 2026-12-19: the indirect rewrite compute pass and its scratch ring described above were removed (SM 6.8 instead); see d3d12-stage-3-fixes.md.
