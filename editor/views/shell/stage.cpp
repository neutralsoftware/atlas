#include "editor/views/shell/stage.h"

#include "editor/styling/icons.h"
#include "editor/styling/palette.h"
#include "editor/styling/workbench.h"
#include "editor/views/viewport.h"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include "editor/core/windowChrome.h"
#include <QPainterPath>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>

namespace {
constexpr int GripSize = 6;
constexpr int HeaderHeight = 32;
}

Overlay::Overlay(QWidget *parent)
    : QFrame(parent), cornerRadius(styling::palette::Radius) {
    setAttribute(Qt::WA_DontCreateNativeAncestors);
    setAttribute(Qt::WA_NativeWindow);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_NoMousePropagation);
    setFocusPolicy(Qt::ClickFocus);
}

void Overlay::setCornerRadius(int radius) {
    if (cornerRadius == radius)
        return;
    cornerRadius = radius;
    updateShape();
}

void Overlay::paintEvent(QPaintEvent *) {
    using namespace styling::palette;
    QPainter painter(this);
    painter.fillRect(rect(), QColor(BorderStrong));
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(Surface));
    painter.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1),
                            cornerRadius - 1, cornerRadius - 1);
}

void Overlay::showEvent(QShowEvent *event) {
    QFrame::showEvent(event);
    editor::chrome::seeThrough(this, 204);
}

void Overlay::resizeEvent(QResizeEvent *event) {
    QFrame::resizeEvent(event);
    updateShape();
}

void Overlay::updateShape() {
    if (width() < 1 || height() < 1)
        return;
    QPainterPath path;
    path.addRoundedRect(QRectF(rect()), cornerRadius, cornerRadius);
    setMask(QRegion(path.toFillPolygon().toPolygon()));
}

FloatingPanel::FloatingPanel(Grip grip, int extent, int minimumExtent,
                             int maximumExtent, QWidget *parent)
    : Overlay(parent), grip(grip), panelExtent(extent),
      minimumExtent(minimumExtent), maximumExtent(maximumExtent) {
    setMouseTracking(true);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(1, 1, 1, 1);
    layout->setSpacing(0);

    header = new QWidget(this);
    header->setFixedHeight(HeaderHeight);
    header->setMouseTracking(true);
    header->setAttribute(Qt::WA_TransparentForMouseEvents, false);
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(6, 4, 4, 0);
    headerLayout->setSpacing(2);
    tabLayout = new QHBoxLayout();
    tabLayout->setSpacing(2);
    headerLayout->addLayout(tabLayout);
    headerLayout->addStretch(1);
    actionLayout = new QHBoxLayout();
    actionLayout->setSpacing(0);
    headerLayout->addLayout(actionLayout);
    auto *collapse = new styling::ToolButton(header);
    collapse->setFixedSize(24, 24);
    collapse->setIcon(styling::icon(
        grip == Grip::Right  ? styling::Icon::CaretLeft
        : grip == Grip::Left ? styling::Icon::CaretRight
                             : styling::Icon::CaretDown));
    collapse->setToolTip(tr("Hide panel"));
    connect(collapse, &QToolButton::clicked, this,
            &FloatingPanel::collapseRequested);
    headerLayout->addWidget(collapse);
    layout->addWidget(header);

    stack = new QStackedWidget(this);
    layout->addWidget(stack, 1);
    tabs = new QButtonGroup(this);
    tabs->setExclusive(true);
}

void FloatingPanel::addPage(const QString &id, const QString &title,
                            QWidget *page, QWidget *actions) {
    auto *tab = new QToolButton(header);
    tab->setObjectName("floatingPanelTab");
    tab->setText(title);
    tab->setCheckable(true);
    tab->setCursor(Qt::PointingHandCursor);
    tab->setFocusPolicy(Qt::NoFocus);
    tabs->addButton(tab, static_cast<int>(pages.size()));
    tabLayout->addWidget(tab);
    if (actions != nullptr) {
        actionLayout->addWidget(actions);
        actions->setVisible(pages.isEmpty());
    }
    pages.append({id, tab, actions});
    stack->addWidget(page);
    connect(tab, &QToolButton::clicked, this, [this, id] {
        setCurrentPage(id);
        emit extentCommitted();
    });
    if (pages.size() == 1)
        tab->setChecked(true);
}

void FloatingPanel::setCurrentPage(const QString &id) {
    for (int index = 0; index < pages.size(); ++index) {
        const Page &page = pages.at(index);
        const bool current = page.id == id;
        if (page.actions != nullptr)
            page.actions->setVisible(current);
        if (current) {
            page.tab->setChecked(true);
            const bool changed = stack->currentIndex() != index;
            stack->setCurrentIndex(index);
            if (changed)
                emit pageChanged(id);
        }
    }
}

QString FloatingPanel::currentPage() const {
    const int index = stack->currentIndex();
    return index >= 0 && index < pages.size() ? pages.at(index).id : QString();
}

void FloatingPanel::setPageTitle(const QString &id, const QString &title) {
    for (const Page &page : pages) {
        if (page.id == id)
            page.tab->setText(title);
    }
}

void FloatingPanel::setExtent(int extent) {
    const int next = std::clamp(extent, minimumExtent, maximumExtent);
    if (next == panelExtent)
        return;
    panelExtent = next;
    emit extentChanged();
}

void FloatingPanel::setContentHeight(std::function<int()> provider) {
    contentHeight = std::move(provider);
}

int FloatingPanel::preferredHeight() const {
    return contentHeight ? HeaderHeight + 2 + contentHeight() : QWIDGETSIZE_MAX;
}

bool FloatingPanel::overGrip(const QPoint &position) const {
    switch (grip) {
    case Grip::Left:
        return position.x() < GripSize;
    case Grip::Right:
        return position.x() >= width() - GripSize;
    case Grip::Top:
        return position.y() < GripSize;
    }
    return false;
}

void FloatingPanel::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton &&
        overGrip(event->position().toPoint())) {
        dragging = true;
        const QPoint global = event->globalPosition().toPoint();
        dragOrigin = grip == Grip::Top ? global.y() : global.x();
        dragExtent = panelExtent;
        event->accept();
        return;
    }
    Overlay::mousePressEvent(event);
}

void FloatingPanel::mouseMoveEvent(QMouseEvent *event) {
    if (dragging) {
        const QPoint global = event->globalPosition().toPoint();
        const int delta =
            (grip == Grip::Top ? global.y() : global.x()) - dragOrigin;
        setExtent(dragExtent + (grip == Grip::Right ? delta : -delta));
        return;
    }
    if (overGrip(event->position().toPoint()))
        setCursor(grip == Grip::Top ? Qt::SizeVerCursor : Qt::SizeHorCursor);
    else
        unsetCursor();
    Overlay::mouseMoveEvent(event);
}

void FloatingPanel::mouseReleaseEvent(QMouseEvent *event) {
    if (dragging && event->button() == Qt::LeftButton) {
        dragging = false;
        emit extentCommitted();
        return;
    }
    Overlay::mouseReleaseEvent(event);
}

void FloatingPanel::leaveEvent(QEvent *event) {
    if (!dragging)
        unsetCursor();
    Overlay::leaveEvent(event);
}

Stage::Stage(ViewportPanel *viewport, qreal cameraAspect, QWidget *parent)
    : QWidget(parent), viewport(viewport), cameraAspect(cameraAspect) {
    setAutoFillBackground(true);
    QPalette background = palette();
    background.setColor(QPalette::Window, QColor(styling::palette::Canvas));
    setPalette(background);
    viewport->setParent(this);

    left = new FloatingPanel(FloatingPanel::Grip::Right, 236, 190, 460, this);
    right = new FloatingPanel(FloatingPanel::Grip::Left, 300, 260, 560, this);
    bottom = new FloatingPanel(FloatingPanel::Grip::Top, 224, 140, 560, this);
    panels = {{left, true, true}, {right, true, true}, {bottom, false, true}};
    for (const PanelState &state : panels) {
        connect(state.panel, &FloatingPanel::extentChanged, this,
                &Stage::layoutOverlays);
        connect(state.panel, &FloatingPanel::extentCommitted, this,
                &Stage::layoutEdited);
        connect(state.panel, &FloatingPanel::pageChanged, this,
                &Stage::scheduleLayout);
        connect(state.panel, &FloatingPanel::collapseRequested, this,
                [this, panel = state.panel] {
                    setPanelOpen(panel, false);
                    emit layoutEdited();
                });
    }

    notice = new Overlay(this);
    auto *noticeLayout = new QHBoxLayout(notice);
    noticeLayout->setContentsMargins(4, 0, 4, 0);
    noticeLabel = new QLabel(notice);
    noticeLabel->setObjectName("stageNotice");
    noticeLayout->addWidget(noticeLabel);
    notice->hide();

    layoutTimer = new QTimer(this);
    layoutTimer->setSingleShot(true);
    layoutTimer->setInterval(0);
    connect(layoutTimer, &QTimer::timeout, this, &Stage::layoutOverlays);
}

void Stage::setToolBar(Overlay *bar) {
    toolBar = bar;
    toolBar->setParent(this);
    toolBar->installEventFilter(this);
    toolBar->show();
    scheduleLayout();
}

void Stage::setContextBar(Overlay *bar) {
    contextBar = bar;
    contextBar->setParent(this);
    contextBar->installEventFilter(this);
    contextBar->hide();
    scheduleLayout();
}

Stage::PanelState *Stage::stateFor(const FloatingPanel *panel) {
    for (PanelState &state : panels) {
        if (state.panel == panel)
            return &state;
    }
    return nullptr;
}

const Stage::PanelState *Stage::stateFor(const FloatingPanel *panel) const {
    for (const PanelState &state : panels) {
        if (state.panel == panel)
            return &state;
    }
    return nullptr;
}

void Stage::setPanelOpen(FloatingPanel *panel, bool open) {
    PanelState *state = stateFor(panel);
    if (state == nullptr)
        return;
    if (open)
        focused = false;
    state->open = open;
    layoutOverlays();
    emit panelsChanged();
}

bool Stage::isPanelOpen(const FloatingPanel *panel) const {
    const PanelState *state = stateFor(panel);
    return state != nullptr && state->open && !focused;
}

void Stage::setPanelAvailable(FloatingPanel *panel, bool available) {
    PanelState *state = stateFor(panel);
    if (state == nullptr || state->available == available)
        return;
    state->available = available;
    scheduleLayout();
}

void Stage::setFocusMode(bool enabled) {
    if (focused == enabled)
        return;
    focused = enabled;
    layoutOverlays();
    emit panelsChanged();
}

bool Stage::shown(const FloatingPanel *panel) const {
    const PanelState *state = stateFor(panel);
    return state != nullptr && state->open && state->available && !focused;
}

void Stage::setCameraView(bool enabled) {
    cameraView = enabled;
    layoutViewport();
}

void Stage::setNotice(const QString &text) {
    if (noticeLabel->text() == text && notice->isVisible() != text.isEmpty())
        return;
    noticeLabel->setText(text);
    notice->setVisible(!text.isEmpty());
    layoutOverlays();
}

void Stage::scheduleLayout() {
    if (!layoutTimer->isActive())
        layoutTimer->start();
}

void Stage::raiseOverlays() {
    for (QWidget *overlay :
         {static_cast<QWidget *>(left), static_cast<QWidget *>(right),
          static_cast<QWidget *>(bottom), static_cast<QWidget *>(contextBar),
          static_cast<QWidget *>(toolBar), static_cast<QWidget *>(notice)}) {
        if (overlay != nullptr)
            overlay->raise();
    }
}

void Stage::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    layoutViewport();
    layoutOverlays();
}

void Stage::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    raiseOverlays();
}

bool Stage::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() == QEvent::LayoutRequest)
        scheduleLayout();
    return QWidget::eventFilter(watched, event);
}

void Stage::layoutViewport() {
    QRect target = rect();
    if (cameraView && cameraAspect > 0.0 && height() > 0) {
        const qreal available = static_cast<qreal>(width()) / height();
        QSize size = this->size();
        if (available > cameraAspect)
            size.setWidth(qRound(height() * cameraAspect));
        else
            size.setHeight(qRound(width() / cameraAspect));
        target = QRect(QPoint((width() - size.width()) / 2,
                              (height() - size.height()) / 2),
                       size);
    }
    viewport->setGeometry(target);
}

void Stage::layoutOverlays() {
    constexpr int gap = styling::palette::Gap;
    if (width() < 200 || height() < 160)
        return;
    const bool showLeft = shown(left);
    const bool showRight = shown(right);
    const bool showBottom = shown(bottom);
    const int available = height() - gap * 2;
    int start = gap;
    int end = width() - gap;

    if (showLeft) {
        const int panelWidth = std::min(left->extent(), width() / 3);
        left->setGeometry(gap, gap, panelWidth,
                          std::min(available, left->preferredHeight()));
        start += panelWidth + gap;
    }
    if (showRight) {
        const int panelWidth = std::min(right->extent(), width() * 2 / 5);
        right->setGeometry(width() - gap - panelWidth, gap, panelWidth,
                           std::min(available, right->preferredHeight()));
        end -= panelWidth + gap;
    }
    int baseline = height() - gap;
    if (showBottom) {
        const int panelHeight = std::min(bottom->extent(), height() * 3 / 5);
        baseline -= panelHeight;
        bottom->setGeometry(start, baseline, std::max(240, end - start),
                            panelHeight);
        baseline -= gap;
    }
    left->setVisible(showLeft);
    right->setVisible(showRight);
    bottom->setVisible(showBottom);

    const auto place = [&](Overlay *overlay, int bottomEdge) {
        const QSize size = overlay->sizeHint();
        const int latest = std::max(start, end - size.width());
        const int x = std::clamp((width() - size.width()) / 2, start, latest);
        overlay->setGeometry(x, bottomEdge - size.height(), size.width(),
                             size.height());
        return bottomEdge - size.height() - gap;
    };
    if (toolBar != nullptr) {
        toolBar->setVisible(!focused);
        if (!focused)
            baseline = place(toolBar, baseline);
    }
    if (contextBar != nullptr && !contextBar->isHidden())
        baseline = place(contextBar, baseline);
    if (!notice->isHidden())
        notice->setGeometry((width() - notice->sizeHint().width()) / 2, gap,
                            notice->sizeHint().width(), 28);
}
