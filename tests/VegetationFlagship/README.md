# Twin Rivers

![Twin Rivers at 1080p on software Vulkan](TwinRivers.jpg)

Run `just run VegetationFlagship` from the repository root. The camera follows the eastern river for 260 seconds. Press **F** to switch between the tour and free flight, or **R** to restart. The camera stops at the end so you can cut the recording cleanly.

The deferred renderer shows wind, global clouds and moving river normals. Bloom is disabled because it produced colored blocks above the ridgeline on software Vulkan. Set `ATLAS_TEST_RENDERER=ddgi` or `ATLAS_TEST_RENDERER=path` before launch to try the other modes on supported devices. Path mode uses transmission on a static rippled surface. The wind deformation only runs in the deferred vertex shader. Expect different foliage coverage in ray-traced modes.

The 2,048 m square valley is analytic. The plants and brook loop are original assets. Regenerate them with `python3 tests/VegetationFlagship/assets.py`. The soil uses the existing Atlas terrain texture set.

To check camera clearance against the source mesh without launching Atlas, compile `tests/VegetationFlagship/check_route.cc` with C++20 and run the resulting executable. This does not measure rendered LOD error or performance.
