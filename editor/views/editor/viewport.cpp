/*
 * viewport.cpp
 * As part of the Atlas project
 * Created by Max Van den Eynde in 2026
 * --------------------------------------
 * Description: Viewport definitions
 * Copyright (c) 2026 Max Van den Eynde
 */

#include "aurora/terrain.h"
#include <editor/views/viewport.h>
#include <editor/core/modelAsset.h>
#include <editor/core/windowChrome.h>
#include <QDragMoveEvent>
#include <editor/application/toolchainInstaller.h>

#include <atlas/input.h>
#include <atlas/runtime/c_api.h>
#include <atlas/runtime/context.h>
#include <atlas/runtime/scripting.h>

#include <QCloseEvent>
#include <QCoreApplication>
#include <QCursor>
#include <QDebug>
#include <QDialog>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEventLoop>
#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHideEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QPointingDevice>
#include <QMessageBox>
#include <QMimeData>
#ifdef Q_OS_LINUX
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_video.h>
#endif
#include <QPaintEngine>
#include <QProgressBar>
#include <QPointer>
#include <QProcess>
#include <QScreen>
#include <QResizeEvent>
#include <QScopeGuard>
#include <QScopedValueRollback>
#include <QSize>
#include <QSizePolicy>
#include <QShowEvent>
#include <QString>
#include <QTimer>
#include <QUndoCommand>
#include <QUndoStack>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <Qt>

#ifdef Q_OS_MACOS
#include <CoreGraphics/CGDirectDisplay.h>
#include <CoreGraphics/CGEventSource.h>
#include <CoreGraphics/CGRemoteOperation.h>
#endif

#include <algorithm>
#include <cmath>
#include <exception>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
class ModelImportDialog final : public QDialog {
  public:
    ModelImportDialog(const QString &title, const QString &filename,
                      QWidget *parent)
        : QDialog(parent), filename(filename) {
        setWindowTitle(title);
        setWindowModality(Qt::WindowModal);
        setWindowFlag(Qt::WindowCloseButtonHint, false);
        setMinimumWidth(420);
        auto *layout = new QVBoxLayout(this);
        label = new QLabel(this);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        bar = new QProgressBar(this);
        bar->setRange(0, 100);
        bar->setValue(0);
        layout->addWidget(label);
        layout->addWidget(bar);
        elapsed.start();
        updateTimer.start();
        label->setText(tr("Preparing model…\n%1").arg(filename));
        show();
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    }

    void updateProgress(float value, const std::string &status) {
        if (updating)
            return;
        QScopedValueRollback<bool> guard(updating, true);
        const int percentage = std::isfinite(value)
                                   ? std::clamp(static_cast<int>(value * 100.0f),
                                                0, 99)
                                   : bar->value();
        bar->setValue(std::max(bar->value(), percentage));
        if (updateTimer.elapsed() < 33)
            return;
        updateTimer.restart();
        label->setText(QString::fromStdString(status) + '\n' + filename +
                       tr("\nElapsed: %1 s").arg(elapsed.elapsed() / 1000));
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    }

    void finish() {
        bar->setValue(100);
        accept();
    }

  protected:
    void reject() override {}

  private:
    QString filename;
    QLabel *label = nullptr;
    QProgressBar *bar = nullptr;
    QElapsedTimer elapsed;
    QElapsedTimer updateTimer;
    bool updating = false;
};

constexpr int RuntimeEditorCameraKeyForward = 0;
constexpr int RuntimeEditorCameraKeyBackward = 1;
constexpr int RuntimeEditorCameraKeyLeft = 2;
constexpr int RuntimeEditorCameraKeyRight = 3;
constexpr int RuntimeEditorCameraKeyUp = 4;
constexpr int RuntimeEditorCameraKeyDown = 5;
constexpr int RuntimeResizeDelayMs = 90;
constexpr int RuntimeSnapshotIntervalMs = 250;
constexpr int RuntimeFrameRateIntervalMs = 250;

int runtimeMouseButton(Qt::MouseButton button) {
    switch (button) {
    case Qt::LeftButton:
        return static_cast<int>(MouseButton::Left);
    case Qt::MiddleButton:
        return static_cast<int>(MouseButton::Middle);
    case Qt::RightButton:
        return static_cast<int>(MouseButton::Right);
    case Qt::BackButton:
        return static_cast<int>(MouseButton::Button4);
    case Qt::ForwardButton:
        return static_cast<int>(MouseButton::Button5);
    default:
        return 0;
    }
}

int activeRuntimeMouseButton(Qt::MouseButtons buttons,
                             int rightDragRuntimeButton,
                             int middleDragRuntimeButton) {
    if (buttons.testFlag(Qt::RightButton)) {
        return rightDragRuntimeButton;
    }
    if (buttons.testFlag(Qt::MiddleButton)) {
        return middleDragRuntimeButton;
    }
    if (buttons.testFlag(Qt::LeftButton)) {
        return runtimeMouseButton(Qt::LeftButton);
    }
    return runtimeMouseButton(Qt::LeftButton);
}

int editorCameraKey(int key) {
    switch (key) {
    case Qt::Key_Up:
        return RuntimeEditorCameraKeyForward;
    case Qt::Key_Down:
        return RuntimeEditorCameraKeyBackward;
    case Qt::Key_Left:
        return RuntimeEditorCameraKeyLeft;
    case Qt::Key_Right:
        return RuntimeEditorCameraKeyRight;
    case Qt::Key_PageUp:
        return RuntimeEditorCameraKeyUp;
    case Qt::Key_PageDown:
        return RuntimeEditorCameraKeyDown;
    default:
        return -1;
    }
}

int runtimeKey(const QKeyEvent *event) {
    const int key = event->key();
    if (event->modifiers().testFlag(Qt::KeypadModifier)) {
        switch (key) {
        case Qt::Key_0:
            return static_cast<int>(Key::KP0);
        case Qt::Key_1:
            return static_cast<int>(Key::KP1);
        case Qt::Key_2:
            return static_cast<int>(Key::KP2);
        case Qt::Key_3:
            return static_cast<int>(Key::KP3);
        case Qt::Key_4:
            return static_cast<int>(Key::KP4);
        case Qt::Key_5:
            return static_cast<int>(Key::KP5);
        case Qt::Key_6:
            return static_cast<int>(Key::KP6);
        case Qt::Key_7:
            return static_cast<int>(Key::KP7);
        case Qt::Key_8:
            return static_cast<int>(Key::KP8);
        case Qt::Key_9:
            return static_cast<int>(Key::KP9);
        case Qt::Key_Period:
        case Qt::Key_Comma:
            return static_cast<int>(Key::KPDecimal);
        case Qt::Key_Slash:
            return static_cast<int>(Key::KPDivide);
        case Qt::Key_Asterisk:
            return static_cast<int>(Key::KPMultiply);
        case Qt::Key_Minus:
            return static_cast<int>(Key::KPSubtract);
        case Qt::Key_Plus:
            return static_cast<int>(Key::KPAdd);
        case Qt::Key_Equal:
            return static_cast<int>(Key::KPEqual);
        default:
            break;
        }
    }
    if (key >= Qt::Key_A && key <= Qt::Key_Z)
        return static_cast<int>(Key::A) + key - Qt::Key_A;
    switch (key) {
    case Qt::Key_0:
    case Qt::Key_ParenRight:
        return static_cast<int>(Key::Key0);
    case Qt::Key_1:
    case Qt::Key_Exclam:
        return static_cast<int>(Key::Key1);
    case Qt::Key_2:
    case Qt::Key_At:
        return static_cast<int>(Key::Key2);
    case Qt::Key_3:
    case Qt::Key_NumberSign:
        return static_cast<int>(Key::Key3);
    case Qt::Key_4:
    case Qt::Key_Dollar:
        return static_cast<int>(Key::Key4);
    case Qt::Key_5:
    case Qt::Key_Percent:
        return static_cast<int>(Key::Key5);
    case Qt::Key_6:
    case Qt::Key_AsciiCircum:
        return static_cast<int>(Key::Key6);
    case Qt::Key_7:
    case Qt::Key_Ampersand:
        return static_cast<int>(Key::Key7);
    case Qt::Key_8:
    case Qt::Key_Asterisk:
        return static_cast<int>(Key::Key8);
    case Qt::Key_9:
    case Qt::Key_ParenLeft:
        return static_cast<int>(Key::Key9);
    case Qt::Key_Space:
        return static_cast<int>(Key::Space);
    case Qt::Key_Apostrophe:
    case Qt::Key_QuoteDbl:
        return static_cast<int>(Key::Apostrophe);
    case Qt::Key_Comma:
    case Qt::Key_Less:
        return static_cast<int>(Key::Comma);
    case Qt::Key_Minus:
    case Qt::Key_Underscore:
        return static_cast<int>(Key::Minus);
    case Qt::Key_Period:
    case Qt::Key_Greater:
        return static_cast<int>(Key::Period);
    case Qt::Key_Slash:
    case Qt::Key_Question:
        return static_cast<int>(Key::Slash);
    case Qt::Key_Semicolon:
    case Qt::Key_Colon:
        return static_cast<int>(Key::Semicolon);
    case Qt::Key_Equal:
    case Qt::Key_Plus:
        return static_cast<int>(Key::Equal);
    case Qt::Key_BracketLeft:
    case Qt::Key_BraceLeft:
        return static_cast<int>(Key::LeftBracket);
    case Qt::Key_Backslash:
    case Qt::Key_Bar:
        return static_cast<int>(Key::Backslash);
    case Qt::Key_BracketRight:
    case Qt::Key_BraceRight:
        return static_cast<int>(Key::RightBracket);
    case Qt::Key_QuoteLeft:
    case Qt::Key_AsciiTilde:
        return static_cast<int>(Key::GraveAccent);
    case Qt::Key_Return:
    case Qt::Key_Enter:
        return event->modifiers().testFlag(Qt::KeypadModifier)
                   ? static_cast<int>(Key::KPEnter)
                   : static_cast<int>(Key::Enter);
    case Qt::Key_Tab:
    case Qt::Key_Backtab:
        return static_cast<int>(Key::Tab);
    case Qt::Key_Backspace:
        return static_cast<int>(Key::Backspace);
    case Qt::Key_Insert:
        return static_cast<int>(Key::Insert);
    case Qt::Key_Delete:
        return static_cast<int>(Key::Delete);
    case Qt::Key_Right:
        return static_cast<int>(Key::Right);
    case Qt::Key_Left:
        return static_cast<int>(Key::Left);
    case Qt::Key_Down:
        return static_cast<int>(Key::Down);
    case Qt::Key_Up:
        return static_cast<int>(Key::Up);
    case Qt::Key_PageUp:
        return static_cast<int>(Key::PageUp);
    case Qt::Key_PageDown:
        return static_cast<int>(Key::PageDown);
    case Qt::Key_Home:
        return static_cast<int>(Key::Home);
    case Qt::Key_End:
        return static_cast<int>(Key::End);
    case Qt::Key_CapsLock:
        return static_cast<int>(Key::CapsLock);
    case Qt::Key_ScrollLock:
        return static_cast<int>(Key::ScrollLock);
    case Qt::Key_NumLock:
        return static_cast<int>(Key::NumLock);
    case Qt::Key_Print:
        return static_cast<int>(Key::PrintScreen);
    case Qt::Key_Pause:
        return static_cast<int>(Key::Pause);
    case Qt::Key_Shift:
#ifdef Q_OS_MACOS
        return event->nativeScanCode() == 60 ? static_cast<int>(Key::RightShift)
                                             : static_cast<int>(Key::LeftShift);
#else
        return static_cast<int>(Key::LeftShift);
#endif
    case Qt::Key_Control:
#ifdef Q_OS_MACOS
        return event->nativeScanCode() == 62
                   ? static_cast<int>(Key::RightControl)
                   : static_cast<int>(Key::LeftControl);
#else
        return static_cast<int>(Key::LeftControl);
#endif
    case Qt::Key_Alt:
#ifdef Q_OS_MACOS
        return event->nativeScanCode() == 61 ? static_cast<int>(Key::RightAlt)
                                             : static_cast<int>(Key::LeftAlt);
#else
        return static_cast<int>(Key::LeftAlt);
#endif
    case Qt::Key_Meta:
#ifdef Q_OS_MACOS
        return event->nativeScanCode() == 54
                   ? static_cast<int>(Key::RightSuper)
                   : static_cast<int>(Key::LeftSuper);
#else
        return static_cast<int>(Key::LeftSuper);
#endif
    case Qt::Key_Menu:
        return static_cast<int>(Key::Menu);
    default:
        break;
    }
    if (key >= Qt::Key_F1 && key <= Qt::Key_F12)
        return static_cast<int>(Key::F1) + key - Qt::Key_F1;
    if (key >= Qt::Key_F13 && key <= Qt::Key_F24)
        return static_cast<int>(Key::F13) + key - Qt::Key_F13;
    return -1;
}

#ifdef Q_OS_MACOS
int runtimeKeyFromMacVirtualKey(CGKeyCode key) {
    switch (key) {
    case 0:
        return static_cast<int>(Key::A);
    case 1:
        return static_cast<int>(Key::S);
    case 2:
        return static_cast<int>(Key::D);
    case 3:
        return static_cast<int>(Key::F);
    case 4:
        return static_cast<int>(Key::H);
    case 5:
        return static_cast<int>(Key::G);
    case 6:
        return static_cast<int>(Key::Z);
    case 7:
        return static_cast<int>(Key::X);
    case 8:
        return static_cast<int>(Key::C);
    case 9:
        return static_cast<int>(Key::V);
    case 11:
        return static_cast<int>(Key::B);
    case 12:
        return static_cast<int>(Key::Q);
    case 13:
        return static_cast<int>(Key::W);
    case 14:
        return static_cast<int>(Key::E);
    case 15:
        return static_cast<int>(Key::R);
    case 16:
        return static_cast<int>(Key::Y);
    case 17:
        return static_cast<int>(Key::T);
    case 18:
        return static_cast<int>(Key::Key1);
    case 19:
        return static_cast<int>(Key::Key2);
    case 20:
        return static_cast<int>(Key::Key3);
    case 21:
        return static_cast<int>(Key::Key4);
    case 22:
        return static_cast<int>(Key::Key6);
    case 23:
        return static_cast<int>(Key::Key5);
    case 24:
        return static_cast<int>(Key::Equal);
    case 25:
        return static_cast<int>(Key::Key9);
    case 26:
        return static_cast<int>(Key::Key7);
    case 27:
        return static_cast<int>(Key::Minus);
    case 28:
        return static_cast<int>(Key::Key8);
    case 29:
        return static_cast<int>(Key::Key0);
    case 30:
        return static_cast<int>(Key::RightBracket);
    case 31:
        return static_cast<int>(Key::O);
    case 32:
        return static_cast<int>(Key::U);
    case 33:
        return static_cast<int>(Key::LeftBracket);
    case 34:
        return static_cast<int>(Key::I);
    case 35:
        return static_cast<int>(Key::P);
    case 36:
        return static_cast<int>(Key::Enter);
    case 37:
        return static_cast<int>(Key::L);
    case 38:
        return static_cast<int>(Key::J);
    case 39:
        return static_cast<int>(Key::Apostrophe);
    case 40:
        return static_cast<int>(Key::K);
    case 41:
        return static_cast<int>(Key::Semicolon);
    case 42:
        return static_cast<int>(Key::Backslash);
    case 43:
        return static_cast<int>(Key::Comma);
    case 44:
        return static_cast<int>(Key::Slash);
    case 45:
        return static_cast<int>(Key::N);
    case 46:
        return static_cast<int>(Key::M);
    case 47:
        return static_cast<int>(Key::Period);
    case 48:
        return static_cast<int>(Key::Tab);
    case 49:
        return static_cast<int>(Key::Space);
    case 50:
        return static_cast<int>(Key::GraveAccent);
    case 51:
        return static_cast<int>(Key::Backspace);
    case 53:
        return static_cast<int>(Key::Escape);
    case 54:
        return static_cast<int>(Key::RightSuper);
    case 55:
        return static_cast<int>(Key::LeftSuper);
    case 56:
        return static_cast<int>(Key::LeftShift);
    case 57:
        return static_cast<int>(Key::CapsLock);
    case 58:
        return static_cast<int>(Key::LeftAlt);
    case 59:
        return static_cast<int>(Key::LeftControl);
    case 60:
        return static_cast<int>(Key::RightShift);
    case 61:
        return static_cast<int>(Key::RightAlt);
    case 62:
        return static_cast<int>(Key::RightControl);
    case 64:
        return static_cast<int>(Key::F17);
    case 65:
        return static_cast<int>(Key::KPDecimal);
    case 67:
        return static_cast<int>(Key::KPMultiply);
    case 69:
        return static_cast<int>(Key::KPAdd);
    case 71:
        return static_cast<int>(Key::NumLock);
    case 75:
        return static_cast<int>(Key::KPDivide);
    case 76:
        return static_cast<int>(Key::KPEnter);
    case 78:
        return static_cast<int>(Key::KPSubtract);
    case 79:
        return static_cast<int>(Key::F18);
    case 80:
        return static_cast<int>(Key::F19);
    case 81:
        return static_cast<int>(Key::KPEqual);
    case 82:
        return static_cast<int>(Key::KP0);
    case 83:
        return static_cast<int>(Key::KP1);
    case 84:
        return static_cast<int>(Key::KP2);
    case 85:
        return static_cast<int>(Key::KP3);
    case 86:
        return static_cast<int>(Key::KP4);
    case 87:
        return static_cast<int>(Key::KP5);
    case 88:
        return static_cast<int>(Key::KP6);
    case 89:
        return static_cast<int>(Key::KP7);
    case 90:
        return static_cast<int>(Key::F20);
    case 91:
        return static_cast<int>(Key::KP8);
    case 92:
        return static_cast<int>(Key::KP9);
    case 96:
        return static_cast<int>(Key::F5);
    case 97:
        return static_cast<int>(Key::F6);
    case 98:
        return static_cast<int>(Key::F7);
    case 99:
        return static_cast<int>(Key::F3);
    case 100:
        return static_cast<int>(Key::F8);
    case 101:
        return static_cast<int>(Key::F9);
    case 103:
        return static_cast<int>(Key::F11);
    case 105:
        return static_cast<int>(Key::F13);
    case 106:
        return static_cast<int>(Key::F16);
    case 107:
        return static_cast<int>(Key::F14);
    case 109:
        return static_cast<int>(Key::F10);
    case 111:
        return static_cast<int>(Key::F12);
    case 113:
        return static_cast<int>(Key::F15);
    case 114:
        return static_cast<int>(Key::Insert);
    case 115:
        return static_cast<int>(Key::Home);
    case 116:
        return static_cast<int>(Key::PageUp);
    case 117:
        return static_cast<int>(Key::Delete);
    case 118:
        return static_cast<int>(Key::F4);
    case 119:
        return static_cast<int>(Key::End);
    case 120:
        return static_cast<int>(Key::F2);
    case 121:
        return static_cast<int>(Key::PageDown);
    case 122:
        return static_cast<int>(Key::F1);
    case 123:
        return static_cast<int>(Key::Left);
    case 124:
        return static_cast<int>(Key::Right);
    case 125:
        return static_cast<int>(Key::Down);
    case 126:
        return static_cast<int>(Key::Up);
    default:
        return -1;
    }
}

std::array<CGEventType, 4> runtimeMouseEventTypes() {
    return {kCGEventMouseMoved, kCGEventLeftMouseDragged,
            kCGEventRightMouseDragged, kCGEventOtherMouseDragged};
}

std::array<std::uint32_t, 4> runtimeMouseCounters() {
    std::array<std::uint32_t, 4> counters{};
    const auto types = runtimeMouseEventTypes();
    for (std::size_t index = 0; index < types.size(); ++index)
        counters[index] = CGEventSourceCounterForEventType(
            kCGEventSourceStateCombinedSessionState, types[index]);
    return counters;
}
#endif

float widgetScale(QWidget *widget) {
    const qreal scale = widget != nullptr ? widget->devicePixelRatioF() : 1.0;
    return scale > 0.0 ? static_cast<float>(scale) : 1.0f;
}

QJsonObject findSnapshotObject(const QJsonArray &objects, int id) {
    for (const QJsonValue &entry : objects) {
        const QJsonObject object = entry.toObject();
        if (object.value("id").toInt(-1) == id) {
            return object;
        }
        const QJsonObject child =
            findSnapshotObject(object.value("children").toArray(), id);
        if (!child.isEmpty()) {
            return child;
        }
    }
    return {};
}

QJsonObject findSnapshotObjectByName(const QJsonArray &objects,
                                     const QString &name) {
    for (const QJsonValue &entry : objects) {
        const QJsonObject object = entry.toObject();
        if (object.value("name").toString() == name)
            return object;
        const QJsonObject child =
            findSnapshotObjectByName(object.value("children").toArray(), name);
        if (!child.isEmpty())
            return child;
    }
    return {};
}

QString decodePointerSegment(QString segment) {
    return segment.replace("~1", "/").replace("~0", "~");
}

QJsonValue snapshotValueAt(QJsonValue value, const QString &path) {
    for (const QString &raw : path.split('/', Qt::SkipEmptyParts)) {
        const QString segment = decodePointerSegment(raw);
        if (value.isObject()) {
            value = value.toObject().value(segment);
        } else if (value.isArray()) {
            bool valid = false;
            const int index = segment.toInt(&valid);
            const QJsonArray array = value.toArray();
            if (!valid || index < 0 || index >= array.size()) {
                return QJsonValue(QJsonValue::Undefined);
            }
            value = array.at(index);
        } else {
            return QJsonValue(QJsonValue::Undefined);
        }
    }
    return value;
}

class RuntimePropertyCommand : public QUndoCommand {
  public:
    RuntimePropertyCommand(ViewportPanel *viewport, int objectId,
                           QString component, int componentIndex, QString path,
                           QJsonValue before, QJsonValue after,
                           QUndoCommand *parent = nullptr)
        : QUndoCommand(parent), viewport(viewport), objectId(objectId),
          component(std::move(component)), componentIndex(componentIndex),
          path(std::move(path)), before(std::move(before)),
          after(std::move(after)) {
        setText(this->component == "terrainStroke" ? QStringLiteral("Terrain Brush") :
                QStringLiteral("Edit %1").arg(this->component));
    }

    void undo() override {
        if (viewport != nullptr) {
            viewport->applyRuntimeObjectProperty(
                viewport->liveObjectId(objectId), component,
                                                 componentIndex, path, before);
        }
    }

    void redo() override {
        if (viewport != nullptr &&
            !viewport->applyRuntimeObjectProperty(
                viewport->liveObjectId(objectId), component,
                                                  componentIndex, path, after)) {
            setObsolete(true);
        }
    }

    int id() const override {
        return component == "terrainStroke" || component == "materialSlot"
                   ? -1
                   : 0x415450;
    }

    bool mergeWith(const QUndoCommand *other) override {
        const auto *command =
            dynamic_cast<const RuntimePropertyCommand *>(other);
        if (command == nullptr || command->viewport != viewport ||
            command->objectId != objectId || command->component != component ||
            command->componentIndex != componentIndex ||
            command->path != path) {
            return false;
        }
        after = command->after;
        return true;
    }

  private:
    QPointer<ViewportPanel> viewport;
    int objectId;
    QString component;
    int componentIndex;
    QString path;
    QJsonValue before;
    QJsonValue after;
};

class RuntimeRenameCommand : public QUndoCommand {
  public:
    RuntimeRenameCommand(ViewportPanel *viewport, int objectId, QString before,
                         QString after)
        : viewport(viewport), objectId(objectId), before(std::move(before)),
          after(std::move(after)) {
        setText("Rename Object");
    }

    void undo() override {
        if (viewport != nullptr)
            viewport->renameRuntimeObjectDirect(
                viewport->liveObjectId(objectId), before);
    }

    void redo() override {
        if (viewport != nullptr)
            viewport->renameRuntimeObjectDirect(
                viewport->liveObjectId(objectId), after);
    }

  private:
    QPointer<ViewportPanel> viewport;
    int objectId;
    QString before;
    QString after;
};

bool matchSceneObjects(const QJsonArray &before, const QJsonArray &after,
                       QHash<int, int> &matches) {
    if (before.size() != after.size())
        return false;
    for (qsizetype index = 0; index < before.size(); ++index) {
        const QJsonObject previous = before.at(index).toObject();
        const QJsonObject current = after.at(index).toObject();
        if (previous.value("name") != current.value("name") ||
            previous.value("type") != current.value("type") ||
            !matchSceneObjects(previous.value("children").toArray(),
                               current.value("children").toArray(), matches))
            return false;
        matches.insert(previous.value("id").toInt(-1),
                       current.value("id").toInt(-1));
    }
    return true;
}
} // namespace

struct ViewportPanel::TerrainStroke {
    int objectId;
    json before = json::object();
    json after = json::object();
};

ViewportPanel::ViewportPanel(const QString &projectFile, QWidget *parent)
    : QWidget(parent), projectFile(projectFile) {
    setAcceptDrops(true);
    setAttribute(Qt::WA_DontCreateNativeAncestors);
    setAttribute(Qt::WA_NativeWindow);
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_PaintOnScreen);
    setAutoFillBackground(false);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setMinimumSize(1, 1);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    frameTimer = new QTimer(this);
    resizeTimer = new QTimer(this);
    undoStack = new QUndoStack(this);
    terrainBrushTimer = new QTimer(this);
    terrainBrushTimer->setInterval(33);
    connect(terrainBrushTimer, &QTimer::timeout, this, [this] {
        updateTerrainBrush(terrainPointer, true);
    });
    persistTimer = new QTimer(this);
    persistTimer->setSingleShot(true);
    persistTimer->setInterval(400);
    connect(persistTimer, &QTimer::timeout, this, [this] {
        persistTimer->start();
        flushSceneEdits();
    });
    frameTimer->setTimerType(Qt::PreciseTimer);
    frameTimer->setSingleShot(true);
    resizeTimer->setSingleShot(true);
    resizeTimer->setInterval(RuntimeResizeDelayMs);
    connect(frameTimer, &QTimer::timeout, this, [this] {
        if (runtimeStarting || runtimeFrameInProgress || runtimeImportInProgress ||
            shuttingDown)
            return;
        frameClock.start();
        if (stepRuntime() && isVisible())
            scheduleFrame();
    });
    connect(resizeTimer, &QTimer::timeout, this, [this] {
        if (runtimeStarting || runtimeFrameInProgress || runtimeImportInProgress) {
            runtimeResizePending = true;
            return;
        }
        resizeRuntime();
    });
    if (auto *app = QCoreApplication::instance()) {
        connect(app, &QCoreApplication::aboutToQuit, this,
                [this] { shutdownRuntime(); });
    }
}

bool ViewportPanel::event(QEvent *event) {
    if (event->type() == QEvent::Leave) {
        clearTerrainPreview();
    } else if (event->type() == QEvent::WindowDeactivate ||
               event->type() == QEvent::UngrabMouse) {
        finishTerrainStroke();
        clearTerrainPreview();
    }
    if (event->type() == QEvent::NativeGesture && runtimeContext != nullptr &&
        playbackState == 0 && !keyboardTransformActive && !shuttingDown) {
        auto *gesture = static_cast<QNativeGestureEvent *>(event);
        if (gesture->gestureType() == Qt::ZoomNativeGesture) {
            runtimeContext->editorScrollEvent(
                static_cast<float>(gesture->value()) * 10.0f, widgetScale(this));
        } else if (gesture->gestureType() == Qt::PanNativeGesture) {
            navigateTrackpad(gesture->delta(), true);
        } else if (gesture->gestureType() != Qt::BeginNativeGesture &&
                   gesture->gestureType() != Qt::EndNativeGesture) {
            return QWidget::event(event);
        }
        event->accept();
        return true;
    }
    if (routeRuntimeInputEvent(event))
        return true;
    return QWidget::event(event);
}

bool ViewportPanel::routeRuntimeInputEvent(QEvent *event) {
    if (playbackState != 1 || runtimeContext == nullptr || event == nullptr)
        return false;
    if (event->type() == QEvent::ShortcutOverride) {
        event->accept();
        return true;
    }
    if (event->type() == QEvent::KeyPress ||
        event->type() == QEvent::KeyRelease) {
        auto *keyEvent = static_cast<QKeyEvent *>(event);
        if (event->type() == QEvent::KeyPress &&
            keyEvent->key() == Qt::Key_Escape &&
            !keyEvent->isAutoRepeat()) {
            stopRuntimePlayback();
            event->accept();
            return true;
        }
        const int key = runtimeKey(keyEvent);
        if (key >= 0 && !keyEvent->isAutoRepeat())
            runtimeContext->editorRuntimeKeyEvent(
                key, event->type() == QEvent::KeyPress);
        event->accept();
        return true;
    }
    if (event->type() == QEvent::MouseMove) {
#ifdef Q_OS_MACOS
        event->accept();
        return true;
#else
        auto *mouseEvent = static_cast<QMouseEvent *>(event);
        const QPoint center = mapToGlobal(QPoint(width() / 2, height() / 2));
        const QPointF delta = mouseEvent->globalPosition() - QPointF(center);
        if (!qFuzzyIsNull(delta.x()) || !qFuzzyIsNull(delta.y())) {
            runtimeContext->editorRuntimeMouseMove(
                static_cast<float>(width()) * 0.5f,
                static_cast<float>(height()) * 0.5f,
                static_cast<float>(delta.x()),
                static_cast<float>(-delta.y()));
            QCursor::setPos(center);
        }
        event->accept();
        return true;
#endif
    }
    if (event->type() == QEvent::MouseButtonPress ||
        event->type() == QEvent::MouseButtonDblClick ||
        event->type() == QEvent::MouseButtonRelease) {
        auto *mouseEvent = static_cast<QMouseEvent *>(event);
        runtimeContext->editorRuntimeMouseButtonEvent(
            event->type() == QEvent::MouseButtonRelease ? 2 : 0,
            runtimeMouseButton(mouseEvent->button()));
        event->accept();
        return true;
    }
    if (event->type() == QEvent::Wheel) {
        auto *wheelEvent = static_cast<QWheelEvent *>(event);
        runtimeContext->editorRuntimeScrollEvent(
            static_cast<float>(wheelEvent->angleDelta().x()) / 120.0f,
            static_cast<float>(wheelEvent->angleDelta().y()) / 120.0f);
        event->accept();
        return true;
    }
    return false;
}

ViewportPanel::~ViewportPanel() { shutdownRuntime(); }

bool ViewportPanel::nativeEvent(const QByteArray &eventType, void *message,
                                qintptr *result) {
    if (editor::chrome::passThroughResizeBorder(this, eventType, message,
                                                result))
        return true;
    return QWidget::nativeEvent(eventType, message, result);
}

QSize ViewportPanel::sizeHint() const { return QSize(640, 360); }

QSize ViewportPanel::minimumSizeHint() const { return QSize(1, 1); }

QPaintEngine *ViewportPanel::paintEngine() const { return nullptr; }

void ViewportPanel::setRuntimeStartupEnabled(bool enabled) {
    runtimeStartupEnabled = enabled;
    if (runtimeStartupEnabled)
        scheduleRuntimeStart();
}

void ViewportPanel::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    if (runtimeStarting || runtimeFrameInProgress || runtimeImportInProgress ||
        shuttingDown)
        return;
    if (playbackState == 1)
        captureRuntimeInput();
    if (runtimeContext != nullptr) {
        runtimeContext->setEditorPathTracingPreview(pbrPreview);
        runtimeContext->setEditorShadingMode(shadingMode);
        scheduleFrame();
        return;
    }
    if (runtimeStartupEnabled)
        scheduleRuntimeStart();
}

void ViewportPanel::hideEvent(QHideEvent *event) {
    releaseRuntimeInput();
    frameTimer->stop();
    QWidget::hideEvent(event);
}

void ViewportPanel::closeEvent(QCloseEvent *event) {
    shutdownRuntime();
    QWidget::closeEvent(event);
}

void ViewportPanel::acceptAssetDrag(QDropEvent *event) {
    if (event->mimeData()->hasUrls()) {
        const QString suffix =
            QFileInfo(event->mimeData()->urls().constFirst().toLocalFile())
                .suffix()
                .toLower();
        const bool model = editor::isModelAssetPath(
            event->mimeData()->urls().constFirst().toLocalFile());
        if (model || (selectedRuntimeObjectId() >= 0 &&
                      (suffix == "amat" || suffix == "material" ||
                       suffix == "ts" || suffix == "js" || suffix == "wav" ||
                       suffix == "mp3" || suffix == "ogg" || suffix == "flac" ||
                       suffix == "m4a" || suffix == "aac"))) {
            event->acceptProposedAction();
            return;
        }
    }
    event->ignore();
}

void ViewportPanel::dragEnterEvent(QDragEnterEvent *event) {
    acceptAssetDrag(event);
}

void ViewportPanel::dragMoveEvent(QDragMoveEvent *event) {
    acceptAssetDrag(event);
}

void ViewportPanel::dropEvent(QDropEvent *event) {
    const QString path =
        event->mimeData()->hasUrls()
            ? event->mimeData()->urls().constFirst().toLocalFile()
            : QString();
    if (editor::isModelAssetPath(path) && importRuntimeModel(path)) {
        event->acceptProposedAction();
        return;
    }
    const int objectId = selectedRuntimeObjectId();
    if (objectId >= 0 && event->mimeData()->hasUrls() &&
        attachRuntimeAsset(
            objectId, event->mimeData()->urls().constFirst().toLocalFile())) {
        event->acceptProposedAction();
        emit runtimeObjectActivated(objectId);
        return;
    }
    event->ignore();
}

void ViewportPanel::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    if (runtimeContext == nullptr && runtimeStartupEnabled) {
        scheduleRuntimeStart();
        return;
    }
    resizeTimer->start();
}

void ViewportPanel::scheduleFrame() {
    if (shuttingDown)
        return;
    const QScreen *display = screen();
    const double rate =
        display != nullptr ? std::max(30.0, display->refreshRate()) : 60.0;
    const bool active =
        QGuiApplication::applicationState() == Qt::ApplicationActive;
    const int period =
        active ? std::max(2, static_cast<int>(1000.0 / rate) - 1) : 33;
    const int elapsed =
        frameClock.isValid() ? static_cast<int>(frameClock.elapsed()) : period;
    frameTimer->start(std::clamp(period - elapsed, 1, period));
}

void ViewportPanel::scheduleRuntimeStart() {
    if (shuttingDown || runtimeStarting || !runtimeStartupEnabled ||
        runtimeContext != nullptr || runtimeStartQueued ||
        width() <= 1 || height() <= 1) {
        return;
    }
    runtimeStartQueued = true;
    QTimer::singleShot(0, this, [this] {
        runtimeStartQueued = false;
        if (shuttingDown || runtimeStarting || !runtimeStartupEnabled) {
            return;
        }
        if (runtimeContext == nullptr && width() > 1 && height() > 1) {
            startRuntime();
        }
    });
}

void ViewportPanel::shutdownRuntime() {
    shuttingDown = true;
    runtimeStartQueued = false;
    if (resizeTimer != nullptr)
        resizeTimer->stop();
    if (scriptProcess != nullptr) {
        scriptProcess->disconnect(this);
        scriptProcess->kill();
        scriptProcess->waitForFinished(2000);
        scriptProcess = nullptr;
    }
    stopRuntime();
}

void ViewportPanel::mousePressEvent(QMouseEvent *event) {
    setFocus(Qt::MouseFocusReason);
    if (routeRuntimeInputEvent(event))
        return;
    if (keyboardTransformActive && (event->button() == Qt::LeftButton ||
                                    event->button() == Qt::RightButton)) {
        finishKeyboardTransform(event->button() == Qt::LeftButton);
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton &&
        event->modifiers().testFlag(Qt::AltModifier)) {
        leftDragRuntimeButton = runtimeMouseButton(
            event->modifiers().testFlag(Qt::ShiftModifier)
                ? Qt::RightButton : Qt::MiddleButton);
        leftPointerMoved = false;
        sendPointerEvent(0, static_cast<float>(event->position().x()),
                         static_cast<float>(event->position().y()),
                         leftDragRuntimeButton);
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton && terrainBrush && runtimeContext &&
        playbackState == 0 && !selectedTerrainLayers().isEmpty()) {
        terrainStroke = std::make_unique<TerrainStroke>(TerrainStroke{selectedRuntimeObjectId()});
        terrainBrush->flattenHeight.reset();
        updateTerrainBrush(event->position(), true);
        terrainBrushTimer->start();
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton) {
        leftDragRuntimeButton = 0;
        leftPointerMoved = false;
        const int selected = selectedRuntimeObjectId();
        transformUndoBefore = findSnapshotObject(
            sceneObject
                .value("objects")
                .toArray(),
            selected);
    }
    int pointerButton = runtimeMouseButton(event->button());
    if (event->button() == Qt::RightButton) {
        rightDragRuntimeButton = event->modifiers().testFlag(Qt::ShiftModifier)
                                     ? runtimeMouseButton(Qt::RightButton)
                                     : runtimeMouseButton(Qt::MiddleButton);
        pointerButton = rightDragRuntimeButton;
    } else if (event->button() == Qt::MiddleButton) {
        middleDragRuntimeButton = event->modifiers().testFlag(Qt::ShiftModifier)
                                      ? runtimeMouseButton(Qt::RightButton)
                                      : runtimeMouseButton(Qt::MiddleButton);
        pointerButton = middleDragRuntimeButton;
    }
    sendPointerEvent(0, static_cast<float>(event->position().x()),
                     static_cast<float>(event->position().y()), pointerButton);
    if (event->button() == Qt::LeftButton && runtimeContext != nullptr) {
        emit runtimeObjectActivated(runtimeContext->selectedObjectId());
    }
    event->accept();
}

void ViewportPanel::mouseMoveEvent(QMouseEvent *event) {
    if (routeRuntimeInputEvent(event))
        return;
    if (terrainStroke != nullptr && event->buttons().testFlag(Qt::LeftButton)) {
        const auto start = terrainPointer;
        const auto delta = event->position() - start;
        const auto samples = std::clamp(
            static_cast<int>(std::ceil(std::hypot(delta.x(), delta.y()) / 12.0)), 1, 24);
        for (int i = 1; i <= samples; ++i)
            updateTerrainBrush(start + delta * (static_cast<double>(i) / samples), true);
        event->accept();
        return;
    }
    if (terrainBrush && event->buttons() == Qt::NoButton && !keyboardTransformActive)
        updateTerrainBrush(event->position(), false);
    if (leftDragRuntimeButton != 0 &&
        event->buttons().testFlag(Qt::LeftButton)) {
        sendPointerEvent(1, static_cast<float>(event->position().x()),
                         static_cast<float>(event->position().y()),
                         leftDragRuntimeButton);
        event->accept();
        return;
    }
    if (event->buttons().testFlag(Qt::LeftButton))
        leftPointerMoved = true;
    sendPointerEvent(1, static_cast<float>(event->position().x()),
                     static_cast<float>(event->position().y()),
                     activeRuntimeMouseButton(event->buttons(),
                                              rightDragRuntimeButton,
                                              middleDragRuntimeButton));
    if (keyboardTransformActive) {
        const QRect bounds(mapToGlobal(QPoint(0, 0)), size());
        QPoint cursor = event->globalPosition().toPoint();
        bool wrapped = false;
        if (cursor.x() <= bounds.left() + 2) {
            cursor.setX(bounds.right() - 3);
            wrapped = true;
        } else if (cursor.x() >= bounds.right() - 2) {
            cursor.setX(bounds.left() + 3);
            wrapped = true;
        }
        if (cursor.y() <= bounds.top() + 2) {
            cursor.setY(bounds.bottom() - 3);
            wrapped = true;
        } else if (cursor.y() >= bounds.bottom() - 2) {
            cursor.setY(bounds.top() + 3);
            wrapped = true;
        }
        if (wrapped)
            QCursor::setPos(cursor);
    }
    event->accept();
}

void ViewportPanel::mouseReleaseEvent(QMouseEvent *event) {
    if (routeRuntimeInputEvent(event))
        return;
    if (event->button() == Qt::LeftButton && terrainStroke != nullptr) {
        finishTerrainStroke();
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton && leftDragRuntimeButton != 0) {
        sendPointerEvent(2, static_cast<float>(event->position().x()),
                         static_cast<float>(event->position().y()),
                         leftDragRuntimeButton);
        leftDragRuntimeButton = 0;
        leftPointerMoved = false;
        event->accept();
        return;
    }
    const int pointerButton = event->button() == Qt::RightButton
                                  ? rightDragRuntimeButton
                              : event->button() == Qt::MiddleButton
                                  ? middleDragRuntimeButton
                                  : runtimeMouseButton(event->button());
    sendPointerEvent(2, static_cast<float>(event->position().x()),
                     static_cast<float>(event->position().y()), pointerButton);
    if (event->button() == Qt::LeftButton && leftPointerMoved &&
        runtimeContext != nullptr && selectedRuntimeObjectId() >= 0) {
        const int selected = selectedRuntimeObjectId();
        markSceneEdited();
        pushTransformUndo(selected, transformUndoBefore);
        transformUndoBefore = {};
        emit runtimeObjectActivated(selected);
    }
    leftPointerMoved = false;
    if (event->button() == Qt::RightButton)
        rightDragRuntimeButton = 0;
    if (event->button() == Qt::MiddleButton)
        middleDragRuntimeButton = 0;
    event->accept();
}

void ViewportPanel::wheelEvent(QWheelEvent *event) {
    if (routeRuntimeInputEvent(event))
        return;
    if (runtimeContext == nullptr) {
        QWidget::wheelEvent(event);
        return;
    }
    if (keyboardTransformActive || shuttingDown) {
        event->accept();
        return;
    }
    const bool trackpad = !event->pixelDelta().isNull() ||
        event->phase() != Qt::NoScrollPhase ||
        (event->pointingDevice() != nullptr &&
         event->pointingDevice()->type() == QInputDevice::DeviceType::TouchPad);
    const QPointF delta = !event->pixelDelta().isNull()
                              ? QPointF(event->pixelDelta())
                              : QPointF(event->angleDelta()) / 8.0;
    if (trackpad && !event->modifiers().testFlag(Qt::ControlModifier)) {
        navigateTrackpad(delta, event->modifiers().testFlag(Qt::ShiftModifier));
    } else {
        const float zoom = !event->pixelDelta().isNull()
                               ? static_cast<float>(delta.y()) / 40.0f
                               : static_cast<float>(event->angleDelta().y()) / 120.0f;
        runtimeContext->editorScrollEvent(zoom, widgetScale(this));
    }
    event->accept();
}

void ViewportPanel::navigateTrackpad(const QPointF &delta, bool pan) {
    if (delta.isNull() || runtimeContext == nullptr || playbackState != 0 ||
        keyboardTransformActive || shuttingDown ||
        QApplication::mouseButtons() != Qt::NoButton) {
        return;
    }
    setFocus(Qt::OtherFocusReason);
    const int button = runtimeMouseButton(pan ? Qt::RightButton : Qt::MiddleButton);
    const float x = static_cast<float>(width()) * 0.5f;
    const float y = static_cast<float>(height()) * 0.5f;
    const float endX = x + static_cast<float>(delta.x());
    const float endY = y + static_cast<float>(delta.y());
    sendPointerEvent(0, x, y, button);
    sendPointerEvent(1, endX, endY, button);
    sendPointerEvent(2, endX, endY, button);
}

void ViewportPanel::keyPressEvent(QKeyEvent *event) {
    if (routeRuntimeInputEvent(event))
        return;
    if (!event->isAutoRepeat() && runtimeContext != nullptr &&
        playbackState == 0) {
        if (event->key() == Qt::Key_0 &&
            event->modifiers().testFlag(Qt::KeypadModifier)) {
            toggleCameraFocus();
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_Escape && isCameraFocused()) {
            setCameraFocused(false);
            event->accept();
            return;
        }
        if (keyboardTransformActive) {
            if (event->key() == Qt::Key_Escape) {
                finishKeyboardTransform(false);
                event->accept();
                return;
            }
            if (event->key() == Qt::Key_Return ||
                event->key() == Qt::Key_Enter) {
                finishKeyboardTransform(true);
                event->accept();
                return;
            }
            if (event->key() == Qt::Key_X || event->key() == Qt::Key_Y ||
                event->key() == Qt::Key_Z) {
                updateKeyboardTransformAxes(
                    event->key(),
                    event->modifiers().testFlag(Qt::ShiftModifier));
                event->accept();
                return;
            }
        } else if (event->key() == Qt::Key_X &&
                   selectedRuntimeObjectId() >= 0) {
            deleteRuntimeObject(selectedRuntimeObjectId());
            event->accept();
            return;
        } else if (event->key() == Qt::Key_G || event->key() == Qt::Key_R ||
                   event->key() == Qt::Key_S) {
            beginKeyboardTransform(event->key() == Qt::Key_G   ? 1
                                   : event->key() == Qt::Key_R ? 2
                                                               : 3);
            event->accept();
            return;
        }
    }
    const int key = editorCameraKey(event->key());
    if (event->isAutoRepeat()) {
        if (key >= 0) {
            event->accept();
            return;
        }
        QWidget::keyPressEvent(event);
        return;
    }
    if (runtimeContext != nullptr && key >= 0) {
        runtimeContext->editorKeyEvent(key, true);
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void ViewportPanel::keyReleaseEvent(QKeyEvent *event) {
    if (routeRuntimeInputEvent(event))
        return;
    const int key = editorCameraKey(event->key());
    if (event->isAutoRepeat()) {
        if (key >= 0) {
            event->accept();
            return;
        }
        QWidget::keyReleaseEvent(event);
        return;
    }
    if (runtimeContext != nullptr && key >= 0) {
        runtimeContext->editorKeyEvent(key, false);
        event->accept();
        return;
    }
    QWidget::keyReleaseEvent(event);
}

void ViewportPanel::startRuntime() {
    if (shuttingDown || runtimeStarting || runtimeContext != nullptr ||
        width() <= 1 || height() <= 1) {
        return;
    }
    QScopedValueRollback<bool> startupGuard(runtimeStarting, true);
    const auto startupTimerGuard = qScopeGuard([this] {
        if (!shuttingDown && runtimeContext != nullptr && isVisible())
            scheduleFrame();
    });
#if defined(METAL) || defined(VULKAN)
    const std::string runtimeProjectFile = projectFile.toUtf8().toStdString();
    if (runtimeProjectFile.empty()) {
        qWarning() << "Atlas viewport runtime project file is not configured";
        emit runtimeErrorOccurred("Runtime project file is not configured");
        emit runtimeStartupFinished(false,
                                    "Runtime project file is not configured");
        return;
    }

    void *nativeView =
        reinterpret_cast<void *>(static_cast<quintptr>(winId()));
    if (nativeView == nullptr) {
        qWarning() << "Atlas viewport could not resolve a native view";
        emit runtimeErrorOccurred("Viewport native surface is unavailable");
        emit runtimeStartupFinished(false,
                                    "Viewport native surface is unavailable");
        return;
    }

    try {
        emit runtimeLoadingStarted();
        emit runtimeLoadingStatusChanged("Loading assets...");
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        if (shuttingDown)
            return;
#ifdef METAL
        runtimeContext =
            runtime::makeContextForMetalView(runtimeProjectFile, nativeView);
#else
        opal::NativeWindowType nativeWindowType =
            opal::NativeWindowType::None;
#ifdef Q_OS_WIN
        nativeWindowType = opal::NativeWindowType::Win32;
#elif defined(Q_OS_LINUX)
        const QString platform = QGuiApplication::platformName().toLower();
        const auto ensureVideoDriver = [](const char *driver) {
            if (SDL_WasInit(SDL_INIT_VIDEO) != 0) {
                if (QString::fromLatin1(SDL_GetCurrentVideoDriver()) !=
                    QString::fromLatin1(driver)) {
                    throw std::runtime_error(
                        "The SDL video driver does not match the Qt viewport");
                }
            } else if (!SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, driver,
                                                SDL_HINT_OVERRIDE)) {
                throw std::runtime_error(
                    "The SDL video driver could not match the Qt viewport");
            }
        };
        if (platform.contains("wayland")) {
            ensureVideoDriver("wayland");
            auto *wayland =
                qGuiApp
                    ->nativeInterface<QNativeInterface::QWaylandApplication>();
            void *display = wayland != nullptr ? wayland->display() : nullptr;
            const SDL_PropertiesID properties = SDL_GetGlobalProperties();
            bool sharedDisplay = display != nullptr && properties != 0;
            if (sharedDisplay && SDL_WasInit(SDL_INIT_VIDEO) != 0) {
                sharedDisplay =
                    SDL_GetPointerProperty(
                        properties,
                        SDL_PROP_GLOBAL_VIDEO_WAYLAND_WL_DISPLAY_POINTER,
                        nullptr) == display;
            } else if (sharedDisplay) {
                sharedDisplay = SDL_SetPointerProperty(
                    properties,
                    SDL_PROP_GLOBAL_VIDEO_WAYLAND_WL_DISPLAY_POINTER, display);
            }
            if (!sharedDisplay) {
                throw std::runtime_error(
                    "The Wayland display could not be shared with Vulkan");
            }
            nativeWindowType = opal::NativeWindowType::Wayland;
        } else if (platform.contains("xcb") || platform.contains("x11")) {
            ensureVideoDriver("x11");
            nativeWindowType = opal::NativeWindowType::X11;
        }
#endif
        if (nativeWindowType == opal::NativeWindowType::None) {
            throw std::runtime_error(
                "The active Qt platform cannot provide a Vulkan viewport");
        }
        runtimeContext = runtime::makeContextForNativeWindow(
            runtimeProjectFile, nativeView, nativeWindowType);
#endif
#ifdef Q_OS_WIN
        setAcceptDrops(false);
        setAcceptDrops(true);
#endif
        QPointer<ViewportPanel> runtimeOwner(this);
        runtimeContext->errorReporter =
            [runtimeOwner](const std::string &error) {
                if (runtimeOwner != nullptr) {
                    emit runtimeOwner->runtimeErrorOccurred(
                        QString::fromUtf8(error.c_str()));
                }
            };
        runtimeContext->modelImportProgress = [this](
                                                  float value,
                                                  const std::string &status) {
            const int percentage = std::clamp(
                static_cast<int>(std::round(value * 100.0f)), 0, 100);
            emit runtimeLoadingStatusChanged(
                QString::fromStdString(status) +
                QStringLiteral("... %1%").arg(percentage));
            QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        };
        runtimeContext->loadProject();
        if (!sceneToRestore.isEmpty() && QFileInfo::exists(sceneToRestore))
            runtimeContext->config.mainScene =
                std::exchange(sceneToRestore, {}).toStdString();
        runtimeContext->setEditorControlsEnabled(true);
        runtimeContext->setEditorSimulationEnabled(false);
        runtimeContext->setEditorControlMode(0);
        runtimeContext->setEditorShadingMode(shadingMode);
        runtimeContext->setEditorPathTracingPreview(pbrPreview);
        resizeRuntime();
        emit runtimeAvailabilityChanged(true);
        emit cameraFocusChanged(false);
        playbackState = 0;
        emit playbackStateChanged(playbackState);
        emit runtimeLoadingStatusChanged("Preparing viewport...");
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        if (shuttingDown)
            return;
        if (!stepRuntime(true))
            throw std::runtime_error("The viewport was unavailable for its first frame");
        refreshSceneSnapshot();
        if (!selectionToRestore.isEmpty()) {
                        const QJsonObject restored = findSnapshotObjectByName(
                sceneObject.value("objects").toArray(),
                selectionToRestore);
            const int restoredId = restored.value("id").toInt(-1);
            selectionToRestore.clear();
            if (restoredId >= 0 &&
                runtimeContext->selectObject(restoredId, false)) {
                refreshSceneSnapshot();
                emit runtimeObjectActivated(restoredId);
            }
        }
        emit sceneOpened(currentRuntimeScene());
        emit runtimeLoadingFinished();
        emit runtimeStartupFinished(true, {});
    } catch (const std::exception &error) {
        const QString message = QString::fromUtf8(error.what());
        qWarning().noquote()
            << QStringLiteral("Failed to start Atlas viewport runtime: %1")
                   .arg(message);
        emit runtimeErrorOccurred(message);
        stopRuntime();
        emit runtimeLoadingFinished();
        emit runtimeStartupFinished(false, message);
    } catch (...) {
        qWarning() << "Failed to start Atlas viewport runtime";
        emit runtimeErrorOccurred("Runtime initialization failed");
        stopRuntime();
        emit runtimeLoadingFinished();
        emit runtimeStartupFinished(false, "Runtime initialization failed");
    }
#else
    qWarning() << "Atlas viewport runtime embedding requires Metal or Vulkan";
    emit runtimeErrorOccurred("Runtime embedding requires Metal or Vulkan");
    emit runtimeStartupFinished(false,
                                "Runtime embedding requires Metal or Vulkan");
#endif
}

void ViewportPanel::stopRuntime() {
    finishTerrainStroke();
    clearTerrainPreview();
    releaseRuntimeInput();
    if (frameTimer != nullptr) {
        frameTimer->stop();
    }
    if (runtimeImportInProgress)
        return;
    if (runtimeContext == nullptr) {
        return;
    }
    flushSceneEdits();
    auto context = std::move(runtimeContext);
    lastSceneSnapshot.clear();
    sceneObject = {};
    objectAliases.clear();
    editedAliases.clear();
    playIds.clear();
    if (undoStack != nullptr)
        undoStack->clear();
    emit runtimeAvailabilityChanged(false);
    emit cameraFocusChanged(false);
    playbackState = 0;
    emit playbackStateChanged(playbackState);
    try {
        context->end();
    } catch (const std::exception &error) {
        qWarning().noquote()
            << QStringLiteral("Failed to stop Atlas viewport runtime: %1")
                   .arg(QString::fromUtf8(error.what()));
    } catch (...) {
        qWarning() << "Failed to stop Atlas viewport runtime";
    }
    context.reset();
#ifdef Q_OS_WIN
    if (!shuttingDown) {
        setAcceptDrops(false);
        setAcceptDrops(true);
    }
#endif
    runtimeWidth = 0;
    runtimeHeight = 0;
    runtimeScale = 0.0f;
    snapshotTimer.invalidate();
    frameRateTimer.invalidate();
}

bool ViewportPanel::stepRuntime(bool allowDuringStartup) {
    if (runtimeContext == nullptr || runtimeFrameInProgress ||
        runtimeImportInProgress || shuttingDown ||
        (runtimeStarting && !allowDuringStartup)) {
        return false;
    }
    runtimeFrameInProgress = true;
    const auto frameGuard = qScopeGuard([this] {
        runtimeFrameInProgress = false;
        if (runtimeReloadPending && !shuttingDown) {
            runtimeReloadPending = false;
            QTimer::singleShot(0, this, &ViewportPanel::reloadRuntime);
        } else if (sceneRestartPending && !shuttingDown) {
            sceneRestartPending = false;
            QTimer::singleShot(0, this, &ViewportPanel::restartScene);
        }
        if (runtimeResizePending && !shuttingDown) {
            runtimeResizePending = false;
            resizeTimer->start();
        }
    });
    if (!pollCapturedRuntimeInput())
        return false;
    try {
        if (!runtimeContext->stepFrame()) {
            if (allowDuringStartup)
                throw std::runtime_error(
                    "The viewport runtime stopped before presenting its first frame");
            emit runtimeErrorOccurred(
                "The viewport runtime stopped unexpectedly");
            stopRuntime();
            return false;
        }
        if (allowDuringStartup) {
            runtimeContext->window->waitForRendering();
            qInfo() << "Atlas viewport first GPU frame completed";
        }
        if (playbackState == 1 &&
            (!snapshotTimer.isValid() ||
             snapshotTimer.elapsed() >= RuntimeSnapshotIntervalMs)) {
            refreshSceneSnapshot();
        }
        if (!frameRateTimer.isValid() ||
            frameRateTimer.elapsed() >= RuntimeFrameRateIntervalMs) {
            emit frameRateChanged(runtimeContext->frameRate());
            frameRateTimer.restart();
        }
        return true;
    } catch (const std::exception &error) {
        if (allowDuringStartup)
            throw;
        const QString message = QString::fromUtf8(error.what());
        qWarning().noquote()
            << QStringLiteral("Atlas viewport runtime frame failed: %1")
                   .arg(message);
        emit runtimeErrorOccurred(message);
        stopRuntime();
        return false;
    } catch (...) {
        if (allowDuringStartup)
            throw;
        qWarning() << "Atlas viewport runtime frame failed";
        emit runtimeErrorOccurred("The viewport runtime frame failed");
        stopRuntime();
        return false;
    }
}

bool ViewportPanel::pollCapturedRuntimeInput() {
    if (!runtimeInputCaptured || playbackState != 1 ||
        runtimeContext == nullptr)
        return true;
#ifdef Q_OS_MACOS
    constexpr CGEventSourceStateID state =
        kCGEventSourceStateCombinedSessionState;
    if (CGEventSourceKeyState(state, 53)) {
        stopRuntimePlayback();
        return false;
    }
    for (CGKeyCode keyCode = 0; keyCode < 128; ++keyCode) {
        const int key = runtimeKeyFromMacVirtualKey(keyCode);
        if (key < 0 || key == static_cast<int>(Key::Escape))
            continue;
        runtimeContext->editorRuntimeKeyEvent(
            key, CGEventSourceKeyState(state, keyCode));
    }
    runtimeContext->editorRuntimeMouseButtonEvent(
        CGEventSourceButtonState(state, kCGMouseButtonLeft) ? 0 : 2,
        static_cast<int>(MouseButton::Left));
    runtimeContext->editorRuntimeMouseButtonEvent(
        CGEventSourceButtonState(state, kCGMouseButtonRight) ? 0 : 2,
        static_cast<int>(MouseButton::Right));
    runtimeContext->editorRuntimeMouseButtonEvent(
        CGEventSourceButtonState(state, kCGMouseButtonCenter) ? 0 : 2,
        static_cast<int>(MouseButton::Middle));
    const auto counters = runtimeMouseCounters();
    if (counters != runtimeMouseEventCounters) {
        runtimeMouseEventCounters = counters;
        std::int32_t deltaX = 0;
        std::int32_t deltaY = 0;
        CGGetLastMouseDelta(&deltaX, &deltaY);
        if (deltaX != 0 || deltaY != 0) {
            runtimeContext->editorRuntimeMouseMove(
                static_cast<float>(width()) * 0.5f,
                static_cast<float>(height()) * 0.5f,
                static_cast<float>(deltaX), static_cast<float>(-deltaY));
        }
    }
#endif
    return true;
}

void ViewportPanel::resizeRuntime() {
    if (runtimeImportInProgress) {
        runtimeResizePending = true;
        return;
    }
    if (runtimeContext == nullptr) {
        return;
    }
    const int nextWidth = std::max(1, width());
    const int nextHeight = std::max(1, height());
    const float nextScale = widgetScale(this);
    if (nextWidth == runtimeWidth && nextHeight == runtimeHeight &&
        std::abs(nextScale - runtimeScale) <= 0.0001f) {
        return;
    }
    try {
        runtimeContext->resize(nextWidth, nextHeight, nextScale);
        runtimeWidth = nextWidth;
        runtimeHeight = nextHeight;
        runtimeScale = nextScale;
    } catch (const std::exception &error) {
        const QString message = QString::fromUtf8(error.what());
        qWarning().noquote()
            << QStringLiteral("Atlas viewport resize failed: %1")
                   .arg(message);
        emit runtimeErrorOccurred(message);
    } catch (...) {
        qWarning() << "Atlas viewport resize failed";
        emit runtimeErrorOccurred("The viewport runtime could not be resized");
    }
}

void ViewportPanel::sendPointerEvent(int action, float x, float y, int button) {
    if (keyboardTransformActive && action == 1 && button == 0)
        button = 1;
    if (runtimeContext == nullptr || button == 0) {
        return;
    }
    const float flippedY = static_cast<float>(height()) - y;
    runtimeContext->editorPointerEvent(action, x, flippedY, button,
                                       widgetScale(this));
}

QStringList ViewportPanel::selectedTerrainLayers() const {
    QStringList names;
    if (runtimeContext) {
        for (const auto &name : runtimeContext->terrainLayerNames(selectedRuntimeObjectId()))
            names.append(QString::fromStdString(name));
    }
    return names;
}

void ViewportPanel::setTerrainBrush(int mode, float radius, float strength, int layer) {
    if (mode < 0 || mode > static_cast<int>(TerrainBrushMode::Erase)) {
        finishTerrainStroke();
        terrainBrush.reset();
        clearTerrainPreview();
        return;
    }
    const auto brushMode = static_cast<TerrainBrushMode>(mode);
    const auto brushLayer = static_cast<uint32_t>(std::max(layer, 0));
    if (terrainBrush && terrainBrush->mode == brushMode && terrainBrush->radius == radius &&
        terrainBrush->strength == strength && terrainBrush->layer == brushLayer)
        return;

    finishTerrainStroke();
    terrainBrush = std::make_unique<TerrainBrush>(
        TerrainBrush{brushMode, radius, strength, brushLayer, std::nullopt});
    clearTerrainPreview();
}

void ViewportPanel::updateTerrainBrush(const QPointF &position, bool apply) {
    terrainPointer = position;
    if (!runtimeContext || !terrainBrush || playbackState != 0 ||
        !QRectF(rect()).contains(position)) {
        clearTerrainPreview();
        return;
    }

    const int selected = selectedRuntimeObjectId();
    if (terrainPreviewId != selected)
        clearTerrainPreview();
    if (selected < 0 || (apply && (!terrainStroke || selected != terrainStroke->objectId)))
        return;

    terrainPreviewId = selected;
    runtimeContext->terrainBrush(
        selected, static_cast<float>(position.x()),
        static_cast<float>(height() - position.y()), *terrainBrush,
        apply ? &terrainStroke->before : nullptr, apply ? &terrainStroke->after : nullptr);
}

void ViewportPanel::clearTerrainPreview() {
    if (runtimeContext && terrainPreviewId >= 0)
        runtimeContext->clearTerrainBrush(terrainPreviewId);
    terrainPreviewId = -1;
}

void ViewportPanel::finishTerrainStroke() {
    if (!terrainStroke)
        return;

    terrainBrushTimer->stop();
    auto stroke = std::move(terrainStroke);
    for (auto edit = stroke->after.begin(); edit != stroke->after.end();) {
        if (stroke->before.at(edit.key()) == edit.value()) {
            stroke->before.erase(edit.key());
            edit = stroke->after.erase(edit);
        } else {
            ++edit;
        }
    }
    if (!stroke->after.empty() && runtimeContext) {
        const auto toObject = [](const json &patch) {
            return QJsonDocument::fromJson(QByteArray::fromStdString(patch.dump())).object();
        };
        undoStack->push(new RuntimePropertyCommand(
            this, stroke->objectId, "terrainStroke", -1, "/terrainEdits",
            toObject(stroke->before), toObject(stroke->after)));
    }
}

bool ViewportPanel::selectRuntimeObject(int id, bool focusCamera) {
    if (id != selectedRuntimeObjectId()) {
        finishTerrainStroke();
        clearTerrainPreview();
    }
    if (runtimeContext == nullptr ||
        !runtimeContext->selectObject(id, focusCamera)) {
        return false;
    }
    refreshSceneSnapshot();
    if (id >= 0) {
        setFocus(Qt::OtherFocusReason);
    }
    return true;
}

bool ViewportPanel::setCameraFocused(bool focused) {
    if (runtimeContext == nullptr || playbackState != 0 ||
        !runtimeContext->setEditorCameraFocused(focused)) {
        return false;
    }
    emit cameraFocusChanged(focused);
    setFocus(Qt::OtherFocusReason);
    return true;
}

void ViewportPanel::toggleCameraFocus() {
    setCameraFocused(!isCameraFocused());
}

bool ViewportPanel::isCameraFocused() const {
    return runtimeContext != nullptr && runtimeContext->isEditorCameraFocused();
}

bool ViewportPanel::focusRuntimeObjects(const QList<int> &ids) {
    if (runtimeContext == nullptr || ids.isEmpty())
        return false;
    std::vector<int> runtimeIds;
    runtimeIds.reserve(static_cast<std::size_t>(ids.size()));
    for (int id : ids)
        runtimeIds.push_back(id);
    return runtimeContext->focusObjects(runtimeIds);
}

bool ViewportPanel::renameRuntimeObject(int id, const QString &name) {
    if (playbackState != 0)
        return false;
    const QJsonObject object =
        findSnapshotObject(sceneObject
                               .value("objects")
                               .toArray(),
                           id);
    const QString previous = object.value("name").toString();
    if (previous.isEmpty() || previous == name) {
        return previous == name;
    }
    undoStack->push(new RuntimeRenameCommand(this, id, previous, name));
    return true;
}

bool ViewportPanel::renameRuntimeObjectDirect(int id, const QString &name) {
    if (runtimeContext == nullptr || playbackState != 0 ||
        !runtimeContext->renameObject(id, name.toUtf8().toStdString())) {
        return false;
    }
    markSceneEdited();
    return true;
}

bool ViewportPanel::setRuntimeObjectProperty(int id, const QString &component,
                                             int componentIndex,
                                             const QString &propertyPath,
                                             const QJsonValue &value) {
    if (playbackState != 0)
        return false;
    const QJsonValue previous =
        runtimeObjectProperty(id, component, componentIndex, propertyPath);
    if (previous.isUndefined()) {
        return applyRuntimeObjectProperty(id, component, componentIndex,
                                          propertyPath, value);
    }
    if (previous == value) {
        return true;
    }
    undoStack->push(new RuntimePropertyCommand(
        this, id, component, componentIndex, propertyPath, previous, value));
    return true;
}

bool ViewportPanel::setRuntimeSceneProperty(const QString &section, int index,
                                            const QString &propertyPath,
                                            const QJsonValue &value) {
    if (runtimeContext == nullptr || playbackState != 0 || section.isEmpty()) {
        return false;
    }
    QJsonArray wrapper;
    wrapper.append(value);
    const QByteArray payload =
        QJsonDocument(wrapper).toJson(QJsonDocument::Compact);
    try {
        const json parsed = json::parse(payload.constData());
        if (!parsed.is_array() || parsed.empty() ||
            !runtimeContext->setSceneProperty(section.toStdString(), index,
                                              propertyPath.toStdString(),
                                              parsed.front())) {
            return false;
        }
    } catch (const json::exception &) {
        return false;
    }
    markSceneEdited();
    return true;
}

bool ViewportPanel::setRuntimePropertySync(const QJsonObject &target,
                                           const QJsonObject &source) {
    if (runtimeContext == nullptr || playbackState != 0 || target.isEmpty() ||
        source.isEmpty()) {
        return false;
    }
    try {
        const json parsedTarget = json::parse(
            QJsonDocument(target).toJson(QJsonDocument::Compact).constData());
        const json parsedSource = json::parse(
            QJsonDocument(source).toJson(QJsonDocument::Compact).constData());
        if (!runtimeContext->setPropertySync(parsedTarget, parsedSource)) {
            return false;
        }
    } catch (const json::exception &) {
        return false;
    }
    markSceneEdited();
    return true;
}

bool ViewportPanel::clearRuntimePropertySync(const QJsonObject &target) {
    if (runtimeContext == nullptr || playbackState != 0 || target.isEmpty())
        return false;
    try {
        const json parsedTarget = json::parse(
            QJsonDocument(target).toJson(QJsonDocument::Compact).constData());
        if (!runtimeContext->clearPropertySync(parsedTarget)) {
            return false;
        }
    } catch (const json::exception &) {
        return false;
    }
    markSceneEdited();
    return true;
}

bool ViewportPanel::generateRuntimeSoftbodyMesh(int id, int componentIndex) {
    if (runtimeContext == nullptr || playbackState != 0)
        return false;
    frameTimer->stop();
    emit runtimeLoadingStarted();
    emit runtimeLoadingStatusChanged("Generating tetrahedra...");
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    bool generated = false;
    try {
        generated = runtimeContext->generateSoftbodyMesh(id, componentIndex);
    } catch (const std::exception &error) {
        emit runtimeErrorOccurred(QString::fromUtf8(error.what()));
    }
    emit runtimeLoadingFinished();
    if (isVisible())
        scheduleFrame();
    return generated;
}

bool ViewportPanel::applyRuntimeObjectProperty(int id, const QString &component,
                                               int componentIndex,
                                               const QString &propertyPath,
                                               const QJsonValue &value) {
    if (runtimeContext == nullptr || playbackState != 0) {
        return false;
    }
    QJsonArray wrapper;
    wrapper.append(value);
    const QByteArray payload =
        QJsonDocument(wrapper).toJson(QJsonDocument::Compact);
    try {
        const json parsed = json::parse(payload.constData());
        if (!parsed.is_array() || parsed.empty() ||
            !runtimeContext->setObjectProperty(
                id, component.toStdString(), componentIndex,
                propertyPath.toStdString(), parsed.front())) {
            return false;
        }
    } catch (const json::exception &) {
        return false;
    }
    markSceneEdited();
    return true;
}

int ViewportPanel::addRuntimeObjectComponent(int id, const QString &type,
                                             const QJsonObject &properties) {
    if (runtimeContext == nullptr || playbackState != 0 || type.isEmpty()) {
        return -1;
    }
    QJsonObject definition = properties;
    definition.insert("type", type);
    if (type.toLower().remove('_').remove('-') == "rigidbody") {
        QJsonObject collider = definition.value("collider").toObject();
        collider.insert("inheritObjectSize", true);
        definition.insert("collider", collider);
    }
    const QByteArray payload =
        QJsonDocument(definition).toJson(QJsonDocument::Compact);
    try {
        const json parsed = json::parse(payload.constData());
        const int index = runtimeContext->addObjectComponent(id, parsed);
        if (index >= 0) {
            markSceneEdited();
        }
        return index;
    } catch (const json::exception &) {
        return -1;
    }
}

bool ViewportPanel::removeRuntimeObjectComponent(int id, int componentIndex) {
    if (runtimeContext == nullptr || playbackState != 0 ||
        !runtimeContext->removeObjectComponent(id, componentIndex) ||
        !runtimeContext->saveCurrentScene()) {
        return false;
    }
    refreshSceneSnapshot();
    if (undoStack != nullptr)
        undoStack->clear();
    QTimer::singleShot(0, this, &ViewportPanel::restartScene);
    return true;
}

bool ViewportPanel::controlRuntimeAudio(int id, int componentIndex,
                                        const QString &action) {
    return runtimeContext != nullptr &&
           runtimeContext->controlObjectAudio(id, componentIndex,
                                              action.toStdString());
}

bool ViewportPanel::setRuntimeObjectParent(int childId, int parentId) {
    if (runtimeContext == nullptr || playbackState != 0 ||
        !runtimeContext->setObjectParent(childId, parentId)) {
        return false;
    }
    markSceneEdited();
    return true;
}

bool ViewportPanel::deleteRuntimeObject(int id) {
    if (runtimeContext == nullptr || playbackState != 0 ||
        !runtimeContext->deleteObject(id)) {
        return false;
    }
    if (undoStack != nullptr) {
        undoStack->clear();
    }
    markSceneEdited();
    emit runtimeObjectActivated(-1);
    return true;
}

int ViewportPanel::createRuntimeObject(const QString &type,
                                       const QString &name) {
    if (runtimeContext == nullptr || playbackState != 0) {
        return -1;
    }
    const int id = runtimeContext->createObject(type.toUtf8().toStdString(),
                                                name.toUtf8().toStdString());
    if (id >= 0) {
        markSceneEdited();
    }
    return id;
}

bool ViewportPanel::copySelectedRuntimeObject() {
    if (runtimeContext == nullptr || selectedRuntimeObjectId() < 0)
        return false;
    const std::string definition =
        runtimeContext->objectDefinitionJson(selectedRuntimeObjectId());
    objectClipboard = QByteArray::fromStdString(definition);
    return !objectClipboard.isEmpty();
}

bool ViewportPanel::cutSelectedRuntimeObject() {
    const int id = selectedRuntimeObjectId();
    return id >= 0 && copySelectedRuntimeObject() && deleteRuntimeObject(id);
}

bool ViewportPanel::pasteRuntimeObject() {
    if (runtimeContext == nullptr || playbackState != 0 ||
        runtimeImportInProgress || runtimeStarting || runtimeFrameInProgress ||
        shuttingDown || objectClipboard.isEmpty()) {
        return false;
    }
    runtimeImportInProgress = true;
    frameTimer->stop();
    const auto importGuard = qScopeGuard([this] { finishRuntimeImport(); });
    if (runtimeContext->window != nullptr)
        runtimeContext->window->waitForRendering();
    ModelImportDialog progress(tr("Pasting Object"), QString(), this);
    const int id = runtimeContext->pasteObjectDefinition(
        objectClipboard.toStdString(),
        [&progress](float value, const std::string &status) {
            progress.updateProgress(value, status);
        });
    if (id < 0)
        return false;
    if (undoStack != nullptr)
        undoStack->clear();
    refreshSceneSnapshot();
    setSceneDirty(true);
    emit runtimeObjectActivated(id);
    progress.finish();
    return true;
}

bool ViewportPanel::duplicateSelectedRuntimeObject() {
    return copySelectedRuntimeObject() && pasteRuntimeObject();
}

bool ViewportPanel::resetSelectedTransform(int mode) {
    const int id = selectedRuntimeObjectId();
    if (id < 0)
        return false;
    if (mode == 1)
        return setRuntimeObjectProperty(id, "transform", -1, "/position",
                                        QJsonArray{0.0, 0.0, 0.0});
    if (mode == 2)
        return setRuntimeObjectProperty(id, "transform", -1, "/rotation",
                                        QJsonArray{0.0, 0.0, 0.0});
    if (mode == 3)
        return setRuntimeObjectProperty(id, "transform", -1, "/scale",
                                        QJsonArray{1.0, 1.0, 1.0});
    return false;
}

bool ViewportPanel::saveRuntimeScene() {
    if (playbackState != 0)
        return false;
    persistTimer->stop();
    const bool saved =
        runtimeContext != nullptr && runtimeContext->saveCurrentScene();
    if (saved)
        setSceneDirty(false);
    return saved;
}

void ViewportPanel::markSceneEdited() {
    refreshSceneSnapshot();
    setSceneDirty(true);
    persistTimer->start();
}

void ViewportPanel::flushSceneEdits() {
    if (!persistTimer->isActive())
        return;
    persistTimer->stop();
    if (runtimeContext == nullptr || playbackState != 0)
        return;
    if (runtimeContext->saveCurrentScene())
        setSceneDirty(false);
    else
        emit runtimeErrorOccurred(tr("The scene could not be saved."));
}

bool ViewportPanel::openRuntimeScene(const QString &path) {
    finishTerrainStroke();
    clearTerrainPreview();
    flushSceneEdits();
    if (runtimeContext == nullptr || playbackState != 0 || path.isEmpty() ||
        !runtimeContext->openSceneFile(path.toStdString())) {
        return false;
    }
    if (undoStack != nullptr)
        undoStack->clear();
    selectionToRestore.clear();
    refreshSceneSnapshot();
    setSceneDirty(false);
    emit sceneOpened(path);
    return true;
}

bool ViewportPanel::saveRuntimeSceneAs(const QString &path) {
    if (runtimeContext == nullptr || playbackState != 0 || path.isEmpty() ||
        !saveRuntimeScene()) {
        return false;
    }
    const QString source = currentRuntimeScene();
    if (source.isEmpty())
        return false;
    if (QFileInfo(source).absoluteFilePath() !=
        QFileInfo(path).absoluteFilePath()) {
        if (QFile::exists(path) && !QFile::remove(path))
            return false;
        if (!QFile::copy(source, path))
            return false;
    }
    return openRuntimeScene(path);
}

QString ViewportPanel::currentRuntimeScene() const {
    return runtimeContext != nullptr
               ? QString::fromStdString(runtimeContext->currentScenePath())
               : QString();
}

int ViewportPanel::selectedRuntimeObjectId() const {
    return runtimeContext != nullptr ? runtimeContext->selectedObjectId() : -1;
}

bool ViewportPanel::applyRuntimeMaterial(int id, const QString &path) {
    return applyRuntimeMaterialDirect(id, path);
}

bool ViewportPanel::breakDownRuntimeModel(int id) {
    if (runtimeContext == nullptr || playbackState != 0 || id < 0 ||
        !runtimeContext->breakDownModel(id)) {
        return false;
    }
    markSceneEdited();
    return true;
}

bool ViewportPanel::applyRuntimeMaterialDirect(int id, const QString &path) {
    if (runtimeContext == nullptr || playbackState != 0 || id < 0 ||
        path.isEmpty() ||
        !runtimeContext->setObjectMaterial(id, path.toStdString())) {
        return false;
    }
    markSceneEdited();
    return true;
}

bool ViewportPanel::attachRuntimeAsset(int id, const QString &path) {
    const QFileInfo info(path);
    const QString suffix = info.suffix().toLower();
    if (suffix == "amat" || suffix == "material") {
        return applyRuntimeMaterial(id, info.absoluteFilePath());
    }
    if (suffix == "ts" || suffix == "js") {
        return addRuntimeObjectComponent(
                   id, "script",
                   QJsonObject{{"name", info.completeBaseName()},
                               {"source", info.absoluteFilePath()},
                               {"variables", QJsonObject{}}}) >= 0;
    }
    if (suffix == "wav" || suffix == "mp3" || suffix == "ogg" ||
        suffix == "flac" || suffix == "m4a" || suffix == "aac") {
        return addRuntimeObjectComponent(
                   id, "audio_player",
                   QJsonObject{{"source", info.absoluteFilePath()},
                               {"useSpatialization", true},
                               {"volume", 1.0},
                               {"loop", false},
                               {"autoplay", false}}) >= 0;
    }
    return false;
}

bool ViewportPanel::importRuntimeModel(const QString &path) {
    if (path.isEmpty() || shuttingDown)
        return false;
    if (runtimeContext == nullptr || runtimeStarting) {
        emit runtimeErrorOccurred(tr("The viewport is not ready to import models yet."));
        return false;
    }
    if (playbackState != 0) {
        emit runtimeErrorOccurred(tr("Stop playback before importing a model."));
        return false;
    }
    if (runtimeImportInProgress) {
        emit runtimeErrorOccurred(tr("A model import is already in progress."));
        return false;
    }
    if (runtimeFrameInProgress) {
        QTimer::singleShot(1, this,
                           [this, path] { importRuntimeModel(path); });
        return true;
    }
    runtimeImportInProgress = true;
    frameTimer->stop();
    const auto importGuard = qScopeGuard([this] { finishRuntimeImport(); });
    if (runtimeContext->window != nullptr)
        runtimeContext->window->waitForRendering();
    const QJsonObject definition{{"type", "model"},
                                 {"name", QFileInfo(path).completeBaseName()},
                                 {"source", QFileInfo(path).absoluteFilePath()},
                                 {"position", QJsonArray{0.0, 0.0, 0.0}},
                                 {"rotation", QJsonArray{0.0, 0.0, 0.0}},
                                 {"scale", QJsonArray{1.0, 1.0, 1.0}},
                                 {"components", QJsonArray{}}};
    ModelImportDialog progress(tr("Importing Model"),
                               QFileInfo(path).fileName(), this);
    const int id = runtimeContext->pasteObjectDefinition(
        QJsonDocument(definition).toJson(QJsonDocument::Compact).toStdString(),
        [&progress](float value, const std::string &status) {
            progress.updateProgress(value, status);
        });
    if (id < 0) {
        progress.hide();
        emit runtimeErrorOccurred(tr("Could not import model: %1").arg(path));
        return false;
    }
    refreshSceneSnapshot();
    setSceneDirty(true);
    emit runtimeObjectActivated(id);
    progress.finish();
    return true;
}

void ViewportPanel::finishRuntimeImport() {
    runtimeImportInProgress = false;
    if (shuttingDown) {
        stopRuntime();
        return;
    }
    if (runtimeReloadPending) {
        runtimeReloadPending = false;
        reloadRuntime();
        return;
    }
    if (runtimeResizePending) {
        runtimeResizePending = false;
        resizeTimer->start();
    }
    if (runtimeContext != nullptr && isVisible())
        scheduleFrame();
}

void ViewportPanel::undo() {
    finishTerrainStroke();
    if (undoStack != nullptr && playbackState == 0) {
        undoStack->undo();
        const int selected = selectedRuntimeObjectId();
        if (selected >= 0)
            emit runtimeObjectActivated(selected);
    }
}

void ViewportPanel::redo() {
    finishTerrainStroke();
    if (undoStack != nullptr && playbackState == 0) {
        undoStack->redo();
        const int selected = selectedRuntimeObjectId();
        if (selected >= 0)
            emit runtimeObjectActivated(selected);
    }
}

void ViewportPanel::setSceneDirty(bool dirty) {
    if (sceneDirty == dirty)
        return;
    sceneDirty = dirty;
    emit sceneDirtyChanged(sceneDirty);
}

QJsonValue
ViewportPanel::runtimeObjectProperty(int id, const QString &component,
                                     int componentIndex,
                                     const QString &propertyPath) const {
        const QJsonObject object =
        findSnapshotObject(sceneObject.value("objects").toArray(), id);
    if (object.isEmpty())
        return QJsonValue(QJsonValue::Undefined);
    const QString normalized = component.toLower();
    if (normalized == "transform")
        return snapshotValueAt(object, propertyPath);
    if (normalized == "object")
        return snapshotValueAt(object.value("properties"), propertyPath);
    if (normalized == "materialslot") {
        for (const auto &value : object.value("materialSlots").toArray()) {
            if (value.toObject().value("index").toInt(-1) == componentIndex)
                return snapshotValueAt(value, propertyPath);
        }
        return QJsonValue(QJsonValue::Undefined);
    }
    const QJsonArray components = object.value("components").toArray();
    if (componentIndex < 0 || componentIndex >= components.size())
        return QJsonValue(QJsonValue::Undefined);
    return snapshotValueAt(components.at(componentIndex), propertyPath);
}

void ViewportPanel::playRuntime() {
    finishTerrainStroke();
    clearTerrainPreview();
    if (runtimeContext == nullptr || runtimeStarting || runtimeFrameInProgress ||
        runtimeImportInProgress || shuttingDown || playbackState == 1) {
        return;
    }
    if (playbackState == 2) {
        runtimeContext->setEditorSimulationEnabled(true);
        playbackState = 1;
        emit playbackStateChanged(playbackState);
        captureRuntimeInput();
        return;
    }
    if (scriptProcess != nullptr)
        return;
    finishKeyboardTransform(false);
    if (!saveRuntimeScene()) {
        emit runtimeErrorOccurred(
            tr("The scene could not be saved before playing."));
        return;
    }
    compileScripts([this] { rebuildScene(true); });
}

void ViewportPanel::compileScripts(std::function<void()> ready) {
    if (scriptProcess != nullptr || shuttingDown)
        return;
    if (!scriptsStale) {
        ready();
        return;
    }
    emit activityChanged(tr("Compiling scripts…"));
    QString error;
    scriptProcess = ToolchainInstaller::start(
        {"script", "compile"}, QFileInfo(projectFile).absolutePath(), this,
        [this, ready = std::move(ready)](bool succeeded,
                                         const QString &message) {
            scriptProcess = nullptr;
            emit activityChanged(QString());
            if (shuttingDown)
                return;
            if (!succeeded) {
                emit runtimeErrorOccurred(
                    message.isEmpty()
                        ? tr("Atlas could not compile the project scripts.")
                        : message);
                emit scriptsFailed();
                return;
            }
            scriptsStale = false;
            ready();
            emit scriptsReloaded();
        },
        &error);
    if (scriptProcess == nullptr) {
        emit activityChanged(QString());
        emit runtimeErrorOccurred(error);
        emit scriptsFailed();
    }
}

void ViewportPanel::reloadScripts() {
    scriptsStale = true;
    compileScripts([this] { restartScene(); });
}

void ViewportPanel::restartScene() {
    if (runtimeContext == nullptr || runtimeStarting || shuttingDown)
        return;
    if (runtimeFrameInProgress || runtimeImportInProgress) {
        sceneRestartPending = true;
        return;
    }
    flushSceneEdits();
    rebuildScene(false);
}

bool ViewportPanel::rebuildScene(bool play) {
    if (runtimeContext == nullptr || runtimeStarting || shuttingDown ||
        runtimeFrameInProgress || runtimeImportInProgress)
        return false;
    finishTerrainStroke();
    clearTerrainPreview();
    finishKeyboardTransform(false);
    releaseRuntimeInput();
    frameTimer->stop();
    if (playbackState == 0)
        flushSceneEdits();
    const bool wasPlaying = playbackState != 0;
    const QJsonObject previous = wasPlaying ? editedScene : sceneObject;
    int selected = selectedRuntimeObjectId();
    if (wasPlaying) {
        selected = playIds.key(selected, selected);
        objectAliases = editedAliases;
    }
    editedScene = play ? sceneObject : QJsonObject();
    editedAliases = objectAliases;
    try {
        if (!runtimeContext->restartScene())
            throw std::runtime_error("The scene file could not be read");
        runtimeContext->setEditorControlsEnabled(true);
        runtimeContext->setEditorSimulationEnabled(play);
    } catch (const std::exception &error) {
        emit runtimeErrorOccurred(QString::fromUtf8(error.what()));
        reloadRuntime();
        return false;
    }
    refreshSceneSnapshot();
    QHash<int, int> replaced;
    const bool sameObjects =
        matchSceneObjects(previous.value("objects").toArray(),
                          sceneObject.value("objects").toArray(), replaced);
    playIds = play ? replaced : QHash<int, int>();
    if (sameObjects) {
        for (int &target : objectAliases)
            target = replaced.value(target, target);
        for (auto item = replaced.cbegin(); item != replaced.cend(); ++item)
            objectAliases.insert(item.key(), item.value());
    } else {
        objectAliases.clear();
        undoStack->clear();
    }
    const int restored = replaced.value(selected, -1);
    if (restored >= 0 && runtimeContext->selectObject(restored, false))
        refreshSceneSnapshot();
    playbackState = play ? 1 : 0;
    emit cameraFocusChanged(false);
    emit playbackStateChanged(playbackState);
    emit runtimeObjectActivated(restored);
    if (play)
        captureRuntimeInput();
    if (isVisible())
        scheduleFrame();
    return true;
}

void ViewportPanel::toggleRuntimePlayback() {
    if (playbackState == 1)
        pauseRuntime();
    else
        playRuntime();
}

void ViewportPanel::pauseRuntime() {
    if (runtimeContext == nullptr || runtimeStarting || runtimeFrameInProgress ||
        runtimeImportInProgress || shuttingDown || playbackState != 1) {
        return;
    }
    runtimeContext->setEditorSimulationEnabled(false);
    releaseRuntimeInput();
    refreshSceneSnapshot();
    playbackState = 2;
    emit playbackStateChanged(playbackState);
}

void ViewportPanel::stepRuntimeOnce() {
    if (runtimeContext == nullptr || playbackState == 0) {
        return;
    }
    runtimeContext->setEditorSimulationEnabled(true);
    stepRuntime();
    if (runtimeContext != nullptr) {
        runtimeContext->setEditorSimulationEnabled(false);
        refreshSceneSnapshot();
        playbackState = 2;
        emit playbackStateChanged(playbackState);
    }
}

void ViewportPanel::stopRuntimePlayback() {
    if (runtimeContext == nullptr || playbackState == 0) {
        return;
    }
    restartScene();
}

void ViewportPanel::captureRuntimeInput() {
    if (runtimeInputCaptured || playbackState != 1)
        return;
    setFocus(Qt::OtherFocusReason);
    grabKeyboard();
    grabMouse();
    QApplication::setOverrideCursor(Qt::BlankCursor);
#ifdef Q_OS_MACOS
    runtimeMouseEventCounters = runtimeMouseCounters();
    CGAssociateMouseAndMouseCursorPosition(false);
    CGDisplayHideCursor(CGMainDisplayID());
#endif
    runtimeInputCaptured = true;
    QCursor::setPos(mapToGlobal(QPoint(width() / 2, height() / 2)));
}

void ViewportPanel::releaseRuntimeInput() {
    if (leftDragRuntimeButton != 0) {
        sendPointerEvent(2, width() * 0.5f, height() * 0.5f,
                         leftDragRuntimeButton);
        leftDragRuntimeButton = 0;
        leftPointerMoved = false;
    }
    if (runtimeContext != nullptr)
        runtimeContext->clearEditorRuntimeInput();
    if (!runtimeInputCaptured)
        return;
    releaseKeyboard();
    releaseMouse();
#ifdef Q_OS_MACOS
    CGAssociateMouseAndMouseCursorPosition(true);
    CGDisplayShowCursor(CGMainDisplayID());
#endif
    QApplication::restoreOverrideCursor();
    runtimeInputCaptured = false;
}

void ViewportPanel::reloadRuntime() {
    if (shuttingDown || runtimeStarting) {
        return;
    }
    if (runtimeImportInProgress || runtimeFrameInProgress) {
        runtimeReloadPending = true;
        return;
    }
    if (selectionToRestore.isEmpty() && runtimeContext != nullptr) {
        const int selected = selectedRuntimeObjectId();
        if (selected >= 0) {
                        selectionToRestore =
                findSnapshotObject(sceneObject.value("objects").toArray(),
                                   selected)
                    .value("name")
                    .toString();
        }
    }
    finishKeyboardTransform(false);
    sceneToRestore = currentRuntimeScene();
    stopRuntime();
    QTimer::singleShot(0, this, [this] { scheduleRuntimeStart(); });
}

void ViewportPanel::setRuntimeShadingMode(int mode) {
    if (mode < 0 || mode > 2) {
        return;
    }
    shadingMode = mode;
    if (runtimeContext != nullptr) {
        runtimeContext->setEditorShadingMode(mode);
    }
}

void ViewportPanel::setPathTracingPreview(bool enabled) {
    pbrPreview = enabled;
    if (runtimeContext == nullptr) {
        return;
    }
    emit runtimeLoadingStarted();
    emit runtimeLoadingStatusChanged(enabled
                                         ? "Preparing PBR preview..."
                                         : "Preparing path-traced viewport...");
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    runtimeContext->setEditorPathTracingPreview(enabled);
    frameTimer->stop();
    const bool frameReady = stepRuntime();
    if (frameReady && isVisible())
        scheduleFrame();
    emit runtimeLoadingFinished();
    if (!enabled && runtimeContext != nullptr) {
        const std::string error = runtimeContext->getPathTracingError();
        if (!error.empty()) {
            QMessageBox::critical(this, "Path Tracing Error",
                                  QString::fromStdString(error));
        }
    }
}

bool ViewportPanel::applyPathTracingSettings(
    int samplesPerPixel, int bounceLimit, bool denoising,
    int accumulationFrames, bool upscaling, float internalScale,
    uint32_t featureFlags, bool cinematicMode) {
    if (runtimeContext == nullptr) {
        return false;
    }
    frameTimer->stop();
    const bool applied = runtimeContext->configurePathTracing(
        samplesPerPixel, bounceLimit, denoising, accumulationFrames, upscaling,
        internalScale, featureFlags, cinematicMode);
    const bool frameReady = applied && stepRuntime();
    if (frameReady && isVisible()) {
        scheduleFrame();
    }
    return applied;
}

void ViewportPanel::setRuntimeControlMode(int mode) {
    if (mode < 0 || mode > 3 || runtimeContext == nullptr) {
        return;
    }
    finishKeyboardTransform(false);
    runtimeContext->setEditorControlMode(mode);
}

void ViewportPanel::toggleTransformSpace() {
    if (runtimeContext != nullptr)
        emit transformSpaceChanged(
            runtimeContext->toggleEditorTransformSpace());
}

void ViewportPanel::toggleTransformSnapping() {
    if (runtimeContext == nullptr)
        return;
    const bool enabled = runtimeContext->toggleEditorTransformSnapping();
    const float increment =
        runtimeContext->changeEditorTransformSnapIncrement(1.0f);
    emit transformSnappingChanged(enabled, increment);
}

void ViewportPanel::changeTransformSnapIncrement(float factor) {
    if (runtimeContext == nullptr)
        return;
    const float increment =
        runtimeContext->changeEditorTransformSnapIncrement(factor);
    emit transformSnappingChanged(true, increment);
}

void ViewportPanel::beginKeyboardTransform(int mode) {
    if (runtimeContext == nullptr || selectedRuntimeObjectId() < 0)
        return;
    transformUndoBefore =
        findSnapshotObject(sceneObject
                               .value("objects")
                               .toArray(),
                           selectedRuntimeObjectId());
    const QPoint pointer = mapFromGlobal(QCursor::pos());
    if (!runtimeContext->beginEditorKeyboardTransform(
            mode, static_cast<float>(pointer.x()),
            static_cast<float>(height() - pointer.y()), widgetScale(this))) {
        return;
    }
    keyboardTransformActive = true;
    keyboardTransformMode = mode;
    keyboardTransformAxes = 7;
    grabMouse();
    const QString operation = mode == 1   ? "Move"
                              : mode == 2 ? "Rotate"
                                          : "Scale";
    emit transformHintChanged(
        QStringLiteral("%1 · All axes · X/Y/Z constrain · Shift+Axis exclude "
                       "· Enter/LMB confirm · Esc/RMB cancel")
            .arg(operation));
}

void ViewportPanel::updateKeyboardTransformAxes(int key, bool exclude) {
    if (!keyboardTransformActive || runtimeContext == nullptr)
        return;
    const int bit = key == Qt::Key_X ? 1 : key == Qt::Key_Y ? 2 : 4;
    if (exclude) {
        keyboardTransformAxes = 7 & ~bit;
    } else if (keyboardTransformAxes == 7) {
        keyboardTransformAxes = bit;
    } else {
        keyboardTransformAxes |= bit;
    }
    runtimeContext->setEditorKeyboardTransformAxes(keyboardTransformAxes);
    QString axes;
    if ((keyboardTransformAxes & 1) != 0)
        axes += 'X';
    if ((keyboardTransformAxes & 2) != 0)
        axes += 'Y';
    if ((keyboardTransformAxes & 4) != 0)
        axes += 'Z';
    const QString operation = keyboardTransformMode == 1   ? "Move"
                              : keyboardTransformMode == 2 ? "Rotate"
                                                           : "Scale";
    emit transformHintChanged(
        QStringLiteral("%1 · %2 locked · X/Y/Z add axes · Shift+Axis exclude "
                       "· Enter/LMB confirm · Esc/RMB cancel")
            .arg(operation, axes));
}

void ViewportPanel::finishKeyboardTransform(bool commit) {
    if (!keyboardTransformActive)
        return;
    if (runtimeContext != nullptr) {
        const int selected = selectedRuntimeObjectId();
        runtimeContext->finishEditorKeyboardTransform(commit);
        if (commit)
            markSceneEdited();
        else
            refreshSceneSnapshot();
        if (commit)
            pushTransformUndo(selected, transformUndoBefore);
        if (selected >= 0)
            emit runtimeObjectActivated(selected);
    }
    keyboardTransformActive = false;
    releaseMouse();
    keyboardTransformMode = 0;
    keyboardTransformAxes = 7;
    transformUndoBefore = {};
    emit transformHintChanged(QString());
}

void ViewportPanel::pushTransformUndo(int objectId, const QJsonObject &before) {
    if (undoStack == nullptr || objectId < 0 || before.isEmpty())
        return;
    const QJsonObject after =
        findSnapshotObject(sceneObject
                               .value("objects")
                               .toArray(),
                           objectId);
    if (after.isEmpty())
        return;
    auto *command = new QUndoCommand("Transform Object");
    const QList<QPair<QString, QString>> properties{{"position", "/position"},
                                                    {"rotation", "/rotation"},
                                                    {"scale", "/scale"}};
    for (const auto &[key, path] : properties) {
        if (before.value(key) != after.value(key)) {
            new RuntimePropertyCommand(this, objectId, "transform", -1, path,
                                       before.value(key), after.value(key),
                                       command);
        }
    }
    if (command->childCount() == 0) {
        delete command;
        return;
    }
    undoStack->push(command);
}

void ViewportPanel::refreshSceneSnapshot() {
    if (runtimeContext == nullptr) {
        return;
    }
    const QByteArray snapshot =
        QByteArray::fromStdString(runtimeContext->sceneObjectsJson());
    snapshotTimer.restart();
    if (snapshot == lastSceneSnapshot) {
        return;
    }
    lastSceneSnapshot = snapshot;
    sceneObject = QJsonDocument::fromJson(snapshot).object();
    emit sceneChanged(sceneObject);
}
