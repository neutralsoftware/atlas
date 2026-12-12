# Photon reconstruction

Set WindowConfiguration.renderScale to 0.5 for half the drawable width and height. The default Vulkan deferred and Photon screen targets use DLSS when NGX reports support, then try FSR 2.2.1. Window::getActiveUpscaler() reports DLSS, FSR2 or None after rendering. None means the original presentation path is in use. A scale of 1 bypasses reconstruction. Explicit offscreen targets keep their requested dimensions.

## Optional SDKs

Configure Atlas with BACKEND=VULKAN. Both SDK integrations are opt-in. The SDK binaries are external dependencies.

- Set OPAL_DLSS_ROOT to the NVIDIA DLSS SDK checkout and OPAL_NGX_PROJECT_ID to your project GUID. On Windows x64, deploy lib/Windows_x86_64/rel/nvngx_dlss.dll beside the executable. OPAL_NGX_LIBRARY overrides library discovery for a different runtime or layout.
- Set OPAL_FSR2_ROOT to the FidelityFX-FSR2 checkout containing src/ffx-fsr2-api and the compiled API and Vulkan backend libraries. OPAL_FSR2_LIBRARY and OPAL_FSR2_VK_LIBRARY override the library paths. Deploy the corresponding runtime libraries if linking dynamically.

The deferred pass derives camera motion from resolved depth. Photon uses primary hit reprojection. Neither accounts for independent object deformation or transform changes. Fast moving geometry can leave trails. Metal uses its existing presentation path.

## Photon denoising

Pass true for denoising in Window::configurePathTracing. With cinematicMode=true, the first pass reprojects the previous filtered image and rejects mismatched object IDs, depths and normals. It clips accepted history to the current neighborhood before two spatial passes. The progressive sample average stays separate from filtered history.

With cinematicMode=false, the filter uses two spatial passes at one and two pixels. It estimates local brightness variation and limits mixing across geometry and material boundaries. Photon sample accumulation and temporal super resolution remain independent of this filter. These are portable Opal compute shaders for Vulkan and Metal. No vendor denoising SDK is required.

## Runtime checks

Compare native and half scale at the same drawable size. Check the active backend after a frame, then resize and switch between deferred and Photon. Check that the UI remains at display resolution. In cinematic mode move the camera across a high contrast edge, stop, and reset accumulation. Inspect newly visible surfaces for stale history. In realtime mode inspect glossy edges, thin geometry, bloom and moving lights with denoising on and off.
