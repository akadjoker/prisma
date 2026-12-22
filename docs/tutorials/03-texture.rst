3. A texture
============

Source: ``examples/tutorials/03_texture/``.

A **texture** is a picture in GPU memory. To put it on the quad, each corner says
which point of the picture it gets, with **texture coordinates** ``u`` and ``v``
from 0 to 1. They replace the colour of the earlier tutorials, so each vertex is
now four floats and the second attribute is a ``Float2``.

The texture
-----------

The picture is a checkerboard computed in the program:

.. literalinclude:: ../../examples/tutorials/03_texture/main.cpp
   :language: cpp
   :start-after: // [texture]
   :end-before: // [texture]
   :dedent:

The sampler
-----------

A **sampler** says how the texture is read: how it is filtered when it is drawn
larger or smaller than its size, and what happens past its edges.

.. literalinclude:: ../../examples/tutorials/03_texture/main.cpp
   :language: cpp
   :start-after: // [sampler]
   :end-before: // [sampler]
   :dedent:

The shader
----------

The fragment shader reads the texture at the coordinates of the pixel:

.. literalinclude:: ../../examples/tutorials/03_texture/texture.frag
   :language: glsl

``set = 1`` is where textures go, and ``binding`` is the slot (see
:doc:`../pipelines`). The pipeline names the sampler and its slot, and the pass
binds a texture and a sampler to that slot before the draw:

.. literalinclude:: ../../examples/tutorials/03_texture/main.cpp
   :language: cpp
   :start-after: // [pipeline]
   :end-before: // [pipeline]
   :dedent:

.. literalinclude:: ../../examples/tutorials/03_texture/main.cpp
   :language: cpp
   :start-after: // [frame]
   :end-before: // [frame]
   :dedent:

Next: :doc:`04-animate`.
