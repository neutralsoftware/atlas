#include "atlas/window.h"
#include "atlas/effect.h"
#include "aurora/terrain.h"
#include "hero.h"
#include <array>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <future>
#include <iostream>
#include <string_view>

class HeroScene : public Scene {
    struct Shot {
        Key key;
        const hero::Set *set;
        glm::vec2 offset;
        float lift, yaw, pitch, fov;
        float time, irradiance;
        float coverage, density, cloudShadow;
        float fog, fogFalloff;
        Color fogColor;
        float ambient;
        Color ambientColor;
        float bounce, softness, exposure, contrast, saturation;
    };

    static inline const std::array<Shot, 5> shots{{
        {Key::Key1, &hero::hillside, {-11.f, -3.f}, 1.48f, -3.f, 16.f, 60.f, 13.2f, 5.f, .99f, .88f, .93f,
         .00019f, .0001f, {8.f, 8.f, 8.f, 1.f}, .32f, {.93f, .96f, 1.f, 1.f}, .54f, 4.f, 2.1f, 1.13f,
         1.12f},
        {Key::Key2, &hero::brook, {0.f, 2.65f}, 1.1f, 2.f, -18.f, 56.f, 14.4f, 8.5f, .16f, 1.1f, .16f,
         .0004f, .01f, {.62f, .74f, .9f, 1.f}, .55f, {1.f, .93f, .78f, 1.f}, 1.8f, 1.5f, .44f, 1.12f,
         1.08f},
        {Key::Key3, &hero::forest, {0.f, 0.f}, 1.62f, 4.f, -5.f, 68.f, 14.45f, 10.f, .32f, 1.1f, .16f,
         .0007f, .01f, {.78f, .8f, .65f, 1.f}, .91f, {1.f, .9f, .63f, 1.f}, 1.8f, 1.3f, .48f, 1.045f,
         1.f},
        {Key::Key4, &hero::meadow, {0.f, 0.f}, 1.45f, 7.f, 17.5f, 55.f, 9.4f, 10.f, .71f, 1.85f, .19f,
         .00032f, .0028f, {.51f, .88f, 1.55f, 1.f}, .38f, {1.f, .94f, .82f, 1.f}, 1.2f, 1.5f, .69f, 1.12f,
         1.03f},
        {Key::Key5, &hero::pasture, {0.f, 0.f}, 3.2f, 0.f, -4.f, 55.f, 9.7f, 9.6f, .56f, 1.65f, .24f,
         .00046f, .002f, {.72f, 1.04f, 1.68f, 1.f}, .46f, {1.f, .96f, .84f, 1.f}, 1.4f, 1.6f, .98f, 1.16f,
         1.15f},
    }};

    Terrain terrain;
    std::array<Model, 4> landmarks;
    Camera camera;
    std::unique_ptr<RenderTarget> screen;
    std::shared_ptr<ColorCorrection> grade = ColorCorrection::create({.3f, 1.06f, 1.08f});
    static constexpr auto assets = "private/woodland/";
    using Clock = std::chrono::steady_clock;
    Clock::time_point previous{};
    std::array<float, 240> times{};
    size_t frames = 0;
    int sweepFrame = 0;
    int sweepLength = 0;
    int current = 0;
    bool cut = true;
    bool free = false;

    static glm::vec3 eye(const Shot &shot) {
        const auto &set = *shot.set;
        const glm::vec2 p = set.origin + set.forward * shot.offset.x + hero::left(set.forward) * shot.offset.y;
        return {p.x, std::max(0.f, hero::elevation(p.x, p.y)) + shot.lift, p.y};
    }

    void select(int index) {
        current = index;
        const auto &shot = shots[index];
        const glm::vec3 position = eye(shot);
        const float yaw = glm::radians(shot.yaw), pitch = glm::radians(shot.pitch);
        const glm::vec2 f = shot.set->forward;
        const glm::vec2 d(f.x * std::cos(yaw) + f.y * std::sin(yaw), f.y * std::cos(yaw) - f.x * std::sin(yaw));
        camera.fov = shot.fov;
        const glm::vec3 target = position + glm::vec3(d.x * std::cos(pitch), std::sin(pitch), d.y * std::cos(pitch));
        camera.setPosition({position.x, position.y, position.z});
        camera.lookAt({target.x, target.y, target.z});
        grade->params.exposure = shot.exposure;
        grade->params.contrast = shot.contrast;
        grade->params.saturation = shot.saturation;
        atmosphere.setTime(shot.time);
        atmosphere.sky.solarIrradiance = shot.irradiance;
        auto sky = getEnvironment();
        sky.globalClouds.coverage = shot.coverage;
        sky.globalClouds.baseHeight = shot.set == &hero::hillside ? 2600.f : 1050.f;
        sky.globalClouds.thickness = 960.f;
        sky.globalClouds.wind = {3.f, 0.f, 1.2f};
        sky.globalClouds.density = shot.density;
        sky.globalClouds.shadowStrength = shot.cloudShadow;
        sky.fog.intensity = shot.fog;
        sky.fog.heightFalloff = shot.fogFalloff;
        sky.fog.color = shot.fogColor;
        sky.diffuseBounce = shot.bounce;
        sky.sunShadowSoftness = shot.softness;
        sky.volumetricLighting.weight = shot.set == &hero::brook ? .014f : .006f;
        sky.look.sharpness = shot.set == &hero::forest ? .22f : .32f;
        setEnvironment(sky);
        setAmbientColor(shot.ambientColor);
        setAmbientIntensity(shot.ambient);
        free = false;
        cut = true;
    }

    void measure() {
        const auto now = Clock::now();
        if (previous != Clock::time_point{}) {
            times[frames++] = std::chrono::duration<float, std::milli>(now - previous).count();
            if (frames == times.size()) {
                float total = 0;
                for (float t : times)
                    total += t;
                std::ranges::sort(times);
                std::cout << "Shot " << current + 1 << ": " << 1000.f * frames / total << " FPS, p95 "
                          << times[228] << " ms" << std::endl;
                frames = 0;
            }
        }
        previous = now;
    }

    void populate() {
        unsigned seed = 91;
        const auto pack = std::filesystem::path(TEST_PATH) / "resources" / assets;
        auto scatter = [&](std::string name, float density, float range, glm::vec2 scale, glm::vec2 heights,
                           size_t limit, glm::vec2 lod, float breeze, float shadows, bool slope, float sink,
                           std::function<float(glm::vec2)> mask, unsigned pairing = 0, float handoff = 0.f,
                           bool hero = false) {
            const auto path = name.ends_with(".obj") ? "meadow/" + name : assets + name + ".gltf";
            if (!name.ends_with(".obj") && !std::filesystem::exists(pack / (name + ".gltf")))
                return;
            const bool tree = range > 200 || hero;
            terrain.addVegetation({.model = Workspace::get().createResource(path, name, ResourceType::Model),
                                   .density = density,
                                   .renderDistance = range,
                                   .scaleRange = scale,
                                   .elevationRange = heights,
                                   .maximumSlope = name == "rushes" ? 65.f : slope ? 52.f : 40.f,
                                   .heightOffset = sink,
                                   .seed = pairing ? pairing : seed++,
                                   .maxInstances = limit,
                                   .alignToSlope = slope,
                                   .castsShadows = shadows > 0.f,
                                   .lodDistances = lod,
                                   .wind = {breeze, breeze * .38f},
                                   .densityMask = std::move(mask),
                                   .shadowDistance = shadows,
                                   .preserveLodComponents = tree || name == "grass.obj" || name == "rushes" ||
                                                            name.starts_with("park_trunk") ||
                                                            name.starts_with("birch"),
                                   .varyFoliageColor = breeze > 0.f,
                                   .widthVariation = tree ? .27f : .12f,
                                   .pathTracingDistance = handoff > 0.f ? .5f : tree ? 80.f : 14.f,
                                   .handoffDistance = handoff});
        };
        auto variants = [&](std::string name, int count, float density, float range, glm::vec2 size,
                            glm::vec2 lod, float breeze, float shadows, float sink,
                            std::function<float(glm::vec2)> mask) {
            for (int i = 0; i < count; ++i)
                scatter(name + "_" + std::to_string(i), density, range, size, {.03f, 600.f}, 90000, lod, breeze,
                        shadows, true, sink, mask);
        };
        const auto woods = [](glm::vec2 p) { return hero::woods(p); };
        const auto meadowland = [](glm::vec2 p) { return hero::meadowland(p); };
        const auto blossom = [](glm::vec2 p) { return hero::blossom(p); };
        const auto floor = [](glm::vec2 p) { return hero::forestFloor(p) * hero::clear(p, hero::forest, .8f); };
        const auto reeds = [](glm::vec2 p) { return hero::reeds(p); };
        const auto banks = [](glm::vec2 p) {
            const float w = hero::stream(p);
            return hero::streamReach(p) * hero::smooth(1.1f, 2.f, w) * (1.f - hero::smooth(7.f, 16.f, w)) *
                   hero::clear(p, hero::brook, .5f);
        };
        const auto edge = [](glm::vec2 p) { return hero::fringe(p); };
        auto canopy = [&](std::string suffix, float density, glm::vec2 scale, unsigned pairing, float sink) {
            const bool baked = std::filesystem::exists(pack / ("crown_" + suffix + ".gltf"));
            auto tier = [&](std::string model, float start, float end, glm::vec2 lod, float shadows) {
                scatter(model + suffix, density, end, scale, {.6f, 600}, 140000, lod, .006f, shadows, false,
                        sink, woods, pairing, start, true);
            };
            tier("broadleaf_dense_", 0.f, 27.f, {9, 17}, 96.f);
            tier("broadleaf_mid_", 27.f, 51.f, {31, 40}, 96.f);
            if (baked) {
                tier("broadleaf_far_", 51.f, 105.f, {62, 78}, 96.f);
                tier("crown_", 105.f, 1000.f, {400, 750}, 0.f);
            } else {
                tier("broadleaf_far_", 51.f, 560.f, {110, 190}, 96.f);
            }
        };
        canopy("a", .015f, {1.7f, 2.68f}, 7101, -.14f);
        canopy("b", .009f, {1.12f, 1.9f}, 7102, -.1f);
        scatter("broadleaf_far_b", .012f, 105, {.38f, .72f}, {.6f, 600}, 40000, {30, 75}, .01f, 60.f, false,
                -.05f, [](glm::vec2 p) { const float w = hero::woods(p); return w * (1.f - .6f * w) * 2.f; });
        scatter("broadleaf_mid_a", .0005f, 130, {2.8f, 3.5f}, {.6f, 600}, 4000, {45, 100}, .006f, 170.f, false,
                -.2f, [](glm::vec2 p) { return hero::forestFloor(p) * hero::clear(p, hero::forest, 26.f); }, 7104, 0.f,
                true);
        scatter("birch_b", .007f, 140, {.85f, 1.15f}, {.6f, 600}, 6000, {30, 70}, .012f, 90.f, false, -.05f,
                floor, 0, 0.f, true);
        scatter("birch_a", .004f, 140, {.9f, 1.3f}, {.6f, 600}, 6000, {30, 70}, .012f, 90.f, false, -.05f,
                [](glm::vec2 p) { return hero::forestFloor(p) + .3f * hero::woods(p); }, 0, 0.f, true);
        scatter("birch_c", .004f, 140, {.9f, 1.2f}, {.6f, 600}, 6000, {30, 70}, .012f, 90.f, false, -.05f,
                floor, 0, 0.f, true);
        for (int i = 0; i < 3; ++i)
            scatter("park_trunk_" + std::to_string(i), .003f, 70, {1.05f, 1.35f}, {.6f, 600}, 4000, {18, 40}, 0.f,
                    70.f, false, -.12f, [](glm::vec2 p) { return hero::forestFloor(p) * hero::clear(p, hero::forest, 6.f); },
                    0, 0.f, true);
        scatter("grass.obj", 8.5f, 37, {.49f, .85f}, {.03f, 600}, 160000, {11, 24}, .13f, 0.f, true, 0,
                meadowland);
        variants("grass_medium_02", 3, .82f, 29, {.84f, 1.32f}, {10, 21}, .16f, 0.f, -.02f, meadowland);
        variants("celandine_01", 3, 2.15f, 28, {2.65f, 3.55f}, {11, 22}, .12f, 0.f, -.01f, blossom);
        variants("dandelion_01", 3, .5f, 34, {1.5f, 2.3f}, {10, 20}, .1f, 0.f, -.01f, blossom);
        scatter("daisy.obj", 1.4f, 48, {.6f, 1.1f}, {.03f, 600}, 30000, {14, 30}, .17f, 0.f, true, 0, blossom);
        scatter("rushes", 1.58f, 34, {.86f, 1.48f}, {-.3f, 2.f}, 30000, {7, 16}, .07f, 18.f, false, 0, reeds);
        scatter("grass_medium_01_single", 15.f, 30, {1.3f, 3.f}, {.05f, 3.f}, 60000, {8, 18}, .16f, 0.f, true,
                -.03f, [banks, reeds](glm::vec2 p) { return std::max(banks(p), .8f * reeds(p)); });
        variants("weed_plant_02", 3, .25f, 34, {.8f, 1.4f}, {11, 24}, .1f, 14.f, -.02f, banks);
        scatter("shrub_sorrel_01_single", 2.5f, 20, {2.2f, 5.6f}, {.05f, 3.f}, 20000, {6, 12}, .08f, 0.f, true,
                -.005f, banks);
        scatter("shrub_sorrel_01_single", 9.f, 14, {5.6f, 9.8f}, {.05f, 600}, 30000, {5, 10}, .06f, 0.f, true,
                -.005f, [](glm::vec2 p) { return hero::forestFloor(p) * (.15f + .85f * hero::smooth(-.38f, .16f, hero::fbm(p / 4.f, 2))); });
        scatter("fern_02_single", 1.25f, 25, {.75f, 1.45f}, {.05f, 600}, 16000, {9, 20}, .12f, 0.f, true, -.01f,
                [](glm::vec2 p) { return hero::forestFloor(p) * .7f + .5f * hero::woods(p); });
        variants("periwinkle_plant", 4, .44f, 21, {1.15f, 1.9f}, {7, 14}, .05f, 10.f, -.01f, floor);
        variants("nettle_plant", 3, .055f, 32, {1.f, 1.6f}, {10, 22}, .08f, 14.f, -.02f, floor);
        variants("moss_01", 12, .05f, 22, {.8f, 1.6f}, {7, 15}, 0.f, 0.f, -.01f, floor);
        variants("shrub_03", 4, .08f, 85, {1.3f, 2.5f}, {24, 56}, .05f, 40.f, -.04f, edge);
        variants("shrub_03", 4, .02f, 60, {.7f, 1.3f}, {18, 40}, .05f, 30.f, -.04f, floor);
        scatter("root_cluster_01", .01f, 40, {.8f, 1.3f}, {.25f, 600}, 2000, {10, 24}, 0.f, 20.f, true, -.05f,
                floor);
        scatter("dead_tree_trunk_02_single", .003f, 60, {.7f, 1.2f}, {.25f, 600}, 300, {10, 26}, 0.f, 30.f,
                true, -.06f, floor);
        scatter("tree_stump_01_single", .004f, 50, {.6f, 1.2f}, {.25f, 600}, 300, {9, 22}, 0.f, 25.f, true,
                -.06f, floor);
        scatter("rock_moss_set_01_single", .004f, 160, {.4f, 1.4f}, {.25f, 600}, 1200, {18, 55}, 0.f, 40.f,
                true, -.12f, [](glm::vec2 p) { return (.22f + hero::forestFloor(p)) * hero::clear(p, hero::hillside, 24.f); });
        scatter("rock_09_single", .25f, 14, {.7f, 2.6f}, {-.6f, .5f}, 3000, {3, 7}, 0.f, 0.f, true, -.02f,
                [](glm::vec2 p) { return hero::streamReach(p); });
        variants("boulder_01", 1, .0012f, 600, {.5f, 1.3f}, {50, 140}, 0.f, 60.f, -.4f,
                 [](glm::vec2 p) { return (.18f + hero::rock(p) * 3.f +
                         .36f * hero::zone(p, hero::pasture.origin, 90.f, 145.f)) * hero::clear(p, hero::hillside, 24.f); });
    }

    void build(Window &window) {
        constexpr int size = 2049;
        constexpr float half = 1536.f, step = 2.f * half / float(size - 1);
        auto data = std::make_shared<TerrainData>(TerrainDataDescriptor{uint32_t(size), uint32_t(size), {step, step}});
        std::vector<float> heights(size * size);
        std::array<std::future<void>, 12> jobs;
        for (int lane = 0; lane < int(jobs.size()); ++lane)
            jobs[lane] = std::async(std::launch::async, [&, lane] {
                for (int z = lane; z < size; z += int(jobs.size()))
                    for (int x = 0; x < size; ++x)
                        heights[z * size + x] = hero::elevation(float(x) * step - half, float(z) * step - half);
            });
        for (auto &job : jobs)
            job.get();
        std::vector<TerrainPaint> paint(size * size);
        for (int lane = 0; lane < int(jobs.size()); ++lane)
            jobs[lane] = std::async(std::launch::async, [&, lane] {
                for (int z = lane; z < size; z += int(jobs.size()))
                    for (int x = 0; x < size; ++x) {
                        const glm::vec2 p(float(x) * step - half, float(z) * step - half);
                        const float y = heights[z * size + x];
                        const int xl = std::max(x - 1, 0), xr = std::min(x + 1, size - 1);
                        const int zl = std::max(z - 1, 0), zr = std::min(z + 1, size - 1);
                        const float dx = (heights[z * size + xr] - heights[z * size + xl]) / (float(xr - xl) * step);
                        const float dz = (heights[zr * size + x] - heights[zl * size + x]) / (float(zr - zl) * step);
                        const float steep = std::sqrt(dx * dx + dz * dz);
                        const float cliff = hero::smooth(.59f, .94f, steep + .18f * hero::fbm(p / 32.f, 2)) *
                                            hero::smooth(55.f, 115.f, hero::massif(p) + hero::hills(p));
                        const float bed = std::max(hero::smooth(.32f, -.05f, y), cliff);
                        const float w = hero::stream(p);
                        const float mud = hero::streamReach(p) * (1.f - hero::smooth(1.6f, 3.4f, w)) * (1.f - bed);
                        const float litter = std::max({hero::forestFloor(p), .8f * hero::woods(p), mud * .25f});
                        const float rest = std::max(0.f, 1.f - bed);
                        const float far = hero::smooth(15.f, 60.f, hero::massif(p) + hero::hills(p));
                        const float r = std::clamp(hero::woods(p) * 1.4f, 0.f, 1.f) * far * rest;
                        const float l = std::min(std::max(hero::forestFloor(p), litter * (1.f - far)) * rest, 1.f - bed - r);
                        paint[z * size + x] = {0, static_cast<uint8_t>(255.f * std::clamp(r, 0.f, 1.f)),
                                               static_cast<uint8_t>(255.f * bed),
                                               static_cast<uint8_t>(255.f * std::clamp(l, 0.f, 1.f))};
                    }
            });
        for (auto &job : jobs)
            job.get();
        for (int z = 0; z < size; ++z)
            for (int x = 0; x < size; ++x) {
                data->setElevation(x, z, heights[z * size + x]);
                if (paint[z * size + x] != TerrainPaint{})
                    data->setPaint(x, z, paint[z * size + x]);
            }
        terrain = Terrain(data);
        terrain.collisionEnabled = false;
        terrain.rayTracingLod = 1;
        terrain.lodDistance = 82.f;
        auto layers = Terrain::defaultBiomes();
        auto &workspace = Workspace::get();
        auto surface = [&](int index, std::string name, float scale, Color tint) {
            auto &layer = layers[index];
            layer.color = tint;
            layer.textureSize = scale;
            layer.textureVariation = .94f;
            for (const auto &[suffix, type] : {std::pair{"Diffuse", TextureType::Color},
                                               std::pair{"nor_gl", TextureType::Normal},
                                               std::pair{"Rough", TextureType::Roughness}}) {
                const auto file = name + "_" + suffix + ".jpg";
                layer.attachTexture(Texture::fromResource(
                    workspace.createResource(assets + file, file, ResourceType::Image), type));
            }
        };
        surface(0, "grass_ground", 4.4f, {.68f, .79f, .29f, 1.f});
        surface(1, "forest_canopy", 75.f, {.42f, .59f, .45f, 1.f});
        layers[2] = Biome("Riverbed", Color{1.f, 1.f, 1.f, 1.f});
        surface(2, "ganges_river_pebbles", 2.3f, {.42f, .44f, .43f, 1.f});
        surface(3, "forest_leaves_03", 3.f, {.56f, .52f, .4f, 1.f});
        layers[1].minSlope = 2.f;
        for (const auto &layer : layers)
            terrain.addBiome(layer);
        populate();
        window.addObject(&terrain);
        if (std::filesystem::exists(std::filesystem::path(TEST_PATH) / "resources" / assets / "headframe.gltf")) {
            auto place = [&](size_t i, const hero::Set &set, float distance, float lateral, float scale) {
                const auto p = set.origin + distance * set.forward + lateral * hero::left(set.forward);
                auto &model = landmarks[i];
                model.fromResource(workspace.createResource(assets + std::string("headframe.gltf"), "headframe",
                                                            ResourceType::Model));
                model.setScale({scale, scale, scale});
                model.setPosition({p.x, hero::elevation(p.x, p.y), p.y});
                window.addObject(&model);
            };
            place(0, hero::hillside, 198.f, -56.f, .78f);
            place(1, hero::pasture, 530.f, 245.f, .8f);
            place(2, hero::pasture, 407.f, -12.f, 1.14f);
            place(3, hero::pasture, 308.f, -252.f, .89f);
        }
    }

  public:
    void initialize(Window &window) override {
        if (const char *length = std::getenv("ATLAS_HERO_SWEEP"))
            sweepLength = std::clamp(std::atoi(length), 300, 10000);
        auto &workspace = Workspace::get();
        workspace.setRootPath(std::string(TEST_PATH) + "/resources");
        if (!std::filesystem::exists(std::filesystem::path(TEST_PATH) / "resources" / assets / "birch_a.gltf"))
            std::cerr << "Run python tests/VegetationFlagship/woodland.py, verdant.py, broadleaf.py and "
                         "tests/vegetation_hero/hero.py for the assets.\n";
        build(window);
        camera.nearClip = .06f;
        camera.farClip = 3400.f;
        camera.movementSpeed = 4.f;
        window.setCamera(&camera);
        auto sky = getEnvironment();
        sky.globalClouds.enabled = true;
        sky.lightBloom.maxSamples = 0;
        sky.fog.maxDistance = 3200.f;
        sky.look = {1.12f, 1.03f, 0.f, .5f};
        sky.volumetricLighting = {.enabled = true,
                                  .density = .03f,
                                  .weight = .006f,
                                  .decay = .94f,
                                  .exposure = .7f,
                                  .maxDistance = 30.f};
        sky.waterLevel = 0.f;
        setEnvironment(sky);
        atmosphere.enable();
        atmosphere.cycle = false;
        atmosphere.sky.mieScattering = {.0006f, .0006f, .0006f};
        atmosphere.sky.rayleighScattering = {.0046f, .0139f, .0418f};
        atmosphere.sunColor = {1.f, .92f, .78f, 1.f};
        atmosphere.sunSize = 1.6f;
        atmosphere.setTime(14.f);
        atmosphere.useGlobalLight();
        atmosphere.castShadowsFromSunlight(2560);
        setUseAtmosphereSkybox(true);
        select(0);
        window.useDeferredRendering();
        window.enableGlobalIllumination();
#if defined(METAL) || defined(VULKAN)
        if (auto gi = window.ddgiSystem) {
            gi->traceDirectShadows = false;
            gi->raysPerProbe = 80;
            gi->probeUpdateStride = 2;
            gi->maxRayDistance = 40.f;
            gi->hysteresis = .9f;
        }
#endif
        window.setRealtimePBRFeatures(photon::NormalRealtimePBRFeatures | photon::IndirectLighting |
                                      photon::Transmission);
        window.enableSSR();
        window.setSSRQuality(1);
        window.enableDLSSSuperResolution();
        screen = std::make_unique<RenderTarget>(window, RenderTargetType::Scene);
        screen->addEffect(grade);
        screen->display(window);
        screen->show();
        window.addRenderTarget(screen.get());
    }

    void update(Window &window) override {
        if (sweepLength) {
            const int index = sweepFrame / sweepLength;
            if (index >= int(shots.size())) {
                window.close();
                return;
            }
            if (sweepFrame % sweepLength == 0)
                select(index);
            const int local = sweepFrame++ % sweepLength;
            if (local == 60)
                std::cout << "Active upscaler " << int(window.getActiveUpscaler()) << std::endl;
            if (local == 0)
                frames = 0;
            if (local >= sweepLength - int(times.size()) - 5 && local < sweepLength - 4)
                measure();
            else
                previous = {};
        }
        for (int i = 0; i < int(shots.size()); ++i)
            if (window.isKeyPressed(shots[i].key))
                select(i);
        if (window.isKeyPressed(Key::F))
            free = !free;
        if (free)
            camera.update(window);
        if (cut)
            window.resetCameraHistory();
        cut = false;
    }
};

int main() {
    WindowConfiguration settings;
    settings.title = "Atlas | Vegetation Hero";
    settings.width = 1920;
    settings.height = 1080;
    settings.renderScale = 1.f;
    if (const auto scale = std::getenv("ATLAS_HERO_SCALE"))
        settings.renderScale = std::clamp(std::strtof(scale, nullptr), .5f, 1.f);
    settings.ssaoScale = .4f;
    settings.validationLayers = std::getenv("ATLAS_HERO_VALIDATION") != nullptr;
    settings.mouseCaptured = !std::getenv("ATLAS_HERO_SWEEP");
    if (!settings.mouseCaptured)
        settings.captureFrameRate = 60;
    Window window(settings);
    HeroScene scene;
    window.setScene(&scene);
    window.run();
}
