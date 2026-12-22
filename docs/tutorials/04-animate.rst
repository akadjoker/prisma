4. Movement with push constants
===============================

Source: ``examples/tutorials/04_animate/``.

The coloured quad of :doc:`02-quad` now turns. Its vertex buffer stays the same:
only an angle changes from frame to frame, and the vertex shader rotates the
corners with it.

**Push constants** are the simplest way to give a shader a few values: no buffer
is needed. They are declared in a ``push_constant`` block:

.. code-block:: glsl

   #version 450

   layout(location = 0) in vec2 aPosition;
   layout(location = 1) in vec3 aColor;

   // Filled by setPushConstants.
   layout(push_constant) uniform Spin
   {
       float uAngle;
       float uAspect; // width / height of the window
   } spin;

   layout(location = 0) out vec3 vColor;

   void main()
   {
       const float c = cos(spin.uAngle);
       const float s = sin(spin.uAngle);
       const vec2 turned = vec2(c * aPosition.x - s * aPosition.y, s * aPosition.x + c * aPosition.y);
       vColor = aColor;
       // Dividing x by the aspect keeps the square square in a wide window.
       gl_Position = vec4(turned.x / spin.uAspect, turned.y, 0.0, 1.0);
   }

On the C++ side, a struct with the same members in the same order:

.. code-block:: cpp

   // The same members, in the same order, as the push_constant block of spin.vert.
   struct Spin
   {
       float angle;
       float aspect;
   };

It is filled every frame and sent with ``setPushConstants``, after the pipeline
is bound:

.. code-block:: cpp

   while (app.running())
   {
       Spin spin;
       spin.angle = static_cast<float>(app.frame) * 0.02f; // radians
       spin.aspect = static_cast<float>(app.width) / static_cast<float>(app.height);

       driver->beginFrame();

       RenderPassDesc pass; // no targets: draws to the window and clears it
       pass.clearColor[0] = 0.1f;
       pass.clearColor[1] = 0.1f;
       pass.clearColor[2] = 0.15f;
       driver->beginRenderPass(pass);
       driver->bindPipeline(pipeline);
       driver->setPushConstants(0, &spin, sizeof(spin));
       driver->bindVertexBuffer(0, vertexBuffer, 0);
       driver->bindIndexBuffer(indexBuffer);
       driver->drawIndexed(6, 0); // 6 indices, starting at the first
       driver->endRenderPass();

       app.capture(); // only for the "save" argument
       driver->endFrame();
       driver->present();
   }

The limits: at most 128 bytes, and the members must be ``float``, ``int``,
``uint`` or ``bool`` scalars. Vectors and matrices go in a uniform buffer, shown
next.

Next: :doc:`05-cube`.
