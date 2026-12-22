Releases
========

``.github/workflows/release.yml`` builds a release when the first line of the
last pushed commit message ends with a marker:

======================  ====================  =========================================
Marker                  Branch                Result
======================  ====================  =========================================
``[release v1.2.3]``    ``master``            Build, test, tag and publish the release
``[dry-run v1.2.3]``    ``master``, ``dev/``  Build and test; the files stay as
                                              artifacts of the run
======================  ====================  =========================================

A marker anywhere else in a message does nothing, and neither does
``[release ...]`` on a ``dev/`` branch. A version whose tag already
exists is refused.

.. code-block:: sh

   git commit --allow-empty -m "Release [release v0.1.0]"
   git push origin master

Files of a release
------------------

``prisma-<version>-linux-x64.zip``
   Headers and static library, OpenGL and Vulkan, built with GCC. Link it with
   ``prisma``, ``vulkan`` and ``dl``.

``prisma-<version>-windows-x64-mingw.zip``
   Headers and static libraries with OpenGL, Vulkan and Direct3D 12, for MinGW-w64.
   Link them with ``prisma``, ``spirv-cross-hlsl``, ``spirv-cross-glsl``,
   ``spirv-cross-core``, ``vulkan-1``, ``opengl32`` and ``ole32``.

``prisma-<version>-windows-x64-tutorials.zip``
   The tutorials and tests with ``run.bat``.

What is tested
--------------

The release needs the Linux tests without a GPU and the Vulkan test on a software
GPU, and on Windows the tests without a GPU. The OpenGL tests on Linux and the
HLSL test on Windows are run and reported but do not stop the release, because
the runners have no GPU.
