prisma bench for Windows 10/11 x64
==================================

One executable, three graphics APIs, the same six scenes. It measures the CPU cost of recording a frame, the time between
frames and (where the GPU supports timestamp queries) the GPU time, for OpenGL 4.6, Vulkan and Direct3D 12.

Files
-----
example_bench.exe    the benchmark (the shaders are inside it, there are no other files to load)
example_window.exe   a spinning triangle in a window: example_window [gl|vulkan|d3d12] [frames N]
dxcompiler.dll       the DirectX Shader Compiler; the Direct3D 12 backend compiles its shaders with it at start
dxil.dll             must stay next to dxcompiler.dll: without it the shaders are not signed and Windows refuses them
README.txt           this file

Needs: a GPU driver with OpenGL 4.6 and Vulkan (vulkan-1.dll comes with the driver; it is loaded only when you run the vulkan
backend), and Windows' own d3d12.dll / dxgi.dll. No Visual C++ or MinGW runtime is needed.
Keep all the files in one folder and start the exe from a console (cmd or PowerShell) in that folder.

Usage
-----
  example_bench <gl|vulkan|d3d12> [window] [frames N] [warmup N] [scene NAME|all] [width W] [height H]
                [--csv file] [--save prefix] [--compare prefix]

  gl | vulkan | d3d12     the API to measure
  window                  draw into a real window (size W x H) and present every frame; without it the scenes draw into
                          an off-screen 1280x720 texture and nothing is shown (gl and vulkan still open a small
                          64x64 window because they need a context)
  frames N                frames measured per scene, default 300
  warmup N                frames drawn before measuring, default 20
  scene NAME              draws, instanced, fill, compute, upload, deferred, or all (default)
  --csv file              append one line per scene to file (a header is written when the file is new)
  --save prefix           write the last image of every scene as <prefix>-<scene>.ppm
  --compare prefix        read those files and report diff_pixels and max_delta against them

Exit code: 0 all scenes ran, 1 a failure, 2 not supported here.

Running each API
----------------
Off-screen (what to use for the comparison, it does not depend on the display):

  example_bench gl     --csv bench.csv --save ref
  example_bench vulkan --csv bench.csv --compare ref
  example_bench d3d12  --csv bench.csv --compare ref

In a window (shows the scenes and measures with presentation; vsync is off, D3D12 presents with tearing allowed when the
display supports it; close the window to stop):

  example_bench gl     window --csv bench-window.csv
  example_bench vulkan window --csv bench-window.csv
  example_bench d3d12  window --csv bench-window.csv

Add "frames 600" or "scene deferred" to shorten or lengthen a run, for example:
  example_bench d3d12 window scene deferred frames 600

Comparing the three
-------------------
1. Close other programs, plug the laptop in, set the power mode to best performance.
2. Run the three off-screen commands above in this order, twice, and keep the second run: the first run fills the shader
   and driver caches (delete bench.csv between the two rounds, or keep only the last three lines per API).
3. bench.csv then holds the three APIs in one table. Columns:
   backend,scene,frames,width,height,cpu_p50_ms,cpu_p95_ms,frame_p50_ms,gpu_p50_ms,gpu_p95_ms,triangles,items,unit,
   messages,checksum,diff_pixels
   Open it in a spreadsheet and put the three lines of each scene side by side.
   - cpu_p50_ms / cpu_p95_ms: time to record and submit a frame (median and 95th percentile). Lower is better. This is
     where the APIs differ most: draws and upload show the driver overhead per call.
   - frame_p50_ms: median time between two frames, what a player sees. Close to gpu_p50_ms when the GPU is the limit.
   - gpu_p50_ms / gpu_p95_ms: GPU time of the frame from a timestamp query (-1 when the API gave none).
   - A frame_p50_ms much larger than both cpu and gpu means something waits (a fence, an upload).
   - messages: driver messages during the scene; it should be 0. The first three are printed on stderr as "driver: ...".
   - diff_pixels: number of pixels that differ from the gl reference image. The three drivers compile the shaders to
     different code, so a few per mille of the pixels (edges) and a few levels of difference in the blended scenes are
     normal. A large diff_pixels together with a large max_delta in the console line is a bug: report it.
   - checksum: hash of the final image; equal across APIs only when the image is identical.
4. Send bench.csv together with the GPU model, driver version and Windows version, and the console output of the three
   runs (redirect with > gl.txt etc.).

Troubleshooting
---------------
- "could not load d3d12.dll" or similar: Windows 10 or later with a D3D12 GPU is required.
- "could not load the shader compiler ... dxcompiler.dll": the DLLs are not in the same folder as the exe, or the folder
  has them blocked (right click the zip before unpacking > Properties > Unblock).
- "skipped: <reason>" for a scene: the API or the GPU lacks a capability that scene needs; the other scenes still run.
- The environment variables PRISMA_DXC_LIBRARY and PRISMA_D3D12_LIBRARY can point to another dxcompiler.dll or d3d12.dll.
