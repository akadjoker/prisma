Changelog
=========

Next
----

* ``requestReadback`` and ``requestBufferReadback`` reuse the buffers of destroyed
  readbacks of the same size (at most 8, 64 MiB) instead of creating one at each call.
* The Vulkan loader is opened at run time and no longer linked. On a machine without
  Vulkan a program starts and can use another backend; ``createDriver`` with
  ``DriverType::Vulkan`` returns null with ``DriverError::LoaderFailed``.
* A ``sampler2DShadow`` that one stage only declares no longer breaks the link of an
  OpenGL pipeline: samplers a stage never reads are left out of its GLSL.
* ``gl_PointCoord`` runs the same way on OpenGL and Vulkan also when drawing into a
  texture; there Vulkan drew sprites upside down.
* ``QueryType::Samples`` (``Caps::sampleQueries``) counts the samples that passed.
* ``Caps::deviceName``, ``deviceVendor`` and ``softwareDevice`` tell what draws. Vulkan
  logs a message when it falls back to a CPU device because the graphics card cannot
  present to the window.
* ``Caps::windowFragCoordFromTop`` tells which way ``gl_FragCoord.y`` runs in the window.
* Shaders can read textures with several samples (``Caps::sampledMultisample``): create them with
  ``kTextureSampled`` and use ``sampler2DMS``.
* Vulkan render targets and storage textures get memory of their own when the driver prefers
  it. A scene with shadow maps and 4x MSAA takes 28% less time on a GTX 1050 Ti. A texture
  others name in ``TextureDesc::alias`` now needs ``kTextureAliasable``; without it they still
  work but share no memory.
* OpenGL shaders are optimized with ``spirv-opt`` when CMake finds it.
* OpenGL sends small neighbouring writes of ``updateBuffer`` together, and no longer copies the
  part of a ``Stream`` buffer that was never written.
* Vulkan no longer takes a storage buffer that shaders only read (``readonly`` in GLSL) for one
  the GPU wrote. Each ``updateBuffer`` of such a buffer cost a new staging buffer, a copy and
  two barriers; now it costs as much as for a uniform buffer.
* Vulkan no longer misses the writes of a pipeline bound after another of the same bindings
  that only reads the buffer. A later ``updateBuffer`` of a ``Dynamic`` buffer lost what the
  GPU had written.
* OpenGL writes a buffer with a copy once a copy or a shader has written it (Storage and
  Indirect buffers always, a Uniform buffer also once ``readBuffer`` read it). NVIDIA's driver
  (580.196) loses the ``glBufferSubData`` of such a buffer, without a GL error.
* Vulkan keeps what a shader writes through ``bufferAddress``: a partial ``updateBuffer`` or
  ``mapBuffer`` of a ``Dynamic`` or ``Stream`` buffer lost it.
* Vulkan no longer updates in place a buffer whose address was taken: commands recorded or in
  flight that read it saw the new bytes. Its address now changes, as documented.
* Vulkan threads that record command lists may call ``bufferAddress``: what it reads is no
  longer written by the other threads without synchronization.
* The null driver takes shaders that only have SPIR-V.
* Newest containers, math and zen_plataform.
* Vulkan images and buffers over 16 MiB get their own memory. Before, 2048x2048 images with
  mips left a third of each 64 MiB block unused.
* Vulkan refuses a vertex, tessellation, geometry or fragment shader with writable storage on
  a device without the stores feature of that stage, which was invalid Vulkan. Declare what a
  shader only reads ``readonly``. New ``Caps::storageWritesInVertexStages``.
* OpenGL takes ``flat`` varyings from the first vertex of the primitive, as Vulkan and
  Direct3D 12 do. It took the last one. OpenGL ES and WebGL still do.
* Vulkan no longer enables ``VK_EXT_swapchain_colorspace`` when the platform asks for no
  ``VK_KHR_surface``, which it depends on: the validation layer reported it at each off-screen
  start.
* New ``Driver::replaceBuffer`` replaces the whole contents of a buffer, for data written anew
  each time. Vulkan writes it once, into memory the GPU is not reading, where ``updateBuffer``
  writes a copy of its own first; OpenGL does not copy the rest of a ``Stream`` buffer to its
  next version. Until the whole buffer is written again, updates and mappings of a part are
  refused. Also in the zenc binding (``zp_buffer_replace_*``).
* Vulkan keeps a copy of a ``Dynamic`` or ``Stream`` buffer only once there is something to
  keep: a buffer created without data has none until the first ``updateBuffer`` or
  ``mapBuffer``, and ``replaceBuffer`` frees it.

v0.1.0
------

First release.

* One ``Driver`` interface over OpenGL 4.6, OpenGL ES 3, Vulkan 1.3, Direct3D 12
  and a Null backend.
* Direct3D 12 takes HLSL or DXIL shaders directly, besides SPIR-V.
* Six tutorials and documentation in ``docs/``.
* Packages for Linux x64 and for Windows x64 (MinGW-w64), and a zip with the
  tutorials to run on Windows.

Not verified: OpenGL in the release build, Android, web, and Windows on a real
GPU.
