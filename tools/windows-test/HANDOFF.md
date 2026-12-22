# Open investigation: Direct3D 12 window fails on one AMD machine

## Seen

Windows 10.0.26200, "AMD Radeon(TM) Graphics", driver 30.0.13044.14002, zip built
from commit b70d292 or close to it (which zip was run is not confirmed).

| Program | Result |
|---|---|
| `test_free_ranges`, `test_null_driver` | ok |
| `test_hlsl` (Direct3D 12, no window) | 78 checks, 0 failed |
| Tutorials 1 to 6, `d3d12` in a window | exit 1, **no message** |
| Tutorials 1 to 5, `vulkan` | no device with Vulkan 1.3 |
| Tutorials 1 to 5, `gl` | ok, pictures saved (not yet looked at) |

## Elsewhere

On the GitHub Windows runner (no GPU), tutorials 1 and 6 draw 30 frames in a
`d3d12` window and save the picture. So the failure is not general.

## Not known

The cause. Nothing below is established:

* whether the program leaves its loop early or crashes;
* whether a newer AMD driver changes it.

## Next steps

1. Run the tutorials of a build that has the diagnostics of commit 604c48c:
   `tutorial_01_triangle.exe d3d12 frames 120 save`. It now prints `driver created`,
   why it stopped (`stopped after N frames: ...`) or `crash: exception 0x...`.
2. From that message, look at `Tutorial::running`, the window library
   (`external/zen_plataform/src/backend_win32.c`) or the swap chain code
   (`createSwapchain` and `presentWindow` in `D3D12Driver.cpp`).
3. Also run `tutorial_01_triangle.exe d3d12` without `frames`, and say what the
   window shows.

A Windows build is made on Linux (see `docs/backends.rst`), or taken from the
artifacts of a `[dry-run vX.Y.Z]` run (see `docs/releasing.rst`).

## Also open

* The OpenGL tests (`ctest -R '^gl_driver'`) fail to create a headless context in
  both cloud machines tried; worth running on a real Linux PC.
* `Caps::pipelineCache` is true on Direct3D 12 even when the cache is off because
  `dxcompiler` gives no version.
