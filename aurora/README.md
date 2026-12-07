# Aurora 1

Aurora is a terrain system for the Atlas engine, designed to create and render large, detailed terrains efficiently. It supports heightmaps, procedural generation, and various terrain features such as biomes, textures, and lighting effects.

## Features

- Heightmap support: Load terrains from image files.
- Procedural generation: Create terrains using noise functions.
- Biome system: Define different biomes with unique textures and properties.
- Level of Detail (LOD): Optimize rendering performance for large terrains.
- Integration with Atlas engine: Seamless use with other Atlas components.

## Walking test

Run `just run terrain` with Bezel's Jolt backend. Use WASD to walk, the
mouse to look, Shift to sprint, Space to jump, and R to return to the
spawn point. Escape releases the mouse and Enter captures it again.
The console reports heightmap import time separately from the time to
the first simulation update.

Landscape scenes with a single local player can call
`Terrain::setCollisionFocus(position, radius)` before the first physics
step and update the focus as the player moves. Chunks outside the focus
have no terrain collider. Use the default mode for simulations that need
collision across the entire map, or call `setCollisionFocus(std::nullopt)`
to return to that mode.
