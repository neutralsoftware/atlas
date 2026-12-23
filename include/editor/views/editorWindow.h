/*
 * editorWindow.h
 * As part of the Atlas project
 * Created by Max Van den Eynde in 2026
 * --------------------------------------
 * Description: Main View for the editor's window
 * Copyright (c) 2026 Max Van den Eynde
 */

#ifndef ATLAS_EDITORWINDOW_H
#define ATLAS_EDITORWINDOW_H

#include <QByteArray>
#include <QMainWindow>
#include <QString>
#include <QStringList>

class ContentBrowserPanel;
class FloatingPanel;
class GraphiteEditorPanel;
class HierarchyPanel;
class InputActionsDialog;
class InspectorPanel;
class MaterialEditorPanel;
class Omnibar;
class PostProcessingPanel;
class QEvent;
class QFileSystemWatcher;
class QMenu;
class QPlainTextEdit;
class QShowEvent;
class QStackedWidget;
class QTimer;
class Stage;
class TitleBar;
class ViewportPanel;
class ViewportTools;

class EditorWindow : public QMainWindow {
    Q_OBJECT

  public:
    explicit EditorWindow(const QString &projectFile,
                          QWidget *parent = nullptr);

  signals:
    void startupStatusChanged(const QString &status);
    void startupReady(bool success, const QString &message);

  protected:
    void closeEvent(QCloseEvent *event) override;
    void showEvent(QShowEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    bool nativeEvent(const QByteArray &eventType, void *message,
                     qintptr *result) override;

  private:
    enum Workspace { SceneWorkspace, MaterialWorkspace, EffectsWorkspace,
                     InterfaceWorkspace };

    void setupStage();
    void setupMenus();
    void setupTitleBar();
    void connectViewport();
    void connectPanels();
    void activateWorkspace(int index);
    void updatePanelToggles();
    void setPanelOpen(FloatingPanel *panel, bool open);
    void showConsole();
    void reportError(const QString &message);

    void saveLayout();
    void restoreLayout();
    void resetLayout();
    void scheduleLayoutSave();
    void updateWindowTitle(bool dirty);
    void createScene();
    void openScene();
    void openSceneFile(const QString &path);
    void openAsset(const QString &path);
    void saveSceneAs();
    void saveActiveWork();
    void reparentSelection();
    void showProjectSettings();
    void showInputActions();
    void showExportDialog();
    void showOmnibar();
    void runProjectCommand(bool buildOnly);
    void takeViewportScreenshot();
    void refreshScriptWatcher();
    QByteArray scriptDigest() const;
    bool contentBrowserHasFocus() const;
    void undoActiveEditor();
    void redoActiveEditor();

    ViewportPanel *viewportPanel = nullptr;
    InspectorPanel *inspectorPanel = nullptr;
    MaterialEditorPanel *materialEditorPanel = nullptr;
    GraphiteEditorPanel *graphiteEditorPanel = nullptr;
    PostProcessingPanel *postProcessingPanel = nullptr;
    HierarchyPanel *hierarchyPanel = nullptr;
    ContentBrowserPanel *contentBrowser = nullptr;
    ViewportTools *viewportTools = nullptr;
    Stage *stage = nullptr;
    TitleBar *titleBar = nullptr;
    Omnibar *omnibar = nullptr;
    QStackedWidget *pages = nullptr;
    QMenu *windowMenu = nullptr;
    QTimer *layoutSaveTimer = nullptr;
    QTimer *previewTimer = nullptr;
    QTimer *scriptTimer = nullptr;
    QFileSystemWatcher *scriptWatcher = nullptr;
    QPlainTextEdit *console = nullptr;
    InputActionsDialog *inputActionsDialog = nullptr;
    QString projectFile;
    QString projectName;
    QStringList watchedScripts;
    QByteArray loadedScriptDigest;
    int workspace = SceneWorkspace;
    int issueCount = 0;
    bool inspectorHasTarget = false;
    bool focusBeforePlay = false;
    bool closing = false;
    bool restoringLayout = false;
    bool startupQueued = false;
    bool startupComplete = false;
    bool workspaceChangesPending = false;
};

#endif // ATLAS_EDITORWINDOW_H
