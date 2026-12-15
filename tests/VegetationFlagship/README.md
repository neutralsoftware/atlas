# Twin Rivers

Run the following from the Atlas root in PowerShell. The asset step needs Python 3.9 or newer, curl and ImageMagick 7. Run it once per checkout.

```powershell
python tests/VegetationFlagship/woodland.py
$env:ATLAS_TEST_RELEASE = "1"
just run VegetationFlagship
```

The [Poly Haven](https://polyhaven.com/) meshes and textures, alpha masks, generated rushes and three generated trees live under the ignored `tests/resources/private/woodland` directory. The script reuses cached downloads. Without that pack the scene falls back to the original meadow assets. Regenerate the grass, wildflowers and brook audio with `python tests/VegetationFlagship/assets.py`.

| Key | View |
| --- | --- |
| 1 | Forest floor |
| 2 | Wildflower meadow |
| 3 | Reed-lined brook |
| 4 | Valley overlook |
| 5 | River bend |
| 6 | Backlit canopy |
| 7 | Clear pool and pebble bed |
| 8 | Sunlit shallows |
| F | Switch between free flight and the river tour |
| R | Restart the 260-second tour |

Number keys switch to free flight. The tour holds its final pose for recording.

The default deferred view requests ray-traced DDGI on supported GPUs. It combines probe lighting with screen-space bounce, raster foliage shadows, volumetric shafts, reflections and camera motion blur. The ray-tracing mesh includes terrain. The canopy contributes through the raster and screen-space passes. Vulkan reuses irradiance and visibility history for overlapping probes as the camera moves.

The clear-water pass uses a horizontal water level at zero metres, refracts the visible [riverbed](https://polyhaven.com/a/ganges_river_pebbles) and reflects the sky and visible scenery. Several moving layers of noise vary the ripple direction and spacing. The surface smooths out at the banks and in the distance. Sun glints respond to the shadow map. This is an above-water view. Reflection rays that leave the screen fall back to the sky.

Output is 1920 × 1080 at 74% internal linear resolution with DLSS requested. Set `ATLAS_FOREST_SCALE` between 0.5 and 1 to change resolution. Set `ATLAS_TEST_RENDERER` to `raster` to disable DDGI or `path` to experiment with path tracing on compatible hardware. Path tracing uses separate static water meshes and omits camera blur. Foliage coverage can differ.

## Capture

Run `python tests/VegetationFlagship/capture.py` from the root to write a 15-second 1080p60 H.264 reel with the brook audio. Supply a new MP4 path as the first argument to change the destination. This needs the Vulkan SDK screenshot layer, FFmpeg with libx264 and about 6 GB of temporary space. The script runs the Release showcase with `ATLAS_FOREST_REEL=1`, advances the camera and animations in fixed 1/60-second steps, drops the settling frames after each cut and cuts from the brook to the forest floor, clear pool, backlit canopy and river flight. Capture speed is independent of playback speed.

## Verification

For a repeatable performance check set `ATLAS_MEASURE=1` and `ATLAS_FOREST_SWEEP=645` before launch. The sweep visits the opening flight and all eight views, skips 32 warm-up frames per view for timing, reports FPS and frame-time percentiles every 300 samples and exits. Unset the sweep variable for interactive use. Set `ATLAS_FOREST_VALIDATION=1` to run with graphics validation layers.

Compile and run `tests/VegetationFlagship/check_route.cc` with C++20 to check the flight against the terrain source grid. This check excludes vegetation and rendered LOD error.
