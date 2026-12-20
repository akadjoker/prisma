# Plan: Ogre 14.5 on prisma (RenderSystem_Prisma + zen_plataform)

Goal: a build of Ogre 14.5.2 that has one render system, `RenderSystem_Prisma`, and one
platform layer, zen_plataform. Every other render system, SDL2, Qt, the X11/Win32 config
dialogs and the optional third-party libraries are removed. Through prisma the same Ogre
build then renders on OpenGL 4.6, OpenGL ES 3, WebGL 2, Vulkan and D3D12.

Source: `/media/projectos/projects/cpp/engines/Ogre/ogre-14.5.2` (an extracted tarball,
not a git repo). The render system is ported class by class from Ogre's own Vulkan render
system (`RenderSystems/Vulkan`, 7891 lines), which already makes the same choices as
prisma: SPIR-V shaders, depth 0..1, pipelines built from state hashes, uniforms in a ring
buffer. No technique in this plan is new; each step names the Ogre file it comes from.

## 1. Where the work lives

- A new project `/media/projectos/projects/cpp/ogre-prisma`, its own git repo.
- First commit: the untouched 14.5.2 tarball, so every later change shows as a diff
  against upstream.
- prisma and zen_plataform come in as git submodules under `deps/`, not copies.
- One build folder, `build/` (plus `build-windows/` for MinGW later, the same as prisma).

## 2. What is removed

| Area | Removed | Why |
|---|---|---|
| RenderSystems | Direct3D9, Direct3D11, GL, GL3Plus, GLES2, GLSupport, Metal, Tiny, Vulkan | prisma replaces them all; Vulkan is kept only as the porting source in the tarball |
| Bites | `OgreApplicationContextSDL.cpp`, `SDLInputMapping.h`, the GLX/Win32/OSX config dialogs, the Qt context | replaced by zen_plataform |
| `OgreWindowEventUtilities.cpp` | the X11/Win32/Cocoa message loops | zen_plataform pumps the events |
| PlugIns | CgProgramManager, FreeImageCodec, EXRCodec, RsImageCodec | Cg needs NVIDIA's Cg Toolkit, dead since 2012; STBICodec reads PNG, JPG, TGA, BMP, PSD, GIF and HDR, and OgreMain already has DDS, ETC, ASTC and PVRTC; RsImageCodec needs a Rust toolchain; OpenEXR is heavy and `.hdr` covers HDR |
| Components | Python, Java, Csharp (SWIG), Bullet | no SWIG; physics is not the renderer's job |
| CMake deps | FreeImage, Cg, OpenEXR, OpenGL, OpenGLES2, DirectX, DirectX11, X11, SDL2, Qt, SWIG, Python, Bullet, Softimage | `CMake/Dependencies.cmake` keeps only what is listed below |

Kept: OgreMain, RTShaderSystem, Overlay (with its imgui and freetype), Terrain, Paging,
MeshLodGenerator, Volume, Property; PlugIns STBICodec, ParticleFX, OctreeSceneManager,
BSPSceneManager, PCZSceneManager, OctreeZone, DotScene, GLSLang.

Optional, off by default: the Assimp plugin. It is Ogre's only way in for glTF, FBX and OBJ;
without it only `.mesh` loads, which is enough for the samples but not for real projects. When
turned on, assimp is built from source inside the repo like the rest.

Third-party code that stays: zlib (zip archives in OgreMain), pugixml (DotScene), freetype
(Overlay fonts), glslang (GLSLang plugin), spirv-cross (already inside prisma). Each is
built from source inside the repo; nothing is looked up on the system.

Done when: OgreMain and the kept components build with zero render systems, and
`ldd libOgreMain.so` shows no X11, GL, SDL or Qt.

## 3. zen_plataform in Bites

`ApplicationContextBase` (Bites) is the only place that opens windows and reads input.
A new `OgreApplicationContextZen.cpp` replaces `OgreApplicationContextSDL.cpp`, following
it function by function:

| SDL context does | Zen context does |
|---|---|
| `SDL_Init`, `SDL_CreateWindow` in `createWindow` (l.371 of the base) | `platform_init`, `window_create` |
| `SDL_GetWindowWMInfo` into `miscParams["externalWindowHandle"]` | `window_native_handle(w, NATIVE_WINDOW)` passed to `RenderSystem_Prisma` |
| `pollEvents` with `SDL_PollEvent` | `window_begin_frame` / `platform_wait_events`, then `key_*`, `mouse_*`, `window_inject_*` callbacks into `OgreBites::InputListener` |
| `SDLInputMapping.h` (SDL keycodes to `OgreBites::Keycode`) | `ZenInputMapping.h`, the same table on zen key codes |
| `SDL_SetRelativeMouseMode` | `mouse_set_mode` |
| resize events | `window_get_framebuffer_size` into `RenderWindow::windowMovedOrResized` |

The render system never includes zen_plataform: it receives the platform structs
(`GLPlatform`, `VulkanPlatform`, `D3D12Platform`) through `miscParams` as opaque pointers,
the same way `bindings/zenc/src/zprisma.cpp` fills them from a zen window today. So an
application with its own window layer can still use the render system.

## 4. RenderSystem_Prisma, class by class

| Ogre Vulkan class | Prisma class | Maps onto |
|---|---|---|
| `VulkanRenderSystem` | `PrismaRenderSystem` | `Driver`: the 23 pure virtuals of `OgreRenderSystem.h` plus the overrides Vulkan has (`_render`, `bindGpuProgram`, `bindGpuProgramParameters`, `_setTexture`, `clearFrameBuffer`, `_convertProjectionMatrix`, `_setDepthClamp`, `_beginFrame`) |
| `VulkanDevice`, `VulkanQueue`, `VulkanDescriptorPool`, volk, VMA | none | prisma owns devices, queues, memory and descriptors |
| `VulkanWindow`, `VulkanTextureGpuWindow` | `PrismaWindow` | `createDriver(DriverDesc)` on the first window; `createSwapchain` for the next ones; `present` |
| `VulkanHardwareBuffer(Manager)` | `PrismaHardwareBuffer(Manager)` | `createBuffer`, `mapBuffer`/`unmapBuffer`, `updateBuffer`, `copyBuffer` |
| `VulkanTextureGpu(Manager)` | `PrismaTexture(Manager)` | `createTexture`, `updateTextureRegion`, `generateMipmaps`, `copyTexture`, `requestReadback` |
| `VulkanRenderPassDescriptor` | `PrismaRenderTarget` | `RenderPassDesc` in `beginRenderPass`; MRT, depth buffer and clear values |
| `VulkanProgram(Factory)` | `PrismaProgram(Factory)` | `createShader`; language `spirv`, as the GLSLang plugin hands it over (section 5) |
| `VulkanMappings` | `PrismaMappings` | Ogre enums to `TextureFormat`, `VertexFormat`, `Topology`, blend, compare and stencil ops |
| `HardwareOcclusionQuery` | `PrismaOcclusionQuery` | `createQuery`, `beginQuery`/`endQuery`, `queryResult` |

Render state follows `VulkanRenderSystem::getPipeline()`: the state calls
(`setColourBlendState`, `_setCullingMode`, `_setDepthBufferParams`, `setStencilState`,
`_setPolygonMode`, the vertex declaration and the bound programs) only record into a
state block; `_render` hashes it and looks it up in a pipeline cache, creating the
prisma pipeline on a miss.

Uniforms follow `VulkanRenderSystem::bindGpuProgramParameters`: the program's
`getConstantList()` is written into a ring uniform buffer each draw, bound with
`bindUniformBuffer(slot, ring, offset, size)`; slot 0 is the vertex block, slot 1 the
fragment block.

Depth and clip space: prisma renders depth 0..1 on every backend (`glClipControl` on GL,
compensation in the GLES backend), the same as Ogre's Vulkan render system, so
`_convertProjectionMatrix`, `getMinimumDepthInputValue` (0) and
`getMaximumDepthInputValue` (1) are taken from Vulkan unchanged. The y flip is prisma's
business, not Ogre's.

Capabilities: `createRenderSystemCapabilities` is filled from `Driver::caps()`, field by
field, following what `OgreVulkanRenderSystem.cpp` (l.597 on) fills from the Vulkan
device.

## 5. Shaders

Ogre already has the path we need:

1. Materials and RTSS write GLSL. The GLSLang plugin (`PlugIns/GLSLang`) compiles it to
   SPIR-V and builds the constant definitions from reflection.
2. `PrismaProgram` receives that SPIR-V, reflects it with spirv-cross into
   `ShaderBinding`s, and calls `createShader`.
3. The OpenGL and GLES backends of prisma take GLSL text, not SPIR-V. Today that text is
   made offline (cmake `ShaderHeader`, `bindings/zenc/tools/shaderpack.py`: spirv-cross
   to GLSL 460 and ESSL 300/310/320). For runtime programs that step moves into libprisma
   as a public helper, built on the same spirv-cross options as `shaderpack.py` and next
   to `d3d12/D3D12Hlsl.cpp`, which already does the HLSL step at runtime. This is a prisma
   change, done in prisma first with its own test.

Binding layout. Under `OGRE_GLSLANG`, `Media/Main/GLSL_GL3Support.glsl` (l.95-104) and
`OgreUnifiedShader.h` (l.134 on) put `OgreUniforms` at binding 0 (vertex) or 1 (fragment)
and samplers at `binding = b + 2`, all in one set. prisma wants uniform blocks in set 0
(binding = slot) and textures in set 1 (binding = slot). A new `OGRE_PRISMA` branch in
those two files, and in `OgreShaderGLSLProgramWriter.cpp` (l.187, where RTSS writes
`OgreUniforms`), emits `layout(set = 0, binding = 0|1)` for the blocks and
`layout(set = 1, binding = b)` for the samplers. Nothing else in the shaders changes.

## 6. Phases

| Phase | Work | Done when | Who |
|---|---|---|---|
| 0 | Repo, upstream commit, submodules | builds as upstream with GL3Plus, as a baseline | Haiku |
| 1 | Strip render systems, dialogs, deps (section 2) | OgreMain builds with no render system, `ldd` clean | Sonnet, reviewed by me |
| 2 | zen_plataform Bites context (section 3) | a sample opens a zen window with a null render system and reads keys and mouse | Sonnet (line-by-line port of the SDL context), reviewed by me |
| 3 | prisma runtime GLSL helper (section 5.3) | prisma test: one SPIR-V shader cross-compiled at runtime renders the same as the offline one on gl and gles | me |
| 4 | RenderSystem_Prisma core: window, buffers, textures, programs, pipeline cache, uniform ring | Sample_Simple (one entity, one texture) on gl, vulkan, d3d12 | me for RenderSystem and pipeline cache; Sonnet for Mappings and buffer/texture managers |
| 5 | Binding layout macros, RTSS writer | RTSS per-pixel lighting samples render | me |
| 6 | Render targets, MRT, depth textures, occlusion queries, readback | Compositor, DeferredShading, CSMShadows, ShadowsGL samples | Sonnet ports, me review |
| 7 | Every Ogre sample in the SampleBrowser, headless shots on gl, vulkan, d3d12, compared pixel by pixel against upstream GL3Plus | no difference above a measured threshold | Haiku runs, me read |
| 8 | MinGW build, run on Windows (D3D12 native) | the same shots on Windows | me |

Rules for all phases: headless runs only (own Xvfb, never the user's display); one build at
a time with `nice -n 19 -j2`; no workarounds to make a sample pass; the reference for any
render difference is upstream GL3Plus on the same scene.

## 7. Risks, measured as we go

- Pipeline count. Ogre changes state per pass; if the cache misses often, prisma's
  `createPipelineDeferred` and the blob cache take the hitch. Measured in phase 4 on
  Sample_Simple and in phase 7 on the busiest sample.
- Uniform ring size. Vulkan's `mAutoParamsBuffer` sizing is the starting point; overflow
  is counted, not guessed.
- Features Ogre uses that prisma lacks. Each one found is a prisma task first, with its
  own test, not a hack in the render system.
- Upstream: Ogre 14 still gets releases. Keeping upstream as the first commit lets a new
  tarball be merged later.
