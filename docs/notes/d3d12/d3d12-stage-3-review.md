# D3D12 stage 3 review (Opus, 2026-12-19): FIX NEEDED, apply after the stage 2 fixes

Important
1. Root params 4/5 (UAV tables) unset when the pipeline uses no storage (param 5 never for graphics): Tier 2 hardware debug
   layer error on every draw. Fix: persistent null UAV range (16+8) bound to 4 and 5 whenever the root signature is set.
   The tier-1 log ("unbound descriptors are filled with null ones") is wrong; 24 UAVs already exceed Tier 1.
2. indirectDraw / dispatchIndirect: prepareDraw/flushStorage runs before args -> NON_PIXEL_SHADER_RESOURCE / count ->
   INDIRECT_ARGUMENT; an args/count buffer also bound as storage is used in a non-UAV state. Refuse with a log, or copy.
3. The indirect rewrite compute pass is NOT from a reference (rule: no inventing). Reference-backed route: SM >= 6.8,
   SPIRV-Cross emits SV_StartVertexLocation / SV_StartInstanceLocation (spirv_hlsl.cpp:882,890, SM 6.8 block ~7212);
   plain Wicked/Godot command signatures with the user's stride (one per stride), no root constants, no extra dispatch.
   Rewrite only as a fallback below 6.8 -> USER DECISION.
4. acquireScratch: after the 1 MB ring overflows, a committed buffer per draw every frame. Grow the ring at beginFrame.
5. Each indirect draw = PSO switch + dispatch + 2-3 barriers inside the pass (serializes). Batch, or the SM 6.8 route.
Minor: raw UAV NumElements = size/4 truncates (round to 4); Dispatch((drawCount+63)/64) > 65535 groups; graphics shaders with
storage images not refused (param 5 unset); anyStorageFormat ignores typed UAV loads for Read/ReadWrite; add a 2-command
indirect probe with different firstVertex/baseVertex/firstInstance per command; clang-format fails at the stage-2 upload line.
Geometry shaders: fixable only by patching our SPIRV-Cross (map gl_in[i].gl_Position to gl_PositionIn[i]) or a SPIR-V
rewrite; tessellation: SPIRV-Cross HLSL has no hull/domain output (refusal accurate).
Checked OK: trackDispatch hazards, root re-set after rewrite, baseDirty_, scratch alignment and fence reuse, queries.
