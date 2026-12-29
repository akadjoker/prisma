Rendering
=========

A frame
-------

.. code-block:: cpp

   driver->beginFrame();
   // render passes, compute passes, copies
   driver->endFrame();
   driver->present();

Render passes
-------------

``RenderPassDesc`` names up to 4 colour targets and a depth target, each with mip
and layer, plus optional multisample ``resolves`` and ``depthResolve``. With no
targets the pass draws to the window. ``LoadOp`` (``Load``, ``Clear``,
``DontCare``) and ``StoreOp`` (``Store``, ``Discard``) say what happens to the
contents.

A pass starts with no pipeline, vertex buffer or index buffer bound, and with the
blend constant at zero. Uniform buffers, textures and storage bindings stay bound
from earlier passes.

Inside a pass:

* ``bindPipeline``, ``bindVertexBuffer``, ``bindIndexBuffer``
* ``bindUniformBuffer``, ``bindTexture``, ``bindTextureMip``, ``bindStorageBuffer``
* ``setViewport``, ``setScissor``, ``setStencilReference``, ``setBlendConstants``
* ``setPushConstants``: at most 128 bytes, offset and size multiples of 4. The
  values stay until set again, across pipelines, passes and frames.

Draws
~~~~~

==========================================  ==================================
Method                                      Capability
==========================================  ==================================
``draw``, ``drawIndexed``                   A nonzero ``baseVertex`` needs
                                            ``baseVertex``, a nonzero
                                            ``firstInstance`` ``baseInstance``
``drawIndirect``, ``drawIndexedIndirect``   ``indirectDraw``
``drawIndirectCount``, and indexed          ``indirectCount``
``drawMesh``, ``drawMeshIndirect``          ``meshShaders``
==========================================  ==================================

The argument records are ``DrawIndirectCommand``, ``DrawIndexedIndirectCommand``
and ``DispatchIndirectCommand``.

Transform feedback
~~~~~~~~~~~~~~~~~~

``drawFeedback`` (``Caps::transformFeedback``) runs a vertex-only pipeline outside
any pass and captures its ``feedbackVaryings`` into a buffer.

Compute
-------

.. code-block:: cpp

   driver->beginComputePass();
   driver->bindPipeline(computePipeline);
   driver->bindStorageBuffer(0, buffer, 0, size);
   driver->dispatch(x, y, z);
   driver->endComputePass();

``bindStorageTexture`` binds one mip for reading, writing or both.
``dispatchIndirect`` reads the group counts from a buffer. ``bindTextureMip``
lets a pass sample one mip of a texture while writing another.

Command lists
-------------

With ``Caps::commandLists`` a frame can be recorded on several threads and on
compute or transfer queues.

``createCommandList(queue)``
   Called inside a frame, on the thread that called ``beginFrame``. Reserves the
   next place in the order the commands reach the GPU.

``setCommandList(list)``
   The calling thread records into ``list``. An invalid handle returns to the
   frame's own list.

``waitCommandList(other)``
   The current list starts only after all commands of ``other``.

Rules:

* One thread per list at a time; passes must be closed before ``endFrame``.
* Lists do not draw to windows. Queries and readbacks stay on the frame's list.
* Bindings start empty in each list.
* Resources are created, destroyed and updated on the frame's thread while no other
  thread records.
* The frame's thread creates a worker's lists before the worker uses them.
* Recording threads may call ``bufferAddress``.

``Caps::asyncCompute`` and ``asyncTransfer`` say whether those lists run on queues
of their own; otherwise they run on the graphics queue, in order.

Ray queries
-----------

With ``Caps::rayQuery``, ``createAccelerationStructure`` builds bottom-level
structures from ``RayGeometry`` or top-level ones for up to ``maxInstances``.

* ``buildTopLevel`` places ``RayInstance`` records.
* ``refitBottomLevel`` updates a structure made with ``allowUpdate`` after its
  vertices move; rebuild the top levels that hold it.
* ``bindAccelerationStructure`` binds a top level to set 5 (slots 0 to 3).

These are used outside render passes, on the frame's own list.

Debug groups
------------

``pushDebugGroup`` and ``popDebugGroup`` name ranges of commands for GPU
debuggers.
