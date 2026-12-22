Backends
========

===============  =========================================  =========================
Backend          Platforms                                  Minimum
===============  =========================================  =========================
OpenGL           Desktop                                    4.6, GLSL 4.60
OpenGL ES        Built with ``PRISMA_GLES``                 ES 3.0, GLSL ES 3.00
Vulkan           Desktop, Android                           1.3
Direct3D 12      Windows; Linux through vkd3d-proton        DXIL via ``dxcompiler``
Null             Any                                        No GPU
===============  =========================================  =========================

Android, web and native Windows execution still need verification.

Capabilities
------------

"device" means the value depends on the GPU, driver or API version: read
``driver->caps()`` at run time.

============================  ==============  ==============  ==============  ==============
Capability                    OpenGL 4.6      OpenGL ES       Vulkan          Direct3D 12
============================  ==============  ==============  ==============  ==============
``compute``                   yes             3.1+            yes             yes
``geometryShaders``           yes             3.2+            device          yes
``tessellation``              yes             3.2+            device          yes
``indirectDraw``              yes             3.1+            yes             yes
``indirectCount``             device          no              device          yes
``baseVertex``                yes             device          yes             yes
``baseInstance``              yes             no              yes             yes
``textureViews``              device          no              yes             yes
``multipleWindows``           yes             device          yes [#win]_     no
``transformFeedback``         yes             yes             no              no
``commandLists``              no              no              yes             yes
``bindless``                  no              no              device          no
``bufferAddress``             no              no              device          no
``meshShaders``               no              no              device          no
``rayQuery``                  no              no              device          no
``memoryAliasing``            no              no              yes             no
``memorylessTargets``         no              no              device          no
``wireframe``                 yes             no              device          yes
``depthClamp``                yes             device          device          yes
``sampleShading``             device          device          device          no
``dualSourceBlend``           yes             device          device          yes
``textureBC``                 device          device          device          yes
``textureETC2``               yes             device          device          no
``textureASTC``               device          device          device          no
============================  ==============  ==============  ==============  ==============

.. [#win] Not when the driver runs off-screen.

``DriverDesc::webProfile`` turns off the capabilities WebGL 2 lacks and lowers the
limits, so a desktop build exercises the same paths as the web.

Direct3D 12
-----------

``d3d12`` and ``dxcompiler`` are loaded at run time; ``PRISMA_D3D12_LIBRARY`` and
``PRISMA_DXC_LIBRARY`` point to other copies. On Linux set
``PRISMA_D3D12_HEADERS`` to the header folders of vkd3d-proton;
``tools/run-d3d12.sh`` is an example of the run-time environment.

Null
----

Implements the interface without drawing anything. It serves tests that need no
GPU.
