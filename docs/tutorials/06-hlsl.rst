6. HLSL with Direct3D 12
========================

Source: ``examples/tutorials/06_hlsl/``. Built with ``-DPRISMA_D3D12=ON``.

A textured quad whose shaders are written in HLSL and given to the driver as
text. Nothing else changes: buffers, textures, pipeline, bind and draw are the
same calls as before. The registers to use are listed in :doc:`../hlsl`.

The shaders
-----------

.. code-block:: hlsl

   // A textured quad with a tint. Plain Direct3D 12 HLSL: v = 0 is the top of the picture.

   cbuffer Settings : register(b0, space0)
   {
       float4 tint;
   };

   Texture2D picture : register(t0, space1);
   SamplerState pictureSampler : register(s0, space1);

   struct Vertex
   {
       float2 position : TEXCOORD0;
       float2 uv : TEXCOORD1;
   };

   struct Varyings
   {
       float4 position : SV_Position;
       float2 uv : TEXCOORD0;
   };

   Varyings VSMain(Vertex input)
   {
       Varyings output;
       output.position = float4(input.position, 0.0, 1.0);
       output.uv = input.uv;
       return output;
   }

   float4 PSMain(Varyings input) : SV_Target0
   {
       return picture.Sample(pictureSampler, input.uv) * tint;
   }

Creating them
-------------

``hlsl`` holds the text and ``entryPoint`` names the function. CMake puts the
file into the program as ``quad_hlsl``.

.. code-block:: cpp

   ShaderDesc shaderDesc;
   shaderDesc.stage = ShaderStage::Vertex;
   shaderDesc.hlsl = quad_hlsl;
   shaderDesc.entryPoint = "VSMain";
   const ShaderHandle vertex = driver->createShader(shaderDesc);
   shaderDesc.stage = ShaderStage::Fragment;
   shaderDesc.entryPoint = "PSMain";
   const ShaderHandle fragment = driver->createShader(shaderDesc);

A shader that does not compile, or that uses a register the driver does not have,
gives an invalid handle and a message in the log.

Vertex input and drawing
------------------------

.. code-block:: cpp

   PipelineDesc pipelineDesc;
   pipelineDesc.vertexShader = vertex;
   pipelineDesc.fragmentShader = fragment;
   pipelineDesc.vertexBuffers[0].stride = sizeof(float) * 4;
   pipelineDesc.vertexBufferCount = 1;
   // location N of an attribute is TEXCOORDN in HLSL.
   pipelineDesc.attributes[0].location = 0;
   pipelineDesc.attributes[0].format = VertexFormat::Float2;
   pipelineDesc.attributes[1].location = 1;
   pipelineDesc.attributes[1].format = VertexFormat::Float2;
   pipelineDesc.attributes[1].offset = sizeof(float) * 2;
   pipelineDesc.attributeCount = 2;
   const PipelineHandle pipeline = driver->createPipeline(pipelineDesc);

The slot given to a bind call is the register number:

.. code-block:: cpp

   driver->bindPipeline(pipeline);
   driver->bindUniformBuffer(0, settings, 0, sizeof(tint)); // b0
   driver->bindTexture(0, texture, sampler);                // t0 and s0
   driver->bindVertexBuffer(0, vertexBuffer, 0);
   driver->bindIndexBuffer(indexBuffer);
   driver->drawIndexed(6, 0);

Run it (Direct3D 12 is its default backend)::

   tutorial_06_hlsl
