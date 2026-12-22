Benchmark
=========

``examples/bench.cpp`` runs the same scenes on OpenGL, Vulkan and Direct3D 12 and
measures the CPU time to record a frame, the time between frames and, where
timestamp queries exist, the GPU time.

Usage
-----

::

   example_bench <gl|vulkan|d3d12> [window] [frames N] [warmup N] [scene NAME|all]
                 [width W] [height H] [--csv file] [--save prefix] [--compare prefix]

=====================  =========================================================
Argument               Meaning
=====================  =========================================================
``window``             Draw into a real window and present every frame
``frames N``           Frames measured per scene (default 300)
``warmup N``           Frames drawn before measuring (default 20)
``scene NAME``         ``draws``, ``instanced``, ``fill``, ``compute``,
                       ``upload``, ``deferred`` or ``all`` (default)
``--csv file``         Append one line per scene
``--save prefix``      Write the last image of each scene as PPM
``--compare prefix``   Compare with images saved before
=====================  =========================================================

Comparing backends
------------------

::

   example_bench gl     --csv bench.csv --save ref
   example_bench vulkan --csv bench.csv --compare ref
   example_bench d3d12  --csv bench.csv --compare ref

Run the set twice and keep the second round: the first fills the shader caches.

Windows package
---------------

``tools/make-bench-zip.sh`` packs a Windows build (``build-windows``) with
``dxcompiler.dll`` and ``dxil.dll``; keep both next to the executables.
