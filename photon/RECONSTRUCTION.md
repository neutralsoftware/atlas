# Photon reconstruction

Set `WindowConfiguration.renderScale` to `0.5f` for half the drawable width and height. On Vulkan, the default deferred and Photon screen targets and single displayed scene targets use DLSS when NGX reports support, then try FSR 2.2.1. `Window::getActiveUpscaler()` reports DLSS, FSR2 or None after rendering. A scale of 1 bypasses reconstruction. Offscreen targets keep their requested dimensions.

Set `OPAL_UPSCALER` before launch to `auto`, `dlss`, `fsr2` or `off`. A forced backend falls back to the original presentation path if it fails. Use `OPAL_NGX_LOG=1` for verbose NGX diagnostics.

## Windows SDK installation

CMake looks in `../GraphicsSDKs` relative to the Atlas source tree. Override `ATLAS_GRAPHICS_SDKS` to use another directory. Set individual Opal roots to an empty string to disable them. SDK binaries remain external to Git.

- `DLSS` holds the NVIDIA DLSS SDK including `include`, `lib/Windows_x86_64/x64` and `lib/Windows_x86_64/rel`. CMake copies the release nvngx_dlss.dll to the binary directory. Atlas supplies a project GUID, overridable with `OPAL_NGX_PROJECT_ID`.
- `FidelityFX-FSR2` holds the GPUOpen FSR 2 checkout. Build `src/ffx-fsr2-api` with the Visual Studio x64 generator and `FFX_FSR2_API_DX12=OFF`. Copy the Debug and Release static libraries from `src/ffx-fsr2-api/bin/ffx_fsr2_api` to `bin/ffx_fsr2_api` within that checkout.
- `OptiX` holds the NVIDIA optix-dev headers. `CUDA` holds the Python wheel nvidia-cuda-runtime-cu12 12.9.79 installed with pip --target. Alternatively point `OPAL_OPTIX_ROOT` and `OPAL_CUDA_ROOT` to your OptiX and CUDA toolkit directories.

The deferred pass derives camera motion from resolved depth. Photon uses primary hit reprojection. Neither accounts for independent object deformation or transform changes. Fast moving geometry can leave trails. Metal uses its existing presentation path.

## Photon denoising

Pass true for denoising in `Window::configurePathTracing`. In cinematic mode on supported Windows NVIDIA devices, Opal runs OptiX temporal AOV denoising with albedo, pixel motion and persistent history. Vulkan and CUDA share GPU memory. The cinematic path waits for the graphics queue and CUDA stream at the handoff. Query `window.pathTracer->usingOptix()` after a successful frame or set `OPAL_DISABLE_OPTIX=1` to exercise the portable filter.

The portable cinematic pass reprojects the previous filtered image and rejects mismatched object IDs, depths and normals. It clips accepted history to the current neighborhood before spatial filtering. The progressive sample average stays separate from filtered history.

Realtime mode uses a portable spatial filter at one, two and four pixels. It estimates local brightness variation and limits mixing across geometry and material boundaries. Photon sample accumulation and temporal super resolution remain independent of this filter. Realtime filtering uses no CUDA synchronization or DLSS Ray Reconstruction.

## GPU check

In PowerShell, set `$env:ATLAS_RECONSTRUCTION_TEST='1'` and run `just run cornell`. The test renders at half scale, moves the camera, reports the backend and HDR dimensions, checks image content, and exits. Set `ATLAS_CORNELL_RENDERER` to `path` or `deferred`. Set `ATLAS_CINEMATIC=1` for cinematic path tracing and unset it for realtime. Set `ATLAS_RECONSTRUCTION_CAPTURE` to a writable PPM file path for a tone-mapped copy of the HDR buffer before fullscreen effects.
