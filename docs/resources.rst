Resources
=========

Every ``create`` function returns a typed handle, released with
``Driver::destroy``.

Buffers
-------

``BufferDesc`` has a ``usage`` (``Vertex``, ``Index``, ``Uniform``, ``Storage``,
``Indirect``), a ``size``, optional initial ``data``, an ``update`` hint
(``Static``, ``Dynamic``, ``Stream``) and, for index buffers, ``indexFormat``.

``updateBuffer(handle, offset, data, size)``
   Copies new contents into a range.

``replaceBuffer(handle, data, size)``
   Replaces the contents from offset 0, for data that is written whole each time.
   The bytes past ``size`` are undefined afterwards, and draws recorded before keep
   their data. Vulkan writes straight into memory the GPU is not reading, with no
   copy of its own in between; OpenGL does not copy the rest of a ``Stream`` buffer
   to its next version. Not allowed inside a render pass.

   After it, ``updateBuffer`` and ``mapBuffer`` of a part of the buffer are errors
   that change nothing, until the next ``replaceBuffer`` or an ``updateBuffer`` or
   ``mapBuffer`` of the whole buffer. Direct3D 12 and Null take ``replaceBuffer``
   as an ``updateBuffer`` and do not check this.

``mapBuffer(handle, offset, size)`` / ``unmapBuffer``
   The same without an intermediate copy. The previous contents of the range are
   lost, so write all of it, then unmap in the same frame before any other use of
   the buffer. Not allowed inside a render pass.

``copyBuffer``
   Copies between buffers.

``fillBuffer(handle, offset, size, value)``
   Writes a 32-bit value over a range. Offset and size are multiples of four. Not
   allowed inside a render pass.

``bufferAddress``
   GPU address of the contents (``Caps::bufferAddress``). ``Dynamic`` and
   ``Stream`` buffers move when updated, replaced or mapped, so ask again after each
   of those.
   A buffer stays where it is once the GPU may have written it. A draw or dispatch
   whose shader writes through addresses counts as writing every buffer whose
   address was taken before it was recorded.

Textures
--------

``TextureDesc`` describes type (2D, 2D array, cube, cube array, 3D), format, size,
``mipLevels``, ``samples`` and ``usage``:

=========================  ====================================================
Usage flag                 Meaning
=========================  ====================================================
``kTextureSampled``        Read by shaders
``kTextureRenderTarget``   Drawn into
``kTextureStorage``        Read and written by shaders
``kTextureTransient``      Contents exist only inside a render pass
``kTextureAliasable``      Others may share its memory (see below)
=========================  ====================================================

A transient texture is a render target with one mip and no data; its passes never
load it and nothing else may access it. With ``Caps::memorylessTargets`` it takes
no memory.

A texture with more than one of ``samples`` is a 2D render target with one mip and
no data. With ``Caps::sampledMultisample`` it may also be ``kTextureSampled``: a
shader declares it as ``sampler2DMS`` and reads one sample with ``texelFetch``, for
a resolve of its own. The sampler given to ``bindTexture`` has no effect. OpenGL ES
needs 3.1, and WebGL does not have it.

Formats include 8, 16 and 32-bit colour, depth and depth-stencil, and the
compressed BC, ETC2/EAC and ASTC families (``Caps::textureBC``,
``textureETC2``, ``textureASTC``). See ``TextureFormat`` in ``Types.h``.

``updateTexture``, ``updateTextureRegion``
   Upload a whole mip of a layer, or a ``TextureRegion`` of it.

``generateMipmaps``, ``copyTexture``, ``clearDepth``
   Mip chain generation, copies between textures, and clearing a depth target
   outside a render pass.

Views
~~~~~

``createTextureView(source, format)`` reads and writes the same contents as
another format (``Caps::textureViews``). The format must be listed in the source's
``viewFormats``. The contents live until the source and all views are destroyed.

Shared memory
~~~~~~~~~~~~~

``TextureDesc::alias`` places a render target or storage texture in the memory of
another, for textures used in different parts of a frame. Writing one makes the
contents of the other undefined. Create the first one with ``kTextureAliasable``.
Without that flag or ``Caps::memoryAliasing`` each texture has its own memory, with
the same rules.

Preparing from another thread
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

``prepareTexture(desc)`` may be called from any thread to allocate the image ahead
of the matching ``createTexture``. What is not taken within thirty seconds is
freed. It does nothing on backends without such a step.

Bindless access
~~~~~~~~~~~~~~~

With ``Caps::bindless``, ``bindlessIndex`` gives the index of a texture or sampler
in descriptor set 4. Index 0 is a black 2D texture and a linear sampler, and is
also what is returned without the capability.

Samplers
--------

``SamplerDesc``: minification, magnification and mip filters, address mode per
axis, ``maxAnisotropy`` and depth comparison (``compare``, ``compareOp``).

Memory budget
-------------

``memoryUsage()`` returns the budget and the current usage in bytes. With
``Caps::memoryBudget`` the budget is the one the system grants; without it, it is
an estimate, or 0 when unknown.
