# D3D12 stage 1a review (Opus, 2026-12-19): FIX NEEDED, apply after stage 2

Critical
1. retire() records fenceValue_+1, but uploadNow() signals mid-frame: an object destroyed in a frame can be freed while the
   GPU still uses it (destroy X, then createBuffer with data in the same frame). Fix: pending marker, set to the value
   endFrame/flushFrame really signals.
2. updateBuffer/map+unmap of a bound uniform buffer moves it to COPY_DEST; uniformDirty_ stays false and beginRenderPass
   keeps uniform bindings (as Vulkan) -> CBV read in COPY_DEST, stale data. Fix: mark bindings dirty whenever transition()
   moves a buffer out of its bind state (at least in beginRenderPass and recordUpload).
Important
3. Destructor dlclose()s d3d12 before nullHeap_, immediateAllocator_, immediateList_ are released.
4. Destructor waitIdle() with null queue_/fence_ after a failed init.
5. Buffers decay to COMMON after each ExecuteCommandLists; tracked state is stale (vkd3d ignores StateBefore, Windows
   debug layer will not). Reset touched buffers to COMMON after every submit.
6. SV_VertexID/SV_InstanceID lack base vertex/instance while caps say baseVertex/baseInstance: use SPIRV-Cross
   support_nonzero_base_vertex_base_instance + SPIRV_Cross_VertexInfo root constants, or report false.
7. Windows: dxc GUIDs only defined under #ifndef _WIN32 (link fails); dxil.dll must sit next to dxcompiler.dll.
8. map/unmap: one map at a time, frame-only, pendingMap_ survives present, no passActive_ check. Per-buffer map state.
9. -fexceptions island + std::string/vector in D3D12Hlsl.cpp breaks prisma CLAUDE.md: needs the user's OK.
Minor: push blocks with arrays throw in SPIRV-Cross; dlerror() not logged; full upload ring drops the update (fall back to
uploadNow); committed upload + wait per createBuffer; no optimized clear value; destructor hard-codes frames_[0..1];
PRISMA_TEST_D3D12 unused in examples, triangle.cpp:35 comment; docs/ gitignored so PORTING.md is not in the repo.
Visual checks to add: cull back + CCW triangle on both backends; two passes with updateBuffer of a bound UBO between.
