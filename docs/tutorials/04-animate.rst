4. Movement with push constants
===============================

Source: ``examples/tutorials/04_animate/``.

The coloured quad of :doc:`02-quad` now turns. Its vertex buffer stays the same:
only an angle changes from frame to frame, and the vertex shader rotates the
corners with it.

**Push constants** are the simplest way to give a shader a few values: no buffer
is needed. They are declared in a ``push_constant`` block:

.. literalinclude:: ../../examples/tutorials/04_animate/spin.vert
   :language: glsl

On the C++ side, a struct with the same members in the same order:

.. literalinclude:: ../../examples/tutorials/04_animate/main.cpp
   :language: cpp
   :start-after: // [spin]
   :end-before: // [spin]
   :dedent:

It is filled every frame and sent with ``setPushConstants``, after the pipeline
is bound:

.. literalinclude:: ../../examples/tutorials/04_animate/main.cpp
   :language: cpp
   :start-after: // [frame]
   :end-before: // [frame]
   :dedent:

The limits: at most 128 bytes, and the members must be ``float``, ``int``,
``uint`` or ``bool`` scalars. Vectors and matrices go in a uniform buffer, shown
next.

Next: :doc:`05-cube`.
