#include "atlas/window.h"
#include "atlas/audio.h"
#include "aurora/terrain.h"
#include "valley.h"
#include "atlas/effect.h"
#include <array>
#include <future>
#include <chrono>
#include <filesystem>
#include <cstdlib>
#include <iostream>
#include <string_view>

class MainScene : public Scene {
    Terrain terrain;
    ModelMesh water;
    Camera camera;
    std::optional<AudioPlayer> brook;
    float elapsed = 0;
    bool touring = true;
    bool cut = true;
    using Clock = std::chrono::steady_clock;
    Clock::time_point previous{};
    Clock::time_point started = Clock::now();
    std::array<float, 300> times{};
    size_t frames = 0;
    int sweepFrame = 0;
    int sweepLength = 0;
    int offlineShot = 0;
    int offlineFrames = 0;
    const bool reel = std::getenv("ATLAS_FOREST_REEL") != nullptr;

    void measure() {
        auto now = Clock::now();
        if (cut || previous == Clock::time_point{}) {
            frames = 0;
        } else {
            times[frames++] =
                std::chrono::duration<float, std::milli>(now - previous)
                    .count();
            if (frames == times.size()) {
                float total = 0;
                for (float t : times)
                    total += t;
                std::ranges::sort(times);
                std::cout << 1000.f * frames / total << " FPS, p95 "
                          << times[284] << " ms, p99 " << times[296] << " ms"
                          << std::endl;
                frames = 0;
            }
        }
        previous = now;
    }
    std::unique_ptr<RenderTarget> screen;
    std::shared_ptr<ColorCorrection> grade =
        ColorCorrection::create({.5f, 1.06f, 1.05f});
    static constexpr auto assets = "private/woodland/";

    struct View {
        Key key;
        float x, z, lift, dx, dy, dz;
        float fov;
    };

    static inline const std::array<View, 8> views{
        {{Key::Key1, -48, -140, 1.59f, 3, -3.7f, -13, 69.f},
         {Key::Key2, 55, -150, 1.76f, -23, 1.9f, 17, 58.f},
         {Key::Key3, valley::brook(456) + 2.45f, 456, 1.28f,
          valley::brook(463) - valley::brook(456) - 2.36f, -2.57f, 7, 42.f},
         {Key::Key4, 105, -80, 31, -94, -25, 69, 61.f},
         {Key::Key5, valley::channel(-425) - 5.3f, -425, 1.24f, -11, -.65f, 21,
          52.f},
         {Key::Key6, -32, -142, 1.41f, -18, 5.3f, -1.5f, 61.f},
         {Key::Key7, valley::brook(-134) + .58f, -134, 1.49f,
          valley::brook(-127) - valley::brook(-134) - .58f, -5.9f, 7, 53.f},
         {Key::Key8, valley::brook(462) + 2.26f, 462, 1.2f,
          valley::brook(469) - valley::brook(462) - 2.2f, -2.44f, 7, 39.f}}};

    void select(const View &view) {
        camera.fov = view.fov;
        grade->params.exposure = view.key == Key::Key3   ? .26f
                                 : view.key == Key::Key8 ? .36f
                                 : view.key == Key::Key1 ? .89f
                                                         : .16f;
        const float y =
            std::max(0.f, valley::elevation(view.x, view.z)) + view.lift;
        camera.setPosition({view.x, y, view.z});
        camera.lookAt({view.x + view.dx, y + view.dy, view.z + view.dz});
        touring = false;
        cut = true;
    }

    void track(const View &view, float t) {
        const float h =
            std::max(0.f, valley::elevation(view.x, view.z)) + view.lift;
        const float travel = view.key == Key::Key4 ? 12.f
                             : view.fov < 54.f     ? 1.13f
                                                   : 1.8f;
        const float step = travel * t / std::hypot(view.dx, view.dz);
        const float x = view.x + view.dx * step;
        const float z = view.z + view.dz * step;
        const float y = h + .14f * t;
        camera.setPosition({x, y, z});
        camera.lookAt({x + view.dx - .08f * t * view.dz, y + view.dy + t * .46f,
                       z + view.dz + .08f * t * view.dx});
    }

    static float clearOfCamera(glm::vec2 p) {
        if (std::abs(p.x - valley::channel(p.y) - 14.f) < 7.7f)
            return 0.f;
        for (const auto &v : views) {
            const glm::vec2 delta = p - glm::vec2(v.x, v.z);
            if (glm::dot(delta, delta) < 7.f)
                return 0.f;
        }
        return 1.f;
    }

    static float woodland(glm::vec2 p) {
        float trail = std::abs(p.x + 42.f + 2.f * std::sin(p.y * .21f));
        float gap = std::clamp((trail - 1.6f) * .38f, .09f, 1.f);
        float opening = std::min(glm::distance(p, glm::vec2(-48.f, -142.f)),
                                 glm::distance(p, glm::vec2(-56.f, -146.f)));
        float brookGap = std::abs(p.x - valley::brook(p.y) + 10.f);
        float light = glm::smoothstep(1.5f, 7.f, brookGap);
        return light * valley::canopy(p.x, p.y) * clearOfCamera(p) * gap *
               std::clamp((opening - 5.85f) * .4f, 0.f, 1.f);
    }

    static float grassland(glm::vec2 p) {
        float edge = std::abs(p.x - valley::channel(p.y) - 14.f);
        return 1.f - .96f * valley::canopy(p.x, p.y) *
                         glm::smoothstep(4.f, 12.f, edge);
    }

    static float meadow(glm::vec2 p) {
        const float clump = .62f + .3f * std::sin(.37f * p.x + .29f * p.y) +
                            .22f * std::cos(.83f * p.y - .51f * p.x);
        return grassland(p) * std::clamp(clump, 0.f, 1.f) * clearOfCamera(p);
    }

    static float edge(glm::vec2 p) {
        const float c = valley::canopy(p.x, p.y);
        return 4.f * c * (1.f - c) * clearOfCamera(p);
    }

    static float forestFloor(glm::vec2 p) {
        const float patch = .5f + .4f * std::sin(.9f * p.x - .6f * p.y) +
                            .3f * std::cos(1.3f * p.y + .4f * p.x);
        return valley::canopy(p.x, p.y) * std::clamp(patch, 0.f, 1.f);
    }

    static float brookClearance(glm::vec2 p) {
        float distance = 10.f;
        for (const auto &v : views) {
            if (v.key != Key::Key3 && v.key != Key::Key7 && v.key != Key::Key8)
                continue;
            const auto travel = glm::normalize(glm::vec2(v.dx, v.dz));
            const auto delta = p - glm::vec2(v.x, v.z);
            const auto along = std::clamp(glm::dot(delta, travel), -.6f, .6f);
            distance = std::min(distance, glm::length(delta - along * travel));
        }
        return glm::smoothstep(.72f, 1.36f, distance);
    }

    static float flowers(glm::vec2 p) {
        float patch = .46f + .34f * std::sin(p.x * .68f + p.y * .41f) +
                      .29f * std::cos(p.y * .82f - p.x * .27f);
        return grassland(p) * brookClearance(p) * std::clamp(patch, 0.f, 1.f);
    }

    void populate(bool detailed) {
        unsigned seed = 49;
        auto scatter = [&](std::string name, float density, float range,
                           glm::vec2 scale, glm::vec2 heights, size_t limit,
                           glm::vec2 lod, float breeze, bool shadows,
                           bool slope, float sink, float (*mask)(glm::vec2),
                           unsigned pairing = 0, float handoff = 0.f, bool hero = false) {
            const bool tree = range > 200 || hero;
            const auto path = name.ends_with(".obj") ? "meadow/" + name
                                                     : assets + name + ".gltf";
            terrain.addVegetation(
                {.model = Workspace::get().createResource(path, name,
                                                          ResourceType::Model),
                 .density = density,
                 .renderDistance = range,
                 .scaleRange = scale,
                 .elevationRange = heights,
                 .maximumSlope = heights.y < 5 ? 66.f
                                 : slope       ? 49.f
                                               : 38.f,
                 .heightOffset = sink,
                 .seed = pairing ? pairing : seed++,
                 .maxInstances = limit,
                 .alignToSlope = slope,
                 .castsShadows = shadows,
                 .lodDistances = lod,
                 .wind = {breeze, breeze * .38f},
                 .densityMask = mask,
                 .shadowDistance = hero ? 80.f : range > 200 ? 96.f : range <= 17 ? 7.f : 19.f,
                 .preserveLodComponents =
                     range > 200 || hero || name == "young_alder" ||
                     name == "grass.obj" || name == "rushes",
                 .varyFoliageColor = breeze > 0.f,
                 .widthVariation = tree ? .29f : .12f,
                 .pathTracingDistance = handoff > 0.f ? .5f : tree ? 62.f : name == "young_alder" ? 30.f :
                                        name == "rock_09_single" ? 6.f : range > 48 ? 16.f : 10.f,
                 .handoffDistance = handoff});
        };
        scatter("grass.obj", 8.4f, 40, {.67f, 1.22f}, {-.12f, 152}, 99000,
                {10, 22}, .13f, false, true, 0, grassland);
        for (std::string name : {"poppy", "flax", "daisy"})
            scatter(name + ".obj", name == "daisy" ? 1.38f : .18f, 56,
                    {.62f, 1.16f}, {.4f, 85}, 13000, {14, 32}, .19f, false,
                    true, 0, flowers);
        if (!detailed)
            return;
        const auto realistic = std::filesystem::exists(
            std::filesystem::path(TEST_PATH) / "resources" / assets / "broadleaf_b.gltf");
        const auto crowns = std::filesystem::path(TEST_PATH) / "resources" / assets;
        const bool baked = realistic && std::filesystem::exists(crowns / "crown_a.gltf") &&
                           std::filesystem::exists(crowns / "crown_b.gltf");
        const float handoff = baked ? 52.f : realistic ? 72.f : 0.f;
        if (baked) {
            scatter("crown_a", .02f, 620, {1.34f, 2.36f}, {1.1f, 320}, 200000,
                    {180, 370}, .008f, true, false, -.14f, woodland, 7001, handoff);
            scatter("crown_b", .015f, 460, {.73f, 1.53f}, {.35f, 73}, 200000,
                    {150, 300}, .011f, true, false, -.1f, woodland, 7002, handoff);
        } else {
            scatter("grove", .02f, 520, {.78f, 1.38f}, {1.1f, 320}, 200000,
                    realistic ? glm::vec2(70, 150) : glm::vec2(32, 94), .011f, true, false, -.14f,
                    woodland, 7001, handoff);
            scatter("alder", .015f, 290, {.62f, 1.3f}, {.35f, 73}, 200000,
                    realistic ? glm::vec2(64, 130) : glm::vec2(27, 74), .016f, true, false, -.1f,
                    woodland, 7002, handoff);
        }
        if (realistic) {
            scatter("broadleaf_a", .02f, handoff, {1.34f, 2.36f}, {1.1f, 320}, 200000,
                    {17, 32}, .008f, true, false, -.14f, woodland, 7001, 0.f, true);
            scatter("broadleaf_b", .015f, handoff, {.73f, 1.53f}, {.35f, 73}, 200000,
                    {16, 31}, .011f, true, false, -.1f, woodland, 7002, 0.f, true);
        }
        scatter("fir", .013f, 420, {.8f, 1.51f}, {10, 265}, 22000, {38, 115},
                .009f, true, false, -.24f, woodland);
        scatter("shrub_02_single", .127f, 93, {.46f, 1.32f}, {.35f, 132}, 3500,
                {15, 35}, .066f, true, false, -.08f, woodland);
        scatter("fern_02_single", 1.4f, 32, {.72f, 2.13f}, {.04f, 112}, 16000,
                {9, 20}, .15f, false, true, -.01f,
                [](glm::vec2 p) { return valley::canopy(p.x, p.y); });
        scatter("shrub_sorrel_01_single", 9.f, 16, {2.1f, 6.8f}, {.1f, 91}, 30000,
                {5, 10}, .064f, true, true, -.006f,
                [](glm::vec2 p) {
                    const float patch = .52f + .36f * std::sin(1.71f * p.x + 1.38f * p.y)
                                              + .32f * std::cos(2.84f * p.x - .81f * p.y);
                    return valley::canopy(p.x, p.y) * glm::smoothstep(.1f, .74f, patch);
                });
        scatter("grass_medium_01_single", 2, 24, {1, 2.45f}, {-.12f, 118}, 6200,
                {7, 16}, .19f, false, true, 0, grassland);
        scatter("grass_medium_01_single", 4.4f, 27, {.84f, 2.48f}, {-.04f, 2.4f},
                36000, {8, 17}, .16f, false, false, -.04f, brookClearance);
        scatter("rock_moss_set_01_single", .006f, 140, {.25f, 1.36f},
                {-1.25f, 260}, 670, {17, 53}, 0, true, true, -.11f,
                clearOfCamera);
        scatter("rock_09_single", .3f, 15, {.7f, 3.5f}, {-2.f, 137}, 2400,
                {3, 7}, 0, false, true, -.01f, nullptr);
        scatter("rock_09_single", 2.8f, 27, {.65f, 2.7f}, {-.28f, .45f}, 15000,
                {6, 14}, 0, true, true, -.05f, [](glm::vec2 p) {
                    const float distance = std::abs(p.x - valley::brook(p.y));
                    return (1.f - glm::smoothstep(2.f, 3.6f, distance)) *
                           glm::smoothstep(.26f, .65f, valley::noise(p.x * .8f, p.y * .8f));
                });
        scatter("tree_stump_01_single", .006f, 48, {.55f, 1.19f}, {.36f, 150},
                100, {8, 21}, 0, true, true, -.06f, woodland);
        scatter("dead_tree_trunk_02_single", .0028f, 56, {.68f, 1.21f},
                {.14f, 132}, 65, {9, 24}, 0, true, true, -.06f, woodland);
        scatter("rock_moss_set_01_single", .22f, 46, {.32f, 1.17f},
                {-.77f, 1.58f}, 1050, {6, 18}, 0, false, true, -.11f,
                clearOfCamera);
        scatter("grass.obj", 4.2f, 28, {.74f, 1.23f}, {.07f, 3.8f}, 38000, {9, 19},
                .14f, false, false, -.025f, nullptr);
        scatter("fern_02_single", 2.4f, 28, {.56f, 1.77f}, {.09f, 1.45f}, 3700,
                {6, 14}, .11f, false, true, -.02f, nullptr);
        scatter("shrub_sorrel_01_single", 4.3f, 23, {2.6f, 5.8f}, {.05f, 1.64f},
                3700, {6, 12}, .09f, false, true, -.005f, nullptr);
        scatter("rock_09_single", .9f, 14, {1.1f, 3.3f}, {-.42f, .34f}, 2400,
                {3, 7}, 0, true, true, -.028f, nullptr);
        if (std::filesystem::exists(std::filesystem::path(TEST_PATH) /
                                    "resources" / assets / "rushes.gltf"))
            scatter("rushes", 1.65f, 32, {.92f, 1.67f}, {-.18f, .84f}, 4200,
                    {6, 14}, .07f, true, false, 0, [](glm::vec2 p) {
                        float clump = std::sin(.92f * p.x + 1.51f * p.y) +
                                      .71f * std::cos(2.26f * p.x - .73f * p.y);
                        return brookClearance(p) * glm::smoothstep(-.46f, .32f, clump);
                    });
        const auto pack = std::filesystem::path(TEST_PATH) / "resources" / assets;
        if (std::filesystem::exists(pack / "spreading_oak.gltf"))
            scatter("spreading_oak", .004f, 235, {.72f, 1.18f}, {1, 117}, 2400,
                    realistic ? glm::vec2(70, 150) : glm::vec2(26, 64), .01f, true, false, -.15f,
                    woodland, 0, handoff);
        if (std::filesystem::exists(pack / "young_alder.gltf"))
            scatter(realistic ? "broadleaf_b" : "young_alder", realistic ? .014f : .032f, 79,
                    realistic ? glm::vec2(.42f, .78f) : glm::vec2(.45f, 1.15f), {.5f, 98}, 1250,
                    {15, 34}, .029f, true, false, -.08f, [](glm::vec2 p) {
                        float patch = std::sin(.46f * p.x + .21f * p.y) +
                                      .78f * std::cos(.36f * p.y - .17f * p.x);
                        return woodland(p) * glm::smoothstep(-.52f, .67f, patch);
                    });
        const auto lush = [&](std::string name, int count, float density, float range,
                              glm::vec2 size, glm::vec2 heights, glm::vec2 lod, float breeze,
                              bool shadows, float sink, float (*mask)(glm::vec2)) {
            for (int i = 0; i < count; ++i)
                if (std::filesystem::exists(pack / (name + "_" + std::to_string(i) + ".gltf")))
                    scatter(name + "_" + std::to_string(i), density, range, size, heights,
                            60000, lod, breeze, shadows, true, sink, mask);
        };
        lush("grass_medium_02", 3, .42f, 30, {.9f, 1.55f}, {.05f, 140}, {9, 19}, .17f, false,
             -.02f, meadow);
        lush("celandine_01", 3, .05f, 30, {.75f, 1.2f}, {.3f, 90}, {10, 21}, .12f, false, -.01f,
             flowers);
        lush("dandelion_01", 3, .03f, 30, {.8f, 1.25f}, {.3f, 90}, {9, 18}, .1f, false, -.01f,
             flowers);
        lush("weed_plant_02", 3, .05f, 38, {.7f, 1.3f}, {.2f, 110}, {12, 25}, .1f, true, -.02f,
             edge);
        lush("periwinkle_plant", 3, .16f, 26, {.9f, 1.6f}, {.2f, 120}, {8, 16}, .05f, false,
             -.01f, forestFloor);
        lush("nettle_plant", 3, .04f, 36, {.8f, 1.3f}, {.3f, 110}, {10, 22}, .08f, true, -.02f,
             edge);
        lush("shrub_03", 4, .045f, 70, {.9f, 1.7f}, {.3f, 120}, {20, 44}, .05f, true, -.04f,
             edge);
        lush("shrub_04", 1, .01f, 70, {.8f, 1.4f}, {.3f, 120}, {16, 36}, .04f, true, -.04f,
             woodland);
        lush("boulder_01", 1, .0007f, 260, {.35f, .9f}, {-1.f, 220}, {45, 120}, 0, true, -.35f,
             clearOfCamera);
        lush("rock_07", 1, .004f, 120, {.5f, 1.6f}, {-1.f, 200}, {24, 60}, 0, true, -.1f,
             clearOfCamera);
        lush("tree_stump_02", 1, .0025f, 64, {.7f, 1.1f}, {.3f, 140}, {16, 36}, 0, true, -.05f,
             woodland);
        for (std::string name : {"english_oak", "leaning_oak", "bare_oak"})
            if (std::filesystem::exists(pack / (name + ".gltf")))
                scatter(name, name == "bare_oak" ? .0006f : .0026f, 205,
                        {.62f, 1.04f}, {1.6f, 109}, 1100, {20, 52},
                        name == "bare_oak" ? 0.f : .009f, true, false, -.21f, woodland);
    }

    void tour() {
        grade->params.exposure = .16f;
        camera.fov = 60.f;
        const auto [x, y, z, lift] = valley::flight(elapsed);
        camera.setPosition({x, y, z});
        camera.lookAt(
            {valley::channel(z - 18.f) + 5.f, 2.4f + lift * .28f, z - 18.f});
    }

    void rivers() {
        // Two ribbons extend into the banks. The terrain masks their edges.
        for (int stream = 0; stream < 2; ++stream) {
            for (int z = -1024; z <= 1024; ++z) {
                const float center =
                    stream ? valley::brook(z) : valley::channel(z);
                for (int dx = -14; dx <= 14; ++dx) {
                    const float x = center + dx;
                    CoreVertex v;
                    float phase = x * .81f + z * 1.7f;
                    float swell = z * .64f - x * 1.14f;
                    v.position = {
                        x, .018f * std::sin(phase) + .013f * std::sin(swell),
                        float(z)};
                    const float wave = -.018f * std::cos(phase);
                    const float cross = -.013f * std::cos(swell);
                    v.normal = {.81f * wave - 1.14f * cross, 1.f,
                                1.7f * wave + .64f * cross};
                    v.tangent = {1.f, 0.f, 0.f};
                    v.bitangent = {0.f, 0.f, 1.f};
                    v.textureCoordinate = {float(dx), float(z)};
                    const auto i =
                        static_cast<unsigned int>(water.vertices.size());
                    water.vertices.push_back(v);
                    if (z > -1024 && dx > -14)
                        water.indices.insert(
                            water.indices.end(),
                            {i - 30, i - 1, i - 29, i - 29, i - 1, i});
                }
            }
        }
        water.attachTexture(Texture::fromResource(
            Workspace::get().createResource("water_normal.png", "River ripples",
                                            ResourceType::Image),
            TextureType::Normal));
        water.material.textureScale = {.18f, .115f};
        water.material.albedo = {.009f, .025f, .021f, 1.f};
        water.material.reflectivity = .037f;
        water.material.normalMapStrength = .49f;
        water.material.detailNormalScale = 2.37f;
        water.material.transmittance = .16f;
        water.material.roughness = .085f;
        water.material.ior = 1.333f;
        water.material.attenuationColor = {.21f, .76f, .67f, 1.f};
        water.material.attenuationDistance = 3.f;
        water.castsShadows = false;
    }

    std::vector<Texture> getGroundTextures() {
        std::vector<std::tuple<std::string, TextureType>> pathsAndType = {
            std::make_tuple("textures/groundDiffuse.png", TextureType::Color),
            std::make_tuple("textures/groundAO.png", TextureType::AO),
            std::make_tuple("textures/groundNormalGL.png", TextureType::Normal),
            std::make_tuple("textures/groundDisplacement.png",
                            TextureType::Parallax),
            std::make_tuple("textures/groundRoughness.png",
                            TextureType::Roughness),
        };

        std::vector<Texture> textures;

        for (auto element : pathsAndType) {
            const auto resource = Workspace::get().createResource(
                std::get<0>(element), std::get<0>(element),
                ResourceType::Image);
            textures.push_back(
                Texture::fromResource(resource, std::get<1>(element)));
        }

        return textures;
    }

  public:
    void initialize(Window &window) override {
        if (window.isOfflineRendering()) {
            if (auto shot = std::getenv("ATLAS_FOREST_SHOT"))
                offlineShot = std::clamp(std::atoi(shot), 0, int(views.size()));
            const auto frames = std::getenv("ATLAS_FOREST_FRAMES");
            offlineFrames = frames ? std::max(1, std::atoi(frames)) : 6240;
        } else if (reel)
            sweepLength = 228;
        else if (const char *length = std::getenv("ATLAS_FOREST_SWEEP"))
            sweepLength = std::clamp(std::atoi(length), 16, 10000);
        auto &workspace = Workspace::get();
        workspace.setRootPath(std::string(TEST_PATH) + "/resources");
        auto data = std::make_shared<TerrainData>(
            TerrainDataDescriptor{1025, 1025, {2, 2}});
        const auto pack =
            std::filesystem::path(TEST_PATH) / "resources" / assets;
        const bool detailed =
            std::filesystem::exists(pack / "fir.gltf") &&
            std::filesystem::exists(pack / "ganges_river_pebbles_Rough.jpg");
        std::vector<std::pair<float, float>> samples(1025 * 1025);
        std::array<std::future<void>, 8> jobs;
        for (int lane = 0; lane < int(jobs.size()); ++lane)
            jobs[lane] = std::async(std::launch::async, [&, lane] {
                for (int z = lane; z <= 1024; z += jobs.size())
                    for (int x = 0; x <= 1024; ++x) {
                        glm::vec2 p(2 * x - 1024, 2 * z - 1024);
                        float y = valley::elevation(p.x, p.y);
                        samples[z * 1025 + x] = {y, detailed && y < 150.f ? grassland(p) : 0.f};
                    }
            });
        for (auto &job : jobs)
            job.get();
        for (int z = 0; z <= 1024; ++z) {
            for (int x = 0; x <= 1024; ++x) {
                const auto [y, grass] = samples[z * 1025 + x];
                data->setElevation(x, z, y);
                const float px = 2.f * x - 1024.f;
                const float pz = 2.f * z - 1024.f;
                const float reach = std::min(std::abs(px - valley::channel(pz)),
                                             std::abs(px - valley::brook(pz)));
                if (detailed && reach > 105.f) {
                    data->setPaint(x, z, {0, static_cast<uint8_t>(255.f * std::clamp(
                                              (reach - 105.f) / 115.f, 0.f, 1.f)), 0, 0});
                    continue;
                }
                if (detailed && y < 150.f) {
                    float litter = (1.f - grass) *
                                   std::clamp((150.f - y) / 45.f, 0.f, 1.f);
                    float bank = std::clamp(.65f - y, 0.f, 1.f);
                    float cover = std::max(litter, bank);
                    if (y < .42f) {
                        auto pebbles = static_cast<uint8_t>(
                            255.f * glm::smoothstep(-.42f, .12f, -y));
                        data->setPaint(x, z,
                                       {0, 0, pebbles,
                                        static_cast<uint8_t>(255 - pebbles)});
                        continue;
                    }
                    if (cover > .025f)
                        data->setPaint(
                            x, z,
                            {0, 0, 0, static_cast<uint8_t>(245.f * cover)});
                }
            }
        }
        terrain = Terrain(data);
        terrain.collisionEnabled = false;
        terrain.rayTracingLod = 1;
        terrain.lodDistance = 99.f;
        auto layers = Terrain::defaultBiomes();
        if (detailed) {
            auto surface = [&](int index, std::string name, float size,
                               Color tint) {
                auto &layer = layers[index];
                layer.color = tint;
                layer.textureSize = size;
                layer.textureVariation = .94f;
                auto map = [&](std::string suffix, TextureType type) {
                    auto file = name + "_" + suffix + ".jpg";
                    layer.attachTexture(Texture::fromResource(
                        workspace.createResource(assets + file, file,
                                                 ResourceType::Image),
                        type));
                };
                map("Diffuse", TextureType::Color);
                map("nor_gl", TextureType::Normal);
                map("Rough", TextureType::Roughness);
            };
            surface(0, "grass_ground", 4.7f, {.4f, .72f, .29f, 1.f});
            surface(1, "forest_canopy", 150.f, {1.f, 1.f, 1.f, 1.f});
            layers[2] = Biome("Riverbed", Color{1.f, 1.f, 1.f, 1.f});
            surface(2, "ganges_river_pebbles", 2.1f, {.39f, .345f, .22f, 1.f});
            surface(3, "forest_leaves_03", 3.15f, {.73f, .72f, .54f, 1.f});
        } else {
            std::cerr << "Run python tests/VegetationFlagship/woodland.py for "
                         "the forest assets.\n";
            for (const auto &texture : getGroundTextures())
                layers[0].attachTexture(texture);
            layers[0].color = {.58f, .91f, .38f, 1.f};
        }
        layers[1].minSlope = detailed ? .58f : .32f;
        if (!detailed) {
            layers[2].minHeight = 325.f;
            layers[2].heightBlend = 80.f;
        }
        for (const auto &layer : layers)
            terrain.addBiome(layer);
        populate(detailed);
        window.addObject(&terrain);
        tour();
        camera.fov = 60.f;
        camera.nearClip = .08f;
        camera.farClip = 1240.f;
        camera.movementSpeed = 4.f;
        window.setCamera(&camera);
        auto sky = getEnvironment();
        sky.globalClouds.enabled = true;
        sky.globalClouds.coverage = .53f;
        sky.globalClouds.density = 1.25f;
        sky.lightBloom.maxSamples = 0;
        sky.globalClouds.shadowStrength = .46f;
        sky.fog.intensity = .00012f;
        sky.fog.maxDistance = 880.f;
        sky.fog.color = {.55f, .7f, .93f, 1.f};
        sky.fog.heightFalloff = .008f;
        sky.diffuseBounce = 1.8f;
        sky.look = {1.16f, 1.04f, 0.f, .55f};
        sky.sunShadowSoftness = 1.68f;
        sky.volumetricLighting = {.enabled = true,
                                  .density = .19f,
                                  .weight = .014f,
                                  .decay = .94f,
                                  .exposure = .76f,
                                  .maxDistance = 25.f};
        setEnvironment(sky);
        setAmbientColor({1.f, .92f, .72f, 1.f});
        setAmbientIntensity(.52f);
        atmosphere.enable();
        atmosphere.cycle = false;
        atmosphere.sky.solarIrradiance = 9.1f;
        atmosphere.sky.mieScattering = {.0012f, .0012f, .0012f};
        atmosphere.sky.rayleighScattering = {.0046f, .0139f, .0418f};
        atmosphere.sunColor = {1.f, .905f, .745f, 1.f};
        atmosphere.sunSize = 1.85f;
        atmosphere.setTime(14.1f);
        atmosphere.useGlobalLight();
        atmosphere.castShadowsFromSunlight(2560);
        setUseAtmosphereSkybox(true);
        window.useDeferredRendering();
        const char *renderer = std::getenv("ATLAS_TEST_RENDERER");
        const std::string_view mode = window.isOfflineRendering() ? "path" : renderer ? renderer : "ddgi";
        if (mode == "ddgi") {
            window.enableGlobalIllumination();
#if defined(METAL) || defined(VULKAN)
            if (auto gi = window.ddgiSystem) {
                gi->traceDirectShadows = false;
                gi->raysPerProbe = 96;
                gi->probeUpdateStride = 4;
                gi->maxRayDistance = 32.f;
                gi->hysteresis = .89f;
                gi->probeSpace->debugColor = {1.65f, 1.55f, 1.37f, 0.f};
                std::cout << "DDGI enabled with raster canopy shadows"
                          << std::endl;
            }
#endif
        } else if (mode == "path") {
            window.enablePathTracing();
            if (!window.usePathTracing)
                std::cerr << window.getPathTracingError() << '\n';
        }
        if (window.usePathTracing) {
            rivers();
            water.material.transmittance = 1.f;
            window.addObject(&water);
        } else {
            sky.waterLevel = 0.f;
            setEnvironment(sky);
        }
        window.setRealtimePBRFeatures(photon::NormalRealtimePBRFeatures |
                                      photon::IndirectLighting |
                                      photon::Transmission);
        window.enableSSR();
        window.setSSRQuality(1);
        if (!window.usePathTracing)
            window.enableDLSSSuperResolution();
        screen =
            std::make_unique<RenderTarget>(window, RenderTargetType::Scene);
        screen->addEffect(grade);
        screen->display(window);
        screen->show();
        window.addRenderTarget(screen.get());
        if (!alcGetCurrentContext()) {
            std::cerr << "No audio context, continuing silently.\n";
            return;
        }
        brook.emplace();
        brook->setSource(workspace.createResource("meadow/brook.wav", "Brook",
                                                  ResourceType::Audio));
        brook->setLoop(true);
        brook->play();
    }

    void update(Window &window) override {
        if (offlineShot) {
            const auto &view = views[offlineShot - 1];
            if (cut) {
                select(view);
                grade->params.contrast = 1.f;
                if (offlineShot == 1 || offlineShot == 6)
                    grade->params.exposure = 1.65f;
            }
            track(view, offlineFrames == 1 ? 0.f : window.getTime() * 24.f / (offlineFrames - 1) - .5f);
            cut = false;
            return;
        }
        if (sweepLength) {
            const int index = sweepFrame / sweepLength;
            if (index > int(views.size())) {
                window.close();
                return;
            }
            if (sweepFrame % sweepLength == 0) {
                if (index)
                    select(views[index - 1]);
                std::cout << "Shot " << index << " upscaler "
                          << int(window.getActiveUpscaler()) << std::endl;
            }
            if (reel && index)
                track(views[index - 1],
                      (sweepFrame % sweepLength - 133.5f) / 179.f);
            ++sweepFrame;
        }
        for (const auto &v : views)
            if (window.isKeyPressed(v.key))
                select(v);
        if (window.isKeyPressed(Key::F)) {
            touring = !touring;
            cut = touring;
        }
        if (window.isKeyPressed(Key::R)) {
            elapsed = 0;
            touring = true;
            cut = true;
        }
        if (touring) {
            elapsed = std::min(260.f, elapsed + window.getDeltaTime());
            tour();
        } else if (!cut && !sweepLength) {
            camera.update(window);
        }
        auto sky = getEnvironment();
        const auto eye = camera.position;
        const float mist =
            valley::canopy(eye.x, eye.z) *
            std::clamp((14.f - eye.y + valley::elevation(eye.x, eye.z)) * .1f,
                       0.f, 1.f);
        sky.volumetricLighting.density = .018f + .05f * mist;
        sky.volumetricLighting.weight = .003f + .007f * mist;
        setEnvironment(sky);
        if (cut)
            window.resetCameraHistory();
        static const bool timing = std::getenv("ATLAS_MEASURE") != nullptr;
        if (timing) {
            if (window.currentFrame == 2)
                std::cout << "Through first frame: " << std::chrono::duration<float>(
                    Clock::now() - started).count() << " s" << std::endl;
            if (sweepLength && (sweepFrame - 1) % sweepLength < 32)
                previous = {};
            else
                measure();
        }
        cut = false;
    }
};

int main() {
    WindowConfiguration settings;
    settings.title = "Atlas | Twin Rivers";
    settings.width = 1920;
    settings.height = 1080;
    settings.renderScale = 1.f;
    if (const char *scale = std::getenv("ATLAS_FOREST_SCALE")) {
        float value = std::strtof(scale, nullptr);
        if (value >= .5f && value <= 1.f)
            settings.renderScale = value;
    }
    settings.ssaoScale = .4f;
    settings.validationLayers =
        std::getenv("ATLAS_FOREST_VALIDATION") != nullptr;
    if (std::getenv("ATLAS_FOREST_REEL"))
        settings.captureFrameRate = 60;
    settings.mouseCaptured =
        !settings.captureFrameRate && !std::getenv("ATLAS_FOREST_SWEEP") &&
        !std::getenv("ATLAS_FOREST_OFFLINE");
    Window window(settings);
    MainScene scene;
    if (auto folder = std::getenv("ATLAS_FOREST_OFFLINE")) {
        const auto frames = std::getenv("ATLAS_FOREST_FRAMES");
        const auto samples = std::getenv("ATLAS_FOREST_SAMPLES");
        window.enableOfflineRendering(folder, 24, frames ? std::max(1, std::atoi(frames)) : 6240,
                                      samples ? std::max(1, std::atoi(samples)) : 64);
    }
    window.setScene(&scene);
    window.run();
}
