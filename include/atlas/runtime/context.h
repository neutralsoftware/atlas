//
// context.h
// As part of the Atlas project
// Created by Max Van den Eynde in 2026
// --------------------------------------------------
// Description: Context for the definition of the runtime
// Copyright (c) 2026 Max Van den Eynde
//

#ifndef RUNTIME_CONTEXT_H
#define RUNTIME_CONTEXT_H

#include "atlas/camera.h"
#include "atlas/core/renderable.h"
#include "atlas/scene.h"
#include "atlas/runtime/scripting.h"
#include "atlas/texture.h"
#include "quickjs.h"
#include <atlas/window.h>
#include <map>
#include <memory>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>
#include <json.hpp>

using json = nlohmann::json;

class Context;
struct TerrainBrush;

class RuntimeScene : public Scene {
  public:
    std::weak_ptr<Context> context;

    void update(Window &window) override;
    void initialize(Window &window) override;
    void onMouseMove(Window &window, Movement2d movement) override;
    void onMouseScroll(Window &window, Movement2d offset) override;
};

class ProjectConfig {
  public:
    std::string renderer;
    bool globalIllumination;
    std::string mainScene;
    std::string inputActions;
    bool useUpscaling = false;
    float upscalingRatio = 0.67f;
    bool cinematicMode = false;
    int pathTracingSamples = 4;
    int pathTracingBounces = 8;
    bool pathTracingDenoising = true;
    int pathTracingAccumulationFrames = 512;
    uint32_t pathTracingFeatureFlags = photon::AllPathTracingFeatures;
    uint32_t realtimePBRFeatureFlags = photon::NormalRealtimePBRFeatures;
    bool screenSpaceReflections = false;
    int screenSpaceReflectionQuality = 1;
    bool screenSpaceReflectionDebug = false;
    std::vector<std::string> assetDirectories;
};

#define RUNTIME_LOG(msg)                                                       \
    std::cout << "\033[1;35m[RUINTIME LOG]: \033[0m" << (msg) << std::endl;

class Context {
  public:
    Context() = default;
    ~Context();
    std::string projectFile;
    std::string projectDir;
    std::string sceneDir;
    std::string currentSceneFile;
    std::string currentSceneName;
    std::shared_ptr<RuntimeScene> scene;

    JSRuntime *runtime = nullptr;
    JSContext *context = nullptr;
    ScriptHost scriptHost;
    std::unordered_map<std::string, std::string> scriptRegistry;
    std::unordered_map<std::string, std::string> loadedScriptModules;
    std::string scriptBundleModuleName = "__atlas_scripts__";

    std::unique_ptr<Camera> camera;
    std::unique_ptr<Camera> editorViewCamera;
    std::map<std::string, std::unique_ptr<RenderTarget>> renderTargets;
    std::vector<std::unique_ptr<DirectionalLight>> directionalLights;
    std::vector<std::unique_ptr<Light>> pointLights;
    std::vector<std::unique_ptr<Spotlight>> spotlights;
    std::vector<std::unique_ptr<AreaLight>> areaLights;
    std::vector<std::string> cameraActions;
    bool cameraAutomaticMoving = false;
    bool editorCameraFocused = false;
    bool editorRuntime = false;
    bool editorPathTracingPreview = false;
    bool materialPreviewRuntime = false;
    float materialPreviewYaw = 0.0f;
    float materialPreviewPitch = 0.0f;
    std::function<void(const std::string &)> errorReporter;

    std::unique_ptr<Window> window;
    std::vector<std::shared_ptr<Renderable>> objects;
    std::vector<std::shared_ptr<Renderable>> retiredObjects;
    std::unordered_map<std::string, GameObject *> objectReferences;
    std::unordered_map<int, std::string> objectNames;
    std::unordered_map<int, std::string> objectSceneReferences;
    std::unordered_map<int, std::string> objectSceneTypes;
    std::unordered_map<int, std::string> objectSceneSolidTypes;
    std::unordered_map<int, std::string> objectParentReferences;
    std::unordered_map<int, int> objectParents;
    std::unordered_map<int, int> modelPartParents;
    std::unordered_map<int, std::size_t> modelPartIndices;
    std::unordered_map<int, json> editorObjectSourceData;
    std::unordered_map<int, json> editorComponentData;
    std::unordered_map<int, std::vector<std::string>> editorComponentBaseDirs;
    std::unordered_map<int, std::vector<std::weak_ptr<Component>>>
        editorRuntimeComponents;
    std::unordered_map<int, Light *> editorPointLights;
    std::unordered_map<int, Spotlight *> editorSpotlights;
    std::unordered_map<int, AreaLight *> editorAreaLights;
    std::unordered_map<int, DirectionalLight *> editorDirectionalLights;
    std::unordered_map<int, json> editorLightSourceData;
    json editorCameraData = json::object();
    json editorTargetData = json::array();
    json editorEnvironmentData = json::object();
    json editorPropertySyncs = json::array();
    json editorUIData = json::array();
    bool applyingPropertySyncs = false;
    std::function<void(float, const std::string &)> modelImportProgress;
    std::vector<std::pair<std::string, std::string>> deletedObjectReferences;

    ProjectConfig config;

    void runWindowed();
    bool stepFrame();
    bool resize(int width, int height, float scale);
    bool setEditorControlsEnabled(bool enabled);
    bool setEditorSimulationEnabled(bool enabled);
    bool setEditorCameraFocused(bool focused);
    bool isEditorCameraFocused() const { return editorCameraFocused; }
    bool setEditorControlMode(int mode);
    bool setEditorShadingMode(int mode);
    bool setEditorPathTracingPreview(bool enabled);
    bool configurePathTracing(int samplesPerPixel, int bounceLimit,
                              bool denoising, int accumulationFrames,
                              bool useUpscaling, float upscalingRatio,
                              uint32_t featureFlags, bool cinematicMode = false);
    std::string getPathTracingError() const;
    float frameRate() const;
    bool editorPointerEvent(int action, float x, float y, int button,
                            float scale);
    bool editorScrollEvent(float delta, float scale);
    bool editorKeyEvent(int key, bool pressed);
    bool editorRuntimeKeyEvent(int key, bool pressed);
    bool editorRuntimeMouseMove(float x, float y, float deltaX, float deltaY);
    bool editorRuntimeMouseButtonEvent(int action, int button);
    bool editorRuntimeScrollEvent(float x, float y);
    bool clearEditorRuntimeInput();
    bool beginEditorKeyboardTransform(int mode, float x, float y, float scale);
    bool setEditorKeyboardTransformAxes(int axes);
    bool finishEditorKeyboardTransform(bool commit);
    bool toggleEditorTransformSpace();
    bool toggleEditorTransformSnapping();
    float changeEditorTransformSnapIncrement(float factor);
    std::vector<std::string> terrainLayerNames(int id) const;
    bool terrainBrush(int id, float x, float y, TerrainBrush &brush,
                      json *before = nullptr, json *after = nullptr);
    void clearTerrainBrush(int id);
    int selectedObjectId() const;
    std::string selectedObjectName() const;
    std::string sceneObjectsJson() const;
    bool selectObject(int id, bool focusCamera);
    bool focusObjects(const std::vector<int> &ids);
    bool renameObject(int id, const std::string &name);
    bool setObjectProperty(int id, const std::string &component,
                           int componentIndex, const std::string &propertyPath,
                           const json &value);
    bool setSceneProperty(const std::string &section, int index,
                          const std::string &propertyPath, const json &value);
    bool setPropertySync(const json &target, const json &source);
    bool clearPropertySync(const json &target);
    bool setObjectMaterial(int id, const std::string &path);
    bool breakDownModel(int id);
    bool initializeMaterialPreview(const std::string &definition,
                                   const std::string &baseDir,
                                   int environmentMode);
    bool setMaterialPreviewMaterial(const std::string &definition,
                                    const std::string &baseDir);
    bool setMaterialPreviewEnvironment(int mode);
    bool rotateMaterialPreview(float yawDelta, float pitchDelta);
    bool materialPreviewUsesPathTracing() const {
        return materialPreviewRuntime && config.renderer == "pathtracing";
    }
    int addObjectComponent(int id, const json &component);
    bool removeObjectComponent(int id, int componentIndex);
    bool controlObjectAudio(int id, int componentIndex,
                            const std::string &action);
    bool setObjectParent(int childId, int parentId);
    bool deleteObject(int id);
    int createObject(const std::string &type, const std::string &name);
    std::string objectDefinitionJson(int id);
    int pasteObjectDefinition(const std::string &definition);
    int pasteObjectDefinition(
        const std::string &definition,
        const std::function<void(float, const std::string &)> &progress);
    bool generateSoftbodyMesh(int id, int componentIndex);
    bool saveCurrentScene();
    bool openSceneFile(const std::string &path);
    std::string currentScenePath() const;
    void end();
    void loadProject();
    void loadMainScene(Window &window);
    void loadScene(Window &window, const json &sceneData);
    void initializeScripting();
    std::string registerScriptModule(const std::string &modulePath);
    std::string toProjectScriptPath(const std::string &path) const;
};

namespace runtime {
std::shared_ptr<Context> makeContext(std::string projectFile);
std::shared_ptr<Context> makeHiddenContext(std::string projectFile);
std::shared_ptr<Context>
makeContextForMetalView(std::string projectFile, void *metalView,
                        CoreWindowReference sdlInputWindow = nullptr);
std::shared_ptr<Context>
makeContextForNativeWindow(std::string projectFile, void *nativeWindow,
                           opal::NativeWindowType nativeWindowType);
std::shared_ptr<Context>
makeMaterialPreviewContextForMetalView(std::string projectFile,
                                       void *metalView);
std::shared_ptr<Context>
makeMaterialPreviewContextForNativeWindow(
    std::string projectFile, void *nativeWindow,
    opal::NativeWindowType nativeWindowType);
void runProjectInMetalView(std::string projectFile, void *metalView,
                           CoreWindowReference sdlInputWindow = nullptr);
std::shared_ptr<Context> makeContextForMetalViewNonBlocking(
    std::string projectFile, void *metalView,
    CoreWindowReference sdlInputWindow = nullptr);

namespace scripting {
void dumpExecution(JSContext *ctx);
bool checkNotException(JSContext *ctx, JSValueConst value, const char *what);
}; // namespace scripting
}; // namespace runtime

#endif // RUNTIME_CONTEXT_H
