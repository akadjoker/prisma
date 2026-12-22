3. A texture
============

Source: ``examples/tutorials/03_texture/``.

A **texture** is a picture in GPU memory. To put it on the quad, each corner says
which point of the picture it gets, with **texture coordinates** ``u`` and ``v``
from 0 to 1. They replace the colour of the earlier tutorials, so each vertex is
now four floats and the second attribute is a ``Float2``.

The texture
-----------

The picture is a checkerboard computed in the program:

.. code-block:: cpp

   // An 8x8 checkerboard, four bytes (red, green, blue, alpha) per texel. The first texel is
   // red, to show which corner it lands on.
   const std::uint32_t size = 8;
   unsigned char texels[size * size * 4];
   for (std::uint32_t y = 0; y < size; ++y)
   {
       for (std::uint32_t x = 0; x < size; ++x)
       {
           unsigned char* texel = texels + (y * size + x) * 4;
           const unsigned char shade = (x + y) % 2 == 0 ? 230 : 40;
           texel[0] = shade;
           texel[1] = shade;
           texel[2] = shade;
           texel[3] = 255;
       }
   }
   texels[1] = 0;
   texels[2] = 0;

   TextureDesc textureDesc;
   textureDesc.format = TextureFormat::RGBA8;
   textureDesc.width = size;
   textureDesc.height = size;
   textureDesc.data = texels;
   const TextureHandle texture = driver->createTexture(textureDesc);

The sampler
-----------

A **sampler** says how the texture is read: how it is filtered when it is drawn
larger or smaller than its size, and what happens past its edges.

.. code-block:: cpp

   // How the shader reads it: Nearest keeps the squares sharp, Linear would blur them.
   SamplerDesc samplerDesc;
   samplerDesc.minFilter = Filter::Nearest;
   samplerDesc.magFilter = Filter::Nearest;
   samplerDesc.mipFilter = MipFilter::None;
   samplerDesc.addressU = AddressMode::ClampToEdge;
   samplerDesc.addressV = AddressMode::ClampToEdge;
   const SamplerHandle sampler = driver->createSampler(samplerDesc);

The shader
----------

The fragment shader reads the texture at the coordinates of the pixel:

.. code-block:: glsl

   #version 450

   layout(location = 0) in vec2 vUv;

   // Textures live in descriptor set 1; binding is the slot given to bindTexture.
   layout(set = 1, binding = 0) uniform sampler2D uTexture;

   layout(location = 0) out vec4 oColor;

   void main()
   {
       oColor = texture(uTexture, vUv);
   }

``set = 1`` is where textures go, and ``binding`` is the slot (see
:doc:`../pipelines`). The pipeline names the sampler and its slot, and the pass
binds a texture and a sampler to that slot before the draw:

.. code-block:: cpp

   const ShaderHandle vertex = driver->createShader(shaderDesc(texture_vert, driver->caps()));
   const ShaderHandle fragment = driver->createShader(shaderDesc(texture_frag, driver->caps()));

   PipelineDesc pipelineDesc;
   pipelineDesc.vertexShader = vertex;
   pipelineDesc.fragmentShader = fragment;
   // One vertex buffer, four floats per vertex.
   pipelineDesc.vertexBuffers[0].stride = sizeof(float) * 4;
   pipelineDesc.vertexBufferCount = 1;
   // location 0: the position, the first two floats.
   pipelineDesc.attributes[0].location = 0;
   pipelineDesc.attributes[0].format = VertexFormat::Float2;
   pipelineDesc.attributes[0].offset = 0;
   // location 1: the texture coordinates, the next two.
   pipelineDesc.attributes[1].location = 1;
   pipelineDesc.attributes[1].format = VertexFormat::Float2;
   pipelineDesc.attributes[1].offset = sizeof(float) * 2;
   pipelineDesc.attributeCount = 2;
   // The sampler of the fragment shader, by name, and the slot the application binds it to.
   pipelineDesc.textures[0].name = "uTexture";
   pipelineDesc.textures[0].slot = 0;
   pipelineDesc.textureCount = 1;
   const PipelineHandle pipeline = driver->createPipeline(pipelineDesc);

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
       driver->bindTexture(0, texture, sampler); // slot 0
       driver->drawIndexed(6, 0);                // 6 indices, starting at the first
       driver->endRenderPass();

       app.capture(); // only for the "save" argument
       driver->endFrame();
       driver->present();
   }

Next: :doc:`04-animate`.
