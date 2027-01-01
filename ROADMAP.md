# Atlas Roadmap

## For Beta 5 - Material editor, shader graph, procedural materials, decals and projector materials

Beta 5 introduces a material editor and shader graph for creating procedural materials, decals, and projector materials. This release focuses on enhancing the visual fidelity of the engine while maintaining performance and usability.

### Hana Shading Language
- Define and lock syntax and semantics for Hana shading language M1
- Implement a lexer for the language M2
- Compile to slang M3
- Compile to Metal M4
- Add hot-reload pipeline M5
- Migrate shaders to Hana M6

### Improvements to the Material Editor
- Add shader capabilities based on Hana M6
- Add support for per-vertex information M7
- Hot-reload support in the editor M8

### Decals and Projector Materials
- Add decals to the editor M9
- Add projector materials to the editor M10

### Integrate Haxe to the Editor
- Check Haxe integration with the editor M11
- Migrate the runtime to Haxe M12
- Check speed against Haxe and add reflection support M13

## For Beta 4 - Where nature meets light

Beta 4 delivers a playable landscape that combines editable terrain, dense vegetation, weather, and water. Upgrade
Atlas's existing terrain, atmosphere, cloud, and water systems where possible. Keep open-world performance and memory
budgets in view throughout implementation.

### Atmosphere and lighting

- Upgrade the existing sky with physically based atmospheric scattering and consistent lighting across PBR, DDGI, and
  Photon M1
- Upgrade the volumetric lighting and global volumes
- Add shared weather controls for cloud cover, fog, and wind, with parameters available to scenes and the editor M2
- Add volumetric clouds and efficient cloud shadows M3
- Add height-dependent atmospheric fog M4

### Terrain

- Unify heightmap and procedural terrain creation around an editable terrain representation M5
- Add terrain chunks with streaming, continuous LOD, and frustum and distance culling M6
- Add editor sculpting tools M7
- Add height- and slope-based material blending, including triplanar mapping where needed M8
- Keep terrain collision aligned with the editable terrain and its LOD M9

### Vegetation

- Scatter foliage from terrain height, slope, and biome data with editable density controls M10
- Render grass, trees, bushes, and flowers through GPU-driven instancing M11
- Add distance-based LOD and frustum and distance culling for vegetation M12
- Animate grass and branches with shared wind; support two-sided shading and leaf translucency M13

### Water

- Add lake and river surfaces with shoreline blending against terrain M14
- Add procedural waves, reflection and refraction, and water absorption and scattering M15

### Beta 4 release gate

- Deliver a sample landscape that demonstrates terrain editing, collision, vegetation, weather, and water M16
- Meet documented frame-time and memory budgets on target hardware in representative open-world scenes M17
- Verify motion blur in the sample landscape and document any remaining limitations M18

---

## For Beta 3 - Bringing a world to life

### Editor and User Experience

- Redesign the Atlas Editor UI with a modern, consistent visual style M1
- Improve the Scene Hierarchy, Inspector, Asset Browser and editor docking system M2
- Add editor quality-of-life features: better gizmos, keyboard shortcuts, drag-and-drop workflows and undo/redo support
  M3

### Animation

- Add skeletal animation, GPU skinning and animation importing (glTF) M4
- Implement an animation playback system with interpolation, looping, blending and crossfading M5
- Introduce animation state machines with parameters, transitions and an editor graph M6
- Add an animation timeline and animation preview tools M7

### Asset Pipeline and Scene Workflow

- Improve the asset importing pipeline and introduce reliable asset reimporting and hot reload M13
- Add reusable scene prefabs with editable properties and instancing M14
- Improve asset serialization, dependency tracking and project organization M15

### Final Integration

- Build a complete demo scene showcasing animated characters, procedural materials and the redesigned editor M17

---

## For Beta 2

- Investigate and move shaders to slang _M1_
- Add better support for Vulkan in Opal _M2_

- Move Photon to a spectral renderer _M3_
- Add dispersion, volumes and accurate caustics to Photon _M4_
- Add iridescence and SSS to Photon _M5_
- Introduce denoising and ReSTIR DI to Atlas _M6_
- Make Photon real-time by using different techniques _M7_

- Fix PBR SSR and DDGI isssues and add transmission, refraction and fresnel to the PBR pipeline _M8_
- Add geometry physical displacement and tessellation _M9_

- Add Bezel Jolt softbodies and cloth simulation _M10_
- _Optional:_ Revamp Bezel Native

- Move Photon to slang to be prepared for Windows _M14_
- Add Vulkan Ray Tracing API support _M15_
- Build Atlas for Windows and Linux _M16_

---

## Other Betas

- Beta 5: Material editor, shader graph, procedural materials, decals and projector materials
- Beta 6: AI system + visual scripting for decision trees and more, save system
- Beta 7: Better particle system, volumetric particle effects, lightmap baking
- Beta 8: Multiplayer networking, replication and server-client architecture
- Beta 9: Add extension support, further improve editor and user experience, and polish the engine for release

## Other Features

- 2D rendering and 2D features
- Destruction and fracture simulation
- Realistic water support
- Volumetric fog and clouds
- Volumetric lighting and shadows
- Localization and internationalization support
- Visual scripting support
- Procedural animation and rigging framework
- Procedural geometry framework
- Dynamic weather
- Digital humans and facial animation
- Multi-user collaborative editing
- VR and AR support
- Cinematic sequencer
- Voxel geometry
- Procedural audio graph
- Strand-based hair and fur simulation
- Massive-scale entity management and streaming
