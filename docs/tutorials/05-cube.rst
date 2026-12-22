5. A cube: uniform buffers and depth
====================================

Source: ``examples/tutorials/05_cube/``.

A cube has six faces of two triangles. Its vertices are now three-dimensional,
and three new things are needed: a matrix, a depth test and face culling.

Geometry
--------

Each face has four vertices of its own, so that it can have its own colour. The
index buffer of :doc:`02-quad` turns them into triangles.

.. code-block:: cpp

   // Four vertices per face, so that each face has its own colour. Seen from outside the cube,
   // the corners of every face go counter-clockwise.
   // clang-format off
   const float vertices[] = {
   //   x      y      z      r     g     b
       -1.0f, -1.0f,  1.0f,  0.9f, 0.2f, 0.2f, // front (+z), red
        1.0f, -1.0f,  1.0f,  0.9f, 0.2f, 0.2f,
        1.0f,  1.0f,  1.0f,  0.9f, 0.2f, 0.2f,
       -1.0f,  1.0f,  1.0f,  0.9f, 0.2f, 0.2f,

        1.0f, -1.0f, -1.0f,  0.2f, 0.8f, 0.3f, // back (-z), green
       -1.0f, -1.0f, -1.0f,  0.2f, 0.8f, 0.3f,
       -1.0f,  1.0f, -1.0f,  0.2f, 0.8f, 0.3f,
        1.0f,  1.0f, -1.0f,  0.2f, 0.8f, 0.3f,

        1.0f, -1.0f,  1.0f,  0.2f, 0.4f, 0.9f, // right (+x), blue
        1.0f, -1.0f, -1.0f,  0.2f, 0.4f, 0.9f,
        1.0f,  1.0f, -1.0f,  0.2f, 0.4f, 0.9f,
        1.0f,  1.0f,  1.0f,  0.2f, 0.4f, 0.9f,

       -1.0f, -1.0f, -1.0f,  0.9f, 0.8f, 0.2f, // left (-x), yellow
       -1.0f, -1.0f,  1.0f,  0.9f, 0.8f, 0.2f,
       -1.0f,  1.0f,  1.0f,  0.9f, 0.8f, 0.2f,
       -1.0f,  1.0f, -1.0f,  0.9f, 0.8f, 0.2f,

       -1.0f,  1.0f,  1.0f,  0.8f, 0.3f, 0.8f, // top (+y), magenta
        1.0f,  1.0f,  1.0f,  0.8f, 0.3f, 0.8f,
        1.0f,  1.0f, -1.0f,  0.8f, 0.3f, 0.8f,
       -1.0f,  1.0f, -1.0f,  0.8f, 0.3f, 0.8f,

       -1.0f, -1.0f, -1.0f,  0.2f, 0.8f, 0.8f, // bottom (-y), cyan
        1.0f, -1.0f, -1.0f,  0.2f, 0.8f, 0.8f,
        1.0f, -1.0f,  1.0f,  0.2f, 0.8f, 0.8f,
       -1.0f, -1.0f,  1.0f,  0.2f, 0.8f, 0.8f,
   };
   // clang-format on
   std::uint16_t indices[36];
   for (int face = 0; face < 6; ++face)
   {
       const int corners[6] = { 0, 1, 2, 0, 2, 3 };
       for (int i = 0; i < 6; ++i)
           indices[face * 6 + i] = static_cast<std::uint16_t>(face * 4 + corners[i]);
   }

   BufferDesc vertexDesc;
   vertexDesc.size = sizeof(vertices);
   vertexDesc.data = vertices;
   const BufferHandle vertexBuffer = driver->createBuffer(vertexDesc);

   BufferDesc indexDesc;
   indexDesc.usage = BufferUsage::Index;
   indexDesc.indexFormat = IndexFormat::UInt16;
   indexDesc.size = sizeof(indices);
   indexDesc.data = indices;
   const BufferHandle indexBuffer = driver->createBuffer(indexDesc);

The matrix
----------

One 4x4 matrix rotates the cube, moves it away from the eye and applies
perspective. Depth goes from 0 (near) to 1 (far).

.. code-block:: cpp

   // Turns the cube around y (angle), tilts it around x, moves it away from the eye and projects
   // it. The result is stored column by column, as a mat4 in a std140 block expects. Depth goes
   // from 0 at the near plane to 1 at the far plane on every backend.
   static void cubeTransform(float angle, float aspect, float* out)
   {
       const float ca = std::cos(angle);
       const float sa = std::sin(angle);
       const float ct = std::cos(0.5f);
       const float st = std::sin(0.5f);
       const float distance = 7.0f;
       const float nearPlane = 0.1f;
       const float farPlane = 100.0f;
       const float focal = 2.4f; // 1 / tan(half of the vertical field of view)
       const float x = focal / aspect;
       const float y = focal;
       const float z = farPlane / (nearPlane - farPlane);
       const float zw = nearPlane * farPlane / (nearPlane - farPlane);

       // clang-format off
       const float m[16] = {
           x * ca,   y * st * sa,   z * -ct * sa,           ct * sa,
           0.0f,     y * ct,        z * st,                 -st,
           x * sa,   y * -st * ca,  z * ct * ca,            -ct * ca,
           0.0f,     0.0f,          z * -distance + zw,     distance,
       };
       // clang-format on
       for (int i = 0; i < 16; ++i) out[i] = m[i];
   }

Uniform buffer
--------------

A **uniform buffer** is a buffer a shader reads as a block of values that are the
same for every vertex and pixel of a draw. The shader declares it in set 0:

.. code-block:: glsl

   #version 450

   layout(location = 0) in vec3 aPosition;
   layout(location = 1) in vec3 aColor;

   // Uniform blocks live in descriptor set 0; binding is the slot given to bindUniformBuffer.
   layout(set = 0, binding = 0, std140) uniform Scene
   {
       mat4 uTransform;
   };

   layout(location = 0) out vec3 vColor;

   void main()
   {
       vColor = aColor;
       gl_Position = uTransform * vec4(aPosition, 1.0);
   }

The buffer is created ``Dynamic``, because ``updateBuffer`` writes it every frame:

.. code-block:: cpp

   // Room for one mat4; Dynamic because its contents change every frame.
   BufferDesc uniformDesc;
   uniformDesc.usage = BufferUsage::Uniform;
   uniformDesc.update = BufferUpdate::Dynamic;
   uniformDesc.size = sizeof(float) * 16;
   const BufferHandle uniformBuffer = driver->createBuffer(uniformDesc);

Depth and culling
-----------------

Without a **depth test** the faces would cover one another in the order they are
drawn. With it, the window keeps the depth of each pixel and a new pixel is
written only if it is nearer. **Culling** skips the faces seen from behind, which
for a closed solid are never visible.

.. code-block:: cpp

   const ShaderHandle vertex = driver->createShader(shaderDesc(cube_vert, driver->caps()));
   const ShaderHandle fragment = driver->createShader(shaderDesc(cube_frag, driver->caps()));

   PipelineDesc pipelineDesc;
   pipelineDesc.vertexShader = vertex;
   pipelineDesc.fragmentShader = fragment;
   pipelineDesc.vertexBuffers[0].stride = sizeof(float) * 6;
   pipelineDesc.vertexBufferCount = 1;
   pipelineDesc.attributes[0].location = 0;
   pipelineDesc.attributes[0].format = VertexFormat::Float3;
   pipelineDesc.attributes[1].location = 1;
   pipelineDesc.attributes[1].format = VertexFormat::Float3;
   pipelineDesc.attributes[1].offset = sizeof(float) * 3;
   pipelineDesc.attributeCount = 2;
   // The uniform block of the vertex shader, by name, and its slot.
   pipelineDesc.uniformBlocks[0].name = "Scene";
   pipelineDesc.uniformBlocks[0].slot = 0;
   pipelineDesc.uniformBlockCount = 1;
   // A pixel is written only when it is nearer than what is already there.
   pipelineDesc.depthTest = true;
   pipelineDesc.depthWrite = true;
   pipelineDesc.depthCompare = CompareOp::Less;
   // Faces seen from behind are not drawn.
   pipelineDesc.cullMode = CullMode::Back;
   pipelineDesc.frontFace = FrontFace::CounterClockwise;
   const PipelineHandle pipeline = driver->createPipeline(pipelineDesc);

The frame
---------

.. code-block:: cpp

   while (app.running())
   {
       float transform[16];
       cubeTransform(0.6f + static_cast<float>(app.frame) * 0.02f,
               static_cast<float>(app.width) / static_cast<float>(app.height), transform);

       driver->beginFrame();
       driver->updateBuffer(uniformBuffer, 0, transform, sizeof(transform));

       RenderPassDesc pass; // clears the window's colour, and its depth to 1
       pass.clearColor[0] = 0.1f;
       pass.clearColor[1] = 0.1f;
       pass.clearColor[2] = 0.15f;
       driver->beginRenderPass(pass);
       driver->bindPipeline(pipeline);
       driver->bindUniformBuffer(0, uniformBuffer, 0, sizeof(transform));
       driver->bindVertexBuffer(0, vertexBuffer, 0);
       driver->bindIndexBuffer(indexBuffer);
       driver->drawIndexed(36, 0);
       driver->endRenderPass();

       app.capture();
       driver->endFrame();
       driver->present();
   }
