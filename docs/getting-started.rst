Getting started
===============

Requirements
------------

* CMake 3.21 and a C++14 compiler.
* The OpenGL development files, for the OpenGL backend.
* The Vulkan SDK, for the Vulkan backend. It is built when found. prisma uses its headers
  only: the loader (``vulkan-1.dll``, ``libvulkan.so.1``) is opened when a Vulkan driver is
  created.
* For the tests and examples: ``glslangValidator`` and EGL. ``spirv-cross`` is
  taken from the system when installed and built from the submodule otherwise.

Build
-----

.. code-block:: sh

   git clone --recursive https://github.com/akadjoker/prisma.git
   cd prisma
   cmake -S . -B build
   cmake --build build
   ctest --test-dir build

The GPU tests run without a window: OpenGL uses an EGL pixel buffer, Vulkan a
headless surface and Direct3D 12 an off-screen image.

Options
~~~~~~~

=========================  ==========================  ==================================================
Option                     Default                     Meaning
=========================  ==========================  ==================================================
``PRISMA_OPENGL``          ``ON``                      Build the OpenGL backend
``PRISMA_GLES``            ``OFF``                     OpenGL ES 3 instead of OpenGL 4.6 in that backend
``PRISMA_VULKAN``          ``ON`` if Vulkan is found   Build the Vulkan backend
``PRISMA_D3D12``           ``OFF``                     Build the Direct3D 12 backend
``PRISMA_D3D12_HEADERS``   empty                       Include folders of the Direct3D 12 headers
``PRISMA_BUILD_TESTS``     ``ON``                      Build the tests and examples
``PRISMA_WINDOW_TESTS``    ``OFF``                     Also run the GPU tests in a real window
``PRISMA_ZENC``            ``OFF``                     Build the zenc bindings (``bindings/zenc``)
``ZENC_DIR``               ``../zenc``                 zenc checkout used by ``PRISMA_ZENC``
=========================  ==========================  ==================================================

Using prisma in a project
-------------------------

.. code-block:: cmake

   add_subdirectory(prisma)
   target_link_libraries(my_app PRIVATE prisma)

First triangle
--------------

The complete program is ``examples/triangle.cpp``. It runs without a screen and
writes a PPM image::

   example_triangle [vulkan|d3d12|gl|web]

``examples/triangle_window.cpp`` is the same in a real window. The steps are:

**1. Create the driver.** ``gl`` is a ``GLPlatform`` filled with your window
library's functions (see :doc:`driver`).

.. code-block:: cpp

   DriverDesc desc;
   desc.type = DriverType::OpenGL;
   desc.gl = &gl;
   desc.log = [](const char* message) { printf("prisma: %s\n", message); };
   Driver* driver = createDriver(desc);

**2. Create the resources.** ``triangle_vert`` and ``triangle_frag`` come from
headers generated at build time (see :doc:`pipelines`).

.. code-block:: cpp

   BufferDesc bufferDesc;
   bufferDesc.size = sizeof(vertices);       // x, y, r, g, b per vertex
   bufferDesc.data = vertices;
   const BufferHandle buffer = driver->createBuffer(bufferDesc);

   const ShaderHandle vertex = driver->createShader(shaderDesc(triangle_vert, driver->caps()));
   const ShaderHandle fragment = driver->createShader(shaderDesc(triangle_frag, driver->caps()));

   PipelineDesc pipelineDesc;
   pipelineDesc.vertexShader = vertex;
   pipelineDesc.fragmentShader = fragment;
   pipelineDesc.vertexBuffers[0].stride = sizeof(float) * 5;
   pipelineDesc.vertexBufferCount = 1;
   pipelineDesc.attributes[0].location = 0;
   pipelineDesc.attributes[0].format = VertexFormat::Float2;
   pipelineDesc.attributes[1].location = 1;
   pipelineDesc.attributes[1].format = VertexFormat::Float3;
   pipelineDesc.attributes[1].offset = sizeof(float) * 2;
   pipelineDesc.attributeCount = 2;
   const PipelineHandle pipeline = driver->createPipeline(pipelineDesc);

**3. Draw a frame.** A default ``RenderPassDesc`` clears and draws to the window.

.. code-block:: cpp

   driver->beginFrame();
   RenderPassDesc pass;
   driver->beginRenderPass(pass);
   driver->bindPipeline(pipeline);
   driver->bindVertexBuffer(0, buffer, 0);
   driver->draw(3, 0);
   driver->endRenderPass();
   driver->endFrame();
   driver->present();

**4. Clean up.**

.. code-block:: cpp

   driver->destroy(pipeline);
   driver->destroy(fragment);
   driver->destroy(vertex);
   driver->destroy(buffer);
   destroyDriver(driver);
