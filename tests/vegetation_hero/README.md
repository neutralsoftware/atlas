# Vegetation Hero

A fixed comparison scene. Five sets on one 3 km terrain recreate five reference
shots, each with its own camera, sun, clouds, fog and grade:

1. Overcast hillside meadow under a wooded crest, misty hills beyond.
2. A narrow sunlit brook between grassy banks.
3. A dappled forest floor with birches and scanned trunks.
4. A flowering meadow, a tree line and a forested mountain under cumulus.
5. Rolling pasture with scattered rocks and a distant wooded ridge.

Keys `1` to `5` jump between the shots and `F` toggles a free camera.

## Setup

The scene reuses the Twin Rivers assets, then adds its own:

```
pip install numpy fast-simplification
python tests/VegetationFlagship/woodland.py
python tests/VegetationFlagship/verdant.py
python tests/VegetationFlagship/broadleaf.py
python tests/VegetationFlagship/crowns.py
python tests/vegetation_hero/hero.py [reference_1 reference_2 reference_3 reference_4 reference_5]
```

Passing the five reference images copies them to
`tests/resources/private/vegetation_hero`. Everything large stays in
`tests/resources/private`.

## Comparing

```
python tests/vegetation_hero/compare.py [output folder]
```

It renders each shot through the Vulkan SDK screenshot layer, prints the frame
rate of every shot and writes the renders beside the references in
`compare.jpg`.

## Attribution

- "Birch trees" by Igor_K. on Sketchfab, CC BY 4.0, via Objaverse.
- "Trees in the park Anthropos" by 3dhdscan on Sketchfab, CC BY 4.0, via Objaverse.
- "More Realistic Trees Free!" by Nicholas-3D on Sketchfab, CC BY 4.0, via Objaverse.
- Remaining textures and plants from Poly Haven, CC0.
