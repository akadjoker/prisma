2. A quad and an index buffer
=============================

Source: ``examples/tutorials/02_quad/``.

The GPU draws triangles, so a rectangle is two of them. They share two corners.
An **index buffer** lets each corner be stored once: it is a list of vertex
numbers, three per triangle.

.. literalinclude:: ../../examples/tutorials/02_quad/main.cpp
   :language: cpp
   :start-after: // [buffers]
   :end-before: // [buffers]
   :dedent:

The index buffer has ``usage`` ``Index``, and ``indexFormat`` gives the size of
each number. ``UInt16`` reaches 65535; use ``UInt32`` for larger meshes.

To draw, bind it and call ``drawIndexed`` with the number of indices:

.. literalinclude:: ../../examples/tutorials/02_quad/main.cpp
   :language: cpp
   :start-after: // [frame]
   :end-before: // [frame]
   :dedent:

The shaders and the pipeline are those of :doc:`01-triangle`.

Next: :doc:`03-texture`.
