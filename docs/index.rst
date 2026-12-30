prisma
======

prisma is a rendering backend library in C++14. An application talks to one
``prisma::Driver``; the backend behind it (OpenGL, OpenGL ES, Vulkan, Direct3D 12
or Null) is picked with ``DriverDesc::type``.

Principles
----------

* Resources are referred to by 32-bit handles.
* The library does not call any window library: the application passes a few
  platform functions in a small struct.
* No exceptions, no RTTI and no standard containers.
* The same conventions on every backend: clip depth from 0 to 1, viewport,
  scissor and pixel readback with a top-left origin, ``flat`` varyings from the
  first vertex (not on OpenGL ES, see :doc:`backends`).
* Optional features are reported through ``prisma::Caps``. Check them before use.

Public headers
--------------

All in ``libprisma/include/prisma/rhi/``. They are the reference for every type
and method; these pages explain how the parts fit together.

================  =====================================================
Header            Contents
================  =====================================================
``Driver.h``      The ``Driver`` interface and ``createDriver``
``Types.h``       Handles, descriptors and enums
``Caps.h``        Capabilities and limits
``ShaderBlob.h``  Shaders compiled at build time
================  =====================================================

.. toctree::
   :maxdepth: 2
   :caption: Contents

   getting-started
   tutorials/index
   driver
   resources
   pipelines
   hlsl
   rendering
   readback
   backends
   benchmark
   releasing
