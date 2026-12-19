# Cross-API benchmark (2026-12-19)

`examples/bench.cpp`, target `example_bench`: the same six scenes on OpenGL, Vulkan and D3D12, through the `Driver`
interface only. Shaders are `examples/shaders/bench_*.{vert,frag,comp}` (GLSL for Vulkan, sets 0..3), built into the
executable by `prisma_shaders`, so there are no asset files.

## Usage

```
example_bench <gl|vulkan|d3d12> [window] [frames N] [warmup N] [scene NAME|all] [width W] [height H]
              [--csv file] [--save prefix] [--compare prefix]
```

- Default: offscreen, 1280x720, 300 frames after 20 warm-up frames, every scene (`draws instanced fill compute upload
  deferred`). Every scene draws into an RGBA8 texture (`window`: into the window, whose size it takes).
- `d3d12 window` prints a message and exits 2 (no DXGI swapchain yet).
- Scenes whose caps are missing print `skipped: <reason>`.
- `--csv file` appends one line per scene (header written when the file is new), so the runs of the three APIs go into
  one table. `--save prefix` writes the final image of each scene as `<prefix>-<scene>.ppm`; `--compare prefix` reads
  those files and prints `diff_pixels` (pixels where any channel differs) and `max_delta` (largest channel difference).
- Exit code 0 when every requested scene ran, 1 on a failure, 2 for d3d12 + window.

## What a line means

```
gl  draws  frames=60 cpu_p50=6.9 cpu_p95=7.6 frame_p50=7.3 gpu_p50=7.2 ms tris=40000 items=20000 draws msgs=0 checksum=...
```

- `cpu`: wall time between `beginFrame` returning and `endFrame` returning (recording and submission); median and 95th
  percentile over the measured frames. `present` is not in it.
- `frame_p50`: median time between the starts of two consecutive frames (what a player sees, includes any waiting).
- `gpu_p50`: median of the timestamp query around the whole frame's work (`caps.timerQueries`; -1 when absent).
  A ring of three queries is read with `wait = true` two frames late, which also keeps every backend at most two frames
  ahead of the GPU: without it the OpenGL driver queues frames without limit on an offscreen surface and `frame_p50`
  means nothing. Without timer queries the bench reads one pixel back every frame for the same reason.
- `tris`, `items`: triangles per frame and the scene's unit (draws, instances, pixels, particles, MB, spheres).
- `msgs`: driver log messages during the scene (the first three are printed on stderr as `driver: ...`).
- `checksum`: FNV-1a 64 of the final image (the RGBA8 rows from `readPixels`, after warm-up + frames + 1 frames, so
  compare runs with the same `frames`/`warmup`/size). Animated scenes depend on the frame number.

## Scenes

| scene | what | caps needed |
|---|---|---|
| `draws` | 20 000 `drawIndexed` of 1 024 different small quads, each with its own 48-byte uniform block at a dynamic offset (CPU submission) | none |
| `instanced` | one `drawIndexed` of an 8-triangle fan x 250 000 instances (2 M triangles), instance data in a second vertex buffer, rotation in push constants | none |
| `fill` | 8 full-screen textured blended passes (own render pass each, load op Load) at 1920x1080 into RGBA16F, then one copy to the target | half float colour targets |
| `compute` | 1 048 576 particles integrated by a compute shader (storage buffer, push constants), drawn as additive points reading the same storage buffer | compute, storage buffers in graphics |
| `upload` | per frame: `updateBuffer` of a 4 MB vertex buffer (65 536 quads) and `updateTextureRegion` of 1024x1024 into a 2048x2048 texture, then draw 131 072 triangles with both | none |
| `deferred` | G-buffer (RGBA8 + RGBA16F + RGBA8 + Depth32F) of 400 instanced spheres (921 600 triangles), a lighting pass sampling all four with 64 lights from a uniform block, `generateMipmaps` of the RGBA16F result, a final pass using mips 0, 3 and 5 | 3 colour targets, half float targets |

## Building and running here (Linux, no window, never the user's display)

Only the existing `build/` folder:

```
cd build && nice -n 19 make -j2 example_bench
cd build/examples
../../docs/notes/d3d12/run-d3d12.sh ./example_bench gl     frames 60 warmup 10 --csv run.csv --save ref-gl
../../docs/notes/d3d12/run-d3d12.sh ./example_bench vulkan frames 60 warmup 10 --csv run.csv --compare ref-gl
../../docs/notes/d3d12/run-d3d12.sh ./example_bench d3d12  frames 60 warmup 10 --csv run.csv --compare ref-gl
```

OpenGL uses a surfaceless EGL pixel buffer, Vulkan a headless surface, D3D12 (vkd3d-proton) no surface at all: nothing
opens on screen. (`window` opens a real window for gl and vulkan; do not use it on a shared display.)

## Running on Windows

Nothing was built or run on Windows yet (no Windows machine here); the code path is written but untested.

Build: the repo's CMake only adds `examples/` when `test_driver` is configured, and `tests/` insists on finding libEGL.
On Windows configure with `-DPRISMA_D3D12=ON -DPRISMA_D3D12_HEADERS=<MinGW's or the SDK's d3d12.h folder plus the folder
with vkd3d_dxcapi.h>` and `-DPRISMA_EGL=NONE` (any value that is not "not found"; nothing links it on Windows), then build
only `--target example_bench`. On Windows `example_bench` does not use EGL: for gl and vulkan it opens a small (64x64)
zen_plataform window and still renders into its own textures; d3d12 needs no window at all.

Files to copy next to `example_bench.exe` (shaders and everything else are inside it):

- `dxcompiler.dll` and `dxil.dll` (same folder; from the DirectX Shader Compiler release or the Windows SDK). `dxil.dll`
  is needed or the shaders come out unsigned and the runtime refuses them. `PRISMA_DXC_LIBRARY` may point elsewhere.
- Nothing for OpenGL (driver) or Vulkan (`vulkan-1.dll` is installed by the GPU driver). `d3d12.dll` is part of Windows.

Procedure, one console, the same machine, nothing else running, laptop on mains power and the GPU at full clocks:

```
example_bench gl     frames 300 --csv bench.csv --save ref
example_bench vulkan frames 300 --csv bench.csv --compare ref
example_bench d3d12  frames 300 --csv bench.csv --compare ref
```

`bench.csv` then holds the three APIs in one table (`backend,scene,frames,width,height,cpu_p50_ms,cpu_p95_ms,
frame_p50_ms,gpu_p50_ms,gpu_p95_ms,triangles,items,unit,messages,checksum,diff_pixels`). Run each API twice and keep
the second run (the first fills the shader and driver caches). To see it on screen on Windows: `example_bench gl window`
and `vulkan window` (D3D12 window mode waits for the DXGI swapchain).

## Reading the results

- The same checksum is not expected across APIs for every scene: the three drivers compile the same shader to different
  machine code, so edge pixels of the geometry can differ. What is expected is a small `diff_pixels` (a few per mille)
  and, in the blended scenes, `max_delta` of a few levels. A large `diff_pixels` with a large `max_delta` is a bug.
- A `frame_p50` much larger than `gpu_p50` and `cpu_p50` means the backend waits on something (a fence, an upload).
- On this Linux machine (Renoir integrated GPU, vkd3d-proton for D3D12) the D3D12 numbers are D3D12 on top of Vulkan,
  not native D3D12; only the Windows run compares the real three.
