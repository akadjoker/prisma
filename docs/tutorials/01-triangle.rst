1. A triangle
=============

Source: ``examples/tutorials/01_triangle/``.

The program opens a window and draws one triangle with a colour at each corner.
Drawing takes three things: the data, a pipeline that says how to draw it, and a
frame that issues the draw.

Vertices
--------

A **vertex buffer** is memory the GPU reads the corners from. Here each corner is
a position (``x``, ``y``) and a colour. Positions run from -1 to 1 across the
window, with ``y`` pointing up.

.. code-block:: cpp

   // clang-format off
   const float vertices[] = {
   //   x      y      r     g     b
        0.0f,  0.7f,  1.0f, 0.0f, 0.0f,
       -0.7f, -0.7f,  0.0f, 1.0f, 0.0f,
        0.7f, -0.7f,  0.0f, 0.0f, 1.0f,
   };
   // clang-format on
   BufferDesc bufferDesc;
   bufferDesc.size = sizeof(vertices);
   bufferDesc.data = vertices;
   const BufferHandle vertexBuffer = driver->createBuffer(bufferDesc);

``createBuffer`` returns a **handle**, a small value that names the buffer. All
resources work this way (see :doc:`../resources`).

Shaders
-------

A **shader** is a program that runs on the GPU. The **vertex shader** runs once
per corner and says where it goes:

.. code-block:: glsl

   #version 450

   // One vertex of the buffer: the locations match the attributes of the pipeline.
   layout(location = 0) in vec2 aPosition;
   layout(location = 1) in vec3 aColor;

   layout(location = 0) out vec3 vColor;

   void main()
   {
       vColor = aColor;
       // x goes from -1 (left) to 1 (right), y from -1 (bottom) to 1 (top).
       gl_Position = vec4(aPosition, 0.0, 1.0);
   }

The **fragment shader** runs for each pixel inside the triangle and gives its
colour. The values the vertex shader writes are blended between the corners.

.. code-block:: glsl

   #version 450

   layout(location = 0) in vec3 vColor;

   layout(location = 0) out vec4 oColor;

   void main()
   {
       oColor = vec4(vColor, 1.0);
   }

Shaders are compiled when the program is built. In CMake,
``prisma_shaders(target triangle.vert triangle.frag)`` produces the headers
``triangle.vert.h`` and ``triangle.frag.h``, with the objects ``triangle_vert``
and ``triangle_frag`` (see :doc:`../pipelines`).

Pipeline
--------

A **pipeline** puts together the two shaders and the layout of the vertex buffer:
how many bytes each vertex takes (the *stride*) and where each ``location`` of the
vertex shader is found inside it.

.. code-block:: cpp

   const ShaderHandle vertex = driver->createShader(shaderDesc(triangle_vert, driver->caps()));
   const ShaderHandle fragment = driver->createShader(shaderDesc(triangle_frag, driver->caps()));

   PipelineDesc pipelineDesc;
   pipelineDesc.vertexShader = vertex;
   pipelineDesc.fragmentShader = fragment;
   // One vertex buffer, five floats per vertex.
   pipelineDesc.vertexBuffers[0].stride = sizeof(float) * 5;
   pipelineDesc.vertexBufferCount = 1;
   // location 0: the position, the first two floats.
   pipelineDesc.attributes[0].location = 0;
   pipelineDesc.attributes[0].format = VertexFormat::Float2;
   pipelineDesc.attributes[0].offset = 0;
   // location 1: the colour, the next three.
   pipelineDesc.attributes[1].location = 1;
   pipelineDesc.attributes[1].format = VertexFormat::Float3;
   pipelineDesc.attributes[1].offset = sizeof(float) * 2;
   pipelineDesc.attributeCount = 2;
   const PipelineHandle pipeline = driver->createPipeline(pipelineDesc);

The frame
---------

Everything drawn goes between ``beginFrame`` and ``endFrame``, inside a **render
pass**. A default ``RenderPassDesc`` clears the window and draws to it.
``present`` shows the result.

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
       driver->draw(3, 0);
       driver->endRenderPass();

       app.capture(); // only for the "save" argument
       driver->endFrame();
       driver->present();
   }

At the end, what was created is destroyed:

.. code-block:: cpp

   driver->destroy(pipeline);
   driver->destroy(fragment);
   driver->destroy(vertex);
   driver->destroy(vertexBuffer);
   return app.close();

Next: :doc:`02-quad`.
