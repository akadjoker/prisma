Pipelines and shaders
=====================

Shader sources
--------------

A shader is written once, in GLSL for Vulkan (``#version 450``). The build turns it
into a header holding SPIR-V, GLSL 4.60, GLSL ES and the list of resources it
binds.

===============================  ====================
Resource                         Descriptor set
===============================  ====================
Uniform blocks                   0
Textures                         1
Storage buffers                  2
Storage textures                 3
Bindless textures and samplers   4
Acceleration structures          5
===============================  ====================

The ``binding`` number is the slot the application binds to. Push constants must
be ``float``, ``int``, ``uint`` or ``bool`` scalars.

Some shaders are Vulkan only, and get no GLSL: task and mesh shaders, and shaders
that use buffer references, the bindless set or acceleration structures.

With Direct3D 12 a shader can also be given as HLSL or DXIL: see :doc:`hlsl`.

Compiling with CMake
~~~~~~~~~~~~~~~~~~~~

.. code-block:: cmake

   include(cmake/PrismaShaders.cmake)
   prisma_shaders(my_target shaders/mesh.vert shaders/mesh.frag)

Each file becomes ``<file>.h`` with a ``prisma::ShaderBlob`` named after it
(``mesh_vert``, ``mesh_frag``):

.. code-block:: cpp

   #include "mesh.vert.h"

   ShaderHandle shader = driver->createShader(shaderDesc(mesh_vert, driver->caps()));

A variant is one source compiled with defines:

.. code-block:: cmake

   prisma_shader_variant(my_target NAME lit_textured.frag SOURCE shaders/lit.glsl STAGE frag
     DEFINES "#define USE_TEXTURE\n#define MAX_LIGHTS 8\n"
     DEPENDS shaders/lighting_inc.glsl)

The blob is ``lit_textured_frag``. ``STAGE`` may be left out when the file
extension is the stage. ``DEPENDS`` lists included files. ``#include`` is resolved
from the folder of the source.

Graphics pipelines
------------------

``PipelineDesc`` holds:

* **Shaders**: vertex, and optionally fragment, geometry and tessellation. Without
  a fragment shader only depth and stencil are written. A mesh pipeline has a mesh
  shader, optionally a task shader, and no vertex input.
* **Vertex input**: up to 16 attributes over up to 4 vertex buffers, each stepping
  per vertex or per instance.
* **Topology**, including adjacency and patches (``patchControlPoints``).
* **Targets**: ``TargetFormats`` must match the passes the pipeline is used in. The
  default is the window.
* **State**: depth, stencil, cull, front face, blend (per target with
  ``independentBlend``), colour mask, depth bias, wireframe, alpha to coverage,
  depth clamp and minimum sample shading.
* **Specialization constants**.

``createPipelineDeferred`` may return before the pipeline is built: bind it only
once ``pipelineStatus`` returns ``Ready``. The names in the descriptor must stay
valid until then.

Vulkan builds it on threads of its own. OpenGL uses those of the driver
(``GL_KHR_parallel_shader_compile``), or a shared context where the extension is
missing. NVIDIA's driver leaves the last part of the work, up to a fifth of the
time, to the call of ``pipelineStatus`` that returns ``Ready``: ask for one pipeline
in each frame when a pause would show.

Compute pipelines
-----------------

``createComputePipeline`` takes a ``ComputePipelineDesc``: the shader, its
bindings and its specialization constants.
