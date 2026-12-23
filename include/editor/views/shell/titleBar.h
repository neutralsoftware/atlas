#ifndef ATLAS_EDITOR_TITLE_BAR_H
#define ATLAS_EDITOR_TITLE_BAR_H

#include <QStringList>
#include <QTabBar>
#include <QWidget>

class QButtonGroup;
class QMenu;
class QToolButton;
class ViewportPanel;

class WindowButtons : public QWidget {
    Q_OBJECT

  public:
    explicit WindowButtons(QWidget *window, QWidget *parent = nullptr);
};

class SceneTabs : public QTabBar {
    Q_OBJECT

  public:
    explicit SceneTabs(ViewportPanel *viewport, QWidget *parent = nullptr);
    void openScene(const QString &path);
    void closeScene(int index);
    void closeCurrentScene();

  private:
    ViewportPanel *viewport = nullptr;
    QStringList paths;
};

class TitleBar : public QWidget {
    Q_OBJECT

  public:
    enum Panel { ScenePanel, AssetsPanel, InspectorPanel };

    TitleBar(ViewportPanel *viewport, QWidget *window,
             QWidget *parent = nullptr);
    void setMainMenu(QMenu *menu);
    void setProject(const QString &name, QMenu *menu);
    void setWorkspace(int index);
    void setPanelOpen(Panel panel, bool open);
    void setPanelTogglesVisible(bool visible);
    void setScriptsChanged(bool changed);
    SceneTabs *sceneTabs() const { return tabs; }

  signals:
    void searchRequested();
    void workspaceRequested(int index);
    void panelToggled(TitleBar::Panel panel, bool open);
    void playRequested();
    void stopRequested();
    void stepRequested();
    void reloadRequested();

  protected:
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;

  private:
    void updatePlayback();
    void arrange();

    ViewportPanel *viewport = nullptr;
    QWidget *leading = nullptr;
    QWidget *transport = nullptr;
    QWidget *trailing = nullptr;
    WindowButtons *windowButtons = nullptr;
    SceneTabs *tabs = nullptr;
    QToolButton *menuButton = nullptr;
    QToolButton *projectButton = nullptr;
    QToolButton *playButton = nullptr;
    QToolButton *stepButton = nullptr;
    QToolButton *stopButton = nullptr;
    QToolButton *reloadButton = nullptr;
    QToolButton *searchButton = nullptr;
    QButtonGroup *workspaces = nullptr;
    QList<QToolButton *> panelButtons;
    bool runtimeAvailable = false;
    bool scriptsChanged = false;
    int playbackState = 0;
};

#endif
