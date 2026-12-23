#include "editor/styling/workbench.h"

/*
 * inspector.cpp
 * As part of the Atlas project
 * Created by Max Van den Eynde in 2026
 * --------------------------------------
 * Description: Inspector definition and functions
 * Copyright (c) 2026 Max Van den Eynde
 */

#include <editor/views/inspectorView.h>
#include <editor/styling/icons.h>

#include <QAction>
#include <QCheckBox>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QColorDialog>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDirIterator>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QDir>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QList>
#include <QMenu>
#include <QKeyEvent>
#include <QPair>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidgetAction>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>

#include "editor/views/viewport.h"
#include "editor/views/inputActionsDialog.h"
#include "editor/widgets/scrubbableSpinBox.h"

namespace {
using PropertyChanged =
    std::function<void(const QString &, const QJsonValue &)>;
struct SyncOption {
    QString label;
    QJsonValue value;
    QJsonObject source;
};
using SyncOptions = QList<SyncOption>;
struct SyncProvider {
    std::function<SyncOptions(const QJsonValue &)> options;
    std::function<QString(const QString &)> matchedName;
    std::function<void(const QString &, const QJsonObject &)> setMatch;
    std::function<void(const QString &)> clearMatch;

    explicit operator bool() const { return static_cast<bool>(options); }

    SyncOptions operator()(const QJsonValue &target) const {
        return options ? options(target) : SyncOptions{};
    }
};

class PickerSearchField : public QLineEdit {
  public:
    explicit PickerSearchField(QMenu *menu) : QLineEdit(menu), menu(menu) {}

  protected:
    void keyPressEvent(QKeyEvent *event) override {
        if (event->key() == Qt::Key_Down || event->key() == Qt::Key_Up) {
            const QList<QAction *> actions = selectableActions();
            if (!actions.isEmpty()) {
                int index = actions.indexOf(menu->activeAction());
                if (event->key() == Qt::Key_Down)
                    index = (index + 1) % actions.size();
                else
                    index = index <= 0 ? actions.size() - 1 : index - 1;
                menu->setActiveAction(actions.at(index));
            }
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
            const QList<QAction *> actions = selectableActions();
            QAction *action = menu->activeAction();
            if ((action == nullptr || !actions.contains(action)) &&
                !actions.isEmpty()) {
                action = actions.first();
            }
            if (action != nullptr) {
                action->trigger();
                menu->close();
            }
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_Escape) {
            menu->close();
            event->accept();
            return;
        }
        QLineEdit::keyPressEvent(event);
    }

  private:
    QList<QAction *> selectableActions() const {
        QList<QAction *> result;
        for (QAction *action : menu->actions()) {
            auto *widgetAction = qobject_cast<QWidgetAction *>(action);
            if (action->isVisible() && action->isEnabled() &&
                !action->isSeparator() &&
                (widgetAction == nullptr ||
                 widgetAction->defaultWidget() == nullptr)) {
                result.append(action);
            }
        }
        return result;
    }

    QMenu *menu = nullptr;
};

QString humanize(const QString &value) {
    QString result;
    for (int i = 0; i < value.size(); ++i) {
        const QChar character = value.at(i);
        if (i > 0 && character.isUpper() && value.at(i - 1).isLower()) {
            result += ' ';
        }
        result += i == 0 ? character.toUpper() : character;
    }
    return result.replace('_', ' ');
}

QString pointerSegment(QString value) {
    return value.replace('~', "~0").replace('/', "~1");
}

QString childPath(const QString &path, const QString &key) {
    return path + '/' + pointerSegment(key);
}

bool isNumericArray(const QJsonArray &array) {
    return std::all_of(array.begin(), array.end(), [](const QJsonValue &value) {
        return value.isDouble();
    });
}

QJsonObject materialSlotAt(const QJsonObject &object, int index) {
    for (const auto &entry : object.value("materialSlots").toArray()) {
        const auto slot = entry.toObject();
        if (slot.value("index").toInt(-1) == index)
            return slot;
    }
    return {};
}

bool sameMaterialSlots(const QJsonArray &left, const QJsonArray &right) {
    return std::equal(left.begin(), left.end(), right.begin(), right.end(),
                      [](const QJsonValue &a, const QJsonValue &b) {
        const auto first = a.toObject();
        const auto second = b.toObject();
        return first.value("index") == second.value("index") &&
               first.value("name") == second.value("name");
    });
}

bool isColorProperty(const QString &name, const QJsonArray &array) {
    return name.contains("color", Qt::CaseInsensitive) &&
           (array.size() == 3 || array.size() == 4) && isNumericArray(array);
}

QIcon inspectorIcon(QWidget *, const QString &type) {
    const QString normalized = type.toLower();
    if (normalized.contains("model") || normalized.contains("mesh"))
        return styling::icon(styling::Icon::Component);
    if (normalized == "folder")
        return styling::icon(styling::Icon::Folder, "#A1A1A1");
    if (normalized.contains("camera"))
        return styling::icon(styling::Icon::Camera, "#A1A1A1");
    if (normalized.contains("environment") || normalized.contains("atmosphere"))
        return styling::icon(styling::Icon::Globe, "#A1A1A1");
    if (normalized.contains("light") || normalized == "sun")
        return styling::icon(styling::Icon::Lightbulb, "#A1A1A1");
    if (normalized.contains("terrain"))
        return styling::icon(styling::Icon::Mountains, "#A1A1A1");
    if (normalized.contains("particle"))
        return styling::icon(styling::Icon::Sparkle, "#A1A1A1");
    if (normalized.contains("audio") || normalized == "wav" ||
        normalized == "mp3" || normalized == "ogg" || normalized == "flac")
        return styling::icon(styling::Icon::MusicNote, "#A1A1A1");
    if (normalized.contains("material"))
        return styling::icon(styling::Icon::Material, "#A1A1A1");
    if (normalized == "png" || normalized == "jpg" || normalized == "jpeg" ||
        normalized == "bmp" || normalized == "gif" || normalized == "webp" ||
        normalized == "tif" || normalized == "tiff" || normalized == "tga" ||
        normalized == "hdr" || normalized == "exr")
        return styling::icon(styling::Icon::Image, "#A1A1A1");
    if (normalized.contains("script") || normalized == "ts" ||
        normalized == "js")
        return styling::icon(styling::Icon::FileCode, "#A1A1A1");
    if (normalized.contains("rigidbody") || normalized.contains("softbody") ||
        normalized.contains("joint"))
        return styling::icon(styling::Icon::Wrench, "#A1A1A1");
    if (normalized == "sphere")
        return styling::icon(styling::Icon::Sphere, "#A1A1A1");
    return styling::icon(styling::Icon::Cube, "#A1A1A1");
}

QString componentTitle(const QString &type) {
    const QString normalized = type.toLower().remove('_').remove('-');
    if (normalized == "script")
        return "Script";
    if (normalized == "traitscript")
        return "Trait Script";
    if (normalized == "rigidbody")
        return "Rigidbody";
    if (normalized == "softbody")
        return "Softbody";
    if (normalized == "audioplayer")
        return "Audio Player";
    if (normalized == "joint")
        return "Joint";
    if (normalized == "fixedjoint")
        return "Fixed Joint";
    if (normalized == "hingejoint")
        return "Hinge Joint";
    if (normalized == "springjoint")
        return "Spring Joint";
    if (normalized == "vehicle")
        return "Vehicle";
    return humanize(type);
}

QJsonObject mergeObjects(QJsonObject base, const QJsonObject &values) {
    for (auto iterator = values.begin(); iterator != values.end(); ++iterator) {
        if (iterator.value().isObject() &&
            base.value(iterator.key()).isObject()) {
            base.insert(iterator.key(),
                        mergeObjects(base.value(iterator.key()).toObject(),
                                     iterator.value().toObject()));
        } else {
            base.insert(iterator.key(), iterator.value());
        }
    }
    return base;
}

QJsonObject environmentSchema() {
    return {
        {"waterEnabled", false},
        {"waterLevel", 0.0},
        {"automaticAmbient", true},
        {"atmosphereSky", true},
        {"lookupTexture", ""},
        {"fog", QJsonObject{{"color", QJsonArray{0.7, 0.78, 1.0}},
                            {"intensity", 0.0},
                            {"baseHeight", 0.0}, {"heightFalloff", 0.05},
                            {"maxDistance", 4000.0}}},
        {"volumetricLighting", QJsonObject{{"enabled", false},
                                           {"density", 0.35},
                                           {"weight", 0.02},
                                           {"decay", 0.95},
                                           {"exposure", 0.7},
                                           {"maxDistance", 240.0}}},
        {"globalClouds", QJsonObject{{"enabled", false},
                                     {"coverage", 0.48},
                                     {"baseHeight", 1150.0},
                                     {"thickness", 700.0},
                                     {"density", 1.0},
                                     {"maxDistance", 15000.0},
                                     {"shadowStrength", 0.55},
                                     {"wind", QJsonArray{12.0, 0.0, 5.0}}}},
        {"lightBloom",
         QJsonObject{{"threshold", 0.8}, {"radius", 0.01}, {"maxSamples", 6}}},
        {"rimLight", QJsonObject{{"intensity", 0.0},
                                 {"color", QJsonArray{1.0, 0.96, 0.86}}}},
        {"atmosphere",
         QJsonObject{
             {"enabled", true},
             {"cycle", false},
             {"timeOfDay", 12.0},
             {"secondsPerHour", 180.0},
             {"wind", QJsonArray{0.0, 0.0, 0.0}},
             {"sunColor", QJsonArray{1.0, 0.95, 0.84}},
             {"moonColor", QJsonArray{0.59, 0.59, 0.82}},
             {"sunSize", 1.0},
             {"moonSize", 1.0},
             {"sunTintStrength", 0.35},
             {"moonTintStrength", 0.8},
             {"starIntensity", 2.5},
             {"globalLight", QJsonObject{{"enabled", true},
                                         {"castsShadows", true},
                                         {"shadowResolution", 2048}}},
             {"clouds", QJsonObject{{"enabled", false},
                                    {"frequency", 4},
                                    {"divisions", 6},
                                    {"position", QJsonArray{0.0, 100.0, 0.0}},
                                    {"size", QJsonArray{500.0, 80.0, 500.0}},
                                    {"scale", 1.5},
                                    {"offset", QJsonArray{0.0, 0.0, 0.0}},
                                    {"density", 0.45},
                                    {"densityMultiplier", 1.5},
                                    {"absorption", 1.1},
                                    {"scattering", 0.85},
                                    {"phase", 0.55},
                                    {"clusterStrength", 0.5},
                                    {"primaryStepCount", 12},
                                    {"lightStepCount", 6},
                                    {"lightStepMultiplier", 1.6},
                                    {"minStepLength", 0.05},
                                    {"wind", QJsonArray{0.03, 0.0, 0.02}}}},
             {"weather", QJsonObject{{"enabled", false},
                                     {"condition", "clear"},
                                     {"intensity", 0.0},
                                     {"wind", QJsonArray{0.0, -0.4, 0.0}}}}}}};
}

QJsonObject vehicleWheelSchema() {
    return {{"position", QJsonArray{0.0, 0.0, 0.0}},
            {"enableSuspensionForcePoint", false},
            {"suspensionForcePoint", QJsonArray{0.0, 0.0, 0.0}},
            {"suspensionDirection", QJsonArray{0.0, -1.0, 0.0}},
            {"steeringAxis", QJsonArray{0.0, 1.0, 0.0}},
            {"wheelUp", QJsonArray{0.0, 1.0, 0.0}},
            {"wheelForward", QJsonArray{0.0, 0.0, 1.0}},
            {"suspensionMinLength", 0.0},
            {"suspensionMaxLength", 0.0},
            {"suspensionPreloadLength", 0.0},
            {"suspensionFrequencyHz", 0.0},
            {"suspensionDampingRatio", 0.0},
            {"radius", 0.0},
            {"width", 0.0},
            {"inertia", 0.0},
            {"angularDamping", 0.0},
            {"maxSteerAngleDeg", 0.0},
            {"maxBrakeTorque", 0.0},
            {"maxHandBrakeTorque", 0.0}};
}

QJsonObject vehicleDifferentialSchema() {
    return {{"leftWheel", 0},           {"rightWheel", 0},
            {"differentialRatio", 0.0}, {"leftRightSplit", 0.5},
            {"limitedSlipRatio", 0.0},  {"engineTorqueRatio", 1.0}};
}

QJsonObject componentSchema(const QString &type) {
    const QString normalized = type.toLower().remove('_').remove('-');
    if (normalized == "script") {
        return {{"name", ""}, {"source", ""}, {"variables", QJsonObject{}}};
    }
    if (normalized == "traitscript") {
        return {{"name", ""},
                {"source", ""},
                {"traitedType", ""},
                {"variables", QJsonObject{}}};
    }
    if (normalized == "rigidbody") {
        return {{"mass", 1.0},
                {"sendSignal", ""},
                {"isSensor", false},
                {"collider", QJsonObject{{"type", "box"},
                                         {"size", QJsonArray{1.0, 1.0, 1.0}},
                                         {"radius", 0.5},
                                         {"height", 1.0}}},
                {"friction", 0.5},
                {"tags", QJsonArray{}},
                {"damping", QJsonObject{{"linear", 0.0}, {"angular", 0.0}}},
                {"restitution", 0.0},
                {"motionType", "dynamic"}};
    }
    if (normalized == "softbody") {
        return {{"tetrahedralCache", "assets/.atlas-tetrahedra"},
                {"mass", 1.0},
                {"sendSignal", ""},
                {"isSensor", false},
                {"stiffness", 0.8},
                {"volumeStiffness", 1.0},
                {"damping", 0.1},
                {"friction", 0.2},
                {"restitution", 0.0},
                {"gravityFactor", 1.0},
                {"solverIterations", 8},
                {"allowSleeping", true}};
    }
    if (normalized == "cloth") {
        return {{"mass", 1.0},
                {"stretchCompliance", 0.00001},
                {"shearCompliance", 0.00001},
                {"bendCompliance", 0.001},
                {"damping", 0.05},
                {"friction", 0.2},
                {"restitution", 0.0},
                {"gravityFactor", 1.0},
                {"solverIterations", 8},
                {"allowSleeping", true},
                {"doubleSided", true},
                {"vertexRadius", 0.0},
                {"windInfluence", 1.0},
                {"bendType", "dihedral"},
                {"anchors", QJsonArray{}}};
    }
    if (normalized == "subdivision") {
        return {{"levels", 1}, {"scheme", "loop"}};
    }
    if (normalized == "audioplayer") {
        return {{"source", ""},
                {"useSpatialization", true},
                {"volume", 1.0},
                {"loop", false},
                {"autoplay", false}};
    }
    QJsonObject joint{
        {"parent", ""},      {"child", ""},
        {"space", "world"},  {"anchor", QJsonArray{0.0, 0.0, 0.0}},
        {"breakForce", 0.0}, {"breakTorque", 0.0}};
    if (normalized == "joint" || normalized == "fixedjoint") {
        return joint;
    }
    if (normalized == "hingejoint") {
        joint.insert("axis1", QJsonArray{1.0, 0.0, 0.0});
        joint.insert("axis2", QJsonArray{0.0, 1.0, 0.0});
        joint.insert("limits", QJsonObject{{"enabled", false},
                                           {"minAngle", 0.0},
                                           {"maxAngle", 0.0}});
        joint.insert("motor", QJsonObject{{"enabled", false},
                                          {"targetVelocity", 0.0},
                                          {"maxForce", 0.0},
                                          {"maxTorque", 0.0}});
        return joint;
    }
    if (normalized == "springjoint") {
        joint.insert("anchorB", QJsonArray{0.0, 0.0, 0.0});
        joint.insert("restLength", 1.0);
        joint.insert("useLimits", false);
        joint.insert("minLength", 0.0);
        joint.insert("maxLength", 1.0);
        joint.insert("spring", QJsonObject{{"enabled", true},
                                           {"mode", "frequencyAndDamping"},
                                           {"frequencyHz", 1.0},
                                           {"dampingRatio", 0.5},
                                           {"stiffness", 1.0},
                                           {"damping", 0.5}});
        return joint;
    }
    if (normalized == "vehicle") {
        return {
            {"settings",
             QJsonObject{
                 {"up", QJsonArray{0.0, 1.0, 0.0}},
                 {"forward", QJsonArray{0.0, 0.0, 1.0}},
                 {"maxPitchRollAngleDeg", 60.0},
                 {"maxSlopeAngleDeg", 45.0},
                 {"wheels", QJsonArray{}},
                 {"controller",
                  QJsonObject{
                      {"engine", QJsonObject{{"maxTorque", 0.0},
                                             {"minRPM", 0.0},
                                             {"maxRPM", 0.0},
                                             {"inertia", 0.0},
                                             {"angularDamping", 0.0}}},
                      {"transmission", QJsonObject{{"type", "automatic"},
                                                   {"gearRatios", QJsonArray{}},
                                                   {"reverseGearRatio", 0.0},
                                                   {"switchTime", 0.0},
                                                   {"clutchReleaseTime", 0.0},
                                                   {"switchLatency", 0.0},
                                                   {"shiftUpRPM", 0.0},
                                                   {"shiftDownRPM", 0.0},
                                                   {"clutchStrength", 0.0}}},
                      {"differentials", QJsonArray{}},
                      {"differentialLimitedSlipRatio", 0.0}}}}}};
    }
    return {};
}

QJsonObject lightSchema(const QString &type) {
    const QString normalized = type.toLower().remove('_').remove('-');
    QJsonObject common{{"color", QJsonArray{1.0, 1.0, 1.0, 1.0}},
                       {"intensity", 1.0}};
    if (normalized == "ambientlight" || normalized == "ambient") {
        common.insert("intensity", 0.5);
        return common;
    }
    common.insert("shineColor", QJsonArray{1.0, 1.0, 1.0, 1.0});
    common.insert("castsShadows", false);
    common.insert("shadowResolution", 2048);
    if (normalized == "directionallight" || normalized == "sun") {
        common.insert("direction", QJsonArray{0.0, -1.0, 0.0});
        common.insert("shadowResolution", 2048);
    } else if (normalized == "pointlight") {
        common.insert("distance", 50.0);
    } else if (normalized == "spotlight") {
        common.insert("direction", QJsonArray{0.0, -1.0, 0.0});
        common.insert("range", 50.0);
        common.insert("cutoff", 35.0);
        common.insert("outerCutoff", 40.0);
    } else if (normalized == "arealight") {
        common.insert("addDebugObject", true);
        common.insert("right", QJsonArray{1.0, 0.0, 0.0});
        common.insert("up", QJsonArray{0.0, 1.0, 0.0});
        common.insert("size", QJsonArray{1.0, 1.0});
        common.insert("range", 50.0);
        common.insert("angle", 90.0);
        common.insert("castsBothSides", false);
    }
    return common;
}

QJsonObject componentValues(const QString &type, const QJsonObject &raw) {
    QJsonObject values = raw;
    values.remove("type");
    values = mergeObjects(componentSchema(type), values);
    const QString normalized = type.toLower().remove('_').remove('-');
    if (normalized != "vehicle") {
        return values;
    }
    QJsonObject settings = values.value("settings").toObject();
    QJsonArray wheels = settings.value("wheels").toArray();
    for (int index = 0; index < wheels.size(); ++index) {
        if (wheels.at(index).isObject()) {
            wheels.replace(index, mergeObjects(vehicleWheelSchema(),
                                               wheels.at(index).toObject()));
        }
    }
    settings.insert("wheels", wheels);
    QJsonObject controller = settings.value("controller").toObject();
    QJsonArray differentials = controller.value("differentials").toArray();
    for (int index = 0; index < differentials.size(); ++index) {
        if (differentials.at(index).isObject()) {
            differentials.replace(
                index, mergeObjects(vehicleDifferentialSchema(),
                                    differentials.at(index).toObject()));
        }
    }
    controller.insert("differentials", differentials);
    settings.insert("controller", controller);
    values.insert("settings", settings);
    return values;
}

QString jsonShape(const QJsonValue &value) {
    if (value.isObject()) {
        QString result = "{";
        const QJsonObject object = value.toObject();
        for (auto iterator = object.begin(); iterator != object.end();
             ++iterator) {
            result += iterator.key() + ':' + jsonShape(iterator.value()) + ';';
        }
        return result + '}';
    }
    if (value.isArray()) {
        QString result = "[";
        const QJsonArray array = value.toArray();
        for (const QJsonValue &entry : array) {
            result += jsonShape(entry) + ';';
        }
        return result + ']';
    }
    return "v";
}

QString componentShape(const QJsonArray &components) {
    QString result;
    for (const QJsonValue &entry : components) {
        const QJsonObject component = entry.toObject();
        const QString type = component.value("type").toString();
        result += type + jsonShape(componentValues(type, component));
    }
    return result;
}

QJsonValue valueAtPath(QJsonValue value, const QString &path) {
    const QStringList segments = path.split('/', Qt::SkipEmptyParts);
    for (QString segment : segments) {
        segment.replace("~1", "/").replace("~0", "~");
        if (value.isObject()) {
            value = value.toObject().value(segment);
        } else if (value.isArray()) {
            bool validIndex = false;
            const int index = segment.toInt(&validIndex);
            const QJsonArray array = value.toArray();
            if (!validIndex || index < 0 || index >= array.size())
                return {};
            value = array.at(index);
        } else {
            return {};
        }
    }
    return value;
}

void tagEditor(QWidget *editor, const QString &path, const QString &kind,
               int index = -1) {
    editor->setProperty("inspectorPath", path);
    editor->setProperty("inspectorValueKind", kind);
    if (index >= 0) {
        editor->setProperty("inspectorValueIndex", index);
    }
}

bool isEditing(QWidget *editor) {
    QWidget *focused = QApplication::focusWidget();
    return focused != nullptr &&
           (focused == editor || editor->isAncestorOf(focused));
}

void refreshTaggedEditors(QFrame *card, const QJsonObject &properties) {
    const QList<QWidget *> editors = card->findChildren<QWidget *>();
    for (QWidget *editor : editors) {
        const QString path = editor->property("inspectorPath").toString();
        const QString kind = editor->property("inspectorValueKind").toString();
        if (kind.isEmpty() || isEditing(editor))
            continue;
        const QJsonValue value = valueAtPath(properties, path);
        if (value.isUndefined())
            continue;
        if (kind == "number") {
            auto *field = qobject_cast<QDoubleSpinBox *>(editor);
            if (field != nullptr && value.isDouble()) {
                const QSignalBlocker blocker(field);
                field->setValue(value.toDouble());
            }
        } else if (kind == "vector") {
            auto *field = qobject_cast<QDoubleSpinBox *>(editor);
            const int index = editor->property("inspectorValueIndex").toInt();
            const QJsonArray array = value.toArray();
            if (field != nullptr && index >= 0 && index < array.size()) {
                const QSignalBlocker blocker(field);
                field->setValue(array.at(index).toDouble());
            }
        } else if (kind == "bool") {
            auto *field = qobject_cast<QCheckBox *>(editor);
            if (field != nullptr && value.isBool()) {
                const QSignalBlocker blocker(field);
                field->setChecked(value.toBool());
            }
        } else if (kind == "choice") {
            auto *field = qobject_cast<QComboBox *>(editor);
            if (field != nullptr && value.isString()) {
                const QSignalBlocker blocker(field);
                field->setCurrentIndex(field->findText(value.toString(),
                                                        Qt::MatchFixedString));
            }
        } else if (kind == "choiceArray") {
            auto *field = qobject_cast<QComboBox *>(editor);
            const int index = editor->property("inspectorValueIndex").toInt();
            const QJsonArray array = value.toArray();
            if (field != nullptr && index >= 0 && index < array.size()) {
                const QSignalBlocker blocker(field);
                field->setCurrentText(array.at(index).toString());
            }
        } else if (kind == "text") {
            auto *field = qobject_cast<QLineEdit *>(editor);
            if (field != nullptr && value.isString()) {
                const QSignalBlocker blocker(field);
                field->setText(value.toString());
            }
        } else if (kind == "array") {
            auto *field = qobject_cast<QLineEdit *>(editor);
            if (field == nullptr || !value.isArray())
                continue;
            QStringList entries;
            for (const QJsonValue &entry : value.toArray()) {
                entries.append(entry.isString()
                                   ? entry.toString()
                                   : QString::number(entry.toDouble()));
            }
            const QSignalBlocker blocker(field);
            field->setText(entries.join(", "));
        } else if (kind == "action") {
            auto *field = qobject_cast<QToolButton *>(editor);
            if (field == nullptr || !value.isArray())
                continue;
            const QJsonArray actions = value.toArray();
            const int index = editor->property("inspectorValueIndex").toInt();
            const QString action = index >= 0 && index < actions.size()
                                       ? actions.at(index).toString()
                                       : QString();
            field->setProperty("actionValue", action);
            field->setText(action.isEmpty() ? "Select Action" : action);
        } else if (kind == "color") {
            const QJsonArray array = value.toArray();
            if (array.size() < 3)
                continue;
            const bool normalized =
                std::all_of(array.begin(), array.end(), [](QJsonValue entry) {
                    return entry.toDouble() <= 1.0;
                });
            const double factor = normalized ? 255.0 : 1.0;
            const QColor color(
                std::clamp(static_cast<int>(array.at(0).toDouble() * factor), 0,
                           255),
                std::clamp(static_cast<int>(array.at(1).toDouble() * factor), 0,
                           255),
                std::clamp(static_cast<int>(array.at(2).toDouble() * factor), 0,
                           255),
                array.size() > 3
                    ? std::clamp(
                          static_cast<int>(array.at(3).toDouble() * factor), 0,
                          255)
                    : 255);
            auto *swatch = editor->findChild<QPushButton *>();
            auto *text = editor->findChild<QLineEdit *>();
            if (swatch != nullptr) {
                swatch->setIcon(styling::colorSwatch(color, QSize(22, 14)));
                swatch->setIconSize(QSize(22, 14));
            }
            if (text != nullptr) {
                const QSignalBlocker blocker(text);
                text->setText(color.name(QColor::HexArgb).toUpper());
            }
        }
    }
}

QStringList choicesFor(const QString &path) {
    const QString key = path.section('/', -1).toLower();
    if (path.startsWith("/variables/"))
        return {};
    if (key == "emissiontype")
        return {"fountain", "ambient"};
    if (key == "wrappingmodes" || key == "wrappingmodet" ||
        key == "wraps" || key == "wrapt")
        return {"repeat", "mirroredRepeat", "clampToEdge", "clampToBorder"};
    if (key == "minifyingfilter" || key == "magnifyingfilter" ||
        key == "minfilter" || key == "magfilter")
        return {"nearest", "linear"};
    if (key == "texturetype")
        return {"color", "specular", "cubemap", "normal", "parallax",
                "metallic", "roughness", "ao", "pbrPack", "opacity", "depth",
                "hdr"};
    if (key == "scheme")
        return {"simple", "loop"};
    if (key == "bendtype")
        return {"none", "distance", "dihedral"};
    if (key == "motiontype")
        return {"static", "dynamic", "kinematic"};
    if (key == "space")
        return {"world", "local"};
    if (key == "mode" && path.contains("transmission"))
        return {"automatic", "manual"};
    if (key == "mode" && (path.contains("spring") ||
                           path.contains("settings")))
        return {"frequencyAndDamping", "stiffnessAndDamping"};
    if (key == "type" && path.contains("transmission")) {
        return {"automatic", "manual"};
    }
    if (key == "type" && path.contains("collider")) {
        return {"box", "sphere", "capsule", "mesh"};
    }
    if (key == "condition")
        return {"clear", "rain", "snow", "storm"};
    return {};
}

QDoubleSpinBox *numberField(double value, QWidget *parent) {
    auto *field = new ScrubbableDoubleSpinBox(parent);
    field->setObjectName("inspectorNumberField");
    field->setRange(-1000000000.0, 1000000000.0);
    field->setDecimals(4);
    field->setMinimumHeight(34);
    field->setSingleStep(0.1);
    field->setButtonSymbols(QAbstractSpinBox::UpDownArrows);
    field->setValue(value);
    field->setKeyboardTracking(true);
    return field;
}

QJsonValue adaptedSyncValue(const QJsonValue &source, const QJsonValue &target,
                            const QString &path) {
    if (target.isDouble()) {
        if (source.isDouble())
            return source;
        const QJsonArray values = source.toArray();
        if (values.isEmpty())
            return target;
        if (path.endsWith("/radius", Qt::CaseInsensitive)) {
            double maximum = 0.0;
            for (const QJsonValue &value : values)
                maximum = std::max(maximum, std::abs(value.toDouble()));
            return maximum * 0.5;
        }
        if (path.endsWith("/height", Qt::CaseInsensitive) &&
            values.size() > 1) {
            return values.at(1);
        }
        return values.first();
    }
    if (!target.isArray())
        return source;
    const int dimensions = target.toArray().size();
    QJsonArray result;
    if (source.isDouble()) {
        while (result.size() < dimensions)
            result.append(source);
        return result;
    }
    const QJsonArray values = source.toArray();
    for (int index = 0; index < dimensions; ++index) {
        result.append(index < values.size() ? values.at(index)
                      : values.isEmpty()    ? QJsonValue(0.0)
                                            : values.last());
    }
    return result;
}

void setNumericEditorValue(QWidget *editor, const QJsonValue &value) {
    QList<QDoubleSpinBox *> fields = editor->findChildren<QDoubleSpinBox *>();
    if (auto *field = qobject_cast<QDoubleSpinBox *>(editor))
        fields.prepend(field);
    const QJsonArray values = value.toArray();
    for (int index = 0; index < fields.size(); ++index) {
        QSignalBlocker blocker(fields.at(index));
        fields.at(index)->setValue(value.isDouble() ? value.toDouble()
                                   : index < values.size()
                                       ? values.at(index).toDouble()
                                       : 0.0);
    }
}

void addSyncPicker(QHBoxLayout *layout, const QString &path,
                   const QJsonValue &current, const PropertyChanged &changed,
                   const SyncProvider &provider, QWidget *valueEditor,
                   QWidget *parent) {
    auto *button = new styling::ToolButton(parent);
    button->setObjectName("inspectorSyncButton");
    button->setIcon(QIcon(":/editor/assets/link.svg"));
    button->setToolTip("Match this value with another property");
    button->setPopupMode(QToolButton::InstantPopup);
    auto showMatch = [button, valueEditor](const QString &name) {
        const bool matched = !name.isEmpty();
        valueEditor->setVisible(!matched);
        button->setText(name);
        button->setToolButtonStyle(matched ? Qt::ToolButtonTextBesideIcon
                                           : Qt::ToolButtonIconOnly);
        button->setProperty("matched", matched);
        button->setSizePolicy(matched ? QSizePolicy::Expanding
                                      : QSizePolicy::Fixed,
                              QSizePolicy::Preferred);
        button->setMinimumWidth(matched ? 180 : 22);
        button->setToolTip(
            matched ? QStringLiteral("Matched to %1. Click to change").arg(name)
                    : "Match this value with another property");
        button->style()->unpolish(button);
        button->style()->polish(button);
    };
    showMatch(provider.matchedName ? provider.matchedName(path) : QString());
    auto *menu = new QMenu(button);
    menu->setMinimumWidth(360);
    auto *searchAction = new QWidgetAction(menu);
    auto *search = new PickerSearchField(menu);
    search->setPlaceholderText("Search properties");
    search->setClearButtonEnabled(true);
    search->setMinimumWidth(340);
    searchAction->setDefaultWidget(search);
    menu->addAction(searchAction);
    menu->addSeparator();
    auto searchable = std::make_shared<QList<QAction *>>();
    auto generated = std::make_shared<QList<QAction *>>();
    QObject::connect(
        search, &QLineEdit::textChanged, menu,
        [searchable](const QString &text) {
            const QString query = text.trimmed().toLower();
            for (QAction *action : *searchable) {
                action->setVisible(
                    query.isEmpty() ||
                    action->property("searchText").toString().contains(query));
            }
        });
    QObject::connect(
        menu, &QMenu::aboutToShow, search,
        [menu, search, searchable, generated, provider, current, path, changed,
         showMatch, valueEditor] {
            for (QAction *action : *generated) {
                menu->removeAction(action);
                action->deleteLater();
            }
            generated->clear();
            searchable->clear();
            QAction *manual = menu->addAction("Enter value manually", menu,
                                              [provider, path, showMatch] {
                                                  if (provider.clearMatch)
                                                      provider.clearMatch(path);
                                                  showMatch(QString());
                                              });
            manual->setProperty("searchText", "enter value manually unlink");
            searchable->append(manual);
            generated->append(manual);
            QAction *section = menu->addSeparator();
            generated->append(section);
            const SyncOptions options =
                provider ? provider(current) : SyncOptions{};
            for (const SyncOption &option : options) {
                QAction *action = menu->addAction(
                    option.label, menu,
                    [current, option, path, changed, provider, showMatch,
                     valueEditor] {
                        const QJsonValue matched =
                            adaptedSyncValue(option.value, current, path);
                        changed(path, matched);
                        setNumericEditorValue(valueEditor, matched);
                        if (provider.setMatch)
                            provider.setMatch(path, option.source);
                        showMatch(option.label);
                    });
                action->setProperty("searchText", option.label.toLower());
                searchable->append(action);
                generated->append(action);
            }
            if (options.isEmpty()) {
                QAction *empty = menu->addAction("No compatible properties");
                empty->setEnabled(false);
                generated->append(empty);
            }
            search->clear();
            search->setFocus();
        });
    button->setMenu(menu);
    layout->addWidget(button);
}

void connectLiveText(QLineEdit *field, const std::function<void()> &commit) {
    auto *timer = new QTimer(field);
    timer->setSingleShot(true);
    timer->setInterval(160);
    QObject::connect(field, &QLineEdit::textEdited, timer,
                     [timer] { timer->start(); });
    QObject::connect(timer, &QTimer::timeout, field, commit);
    QObject::connect(field, &QLineEdit::editingFinished, field,
                     [timer, commit] {
                         timer->stop();
                         commit();
                     });
}

QWidget *vectorField(const QJsonArray &value, const PropertyChanged &changed,
                     const QString &path, const SyncProvider &syncProvider,
                     QWidget *parent) {
    auto *field = new QFrame(parent);
    field->setObjectName("inspectorVectorField");
    auto *layout = new QHBoxLayout(field);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);
    auto *valueEditor = new QWidget(field);
    auto *valueLayout = new QHBoxLayout(valueEditor);
    valueLayout->setContentsMargins(0, 0, 0, 0);
    valueLayout->setSpacing(6);
    layout->addWidget(valueEditor, 1);
    auto values = value;
    const int dimensions = std::clamp(static_cast<int>(value.size()), 2, 3);
    while (values.size() < dimensions)
        values.append(0.0);
    const QStringList axes{"X", "Y", "Z"};
    QList<QDoubleSpinBox *> boxes;
    for (int index = 0; index < dimensions; ++index) {
        auto *axisField = new QFrame(valueEditor);
        axisField->setObjectName("inspectorAxisField");
        auto *axisLayout = new QHBoxLayout(axisField);
        axisLayout->setContentsMargins(6, 0, 4, 0);
        axisLayout->setSpacing(4);
        auto *axis = new QLabel(axes.at(index), axisField);
        axis->setObjectName("inspectorAxis" + axes.at(index));
        axis->setFixedWidth(10);
        auto *box = numberField(values.at(index).toDouble(), axisField);
        box->setButtonSymbols(QAbstractSpinBox::UpDownArrows);
        box->setMinimumWidth(40);
        box->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        box->setAlignment(Qt::AlignRight);
        box->setAccessibleName(QStringLiteral("%1 %2").arg(path, axes.at(index)));
        tagEditor(box, path, "vector", index);
        boxes.append(box);
        axisLayout->addWidget(axis);
        axisLayout->addWidget(box, 1);
        valueLayout->addWidget(axisField, 1);
    }
    auto commit = [boxes, changed, path] {
        QJsonArray result;
        for (QDoubleSpinBox *box : boxes)
            result.append(box->value());
        changed(path, result);
    };
    for (QDoubleSpinBox *box : boxes) {
        QObject::connect(box, &QDoubleSpinBox::valueChanged, field,
                         [commit](double) { commit(); });
    }
    addSyncPicker(layout, path, value, changed, syncProvider, valueEditor,
                  field);
    return field;
}

QWidget *colorField(const QJsonArray &value, const PropertyChanged &changed,
                    const QString &path, QWidget *parent) {
    auto *field = new QFrame(parent);
    field->setObjectName("inspectorColorField");
    tagEditor(field, path, "color");
    auto *layout = new QHBoxLayout(field);
    layout->setContentsMargins(3, 2, 3, 2);
    layout->setSpacing(5);
    const bool normalized =
        std::all_of(value.begin(), value.end(), [](const QJsonValue &entry) {
            return entry.toDouble() <= 1.0;
        });
    const double factor = normalized ? 255.0 : 1.0;
    QColor color(
        std::clamp(static_cast<int>(value.at(0).toDouble() * factor), 0, 255),
        std::clamp(static_cast<int>(value.at(1).toDouble() * factor), 0, 255),
        std::clamp(static_cast<int>(value.at(2).toDouble() * factor), 0, 255),
        value.size() > 3
            ? std::clamp(static_cast<int>(value.at(3).toDouble() * factor), 0,
                         255)
            : 255);
    auto *swatch = new styling::Button(field);
    swatch->setObjectName("inspectorColorSwatch");
    swatch->setFixedSize(30, 22);
    auto *text = new QLineEdit(field);
    text->setObjectName("inspectorColorText");
    auto updateDisplay = [swatch, text](const QColor &next) {
        swatch->setIcon(styling::colorSwatch(next, QSize(22, 14)));
        swatch->setIconSize(QSize(22, 14));
        text->setText(next.name(QColor::HexArgb).toUpper());
    };
    updateDisplay(color);
    layout->addWidget(swatch);
    layout->addWidget(text, 1);
    QObject::connect(
        swatch, &QPushButton::clicked, field,
        [field, text, color, normalized, value, changed, path, updateDisplay] {
            const QColor current(text->text());
            const QColor next = QColorDialog::getColor(
                current.isValid() ? current : color, field, "Choose Color",
                QColorDialog::ShowAlphaChannel);
            if (!next.isValid())
                return;
            updateDisplay(next);
            const double divisor = normalized ? 255.0 : 1.0;
            QJsonArray result{next.red() / divisor, next.green() / divisor,
                              next.blue() / divisor};
            if (value.size() > 3)
                result.append(next.alpha() / divisor);
            changed(path, result);
        });
    QObject::connect(text, &QLineEdit::editingFinished, field,
                     [text, normalized, value, changed, path, updateDisplay] {
                         const QColor next(text->text());
                         if (!next.isValid())
                             return;
                         updateDisplay(next);
                         const double divisor = normalized ? 255.0 : 1.0;
                         QJsonArray result{next.red() / divisor,
                                           next.green() / divisor,
                                           next.blue() / divisor};
                         if (value.size() > 3)
                             result.append(next.alpha() / divisor);
                         changed(path, result);
                     });
    return field;
}

QStringList anchorChoices() {
    return {"topLeft",     "topCenter",  "topRight",     "centerLeft", "center",
            "centerRight", "bottomLeft", "bottomCenter", "bottomRight"};
}

QWidget *enumArrayField(const QJsonArray &value, const QStringList &choices,
                        const PropertyChanged &changed, const QString &path,
                        QWidget *parent) {
    auto *field = new QFrame(parent);
    field->setObjectName("inspectorEnumArrayField");
    auto *layout = new QVBoxLayout(field);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);

    auto *add = new styling::ToolButton(field);
    add->setIcon(styling::icon(styling::Icon::Plus, "#8498A8"));
    add->setText("Add Anchor");
    add->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    add->setToolTip("Add anchor");
    layout->addWidget(add, 0, Qt::AlignLeft);

    for (int index = 0; index < value.size(); ++index) {
        auto *row = new QWidget(field);
        auto *rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(0, 0, 0, 0);
        rowLayout->setSpacing(5);
        auto *label =
            new QLabel(QStringLiteral("Anchor %1").arg(index + 1), row);
        label->setMinimumWidth(70);
        auto *choice = new QComboBox(row);
        choice->addItems(choices);
        choice->setCurrentText(value.at(index).toString());
        tagEditor(choice, path, "choiceArray", index);
        auto *remove = new styling::ToolButton(row);
        remove->setIcon(styling::icon(styling::Icon::Trash, "#A17F7F"));
        remove->setToolTip("Remove anchor");
        rowLayout->addWidget(label);
        rowLayout->addWidget(choice, 1);
        rowLayout->addWidget(remove);
        layout->addWidget(row);

        QObject::connect(
            choice, &QComboBox::currentTextChanged, field,
            [choice, value, index, changed, path](const QString &) {
                QJsonArray result = value;
                result.replace(index, choice->currentText());
                changed(path, result);
            });
        QObject::connect(remove, &QToolButton::clicked, field,
                         [value, index, changed, path] {
                             QJsonArray result = value;
                             result.removeAt(index);
                             changed(path, result);
                         });
    }

    QObject::connect(add, &QToolButton::clicked, field,
                     [value, choices, changed, path] {
                         QJsonArray result = value;
                         result.append(choices.value(0));
                         changed(path, result);
                     });
    return field;
}

void addPropertyRows(QVBoxLayout *layout, const QJsonObject &properties,
                     const QString &path, const PropertyChanged &changed,
                     const SyncProvider &syncProvider, QWidget *parent);

QWidget *primitiveField(const QString &name, const QString &path,
                        const QJsonValue &value, const PropertyChanged &changed,
                        const SyncProvider &syncProvider, QWidget *parent) {
    if (value.isBool()) {
        auto *field = new QCheckBox(parent);
        tagEditor(field, path, "bool");
        field->setChecked(value.toBool());
        QObject::connect(
            field, &QCheckBox::toggled, parent,
            [changed, path](bool checked) { changed(path, checked); });
        return field;
    }
    if (value.isDouble()) {
        auto *container = new QFrame(parent);
        container->setObjectName("inspectorNumericField");
        auto *layout = new QHBoxLayout(container);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(2);
        auto *field = numberField(value.toDouble(), container);
        if (!path.startsWith("/variables/")) {
            if (name.compare("radius", Qt::CaseInsensitive) == 0)
                field->setRange(0.001, 1000000.0);
            if (name.compare("vertexRadius", Qt::CaseInsensitive) == 0 ||
                name.compare("spawnRadius", Qt::CaseInsensitive) == 0)
                field->setRange(0.0, 1000000.0);
            if (name.compare("sectorCount", Qt::CaseInsensitive) == 0) {
                field->setRange(3.0, 512.0);
                field->setDecimals(0);
                field->setSingleStep(1.0);
            }
            if (name.compare("stackCount", Qt::CaseInsensitive) == 0) {
                field->setRange(2.0, 256.0);
                field->setDecimals(0);
                field->setSingleStep(1.0);
            }
            field->setValue(value.toDouble());
        }
        tagEditor(field, path, "number");
        layout->addWidget(field, 1);
        addSyncPicker(layout, path, value, changed, syncProvider, field,
                      container);
        QObject::connect(
            field, &QDoubleSpinBox::valueChanged, container,
            [field, changed, path](double) { changed(path, field->value()); });
        return container;
    }
    if (value.isArray()) {
        const QJsonArray array = value.toArray();
        if (name.compare("anchors", Qt::CaseInsensitive) == 0) {
            return enumArrayField(array, anchorChoices(), changed, path,
                                  parent);
        }
        if (isColorProperty(name, array)) {
            return colorField(array, changed, path, parent);
        }
        if ((array.size() == 2 || array.size() == 3) && isNumericArray(array)) {
            return vectorField(array, changed, path, syncProvider, parent);
        }
        auto *field = new QLineEdit(parent);
        tagEditor(field, path, "array");
        QStringList entries;
        for (const QJsonValue &entry : array) {
            entries.append(entry.isString()
                               ? entry.toString()
                               : QString::number(entry.toDouble()));
        }
        field->setText(entries.join(", "));
        field->setPlaceholderText("No items");
        connectLiveText(field, [field, array, changed, path] {
            QJsonArray result;
            for (const QString &entry :
                 field->text().split(',', Qt::SkipEmptyParts)) {
                const QString value = entry.trimmed();
                bool numeric = false;
                const double number = value.toDouble(&numeric);
                result.append(!array.isEmpty() && array.first().isDouble() &&
                                      numeric
                                  ? QJsonValue(number)
                                  : QJsonValue(value));
            }
            changed(path, result);
        });
        return field;
    }
    const QStringList choices = choicesFor(path);
    if (!choices.isEmpty()) {
        auto *field = new QComboBox(parent);
        tagEditor(field, path, "choice");
        field->addItems(choices);
        const QString current = value.toString();
        const int currentIndex = field->findText(current, Qt::MatchFixedString);
        if (currentIndex >= 0) {
            field->setCurrentIndex(currentIndex);
        } else {
            field->addItem(current);
            field->setCurrentIndex(field->count() - 1);
        }
        QObject::connect(
            field, &QComboBox::currentTextChanged, parent,
            [changed, path](const QString &text) { changed(path, text); });
        return field;
    }
    auto *field = new QLineEdit(value.toString(), parent);
    tagEditor(field, path, "text");
    const auto commit = [field, changed, path] { changed(path, field->text()); };
    if (path == "/texture")
        QObject::connect(field, &QLineEdit::editingFinished, field, commit);
    else
        connectLiveText(field, commit);
    return field;
}

QFrame *propertyRow(const QString &label, QWidget *editor, QWidget *parent) {
    auto *row = new QFrame(parent);
    row->setObjectName("inspectorPropertyRow");
    auto *layout = new QVBoxLayout(row);
    layout->setContentsMargins(0, 6, 0, 6);
    layout->setSpacing(6);
    auto *name = new QLabel(label, row);
    name->setObjectName("inspectorPropertyLabel");
    name->setWordWrap(true);
    name->setTextFormat(Qt::PlainText);
    name->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    name->setBuddy(editor);
    editor->setAccessibleName(label);
    layout->addWidget(name);
    layout->addWidget(editor);
    return row;
}

void addPropertyRows(QVBoxLayout *layout, const QJsonObject &properties,
                     const QString &path, const PropertyChanged &changed,
                     const SyncProvider &syncProvider, QWidget *parent) {
    for (auto iterator = properties.begin(); iterator != properties.end();
         ++iterator) {
        const QString key = iterator.key();
        const QString nextPath = childPath(path, key);
        if (iterator.value().isObject()) {
            auto *group = new QFrame(parent);
            group->setObjectName("inspectorNestedGroup");
            auto *groupLayout = new QVBoxLayout(group);
            groupLayout->setContentsMargins(8, 6, 8, 7);
            groupLayout->setSpacing(2);
            auto *title = new QLabel(humanize(key), group);
            title->setObjectName("inspectorNestedTitle");
            groupLayout->addWidget(title);
            addPropertyRows(groupLayout, iterator.value().toObject(), nextPath,
                            changed, syncProvider, group);
            layout->addWidget(group);
            continue;
        }
        if (iterator.value().isArray()) {
            const QJsonArray array = iterator.value().toArray();
            const bool structuredArray =
                (!array.isEmpty() && array.first().isObject()) ||
                key.compare("wheels", Qt::CaseInsensitive) == 0 ||
                key.compare("differentials", Qt::CaseInsensitive) == 0;
            if (structuredArray) {
                auto *group = new QFrame(parent);
                group->setObjectName("inspectorNestedGroup");
                auto *groupLayout = new QVBoxLayout(group);
                groupLayout->setContentsMargins(8, 6, 8, 7);
                groupLayout->setSpacing(3);
                auto *heading = new QWidget(group);
                auto *headingLayout = new QHBoxLayout(heading);
                headingLayout->setContentsMargins(0, 0, 0, 0);
                headingLayout->setSpacing(4);
                auto *title = new QLabel(humanize(key), heading);
                title->setObjectName("inspectorNestedTitle");
                auto *add = new styling::ToolButton(heading);
                add->setObjectName("inspectorArrayButton");
                add->setIcon(styling::icon(styling::Icon::Plus, "#8498A8"));
                add->setToolTip("Add item");
                add->setToolTip(QStringLiteral("Add %1").arg(humanize(key)));
                headingLayout->addWidget(title, 1);
                headingLayout->addWidget(add);
                groupLayout->addWidget(heading);
                QObject::connect(
                    add, &QToolButton::clicked, group,
                    [array, key, nextPath, changed] {
                        QJsonArray result = array;
                        result.append(
                            key.compare("wheels", Qt::CaseInsensitive) == 0
                                ? vehicleWheelSchema()
                                : vehicleDifferentialSchema());
                        changed(nextPath, result);
                    });
                for (int index = 0; index < array.size(); ++index) {
                    auto *itemHeading = new QWidget(group);
                    auto *itemHeadingLayout = new QHBoxLayout(itemHeading);
                    itemHeadingLayout->setContentsMargins(0, 0, 0, 0);
                    itemHeadingLayout->setSpacing(4);
                    auto *itemTitle = new QLabel(
                        QStringLiteral("%1 %2")
                            .arg(key.compare("wheels", Qt::CaseInsensitive) == 0
                                     ? "Wheel"
                                     : "Differential")
                            .arg(index + 1),
                        itemHeading);
                    itemTitle->setObjectName("inspectorArrayTitle");
                    auto *remove = new styling::ToolButton(itemHeading);
                    remove->setObjectName("inspectorArrayButton");
                    remove->setIcon(
                        styling::icon(styling::Icon::Trash, "#A17F7F"));
                    remove->setToolTip("Remove item");
                    remove->setToolTip("Remove");
                    itemHeadingLayout->addWidget(itemTitle, 1);
                    itemHeadingLayout->addWidget(remove);
                    groupLayout->addWidget(itemHeading);
                    QObject::connect(remove, &QToolButton::clicked, group,
                                     [array, index, nextPath, changed] {
                                         QJsonArray result = array;
                                         result.removeAt(index);
                                         changed(nextPath, result);
                                     });
                    addPropertyRows(groupLayout, array.at(index).toObject(),
                                    nextPath + '/' + QString::number(index),
                                    changed, syncProvider, group);
                }
                layout->addWidget(group);
                continue;
            }
        }
        QWidget *editor = primitiveField(key, nextPath, iterator.value(),
                                         changed, syncProvider, parent);
        layout->addWidget(propertyRow(humanize(key), editor, parent));
    }
}

QString syncPointerSegment(QString value) {
    return value.replace('~', "~0").replace('/', "~1");
}

void collectSyncOptions(const QString &label, const QJsonValue &value,
                        const QJsonObject &source, const QString &path,
                        SyncOptions &options) {
    if (value.isDouble()) {
        QJsonObject endpoint = source;
        endpoint.insert("path", path);
        endpoint.insert("fallback", value);
        options.append({label, value, endpoint});
        return;
    }
    if (value.isArray()) {
        const QJsonArray array = value.toArray();
        if (!array.isEmpty() && isNumericArray(array)) {
            QJsonObject endpoint = source;
            endpoint.insert("path", path);
            endpoint.insert("fallback", value);
            options.append({label, value, endpoint});
            return;
        }
        for (int index = 0; index < array.size(); ++index) {
            if (array.at(index).isObject()) {
                collectSyncOptions(
                    QStringLiteral("%1 %2").arg(label).arg(index + 1),
                    array.at(index), source,
                    path + '/' + QString::number(index), options);
            }
        }
        return;
    }
    if (!value.isObject())
        return;
    const QJsonObject object = value.toObject();
    for (auto iterator = object.begin(); iterator != object.end(); ++iterator) {
        const QString childLabel =
            label.isEmpty() ? humanize(iterator.key())
                            : label + " · " + humanize(iterator.key());
        collectSyncOptions(childLabel, iterator.value(), source,
                           path + '/' + syncPointerSegment(iterator.key()),
                           options);
    }
}

SyncProvider makeSyncProvider(const SyncOptions &options) {
    SyncProvider provider;
    provider.options = [options](const QJsonValue &target) {
        SyncOptions compatible;
        for (const auto &option : options) {
            if ((target.isDouble() &&
                 (option.value.isDouble() || option.value.isArray())) ||
                (target.isArray() &&
                 (option.value.isDouble() || option.value.isArray()))) {
                compatible.append(option);
            }
        }
        return compatible;
    };
    return provider;
}

QJsonObject syncTargetAtPath(QJsonObject target, const QString &path) {
    target.insert("path", target.value("path").toString() + path);
    return target;
}

SyncProvider bindSyncProvider(const SyncProvider &provider,
                              ViewportPanel *viewport, QJsonObject *scene,
                              const QJsonObject &target) {
    SyncProvider bound = provider;
    bound.matchedName = [provider, scene, target](const QString &path) {
        const QJsonObject endpoint = syncTargetAtPath(target, path);
        const QJsonArray bindings = scene->value("propertySyncs").toArray();
        for (const QJsonValue &entry : bindings) {
            const QJsonObject binding = entry.toObject();
            if (binding.value("target").toObject() != endpoint)
                continue;
            const QJsonObject source = binding.value("source").toObject();
            for (const SyncOption &option : provider(QJsonValue(0.0))) {
                if (option.source == source)
                    return option.label;
            }
        }
        return QString();
    };
    bound.setMatch = [viewport, target](const QString &path,
                                        const QJsonObject &source) {
        if (viewport != nullptr)
            viewport->setRuntimePropertySync(syncTargetAtPath(target, path),
                                             source);
    };
    bound.clearMatch = [viewport, target](const QString &path) {
        if (viewport != nullptr)
            viewport->clearRuntimePropertySync(syncTargetAtPath(target, path));
    };
    return bound;
}

QJsonValue objectSyncReference(const QJsonObject &object) {
    const QJsonValue id = object.value("properties").toObject().value("id");
    if (id.isString() && !id.toString().isEmpty())
        return id;
    if (id.isDouble())
        return QString::number(id.toInt());
    return object.value("name");
}

QFrame *componentCard(const QString &title, const QJsonObject &properties,
                      const QString &path, const PropertyChanged &changed,
                      QWidget *parent, const SyncProvider &syncProvider = {},
                      const std::function<void()> &remove = {},
                      const QString &scope = {}) {
    auto *card = new QFrame(parent);
    card->setObjectName("inspectorComponent");
    card->setProperty("inspectorScope", scope);
    auto *layout = new QVBoxLayout(card);
    layout->setContentsMargins(8, 4, 8, 10);
    layout->setSpacing(2);
    auto *headerRow = new QWidget(card);
    headerRow->setObjectName("inspectorComponentHeaderRow");
    auto *headerLayout = new QHBoxLayout(headerRow);
    headerLayout->setContentsMargins(0, 0, 3, 0);
    headerLayout->setSpacing(2);
    auto *header = new QToolButton(headerRow);
    header->setObjectName("inspectorComponentHeader");
    header->setText(title);
    header->setCheckable(true);
    header->setChecked(true);
    header->setIcon(styling::icon(styling::Icon::CaretDown, "#8490A4"));
    header->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    header->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    header->setFocusPolicy(Qt::StrongFocus);
    headerLayout->addWidget(header, 1);
    if (remove) {
        auto *removeButton = new styling::ToolButton(headerRow);
        removeButton->setObjectName("inspectorComponentRemoveButton");
        removeButton->setIcon(QIcon(":/editor/assets/close.svg"));
        removeButton->setToolTip(QStringLiteral("Remove %1").arg(title));
        headerLayout->addWidget(removeButton);
        QObject::connect(removeButton, &QToolButton::clicked, card, remove);
    }
    layout->addWidget(headerRow);
    auto *body = new QWidget(card);
    body->setObjectName("inspectorComponentBody");
    auto *bodyLayout = new QVBoxLayout(body);
    bodyLayout->setContentsMargins(4, 2, 4, 0);
    bodyLayout->setSpacing(5);
    QJsonObject fields = properties;
    if (fields.value("collider").isObject()) {
        auto collider = fields.value("collider").toObject();
        if (!collider.contains("offset"))
            collider.insert("offset", QJsonArray{0.0, 0.0, 0.0});
        fields.insert("collider", collider);
    }
    addPropertyRows(bodyLayout, fields, path, changed, syncProvider, body);
    layout->addWidget(body);
    QObject::connect(
        header, &QToolButton::toggled, card, [header, body](bool expanded) {
            body->setVisible(expanded);
            header->setIcon(styling::icon(expanded ? styling::Icon::CaretDown
                                                   : styling::Icon::CaretRight,
                                          "#8490A4"));
        });
    return card;
}

QFrame *controllerActionsCard(const QJsonArray &actions, bool automaticMoving,
                              const QString &projectFile,
                              const PropertyChanged &changed, QWidget *parent) {
    auto *card = new QFrame(parent);
    card->setObjectName("inspectorComponent");
    card->setProperty("inspectorScope", "camera:actions");
    auto *layout = new QVBoxLayout(card);
    layout->setContentsMargins(8, 4, 8, 10);
    layout->setSpacing(2);
    auto *header = new QToolButton(card);
    header->setObjectName("inspectorComponentHeader");
    header->setText("Controller Actions");
    header->setCheckable(true);
    header->setChecked(true);
    header->setIcon(styling::icon(styling::Icon::CaretDown, "#8490A4"));
    header->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    header->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    header->setFocusPolicy(Qt::StrongFocus);
    layout->addWidget(header);
    auto *body = new QWidget(card);
    body->setObjectName("inspectorComponentBody");
    auto *bodyLayout = new QVBoxLayout(body);
    bodyLayout->setContentsMargins(4, 2, 4, 0);
    bodyLayout->setSpacing(5);
    auto *automatic = new QCheckBox("Enable Automatic Movement", body);
    automatic->setChecked(automaticMoving);
    automatic->setCursor(Qt::PointingHandCursor);
    tagEditor(automatic, "/automaticMoving", "bool");
    bodyLayout->addWidget(automatic);
    QObject::connect(
        automatic, &QCheckBox::toggled, body,
        [changed](bool checked) { changed("/automaticMoving", checked); });
    const QStringList labels{"Movement", "Look", "Vertical"};
    QList<QToolButton *> pickers;
    for (int index = 0; index < labels.size(); ++index) {
        auto *picker = new styling::ToolButton(body);
        picker->setObjectName("inspectorActionPicker");
        picker->setPopupMode(QToolButton::InstantPopup);
        picker->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        picker->setIcon(styling::icon(styling::Icon::CaretDown, "#8490A4"));
        const QString current =
            index < actions.size() ? actions.at(index).toString() : QString();
        picker->setProperty("actionValue", current);
        picker->setProperty("actionIndex", index);
        picker->setText(current.isEmpty() ? "Select Action" : current);
        tagEditor(picker, "/actions", "action", index);
        pickers.append(picker);
        bodyLayout->addWidget(propertyRow(labels.at(index), picker, body));
    }
    auto commit = [pickers, changed] {
        QJsonArray result;
        for (QToolButton *picker : pickers)
            result.append(picker->property("actionValue").toString());
        while (!result.isEmpty() && result.last().toString().isEmpty())
            result.removeAt(result.size() - 1);
        changed("/actions", result);
    };
    for (QToolButton *picker : pickers) {
        auto *menu = new QMenu(picker);
        auto *searchAction = new QWidgetAction(menu);
        auto *search = new PickerSearchField(menu);
        search->setPlaceholderText("Search actions");
        search->setClearButtonEnabled(true);
        search->setMinimumWidth(260);
        searchAction->setDefaultWidget(search);
        menu->addAction(searchAction);
        menu->addSeparator();
        QObject::connect(
            menu, &QMenu::aboutToShow, menu,
            [menu, search, picker, projectFile, commit] {
                const QList<QAction *> existing = menu->actions();
                for (QAction *action : existing) {
                    if (action->property("actionChoice").toBool()) {
                        menu->removeAction(action);
                        delete action;
                    }
                }
                QAction *none = menu->addAction("Unassigned");
                none->setProperty("actionChoice", true);
                none->setProperty("searchText", "unassigned none");
                QObject::connect(
                    none, &QAction::triggered, picker, [picker, commit] {
                        picker->setProperty("actionValue", QString());
                        picker->setText("Select Action");
                        commit();
                    });
                const QStringList names =
                    InputActionsDialog::actionNamesForProject(projectFile);
                for (const QString &name : names) {
                    QAction *choice = menu->addAction(name);
                    choice->setProperty("actionChoice", true);
                    choice->setProperty("searchText", name.toLower());
                    QObject::connect(choice, &QAction::triggered, picker,
                                     [picker, name, commit] {
                                         picker->setProperty("actionValue",
                                                             name);
                                         picker->setText(name);
                                         commit();
                                     });
                }
                if (names.isEmpty()) {
                    QAction *empty = menu->addAction(
                        "No actions yet — use Window → Controller Actions");
                    empty->setEnabled(false);
                    empty->setProperty("actionChoice", true);
                }
                search->clear();
                search->setFocus();
            });
        QObject::connect(
            search, &QLineEdit::textChanged, menu, [menu](const QString &text) {
                const QString query = text.trimmed().toLower();
                for (QAction *action : menu->actions()) {
                    if (!action->property("actionChoice").toBool() ||
                        !action->isEnabled())
                        continue;
                    action->setVisible(query.isEmpty() ||
                                       action->property("searchText")
                                           .toString()
                                           .contains(query));
                }
            });
        picker->setMenu(menu);
    }
    layout->addWidget(body);
    QObject::connect(
        header, &QToolButton::toggled, card, [header, body](bool expanded) {
            body->setVisible(expanded);
            header->setIcon(styling::icon(expanded ? styling::Icon::CaretDown
                                                   : styling::Icon::CaretRight,
                                          "#8490A4"));
        });
    return card;
}

QJsonObject findObjectInArray(const QJsonArray &objects, int id) {
    for (const QJsonValue &value : objects) {
        const QJsonObject object = value.toObject();
        if (object.value("id").toInt(-1) == id)
            return object;
        const QJsonObject child =
            findObjectInArray(object.value("children").toArray(), id);
        if (!child.isEmpty())
            return child;
    }
    return {};
}
} // namespace

InspectorPanel::InspectorPanel(ViewportPanel *viewport,
                               const QString &projectFile, QWidget *parent)
    : QWidget(parent), viewport(viewport), projectFile(projectFile) {
    setObjectName("inspectorPanel");
    setAcceptDrops(true);
    const QFileInfo projectInfo(projectFile);
    projectRoot = projectInfo.absoluteDir().absolutePath();
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    scrollArea = new QScrollArea(this);
    scrollArea->setObjectName("inspectorScroll");
    scrollArea->setWidgetResizable(true);
    scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    content = new QWidget(scrollArea);
    content->setObjectName("inspectorContent");
    contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(10, 4, 10, 12);
    contentLayout->setSpacing(8);
    contentLayout->setSizeConstraint(QLayout::SetMinAndMaxSize);
    scrollArea->setWidget(content);
    layout->addWidget(scrollArea);
    if (viewport != nullptr) {
        connect(viewport, &ViewportPanel::sceneChanged, this,
                &InspectorPanel::applyScene);
    }
    content->installEventFilter(this);
    connect(qApp, &QApplication::focusChanged, this,
            [this](QWidget *previous, QWidget *current) {
                if (rebuilding || previous == nullptr ||
                    !isAncestorOf(previous) || previous == current ||
                    fileTarget || cameraTarget || environmentTarget ||
                    inspectedObjectId < 0) {
                    return;
                }
                refreshObjectEditors(inspectedObject);
            });
    showEmptyState();
}

int InspectorPanel::contentHeight() const {
    return content->sizeHint().height();
}

bool InspectorPanel::eventFilter(QObject *watched, QEvent *event) {
    if (watched == content && event->type() == QEvent::LayoutRequest)
        emit contentHeightChanged();
    return QWidget::eventFilter(watched, event);
}

void InspectorPanel::applyScene(const QJsonObject &root) {
    if (root.isEmpty())
        return;
    scene = root;
    if (environmentTarget) {
        QJsonObject values = mergeObjects(
            environmentSchema(), scene.value("environment").toObject());
        QJsonObject atmosphere = values.take("atmosphere").toObject();
        QJsonObject globalLight = atmosphere.take("globalLight").toObject();
        QJsonObject clouds = atmosphere.take("clouds").toObject();
        QJsonObject weather = atmosphere.take("weather").toObject();
        const QList<QFrame *> cards = content->findChildren<QFrame *>();
        for (QFrame *card : cards) {
            if (card->objectName() != "inspectorComponent")
                continue;
            const QString scope = card->property("inspectorScope").toString();
            if (scope == "environment")
                refreshTaggedEditors(card, values);
            else if (scope == "environment:atmosphere")
                refreshTaggedEditors(card, atmosphere);
            else if (scope == "environment:globalLight")
                refreshTaggedEditors(card, globalLight);
            else if (scope == "environment:clouds")
                refreshTaggedEditors(card, clouds);
            else if (scope == "environment:weather")
                refreshTaggedEditors(card, weather);
        }
        return;
    }
    if (cameraTarget) {
        inspectedCamera = scene.value("camera").toObject();
        const QJsonObject transform{
            {"position", inspectedCamera.value("position")},
            {"target", inspectedCamera.value("target")}};
        const QJsonObject projection{
            {"orthographic", inspectedCamera.value("orthographic")},
            {"fov", inspectedCamera.value("fov")},
            {"orthoSize", inspectedCamera.value("orthoSize")},
            {"nearClip", inspectedCamera.value("nearClip")},
            {"farClip", inspectedCamera.value("farClip")}};
        const QJsonObject focus{
            {"focusDepth", inspectedCamera.value("focusDepth")},
            {"focusRange", inspectedCamera.value("focusRange")}};
        const QJsonObject controls{
            {"movementSpeed", inspectedCamera.value("movementSpeed")},
            {"mouseSensitivity", inspectedCamera.value("mouseSensitivity")},
            {"controllerLookSensitivity",
             inspectedCamera.value("controllerLookSensitivity")},
            {"lookSmoothness", inspectedCamera.value("lookSmoothness")},
            {"actions", inspectedCamera.value("actions").isArray()
                            ? inspectedCamera.value("actions")
                            : QJsonValue(QJsonArray{})}};
        const QList<QFrame *> cards = content->findChildren<QFrame *>();
        for (QFrame *card : cards) {
            if (card->objectName() != "inspectorComponent")
                continue;
            const QString scope = card->property("inspectorScope").toString();
            if (scope == "camera:transform")
                refreshTaggedEditors(card, transform);
            else if (scope == "camera:projection")
                refreshTaggedEditors(card, projection);
            else if (scope == "camera:focus")
                refreshTaggedEditors(card, focus);
            else if (scope == "camera:controls")
                refreshTaggedEditors(card, controls);
            else if (scope == "camera:actions")
                refreshTaggedEditors(
                    card,
                    QJsonObject{{"automaticMoving",
                                 inspectedCamera.value("automaticMoving")},
                                {"actions", inspectedCamera.value("actions")}});
        }
        return;
    }
    const int selected = scene.value("selectedId").toInt(-1);
    const bool selectionChanged = selected != lastRuntimeSelection;
    lastRuntimeSelection = selected;
    if (selectionChanged ||
        (!fileTarget && selected >= 0 && inspectedObjectId != selected)) {
        inspectRuntimeObject(selected);
    } else if (!fileTarget && inspectedObjectId >= 0) {
        const QJsonObject updated = findObject(inspectedObjectId);
        if (updated.isEmpty()) {
            inspectedObject = {};
            inspectedObjectId = -1;
            showEmptyState();
            return;
        }
        const bool structureChanged =
            updated.value("type") != inspectedObject.value("type") ||
            (updated.value("type").toString() == "terrain" &&
             updated.value("properties").toObject().value("heightmap") !=
                 inspectedObject.value("properties").toObject().value("heightmap")) ||
            !sameMaterialSlots(updated.value("materialSlots").toArray(),
                               inspectedObject.value("materialSlots").toArray()) ||
            jsonShape(updated.value("properties")) !=
                jsonShape(inspectedObject.value("properties")) ||
            updated.value("properties")
                    .toObject()
                    .value("material")
                    .toString()
                    .isEmpty() != inspectedObject.value("properties")
                                      .toObject()
                                      .value("material")
                                      .toString()
                                      .isEmpty() ||
            componentShape(updated.value("components").toArray()) !=
                componentShape(inspectedObject.value("components").toArray());
        inspectedObject = updated;
        if (structureChanged) {
            showObject(inspectedObject);
        } else {
            refreshObjectEditors(inspectedObject);
        }
    }
}

void InspectorPanel::inspectRuntimeObject(int id) {
    fileTarget = false;
    cameraTarget = false;
    environmentTarget = false;
    inspectedFile.clear();
    inspectedCamera = {};
    inspectedObjectId = id;
    lastRuntimeSelection = id;
    inspectedObject = findObject(id);
    if (inspectedObject.isEmpty()) {
        showEmptyState();
    } else {
        showObject(inspectedObject);
    }
}

void InspectorPanel::refreshObjectEditors(const QJsonObject &object) {
    if (nameField != nullptr && !isEditing(nameField)) {
        const QSignalBlocker blocker(nameField);
        nameField->setText(object.value("name").toString("Object"));
    }
    const QString type = object.value("type").toString("Object");
    QJsonObject objectProperties = object.value("properties").toObject();
    if (type.contains("light", Qt::CaseInsensitive) ||
        type.compare("sun", Qt::CaseInsensitive) == 0) {
        objectProperties = mergeObjects(lightSchema(type), objectProperties);
    }
    const QString materialPath = objectProperties.value("material").toString();
    objectProperties.remove("material");
    const QString animationGraph = objectProperties.take("animationGraph").toString();
    const QStringList hidden{"id",       "name",       "type",
                             "position", "rotation",   "scale",
                             "parent",   "components", "objects"};
    for (const QString &key : hidden)
        objectProperties.remove(key);
    if (type.compare("particleEmitter", Qt::CaseInsensitive) == 0)
        objectProperties.remove("maxParticles");
    const QJsonObject transform{{"position", object.value("position")},
                                {"rotation", object.value("rotation")},
                                {"scale", object.value("scale")}};
    const QJsonArray components = object.value("components").toArray();
    if (auto *field = content->findChild<QLabel *>("animationGraphPath")) {
        field->setText(animationGraph.isEmpty() ? QStringLiteral("No graph assigned")
                                                : animationGraph);
    }
    if (auto *button = content->findChild<QPushButton *>("clearAnimationGraph"))
        button->setEnabled(!animationGraph.isEmpty());
    const QList<QFrame *> cards = content->findChildren<QFrame *>();
    for (QFrame *card : cards) {
        if (card->objectName() != "inspectorComponent")
            continue;
        const QString scope = card->property("inspectorScope").toString();
        if (scope == "transform") {
            refreshTaggedEditors(card, transform);
        } else if (scope == "object") {
            refreshTaggedEditors(card, objectProperties);
        } else if (scope == "terrainWater") {
            refreshTaggedEditors(card, mergeObjects(environmentSchema(), scene.value("environment").toObject()));
        } else if (scope.startsWith("terrainBiome")) {
            const auto layers = objectProperties.value("biomes").toArray();
            refreshTaggedEditors(card, layers.at(scope.mid(12).toInt()).toObject());
        } else if (scope.startsWith("vegetation:")) {
            const auto layers = objectProperties.value("vegetation").toArray();
            auto values = layers.at(scope.section(':', 1, 1).toInt()).toObject();
            if (scope.count(':') == 2)
                values = values.value("zones").toArray().at(scope.section(':', 2).toInt()).toObject();
            refreshTaggedEditors(card, values);
        } else if (scope == "material") {
            refreshTaggedEditors(card, QJsonObject{{"source", materialPath}});
        } else if (scope.startsWith("materialSlot:")) {
            const auto slot = materialSlotAt(object, scope.section(':', 1).toInt());
            const auto configuration = slot.value("override").toObject();
            const auto source = configuration.value("source").toString();
            if (auto *label = card->findChild<QLabel *>("materialSlotSource"))
                label->setText(source.isEmpty() ? tr("Model default") : source);
            if (auto *button = card->findChild<QPushButton *>("resetMaterialSlot"))
                button->setEnabled(!configuration.isEmpty());
            refreshTaggedEditors(card, slot.value("properties").toObject());
        } else if (scope.startsWith("component:")) {
            bool validIndex = false;
            const int index = scope.section(':', 1, 1).toInt(&validIndex);
            if (!validIndex || index < 0 || index >= components.size())
                continue;
            const QJsonObject component = components.at(index).toObject();
            refreshTaggedEditors(
                card,
                componentValues(component.value("type").toString(), component));
        }
    }
}

void InspectorPanel::inspectCamera() {
    fileTarget = false;
    cameraTarget = true;
    environmentTarget = false;
    inspectedFile.clear();
    inspectedObjectId = -1;
    inspectedObject = {};
    inspectedCamera = scene.value("camera").toObject();
    showCamera();
}

void InspectorPanel::inspectEnvironment() {
    fileTarget = false;
    cameraTarget = false;
    environmentTarget = true;
    inspectedFile.clear();
    inspectedObjectId = -1;
    inspectedObject = {};
    inspectedCamera = {};
    showEnvironment();
}

void InspectorPanel::inspectFile(const QString &path) {
    if (path.isEmpty()) {
        fileTarget = false;
        inspectRuntimeObject(lastRuntimeSelection);
        return;
    }
    fileTarget = true;
    cameraTarget = false;
    environmentTarget = false;
    inspectedObjectId = -1;
    inspectedObject = {};
    inspectedFile = path;
    showFile();
}

void InspectorPanel::showEmptyState() {
    emit targetChanged(false);
    rebuildBody();
    auto *empty = new QWidget(content);
    auto *layout = new QVBoxLayout(empty);
    layout->setContentsMargins(20, 48, 20, 20);
    auto *title = new QLabel("Nothing selected", empty);
    title->setObjectName("inspectorEmptyTitle");
    title->setAlignment(Qt::AlignCenter);
    auto *hint = new QLabel(
        "Select an object in the Hierarchy or an asset in the Content Browser.",
        empty);
    hint->setObjectName("inspectorEmptyHint");
    hint->setWordWrap(true);
    hint->setAlignment(Qt::AlignCenter);
    layout->addWidget(title);
    layout->addWidget(hint);
    layout->addStretch();
    contentLayout->addWidget(empty, 1);
}

void InspectorPanel::showObject(const QJsonObject &object) {
    emit targetChanged(true);
    rebuildBody();
    const QString type = object.value("type").toString("Object");
    auto *header = new QFrame(content);
    header->setObjectName("inspectorHeader");
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(0, 8, 0, 12);
    headerLayout->setSpacing(12);
    iconLabel = new QLabel(header);
    iconLabel->setObjectName("inspectorObjectIcon");
    iconLabel->setPixmap(inspectorIcon(this, type).pixmap(28, 28));
    iconLabel->setFixedSize(32, 32);
    iconLabel->setAlignment(Qt::AlignCenter);
    auto *identity = new QWidget(header);
    identity->setObjectName("inspectorIdentity");
    auto *identityLayout = new QVBoxLayout(identity);
    identityLayout->setContentsMargins(0, 0, 0, 0);
    identityLayout->setSpacing(4);
    nameField =
        new QLineEdit(object.value("name").toString("Object"), identity);
    nameField->setObjectName("inspectorNameField");
    typeLabel = new QLabel(humanize(type), identity);
    typeLabel->setObjectName("inspectorTypeLabel");
    identityLayout->addWidget(typeLabel);
    identityLayout->addWidget(nameField);
    headerLayout->addWidget(iconLabel);
    headerLayout->addWidget(identity, 1);
    contentLayout->addWidget(header);
    connect(nameField, &QLineEdit::editingFinished, this,
            &InspectorPanel::commitHeaderName);

    QPointer<ViewportPanel> runtime(viewport);
    const int objectId = inspectedObjectId;
    auto update = [runtime, objectId](const QString &component, int index,
                                      const QString &path,
                                      const QJsonValue &value) {
        if (runtime != nullptr) {
            runtime->setRuntimeObjectProperty(objectId, component, index, path,
                                              value);
        }
    };
    QJsonObject transform{{"position", object.value("position")},
                          {"rotation", object.value("rotation")},
                          {"scale", object.value("scale")}};
    const QJsonValue objectReference = objectSyncReference(object);
    const QJsonArray components = object.value("components").toArray();
    SyncOptions syncOptions;
    syncOptions.append({"Object Size", object.value("boundsSize"),
                        QJsonObject{{"section", "object"},
                                    {"object", objectReference},
                                    {"component", "bounds"},
                                    {"componentIndex", -1},
                                    {"path", QString()}}});
    collectSyncOptions("Transform", transform,
                       QJsonObject{{"section", "object"},
                                   {"object", objectReference},
                                   {"component", "transform"},
                                   {"componentIndex", -1}},
                       QString(), syncOptions);
    collectSyncOptions("Object", object.value("properties"),
                       QJsonObject{{"section", "object"},
                                   {"object", objectReference},
                                   {"component", "object"},
                                   {"componentIndex", -1}},
                       QString(), syncOptions);
    for (int index = 0; index < components.size(); ++index) {
        const QJsonObject raw = components.at(index).toObject();
        const QString componentType = raw.value("type").toString("component");
        collectSyncOptions(componentTitle(componentType),
                           componentValues(componentType, raw),
                           QJsonObject{{"section", "object"},
                                       {"object", objectReference},
                                       {"component", componentType},
                                       {"componentIndex", index}},
                           QString(), syncOptions);
    }
    const SyncProvider syncProvider = makeSyncProvider(syncOptions);
    const QJsonObject transformTarget{{"section", "object"},
                                      {"object", objectReference},
                                      {"component", "transform"},
                                      {"componentIndex", -1}};
    contentLayout->addWidget(componentCard(
        "Transform", transform, QString(),
        [update](const QString &path, const QJsonValue &value) {
            update("transform", -1, path, value);
        },
        content,
        bindSyncProvider(syncProvider, viewport, &scene, transformTarget), {},
        "transform"));

    QJsonObject objectProperties = object.value("properties").toObject();
    if (type.contains("light", Qt::CaseInsensitive) ||
        type.compare("sun", Qt::CaseInsensitive) == 0) {
        objectProperties = mergeObjects(lightSchema(type), objectProperties);
    }
    const QString materialPath = objectProperties.value("material").toString();
    objectProperties.remove("material");
    const QString animationGraph = objectProperties.take("animationGraph").toString();
    const QStringList hidden{"id",       "name",       "type",
                             "position", "rotation",   "scale",
                             "parent",   "components", "objects"};
    for (const QString &key : hidden)
        objectProperties.remove(key);
    if (type.compare("particleEmitter", Qt::CaseInsensitive) == 0)
        objectProperties.remove("maxParticles");
    const bool terrainSelected = type.compare("terrain", Qt::CaseInsensitive) == 0;
    const auto terrainBiomes = terrainSelected ? objectProperties.take("biomes") : QJsonValue();
    if (terrainSelected)
        objectProperties.remove("vegetation");
    if (!objectProperties.isEmpty()) {
        auto *card = componentCard(
            componentTitle(type), objectProperties, QString(),
            [update](const QString &path, const QJsonValue &value) {
                update("object", -1, path, value);
            },
            content,
            bindSyncProvider(syncProvider, viewport, &scene,
                             QJsonObject{{"section", "object"},
                                         {"object", objectReference},
                                         {"component", "object"},
                                         {"componentIndex", -1}}),
            {}, "object");
        if (type.compare("particleEmitter", Qt::CaseInsensitive) == 0) {
            auto *body = card->findChild<QWidget *>("inspectorComponentBody");
            auto *browse = new QPushButton(tr("Choose Particle Texture…"), body);
            body->layout()->addWidget(browse);
            connect(browse, &QPushButton::clicked, this, [this, update] {
                const QString path = QFileDialog::getOpenFileName(
                    this, tr("Choose Particle Texture"),
                    QFileInfo(projectFile).absolutePath(),
                    tr("Images (*.png *.jpg *.jpeg *.bmp *.tga)"));
                if (!path.isEmpty())
                    update("object", -1, "/texture", path);
            });
        }
        if (terrainSelected) {
            auto *body = card->findChild<QWidget *>("inspectorComponentBody");
            auto *heightmap = new QPushButton(tr("Choose Heightmap…"), body);
            auto *clearMap = new QPushButton(tr("Clear Heightmap"), body);
            auto *generator = new QComboBox(body);
            generator->addItems({tr("Procedural Preset…"), tr("Flat"), tr("Hills"), tr("Mountains")});
            clearMap->setEnabled(!objectProperties.value("heightmap").toString().isEmpty());
            generator->setEnabled(!clearMap->isEnabled());
            body->layout()->addWidget(heightmap);
            body->layout()->addWidget(clearMap);
            body->layout()->addWidget(generator);
            connect(heightmap, &QPushButton::clicked, this, [this, update] {
                const auto path = QFileDialog::getOpenFileName(
                    this, tr("Choose Heightmap"), QFileInfo(projectFile).absolutePath(),
                    tr("Heightmaps (*.png *.tga *.bmp *.jpg *.jpeg *.pgm)"));
                if (!path.isEmpty())
                    update("object", -1, "/heightmap", path);
            });
            connect(clearMap, &QPushButton::clicked, this, [update] {
                update("object", -1, "/heightmap", QString());
            });
            connect(generator, &QComboBox::activated, this, [update](int choice) {
                if (choice == 1) {
                    update("object", -1, "/generator", QString());
                } else if (choice == 2) {
                    update("object", -1, "/generator",
                           QJsonObject{{"algorithm", "hill"}, {"scale", 24.0}, {"amplitude", 10.0}});
                } else if (choice == 3) {
                    update("object", -1, "/generator",
                           QJsonObject{{"algorithm", "mountain"}, {"scale", 0.012},
                                       {"amplitude", 1.0}, {"octaves", 5}});
                }
            });
        }
        contentLayout->addWidget(card);
    }

    if (terrainSelected) {
        const auto water = scene.value("environment").toObject();
        contentLayout->addWidget(componentCard(
            tr("Scene Water"), {{"waterEnabled", water.value("waterEnabled").toBool()},
                               {"waterLevel", water.value("waterLevel").toDouble()}}, QString(),
            [runtime](const QString &path, const QJsonValue &value) {
                if (runtime)
                    runtime->setRuntimeSceneProperty("environment", -1, path, value);
            }, content, {}, {}, "terrainWater"));

        const auto vegetation = [this, objectId] {
            return findObject(objectId).value("properties").toObject().value("vegetation").toArray();
        };
        const auto chooseModel = [this] {
            const auto path = QFileDialog::getOpenFileName(
                this, tr("Choose Vegetation Model"), QFileInfo(projectFile).absolutePath(),
                tr("Models (*.glb *.gltf *.obj *.fbx *.dae)"));
            if (path.isEmpty() || !viewport)
                return QString();
            return QDir(QFileInfo(viewport->currentRuntimeScene()).absolutePath()).relativeFilePath(path);
        };
        auto *plants = componentCard(tr("Vegetation"), {}, QString(), {}, content);
        auto *addLayer = new QPushButton(tr("Add Vegetation Model…"), plants);
        plants->findChild<QWidget *>("inspectorComponentBody")->layout()->addWidget(addLayer);
        connect(addLayer, &QPushButton::clicked, this, [vegetation, chooseModel, update] {
            const auto model = chooseModel();
            if (model.isEmpty())
                return;
            auto entries = vegetation();
            entries.append(QJsonObject{{"model", model}});
            update("object", -1, "/vegetation", entries);
        });
        contentLayout->addWidget(plants);
        const auto entries = vegetation();
        for (int i = 0; i < entries.size(); ++i) {
            const auto field = QStringLiteral("/vegetation/%1").arg(i);
            auto settings = entries.at(i).toObject();
            const auto zones = settings.take("zones").toArray();
            const auto change = [update, field](const QString &path, const QJsonValue &value) {
                update("object", -1, field + path, value);
            };
            auto *card = componentCard(tr("Vegetation Layer %1").arg(i + 1), settings, QString(),
                change, content, {}, [vegetation, update, i] {
                    auto current = vegetation();
                    current.removeAt(i);
                    update("object", -1, "/vegetation", current);
                }, QStringLiteral("vegetation:%1").arg(i));
            auto *body = card->findChild<QWidget *>("inspectorComponentBody");
            auto *replace = new QPushButton(tr("Change Model…"), body);
            body->layout()->addWidget(replace);
            connect(replace, &QPushButton::clicked, this, [chooseModel, change] {
                const auto model = chooseModel();
                if (!model.isEmpty())
                    change("/model", model);
            });
            auto *mask = new QPushButton(tr("Choose Density Map…"), body);
            body->layout()->addWidget(mask);
            connect(mask, &QPushButton::clicked, this, [this, change] {
                const auto path = QFileDialog::getOpenFileName(
                    this, tr("Choose Density Map"), QFileInfo(projectFile).absolutePath(),
                    tr("Images (*.png *.jpg *.jpeg *.bmp *.tga *.pgm)"));
                if (!path.isEmpty() && viewport) {
                    const QDir directory(QFileInfo(viewport->currentRuntimeScene()).absolutePath());
                    change("/densityMap", directory.relativeFilePath(path));
                }
            });
            const bool customLod = settings.value("lodDistances").isArray();
            auto *lod = new QPushButton(customLod ? tr("Use Automatic LOD") : tr("Set LOD Distances"), body);
            body->layout()->addWidget(lod);
            connect(lod, &QPushButton::clicked, this, [vegetation, i, customLod, change] {
                auto layer = vegetation().at(i).toObject();
                const auto distance = layer.value("renderDistance").toDouble();
                if (customLod)
                    layer.remove("lodDistances");
                else
                    layer.insert("lodDistances", QJsonArray{distance * 0.2, distance * 0.45});
                change(QString(), layer);
            });
            const auto currentZones = [vegetation, i] {
                return vegetation().at(i).toObject().value("zones").toArray();
            };
            auto *addZone = new QPushButton(tr("Add Density Zone"), body);
            body->layout()->addWidget(addZone);
            connect(addZone, &QPushButton::clicked, this, [currentZones, change] {
                auto result = currentZones();
                result.append(QJsonObject{{"minimum", QJsonArray{-10, -10}},
                                          {"maximum", QJsonArray{10, 10}},
                                          {"densityMultiplier", 1.0}});
                change("/zones", result);
            });
            contentLayout->addWidget(card);
            for (int z = 0; z < zones.size(); ++z) {
                contentLayout->addWidget(componentCard(
                    tr("Layer %1 · Density Zone %2").arg(i + 1).arg(z + 1),
                    zones.at(z).toObject(), QString(),
                    [change, z](const QString &path, const QJsonValue &value) {
                        change(QStringLiteral("/zones/%1").arg(z) + path, value);
                    }, content, {}, [currentZones, change, z] {
                        auto result = currentZones();
                        result.removeAt(z);
                        change("/zones", result);
                    }, QStringLiteral("vegetation:%1:%2").arg(i).arg(z)));
            }
        }

        auto *paletteCard = componentCard(tr("Biome Layers"), {}, QString(), {}, content);
        auto *paletteBody = paletteCard->findChild<QWidget *>("inspectorComponentBody");
        auto *assign = new QPushButton(tr("Choose Biome Palette…"), paletteBody);
        auto *reset = new QPushButton(tr("Use Default Biomes"), paletteBody);
        paletteBody->layout()->addWidget(assign);
        paletteBody->layout()->addWidget(reset);
        if (terrainBiomes.isString()) {
            auto *path = new QLabel(terrainBiomes.toString(), paletteBody);
            path->setWordWrap(true);
            paletteBody->layout()->addWidget(path);
        }
        connect(assign, &QPushButton::clicked, this, [this, update] {
            const auto path = QFileDialog::getOpenFileName(
                this, tr("Choose Biome Palette"), QFileInfo(projectFile).absolutePath(),
                tr("Biome palettes (*.json)"));
            if (!path.isEmpty())
                update("object", -1, "/biomes", path);
        });
        connect(reset, &QPushButton::clicked, this, [update] {
            update("object", -1, "/biomes", QJsonArray());
        });
        contentLayout->addWidget(paletteCard);
        const auto layers = terrainBiomes.toArray();
        for (int index = 0; index < std::min<qsizetype>(layers.size(), 4); ++index) {
            const auto settings = layers.at(index).toObject();
            const auto name = settings.value("name").toString(tr("Layer %1").arg(index + 1));
            const auto field = QStringLiteral("/biomes/%1").arg(index);
            auto *card = componentCard(name, settings, QString(),
                [update, field](const QString &path, const QJsonValue &value) {
                    update("object", -1, field + path, value);
                }, content, {}, {}, QStringLiteral("terrainBiome%1").arg(index));
            auto *body = card->findChild<QWidget *>("inspectorComponentBody");
            auto *texture = new QPushButton(tr("Choose Albedo Texture…"), body);
            body->layout()->addWidget(texture);
            connect(texture, &QPushButton::clicked, this, [this, update, field, index, objectId] {
                const auto path = QFileDialog::getOpenFileName(
                    this, tr("Choose Albedo Texture"), QFileInfo(projectFile).absolutePath(),
                    tr("Images (*.png *.jpg *.jpeg *.bmp *.tga)"));
                if (path.isEmpty() || viewport == nullptr)
                    return;
                const QDir sceneDirectory(QFileInfo(viewport->currentRuntimeScene()).absolutePath());
                auto updated = findObject(objectId).value("properties").toObject()
                                   .value("biomes").toArray().at(index).toObject();
                updated.insert("texture", sceneDirectory.relativeFilePath(path));
                updated.insert("useTexture", true);
                update("object", -1, field, updated);
            });
            if (!settings.value("material").isString()) {
                const auto mapButton = [this, body, field, update](const QString &title, const QString &key) {
                    auto *button = new QPushButton(title, body);
                    body->layout()->addWidget(button);
                    connect(button, &QPushButton::clicked, this, [this, title, field, key, update] {
                        const auto path = QFileDialog::getOpenFileName(
                            this, title, QFileInfo(projectFile).absolutePath(),
                            tr("Images (*.png *.jpg *.jpeg *.bmp *.tga)"));
                        if (!path.isEmpty())
                            update("object", -1, field + "/material/" + key, path);
                    });
                };
                mapButton(tr("Choose Normal Map…"), "normalTexture");
                mapButton(tr("Choose Packed PBR Map…"), "pbrPackTexture");
                mapButton(tr("Choose Displacement Map…"), "displacementTexture");
            }
            auto *material = new QPushButton(tr("Choose Biome Material…"), body);
            body->layout()->addWidget(material);
            connect(material, &QPushButton::clicked, this, [this, update, field] {
                const auto path = QFileDialog::getOpenFileName(
                    this, tr("Choose Biome Material"), QFileInfo(projectFile).absolutePath(),
                    tr("Materials (*.amat *.material *.json)"));
                if (!path.isEmpty())
                    update("object", -1, field + "/material", path);
            });
            contentLayout->addWidget(card);
        }
    }

    const auto materialSlots = object.value("materialSlots").toArray();
    for (const auto &entry : materialSlots) {
        const auto slot = entry.toObject();
        const int index = slot.value("index").toInt(-1);
        const auto configuration = slot.value("override").toObject();
        const auto source = configuration.value("source").toString();
        const auto name = slot.value("name").toString();
        const auto slotLabel = tr("Slot %1").arg(index);
        const auto title = name == QStringLiteral("Slot %1").arg(index)
                               ? slotLabel
                               : tr("%1 · %2").arg(name, slotLabel);
        auto *card = componentCard(
            title, slot.value("properties").toObject(), QString(),
            [this, update, objectId, index](const QString &path,
                                            const QJsonValue &value) {
                auto configuration = materialSlotAt(findObject(objectId), index)
                                         .value("override").toObject();
                auto properties = configuration.value("properties").toObject();
                properties.insert(path.mid(1), value);
                configuration.insert("properties", properties);
                update("materialSlot", index, "/override", configuration);
            },
            content, {}, {}, QStringLiteral("materialSlot:%1").arg(index));
        auto *body = card->findChild<QWidget *>("inspectorComponentBody");
        auto *label = new QLabel(source.isEmpty() ? tr("Model default") : source, body);
        label->setObjectName("materialSlotSource");
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        body->layout()->addWidget(label);
        auto *controls = new QWidget(body);
        auto *layout = new QHBoxLayout(controls);
        layout->setContentsMargins(0, 0, 0, 0);
        auto *browse = new QPushButton(tr("Assign Material…"), controls);
        auto *reset = new QPushButton(tr("Reset Slot"), controls);
        reset->setObjectName("resetMaterialSlot");
        reset->setEnabled(!configuration.isEmpty());
        layout->addWidget(browse);
        layout->addWidget(reset);
        body->layout()->addWidget(controls);
        connect(browse, &QPushButton::clicked, this, [this, update, index] {
            const auto path = QFileDialog::getOpenFileName(
                this, tr("Assign Slot Material"), QFileInfo(projectFile).absolutePath(),
                tr("Materials (*.amat *.material *.json)"));
            if (!path.isEmpty())
                update("materialSlot", index, "/override", QJsonObject{{"source", path}});
        });
        connect(reset, &QPushButton::clicked, this, [update, index] {
            update("materialSlot", index, "/override", QJsonObject{});
        });
        contentLayout->addWidget(card);
    }

    if (type.compare("model", Qt::CaseInsensitive) == 0) {
        auto *card = componentCard("Animation", {}, QString(), {}, content);
        auto *controls = new QWidget(card);
        auto *layout = new QHBoxLayout(controls);
        layout->setContentsMargins(0, 0, 0, 0);
        auto *field = new QLabel(animationGraph.isEmpty() ? tr("No graph assigned")
                                                          : animationGraph, controls);
        field->setObjectName("animationGraphPath");
        field->setWordWrap(true);
        auto *browse = new QPushButton(tr("Assign Graph…"), controls);
        auto *clear = new QPushButton(tr("Clear"), controls);
        clear->setObjectName("clearAnimationGraph");
        clear->setEnabled(!animationGraph.isEmpty());
        layout->addWidget(field, 1);
        layout->addWidget(browse);
        layout->addWidget(clear);
        auto *body = card->findChild<QWidget *>("inspectorComponentBody");
        body->layout()->addWidget(controls);

        QStringList clips;
        for (const auto &clip : object.value("animationClips").toArray())
            clips.append(clip.toString());
        auto *clipList = new QLabel(clips.isEmpty() ? tr("No embedded clips")
                                                   : tr("Clips: %1").arg(clips.join(", ")),
                                    card);
        clipList->setWordWrap(true);
        clipList->setTextInteractionFlags(Qt::TextSelectableByMouse);
        body->layout()->addWidget(clipList);

        connect(browse, &QPushButton::clicked, this, [this, update] {
            const QString path = QFileDialog::getOpenFileName(
                this, tr("Assign Animation Graph"), QFileInfo(projectFile).absolutePath(),
                tr("Animation graphs (*.json)"));
            if (!path.isEmpty())
                update("object", -1, "/animationGraph", path);
        });
        connect(clear, &QPushButton::clicked, this, [update] {
            update("object", -1, "/animationGraph", QStringLiteral(""));
        });
        contentLayout->addWidget(card);
    }

    if (!materialPath.isEmpty()) {
        contentLayout->addWidget(componentCard(
            "Material", QJsonObject{{"source", materialPath}}, QString(),
            [this, objectId](const QString &path, const QJsonValue &value) {
                if (path == "/source" && value.isString() &&
                    viewport != nullptr) {
                    viewport->applyRuntimeMaterial(objectId, value.toString());
                }
            },
            content, {}, {}, "material"));
    }

    for (int index = 0; index < components.size(); ++index) {
        const QJsonObject raw = components.at(index).toObject();
        const QString componentType = raw.value("type").toString("component");
        const QJsonObject values = componentValues(componentType, raw);
        contentLayout->addWidget(componentCard(
            componentTitle(componentType), values, QString(),
            [update, componentType, index](const QString &path,
                                           const QJsonValue &value) {
                update(componentType, index, path, value);
            },
            content,
            bindSyncProvider(syncProvider, viewport, &scene,
                             QJsonObject{{"section", "object"},
                                         {"object", objectReference},
                                         {"component", componentType},
                                         {"componentIndex", index}}),
            [this, objectId, index, componentType] {
                if (QMessageBox::question(
                        this, "Remove Component",
                        QStringLiteral("Remove %1 from this object?")
                            .arg(componentTitle(componentType))) !=
                    QMessageBox::Yes) {
                    return;
                }
                if (viewport == nullptr ||
                    !viewport->removeRuntimeObjectComponent(objectId, index)) {
                    QMessageBox::warning(this, "Remove Component",
                                         "The component could not be removed.");
                }
            },
            QStringLiteral("component:%1").arg(index)));
        if (componentType.toLower().remove('_').remove('-') == "softbody") {
            auto *generate = new QPushButton("Generate Tetrahedra", content);
            generate->setToolTip("Save tetrahedra for this mesh and scale for reuse at runtime");
            contentLayout->addWidget(generate);
            connect(generate, &QPushButton::clicked, this,
                    [this, objectId, index] {
                        if (viewport == nullptr ||
                            !viewport->generateRuntimeSoftbodyMesh(objectId, index))
                            QMessageBox::warning(this, "Generate Tetrahedra",
                                                 "Tetrahedra could not be generated.");
                    });
        }
        if (componentType.toLower().remove('_').remove('-') == "audioplayer") {
            auto *controls = new QFrame(content);
            controls->setObjectName("inspectorAudioControls");
            auto *controlsLayout = new QHBoxLayout(controls);
            controlsLayout->setContentsMargins(8, 4, 8, 6);
            controlsLayout->setSpacing(5);
            const QStringList audioActions{"Play", "Pause", "Stop"};
            const QList<styling::Icon> audioIcons{
                styling::Icon::Play, styling::Icon::Pause, styling::Icon::Stop};
            const QList<QColor> audioColors{
                QColor("#849589"), QColor("#A1957D"), QColor("#A17F7F")};
            for (int actionIndex = 0; actionIndex < audioActions.size();
                 ++actionIndex) {
                const QString &action = audioActions.at(actionIndex);
                auto *button = new styling::ToolButton(controls);
                button->setIcon(styling::icon(audioIcons.at(actionIndex),
                                              audioColors.at(actionIndex)));
                button->setToolTip(action);
                controlsLayout->addWidget(button);
                connect(button, &QToolButton::clicked, this,
                        [this, objectId, index, action] {
                            if (viewport != nullptr) {
                                viewport->controlRuntimeAudio(objectId, index,
                                                              action.toLower());
                            }
                        });
            }
            controlsLayout->addStretch();
            contentLayout->addWidget(controls);
        }
    }
    auto *addComponent = new styling::ToolButton(content);
    addComponent->setObjectName("inspectorAddComponentButton");
    addComponent->setIcon(styling::icon(styling::Icon::Plus, "#8498A8"));
    addComponent->setText("Add Component");
    addComponent->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    addComponent->setPopupMode(QToolButton::InstantPopup);
    auto *componentMenu = new QMenu(addComponent);
    auto *searchAction = new QWidgetAction(componentMenu);
    auto *componentSearch = new PickerSearchField(componentMenu);
    componentSearch->setPlaceholderText(
        "Search components, scripts, materials");
    componentSearch->setClearButtonEnabled(true);
    componentSearch->setMinimumWidth(280);
    searchAction->setDefaultWidget(componentSearch);
    componentMenu->addAction(searchAction);
    componentMenu->addSeparator();
    QList<QAction *> searchableActions;
    const QList<QPair<QString, QString>> componentTypes{
        {"Rigidbody", "rigidbody"},
        {"Softbody", "softbody"},
        {"Cloth", "cloth"},
        {"Subdivision", "subdivision"},
        {"Audio Player", "audio_player"},
        {"Fixed Joint", "fixed_joint"},
        {"Hinge Joint", "hinge_joint"},
        {"Spring Joint", "spring_joint"},
        {"Vehicle", "vehicle"},
        {"Script", "script"},
        {"Trait Script", "trait_script"},
    };
    for (const auto &[label, componentType] : componentTypes) {
        QAction *action = componentMenu->addAction(
            label, this, [this, componentType, objectId] {
                QPointer<ViewportPanel> runtime(viewport);
                QPointer<InspectorPanel> inspector(this);
                QTimer::singleShot(
                    0, [runtime, inspector, componentType, objectId] {
                        if (runtime == nullptr || inspector == nullptr) {
                            return;
                        }
                        if (runtime->addRuntimeObjectComponent(
                                objectId, componentType,
                                componentSchema(componentType)) < 0) {
                            QMessageBox::information(
                                inspector.data(), "Add Component",
                                "This component is already attached or cannot "
                                "be added to the selected object.");
                        }
                    });
            });
        action->setProperty("searchText", label.toLower());
        searchableActions.append(action);
    }
    QDirIterator assets(projectRoot,
                        {"*.ts", "*.amat", "*.material", "*.wav", "*.mp3",
                         "*.ogg", "*.flac", "*.m4a", "*.aac"},
                        QDir::Files, QDirIterator::Subdirectories);
    while (assets.hasNext()) {
        const QFileInfo info(assets.next());
        const QString suffix = info.suffix().toLower();
        if (suffix == "ts") {
            QString relativePath =
                QDir(projectRoot).relativeFilePath(info.absoluteFilePath());
            const QStringList pathParts =
                QDir::fromNativeSeparators(relativePath)
                    .split('/', Qt::SkipEmptyParts);
            bool excluded = false;
            for (int index = 0; index + 1 < pathParts.size(); ++index) {
                const QString directory = pathParts.at(index).toLower();
                if (directory == "lib" || directory == "dist" ||
                    directory == "node_modules") {
                    excluded = true;
                    break;
                }
            }
            if (excluded)
                continue;
        }
        const bool material = suffix == "amat" || suffix == "material";
        const bool audio = suffix == "wav" || suffix == "mp3" ||
                           suffix == "ogg" || suffix == "flac" ||
                           suffix == "m4a" || suffix == "aac";
        const QString label =
            QStringLiteral("%1 · %2").arg(material ? "Material"
                                          : audio  ? "Audio"
                                                   : "Script",
                                          info.completeBaseName());
        QAction *action = componentMenu->addAction(
            label, this, [this, objectId, path = info.absoluteFilePath()] {
                attachAsset(path, objectId);
            });
        action->setIcon(inspectorIcon(this, material ? "material"
                                            : audio  ? "audio"
                                                     : "script"));
        action->setProperty("searchText",
                            (label + ' ' + info.absoluteFilePath()).toLower());
        searchableActions.append(action);
    }
    connect(
        componentSearch, &QLineEdit::textChanged, componentMenu,
        [searchableActions](const QString &text) {
            const QString query = text.trimmed().toLower();
            for (QAction *action : searchableActions) {
                action->setVisible(
                    query.isEmpty() ||
                    action->property("searchText").toString().contains(query));
            }
        });
    connect(componentMenu, &QMenu::aboutToShow, componentSearch,
            [componentSearch] {
                componentSearch->clear();
                componentSearch->setFocus();
            });
    addComponent->setMenu(componentMenu);
    contentLayout->addWidget(addComponent);
    contentLayout->addStretch();
}

void InspectorPanel::showCamera() {
    emit targetChanged(true);
    rebuildBody();
    auto *header = new QFrame(content);
    header->setObjectName("inspectorHeader");
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(0, 12, 0, 14);
    headerLayout->setSpacing(10);
    auto *cameraIcon = new QLabel(header);
    cameraIcon->setObjectName("inspectorObjectIcon");
    cameraIcon->setPixmap(inspectorIcon(this, "camera").pixmap(28, 28));
    cameraIcon->setFixedSize(46, 46);
    auto *identity = new QWidget(header);
    auto *identityLayout = new QVBoxLayout(identity);
    identityLayout->setContentsMargins(0, 0, 0, 0);
    identityLayout->setSpacing(2);
    auto *title = new QLabel("Main Camera", identity);
    title->setObjectName("inspectorCameraTitle");
    auto *kind = new QLabel("Scene Camera", identity);
    kind->setObjectName("inspectorTypeLabel");
    identityLayout->addWidget(title);
    identityLayout->addWidget(kind);
    headerLayout->addWidget(cameraIcon);
    headerLayout->addWidget(identity, 1);
    contentLayout->addWidget(header);

    auto *cameraView = new styling::ToolButton(content);
    cameraView->setObjectName("inspectorAddComponentButton");
    cameraView->setCheckable(true);
    cameraView->setChecked(viewport != nullptr && viewport->isCameraFocused());
    cameraView->setIcon(styling::icon(styling::Icon::Camera, "#9E897D"));
    cameraView->setText(cameraView->isChecked() ? "Camera View Active"
                                                : "Look Through Camera");
    cameraView->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    cameraView->setToolTip("Toggle Main Camera view · Numpad 0");
    contentLayout->addWidget(cameraView);
    connect(cameraView, &QToolButton::clicked, this, [this] {
        if (viewport != nullptr)
            viewport->toggleCameraFocus();
    });
    if (viewport != nullptr) {
        connect(viewport, &ViewportPanel::cameraFocusChanged, cameraView,
                [cameraView](bool focused) {
                    const QSignalBlocker blocker(cameraView);
                    cameraView->setChecked(focused);
                    cameraView->setText(focused ? "Camera View Active"
                                                : "Look Through Camera");
                });
    }

    auto update = [this](const QString &path, const QJsonValue &value) {
        if (viewport != nullptr) {
            viewport->setRuntimeSceneProperty("camera", -1, path, value);
        }
    };
    QJsonObject transform{{"position", inspectedCamera.value("position")},
                          {"target", inspectedCamera.value("target")}};
    QJsonObject projection{
        {"orthographic", inspectedCamera.value("orthographic")},
        {"fov", inspectedCamera.value("fov")},
        {"orthoSize", inspectedCamera.value("orthoSize")},
        {"nearClip", inspectedCamera.value("nearClip")},
        {"farClip", inspectedCamera.value("farClip")}};
    QJsonObject focus{{"focusDepth", inspectedCamera.value("focusDepth")},
                      {"focusRange", inspectedCamera.value("focusRange")}};
    QJsonObject controls{
        {"movementSpeed", inspectedCamera.value("movementSpeed")},
        {"mouseSensitivity", inspectedCamera.value("mouseSensitivity")},
        {"controllerLookSensitivity",
         inspectedCamera.value("controllerLookSensitivity")},
        {"lookSmoothness", inspectedCamera.value("lookSmoothness")}};
    SyncOptions syncOptions;
    collectSyncOptions("Camera", inspectedCamera,
                       QJsonObject{{"section", "camera"}}, QString(),
                       syncOptions);
    const SyncProvider syncProvider = makeSyncProvider(syncOptions);
    contentLayout->addWidget(
        componentCard("Transform", transform, QString(), update, content,
                      bindSyncProvider(syncProvider, viewport, &scene,
                                       QJsonObject{{"section", "camera"}}),
                      {}, "camera:transform"));
    contentLayout->addWidget(
        componentCard("Projection", projection, QString(), update, content,
                      bindSyncProvider(syncProvider, viewport, &scene,
                                       QJsonObject{{"section", "camera"}}),
                      {}, "camera:projection"));
    contentLayout->addWidget(
        componentCard("Depth of Field", focus, QString(), update, content,
                      bindSyncProvider(syncProvider, viewport, &scene,
                                       QJsonObject{{"section", "camera"}}),
                      {}, "camera:focus"));
    contentLayout->addWidget(
        componentCard("Camera Controls", controls, QString(), update, content,
                      bindSyncProvider(syncProvider, viewport, &scene,
                                       QJsonObject{{"section", "camera"}}),
                      {}, "camera:controls"));
    contentLayout->addWidget(controllerActionsCard(
        inspectedCamera.value("actions").toArray(),
        inspectedCamera.value("automaticMoving").toBool(false), projectFile,
        update, content));
    contentLayout->addStretch();
}

void InspectorPanel::showEnvironment() {
    emit targetChanged(true);
    rebuildBody();
    auto *header = new QFrame(content);
    header->setObjectName("inspectorHeader");
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(0, 12, 0, 14);
    headerLayout->setSpacing(10);
    auto *environmentIcon = new QLabel(header);
    environmentIcon->setObjectName("inspectorObjectIcon");
    environmentIcon->setPixmap(
        inspectorIcon(this, "environment").pixmap(28, 28));
    environmentIcon->setFixedSize(46, 46);
    auto *identity = new QWidget(header);
    auto *identityLayout = new QVBoxLayout(identity);
    identityLayout->setContentsMargins(0, 0, 0, 0);
    identityLayout->setSpacing(2);
    auto *title = new QLabel("Environment", identity);
    title->setObjectName("inspectorCameraTitle");
    auto *kind = new QLabel("Live Scene Atmosphere", identity);
    kind->setObjectName("inspectorTypeLabel");
    identityLayout->addWidget(title);
    identityLayout->addWidget(kind);
    headerLayout->addWidget(environmentIcon);
    headerLayout->addWidget(identity, 1);
    contentLayout->addWidget(header);

    QJsonObject values = mergeObjects(environmentSchema(),
                                      scene.value("environment").toObject());
    SyncOptions syncOptions;
    collectSyncOptions("Environment", values,
                       QJsonObject{{"section", "environment"}}, QString(),
                       syncOptions);
    const SyncProvider syncProvider = makeSyncProvider(syncOptions);
    QJsonObject atmosphere = values.take("atmosphere").toObject();
    QJsonObject globalLight = atmosphere.take("globalLight").toObject();
    QJsonObject clouds = atmosphere.take("clouds").toObject();
    QJsonObject weather = atmosphere.take("weather").toObject();
    auto update = [this](const QString &prefix, const QString &path,
                         const QJsonValue &value) {
        if (viewport != nullptr)
            viewport->setRuntimeSceneProperty("environment", -1, prefix + path,
                                              value);
    };
    contentLayout->addWidget(componentCard(
        "Environment", values, QString(),
        [update](const QString &path, const QJsonValue &value) {
            update(QString(), path, value);
        },
        content,
        bindSyncProvider(syncProvider, viewport, &scene,
                         QJsonObject{{"section", "environment"}}),
        {}, "environment"));
    contentLayout->addWidget(componentCard(
        "Atmosphere", atmosphere, QString(),
        [update](const QString &path, const QJsonValue &value) {
            update("/atmosphere", path, value);
        },
        content,
        bindSyncProvider(
            syncProvider, viewport, &scene,
            QJsonObject{{"section", "environment"}, {"path", "/atmosphere"}}),
        {}, "environment:atmosphere"));
    contentLayout->addWidget(componentCard(
        "Global Light", globalLight, QString(),
        [update](const QString &path, const QJsonValue &value) {
            update("/atmosphere/globalLight", path, value);
        },
        content,
        bindSyncProvider(syncProvider, viewport, &scene,
                         QJsonObject{{"section", "environment"},
                                     {"path", "/atmosphere/globalLight"}}),
        {}, "environment:globalLight"));
    contentLayout->addWidget(componentCard(
        "Clouds", clouds, QString(),
        [update](const QString &path, const QJsonValue &value) {
            update("/atmosphere/clouds", path, value);
        },
        content,
        bindSyncProvider(syncProvider, viewport, &scene,
                         QJsonObject{{"section", "environment"},
                                     {"path", "/atmosphere/clouds"}}),
        {}, "environment:clouds"));
    contentLayout->addWidget(componentCard(
        "Weather", weather, QString(),
        [update](const QString &path, const QJsonValue &value) {
            update("/atmosphere/weather", path, value);
        },
        content,
        bindSyncProvider(syncProvider, viewport, &scene,
                         QJsonObject{{"section", "environment"},
                                     {"path", "/atmosphere/weather"}}),
        {}, "environment:weather"));
    contentLayout->addStretch();
}

bool InspectorPanel::attachAsset(const QString &path, int objectId) {
    return viewport != nullptr && objectId >= 0 &&
           viewport->attachRuntimeAsset(objectId, path);
}

void InspectorPanel::dragEnterEvent(QDragEnterEvent *event) {
    if (inspectedObjectId >= 0 && event->mimeData()->hasUrls()) {
        const QString suffix =
            QFileInfo(event->mimeData()->urls().constFirst().toLocalFile())
                .suffix()
                .toLower();
        if (suffix == "amat" || suffix == "material" || suffix == "ts" ||
            suffix == "js" || suffix == "wav" || suffix == "mp3" ||
            suffix == "ogg" || suffix == "flac" || suffix == "m4a" ||
            suffix == "aac") {
            event->acceptProposedAction();
            return;
        }
    }
    event->ignore();
}

void InspectorPanel::dropEvent(QDropEvent *event) {
    if (event->mimeData()->hasUrls() && inspectedObjectId >= 0 &&
        attachAsset(event->mimeData()->urls().constFirst().toLocalFile(),
                    inspectedObjectId)) {
        event->acceptProposedAction();
        return;
    }
    event->ignore();
}

void InspectorPanel::showFile() {
    emit targetChanged(true);
    rebuildBody();
    const QFileInfo info(inspectedFile);
    if (!info.exists()) {
        showEmptyState();
        return;
    }
    auto *header = new QFrame(content);
    header->setObjectName("inspectorHeader");
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(0, 12, 0, 14);
    headerLayout->setSpacing(10);
    iconLabel = new QLabel(header);
    iconLabel->setObjectName("inspectorObjectIcon");
    const QString iconType = info.isDir() ? "folder" : info.suffix();
    iconLabel->setPixmap(inspectorIcon(this, iconType).pixmap(28, 28));
    iconLabel->setFixedSize(32, 32);
    auto *identity = new QWidget(header);
    auto *identityLayout = new QVBoxLayout(identity);
    identityLayout->setContentsMargins(0, 0, 0, 0);
    identityLayout->setSpacing(2);
    nameField = new QLineEdit(info.fileName(), identity);
    nameField->setObjectName("inspectorNameField");
    typeLabel = new QLabel(
        info.isDir() ? "Folder" : info.suffix().toUpper() + " Asset", identity);
    typeLabel->setObjectName("inspectorTypeLabel");
    identityLayout->addWidget(nameField);
    identityLayout->addWidget(typeLabel);
    headerLayout->addWidget(iconLabel);
    headerLayout->addWidget(identity, 1);
    contentLayout->addWidget(header);
    connect(nameField, &QLineEdit::editingFinished, this,
            &InspectorPanel::commitHeaderName);

    if (info.isFile()) {
        QImageReader reader(info.absoluteFilePath());
        reader.setAutoTransform(true);
        if (reader.canRead()) {
            const QSize sourceSize = reader.size();
            if (sourceSize.isValid() &&
                (sourceSize.width() > 720 || sourceSize.height() > 480)) {
                reader.setScaledSize(
                    sourceSize.scaled(720, 480, Qt::KeepAspectRatio));
            }
            const QImage image = reader.read();
            if (!image.isNull()) {
                auto *previewCard = new QFrame(content);
                previewCard->setObjectName("inspectorComponent");
                auto *previewLayout = new QVBoxLayout(previewCard);
                previewLayout->setContentsMargins(0, 0, 0, 7);
                previewLayout->setSpacing(2);
                auto *previewTitle = new QLabel("Preview", previewCard);
                previewTitle->setObjectName("inspectorComponentHeader");
                auto *previewBody = new QWidget(previewCard);
                previewBody->setObjectName("inspectorComponentBody");
                auto *previewBodyLayout = new QVBoxLayout(previewBody);
                previewBodyLayout->setContentsMargins(5, 5, 5, 5);
                auto *imageLabel = new QLabel(previewBody);
                imageLabel->setAlignment(Qt::AlignCenter);
                imageLabel->setSizePolicy(QSizePolicy::Expanding,
                                          QSizePolicy::Preferred);
                imageLabel->setPixmap(QPixmap::fromImage(image).scaled(
                    360, 240, Qt::KeepAspectRatio, Qt::SmoothTransformation));
                previewBodyLayout->addWidget(imageLabel);
                previewLayout->addWidget(previewTitle);
                previewLayout->addWidget(previewBody);
                contentLayout->addWidget(previewCard);
            }
        }
    }

    QJsonObject metadata{
        {"path", info.absoluteFilePath()},
        {"size", static_cast<double>(info.size())},
        {"modified", info.lastModified().toString(Qt::ISODate)}};
    auto *metadataCard = componentCard(
        "Asset", metadata, QString(),
        [](const QString &, const QJsonValue &) {}, content);
    metadataCard->setEnabled(false);
    contentLayout->addWidget(metadataCard);

    if (!info.isDir() &&
        (info.suffix().compare("ascene", Qt::CaseInsensitive) == 0 ||
         info.suffix().compare("amat", Qt::CaseInsensitive) == 0 ||
         info.suffix().compare("json", Qt::CaseInsensitive) == 0)) {
        QFile file(info.absoluteFilePath());
        if (file.open(QIODevice::ReadOnly)) {
            QJsonParseError error;
            const QJsonDocument document =
                QJsonDocument::fromJson(file.readAll(), &error);
            if (error.error == QJsonParseError::NoError &&
                document.isObject()) {
                auto *propertiesCard = componentCard(
                    info.suffix().compare("ascene", Qt::CaseInsensitive) == 0
                        ? "Scene"
                        : "Properties",
                    document.object(), QString(),
                    [](const QString &, const QJsonValue &) {}, content);
                propertiesCard->setEnabled(false);
                contentLayout->addWidget(propertiesCard);
            }
        }
    }
    auto *open = new styling::Button("Open in Default App", content);
    open->setObjectName("inspectorOpenAssetButton");
    connect(open, &QPushButton::clicked, this, [this] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(inspectedFile));
    });
    contentLayout->addWidget(open);
    contentLayout->addStretch();
}

void InspectorPanel::rebuildBody() {
    rebuilding = true;
    while (QLayoutItem *item = contentLayout->takeAt(0)) {
        if (item->widget() != nullptr) {
            item->widget()->hide();
            item->widget()->deleteLater();
        }
        delete item;
    }
    iconLabel = nullptr;
    typeLabel = nullptr;
    nameField = nullptr;
    QTimer::singleShot(0, this, [this] { rebuilding = false; });
}

void InspectorPanel::commitHeaderName() {
    if (rebuilding || nameField == nullptr)
        return;
    const QString name = nameField->text().trimmed();
    if (name.isEmpty())
        return;
    if (!fileTarget) {
        const int id = inspectedObjectId;
        QPointer<ViewportPanel> runtime(viewport);
        QTimer::singleShot(0, [runtime, id, name] {
            if (runtime != nullptr)
                runtime->renameRuntimeObject(id, name);
        });
        return;
    }
    const QFileInfo info(inspectedFile);
    if (name == info.fileName() || name.contains('/') || name.contains('\\')) {
        return;
    }
    const QString next = info.dir().filePath(name);
    if (QFileInfo::exists(next) || !QFile::rename(inspectedFile, next)) {
        QMessageBox::warning(this, "Rename Asset",
                             "The asset could not be renamed.");
        nameField->setText(info.fileName());
        return;
    }
    inspectedFile = next;
    showFile();
}

QJsonObject InspectorPanel::findObject(int id) const {
    if (id < 0)
        return {};
    return findObjectInArray(scene.value("objects").toArray(), id);
}
