/*
 * editor.cpp
 * As part of the Atlas project
 * Created by Max Van den Eynde in 2026
 * --------------------------------------
 * Description: Editor view and window
 * Copyright (c) 2026 Max Van den Eynde
 */

#include <editor/views/editorWindow.h>

#include "editor/application/toolchainInstaller.h"
#include "editor/core/modelAsset.h"
#include "editor/core/windowChrome.h"
#include "editor/project/projectStore.h"
#include "editor/styling/icons.h"
#include "editor/styling/palette.h"
#include "editor/styling/workbench.h"
#include "editor/views/animationGraphEditor.h"
#include "editor/views/fileExplorer.h"
#include "editor/views/graphiteEditor.h"
#include "editor/views/hierarchyPanel.h"
#include "editor/views/inputActionsDialog.h"
#include "editor/views/inspectorView.h"
#include "editor/views/materialEditor.h"
#include "editor/views/postProcessing.h"
#include "editor/views/shell/omnibar.h"
#include "editor/views/shell/stage.h"
#include "editor/views/shell/titleBar.h"
#include "editor/views/viewport.h"
#include "editor/views/viewportTools.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QShowEvent>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>
#include <limits>

namespace {

struct ProjectView {
    bool pathTracing = false;
    qreal aspect = 16.0 / 9.0;
};

ProjectView projectView(const QString &projectFile) {
    ProjectView view;
    QFile manifest(projectFile);
    if (!manifest.open(QIODevice::ReadOnly | QIODevice::Text))
        return view;
    const QString contents = QString::fromUtf8(manifest.readAll());
    view.pathTracing = contents.contains(QRegularExpression(
        QStringLiteral(R"(default\s*=\s*["']path[\s_-]*tracing["'])"),
        QRegularExpression::CaseInsensitiveOption));
    const auto dimensions =
        QRegularExpression(
            QStringLiteral(
                R"(dimensions\s*=\s*\[\s*(\d+)\s*,\s*(\d+)\s*\])"))
            .match(contents);
    if (dimensions.hasMatch()) {
        const int width = dimensions.captured(1).toInt();
        const int height = dimensions.captured(2).toInt();
        if (width > 0 && height > 0)
            view.aspect = static_cast<qreal>(width) / height;
    }
    return view;
}

QString defaultBuildBackend() {
#ifdef Q_OS_MACOS
    return "METAL";
#else
    return "VULKAN";
#endif
}

QIcon commandIcon(const QString &name) {
    const QString command = name.toLower();
    if (command.contains("save"))
        return styling::icon(styling::Icon::FloppyDisk, "#A1957D");
    if (command.contains("open"))
        return styling::icon(styling::Icon::FolderOpen, "#7E929C");
    if (command.contains("new") || command.contains("create") ||
        command.contains("add"))
        return styling::icon(styling::Icon::Plus, "#8498A8");
    if (command.contains("export"))
        return styling::icon(styling::Icon::Export, "#7E929C");
    if (command.contains("build"))
        return styling::icon(styling::Icon::Package, "#A1957D");
    if (command.contains("run") || command.contains("play"))
        return styling::icon(styling::Icon::RocketLaunch, "#849589");
    if (command.contains("stop"))
        return styling::icon(styling::Icon::Stop, "#A17F7F");
    if (command.contains("reload") || command.contains("refresh") ||
        command.contains("undo"))
        return styling::icon(styling::Icon::ArrowCounterClockwise, "#7E929C");
    if (command.contains("redo"))
        return styling::icon(styling::Icon::ArrowClockwise, "#7E929C");
    if (command.contains("settings"))
        return styling::icon(styling::Icon::Gear, "#8498A8");
    if (command.contains("find") || command.contains("search") ||
        command.contains("palette"))
        return styling::icon(styling::Icon::MagnifyingGlass, "#7E929C");
    if (command.contains("screenshot"))
        return styling::icon(styling::Icon::Camera, "#9E897D");
    if (command.contains("delete") || command.contains("remove"))
        return styling::icon(styling::Icon::Trash, "#A17F7F");
    if (command.contains("layout") || command.contains("window"))
        return styling::icon(styling::Icon::Layout, "#8498A8");
    if (command.contains("close") || command.contains("quit"))
        return styling::icon(styling::Icon::Close, "#A17F7F");
    if (command.contains("camera"))
        return styling::icon(styling::Icon::Camera, "#9E897D");
    if (command.contains("light"))
        return styling::icon(styling::Icon::Lightbulb, "#A1957D");
    if (command.contains("object"))
        return styling::icon(styling::Icon::Cube, "#8498A8");
    return {};
}
}

#ifndef ATLAS_VERSION
#define ATLAS_VERSION "No version"
#endif

#ifndef ATLAS_BUILD_STRING
#define ATLAS_BUILD_STRING ""
#endif

EditorWindow::EditorWindow(const QString &projectFile, QWidget *parent)
    : QMainWindow(parent), projectFile(projectFile) {
    const auto project = ProjectStore::projectInfo(projectFile);
    projectName =
        project.has_value() ? project->name : QStringLiteral("Project");
    updateWindowTitle(false);
    setMinimumSize(960, 600);
    resize(1512, 940);

    layoutSaveTimer = new QTimer(this);
    layoutSaveTimer->setSingleShot(true);
    layoutSaveTimer->setInterval(400);
    connect(layoutSaveTimer, &QTimer::timeout, this, [this] {
        if (!restoringLayout && !closing)
            saveLayout();
    });

    setupStage();
    setupMenus();
    setupTitleBar();
    connectViewport();
    connectPanels();
    editor::chrome::install(this);
    restoreLayout();
    qApp->installEventFilter(this);

    scriptWatcher = new QFileSystemWatcher(this);
    scriptTimer = new QTimer(this);
    scriptTimer->setSingleShot(true);
    scriptTimer->setInterval(250);
    connect(scriptWatcher, &QFileSystemWatcher::fileChanged, scriptTimer,
            qOverload<>(&QTimer::start));
    connect(scriptWatcher, &QFileSystemWatcher::directoryChanged, scriptTimer,
            qOverload<>(&QTimer::start));
    connect(scriptTimer, &QTimer::timeout, this, [this] {
        refreshScriptWatcher();
        const QByteArray digest = scriptDigest();
        const bool changed = digest != loadedScriptDigest;
        if (changed)
            viewportPanel->markScriptsChanged();
        titleBar->setScriptsChanged(changed);
    });
    refreshScriptWatcher();
    loadedScriptDigest = scriptDigest();
}

void EditorWindow::setupStage() {
    auto *root = new QWidget(this);
    root->setObjectName("editorRoot");
    auto *layout = new QVBoxLayout(root);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    setCentralWidget(root);

    const ProjectView view = projectView(projectFile);
    viewportPanel = new ViewportPanel(projectFile);
    titleBar = new TitleBar(viewportPanel, this, root);
    layout->addWidget(titleBar);
    pages = new styling::WorkspaceStack(root);
    layout->addWidget(pages, 1);

    stage = new Stage(viewportPanel, view.aspect, pages);
    viewportTools = new ViewportTools(viewportPanel, view.pathTracing, stage);
    auto *terrainTools = new TerrainTools(viewportPanel, stage);
    stage->setToolBar(viewportTools);
    stage->setContextBar(terrainTools);
    connect(terrainTools, &TerrainTools::visibilityChanged, stage,
            &Stage::scheduleLayout);
    pages->addWidget(stage);

    const auto addSheet = [this](QWidget *content) {
        auto *sheet = new QWidget(pages);
        sheet->setObjectName("editorSheet");
        sheet->setAttribute(Qt::WA_StyledBackground);
        auto *sheetLayout = new QVBoxLayout(sheet);
        sheetLayout->setContentsMargins(0, 0, 0, 0);
        sheetLayout->addWidget(content);
        pages->addWidget(sheet);
    };
    materialEditorPanel = new MaterialEditorPanel(viewportPanel);
    addSheet(materialEditorPanel);
    graphiteEditorPanel = new GraphiteEditorPanel(viewportPanel, projectFile);
    addSheet(graphiteEditorPanel);

    hierarchyPanel = new HierarchyPanel(viewportPanel, stage);
    FloatingPanel *left = stage->leftPanel();
    left->addPage("scene", tr("Scene"), hierarchyPanel,
                  hierarchyPanel->headerActions());
    left->setContentHeight([this] { return hierarchyPanel->contentHeight(); });

    inspectorPanel = new InspectorPanel(viewportPanel, projectFile, stage);
    postProcessingPanel = new PostProcessingPanel(viewportPanel, stage);
    FloatingPanel *right = stage->rightPanel();
    right->addPage("inspector", tr("Inspector"), inspectorPanel);
    right->addPage("effects", tr("Effects"), postProcessingPanel);
    right->setContentHeight([this, right] {
        return right->currentPage() == "effects"
                   ? postProcessingPanel->contentHeight()
                   : inspectorPanel->contentHeight();
    });

    contentBrowser = new ContentBrowserPanel(projectFile, stage);
    console = new QPlainTextEdit(stage);
    console->setObjectName("runtimeErrors");
    console->setReadOnly(true);
    console->setLineWrapMode(QPlainTextEdit::NoWrap);
    console->setMaximumBlockCount(2000);
    console->setPlaceholderText(
        tr("Runtime and script errors will appear here."));
    auto *clear = new styling::ToolButton(stage->drawer());
    clear->setIcon(styling::icon(styling::Icon::Trash));
    clear->setToolTip(tr("Clear console"));
    clear->setFixedSize(24, 24);
    connect(clear, &QToolButton::clicked, this, [this] {
        console->clear();
        issueCount = 0;
        viewportTools->setIssueCount(0);
        stage->scheduleLayout();
    });
    stage->drawer()->addPage("assets", tr("Assets"), contentBrowser,
                             contentBrowser->headerActions());
    stage->drawer()->addPage("console", tr("Console"), console, clear);

    connect(stage, &Stage::panelsChanged, this,
            &EditorWindow::updatePanelToggles);
    connect(stage, &Stage::layoutEdited, this,
            &EditorWindow::scheduleLayoutSave);
    connect(hierarchyPanel, &HierarchyPanel::contentHeightChanged, stage,
            &Stage::scheduleLayout);
    connect(inspectorPanel, &InspectorPanel::contentHeightChanged, stage,
            &Stage::scheduleLayout);
    connect(postProcessingPanel, &PostProcessingPanel::contentHeightChanged,
            stage, &Stage::scheduleLayout);
    connect(viewportTools, &ViewportTools::issuesRequested, this,
            &EditorWindow::showConsole);

    previewTimer = new QTimer(this);
    previewTimer->setSingleShot(true);
    previewTimer->setInterval(300);
    connect(previewTimer, &QTimer::timeout, this,
            [this] { viewportPanel->restartScene(); });
}

void EditorWindow::setupTitleBar() {
    auto *projectMenu = new QMenu(titleBar);
    projectMenu->addAction(tr("Project Settings…"), this,
                           &EditorWindow::showProjectSettings);
    projectMenu->addAction(tr("Input Actions…"), this,
                           &EditorWindow::showInputActions);
    projectMenu->addSeparator();
    projectMenu->addAction(tr("Run Project"), this,
                           [this] { runProjectCommand(false); });
    projectMenu->addAction(tr("Build Project"), this,
                           [this] { runProjectCommand(true); });
    projectMenu->addAction(tr("Export Project…"), this,
                           &EditorWindow::showExportDialog);
    titleBar->setProject(projectName, projectMenu);

    auto *mainMenu = new QMenu(titleBar);
    for (QAction *action : menuBar()->actions())
        mainMenu->addAction(action);
    titleBar->setMainMenu(mainMenu);

    omnibar = new Omnibar(viewportPanel, QFileInfo(projectFile).absolutePath(),
                          this);
    QList<QAction *> commands;
    for (QAction *menuAction : menuBar()->actions()) {
        if (menuAction->menu() != nullptr)
            commands.append(menuAction->menu()->actions());
    }
    omnibar->setCommands(commands);
    connect(omnibar, &Omnibar::objectChosen, this, [this](int id) {
        activateWorkspace(SceneWorkspace);
        viewportPanel->selectRuntimeObject(id, false);
        viewportPanel->focusRuntimeObjects({id});
    });
    connect(omnibar, &Omnibar::assetChosen, this, &EditorWindow::openAsset);

    connect(titleBar, &TitleBar::searchRequested, this,
            &EditorWindow::showOmnibar);
    connect(titleBar, &TitleBar::workspaceRequested, this,
            &EditorWindow::activateWorkspace);
    connect(titleBar, &TitleBar::playRequested, viewportPanel,
            &ViewportPanel::toggleRuntimePlayback);
    connect(titleBar, &TitleBar::stopRequested, viewportPanel,
            &ViewportPanel::stopRuntimePlayback);
    connect(titleBar, &TitleBar::stepRequested, viewportPanel,
            &ViewportPanel::stepRuntimeOnce);
    connect(titleBar, &TitleBar::reloadRequested, viewportPanel,
            &ViewportPanel::reloadScripts);
    connect(titleBar, &TitleBar::panelToggled, this,
            [this](TitleBar::Panel panel, bool open) {
                FloatingPanel *target =
                    panel == TitleBar::ScenePanel    ? stage->leftPanel()
                    : panel == TitleBar::AssetsPanel ? stage->drawer()
                                                     : stage->rightPanel();
                setPanelOpen(target, open);
            });
    menuBar()->setNativeMenuBar(true);
#ifndef Q_OS_MACOS
    menuBar()->hide();
#endif
}

void EditorWindow::connectViewport() {
    connect(viewportPanel, &ViewportPanel::sceneDirtyChanged, this,
            &EditorWindow::updateWindowTitle);
    connect(viewportPanel, &ViewportPanel::runtimeStartupFinished, this,
            [this](bool success, const QString &message) {
                stage->raiseOverlays();
                if (startupComplete)
                    return;
                startupComplete = true;
                emit startupStatusChanged(success ? "Project ready"
                                                  : "Runtime unavailable");
                emit startupReady(success, message);
            });
    connect(viewportPanel, &ViewportPanel::runtimeLoadingStatusChanged, this,
            [this](const QString &status) {
                emit startupStatusChanged(status);
                if (startupComplete)
                    stage->setNotice(status);
            });
    connect(viewportPanel, &ViewportPanel::runtimeLoadingFinished, this,
            [this] { stage->setNotice(QString()); });
    connect(viewportPanel, &ViewportPanel::activityChanged, stage,
            &Stage::setNotice);
    connect(viewportPanel, &ViewportPanel::transformHintChanged, stage,
            &Stage::setNotice);
    connect(viewportPanel, &ViewportPanel::cameraFocusChanged, stage,
            &Stage::setCameraView);
    connect(viewportPanel, &ViewportPanel::runtimeErrorOccurred, this,
            &EditorWindow::reportError);
    connect(viewportPanel, &ViewportPanel::scriptsReloaded, this, [this] {
        loadedScriptDigest = scriptDigest();
        titleBar->setScriptsChanged(false);
    });
    connect(viewportPanel, &ViewportPanel::playbackStateChanged, this,
            [this, previous = 0](int state) mutable {
                if (state == previous)
                    return;
                if (previous == 0)
                    focusBeforePlay = stage->focusMode();
                stage->setFocusMode(state == 1 ||
                                    (state == 0 && focusBeforePlay));
                previous = state;
            });
}

void EditorWindow::connectPanels() {
    connect(materialEditorPanel, &MaterialEditorPanel::materialSaved, this,
            [this](const QString &) { workspaceChangesPending = true; });
    connect(graphiteEditorPanel, &GraphiteEditorPanel::documentSaved, this,
            [this] { workspaceChangesPending = true; });
    connect(postProcessingPanel, &PostProcessingPanel::settingsChanged, this,
            [this] { previewTimer->start(); });
    connect(inspectorPanel, &InspectorPanel::targetChanged, this,
            [this](bool available) {
                inspectorHasTarget = available;
                stage->setPanelAvailable(
                    stage->rightPanel(),
                    available || workspace == EffectsWorkspace);
            });
    stage->setPanelAvailable(stage->rightPanel(), false);
    connect(stage->rightPanel(), &FloatingPanel::pageChanged, this,
            [this](const QString &page) {
                if (workspace == SceneWorkspace && page == "effects")
                    activateWorkspace(EffectsWorkspace);
                else if (workspace == EffectsWorkspace && page == "inspector")
                    activateWorkspace(SceneWorkspace);
            });

    connect(hierarchyPanel, &HierarchyPanel::objectActivated, inspectorPanel,
            &InspectorPanel::inspectRuntimeObject);
    connect(hierarchyPanel, &HierarchyPanel::cameraActivated, inspectorPanel,
            &InspectorPanel::inspectCamera);
    connect(hierarchyPanel, &HierarchyPanel::environmentActivated,
            inspectorPanel, &InspectorPanel::inspectEnvironment);
    connect(hierarchyPanel, &HierarchyPanel::graphiteActivated, this,
            [this](const QString &path) {
                if (!path.isEmpty()) {
                    QString resolved = path;
                    if (QFileInfo(resolved).isRelative())
                        resolved =
                            QDir(QFileInfo(viewportPanel->currentRuntimeScene())
                                     .absolutePath())
                                .filePath(resolved);
                    graphiteEditorPanel->openUI(resolved);
                }
                activateWorkspace(InterfaceWorkspace);
            });
    connect(hierarchyPanel, &HierarchyPanel::objectActivated, contentBrowser,
            &ContentBrowserPanel::clearSelection);
    connect(viewportPanel, &ViewportPanel::runtimeObjectActivated,
            inspectorPanel, &InspectorPanel::inspectRuntimeObject);
    connect(viewportPanel, &ViewportPanel::runtimeObjectActivated,
            contentBrowser, &ContentBrowserPanel::clearSelection);
    connect(contentBrowser, &ContentBrowserPanel::selectionChanged, this,
            [this](const QString &path) {
                const QString suffix = QFileInfo(path).suffix().toLower();
                if (!path.isEmpty() && suffix != "amat" &&
                    suffix != "material")
                    viewportPanel->selectRuntimeObject(-1, false);
                inspectorPanel->inspectFile(path);
            });
    connect(contentBrowser, &ContentBrowserPanel::assetActivated, this,
            &EditorWindow::openAsset);
    connect(contentBrowser, &ContentBrowserPanel::modelActivated, this,
            [this](const QString &path) {
                activateWorkspace(SceneWorkspace);
                viewportPanel->importRuntimeModel(path);
            });
    connect(contentBrowser, &ContentBrowserPanel::sceneActivated, this,
            &EditorWindow::openSceneFile);
    connect(contentBrowser, &ContentBrowserPanel::uiActivated, this,
            &EditorWindow::openAsset);
    connect(graphiteEditorPanel, &GraphiteEditorPanel::previewRequested, this,
            [this] { activateWorkspace(SceneWorkspace); });
}

void EditorWindow::activateWorkspace(int index) {
    if (index < SceneWorkspace || index > InterfaceWorkspace)
        return;
    const int previous = workspace;
    workspace = index;
    if (previous == MaterialWorkspace && index != MaterialWorkspace)
        materialEditorPanel->flushPendingSave();
    if (previous == InterfaceWorkspace && index != InterfaceWorkspace)
        graphiteEditorPanel->flushPendingSave();
    pages->setCurrentIndex(index == MaterialWorkspace    ? 1
                           : index == InterfaceWorkspace ? 2
                                                         : 0);
    titleBar->setWorkspace(index);
    const bool onStage =
        index == SceneWorkspace || index == EffectsWorkspace;
    titleBar->setPanelTogglesVisible(onStage);
    if (onStage) {
        const bool effects = index == EffectsWorkspace;
        stage->rightPanel()->setCurrentPage(effects ? "effects" : "inspector");
        stage->setPanelAvailable(stage->rightPanel(),
                                 effects || inspectorHasTarget);
        if (effects)
            stage->setPanelOpen(stage->rightPanel(), true);
        if (workspaceChangesPending) {
            workspaceChangesPending = false;
            viewportPanel->restartScene();
        }
    }
    updatePanelToggles();
    scheduleLayoutSave();
}

void EditorWindow::updatePanelToggles() {
    titleBar->setPanelOpen(TitleBar::ScenePanel,
                           stage->isPanelOpen(stage->leftPanel()));
    titleBar->setPanelOpen(TitleBar::AssetsPanel,
                           stage->isPanelOpen(stage->drawer()));
    titleBar->setPanelOpen(TitleBar::InspectorPanel,
                           stage->isPanelOpen(stage->rightPanel()));
}

void EditorWindow::setPanelOpen(FloatingPanel *panel, bool open) {
    if (workspace == MaterialWorkspace || workspace == InterfaceWorkspace)
        activateWorkspace(SceneWorkspace);
    stage->setPanelOpen(panel, open);
    scheduleLayoutSave();
}

void EditorWindow::showConsole() {
    stage->drawer()->setCurrentPage("console");
    setPanelOpen(stage->drawer(), true);
}

void EditorWindow::reportError(const QString &message) {
    const QString normalized = message.trimmed();
    if (normalized.isEmpty())
        return;
    console->appendPlainText(
        QStringLiteral("%1  %2").arg(
            QDateTime::currentDateTime().toString("HH:mm:ss"), normalized));
    viewportTools->setIssueCount(++issueCount);
    stage->scheduleLayout();
}

void EditorWindow::openSceneFile(const QString &path) {
    activateWorkspace(SceneWorkspace);
    viewportPanel->openRuntimeScene(path);
}

void EditorWindow::openAsset(const QString &path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == "ascene") {
        openSceneFile(path);
    } else if (suffix == "amat" || suffix == "material") {
        materialEditorPanel->openMaterial(path);
        activateWorkspace(MaterialWorkspace);
    } else if (suffix == "aui") {
        graphiteEditorPanel->openUI(path);
        activateWorkspace(InterfaceWorkspace);
    } else if (editor::isModelAssetPath(path)) {
        activateWorkspace(SceneWorkspace);
        viewportPanel->importRuntimeModel(path);
    } else {
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    }
}

void EditorWindow::saveActiveWork() {
    if (workspace == MaterialWorkspace)
        materialEditorPanel->saveMaterial();
    if (workspace == InterfaceWorkspace)
        graphiteEditorPanel->saveUI();
    viewportPanel->saveRuntimeScene();
}

void EditorWindow::reparentSelection() {
    const int child = viewportPanel->selectedRuntimeObjectId();
    if (child < 0)
        return;
    bool accepted = false;
    const int parent = QInputDialog::getInt(
        this, tr("Reparent Object"),
        tr("Parent object runtime ID (-1 for root)"), -1, -1,
        std::numeric_limits<int>::max(), 1, &accepted);
    if (accepted)
        viewportPanel->setRuntimeObjectParent(child, parent);
}

void EditorWindow::showOmnibar() { omnibar->present(); }

void EditorWindow::showInputActions() {
    if (inputActionsDialog != nullptr) {
        inputActionsDialog->showNormal();
        inputActionsDialog->raise();
        inputActionsDialog->activateWindow();
        return;
    }
    inputActionsDialog = new InputActionsDialog(projectFile, this);
    inputActionsDialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(inputActionsDialog, &InputActionsDialog::actionsSaved, this,
            [this] {
                if (viewportPanel != nullptr)
                    viewportPanel->restartScene();
            });
    connect(inputActionsDialog, &QObject::destroyed, this,
            [this] { inputActionsDialog = nullptr; });
    inputActionsDialog->show();
    inputActionsDialog->raise();
    inputActionsDialog->activateWindow();
}

void EditorWindow::setupMenus() {
    auto *fileMenu = menuBar()->addMenu("File");
    auto addCommand = [this](QMenu *menu, const QString &name,
                             const QString &shortcut,
                             const std::function<void()> &handler) {
        QAction *action = menu->addAction(name, this, handler);
        action->setIcon(commandIcon(name));
        addAction(action);
        if (!shortcut.isEmpty()) {
            const bool plainShift =
                shortcut.startsWith("Shift+") && !shortcut.contains("Meta+") &&
                !shortcut.contains("Alt+") && !shortcut.contains("Ctrl+");
            if (plainShift) {
                action->setProperty("atlasShortcut", shortcut);
            } else {
                QString nativeShortcut = shortcut;
                nativeShortcut.replace("Meta+", "Ctrl+");
                action->setShortcut(QKeySequence(nativeShortcut));
                action->setShortcutContext(Qt::ApplicationShortcut);
            }
        }
        return action;
    };
    addCommand(fileMenu, "New Scene", "Meta+N", [this] { createScene(); });
    addCommand(fileMenu, "New Graphite UI", QString(), [this] {
        if (contentBrowser != nullptr)
            contentBrowser->createUI();
    });
    addCommand(fileMenu, "Open Scene…", "Meta+O", [this] { openScene(); });
    auto *saveAction = fileMenu->addAction("Save Scene");
    saveAction->setIcon(styling::icon(styling::Icon::FloppyDisk, "#A1957D"));
    saveAction->setShortcut(QKeySequence::Save);
    saveAction->setShortcutContext(Qt::ApplicationShortcut);
    connect(saveAction, &QAction::triggered, this,
            &EditorWindow::saveActiveWork);
    addAction(saveAction);
    addCommand(fileMenu, "Save Scene As…", "Meta+Shift+S",
               [this] { saveSceneAs(); });
    addCommand(fileMenu, "Close Scene", "Meta+W", [this] {
        titleBar->sceneTabs()->closeCurrentScene();
    });
    fileMenu->addSeparator();
    addCommand(fileMenu, "Export Project…", QString(),
               [this] { showExportDialog(); });
    addCommand(fileMenu, "Build Project", "Meta+B",
               [this] { runProjectCommand(true); });
    addCommand(fileMenu, "Run Project", "Meta+Shift+B",
               [this] { runProjectCommand(false); });
    fileMenu->addSeparator();
    auto *quitAction = addCommand(fileMenu, "Quit Atlas Engine", "Meta+Q",
                                  [] { QApplication::quit(); });
    quitAction->setMenuRole(QAction::QuitRole);

    auto *editMenu = menuBar()->addMenu("Edit");
    auto *undoAction = editMenu->addAction("Undo");
    undoAction->setIcon(
        styling::icon(styling::Icon::ArrowCounterClockwise, "#7E929C"));
    undoAction->setShortcut(QKeySequence::Undo);
    undoAction->setShortcutContext(Qt::ApplicationShortcut);
    connect(undoAction, &QAction::triggered, this,
            &EditorWindow::undoActiveEditor);
    addAction(undoAction);
    auto *redoAction = editMenu->addAction("Redo");
    redoAction->setIcon(
        styling::icon(styling::Icon::ArrowClockwise, "#7E929C"));
    redoAction->setShortcut(QKeySequence::Redo);
    redoAction->setShortcutContext(Qt::ApplicationShortcut);
    connect(redoAction, &QAction::triggered, this,
            &EditorWindow::redoActiveEditor);
    addAction(redoAction);
    editMenu->addSeparator();
    addCommand(editMenu, "Find…", "Meta+F", [this] { showOmnibar(); });
    editMenu->addSeparator();
    addCommand(editMenu, "Cut", "Meta+X", [this] {
        if (auto *field =
                qobject_cast<QLineEdit *>(QApplication::focusWidget()))
            field->cut();
        else if (contentBrowserHasFocus())
            contentBrowser->cutSelection();
        else if (viewportPanel != nullptr)
            viewportPanel->cutSelectedRuntimeObject();
    });
    addCommand(editMenu, "Copy", "Meta+C", [this] {
        if (auto *field =
                qobject_cast<QLineEdit *>(QApplication::focusWidget()))
            field->copy();
        else if (contentBrowserHasFocus())
            contentBrowser->copySelection();
        else if (viewportPanel != nullptr)
            viewportPanel->copySelectedRuntimeObject();
    });
    addCommand(editMenu, "Paste", "Meta+V", [this] {
        if (auto *field =
                qobject_cast<QLineEdit *>(QApplication::focusWidget()))
            field->paste();
        else if (contentBrowserHasFocus())
            contentBrowser->pasteSelection();
        else if (viewportPanel != nullptr)
            viewportPanel->pasteRuntimeObject();
    });
    addCommand(editMenu, "Duplicate", "Meta+D", [this] {
        if (contentBrowserHasFocus())
            contentBrowser->duplicateSelection();
        else if (viewportPanel != nullptr)
            viewportPanel->duplicateSelectedRuntimeObject();
    });
    addCommand(editMenu, "Delete", "Backspace", [this] {
        if (auto *field =
                qobject_cast<QLineEdit *>(QApplication::focusWidget()))
            field->backspace();
        else if (contentBrowserHasFocus())
            contentBrowser->deleteSelection();
        else if (hierarchyPanel != nullptr)
            hierarchyPanel->deleteSelectedObject();
    });
    addCommand(editMenu, "Select All Objects", "Meta+A", [this] {
        if (auto *field =
                qobject_cast<QLineEdit *>(QApplication::focusWidget()))
            field->selectAll();
        else if (contentBrowserHasFocus() && contentBrowser != nullptr)
            contentBrowser->selectAllAssets();
        else if (hierarchyPanel != nullptr)
            hierarchyPanel->selectAllObjects();
    });
    addCommand(editMenu, "Deselect All Objects", QString(), [this] {
        if (hierarchyPanel != nullptr)
            hierarchyPanel->deselectAllObjects();
    });
    editMenu->addSeparator();
    auto *settingsAction = addCommand(editMenu, "Project Settings…", "Meta+,",
                                      [this] { showProjectSettings(); });
    settingsAction->setMenuRole(QAction::PreferencesRole);

    auto *objectMenu = menuBar()->addMenu("Object");
    addCommand(objectMenu, "Create Empty", "Shift+N", [this] {
        if (hierarchyPanel != nullptr)
            hierarchyPanel->createObject("group", "Empty Object");
    });
    addCommand(objectMenu, "Create Camera", "Shift+C", [this] {
        if (hierarchyPanel != nullptr)
            hierarchyPanel->createObject("camera", "Camera");
    });
    addCommand(objectMenu, "Create Light", "Shift+L", [this] {
        if (hierarchyPanel != nullptr)
            hierarchyPanel->createObject("pointLight", "Point Light");
    });
    addCommand(objectMenu, "Add Object…", "Shift+A", [this] {
        if (hierarchyPanel != nullptr)
            hierarchyPanel->showCreationPopup();
    });
    addCommand(objectMenu, "Rename", QString(), [this] {
        if (contentBrowserHasFocus())
            contentBrowser->renameSelection();
        else if (hierarchyPanel != nullptr)
            hierarchyPanel->renameSelectedObject();
    });
    addCommand(objectMenu, "Reparent…", "Shift+R",
               [this] { reparentSelection(); });
    objectMenu->addSeparator();
    addCommand(objectMenu, "Reset Position", "Meta+Alt+G", [this] {
        if (viewportPanel != nullptr)
            viewportPanel->resetSelectedTransform(1);
    });
    addCommand(objectMenu, "Reset Rotation", "Meta+Alt+R", [this] {
        if (viewportPanel != nullptr)
            viewportPanel->resetSelectedTransform(2);
    });
    addCommand(objectMenu, "Reset Scale", "Meta+Alt+S", [this] {
        if (viewportPanel != nullptr)
            viewportPanel->resetSelectedTransform(3);
    });

    auto *viewMenu = menuBar()->addMenu("View");
    addCommand(viewMenu, "Focus Viewport", "Ctrl+\\", [this] {
        activateWorkspace(SceneWorkspace);
        stage->setFocusMode(!stage->focusMode());
    });
    addCommand(viewMenu, "Toggle Scene Panel", "Ctrl+1", [this] {
        setPanelOpen(stage->leftPanel(),
                     !stage->isPanelOpen(stage->leftPanel()));
    });
    addCommand(viewMenu, "Toggle Assets", "Ctrl+2", [this] {
        const bool showing = stage->isPanelOpen(stage->drawer()) &&
                             stage->drawer()->currentPage() == "assets";
        stage->drawer()->setCurrentPage("assets");
        setPanelOpen(stage->drawer(), !showing);
    });
    addCommand(viewMenu, "Toggle Inspector", "Ctrl+3", [this] {
        setPanelOpen(stage->rightPanel(),
                     !stage->isPanelOpen(stage->rightPanel()));
    });
    addCommand(viewMenu, "Toggle Console", "Ctrl+4", [this] {
        const bool showing = stage->isPanelOpen(stage->drawer()) &&
                             stage->drawer()->currentPage() == "console";
        stage->drawer()->setCurrentPage("console");
        setPanelOpen(stage->drawer(), !showing);
    });
    addCommand(viewMenu, "Reset Layout", QString(), [this] { resetLayout(); });
    viewMenu->addSeparator();
    addCommand(viewMenu, "Search Hierarchy", "Meta+Shift+F", [this] {
        activateWorkspace(SceneWorkspace);
        setPanelOpen(stage->leftPanel(), true);
        hierarchyPanel->focusSearch();
    });
    addCommand(viewMenu, "Search Assets", "Meta+Alt+F", [this] {
        activateWorkspace(SceneWorkspace);
        stage->drawer()->setCurrentPage("assets");
        setPanelOpen(stage->drawer(), true);
        contentBrowser->focusSearch();
    });
    viewMenu->addSeparator();
    addCommand(viewMenu, "Toggle Local / World Transform Space", "Shift+T",
               [this] {
                   if (viewportPanel != nullptr)
                       viewportPanel->toggleTransformSpace();
               });
    addCommand(viewMenu, "Toggle Transform Snapping", QString(), [this] {
        if (viewportPanel != nullptr)
            viewportPanel->toggleTransformSnapping();
    });
    addCommand(viewMenu, "Increase Snapping Increment", QString(), [this] {
        if (viewportPanel != nullptr)
            viewportPanel->changeTransformSnapIncrement(2.0f);
    });
    addCommand(viewMenu, "Decrease Snapping Increment", QString(), [this] {
        if (viewportPanel != nullptr)
            viewportPanel->changeTransformSnapIncrement(0.5f);
    });

    auto *runMenu = menuBar()->addMenu("Run");
    addCommand(runMenu, "Play / Pause", "Meta+P", [this] {
        if (viewportPanel == nullptr)
            return;
        viewportPanel->toggleRuntimePlayback();
    });
    addCommand(runMenu, "Stop", "Meta+Shift+L", [this] {
        if (viewportPanel != nullptr)
            viewportPanel->stopRuntimePlayback();
    });
    addCommand(runMenu, "Step One Frame", "Meta+Shift+K", [this] {
        if (viewportPanel != nullptr)
            viewportPanel->stepRuntimeOnce();
    });
    addCommand(runMenu, "Reload Scripts", QString(), [this] {
        if (viewportPanel != nullptr)
            viewportPanel->reloadScripts();
    });
    addCommand(runMenu, "Restart Viewport Runtime", QString(), [this] {
        if (viewportPanel != nullptr)
            viewportPanel->reloadRuntime();
    });
    addCommand(runMenu, "Refresh Asset Database", "Meta+Shift+R", [this] {
        if (contentBrowser != nullptr)
            contentBrowser->refreshAssets();
    });
    addCommand(runMenu, "Take Viewport Screenshot", QString(),
               [this] { takeViewportScreenshot(); });

    auto *toolsMenu = menuBar()->addMenu("Tools");
    addCommand(toolsMenu, "Animation State Machine...", QString(),
               [this] { showAnimationGraphEditor(this); });
    auto *toolsSettings = addCommand(toolsMenu, "Project Settings…", QString(),
                                     [this] { showProjectSettings(); });
    toolsSettings->setMenuRole(QAction::NoRole);
    addCommand(toolsMenu, "Install Atlas Toolchain…", QString(),
               [this] { ToolchainInstaller::install(this); });
    auto *palette = addCommand(toolsMenu, "Search or Run…", "Ctrl+K",
                               [this] { showOmnibar(); });
    palette->setShortcuts(
        {QKeySequence("Ctrl+K"), QKeySequence("Ctrl+Shift+P")});

    windowMenu = menuBar()->addMenu("Window");
    windowMenu->addAction("Minimize", this, &QWidget::showMinimized);
    windowMenu->addAction("Zoom", this, [this] {
        isMaximized() ? showNormal() : showMaximized();
    });
    windowMenu->addSeparator();
    addCommand(windowMenu, "Controller Actions", QString(),
               [this] { showInputActions(); });
    windowMenu->addSeparator();
    const QStringList workspaces{"Scene", "Materials", "Effects", "Interface"};
    for (int index = 0; index < workspaces.size(); ++index) {
        addCommand(windowMenu,
                   QStringLiteral("Open %1").arg(workspaces.at(index)),
                   QStringLiteral("Ctrl+Alt+%1").arg(index + 1),
                   [this, index] { activateWorkspace(index); });
    }

    auto *helpMenu = menuBar()->addMenu("Help");
    auto *aboutAction = helpMenu->addAction("About Atlas Engine", this, [this] {
        QMessageBox::about(
            this, "About Atlas Engine",
            QStringLiteral("Atlas Engine %1\nby Neutral Software")
                .arg(QStringLiteral(ATLAS_VERSION)));
    });
    aboutAction->setIcon(styling::icon(styling::Icon::Info, "#7E929C"));
    aboutAction->setMenuRole(QAction::AboutRole);
}

void EditorWindow::createScene() {
    const QString root = QFileInfo(projectFile).absolutePath();
    QString path = QFileDialog::getSaveFileName(
        this, "Create Atlas Scene", QDir(root).filePath("New Scene.ascene"),
        "Atlas Scene (*.ascene)");
    if (path.isEmpty())
        return;
    if (!path.endsWith(".ascene", Qt::CaseInsensitive))
        path += ".ascene";
    const QString name = QFileInfo(path).completeBaseName();
    const QByteArray contents =
        QJsonDocument(
            QJsonObject{
                {"name", name},
                {"id", name.toLower().replace(' ', '_')},
                {"objects", QJsonArray{}},
                {"lights", QJsonArray{}},
                {"camera", QJsonObject{{"position", QJsonArray{0.0, 1.5, -5.0}},
                                       {"target", QJsonArray{0.0, 0.0, 0.0}},
                                       {"fov", 60.0}}},
                {"targets", QJsonArray{QJsonObject{{"name", "Main Target"},
                                                   {"type", "scene"},
                                                   {"render", true},
                                                   {"display", true}}}}})
            .toJson(QJsonDocument::Indented);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) ||
        file.write(contents) != contents.size() || !file.commit()) {
        QMessageBox::warning(this, "Create Scene",
                             "The scene could not be created.");
        return;
    }
    openSceneFile(path);
}

void EditorWindow::openScene() {
    const QString path = QFileDialog::getOpenFileName(
        this, "Open Atlas Scene", QFileInfo(projectFile).absolutePath(),
        "Atlas Scene (*.ascene)");
    if (!path.isEmpty())
        openSceneFile(path);
}

void EditorWindow::saveSceneAs() {
    if (viewportPanel == nullptr)
        return;
    QString path = QFileDialog::getSaveFileName(
        this, "Save Atlas Scene As", viewportPanel->currentRuntimeScene(),
        "Atlas Scene (*.ascene)");
    if (path.isEmpty())
        return;
    if (!path.endsWith(".ascene", Qt::CaseInsensitive))
        path += ".ascene";
    viewportPanel->saveRuntimeSceneAs(path);
}

void EditorWindow::runProjectCommand(bool buildOnly) {
    const QString settingsDirectory =
        QDir(QFileInfo(projectFile).absolutePath()).filePath(".atlas");
    QDir().mkpath(settingsDirectory);
    QSettings settings(QDir(settingsDirectory).filePath("project-settings.ini"),
                       QSettings::IniFormat);
    const QString settingsKey =
        buildOnly ? "project/buildCommand" : "project/runCommand";
    const QString defaultCommand =
        buildOnly ? "atlas pack --backend " + defaultBuildBackend()
                  : "atlas run project.atlas";
    const QString command =
        settings.value(settingsKey, defaultCommand).toString().trimmed();
    if (command.isEmpty())
        return;
    if (viewportPanel != nullptr)
        viewportPanel->saveRuntimeScene();
    if (!buildOnly) {
        QString error;
        if (!ToolchainInstaller::run({"script", "compile"},
                                     QFileInfo(projectFile).absolutePath(),
                                     &error)) {
            QMessageBox::warning(
                this, "Script Compilation Failed",
                error.isEmpty() ? "Atlas could not compile the project scripts."
                                : error);
            return;
        }
    }
    const QString workingDirectory = QFileInfo(projectFile).absolutePath();
    auto launchEnvironment = QProcessEnvironment::systemEnvironment();
    launchEnvironment.remove("ATLAS_HUD_ENABLED");
    if (!buildOnly && settings.value("project/atlasHud", false).toBool()) {
        launchEnvironment.insert("ATLAS_HUD_ENABLED", "1");
    }
    const bool legacyMetalDefault =
        buildOnly && command == "atlas pack --backend METAL" &&
        defaultBuildBackend() != "METAL";
    if (!settings.contains(settingsKey) || command == defaultCommand ||
        legacyMetalDefault) {
        const QString executable = ToolchainInstaller::executablePath();
        if (executable.isEmpty()) {
            QMessageBox::warning(this,
                                 buildOnly ? "Build Project" : "Run Project",
                                 "Atlas CLI was not found. Install the Atlas "
                                 "toolchain from the Tools menu.");
            return;
        }
#ifdef Q_OS_MACOS
        const QString backend = "METAL";
        const QString runtimeName = "../Frameworks/runtime.dylib";
#elif defined(Q_OS_WIN)
        const QString backend = "VULKAN";
        const QString runtimeName = "runtime.dll";
#else
        const QString backend = "VULKAN";
        const QString runtimeName = "runtime.so";
#endif
        const QStringList arguments =
            buildOnly ? QStringList{"pack", "--backend", backend}
                      : QStringList{"run", QFileInfo(projectFile).absoluteFilePath()};
        const QFileInfo bundledRuntime(
            QDir(QCoreApplication::applicationDirPath()).filePath(runtimeName));
        if (!buildOnly && bundledRuntime.isFile()) {
            launchEnvironment.insert("ATLAS_RUNTIME_LIB",
                                     bundledRuntime.absoluteFilePath());
        }
        if (!buildOnly) {
            const QString logDirectory = QDir(workingDirectory).filePath(".atlas/logs");
            if (!QDir().mkpath(logDirectory)) {
                QMessageBox::warning(this, "Run Project",
                                     "Could not create runtime log directory: " + logDirectory);
                return;
            }
            const QString logPath = QDir(logDirectory).filePath("runtime.log");
#ifdef Q_OS_WIN
            const QString runnerName = "atlasrun.exe";
#else
            const QString runnerName = "atlasrun";
#endif
            const QFileInfo runner(QDir(QCoreApplication::applicationDirPath())
                                       .filePath(runnerName));
            auto *runtimeProcess = new QProcess(this);
            runtimeProcess->setProgram(runner.isExecutable()
                                           ? runner.absoluteFilePath() : executable);
            runtimeProcess->setArguments(runner.isExecutable()
                ? QStringList{QFileInfo(projectFile).absoluteFilePath()} : arguments);
            runtimeProcess->setWorkingDirectory(workingDirectory);
            runtimeProcess->setProcessEnvironment(launchEnvironment);
            runtimeProcess->setProcessChannelMode(QProcess::MergedChannels);
            runtimeProcess->setStandardOutputFile(logPath);
            connect(runtimeProcess, &QProcess::errorOccurred, this,
                    [this, runtimeProcess, logPath](QProcess::ProcessError error) {
                if (error != QProcess::FailedToStart)
                    return;
                if (!closing)
                    QMessageBox::warning(this, "Runtime could not start",
                        runtimeProcess->errorString() + "\nLog: " + logPath);
                runtimeProcess->deleteLater();
            });
            connect(runtimeProcess, &QProcess::finished, this,
                    [this, runtimeProcess, logPath](int code, QProcess::ExitStatus status) {
                runtimeProcess->deleteLater();
                if (closing || (status == QProcess::NormalExit && code == 0))
                    return;
                QFile log(logPath);
                QString details;
                if (log.open(QIODevice::ReadOnly)) {
                    log.seek(std::max<qint64>(0, log.size() - 4096));
                    details = QString::fromUtf8(log.readAll());
                }
                QMessageBox::warning(this, "Project runtime stopped",
                    QString("Exit code: %1 (0x%2)\nLog: %3\n\n%4")
                        .arg(code).arg(static_cast<quint32>(code), 8, 16, QChar('0'))
                        .arg(logPath, details));
            });
            runtimeProcess->start();
            return;
        }
        QProcess process;
        process.setProgram(executable);
        process.setArguments(arguments);
        process.setWorkingDirectory(workingDirectory);
        process.setProcessEnvironment(launchEnvironment);
        if (!process.startDetached()) {
            QMessageBox::warning(this,
                                 buildOnly ? "Build Project" : "Run Project",
                                 process.errorString());
        }
        return;
    }
    QProcess process;
#ifdef Q_OS_WIN
    process.setProgram("cmd.exe");
    process.setArguments({"/C", command});
#else
    process.setProgram("/bin/zsh");
    process.setArguments({"-lc", command});
#endif
    process.setWorkingDirectory(workingDirectory);
    process.setProcessEnvironment(launchEnvironment);
    if (!process.startDetached()) {
        QMessageBox::warning(this,
                             buildOnly ? "Build Project" : "Run Project",
                             process.errorString());
    }
}

void EditorWindow::takeViewportScreenshot() {
    if (viewportPanel == nullptr)
        return;
    const QString path = QFileDialog::getSaveFileName(
        this, "Save Viewport Screenshot",
        QDir(QFileInfo(projectFile).absolutePath())
            .filePath("Atlas Viewport " +
                      QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss") +
                      ".png"),
        "PNG Image (*.png)");
    if (!path.isEmpty())
        viewportPanel->grab().save(path, "PNG");
}

void EditorWindow::refreshScriptWatcher() {
    const QString root = QFileInfo(projectFile).absolutePath();
    static const QStringList ignored{".git",  ".jj",    "node_modules",
                                     "build", "dist",   "target",
                                     ".atlas", ".atlas-script-build"};
    QStringList scripts;
    QStringList directories{root};
    for (qsizetype index = 0;
         index < directories.size() && directories.size() < 512; ++index) {
        const QFileInfoList entries =
            QDir(directories.at(index))
                .entryInfoList(QDir::Files | QDir::Dirs | QDir::NoSymLinks |
                               QDir::NoDotAndDotDot);
        for (const QFileInfo &entry : entries) {
            if (entry.isDir()) {
                if (!ignored.contains(entry.fileName()))
                    directories.append(entry.absoluteFilePath());
            } else if (entry.suffix() == "ts" || entry.suffix() == "js") {
                scripts.append(entry.absoluteFilePath());
            }
        }
    }
    scripts.sort();
    watchedScripts = scripts;
    const QStringList watched =
        scriptWatcher->files() + scriptWatcher->directories();
    QStringList wanted = scripts + directories;
    QStringList stale;
    for (const QString &path : watched) {
        if (!wanted.removeOne(path))
            stale.append(path);
    }
    if (!stale.isEmpty())
        scriptWatcher->removePaths(stale);
    if (!wanted.isEmpty())
        scriptWatcher->addPaths(wanted);
}

QByteArray EditorWindow::scriptDigest() const {
    QCryptographicHash hash(QCryptographicHash::Sha1);
    for (const QString &path : watchedScripts) {
        QFile file(path);
        hash.addData(path.toUtf8());
        if (file.open(QIODevice::ReadOnly))
            hash.addData(&file);
    }
    return hash.result();
}

bool EditorWindow::contentBrowserHasFocus() const {
    QWidget *focused = QApplication::focusWidget();
    return contentBrowser != nullptr && focused != nullptr &&
           (focused == contentBrowser || contentBrowser->isAncestorOf(focused));
}

void EditorWindow::undoActiveEditor() {
    if (auto *field = qobject_cast<QLineEdit *>(QApplication::focusWidget())) {
        field->undo();
    } else if (materialEditorPanel != nullptr &&
               materialEditorPanel->isAncestorOf(QApplication::focusWidget())) {
        materialEditorPanel->undo();
    } else if (graphiteEditorPanel != nullptr &&
               graphiteEditorPanel->isAncestorOf(QApplication::focusWidget())) {
        graphiteEditorPanel->undo();
    } else if (viewportPanel != nullptr) {
        viewportPanel->undo();
    }
}

void EditorWindow::redoActiveEditor() {
    if (auto *field = qobject_cast<QLineEdit *>(QApplication::focusWidget())) {
        field->redo();
    } else if (materialEditorPanel != nullptr &&
               materialEditorPanel->isAncestorOf(QApplication::focusWidget())) {
        materialEditorPanel->redo();
    } else if (graphiteEditorPanel != nullptr &&
               graphiteEditorPanel->isAncestorOf(QApplication::focusWidget())) {
        graphiteEditorPanel->redo();
    } else if (viewportPanel != nullptr) {
        viewportPanel->redo();
    }
}

bool EditorWindow::nativeEvent(const QByteArray &eventType, void *message,
                               qintptr *result) {
    if (titleBar != nullptr &&
        editor::chrome::handleNativeEvent(this, titleBar, eventType, message,
                                          result))
        return true;
    return QMainWindow::nativeEvent(eventType, message, result);
}

bool EditorWindow::eventFilter(QObject *watched, QEvent *event) {
    if (closing)
        return QMainWindow::eventFilter(watched, event);
    switch (event->type()) {
    case QEvent::Polish:
        if (auto *menu = qobject_cast<QMenu *>(watched)) {
            menu->setAttribute(Qt::WA_TranslucentBackground);
            menu->setWindowFlag(Qt::NoDropShadowWindowHint);
        } else if (auto *dialog = qobject_cast<QDialog *>(watched);
                   dialog != nullptr && dialog->isWindow() &&
                   dialog->windowFlags().testFlag(Qt::FramelessWindowHint)) {
            dialog->setAttribute(Qt::WA_TranslucentBackground);
            dialog->setAttribute(Qt::WA_StyledBackground);
        }
        break;
    case QEvent::KeyPress:
    case QEvent::KeyRelease:
    case QEvent::ShortcutOverride:
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    case QEvent::MouseButtonDblClick:
    case QEvent::MouseMove:
    case QEvent::Wheel:
        if (viewportPanel != nullptr &&
            viewportPanel->routeRuntimeInputEvent(event))
            return true;
        break;
    default:
        return QMainWindow::eventFilter(watched, event);
    }
    if (event->type() != QEvent::KeyPress ||
        QApplication::activeWindow() != this)
        return QMainWindow::eventFilter(watched, event);

    auto *key = static_cast<QKeyEvent *>(event);
    if (key->isAutoRepeat())
        return QMainWindow::eventFilter(watched, event);
    if (key->matches(QKeySequence::Undo)) {
        undoActiveEditor();
        return true;
    }
    if (key->matches(QKeySequence::Redo)) {
        redoActiveEditor();
        return true;
    }
    QWidget *focused = QApplication::focusWidget();
    const bool typing = qobject_cast<QLineEdit *>(focused) != nullptr ||
                        qobject_cast<QPlainTextEdit *>(focused) != nullptr ||
                        (focused != nullptr && focused->inherits("QTextEdit"));
    if (typing)
        return QMainWindow::eventFilter(watched, event);
    if (key->key() == Qt::Key_Tab && key->modifiers() == Qt::NoModifier &&
        pages->currentIndex() == 0) {
        hierarchyPanel->focusSelectedObject();
        return true;
    }
    if (key->modifiers() != Qt::ShiftModifier)
        return QMainWindow::eventFilter(watched, event);
    switch (key->key()) {
    case Qt::Key_N:
        hierarchyPanel->createObject("group", "Empty Object");
        return true;
    case Qt::Key_C:
        hierarchyPanel->createObject("camera", "Camera");
        return true;
    case Qt::Key_L:
        hierarchyPanel->createObject("pointLight", "Point Light");
        return true;
    case Qt::Key_A:
        hierarchyPanel->showCreationPopup();
        return true;
    case Qt::Key_T:
        viewportPanel->toggleTransformSpace();
        return true;
    case Qt::Key_R:
        reparentSelection();
        return true;
    default:
        return QMainWindow::eventFilter(watched, event);
    }
}

void EditorWindow::saveLayout() {
    QSettings settings("Neutral Software", "Atlas Engine");
    settings.setValue("window/geometry", saveGeometry());
    settings.setValue("workspace/mode", workspace);
    settings.beginGroup("stage");
    const auto save = [&settings, this](const QString &name,
                                        const FloatingPanel *panel) {
        settings.setValue(name + "/extent", panel->extent());
        if (!stage->focusMode())
            settings.setValue(name + "/open", stage->isPanelOpen(panel));
    };
    save("left", stage->leftPanel());
    save("right", stage->rightPanel());
    save("drawer", stage->drawer());
    settings.setValue("drawer/page", stage->drawer()->currentPage());
    settings.endGroup();
}

void EditorWindow::restoreLayout() {
    restoringLayout = true;
    QSettings settings("Neutral Software", "Atlas Engine");
    const QByteArray geometry = settings.value("window/geometry").toByteArray();
    if (!geometry.isEmpty())
        restoreGeometry(geometry);
    const int mode = settings.value("workspace/mode", 0).toInt();
    settings.beginGroup("stage");
    const auto restore = [&settings, this](const QString &name,
                                           FloatingPanel *panel, bool open) {
        panel->setExtent(
            settings.value(name + "/extent", panel->extent()).toInt());
        stage->setPanelOpen(panel,
                            settings.value(name + "/open", open).toBool());
    };
    restore("left", stage->leftPanel(), true);
    restore("right", stage->rightPanel(), true);
    restore("drawer", stage->drawer(), false);
    stage->drawer()->setCurrentPage(
        settings.value("drawer/page", "assets").toString());
    settings.endGroup();
    activateWorkspace(mode == EffectsWorkspace ? EffectsWorkspace
                                               : SceneWorkspace);
    restoringLayout = false;
}

void EditorWindow::resetLayout() {
    stage->setFocusMode(false);
    stage->leftPanel()->setExtent(236);
    stage->rightPanel()->setExtent(300);
    stage->drawer()->setExtent(224);
    stage->setPanelOpen(stage->leftPanel(), true);
    stage->setPanelOpen(stage->rightPanel(), true);
    stage->setPanelOpen(stage->drawer(), false);
    activateWorkspace(SceneWorkspace);
    scheduleLayoutSave();
}

void EditorWindow::scheduleLayoutSave() {
    if (!restoringLayout && !closing && layoutSaveTimer != nullptr)
        layoutSaveTimer->start();
}

void EditorWindow::updateWindowTitle(bool dirty) {
    const QString name = projectName + (dirty ? "*" : "");
#ifdef ATLAS_RELEASE_BUILD
    setWindowTitle(QStringLiteral("%1 - Atlas Engine %2")
                       .arg(name, QStringLiteral(ATLAS_VERSION)));
#else
    const QString build = QStringLiteral(ATLAS_BUILD_STRING);
    setWindowTitle(
        build.isEmpty()
            ? QStringLiteral("%1 - Atlas Engine (Development)").arg(name)
            : QStringLiteral("%1 - Atlas Engine (Development) + %2")
                  .arg(name, build));
#endif
}

void EditorWindow::showEvent(QShowEvent *event) {
    QMainWindow::showEvent(event);
    if (startupQueued || startupComplete)
        return;
    startupQueued = true;
    emit startupStatusChanged("Restoring editor workspace...");
    QTimer::singleShot(0, this, [this] {
        emit startupStatusChanged("Loading the project runtime...");
        viewportPanel->setRuntimeStartupEnabled(true);
    });
}

void EditorWindow::closeEvent(QCloseEvent *event) {
    if (closing) {
        event->accept();
        return;
    }
    layoutSaveTimer->stop();
    saveLayout();
    materialEditorPanel->flushPendingSave();
    graphiteEditorPanel->flushPendingSave();
    closing = true;
    qApp->removeEventFilter(this);
    for (auto *viewport : findChildren<ViewportPanel *>())
        viewport->shutdownRuntime();
    QMainWindow::closeEvent(event);
    event->accept();
}
