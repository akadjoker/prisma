Changelog
=========

Next
----

* The Vulkan loader is opened at run time and no longer linked. On a machine without
  Vulkan a program starts and can use another backend; ``createDriver`` with
  ``DriverType::Vulkan`` returns null with ``DriverError::LoaderFailed``.

v0.1.0
------

First release.

* One ``Driver`` interface over OpenGL 4.6, OpenGL ES 3, Vulkan 1.3, Direct3D 12
  and a Null backend.
* Direct3D 12 takes HLSL or DXIL shaders directly, besides SPIR-V.
* Six tutorials and documentation in ``docs/``.
* Packages for Linux x64 and for Windows x64 (MinGW-w64), and a zip with the
  tutorials to run on Windows.

Not verified: OpenGL in the release build, Android, web, and Windows on a real
GPU.
