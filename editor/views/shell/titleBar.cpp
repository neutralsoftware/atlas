#include "editor/views/shell/titleBar.h"

#include "editor/core/windowChrome.h"
#include "editor/styling/icons.h"
#include "editor/styling/palette.h"
#include "editor/styling/workbench.h"
#include "editor/views/viewport.h"

#include <QAbstractButton>
#include <QButtonGroup>
#include <QEvent>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QSignalBlocker>
#include <QToolButton>
#include <algorithm>

namespace {

constexpr int BarHeight = 40;

class WindowButton : public QAbstractButton {
  public:
    enum class Kind { Minimize, Maximize, Close };

    WindowButton(Kind kind, QWidget *window, QWidget *parent)
        : QAbstractButton(parent), kind(kind), target(window) {
        setFixedSize(44, BarHeight);
        setFocusPolicy(Qt::NoFocus);
        setAttribute(Qt::WA_Hover);
        const QString name = kind == Kind::Minimize   ? tr("Minimize")
                             : kind == Kind::Maximize ? tr("Maximize")
                                                      : tr("Close");
        setAccessibleName(name);
        setToolTip(name);
    }

  protected:
    void paintEvent(QPaintEvent *) override {
        using namespace styling::palette;
        QPainter painter(this);
        const bool hover = underMouse();
        if (hover)
            painter.fillRect(rect(), kind == Kind::Close ? QColor("#D6455B")
                                                         : QColor(Hover));
        painter.setPen(
            QPen(QColor(hover ? Text : Muted), 1.0, Qt::SolidLine));
        const QPoint center = rect().center();
        const QRect glyph(center.x() - 4, center.y() - 4, 9, 9);
        switch (kind) {
        case Kind::Minimize:
            painter.drawLine(glyph.left(), center.y(), glyph.right(),
                             center.y());
            break;
        case Kind::Maximize:
            if (target->isMaximized()) {
                painter.drawRect(glyph.adjusted(0, 2, -3, -1));
                painter.drawPolyline(QPolygon(
                    {QPoint(glyph.left() + 3, glyph.top() + 2),
                     QPoint(glyph.left() + 3, glyph.top()),
                     QPoint(glyph.right(), glyph.top()),
                     QPoint(glyph.right(), glyph.bottom() - 3),
                     QPoint(glyph.right() - 2, glyph.bottom() - 3)}));
            } else {
                painter.drawRect(glyph.adjusted(0, 0, -1, -1));
            }
            break;
        case Kind::Close:
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(QPen(QColor(hover ? 0xFFFFFFFF : Muted), 1.1));
            painter.drawLine(QPointF(glyph.left(), glyph.top()),
                             QPointF(glyph.right() + 1, glyph.bottom() + 1));
            painter.drawLine(QPointF(glyph.right() + 1, glyph.top()),
                             QPointF(glyph.left(), glyph.bottom() + 1));
            break;
        }
    }

  private:
    Kind kind;
    QWidget *target;
};

QWidget *cluster(QWidget *parent, int spacing) {
    auto *widget = new QWidget(parent);
    widget->setProperty("windowDrag", true);
    auto *layout = new QHBoxLayout(widget);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(spacing);
    return widget;
}

QToolButton *iconButton(QWidget *parent, styling::Icon icon,
                        const QString &toolTip) {
    auto *button = new styling::ToolButton(parent);
    button->setIcon(styling::icon(icon));
    button->setToolTip(toolTip);
    button->setFocusPolicy(Qt::TabFocus);
    return button;
}

QWidget *divider(QWidget *parent) {
    auto *line = new QWidget(parent);
    line->setFixedSize(1, 16);
    line->setProperty("windowDrag", true);
    line->setAutoFillBackground(true);
    line->setStyleSheet(
        QStringLiteral("background:%1")
            .arg(QColor(styling::palette::Border).name()));
    return line;
}

}

WindowButtons::WindowButtons(QWidget *window, QWidget *parent)
    : QWidget(parent) {
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(4, 0, 0, 0);
    layout->setSpacing(0);
    auto *minimize =
        new WindowButton(WindowButton::Kind::Minimize, window, this);
    auto *maximize =
        new WindowButton(WindowButton::Kind::Maximize, window, this);
    auto *close = new WindowButton(WindowButton::Kind::Close, window, this);
    for (QWidget *button : {static_cast<QWidget *>(minimize),
                            static_cast<QWidget *>(maximize),
                            static_cast<QWidget *>(close)})
        layout->addWidget(button);
    connect(minimize, &QAbstractButton::clicked, window,
            &QWidget::showMinimized);
    connect(maximize, &QAbstractButton::clicked, window, [window] {
        window->isMaximized() ? window->showNormal() : window->showMaximized();
    });
    connect(close, &QAbstractButton::clicked, window, &QWidget::close);
}

SceneTabs::SceneTabs(ViewportPanel *viewport, QWidget *parent)
    : QTabBar(parent), viewport(viewport) {
    setObjectName("sceneTabs");
    setDocumentMode(true);
    setDrawBase(false);
    setExpanding(false);
    setMovable(true);
    setTabsClosable(true);
    setElideMode(Qt::ElideMiddle);
    setUsesScrollButtons(false);
    setFocusPolicy(Qt::NoFocus);
    connect(this, &QTabBar::tabMoved, this,
            [this](int from, int to) { paths.move(from, to); });
    connect(this, &QTabBar::tabBarClicked, this, [this](int index) {
        if (index < 0 || index >= paths.size())
            return;
        if (paths.at(index) !=
            QFileInfo(this->viewport->currentRuntimeScene()).absoluteFilePath())
            this->viewport->openRuntimeScene(paths.at(index));
    });
    connect(this, &QTabBar::tabCloseRequested, this, &SceneTabs::closeScene);
    connect(viewport, &ViewportPanel::sceneOpened, this,
            &SceneTabs::openScene);
}

void SceneTabs::openScene(const QString &path) {
    const QString absolute = QFileInfo(path).absoluteFilePath();
    if (path.trimmed().isEmpty() || !QFileInfo(absolute).isFile())
        return;
    const QSignalBlocker blocker(this);
    int index = static_cast<int>(paths.indexOf(absolute));
    if (index < 0) {
        paths.append(absolute);
        index = addTab(QFileInfo(absolute).completeBaseName());
        setTabToolTip(index, absolute);
    }
    setCurrentIndex(index);
    setTabsClosable(count() > 1);
    updateGeometry();
}

void SceneTabs::closeCurrentScene() { closeScene(currentIndex()); }

void SceneTabs::closeScene(int index) {
    if (index < 0 || index >= paths.size() || paths.size() < 2)
        return;
    const bool wasCurrent = index == currentIndex();
    {
        const QSignalBlocker blocker(this);
        paths.removeAt(index);
        removeTab(index);
        setTabsClosable(count() > 1);
    }
    updateGeometry();
    if (wasCurrent) {
        const int next = std::min(index, static_cast<int>(paths.size()) - 1);
        viewport->openRuntimeScene(paths.at(next));
    }
}

TitleBar::TitleBar(ViewportPanel *viewport, QWidget *window, QWidget *parent)
    : QWidget(parent), viewport(viewport) {
    setObjectName("editorTitleBar");
    setAttribute(Qt::WA_StyledBackground);
    setFixedHeight(BarHeight);

    leading = cluster(this, 2);
    auto *leadingLayout = qobject_cast<QHBoxLayout *>(leading->layout());
    menuButton = new styling::ToolButton(leading);
    menuButton->setProperty("preserveIconColor", true);
    menuButton->setIcon(QIcon(styling::brandMark(QSize(18, 18))));
    menuButton->setIconSize(QSize(18, 18));
    menuButton->setFixedSize(32, 28);
    menuButton->setPopupMode(QToolButton::InstantPopup);
    menuButton->setToolTip(tr("Atlas menu"));
    projectButton = new styling::ToolButton(leading);
    projectButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
    projectButton->setPopupMode(QToolButton::InstantPopup);
    projectButton->setMaximumWidth(180);
    tabs = new SceneTabs(viewport, leading);
    leadingLayout->addWidget(menuButton);
    leadingLayout->addWidget(projectButton);
    leadingLayout->addWidget(divider(leading));
    leadingLayout->addSpacing(4);
    leadingLayout->addWidget(tabs);

    transport = cluster(this, 2);
    auto *transportLayout = qobject_cast<QHBoxLayout *>(transport->layout());
    playButton = iconButton(transport, styling::Icon::Play, tr("Play"));
    stepButton = iconButton(transport, styling::Icon::SkipForward,
                            tr("Step one frame"));
    stopButton = iconButton(transport, styling::Icon::Stop,
                            tr("Stop and restore the scene"));
    reloadButton = iconButton(transport, styling::Icon::ArrowClockwise,
                              tr("Scripts changed. Reload the scene."));
    reloadButton->setText(tr("Reload scripts"));
    reloadButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    reloadButton->setProperty("tone", QColor(styling::palette::Caution));
    playButton->setFixedWidth(40);
    for (QToolButton *button : {playButton, stepButton, stopButton})
        button->setFocusPolicy(Qt::NoFocus);
    transportLayout->addWidget(playButton);
    transportLayout->addWidget(stepButton);
    transportLayout->addWidget(stopButton);
    transportLayout->addWidget(reloadButton);
    connect(playButton, &QToolButton::clicked, this, &TitleBar::playRequested);
    connect(stepButton, &QToolButton::clicked, this, &TitleBar::stepRequested);
    connect(stopButton, &QToolButton::clicked, this, &TitleBar::stopRequested);
    connect(reloadButton, &QToolButton::clicked, this,
            &TitleBar::reloadRequested);

    trailing = cluster(this, 2);
    auto *trailingLayout = qobject_cast<QHBoxLayout *>(trailing->layout());
    searchButton = iconButton(trailing, styling::Icon::MagnifyingGlass,
                              tr("Search or run a command"));
    searchButton->setText(tr("Search or run…"));
    searchButton->setProperty("searchField", true);
    searchButton->setProperty(
        "shortcutHint",
        QKeySequence("Ctrl+K").toString(QKeySequence::NativeText));
    connect(searchButton, &QToolButton::clicked, this,
            &TitleBar::searchRequested);
    trailingLayout->addWidget(searchButton);
    trailingLayout->addSpacing(6);

    workspaces = new QButtonGroup(this);
    workspaces->setExclusive(true);
    const QList<std::tuple<styling::Icon, QString>> modes{
        {styling::Icon::CubeFocus, tr("Scene")},
        {styling::Icon::Material, tr("Materials")},
        {styling::Icon::Sparkle, tr("Effects")},
        {styling::Icon::Layout, tr("Interface")}};
    for (int index = 0; index < modes.size(); ++index) {
        const auto &[icon, name] = modes.at(index);
        auto *button = iconButton(trailing, icon, name);
        button->setText(name);
        button->setCheckable(true);
        button->setChecked(index == 0);
        workspaces->addButton(button, index);
        trailingLayout->addWidget(button);
    }
    connect(workspaces, &QButtonGroup::idClicked, this,
            &TitleBar::workspaceRequested);
    trailingLayout->addSpacing(4);
    trailingLayout->addWidget(divider(trailing));
    trailingLayout->addSpacing(4);

    const QList<std::tuple<Panel, styling::Icon, QString>> toggles{
        {ScenePanel, styling::Icon::Sidebar, tr("Scene panel")},
        {AssetsPanel, styling::Icon::PanelBottom, tr("Assets")},
        {InspectorPanel, styling::Icon::PanelRight, tr("Inspector")}};
    for (const auto &[panel, icon, name] : toggles) {
        auto *button = iconButton(trailing, icon, name);
        button->setCheckable(true);
        trailingLayout->addWidget(button);
        panelButtons.append(button);
        connect(button, &QToolButton::clicked, this,
                [this, panel = panel](bool checked) {
                    emit panelToggled(panel, checked);
                });
    }

    if (editor::chrome::available())
        windowButtons = new WindowButtons(window, this);

    connect(viewport, &ViewportPanel::runtimeAvailabilityChanged, this,
            [this](bool available) {
                runtimeAvailable = available;
                updatePlayback();
            });
    connect(viewport, &ViewportPanel::playbackStateChanged, this,
            [this](int state) {
                playbackState = state;
                updatePlayback();
            });
    for (QWidget *widget : {leading, transport, trailing})
        widget->installEventFilter(this);
    updatePlayback();
}

void TitleBar::setMainMenu(QMenu *menu) { menuButton->setMenu(menu); }

void TitleBar::setProject(const QString &name, QMenu *menu) {
    projectButton->setText(name);
    projectButton->setToolTip(name);
    projectButton->setMenu(menu);
}

void TitleBar::setWorkspace(int index) {
    if (auto *button = workspaces->button(index))
        button->setChecked(true);
}

void TitleBar::setPanelOpen(Panel panel, bool open) {
    if (panel >= 0 && panel < panelButtons.size())
        panelButtons.at(panel)->setChecked(open);
}

void TitleBar::setPanelTogglesVisible(bool visible) {
    for (QToolButton *button : panelButtons)
        button->setEnabled(visible);
}

void TitleBar::setScriptsChanged(bool changed) {
    scriptsChanged = changed;
    updatePlayback();
}

void TitleBar::updatePlayback() {
    const bool playing = playbackState == 1;
    playButton->setIcon(
        styling::icon(playing ? styling::Icon::Pause : styling::Icon::Play));
    playButton->setProperty("tone",
                            QColor(playing ? styling::palette::Caution
                                           : styling::palette::Positive));
    const QString shortcut =
        QKeySequence("Ctrl+P").toString(QKeySequence::NativeText);
    playButton->setToolTip((playing               ? tr("Pause · %1")
                            : playbackState == 2 ? tr("Resume · %1")
                                                 : tr("Play · %1"))
                               .arg(shortcut));
    playButton->setAccessibleName(playing ? tr("Pause") : tr("Play"));
    playButton->setEnabled(runtimeAvailable);
    stepButton->setVisible(playbackState != 0);
    stopButton->setVisible(playbackState != 0);
    stopButton->setProperty("tone", QColor(styling::palette::Danger));
    reloadButton->setVisible(scriptsChanged && playbackState == 0);
    playButton->update();
    arrange();
}

void TitleBar::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    arrange();
}

bool TitleBar::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() == QEvent::LayoutRequest)
        arrange();
    return QWidget::eventFilter(watched, event);
}

void TitleBar::mouseDoubleClickEvent(QMouseEvent *event) {
    if (windowButtons != nullptr && event->button() == Qt::LeftButton) {
        QWidget *top = window();
        top->isMaximized() ? top->showNormal() : top->showMaximized();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}

void TitleBar::arrange() {
    int right = width() - (windowButtons == nullptr ? 6 : 0);
    if (windowButtons != nullptr) {
        const int buttonsWidth = windowButtons->sizeHint().width();
        right -= buttonsWidth;
        windowButtons->setGeometry(right, 0, buttonsWidth, height());
    }
    const bool compact = width() < 1240;
    searchButton->setToolButtonStyle(compact ? Qt::ToolButtonIconOnly
                                             : Qt::ToolButtonTextBesideIcon);
    searchButton->setFixedWidth(compact ? 28
                                        : std::clamp(width() / 8, 170, 260));
    const int trailingWidth = trailing->sizeHint().width();
    right -= trailingWidth;
    trailing->setGeometry(right, 0, trailingWidth, height());

    const int transportWidth = transport->sizeHint().width();
    const int centred = (width() - transportWidth) / 2;
    const int transportX = std::min(centred, right - transportWidth - 12);
    transport->setGeometry(transportX, 0, transportWidth, height());
    leading->setGeometry(
        6, 0,
        std::min(leading->sizeHint().width(), std::max(80, transportX - 18)),
        height());
}
