# Twin Rivers

Run the following from the Atlas root in PowerShell. The asset steps need Python 3.9 or newer, curl and ImageMagick 7. The tree step also needs the `numpy` and `fast-simplification` packages. Run them once per checkout, in this order.

```powershell
python -m pip install numpy fast-simplification
python tests/VegetationFlagship/woodland.py
python tests/VegetationFlagship/verdant.py
python tests/VegetationFlagship/broadleaf.py
python tests/VegetationFlagship/crowns.py
just run VegetationFlagship
```

The [Poly Haven](https://polyhaven.com/) meshes and textures, alpha masks, generated rushes and five generated trees live under the ignored `tests/resources/private/woodland` directory. Run the script again to upgrade an older pack. It checks cached downloads and uses 4K terrain and hardwood bark color and normal maps, 2K ground roughness and 2K plant textures including leaf normals and roughness. Without that pack the scene falls back to the original meadow assets. Regenerate the grass, wildflowers and brook audio with `python tests/VegetationFlagship/assets.py`.

The pack also downloads [3 English Oak Set (Quercus Robur) *Updated](https://sketchfab.com/3d-models/3-english-oak-set-quercus-robur-updated-750fac732a8c453e9dd748f1396275fa) by [yag1z](https://sketchfab.com/yag1z) via [Objaverse](https://huggingface.co/datasets/allenai/objaverse). The three trees are separated, recentered, rotated, resized and converted to masked foliage. Retain this attribution under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) when sharing the scene or renders.

`verdant.py` adds Poly Haven (CC0) grasses, celandine, dandelions, periwinkle, nettles, weeds, shrubs, boulders, rocks and stumps for the meadow, woodland edge and forest floor. It also adds forest floor, muddy leaf litter, grassy rock and trail textures. All three scripts tighten foliage alpha masks and fill transparent texels with the average leaf colour, so distant cards stay green instead of sparkling.

`broadleaf.py` downloads [More Realistic Trees Free!](https://sketchfab.com/3d-models/more-realistic-trees-free-b5b506fc4f5d4af9b546283bdf0c6a15) by [Nicholas-3D](https://sketchfab.com/Nicholas01) via Objaverse. The two trees are split, their bark is welded, pruned and simplified, and their leaves are thinned to a budget. They are written as `broadleaf_a` and `broadleaf_b`, with the credit in `broadleaf_credit.json`. The detailed trees fade into three crossed views baked by `crowns.py` from the same models by 52 metres. Retain this attribution under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) when sharing the scene or renders.

Saplings use [Chinese Hackberry Bark](https://polyhaven.com/a/chinese_hackberry_bark) from Poly Haven (CC0). The script downloads 4K color and OpenGL normal maps plus a 2K packed occlusion, roughness and metallic map without signing in.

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

Vegetation never pops. Level-of-detail changes, the range limit and the hand-off between near and far trees all dissolve over a distance band. DLAA resolves the dither at native resolution. Distant foliage keeps its coverage by enlarging the remaining leaf cards. Re-scattered vegetation is laid out on a worker thread, so moving the camera does not stall the frame.

The default deferred view requests ray-traced DDGI on supported GPUs. It combines probe lighting with screen-space bounce, raster foliage shadows, volumetric shafts, reflections and camera motion blur. The ray-tracing mesh includes terrain. The nearest directional shadow cascade masks sunlight at DDGI ray hits, including canopy shadows. Screen-space bounce and leaf backlighting add nearby detail. Vulkan reuses irradiance and visibility history for overlapping probes as the camera moves.

The clear-water pass uses a horizontal water level at zero metres, refracts the visible [riverbed](https://polyhaven.com/a/ganges_river_pebbles) and reflects the sky and visible scenery. Several moving layers of noise vary the ripple direction and spacing. The surface smooths out at the banks and in the distance. Sun glints respond to the shadow map. This is an above-water view. Reflection rays that leave the screen fall back to the sky.

The normal launcher selects Release for this scene. Set `ATLAS_TEST_RELEASE=0` for the development build. Output defaults to native 1920 × 1080. Lower scales request temporal upscaling. Set `ATLAS_FOREST_SCALE` between 0.5 and 1 to change resolution. Set `ATLAS_TEST_RENDERER` to `raster` to disable DDGI or `path` to experiment with path tracing on compatible hardware. Path tracing uses separate static water meshes and omits camera blur. Photon includes nearby vegetation within the configured `pathTracingDistance` of each layer. The tree range is 62 metres. Smaller plants and stones use shorter ranges. Wind is a raster effect.

## Offline Photon animation

On Vulkan, use a fresh folder and enable offline rendering before `run()`. The two-argument form runs until the scene calls `window.close()` and reports frame numbers. The optional third and fourth arguments set the total frame count and samples per pixel. With a frame count, Photon reports percentage progress and stops automatically.

```cpp
window.enableOfflineRendering("outputFolder", 24, 120, 64);
window.run();
```

Photon advances scene time once per output frame starting at zero, accumulates full-resolution samples at the scene target size, then saves a tone-mapped BMP. The output applies ColorCorrection exposure, contrast, temperature, tint and saturation. It excludes the HUD and other fullscreen effects. Use one scene render target or let Atlas create it. The exporter stops if an output file already exists.

To capture a five-second forest dolly, run these commands from the Atlas root in a fresh PowerShell session.

```powershell
$env:ATLAS_FOREST_OFFLINE = "$PWD/forest-frames"
$env:ATLAS_FOREST_SHOT = "1"
$env:ATLAS_FOREST_FRAMES = "120"
$env:ATLAS_FOREST_SAMPLES = "64"
just run VegetationFlagship
ffmpeg -n -framerate 24 -i "$env:ATLAS_FOREST_OFFLINE/frame_%06d.bmp" -c:v libx264 -crf 15 -pix_fmt yuv420p forest.mp4
Remove-Item Env:ATLAS_FOREST_OFFLINE, Env:ATLAS_FOREST_SHOT, Env:ATLAS_FOREST_FRAMES, Env:ATLAS_FOREST_SAMPLES
```

Omit the shot and frame variables to render the full 260-second tour at 24 FPS. The 6,240 frames use about 39 GB at 1080p. Shots 1 through 8 move the camera over the requested frame count.

## Capture

Run `python tests/VegetationFlagship/capture.py` from the root to write a 15-second 1080p60 H.264 reel with the brook audio at `tests/resources/private/TwinRivers_v3.mp4`. Supply a new MP4 path as the first argument to change the destination. This needs the Vulkan SDK screenshot layer, FFmpeg with libx264 and about 6 GB of temporary space. The script runs the Release showcase with `ATLAS_FOREST_REEL=1`, advances the camera and animations in fixed 1/60-second steps, drops the settling frames after each cut and cuts from the brook to the forest floor, clear pool, backlit canopy and river flight. Capture speed is independent of playback speed.

## Verification

For a repeatable performance check set `ATLAS_MEASURE=1` and `ATLAS_FOREST_SWEEP=645` before launch. The sweep visits the opening flight and all eight views, skips 32 warm-up frames per view for timing, reports FPS and frame-time percentiles every 300 samples and exits. Unset the sweep variable for interactive use. Set `ATLAS_FOREST_VALIDATION=1` to run with graphics validation layers.

Compile and run `tests/VegetationFlagship/check_route.cc` with C++20 to check the flight against the terrain source grid. This check excludes vegetation and rendered LOD error.
