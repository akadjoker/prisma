6. HLSL with Direct3D 12
========================

Source: ``examples/tutorials/06_hlsl/``. Built with ``-DPRISMA_D3D12=ON``.

A textured quad whose shaders are written in HLSL and given to the driver as
text. Nothing else changes: buffers, textures, pipeline, bind and draw are the
same calls as before. The registers to use are listed in :doc:`../hlsl`.

The shaders
-----------

.. literalinclude:: ../../examples/tutorials/06_hlsl/quad.hlsl
   :language: hlsl

Creating them
-------------

``hlsl`` holds the text and ``entryPoint`` names the function. CMake puts the
file into the program as ``quad_hlsl``.

.. literalinclude:: ../../examples/tutorials/06_hlsl/main.cpp
   :language: cpp
   :start-after: // [shaders]
   :end-before: // [shaders]
   :dedent:

A shader that does not compile, or that uses a register the driver does not have,
gives an invalid handle and a message in the log.

Vertex input and drawing
------------------------

.. literalinclude:: ../../examples/tutorials/06_hlsl/main.cpp
   :language: cpp
   :start-after: // [pipeline]
   :end-before: // [pipeline]
   :dedent:

The slot given to a bind call is the register number:

.. literalinclude:: ../../examples/tutorials/06_hlsl/main.cpp
   :language: cpp
   :start-after: // [draw]
   :end-before: // [draw]
   :dedent:

Run it::

   tutorial_06_hlsl d3d12
