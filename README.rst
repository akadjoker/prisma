prisma
======

A rendering backend library in C++14. One ``Driver`` interface covers OpenGL 4.6,
OpenGL ES 3, Vulkan 1.3 and Direct3D 12; the backend is chosen in code when the
driver is created.

.. code-block:: cpp

   prisma::DriverDesc desc;
   desc.type = prisma::DriverType::Vulkan;
   desc.vulkan = &platform;        // functions supplied by your window library
   prisma::Driver* driver = prisma::createDriver(desc);

Build
-----

.. code-block:: sh

   git clone --recursive https://github.com/akadjoker/prisma.git
   cd prisma
   cmake -S . -B build
   cmake --build build
   ctest --test-dir build

Documentation
-------------

* `Getting started <docs/getting-started.rst>`_: requirements, build options, first triangle.
* `Tutorials <docs/tutorials/index.rst>`_: triangle, quad, texture, animation, cube, HLSL.
* `Driver and platform <docs/driver.rst>`_: creating a driver, windows, errors.
* `Resources <docs/resources.rst>`_: buffers, textures, samplers.
* `Pipelines and shaders <docs/pipelines.rst>`_: shader sources, bindings, pipeline state.
* `HLSL and DXIL <docs/hlsl.rst>`_: Direct3D 12 shaders without SPIR-V.
* `Rendering <docs/rendering.rst>`_: frames, passes, draws, compute, command lists.
* `Queries and readback <docs/readback.rst>`_
* `Backends <docs/backends.rst>`_: what each backend offers.
* `Benchmark <docs/benchmark.rst>`_

The HTML version is built with Sphinx:

.. code-block:: sh

   sphinx-build -W docs docs/_build

Samples are in `prisma-samples <https://github.com/akadjoker/prisma-samples>`_.

License
-------

MIT. See `LICENSE <LICENSE>`_.
