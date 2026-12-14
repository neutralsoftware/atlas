#include "atlas/window.h"
#include "atlas/audio.h"
#include "aurora/terrain.h"
#include "valley.h"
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

    void tour() {
        const auto [x,y,z,lift] = valley::flight(elapsed);
        camera.setPosition({x,y,z});
        camera.lookAt({valley::channel(z-18.f) + 5.f, 2.4f + lift*.28f, z-18.f});
    }

    void rivers() {
        // Two ribbons extend into the banks. The terrain masks their edges.
        for (int stream = 0; stream < 2; ++stream) {
            for (int z = -1024; z <= 1024; ++z) {
                const float center = stream ? -135.f - .75f*valley::channel(-z)
                                            : valley::channel(z);
                for (int dx = -14; dx <= 14; ++dx) {
                    const float x = center + dx;
                    CoreVertex v;
                    v.position = {x, .025f*std::sin(x*.81f + z*1.7f), float(z)};
                    const float wave = -.025f*std::cos(x*.81f + z*1.7f);
                    v.normal = {.81f*wave, 1.f, 1.7f*wave};
                    v.tangent = {1.f,0.f,0.f};
                    v.bitangent = {0.f,0.f,1.f};
                    v.textureCoordinate = {x, float(z)};
                    const auto i = static_cast<unsigned int>(water.vertices.size());
                    water.vertices.push_back(v);
                    if (z > -1024 && dx > -14)
                        water.indices.insert(water.indices.end(),
                            {i-30, i-1, i-29, i-29, i-1, i});
                }
            }
        }
        water.attachTexture(Texture::fromResource(Workspace::get().createResource(
            "water_normal.png", "River ripples", ResourceType::Image), TextureType::Normal));
        water.material.textureScale = {.095f,.095f};
        water.material.albedo = {.012f,.082f,.074f,1.f};
        water.material.reflectivity = .04f;
        water.material.roughness = .085f;
        water.material.ior = 1.333f;
        water.material.attenuationColor = {.21f,.76f,.67f,1.f};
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
        auto &workspace = Workspace::get();
        workspace.setRootPath(std::string(TEST_PATH) + "/resources");
        auto data = std::make_shared<TerrainData>(TerrainDataDescriptor{1025,1025,{2,2}});
        for (int z = 0; z <= 1024; ++z)
            for (int x = 0; x <= 1024; ++x)
                data->setElevation(x,z,valley::elevation(2*x-1024,2*z-1024));
        terrain = Terrain(data);
        terrain.collisionEnabled = false;
        terrain.lodDistance = 80.f;
        auto layers = Terrain::defaultBiomes();
        for (const auto &texture : getGroundTextures())
            layers[0].attachTexture(texture);
        layers[0].color = {.58f,.91f,.38f,1.f};
        layers[0].textureSize = 5.f;
        layers[1].minSlope = .32f;
        layers[2].minHeight = 325.f;
        layers[2].heightBlend = 80.f;
        for (const auto &layer : layers)
            terrain.addBiome(layer);

        unsigned seed = 49;
        for (std::string name : {"grass","poppy","flax","daisy"}) {
            const bool grass = name == "grass";
            terrain.addVegetation({
                .model = workspace.createResource("meadow/"+name+".obj",name,ResourceType::Model),
                .density = grass ? 6.f : .62f,
                .renderDistance = grass ? 34.f : 42.f,
                .scaleRange = {.72f,1.31f},
                .elevationRange = {.32f,80.f},
                .maximumSlope = 37.f,
                .seed = seed++,
                .maxInstances = grass ? 36000u : 5200u,
                .lodDistances = glm::vec2(13,31),
                .wind = {.32f,.11f}
            });
        }
        rivers();
        window.addObject(&terrain);
        window.addObject(&water);
        tour();
        camera.fov = 66.f;
        camera.nearClip = .08f;
        camera.farClip = 3000.f;
        camera.movementSpeed = 14.f;
        window.setCamera(&camera);
        auto sky = getEnvironment();
        sky.globalClouds.enabled = true;
        sky.globalClouds.coverage = .41f;
        sky.lightBloom.maxSamples = 0;
        sky.fog.intensity = .00135f;
        sky.fog.color = {.52f,.65f,.82f,1.f};
        sky.fog.heightFalloff = .009f;
        setEnvironment(sky);
        atmosphere.enable();
        atmosphere.cycle = false;
        atmosphere.setTime(16.8f);
        atmosphere.useGlobalLight();
        atmosphere.castShadowsFromSunlight(2048);
        setUseAtmosphereSkybox(true);
        window.useDeferredRendering();
        if (const char *mode = std::getenv("ATLAS_TEST_RENDERER")) {
            if (std::string_view(mode) == "ddgi")
                window.enableGlobalIllumination();
            if (std::string_view(mode) == "path") {
                window.enablePathTracing();
                if (window.usePathTracing)
                    water.material.transmittance = .89f;
                else
                    std::cerr << window.getPathTracingError() << '\n';
            }
        }
        if (!alcGetCurrentContext()) {
            std::cerr << "No audio context, continuing silently.\n";
            return;
        }
        brook.emplace();
        brook->setSource(workspace.createResource("meadow/brook.wav","Brook",ResourceType::Audio));
        brook->setLoop(true);
        brook->play();
    }

    void update(Window &window) override {
        if (!window.usePathTracing) {
            const float drift = std::fmod(window.getTime() * .047f, 1.f);
            water.material.textureOffset = {0.f, drift};
        }
        if (window.isKeyPressed(Key::F))
            touring = !touring;
        if (window.isKeyPressed(Key::R)) {
            elapsed = 0;
            touring = true;
        }
        if (touring) {
            elapsed = std::min(260.f, elapsed + window.getDeltaTime());
            tour();
        } else {
            camera.update(window);
        }
    }
};

int main() {
    WindowConfiguration settings;
    settings.title = "Atlas | Twin Rivers";
    settings.width = 1920;
    settings.height = 1080;
    settings.mouseCaptured = true;
    Window window(settings);
    MainScene scene;
    window.setScene(&scene);
    window.run();
}
