/*
 * viewport.h
 * As part of the Atlas project
 * Created by Max Van den Eynde in 2026
 * --------------------------------------
 * Description: Viewport declaration
 * Copyright (c) 2026 Max Van den Eynde
 */

#ifndef ATLAS_VIEWPORT_H
#define ATLAS_VIEWPORT_H

#include <QPointF>
#include <array>
#include <cstdint>
#include <functional>
#include <memory>

#include <QByteArray>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QWidget>

class Context;
struct TerrainBrush;
class QCloseEvent;
class QEvent;
class QDragEnterEvent;
class QDragMoveEvent;
class QDropEvent;
class QHideEvent;
class QKeyEvent;
class QJsonValue;
class QMouseEvent;
class QPaintEngine;
class QProcess;
class QResizeEvent;
class QSize;
class QShowEvent;
class QTimer;
class QUndoStack;
class QWheelEvent;

class ViewportPanel : public QWidget {
    Q_OBJECT

  public:
    explicit ViewportPanel(const QString &projectFile,
                           QWidget *parent = nullptr);
    ~ViewportPanel() override;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    void setRuntimeStartupEnabled(bool enabled);
    void shutdownRuntime();
    bool selectRuntimeObject(int id, bool focusCamera = true);
    bool focusRuntimeObjects(const QList<int> &ids);
    bool renameRuntimeObject(int id, const QString &name);
    bool renameRuntimeObjectDirect(int id, const QString &name);
    bool setRuntimeObjectProperty(int id, const QString &component,
                                  int componentIndex,
                                  const QString &propertyPath,
                                  const QJsonValue &value);
    bool setRuntimeSceneProperty(const QString &section, int index,
                                 const QString &propertyPath,
                                 const QJsonValue &value);
    bool setRuntimePropertySync(const QJsonObject &target,
                                const QJsonObject &source);
    bool clearRuntimePropertySync(const QJsonObject &target);
    bool applyRuntimeObjectProperty(int id, const QString &component,
                                    int componentIndex,
                                    const QString &propertyPath,
                                    const QJsonValue &value);
    int addRuntimeObjectComponent(int id, const QString &type,
                                  const QJsonObject &properties);
    bool generateRuntimeSoftbodyMesh(int id, int componentIndex);
    bool removeRuntimeObjectComponent(int id, int componentIndex);
    bool controlRuntimeAudio(int id, int componentIndex, const QString &action);
    bool setRuntimeObjectParent(int childId, int parentId);
    bool deleteRuntimeObject(int id);
    int createRuntimeObject(const QString &type, const QString &name = {});
    bool duplicateSelectedRuntimeObject();
    bool copySelectedRuntimeObject();
    bool cutSelectedRuntimeObject();
    bool pasteRuntimeObject();
    bool resetSelectedTransform(int mode);
    bool saveRuntimeScene();
    bool openRuntimeScene(const QString &path);
    bool saveRuntimeSceneAs(const QString &path);
    QString currentRuntimeScene() const;
    QString runtimeProjectFile() const { return projectFile; }
    const QJsonObject &sceneData() const { return sceneObject; }
    int liveObjectId(int id) const { return objectAliases.value(id, id); }
    int selectedRuntimeObjectId() const;
    QStringList selectedTerrainLayers() const;
    void setTerrainBrush(int mode, float radius, float strength, int layer);
    bool applyRuntimeMaterial(int id, const QString &path);
    bool applyRuntimeMaterialDirect(int id, const QString &path);
    bool breakDownRuntimeModel(int id);
    bool attachRuntimeAsset(int id, const QString &path);
    bool importRuntimeModel(const QString &path);
    void undo();
    void redo();
    void playRuntime();
    void toggleRuntimePlayback();
    void pauseRuntime();
    void stepRuntimeOnce();
    void stopRuntimePlayback();
    void reloadRuntime();
    void restartScene();
    void reloadScripts();
    void markScriptsChanged() { scriptsStale = true; }
    void setRuntimeShadingMode(int mode);
    void setPathTracingPreview(bool enabled);
    bool applyPathTracingSettings(int samplesPerPixel, int bounceLimit,
                                  bool denoising, int accumulationFrames,
                                  bool upscaling, float internalScale,
                                  uint32_t featureFlags, bool cinematicMode = false);
    void setRuntimeControlMode(int mode);
    void toggleTransformSpace();
    void toggleTransformSnapping();
    void changeTransformSnapIncrement(float factor);
    bool setCameraFocused(bool focused);
    void toggleCameraFocus();
    bool isCameraFocused() const;
    bool isRuntimePlaying() const { return playbackState == 1; }
    bool routeRuntimeInputEvent(QEvent *event);

  signals:
    void sceneChanged(const QJsonObject &scene);
    void activityChanged(const QString &activity);
    void scriptsReloaded();
    void scriptsFailed();
    void runtimeAvailabilityChanged(bool available);
    void runtimeObjectActivated(int id);
    void playbackStateChanged(int state);
    void frameRateChanged(float framesPerSecond);
    void sceneDirtyChanged(bool dirty);
    void runtimeStartupFinished(bool success, const QString &message);
    void runtimeLoadingStarted();
    void runtimeLoadingStatusChanged(const QString &status);
    void runtimeLoadingFinished();
    void runtimeErrorOccurred(const QString &message);
    void transformHintChanged(const QString &hint);
    void sceneOpened(const QString &path);
    void transformSpaceChanged(bool local);
    void transformSnappingChanged(bool enabled, float increment);
    void cameraFocusChanged(bool focused);

  protected:
    bool event(QEvent *event) override;
    bool nativeEvent(const QByteArray &eventType, void *message,
                     qintptr *result) override;
    QPaintEngine *paintEngine() const override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;

  private:
    void acceptAssetDrag(QDropEvent *event);
    void scheduleRuntimeStart();
    void startRuntime();
    void stopRuntime();
    void finishRuntimeImport();
    bool stepRuntime(bool allowDuringStartup = false);
    bool pollCapturedRuntimeInput();
    void resizeRuntime();
    void sendPointerEvent(int action, float x, float y, int button);
    void updateTerrainBrush(const QPointF &position, bool apply);
    void clearTerrainPreview();
    void finishTerrainStroke();
    void navigateTrackpad(const QPointF &delta, bool pan);
    void captureRuntimeInput();
    void releaseRuntimeInput();
    void refreshSceneSnapshot();
    void scheduleFrame();
    void markSceneEdited();
    void flushSceneEdits();
    void compileScripts(std::function<void()> ready);
    bool rebuildScene(bool play);
    void setSceneDirty(bool dirty);
    void beginKeyboardTransform(int mode);
    void updateKeyboardTransformAxes(int key, bool exclude);
    void finishKeyboardTransform(bool commit);
    void pushTransformUndo(int objectId, const QJsonObject &before);
    QJsonValue runtimeObjectProperty(int id, const QString &component,
                                     int componentIndex,
                                     const QString &propertyPath) const;

    QTimer *frameTimer = nullptr;
    QTimer *resizeTimer = nullptr;
    QTimer *persistTimer = nullptr;
    QProcess *scriptProcess = nullptr;
    QTimer *terrainBrushTimer = nullptr;
    std::unique_ptr<TerrainBrush> terrainBrush;
    int terrainPreviewId = -1;
    struct TerrainStroke;
    std::unique_ptr<TerrainStroke> terrainStroke;
    QPointF terrainPointer;
    QUndoStack *undoStack = nullptr;
    QString projectFile;
    std::shared_ptr<Context> runtimeContext;
    int runtimeWidth = 0;
    int runtimeHeight = 0;
    float runtimeScale = 0.0f;
    QByteArray lastSceneSnapshot;
    QJsonObject sceneObject;
    QJsonObject editedScene;
    QHash<int, int> objectAliases;
    QHash<int, int> editedAliases;
    QHash<int, int> playIds;
    QString sceneToRestore;
    QString selectionToRestore;
    QByteArray objectClipboard;
    QJsonObject transformUndoBefore;
    QElapsedTimer snapshotTimer;
    QElapsedTimer frameClock;
    QElapsedTimer frameRateTimer;
    bool runtimeStartQueued = false;
    bool runtimeStarting = false;
    bool runtimeFrameInProgress = false;
    bool runtimeImportInProgress = false;
    bool runtimeReloadPending = false;
    bool runtimeResizePending = false;
    bool runtimeStartupEnabled = false;
    bool shuttingDown = false;
    bool sceneDirty = false;
    bool sceneRestartPending = false;
    bool scriptsStale = true;
    bool leftPointerMoved = false;
    bool keyboardTransformActive = false;
    bool runtimeInputCaptured = false;
    std::array<std::uint32_t, 4> runtimeMouseEventCounters{};
    int keyboardTransformMode = 0;
    int keyboardTransformAxes = 7;
    int playbackState = 0;
    int shadingMode = 0;
    bool pbrPreview = false;
    int leftDragRuntimeButton = 0;
    int rightDragRuntimeButton = 0;
    int middleDragRuntimeButton = 0;
};

#endif // ATLAS_VIEWPORT_H
