# D3D12 stage 6 review (DXGI swapchain + MinGW cross build)

Reviewer: Opus, read-only, 2026-12-19. Base 76379a9, uncommitted work. Nothing run on Windows.
Verdict: FIX NEEDED, no critical.

## Important
1. Alt+Enter: DXGI hooks it by default; exclusive fullscreen then rejects `Present(0, ALLOW_TEARING)`
   and the swapchain release at shutdown. Fix: `MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER)`
   after `CreateSwapChainForHwnd` (D3D12Driver.cpp ~4758).
2. Present failures other than removed/reset are silent (~4806). Fix: log every failed HRESULT;
   for removed/reset log `GetDeviceRemovedReason()` as `checkDevice` does.
3. `mailbox` ignored (setVSync ~2383, ~4805). Vulkan prefers no tearing with mailbox. Fix: store it,
   `ALLOW_TEARING` only when `!vsync && !mailbox && tearing`. Update PORTING.md "Differences".
4. The exe statically imports 119 vk* symbols (incl. 1.3 ones): no or old vulkan-1.dll and the exe
   does not start, even for gl or d3d12. Fix: delay-import lib (`dlltool -y`) or entry points
   through `vkGetInstanceProcAddr`.
5. Shader-model probe (~4337): if 0x68 and 0x67 fail it falls to 6.0 without asking. Fix: probe
   0x68 down to 0x60 until `CheckFeatureSupport` succeeds, as Microsoft's samples do.
6. build-windows folder: the user allowed it on 2026-12-19 ("sim, cria o build-windows"). No action.

## Minor
- `window_.color[i]` reset before `createSwapchain` (~4836): on failure every `beginFrame` retries and
  logs. Log once and stop retrying.
- `reinterpret_cast<IDXGISwapChain1**>(created.put())` (~4760) is redundant.
- dxgi.dll or `CreateDXGIFactory2` missing: `createAdapter` returns quietly (~4484). Log it.
- PORTING.md Wicked line numbers off by a few: desc 3183-3209, colour space 3248-3290, GetBuffer 3301.

## Checked and correct
Back buffer states (PRESENT == COMMON), back buffer index after present, ResizeBuffers after waitIdle
with all references released, HWND with RENDER_VULKAN has no pixel format, shutdown order, GUIDs
(INITGUID), hand-declared header values match the SDK, RGBA8 window format, Linux CMake unaffected,
MinGW ABI for struct-returning COM methods (hidden pointer in RDX), port identical to Wicked
3096-3305, 2376-2398, 5486-5500 except the documented tearing condition.

## To check on Windows
- `example_window d3d12 frames 300 save`: upright, same as vulkan; resize, minimize, Alt+Enter.
- `example_bench d3d12 window scene deferred frames 600`: no "Present failed", messages 0.
- On a machine without vulkan-1.dll, `example_bench d3d12` must start.

## Fixes (2026-12-19)
1. `MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER)` after `CreateSwapChainForHwnd`.
2. Every failed `Present` is logged; removed/reset also logs `GetDeviceRemovedReason()`.
3. `setVSync` stores `mailbox`; `ALLOW_TEARING` only when `!vsync && !mailbox && tearing`. PORTING.md updated.
4. `cmake/VulkanMinGW.cmake` makes a delay-import library (`dlltool -y`) and links `delayimp`. objdump: `vulkan-1.dll`
   is gone from the import table (GDI32, KERNEL32, msvcrt, ole32, OPENGL32, SHELL32, USER32 only), `__delayLoadHelper2`
   is linked (`T` in nm), the thunks call it (tail merge in the library). The Delay Import directory entry stays 0:
   dlltool keeps the descriptor in `.text`, so objdump cannot list it; the helper gets it from the thunk. Not run.
5. Shader model probe: asks 0x68 down to 0x60 until `CheckFeatureSupport` succeeds (6.0 if none); same result on vkd3d.
- A failed window rebuild is logged once and not retried until the framebuffer size changes (`failedWidth_/Height_`).
- The `reinterpret_cast<IDXGISwapChain1**>(created.put())` stays: `put()` returns `void**` and the DXGI call wants
  `IDXGISwapChain1**`, so it is not redundant.
- `createAdapter` logs when `dxgi.dll` or `CreateDXGIFactory2` is missing or the factory fails.
- PORTING.md Wicked line numbers corrected (flags 3171-3175, desc 3182-3209, colour space 3248-3290, GetBuffer 3299-3302).
Checked after the fixes: `test_driver headless d3d12` 1144/0/3, `vulkan` 1252/0/0, gl 1206/0/0; draws checksum
5e54d8b2cfd098bc on vulkan and d3d12; build-windows and `prisma-bench-win64.zip` rebuilt.
