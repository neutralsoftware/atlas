#include <editor/views/viewportTools.h>

#include "editor/styling/icons.h"
#include "editor/styling/palette.h"
#include "editor/styling/workbench.h"
#include "editor/views/viewport.h"

#include <QActionGroup>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QSignalBlocker>
#include <QToolButton>

namespace {

QToolButton *toolButton(QWidget *parent, styling::Icon icon,
                        const QString &toolTip, bool checkable = false) {
    auto *button = new styling::ToolButton(parent);
    button->setIcon(styling::icon(icon));
    button->setToolTip(toolTip);
    button->setCheckable(checkable);
    button->setFocusPolicy(Qt::NoFocus);
    return button;
}

QWidget *separator(QWidget *parent) {
    auto *line = new QWidget(parent);
    line->setFixedSize(9, 18);
    auto *layout = new QHBoxLayout(line);
    layout->setContentsMargins(4, 0, 4, 0);
    auto *stroke = new QWidget(line);
    stroke->setStyleSheet(QStringLiteral("background:%1")
                              .arg(QColor(styling::palette::Border).name()));
    layout->addWidget(stroke);
    return line;
}

QHBoxLayout *barLayout(QWidget *bar) {
    auto *layout = new QHBoxLayout(bar);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(2);
    layout->setSizeConstraint(QLayout::SetNoConstraint);
    return layout;
}

}

ViewportTools::ViewportTools(ViewportPanel *viewport, bool pathTracingProject,
                             QWidget *parent)
    : Overlay(parent), viewport(viewport) {
    setObjectName("viewportTools");
    auto *layout = barLayout(this);

    auto *modes = new QActionGroup(this);
    modes->setExclusive(true);
    const QList<std::tuple<styling::Icon, QString>> transforms{
        {styling::Icon::CursorClick, tr("Select")},
        {styling::Icon::ArrowsOutCardinal, tr("Move · G")},
        {styling::Icon::ArrowClockwise, tr("Rotate · R")},
        {styling::Icon::BoundingBox, tr("Scale · S")}};
    for (int index = 0; index < transforms.size(); ++index) {
        const auto &[icon, name] = transforms.at(index);
        auto *button = toolButton(this, icon, name, true);
        auto *action = new QAction(styling::icon(icon), name, button);
        action->setCheckable(true);
        action->setChecked(index == 0);
        action->setData(index);
        button->setDefaultAction(action);
        modes->addAction(action);
        layout->addWidget(button);
    }
    connect(modes, &QActionGroup::triggered, viewport,
            [viewport](QAction *action) {
                viewport->setRuntimeControlMode(action->data().toInt());
            });

    layout->addWidget(separator(this));
    auto *space = toolButton(this, styling::Icon::Globe,
                             tr("World space · Shift+T"));
    connect(space, &QToolButton::clicked, viewport,
            &ViewportPanel::toggleTransformSpace);
    connect(viewport, &ViewportPanel::transformSpaceChanged, this,
            [space](bool local) {
                space->setIcon(styling::icon(local ? styling::Icon::Cube
                                                   : styling::Icon::Globe));
                space->setToolTip(local ? tr("Local space · Shift+T")
                                        : tr("World space · Shift+T"));
            });
    layout->addWidget(space);
    auto *snap = toolButton(this, styling::Icon::Magnet,
                            tr("Snap transforms"), true);
    connect(snap, &QToolButton::clicked, viewport,
            &ViewportPanel::toggleTransformSnapping);
    connect(viewport, &ViewportPanel::transformSnappingChanged, this,
            [snap](bool enabled, float increment) {
                snap->setChecked(enabled);
                snap->setToolTip(
                    tr("Snap transforms · %1").arg(increment, 0, 'g', 3));
            });
    layout->addWidget(snap);
    auto *camera = toolButton(this, styling::Icon::Camera,
                              tr("Look through the main camera · Numpad 0"),
                              true);
    connect(camera, &QToolButton::clicked, viewport,
            &ViewportPanel::toggleCameraFocus);
    connect(viewport, &ViewportPanel::cameraFocusChanged, camera,
            &QToolButton::setChecked);
    layout->addWidget(camera);

    layout->addWidget(separator(this));
    auto *shading = new QActionGroup(this);
    shading->setExclusive(true);
    using ShadingMode = std::tuple<styling::Icon, QString>;
    const QList<ShadingMode> shadingModes =
        pathTracingProject
            ? QList<ShadingMode>{{styling::Icon::Sphere, tr("PBR preview")},
                                 {styling::Icon::Aperture, tr("Path traced")}}
            : QList<ShadingMode>{{styling::Icon::Sphere, tr("Lit")},
                                 {styling::Icon::CubeTransparent,
                                  tr("Wireframe")},
                                 {styling::Icon::DotsNine, tr("Points")}};
    for (int index = 0; index < shadingModes.size(); ++index) {
        const auto &[icon, name] = shadingModes.at(index);
        auto *button = toolButton(this, icon, name, true);
        auto *action = new QAction(styling::icon(icon), name, button);
        action->setCheckable(true);
        action->setChecked(index == (pathTracingProject ? 1 : 0));
        action->setData(index);
        button->setDefaultAction(action);
        shading->addAction(action);
        layout->addWidget(button);
    }
    connect(shading, &QActionGroup::triggered, viewport,
            [viewport, pathTracingProject](QAction *action) {
                if (pathTracingProject)
                    viewport->setPathTracingPreview(action->data().toInt() ==
                                                    0);
                else
                    viewport->setRuntimeShadingMode(action->data().toInt());
            });

    layout->addWidget(separator(this));
    metricLabel = new QLabel(QStringLiteral("– fps"), this);
    metricLabel->setObjectName("stageMetric");
    metricLabel->setFixedWidth(54);
    metricLabel->setAlignment(Qt::AlignCenter);
    connect(viewport, &ViewportPanel::frameRateChanged, this,
            [this](float fps) {
                metricLabel->setText(
                    QStringLiteral("%1 fps").arg(fps, 0, 'f', 0));
            });
    layout->addWidget(metricLabel);

    issuesButton = toolButton(this, styling::Icon::Warning,
                              tr("Runtime errors"));
    issuesButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    issuesButton->setProperty("tone", QColor(styling::palette::Danger));
    issuesButton->hide();
    connect(issuesButton, &QToolButton::clicked, this,
            &ViewportTools::issuesRequested);
    layout->addWidget(issuesButton);
}

void ViewportTools::setIssueCount(int count) {
    issuesButton->setText(QString::number(count));
    issuesButton->setVisible(count > 0);
    updateGeometry();
}

TerrainTools::TerrainTools(ViewportPanel *viewport, QWidget *parent)
    : Overlay(parent), viewport(viewport) {
    setObjectName("terrainTools");
    auto *layout = barLayout(this);
    layout->setContentsMargins(6, 4, 8, 4);
    layout->setSpacing(6);
    auto *operation = new QComboBox(this);
    operation->addItems({tr("Select"), tr("Raise"), tr("Lower"), tr("Smooth"),
                         tr("Flatten"), tr("Paint"), tr("Erase Paint")});
    operation->setAccessibleName(tr("Terrain tool"));
    const auto number = [this](double low, double high, double step,
                               double value, const QString &name) {
        auto *field = new QDoubleSpinBox(this);
        field->setRange(low, high);
        field->setSingleStep(step);
        field->setValue(value);
        field->setFixedWidth(62);
        field->setAccessibleName(name);
        return field;
    };
    auto *radius = number(0.25, 1000.0, 0.5, 4.0, tr("Brush radius"));
    auto *strength = number(0.01, 4.0, 0.05, 0.25, tr("Brush strength"));
    auto *layer = new QComboBox(this);
    layer->setAccessibleName(tr("Biome layer"));
    auto *layerLabel = new QLabel(tr("Biome"), this);
    layout->addWidget(operation);
    layout->addWidget(new QLabel(tr("Radius"), this));
    layout->addWidget(radius);
    layout->addWidget(new QLabel(tr("Strength"), this));
    layout->addWidget(strength);
    layout->addWidget(layerLabel);
    layout->addWidget(layer);

    const auto apply = [viewport, operation, radius, strength, layer,
                        layerLabel] {
        const int mode = operation->currentIndex() - 1;
        const bool painting = operation->currentIndex() == 5;
        layerLabel->setVisible(painting);
        layer->setVisible(painting);
        radius->setEnabled(mode >= 0);
        strength->setEnabled(mode >= 0);
        viewport->setTerrainBrush(mode, static_cast<float>(radius->value()),
                                  static_cast<float>(strength->value()),
                                  layer->currentIndex());
    };
    const auto refresh = [this, layer, apply] {
        const QStringList layers = this->viewport->selectedTerrainLayers();
        const bool wanted = !layers.isEmpty() && playbackState == 0;
        QStringList previous;
        for (int index = 0; index < layer->count(); ++index)
            previous.append(layer->itemText(index));
        if (previous != layers) {
            const QSignalBlocker blocker(layer);
            const int selected = layer->currentIndex();
            layer->clear();
            layer->addItems(layers);
            if (selected >= 0 && selected < layer->count())
                layer->setCurrentIndex(selected);
        }
        apply();
        if (wanted == isHidden()) {
            setVisible(wanted);
            emit visibilityChanged();
        }
    };
    connect(operation, &QComboBox::currentIndexChanged, this, apply);
    connect(radius, &QDoubleSpinBox::valueChanged, this, apply);
    connect(strength, &QDoubleSpinBox::valueChanged, this, apply);
    connect(layer, &QComboBox::currentIndexChanged, this, apply);
    connect(viewport, &ViewportPanel::sceneChanged, this, refresh);
    connect(viewport, &ViewportPanel::runtimeObjectActivated, this, refresh);
    connect(viewport, &ViewportPanel::playbackStateChanged, this,
            [this, refresh](int state) {
                playbackState = state;
                refresh();
            });
}
