#include "editor/styling/workbench.h"
#include "editor/styling/icons.h"
#include "editor/styling/palette.h"

#include <QCursor>
#include <QDialog>
#include <QMenu>
#include "editor/core/windowChrome.h"
#include <QLineEdit>
#include <QApplication>
#include <algorithm>
#include <QEvent>
#include <QFocusEvent>
#include <QLayout>
#include <QAbstractSpinBox>
#include <QListView>
#include <QPainter>
#include <QPainterPath>
#include <QStyleOptionViewItem>
#include <QVariant>

namespace {

bool prominent(const QAbstractButton *button) {
    return button->objectName() == "primaryAction" ||
           button->objectName() == "workspaceLaunchButton" ||
           (qobject_cast<const QPushButton *>(button) != nullptr &&
            qobject_cast<const QPushButton *>(button)->isDefault());
}

void paintButton(QAbstractButton *button, bool showText, bool vertical,
                 bool hasMenu, bool isTool) {
    using namespace styling::palette;
    QPainter painter(button);
    painter.setRenderHint(QPainter::Antialiasing);
    const bool enabled = button->isEnabled();
    const bool hover = enabled && button->underMouse();
    const bool header = button->objectName() == "inspectorComponentHeader";
    const bool selected = (button->isChecked() && !header) ||
                          button->property("matched").toBool();
    const bool primary = prominent(button);
    const bool pressed = enabled && button->isDown();
    const bool outlined = !isTool && !header;
    const bool search = button->property("searchField").toBool();
    const QVariant tone = button->property("tone");
    const QRectF bounds =
        QRectF(button->rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const qreal radius = search ? bounds.height() / 2.0 : ControlRadius;
    QColor face(Qt::transparent);
    if (primary)
        face = !enabled  ? QColor(Hover)
               : pressed ? QColor("#CFCBE0")
               : hover   ? QColor("#FFFFFF")
                         : QColor(Text);
    else if (pressed || selected)
        face = QColor(Selected);
    else if (hover)
        face = QColor(Hover);
    else if (outlined || search)
        face = QColor(Raised);
    painter.setBrush(face);
    painter.setPen(!primary && (outlined || search)
                       ? QPen(QColor(hover ? BorderStrong : Border), 1)
                       : QPen(Qt::NoPen));
    painter.drawRoundedRect(bounds, radius, radius);
    if (button->hasFocus() && enabled &&
        button->property("keyboardFocus").toBool()) {
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(Accent), 1));
        painter.drawRoundedRect(bounds, radius, radius);
    }
    QColor foreground = !enabled                    ? QColor("#4B4858")
                        : primary                   ? QColor(Canvas)
                        : selected                  ? QColor(AccentStrong)
                        : hover || header || outlined ? QColor(Text)
                                                    : QColor(Muted);
    if (enabled && !primary && tone.isValid())
        foreground = tone.value<QColor>();
    QRect content = button->rect().adjusted(9, 0, -9, 0);
    const bool preserveIconColor =
        button->property("preserveIconColor").toBool() ||
        button->objectName() == "materialColorButton" ||
        button->objectName() == "inspectorColorSwatch";
    const int iconSize = preserveIconColor ? button->iconSize().width() : 16;
    const int iconHeight = preserveIconColor ? button->iconSize().height() : 16;
    const bool hasIcon = !button->icon().isNull();
    if (hasMenu && showText)
        content.adjust(0, 0, -12, 0);
    if (hasIcon) {
        QRect iconRect;
        if (!showText)
            iconRect = QRect((button->width() - iconSize) / 2,
                             (button->height() - iconHeight) / 2, iconSize,
                             iconHeight);
        else if (vertical)
            iconRect = QRect((button->width() - iconSize) / 2, 6, iconSize,
                             iconHeight);
        else
            iconRect =
                QRect(content.left(), (button->height() - iconHeight) / 2,
                      iconSize, iconHeight);
        QPixmap glyph = button->icon().pixmap(QSize(iconSize, iconHeight),
                                              button->devicePixelRatioF());
        if (!preserveIconColor) {
            QPainter tint(&glyph);
            tint.setCompositionMode(QPainter::CompositionMode_SourceIn);
            tint.fillRect(glyph.rect(), foreground);
        }
        painter.drawPixmap(iconRect, glyph);
        if (showText && !vertical)
            content.adjust(iconSize + 7, 0, 0, 0);
    }
    if (showText) {
        QFont font = button->font();
        font.setPixelSize(12);
        font.setWeight(primary || selected || header ? QFont::DemiBold
                                                     : QFont::Normal);
        painter.setFont(font);
        painter.setPen(search && enabled ? QColor(Muted) : foreground);
        if (vertical)
            content.setTop(24);
        const QString hint = button->property("shortcutHint").toString();
        if (!hint.isEmpty()) {
            painter.save();
            painter.setPen(QColor(Faint));
            painter.drawText(content, Qt::AlignRight | Qt::AlignVCenter, hint);
            painter.restore();
            content.adjust(
                0, 0, -painter.fontMetrics().horizontalAdvance(hint) - 8, 0);
        }
        const Qt::Alignment alignment =
            (hasIcon || header || search) && !vertical
                ? Qt::AlignLeft | Qt::AlignVCenter
                : Qt::AlignCenter;
        painter.drawText(content, alignment,
                         painter.fontMetrics().elidedText(
                             button->text().remove('&'), Qt::ElideRight,
                             content.width()));
    }
    if (hasMenu && showText) {
        painter.setPen(QPen(foreground, 1.2, Qt::SolidLine, Qt::RoundCap,
                            Qt::RoundJoin));
        const QPointF center(button->width() - 12, button->height() / 2.0);
        QPainterPath path;
        path.moveTo(center + QPointF(-3, -1.5));
        path.lineTo(center + QPointF(0, 1.5));
        path.lineTo(center + QPointF(3, -1.5));
        painter.drawPath(path);
    }
}

bool isFloatingDialog(const QDialog *dialog) {
    return dialog->isWindow() &&
           dialog->windowFlags().testFlag(Qt::FramelessWindowHint) &&
           dialog->windowType() == Qt::Dialog;
}

class WorkbenchInstaller : public QObject {
public:
    using QObject::QObject;
protected:
    bool eventFilter(QObject *object, QEvent *event) override {
        if (event->type() == QEvent::FocusIn ||
            event->type() == QEvent::FocusOut) {
            if (auto *button = qobject_cast<QAbstractButton *>(object)) {
                const auto reason =
                    static_cast<QFocusEvent *>(event)->reason();
                button->setProperty("keyboardFocus",
                                    event->type() == QEvent::FocusIn &&
                                        (reason == Qt::TabFocusReason ||
                                         reason == Qt::BacktabFocusReason));
                button->update();
            }
        }
        if (event->type() == QEvent::Paint && object->isWidgetType()) {
            auto *dialog = qobject_cast<QDialog *>(object);
            if (dialog != nullptr && isFloatingDialog(dialog)) {
                QPainter painter(dialog);
                painter.setRenderHint(QPainter::Antialiasing);
                painter.setPen(QColor(styling::palette::BorderStrong));
                painter.setBrush(QColor(styling::palette::Raised));
                painter.drawRoundedRect(
                    QRectF(dialog->rect()).adjusted(0.5, 0.5, -0.5, -0.5), 10,
                    10);
            }
        }
        if (event->type() == QEvent::Show && object->isWidgetType()) {
            auto *dialog = qobject_cast<QDialog *>(object);
            if (dialog != nullptr && dialog->isWindow() &&
                !isFloatingDialog(dialog))
                editor::chrome::styleCaption(dialog);
        }
        if (event->type() == QEvent::Show && object->isWidgetType()) {
            auto *widget = static_cast<QWidget *>(object);
            if (widget->isWindow() && editor::chrome::glass() &&
                (qobject_cast<QMenu *>(widget) ||
                 qobject_cast<QDialog *>(widget)))
                widget->setWindowOpacity(0.93);
        }
        if (event->type() == QEvent::Polish) {
            if (auto *dialog = qobject_cast<QDialog *>(object);
                dialog != nullptr && isFloatingDialog(dialog))
                dialog->setAttribute(Qt::WA_TranslucentBackground);
            if (auto *button = qobject_cast<QAbstractButton *>(object)) {
                if (button->accessibleName().isEmpty() && button->text().isEmpty())
                    button->setAccessibleName(button->toolTip());
            }
            if (auto *spin = qobject_cast<QAbstractSpinBox *>(object)) {
                spin->setButtonSymbols(QAbstractSpinBox::UpDownArrows);
                auto *field = spin->findChild<QLineEdit *>();
                if (field != nullptr && spin->parentWidget() != nullptr &&
                    spin->parentWidget()->objectName() != "inspectorAxisField")
                    field->setTextMargins(5, 0, 0, 0);
            }
            auto *view = qobject_cast<QAbstractItemView *>(object);
            if (view != nullptr && !view->property("workbenchStyled").toBool() &&
                !view->inherits("QTableView")) {
                view->setProperty("workbenchStyled", true);
                view->setItemDelegate(new styling::ItemDelegate(view));
                view->setMouseTracking(true);
                view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
                view->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
            }
        }
        return QObject::eventFilter(object, event);
    }
};

}

QSize styling::Button::sizeHint() const {
    QFont textFont = font();
    textFont.setPixelSize(12);
    textFont.setWeight(QFont::DemiBold);
    return QSize(QFontMetrics(textFont).horizontalAdvance(text().remove('&')) +
                     (icon().isNull() ? 24 : 45) + (menu() ? 12 : 0),
                 palette::ControlHeight);
}

void styling::Button::paintEvent(QPaintEvent *) {
    paintButton(this, true, false, menu() != nullptr, false);
}

styling::ToolButton::ToolButton(QWidget *parent) : QToolButton(parent) {
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::StrongFocus);
    setAutoRaise(true);
    setIconSize(QSize(16, 16));
}

QSize styling::ToolButton::sizeHint() const {
    if (toolButtonStyle() == Qt::ToolButtonIconOnly)
        return QSize(palette::ControlHeight, palette::ControlHeight);
    QFont textFont = font();
    textFont.setPixelSize(12);
    textFont.setWeight(QFont::DemiBold);
    const int textWidth =
        QFontMetrics(textFont).horizontalAdvance(text().remove('&'));
    if (toolButtonStyle() == Qt::ToolButtonTextUnderIcon)
        return QSize(std::max(40, textWidth + 18), 44);
    return QSize(textWidth + (icon().isNull() ? 20 : 43) + (menu() ? 12 : 0),
                 palette::ControlHeight);
}

void styling::ToolButton::paintEvent(QPaintEvent *) {
    paintButton(this, toolButtonStyle() != Qt::ToolButtonIconOnly,
                toolButtonStyle() == Qt::ToolButtonTextUnderIcon, menu() != nullptr, true);
}

styling::ItemDelegate::ItemDelegate(QObject *parent) : QStyledItemDelegate(parent) {}

void styling::ItemDelegate::paint(QPainter *painter,
                                  const QStyleOptionViewItem &option,
                                  const QModelIndex &index) const {
    QStyleOptionViewItem item(option);
    initStyleOption(&item, index);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    const bool selected = item.state & QStyle::State_Selected;
    const bool hovered = item.state & QStyle::State_MouseOver;
    const bool enabled = item.state & QStyle::State_Enabled;
    const auto *list = qobject_cast<const QListView *>(item.widget);
    const bool grid = list != nullptr && list->viewMode() == QListView::IconMode;
    const QRect bounds = item.rect.adjusted(2, 1, -2, -1);
    painter->setPen(Qt::NoPen);
    painter->setBrush(selected  ? QColor(palette::Selected)
                      : hovered ? QColor(palette::Hover)
                                : QColor(Qt::transparent));
    if (dynamic_cast<const TreeView *>(item.widget) == nullptr)
        painter->drawRoundedRect(bounds, 5, 5);
    QRect textRect = bounds.adjusted(7, 0, -7, 0);
    if (!item.icon.isNull()) {
        const int size = grid ? 30 : 16;
        QRect iconRect = grid ? QRect(bounds.center().x() - size / 2, bounds.top() + 10, size, size)
                              : QRect(textRect.left(), bounds.center().y() - size / 2, size, size);
        item.icon.paint(painter, iconRect, Qt::AlignCenter,
                        enabled ? QIcon::Normal : QIcon::Disabled);
        if (grid)
            textRect.setTop(iconRect.bottom() + 7);
        else
            textRect.adjust(size + 7, 0, 0, 0);
    }
    if (item.features & QStyleOptionViewItem::HasCheckIndicator) {
        const QRect check(textRect.left(), bounds.center().y() - 7, 14, 14);
        painter->setPen(QPen(QColor(palette::BorderStrong), 1));
        painter->setBrush(item.checkState == Qt::Checked ? QColor(palette::Accent) : QColor(palette::Raised));
        painter->drawRoundedRect(check, 3, 3);
        if (item.checkState == Qt::Checked)
            styling::icon(styling::Icon::Check, QColor(palette::Canvas)).paint(painter, check);
        textRect.adjust(22, 0, 0, 0);
    }
    QFont font = item.font;
    font.setPixelSize(12);
    painter->setFont(font);
    painter->setPen(!enabled ? QColor(palette::Faint)
                             : QColor(palette::Text));
    const QString secondary = index.data(styling::SecondaryTextRole).toString();
    if (!secondary.isEmpty() && !grid) {
        QRect secondaryRect = textRect;
        secondaryRect.setTop(bounds.top() + 20);
        secondaryRect.setBottom(bounds.bottom() - 3);
        QFont secondaryFont = font;
        secondaryFont.setPixelSize(11);
        painter->setFont(secondaryFont);
        painter->setPen(QColor(palette::Muted));
        painter->drawText(secondaryRect, Qt::AlignLeft | Qt::AlignVCenter,
                         painter->fontMetrics().elidedText(secondary, Qt::ElideMiddle,
                                                          secondaryRect.width()));
        textRect.setTop(bounds.top() + 3);
        textRect.setBottom(bounds.top() + 21);
        painter->setFont(font);
        painter->setPen(QColor(palette::Text));
    }
    QString text = item.text;
    const int shortcutAt = text.indexOf('\t');
    if (shortcutAt >= 0) {
        const QString shortcut = text.mid(shortcutAt + 1);
        text = text.left(shortcutAt);
        const int shortcutWidth = painter->fontMetrics().horizontalAdvance(shortcut);
        painter->setPen(QColor(palette::Muted));
        painter->drawText(textRect, Qt::AlignRight | Qt::AlignVCenter, shortcut);
        textRect.adjust(0, 0, -shortcutWidth - 24, 0);
        painter->setPen(QColor(palette::Text));
    }
    painter->drawText(textRect, grid ? Qt::AlignHCenter | Qt::AlignTop : Qt::AlignLeft | Qt::AlignVCenter,
                     painter->fontMetrics().elidedText(text, Qt::ElideMiddle, textRect.width()));
    painter->restore();
}

QSize styling::ItemDelegate::sizeHint(const QStyleOptionViewItem &option,
                                     const QModelIndex &index) const {
    const QVariant explicitSize = index.data(Qt::SizeHintRole);
    if (explicitSize.isValid())
        return explicitSize.toSize();
    const auto *list = qobject_cast<const QListView *>(option.widget);
    if (list != nullptr && list->viewMode() == QListView::IconMode)
        return QSize(98, 72);
    QSize size = QStyledItemDelegate::sizeHint(option, index);
    size.setHeight(index.data(styling::SecondaryTextRole).toString().isEmpty() ? palette::RowHeight : 40);
    return size;
}

void styling::TreeView::drawRow(QPainter *painter,
                                const QStyleOptionViewItem &option,
                                const QModelIndex &index) const {
    const bool selected = selectionModel()->isSelected(index);
    const bool hovered =
        viewport()->underMouse() &&
        option.rect.contains(viewport()->mapFromGlobal(QCursor::pos()));
    if (selected || hovered) {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor(selected ? palette::Selected : palette::Hover));
        painter->drawRoundedRect(option.rect.adjusted(0, 1, 0, -1), 5, 5);
        painter->restore();
    }
    QTreeView::drawRow(painter, option, index);
}

void styling::TreeView::drawBranches(QPainter *painter, const QRect &rect,
                                     const QModelIndex &index) const {
    if (!model()->hasChildren(index))
        return;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(QPen(QColor(palette::Muted), 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const QPointF center(rect.right() - indentation() / 2.0, rect.center().y());
    QPainterPath path;
    path.moveTo(center + (isExpanded(index) ? QPointF(-3, -1.5) : QPointF(-1.5, -3)));
    path.lineTo(center + (isExpanded(index) ? QPointF(0, 1.5) : QPointF(1.5, 0)));
    path.lineTo(center + (isExpanded(index) ? QPointF(3, -1.5) : QPointF(-1.5, 3)));
    painter->drawPath(path);
    painter->restore();
}

void styling::installWorkbench(QApplication &app) {
    app.installEventFilter(new WorkbenchInstaller(&app));
}

styling::WorkspaceStack::WorkspaceStack(QWidget *parent) : QStackedWidget(parent) {
    layout()->setSizeConstraint(QLayout::SetNoConstraint);
    connect(this, &QStackedWidget::currentChanged, this, [this] { updateGeometry(); });
}

QSize styling::WorkspaceStack::minimumSizeHint() const {
    return currentWidget() != nullptr
               ? currentWidget()->minimumSizeHint().expandedTo(currentWidget()->minimumSize())
               : QSize(0, 0);
}

QSize styling::WorkspaceStack::sizeHint() const {
    return currentWidget() != nullptr ? currentWidget()->sizeHint() : QSize(640, 480);
}

styling::ElidedLabel::ElidedLabel(const QString &text, QWidget *parent)
    : QLabel(text, parent) {
    setToolTip(text);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
}

QSize styling::ElidedLabel::minimumSizeHint() const {
    return QSize(0, fontMetrics().height());
}

QSize styling::ElidedLabel::sizeHint() const {
    return QSize(std::min(320, fontMetrics().horizontalAdvance(text())), fontMetrics().height());
}

void styling::ElidedLabel::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.setFont(font());
    painter.setPen(palette().color(isEnabled() ? QPalette::Active : QPalette::Disabled,
                                   QPalette::WindowText));
    painter.drawText(contentsRect(), Qt::AlignLeft | Qt::AlignVCenter,
                     fontMetrics().elidedText(text(), Qt::ElideMiddle, contentsRect().width()));
}
