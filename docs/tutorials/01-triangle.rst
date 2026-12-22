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

.. literalinclude:: ../../examples/tutorials/01_triangle/main.cpp
   :language: cpp
   :start-after: // [vertices]
   :end-before: // [vertices]
   :dedent:

``createBuffer`` returns a **handle**, a small value that names the buffer. All
resources work this way (see :doc:`../resources`).

Shaders
-------

A **shader** is a program that runs on the GPU. The **vertex shader** runs once
per corner and says where it goes:

.. literalinclude:: ../../examples/tutorials/01_triangle/triangle.vert
   :language: glsl

The **fragment shader** runs for each pixel inside the triangle and gives its
colour. The values the vertex shader writes are blended between the corners.

.. literalinclude:: ../../examples/tutorials/01_triangle/triangle.frag
   :language: glsl

Shaders are compiled when the program is built. In CMake,
``prisma_shaders(target triangle.vert triangle.frag)`` produces the headers
``triangle.vert.h`` and ``triangle.frag.h``, with the objects ``triangle_vert``
and ``triangle_frag`` (see :doc:`../pipelines`).

Pipeline
--------

A **pipeline** puts together the two shaders and the layout of the vertex buffer:
how many bytes each vertex takes (the *stride*) and where each ``location`` of the
vertex shader is found inside it.

.. literalinclude:: ../../examples/tutorials/01_triangle/main.cpp
   :language: cpp
   :start-after: // [pipeline]
   :end-before: // [pipeline]
   :dedent:

The frame
---------

Everything drawn goes between ``beginFrame`` and ``endFrame``, inside a **render
pass**. A default ``RenderPassDesc`` clears the window and draws to it.
``present`` shows the result.

.. literalinclude:: ../../examples/tutorials/01_triangle/main.cpp
   :language: cpp
   :start-after: // [frame]
   :end-before: // [frame]
   :dedent:

At the end, what was created is destroyed:

.. literalinclude:: ../../examples/tutorials/01_triangle/main.cpp
   :language: cpp
   :start-after: // [cleanup]
   :end-before: // [cleanup]
   :dedent:

Next: :doc:`02-quad`.
