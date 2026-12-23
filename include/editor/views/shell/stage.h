#ifndef ATLAS_EDITOR_STAGE_H
#define ATLAS_EDITOR_STAGE_H

#include <QFrame>
#include <QList>
#include <QString>
#include <QWidget>
#include <functional>

class QButtonGroup;
class QHBoxLayout;
class QLabel;
class QStackedWidget;
class QTimer;
class QToolButton;
class ViewportPanel;

class Overlay : public QFrame {
    Q_OBJECT

  public:
    explicit Overlay(QWidget *parent = nullptr);
    void setCornerRadius(int radius);

  protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;

  private:
    void updateShape();

    int cornerRadius = 0;
};

class FloatingPanel : public Overlay {
    Q_OBJECT

  public:
    enum class Grip { Left, Right, Top };

    FloatingPanel(Grip grip, int extent, int minimumExtent, int maximumExtent,
                  QWidget *parent = nullptr);
    void addPage(const QString &id, const QString &title, QWidget *page,
                 QWidget *actions = nullptr);
    void setCurrentPage(const QString &id);
    QString currentPage() const;
    void setPageTitle(const QString &id, const QString &title);
    int extent() const { return panelExtent; }
    void setExtent(int extent);
    void setContentHeight(std::function<int()> provider);
    int preferredHeight() const;

  signals:
    void extentChanged();
    void extentCommitted();
    void pageChanged(const QString &id);
    void collapseRequested();

  protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

  private:
    struct Page {
        QString id;
        QToolButton *tab = nullptr;
        QWidget *actions = nullptr;
    };

    bool overGrip(const QPoint &position) const;

    Grip grip;
    int panelExtent;
    int minimumExtent;
    int maximumExtent;
    bool dragging = false;
    int dragOrigin = 0;
    int dragExtent = 0;
    QWidget *header = nullptr;
    QHBoxLayout *tabLayout = nullptr;
    QHBoxLayout *actionLayout = nullptr;
    QStackedWidget *stack = nullptr;
    QButtonGroup *tabs = nullptr;
    QList<Page> pages;
    std::function<int()> contentHeight;
};

class Stage : public QWidget {
    Q_OBJECT

  public:
    explicit Stage(ViewportPanel *viewport, qreal cameraAspect,
                   QWidget *parent = nullptr);

    FloatingPanel *leftPanel() const { return left; }
    FloatingPanel *rightPanel() const { return right; }
    FloatingPanel *drawer() const { return bottom; }

    void setToolBar(Overlay *bar);
    void setContextBar(Overlay *bar);
    void setPanelOpen(FloatingPanel *panel, bool open);
    bool isPanelOpen(const FloatingPanel *panel) const;
    void setPanelAvailable(FloatingPanel *panel, bool available);
    void setFocusMode(bool enabled);
    bool focusMode() const { return focused; }
    void setCameraView(bool enabled);
    void setNotice(const QString &text);
    void scheduleLayout();
    void raiseOverlays();

  signals:
    void panelsChanged();
    void layoutEdited();

  protected:
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

  private:
    struct PanelState {
        FloatingPanel *panel = nullptr;
        bool open = true;
        bool available = true;
    };

    PanelState *stateFor(const FloatingPanel *panel);
    const PanelState *stateFor(const FloatingPanel *panel) const;
    bool shown(const FloatingPanel *panel) const;
    void layoutViewport();
    void layoutOverlays();

    ViewportPanel *viewport = nullptr;
    FloatingPanel *left = nullptr;
    FloatingPanel *right = nullptr;
    FloatingPanel *bottom = nullptr;
    Overlay *toolBar = nullptr;
    Overlay *contextBar = nullptr;
    Overlay *notice = nullptr;
    QLabel *noticeLabel = nullptr;
    QTimer *layoutTimer = nullptr;
    QList<PanelState> panels;
    qreal cameraAspect = 16.0 / 9.0;
    bool cameraView = false;
    bool focused = false;
};

#endif
