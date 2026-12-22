Tutorials
=========

Small programs, each adding one idea to the one before; the sixth uses HLSL. The sources are in
``examples/tutorials/``: one folder per tutorial with its ``main.cpp`` and its
shaders.

.. toctree::
   :maxdepth: 1

   01-triangle
   02-quad
   03-texture
   04-animate
   05-cube
   06-hlsl

Build and run
-------------

The tutorials are built with the rest of the examples (see
:doc:`../getting-started`):

.. code-block:: sh

   cmake -S . -B build
   cmake --build build --target tutorial_01_triangle
   ./build/examples/tutorials/tutorial_01_triangle vulkan

Every tutorial accepts the same arguments::

   tutorial_<name> [vulkan|gl|web|d3d12] [headless] [frames N] [save]

The backend is ``gl`` when none is given, and ``d3d12`` in tutorial 6, which takes
no other. A ``d3d12`` window needs Windows.
Escape or closing the window ends the program. ``frames N`` stops after ``N``
frames and ``save`` writes the last one to ``<name>-<backend>.ppm``.

``headless`` opens no window: it draws off screen and saves the picture, for
machines without a screen. It draws one frame unless ``frames N`` says otherwise.
It is available where the GPU tests are: not on Windows, and with EGL present.

The window
----------

``examples/tutorials/Tutorial.h`` holds what every program needs and none of them
is about. It uses the window library in ``external/zen_plataform``, fills the
platform struct of the chosen backend (see :doc:`../driver`) and calls
``createDriver``. Its four functions are:

``open``
   Opens the window and creates the driver, ``app.driver``.

``running``
   Handles the window's events and says whether to draw another frame. It sets
   ``app.width``, ``app.height`` and ``app.frame``.

``capture``
   Saves the picture when ``save`` or ``headless`` asked for it.

``close``
   Destroys the driver and the window.
