Driver and platform
===================

Creating a driver
-----------------

``createDriver(desc, &error)`` returns ``nullptr`` on failure and sets ``error``;
``driverErrorText`` turns it into text. ``isDriverSupported(type)`` says whether a
backend was compiled in. ``destroyDriver`` releases the driver.

========================  ========================================================
``DriverError``           Meaning
========================  ========================================================
``NotCompiled``           The backend is not part of this build
``MissingPlatform``       Platform functions are missing in ``DriverDesc``
``ContextFailed``         The graphics context could not be made current
``LoaderFailed``          The graphics functions could not be loaded
``VersionTooLow``         The graphics API version is too low
``ShaderLanguageTooLow``  The shading language version is too low
========================  ========================================================

``DriverDesc``
--------------

====================  ==============================================================
Field                 Meaning
====================  ==============================================================
``type``              ``Null``, ``OpenGL``, ``Vulkan`` or ``D3D12``
``gl``                ``GLPlatform``, for OpenGL
``vulkan``            ``VulkanPlatform``, for Vulkan
``d3d12``             ``D3D12Platform``, for Direct3D 12
``log``               Receives the driver's messages
``debug``             Asks for the API's debug messages
``webProfile``        OpenGL: limits the capabilities to what WebGL 2 offers
``asyncQueues``       Vulkan: opens the compute and transfer queues for command lists
``windowColorSpace``  Colour space asked for the windows
``blobCache``         Storage for compiled pipelines between runs
====================  ==============================================================

Platform structs
----------------

The application fills the struct of the backend it uses. ``user`` is passed back
to every function that takes it.

``GLPlatform``
   ``makeCurrent``, ``swapBuffers``, ``framebufferSize``, ``getProcAddress`` and,
   optionally, ``runShared``, which runs a job on a thread whose context shares
   objects with the main one.

``VulkanPlatform``
   ``instanceExtensions``, ``createSurface`` and ``framebufferSize``.

``D3D12Platform``
   ``window`` (the ``HWND``; null renders to an off-screen image) and
   ``framebufferSize``.

``examples/triangle_window.cpp`` shows all three filled in.

Windows
-------

The window of the platform struct is the main one. With
``Caps::multipleWindows``, ``createSwapchain`` adds more windows to the same
driver; a ``RenderPassDesc`` or ``RenderTarget`` selects one through its
``swapchain`` field.

``setVSync(enabled, mailbox)`` controls presentation. ``releaseSurface()`` is for
a window that is going away (for example an Android pause); the next
``beginFrame`` that finds the window back creates the surface again.

Colour space
~~~~~~~~~~~~

``ColorSpace`` is ``SRGB`` (default), ``HDR10`` (BT.2020 with the PQ curve) or
``HDRLinear`` (16-bit float linear scRGB, 1.0 = 80 nits). The choice is fixed for
the life of the driver. ``windowColorSpace()`` returns what was obtained, which is
what the shaders drawing to a window must write.

Device loss
-----------

When ``deviceLost()`` returns true nothing draws any more: destroy the driver,
create a new one and create every resource again.

Pipeline cache
--------------

``BlobCache`` has two functions, ``retrieve`` and ``insert``, backed by storage of
your choice. ``savePipelineCache()`` hands over what was compiled since the last
save; the driver also does this on its own after a while without new pipelines
and when it is destroyed. ``Caps::pipelineCache`` says whether it is used.
