HLSL and DXIL (Direct3D 12)
===========================

With the Direct3D 12 backend a shader can be given in Direct3D's own language,
without SPIR-V:

.. code-block:: cpp

   ShaderDesc desc;
   desc.stage = ShaderStage::Vertex;
   desc.hlsl = source;          // HLSL text
   desc.entryPoint = "VSMain";  // "main" when left out
   ShaderHandle shader = driver->createShader(desc);

``desc.dxil`` and ``desc.dxilSize`` take DXIL compiled beforehand (for example
with ``dxc``); it takes precedence over ``hlsl``. The container must keep its
reflection data. ``bindings`` is not needed: the driver reads from the compiled
shader what it uses.

The other backends refuse these fields. To write a shader once for every backend,
use GLSL and the build step in :doc:`pipelines`.

Registers
---------

========================  ==========================  =============================
Resource                  Declare                     Bound with slot N
========================  ==========================  =============================
Constant buffer           ``register(bN, space0)``,   ``bindUniformBuffer(N, ...)``
                          N from 0 to 11
Texture and its sampler   ``register(tN, space1)``,   ``bindTexture(N, ...)``
                          ``register(sN, space1)``,
                          N from 0 to 31
Storage buffer            ``RWByteAddressBuffer``,    ``bindStorageBuffer(N, ...)``
                          ``register(uN, space2)``,
                          N from 0 to 10
Storage texture           ``RWTexture*``,             ``bindStorageTexture(N, ...)``
(compute only)            ``register(uN, space3)``,
                          N from 0 to 7
Push constants            ``cbuffer`` in              ``setPushConstants``
                          ``register(b0, space15)``,
                          at most 128 bytes
========================  ==========================  =============================

* A buffer that is only read is also a ``RWByteAddressBuffer``.
  ``StructuredBuffer``, ``ByteAddressBuffer``, ``RWStructuredBuffer`` and typed
  buffers are refused.
* Vertex attribute ``location`` N is the semantic ``TEXCOORDN``.
* ``#include`` is not resolved: give the whole source.
* There are no specialization constants; use ``#define``.
* The shaders of one pipeline are either all HLSL/DXIL or all SPIR-V.

Conventions
-----------

These shaders behave as in Direct3D: clip space ``y = 1`` is the top row and
``v = 0`` the top of a texture, for the window and for textures drawn into.
Matrices are packed by columns unless the source says otherwise. ``SV_VertexID``
and ``SV_InstanceID`` do not include the base vertex or first instance.

This differs in one case from the SPIR-V shaders on the same backend: a texture
drawn by SPIR-V shaders is stored the other way up. Do not rely on both giving the
same orientation in textures.

Shader model
------------

HLSL text is compiled for the highest shader model the device reports. The
compiled result is kept through ``DriverDesc::blobCache``, when the
``dxcompiler`` in use gives its version.

Errors
------

``createShader`` returns an invalid handle and logs the compiler's message, or the
resource that does not fit the table above, or that the shader is not of the stage
in ``ShaderDesc::stage``.
