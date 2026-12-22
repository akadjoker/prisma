2. A quad and an index buffer
=============================

Source: ``examples/tutorials/02_quad/``.

The GPU draws triangles, so a rectangle is two of them. They share two corners.
An **index buffer** lets each corner be stored once: it is a list of vertex
numbers, three per triangle.

.. code-block:: cpp

   // The four corners, each stored once.
   // clang-format off
   const float vertices[] = {
   //   x      y      r     g     b
       -0.6f,  0.6f,  1.0f, 0.0f, 0.0f, // 0: top left
       -0.6f, -0.6f,  0.0f, 1.0f, 0.0f, // 1: bottom left
        0.6f, -0.6f,  0.0f, 0.0f, 1.0f, // 2: bottom right
        0.6f,  0.6f,  1.0f, 1.0f, 0.0f, // 3: top right
   };
   // Two triangles, as positions in the list above.
   const std::uint16_t indices[] = {
       0, 1, 2,
       0, 2, 3,
   };
   // clang-format on
   BufferDesc vertexDesc;
   vertexDesc.size = sizeof(vertices);
   vertexDesc.data = vertices;
   const BufferHandle vertexBuffer = driver->createBuffer(vertexDesc);

   BufferDesc indexDesc;
   indexDesc.usage = BufferUsage::Index;
   indexDesc.indexFormat = IndexFormat::UInt16; // matches std::uint16_t
   indexDesc.size = sizeof(indices);
   indexDesc.data = indices;
   const BufferHandle indexBuffer = driver->createBuffer(indexDesc);

The index buffer has ``usage`` ``Index``, and ``indexFormat`` gives the size of
each number. ``UInt16`` reaches 65535; use ``UInt32`` for larger meshes.

To draw, bind it and call ``drawIndexed`` with the number of indices:

.. code-block:: cpp

   while (app.running())
   {
       driver->beginFrame();

       RenderPassDesc pass; // no targets: draws to the window and clears it
       pass.clearColor[0] = 0.1f;
       pass.clearColor[1] = 0.1f;
       pass.clearColor[2] = 0.15f;
       driver->beginRenderPass(pass);
       driver->bindPipeline(pipeline);
       driver->bindVertexBuffer(0, vertexBuffer, 0);
       driver->bindIndexBuffer(indexBuffer);
       driver->drawIndexed(6, 0); // 6 indices, starting at the first
       driver->endRenderPass();

       app.capture(); // only for the "save" argument
       driver->endFrame();
       driver->present();
   }

The shaders and the pipeline are those of :doc:`01-triangle`.

Next: :doc:`03-texture`.
