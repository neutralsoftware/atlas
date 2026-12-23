//
// terrain.h
// As part of the Atlas project
// Created by Max Van den Eynde in 2025
// --------------------------------------------------
// Description: Main terrain defintion and functions
// Copyright (c) 2025 Max Van den Eynde
//

#ifndef AURORA_TERRAIN_H
#define AURORA_TERRAIN_H

#include "atlas/component.h"
#include "atlas/core/shader.h"
#include "atlas/object.h"
#include "atlas/texture.h"
#include "atlas/units.h"
#include "atlas/workspace.h"
#include "aurora/procedural.h"
#include "opal/opal.h"
#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
#include <limits>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

class Biome;

namespace bezel {
class PhysicsWorld;
struct Rigidbody;
}

typedef unsigned int BufferIndex;
/**
 * @brief Callback that configures runtime biome properties such as textures
 * or thresholds.
 */
typedef std::function<void(Biome &)> BiomeFunction;

/**
 * @brief Describes the visual and environmental parameters for a terrain
 * region.
 *
 * \subsection biome-example Example
 * ```cpp
 * Biome grassland("Grassland", Color(0.3, 0.6, 0.2, 1.0));
 * grassland.minHeight = 0.0f;
 * grassland.maxHeight = 20.0f;
 * grassland.condition = [](Biome &b) {
 *     b.attachTexture(Texture::fromResourceName("Grass"));
 * };
 * ```
 */
class Biome {
  public:
    /**
     * @brief Human readable name used for identification.
     */
    std::string name;
    /**
     * @brief Texture applied when `useTexture` is enabled.
     */
    Texture texture;
    /**
     * @brief Fallback tint applied when no texture is used.
     */
    Color color = {1.0, 1.0, 1.0, 1.0};

    /**
     * @brief Whether the biome should render the assigned texture.
     */
    bool useTexture = false;

    /**
     * @brief Assigns a texture and enables textured rendering for the biome.
     *
     * @param tex Texture resource to sample.
     */
    void attachTexture(const Texture &tex) {
        switch (tex.type) {
        case TextureType::Normal:
            normalTexture = tex;
            break;
        case TextureType::PBRPack:
            pbrPackTexture = tex;
            break;
        case TextureType::Metallic:
            metallicTexture = tex;
            break;
        case TextureType::Roughness:
            roughnessTexture = tex;
            break;
        case TextureType::AO:
            aoTexture = tex;
            break;
        case TextureType::Parallax:
            displacementTexture = tex;
            break;
        case TextureType::Color:
            texture = tex;
            useTexture = true;
            break;
        default:
            break;
        }
    }

    /**
     * @brief Minimum height threshold for this biome to appear.
     */
    float minHeight = -1.0f;
    /**
     * @brief Maximum height threshold for this biome to appear.
     */
    float maxHeight = -1.0f;
    /**
     * @brief Minimum moisture value required for this biome.
     */
    float minMoisture = -1.0f;
    /**
     * @brief Maximum moisture value allowed for this biome.
     */
    float maxMoisture = -1.0f;
    /**
     * @brief Minimum temperature threshold.
     */
    float minTemperature = -1.0f;
    /**
     * @brief Maximum temperature threshold.
     */
    float maxTemperature = -1.0f;

    /**
     * @brief Creates a biome that uses both a texture and color tint.
     *
     * @param biomeName Name assigned to the biome.
     * @param biomeTexture Texture used when sampling.
     * @param biomeColor Fallback color tint.
     */
    Biome(const std::string &biomeName = "",
          const Texture &biomeTexture = Texture(),
          const Color &biomeColor = Color())
        : name(biomeName), color(biomeColor) {
        attachTexture(biomeTexture);
    }

    /**
     * @brief Creates a color-only biome configuration.
     *
     * @param biomeName Name assigned to the biome.
     * @param biomeColor Color tint to apply.
     */
    Biome(const std::string &biomeName = "", const Color &biomeColor = Color())
        : name(biomeName), color(biomeColor) {}

    float minSlope = -1.0f;
    float maxSlope = -1.0f;
    float heightBlend = 4.0f;
    float slopeBlend = 0.1f;
    float textureSize = 8.0f;
    float textureVariation = 0.0f;
    Material material = [] {
        Material value;
        value.roughness = 0.85f;
        return value;
    }();
    Texture normalTexture;
    Texture pbrPackTexture;
    Texture metallicTexture;
    Texture roughnessTexture;
    Texture aoTexture;
    Texture displacementTexture;
    float displacementStrength = 0.02f;

    /**
     * @brief Optional hook executed before the biome is rasterized.
     */
    BiomeFunction condition = [](Biome &) { return; };
};

struct TerrainVertex {
    Position3d position;
    Normal3d normal;
    Position2d uv;
    Position3d morphTarget;
    Normal3d morphNormal;
};

struct TerrainMeshData {
    std::vector<TerrainVertex> vertices;
    std::vector<uint32_t> indices;
};

using TerrainPaint = std::array<uint8_t, 4>;

enum class TerrainBrushMode { Raise, Lower, Smooth, Flatten, Paint, Erase };

struct TerrainBrush {
    TerrainBrushMode mode;
    float radius;
    float strength;
    uint32_t layer = 0;
    std::optional<float> flattenHeight;
};

struct TerrainSampleEdit {
    uint32_t x, z;
    float heightOffset;
    TerrainPaint paint;
};

struct TerrainChunkRegion {
    uint32_t x, z, endX, endZ;
};

struct TerrainDataDescriptor {
    uint32_t width = 129;
    uint32_t height = 129;

    Magnitude2d spacing = {.x = 1.0f, .y = 1.0f};
    float initialHeight = 0.0f;
};

struct VegetationZone {
    glm::vec2 minimum{0.0f};
    glm::vec2 maximum{0.0f};
    float densityMultiplier = 1.0f;
};

struct Vegetation {
    Resource model;
    float density = 0.25f;
    float renderDistance = 64.0f;
    glm::vec2 scaleRange{1.0f};
    glm::vec2 elevationRange{-std::numeric_limits<float>::max(),
                             std::numeric_limits<float>::max()};
    float maximumSlope = 90.0f;
    float heightOffset = 0.0f;
    uint32_t seed = 0;
    size_t maxInstances = 16384;
    bool randomYaw = true;
    bool alignToSlope = false;
    bool castsShadows = false;
    std::optional<glm::vec2> lodDistances;
    std::vector<VegetationZone> zones;
    // Horizontal deflection per metre of stem in the deferred pass.
    glm::vec2 wind{0.0f};
    std::function<float(glm::vec2)> densityMask;
    float shadowDistance = 0.f;
    bool preserveLodComponents = false;
    bool varyFoliageColor = false;
    float widthVariation = 0.f;
    float pathTracingDistance = 0.f;
    float handoffDistance = 0.f;
    std::shared_ptr<const class TerrainData> densityMap;
};

class TerrainData {
  public:
    explicit TerrainData(const TerrainDataDescriptor &descriptor = {});

    static std::shared_ptr<TerrainData>
    fromHeightmap(const Resource &resource, float minElevation = 0.0f,
                  float maxElevation = 48.0f, Magnitude2d spacing = {1.0, 1.0});

    static std::shared_ptr<TerrainData>
    fromGenerator(const TerrainDataDescriptor &descriptor,
                  TerrainGenerator &generator, float maxElevation);

    uint32_t getWidth() const { return width; }
    uint32_t getHeight() const { return height; }

    Magnitude2d getSpacing() const { return spacing; }

    Size2d getExtent() const {
        return {(width - 1) * spacing.x, (height - 1) * spacing.y};
    }

    float getElevation(uint32_t x, uint32_t z) const;
    TerrainPaint getPaint(uint32_t x, uint32_t z) const;
    void setPaint(uint32_t x, uint32_t z, const TerrainPaint &weights);
    uint64_t getPaintRevision(uint32_t column, uint32_t row) const;

    void setElevation(uint32_t x, uint32_t z, float elevation);
    float getHeightOffset(uint32_t x, uint32_t z) const;
    void setHeightOffset(uint32_t x, uint32_t z, float offset);

    Position3d getSamplePosition(uint32_t x, uint32_t z) const;
    Normal3d getSampleNormal(uint32_t x, uint32_t z) const;

    std::span<const float> getSamples() const { return elevations; }

    uint64_t getRevision() const { return revision; }
    uint64_t getPaintRevision() const { return paintRevision; }
    glm::vec2 getElevationRange() const;
    glm::vec2 getConservativeElevationRange() const { return elevationEnvelope; }

    static constexpr uint32_t chunkCells = 32;
    static constexpr uint32_t lodCount = 6;
    uint32_t getChunkColumns() const { return (width - 2) / chunkCells + 1; }
    uint32_t getChunkRows() const { return (height - 2) / chunkCells + 1; }
    TerrainChunkRegion getChunkRegion(uint32_t column, uint32_t row) const;
    uint64_t getHeightRevision(uint32_t column, uint32_t row) const;
    TerrainMeshData generateChunkMesh(TerrainChunkRegion region, uint32_t lod) const;
    TerrainMeshData generateMesh() const;

  private:
    friend class Terrain;
    std::shared_ptr<std::shared_mutex> streamingMutex =
        std::make_shared<std::shared_mutex>();
    uint32_t width;
    uint32_t height;

    Magnitude2d spacing;

    std::vector<float> elevations;

    uint64_t revision = 0;
    std::vector<uint64_t> heightRevisions;
    struct SculptSample {
        float base;
        float offset;
    };
    std::unordered_map<size_t, SculptSample> sculptSamples;
    glm::vec2 elevationEnvelope{0.0f};
    mutable glm::vec2 elevationRange{0.0f};
    mutable uint64_t elevationRangeRevision = 0;
    std::unordered_map<size_t, TerrainPaint> paintSamples;
    std::vector<uint64_t> paintRevisions;
    uint64_t paintRevision = 0;

    size_t getIndex(uint32_t x, uint32_t z) const;
    void finishSourceImport();
    void writeElevation(uint32_t x, uint32_t z, float elevation);
};

/**
 * @brief Tessellated terrain surface that can be generated procedurally or
 * from heightmaps.
 *
 * \subsection terrain-example Example
 * ```cpp
 * Terrain terrain(HillGenerator());
 * terrain.width = 512;
 * terrain.height = 512;
 * terrain.initialize();
 * terrain.addBiome(Biome("Snow", Color::white()));
 * window.addObject(&terrain);
 * ```
 */
class Terrain : public GameObject {
  public:
    /**
     * @brief Procedurally generated moisture data encoded as a texture.
     */
    Texture moistureTexture;
    /**
     * @brief Procedurally generated temperature data encoded as a texture.
     */
    Texture temperatureTexture;

    /**
     * @brief Renders the terrain patches.
     */
    void render(float dt, std::shared_ptr<opal::CommandBuffer> commandBuffer,
                bool updatePipeline = false) override;
    /**
     * @brief Builds buffers, materials, and generator data.
     */
    void initialize() override;
    std::shared_ptr<TerrainData> generateData() const;
    void prepareData();
    void replaceData(std::shared_ptr<TerrainData> replacement);
    size_t addVegetation(Vegetation layer);
    void setVegetation(size_t layer, Vegetation replacement);
    void replaceVegetation(std::vector<Vegetation> layers);
    void clearVegetation();
    void waitForVegetation();
    std::span<const Vegetation> getVegetation() const { return vegetation; }
    std::span<const std::shared_ptr<CoreObject>> prepareVegetation(const Position3d &camera);
    void beforePhysics() override;
    void onRemovedFromWorld() override;

    /**
     * @brief Indicates if the renderer should attempt deferred shading paths.
     */
    bool usesDeferredRendering = true;
    bool canUseDeferredRendering() override { return usesDeferredRendering; }
    void renderDeferred(const std::shared_ptr<opal::CommandBuffer> &commandBuffer);
    void renderShadow(const std::shared_ptr<opal::CommandBuffer> &commandBuffer,
                      const glm::mat4 &lightView, const glm::mat4 &lightProjection,
                      int x, int y, int width, int height,
                      const glm::vec4 &pointLight = glm::vec4(0.0f));
    uint64_t getHeightRevision() const { return data ? data->getRevision() : 0; }

    /**
     * @brief Stores the view matrix used for terrain rendering.
     */
    void setViewMatrix(const glm::mat4 &view) override { this->view = view; };
    /**
     * @brief Stores the projection matrix used for terrain rendering.
     */
    void setProjectionMatrix(const glm::mat4 &projection) override {
        this->projection = projection;
    };

    /**
     * @brief Registers a biome definition for later map generation.
     */
    static constexpr size_t maxBiomeLayers = TerrainPaint{}.size();
    static const std::array<Biome, maxBiomeLayers> &defaultBiomes();
    void addBiome(const Biome &biome) { this->biomes.push_back(biome); };

    /**
     * @brief Creates a terrain backed by a heightmap resource.
     *
     * @param heightmapResource Resource pointing to the heightmap image.
     */
    explicit Terrain(const Resource &heightmapResource)
        : heightmap(heightmapResource), createdWithMap(true),
          data(TerrainData::fromHeightmap(heightmapResource)) {}

    explicit Terrain(std::shared_ptr<TerrainData> data)
        : data(std::move(data)) {
        if (!this->data) {
            throw std::invalid_argument("Terrain requires valid terrain data");
        }
    }

    template <typename T>
        requires std::is_base_of_v<TerrainGenerator, T>
    Terrain(T generator, int width = 512, int height = 512)
        : generator(std::make_shared<T>(std::move(generator))), width(width),
          height(height) {}

    Terrain() = default;

    Resource heightmap;
    std::shared_ptr<TerrainGenerator> generator;
    bool createdWithMap = false;
    int width = 129;
    int height = 129;

    /**
     * @brief LOD resolution multiplier controlling tessellation density.
     */
    unsigned int resolution = 20;

    /**
     * @brief Terrain origin relative to world space.
     */
    Position3d position;
    /**
     * @brief Euler rotation applied to the terrain.
     */
    Rotation3d rotation;
    /**
     * @brief Scale applied across each axis.
     */
    Scale3d scale = {1.0, 1.0, 1.0};
    bool isVisible = true;

    /**
     * @brief Collection of biomes available for classification.
     */
    std::vector<Biome> biomes;

    Position3d getPosition() const override { return position; }
    Rotation3d getRotation() const override { return rotation; }
    Size3d getScale() const override { return scale; }
    bool canCastShadows() const override { return isVisible; }

    /**
     * @brief Moves the terrain to an absolute world-space position.
     */
    void setPosition(const Position3d &newPosition) override {
        this->position = newPosition;
        updateModelMatrix();
    };

    /**
     * @brief Sets the terrain rotation in Euler angles.
     */
    void setRotation(const Rotation3d &newRotation) override {
        this->rotation = newRotation;
        updateModelMatrix();
    };

    /**
     * @brief Sets the absolute terrain scale.
     */
    void setScale(const Scale3d &newScale) override {
        this->scale = newScale;
        updateModelMatrix();
    };

    void attachTexture(const Texture &texture) override {
        if (biomes.empty()) {
            Biome biome("Default", texture, Color::white());
            biomes.push_back(std::move(biome));
            return;
        }
        biomes.front().attachTexture(texture);
    }

    /**
     * @brief Translates the terrain by the given delta.
     */
    void move(const Position3d &deltaPosition) override {
        this->position.x += deltaPosition.x;
        this->position.y += deltaPosition.y;
        this->position.z += deltaPosition.z;
        updateModelMatrix();
    };

    void lookAt(const Position3d &target,
                const Normal3d &up = {0.0, 1.0, 0.0}) override;

    /**
     * @brief Recomputes the model matrix from the current transform.
     */
    void updateModelMatrix();

    /**
     * @brief Scales the terrain relative to its current size.
     */
    void scaleBy(const Scale3d &deltaScale) {
        this->scale.x *= deltaScale.x;
        this->scale.y *= deltaScale.y;
        this->scale.z *= deltaScale.z;
        updateModelMatrix();
    };

    /**
     * @brief Rotates the terrain incrementally along each axis.
     */
    void rotate(const Rotation3d &deltaRotation) override {
        this->rotation.pitch += deltaRotation.pitch;
        this->rotation.yaw += deltaRotation.yaw;
        this->rotation.roll += deltaRotation.roll;
        updateModelMatrix();
    };

    void hide() override { isVisible = false; }
    void show() override { isVisible = true; }

    /**
     * @brief Maximum elevation (in world units) used when normalizing heights.
     */
    float maxPeak = 48.f;
    /**
     * @brief Elevation at which water begins to cover the terrain.
     */
    float seaLevel = 16.f;

    Magnitude2d sampleSpacing{1.0f, 1.0f};
    void setCollisionFocus(std::optional<Position3d> center, float radius = 96.0f);

    bool collisionEnabled = true;
    float lodDistance = 96.0f;
    float renderDistance = 2048.0f;
    bool rayTracingEnabled = true;
    uint32_t rayTracingLod = 2;
    std::span<const std::shared_ptr<CoreObject>> getRayTracingMeshes();

    const glm::mat4 &getModelMatrix() const { return model; }
    bool getWorldBounds(glm::vec3 &minimum, glm::vec3 &maximum) const;
    std::optional<glm::vec3> intersectSurface(const glm::vec3 &start,
                                              const glm::vec3 &end) const;
    std::vector<TerrainSampleEdit> applyBrush(glm::vec3 localHit,
                                              const TerrainBrush &brush);
    void setBrushPreview(std::optional<glm::vec3> localHit, float radius = 0.0f);

    TerrainData &getData() { return *data; }
    const TerrainData &getData() const { return *data; }

  private:
    std::vector<Vegetation> vegetation;
    struct VegetationCache {
        struct Layer {
            std::vector<std::shared_ptr<CoreObject>> meshes;
            glm::vec2 anchor{0.0f};
            bool populated = false;
            std::future<std::vector<CoreObject::InstanceLayout>> pending;
            glm::vec2 pendingAnchor{0.0f};
            uint64_t pendingRevision = 0;
        };
        std::vector<Layer> layers;
        std::unordered_map<std::string, Texture> textures;
        std::vector<std::shared_ptr<CoreObject>> activeMeshes;
        glm::mat4 transform{0.0f};
        uint64_t revision = 0;

        VegetationCache() = default;
        VegetationCache(const VegetationCache &) {}
        VegetationCache &operator=(const VegetationCache &other) {
            if (this != &other) {
                layers.clear();
                activeMeshes.clear();
                textures.clear();
                transform = glm::mat4(0.0f);
                revision = 0;
            }
            return *this;
        }
    } vegetationCache;

    struct CollisionFocus {
        glm::vec3 center;
        float radius;
    };
    std::optional<CollisionFocus> collisionFocus;

    struct CollisionState {
        struct Range {
            uint32_t firstColumn = 0, firstRow = 0;
            uint32_t endColumn = 0, endRow = 0;

            bool contains(uint32_t column, uint32_t row) const {
                return column >= firstColumn && column < endColumn &&
                       row >= firstRow && row < endRow;
            }
            bool operator==(const Range &) const = default;
        };
        Range range;
        struct ChunkBody {
            std::shared_ptr<bezel::Rigidbody> body;
            uint64_t revision = 0;
        };

        std::weak_ptr<bezel::PhysicsWorld> world;
        std::vector<ChunkBody> chunks;
        glm::mat4 transform{0.0f};
        glm::vec3 scale{0.0f};
        uint64_t revision = 0;
        bool complete = false;

        CollisionState() = default;
        CollisionState(const CollisionState &) {}
        CollisionState &operator=(const CollisionState &other);
        ~CollisionState();
        void clear();
    } collision;

    static constexpr uint32_t chunksPerDrawPage = 32;
    struct ChunkDrawPage {
        std::shared_ptr<opal::DrawingState> state;
        uint32_t vertexStride;
        uint32_t indexStride;
        uint32_t nextSlot = 0;
    };
    std::array<std::weak_ptr<ChunkDrawPage>, TerrainData::lodCount> uploadPages;

    struct ChunkLod {
        std::shared_ptr<opal::DrawingState> state;
        uint32_t vertexCount = 0;
        uint32_t indexCount = 0;
        uint64_t revision = 0;
        uint64_t lastUsed = 0;
        std::shared_ptr<ChunkDrawPage> page;
        uint32_t firstIndex = 0;
    };

    struct MeshStreaming {
        struct Request {
            std::shared_ptr<const TerrainData> source;
            TerrainChunkRegion region;
            uint32_t level;
            uint64_t revision;
        };
        struct Job {
            std::future<std::optional<TerrainMeshData>> mesh;
            std::shared_ptr<const Request> request;
            uint64_t keepUntil;
        };
        struct PassBudget {
            uint32_t requests = 0;
            uint32_t uploads = 0;
            bool shadow = false;
            std::chrono::steady_clock::duration uploadTime{};
        };

        std::unordered_map<size_t, Job> jobs;
        std::optional<long> frame;
        std::array<PassBudget, 2> budgets{};

        MeshStreaming() = default;
        MeshStreaming(const MeshStreaming &) {}
        MeshStreaming &operator=(const MeshStreaming &other) {
            if (this != &other) {
                jobs.clear();
                frame.reset();
                budgets = {};
            }
            return *this;
        }
    } meshStreaming;

    struct Chunk {
        TerrainChunkRegion region;
        glm::vec3 minimum;
        glm::vec3 maximum;
        uint64_t boundsRevision = 0;
        bool boundsReady = false;
        uint64_t movingBodiesTick = 0;
        bool nearMovingBodies = false;
        uint64_t paintRevision = 0;
        std::shared_ptr<opal::Texture> paintTexture;
        std::array<ChunkLod, TerrainData::lodCount> lods;
    };

    glm::vec4 brushPreview{0.0f};
    std::vector<Chunk> chunks;
    std::unordered_map<uint32_t, std::shared_ptr<opal::Buffer>> chunkIndexBuffers;
    void resetChunks();
    bool hasNearbyMovingBodies(glm::vec3 center, glm::vec3 extent) const;
    uint64_t drawnHeightRevision = 0;
    uint64_t renderTick = 0;
    glm::mat4 selectionModel{0.0f};
    ChunkLod uploadChunk(const Chunk &chunk, uint32_t level,
                         const TerrainMeshData &mesh);
    bool streamChunk(Chunk &chunk, uint32_t level,
                     MeshStreaming::PassBudget &budget);
    std::shared_ptr<opal::Pipeline> terrainPipeline;
    std::shared_ptr<opal::Texture> whiteTexture;
    std::shared_ptr<opal::Texture> emptyPaintTexture;
#ifdef VULKAN
    std::shared_ptr<opal::Texture> paintAtlas;
    uint64_t atlasPaintRevision = 0;
#endif
    void updateChunkPaint(std::span<Chunk *const> chunksToPaint);
    void bindTerrainMaterials(const std::shared_ptr<opal::Pipeline> &pipeline,
                              bool deferred);
    void renderChunks(const std::shared_ptr<opal::CommandBuffer> &commandBuffer,
                      const std::shared_ptr<opal::Pipeline> &pipeline, bool deferred,
                      bool shadow = false);
    std::shared_ptr<opal::Pipeline> shadowTerrainPipeline;
    std::shared_ptr<opal::Pipeline> pointShadowTerrainPipeline;
    std::shared_ptr<opal::Pipeline> deferredTerrainPipeline;
    glm::mat4 model = glm::mat4(1.0f);
    glm::mat4 view = glm::mat4(1.0f);
    glm::mat4 projection = glm::mat4(1.0f);

    struct RayTracingGeometry {
        const Terrain *owner = nullptr;
        uint64_t heightRevision = 0;
        uint64_t paintRevision = 0;
        uint32_t lod = 0;
        std::array<std::array<float, 12>, maxBiomeLayers> layerSettings{};
        std::vector<std::shared_ptr<CoreObject>> meshes;
        std::vector<size_t> materialLayers;
    } rayTracingGeometry;

    std::shared_ptr<TerrainData> data;
};

namespace aurora {
/**
 * @brief Computes the slope factor at a point on a heightmap.
 *
 * @param heightMap Pointer to height data.
 * @param width Width of the heightmap.
 * @param height Height of the heightmap.
 * @param x Sample X coordinate.
 * @param y Sample Y coordinate.
 * @return Gradient magnitude representing slope steepness.
 */
float computeSlope(const uint8_t *heightMap, int width, int height, int x,
                   int y);
} // namespace aurora

#endif // AURORA_TERRAIN_H
