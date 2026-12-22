5. A cube: uniform buffers and depth
====================================

Source: ``examples/tutorials/05_cube/``.

A cube has six faces of two triangles. Its vertices are now three-dimensional,
and three new things are needed: a matrix, a depth test and face culling.

Geometry
--------

Each face has four vertices of its own, so that it can have its own colour. The
index buffer of :doc:`02-quad` turns them into triangles.

.. literalinclude:: ../../examples/tutorials/05_cube/main.cpp
   :language: cpp
   :start-after: // [buffers]
   :end-before: // [buffers]
   :dedent:

The matrix
----------

One 4x4 matrix rotates the cube, moves it away from the eye and applies
perspective. Depth goes from 0 (near) to 1 (far).

.. literalinclude:: ../../examples/tutorials/05_cube/main.cpp
   :language: cpp
   :start-after: // [matrix]
   :end-before: // [matrix]
   :dedent:

Uniform buffer
--------------

A **uniform buffer** is a buffer a shader reads as a block of values that are the
same for every vertex and pixel of a draw. The shader declares it in set 0:

.. literalinclude:: ../../examples/tutorials/05_cube/cube.vert
   :language: glsl

The buffer is created ``Dynamic``, because ``updateBuffer`` writes it every frame:

.. literalinclude:: ../../examples/tutorials/05_cube/main.cpp
   :language: cpp
   :start-after: // [uniform]
   :end-before: // [uniform]
   :dedent:

Depth and culling
-----------------

Without a **depth test** the faces would cover one another in the order they are
drawn. With it, the window keeps the depth of each pixel and a new pixel is
written only if it is nearer. **Culling** skips the faces seen from behind, which
for a closed solid are never visible.

.. literalinclude:: ../../examples/tutorials/05_cube/main.cpp
   :language: cpp
   :start-after: // [pipeline]
   :end-before: // [pipeline]
   :dedent:

The frame
---------

.. literalinclude:: ../../examples/tutorials/05_cube/main.cpp
   :language: cpp
   :start-after: // [frame]
   :end-before: // [frame]
   :dedent:
