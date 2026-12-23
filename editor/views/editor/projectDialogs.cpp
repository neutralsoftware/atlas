#include "editor/styling/workbench.h"
#include <editor/views/editorWindow.h>
#include <algorithm>
#include <editor/application/toolchainInstaller.h>
#include <editor/project/projectStore.h>
#include <QAction>
#include <QAbstractButton>
#include <QApplication>
#include <QButtonGroup>
#include <QCoreApplication>
#include <QComboBox>
#include <QCheckBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDirIterator>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileSystemWatcher>
#include <QFrame>
#include <QList>
#include <QKeySequence>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenuBar>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProcessEnvironment>
#include <QProgressBar>
#include <QPixmap>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStyle>
#include <QSettings>
#include <QStandardPaths>
#include <QStatusBar>
#include <QShowEvent>
#include <QShortcut>
#include <QSplitter>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QCloseEvent>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QInputDialog>
#include <QImageReader>
#include <QSizePolicy>
#include <QVBoxLayout>
#include <QUrl>
#include <array>
#include <functional>
#include <limits>
#include "editor/styling/icons.h"
#include "editor/views/viewport.h"
#include "photon/illuminate.h"

namespace {
bool copyExportPath(const QString &sourcePath, const QString &destinationPath,
                    QString *error) {
    const QFileInfo source(sourcePath);
    if (source.isDir()) {
        if (!QDir().mkpath(destinationPath)) {
            if (error != nullptr)
                *error =
                    QStringLiteral("Could not create %1").arg(destinationPath);
            return false;
        }
        QDir sourceDirectory(sourcePath);
        const QFileInfoList entries = sourceDirectory.entryInfoList(
            QDir::NoDotAndDotDot | QDir::AllEntries | QDir::Hidden |
            QDir::System);
        for (const QFileInfo &entry : entries) {
            if (!copyExportPath(
                    entry.absoluteFilePath(),
                    QDir(destinationPath).filePath(entry.fileName()), error))
                return false;
        }
        return true;
    }
    QFile::remove(destinationPath);
    if (!QFile::copy(sourcePath, destinationPath)) {
        if (error != nullptr)
            *error = QStringLiteral("Could not copy %1").arg(sourcePath);
        return false;
    }
    QFile::setPermissions(destinationPath, source.permissions());
    return true;
}

QString atlasCliPath() {
    const QDir applicationDirectory(QCoreApplication::applicationDirPath());
    const QStringList candidates{
        applicationDirectory.filePath("../../target/debug/atlas"),
        applicationDirectory.filePath("../../target/release/atlas"),
        applicationDirectory.filePath("atlas")};
    for (const QString &candidate : candidates) {
        const QFileInfo info(candidate);
        if (info.isFile() && info.isExecutable())
            return info.absoluteFilePath();
    }
    return QStandardPaths::findExecutable("atlas");
}

QString defaultBuildBackend() {
#ifdef Q_OS_MACOS
    return "METAL";
#else
    return "VULKAN";
#endif
}

QString tomlQuoted(QString value) {
    value.replace('\\', "\\\\");
    value.replace('"', "\\\"");
    value.replace('\n', "\\n");
    return QStringLiteral("\"%1\"").arg(value);
}

QString tomlValue(const QStringList &lines, const QString &section,
                  const QString &key) {
    int start = 0;
    int end = lines.size();
    if (!section.isEmpty()) {
        start = lines.indexOf(QStringLiteral("[%1]").arg(section));
        if (start < 0)
            return {};
        ++start;
    }
    for (int index = start; index < lines.size(); ++index) {
        if (lines.at(index).trimmed().startsWith('[')) {
            end = index;
            break;
        }
    }
    const QRegularExpression expression(
        QStringLiteral("^\\s*%1\\s*=\\s*(.+?)\\s*$")
            .arg(QRegularExpression::escape(key)));
    for (int index = start; index < end; ++index) {
        const auto match = expression.match(lines.at(index));
        if (!match.hasMatch())
            continue;
        QString value = match.captured(1).trimmed();
        if (value.size() >= 2 && value.startsWith('"') && value.endsWith('"'))
            value = value.mid(1, value.size() - 2);
        return value;
    }
    return {};
}

void setTomlValue(QStringList *lines, const QString &section,
                  const QString &key, const QString &value) {
    int start = 0;
    int end = lines->size();
    if (!section.isEmpty()) {
        const QString heading = QStringLiteral("[%1]").arg(section);
        start = lines->indexOf(heading);
        if (start < 0) {
            if (!lines->isEmpty() && !lines->last().isEmpty())
                lines->append(QString());
            lines->append(heading);
            lines->append(QStringLiteral("%1 = %2").arg(key, value));
            return;
        }
        ++start;
    }
    for (int index = start; index < lines->size(); ++index) {
        if (lines->at(index).trimmed().startsWith('[')) {
            end = index;
            break;
        }
    }
    const QRegularExpression expression(
        QStringLiteral("^\\s*%1\\s*=").arg(QRegularExpression::escape(key)));
    for (int index = start; index < end; ++index) {
        if (expression.match(lines->at(index)).hasMatch()) {
            int valueEnd = index;
            int bracketDepth = 0;
            const auto countBrackets = [&bracketDepth](const QString &line) {
                for (const QChar character : line) {
                    if (character == '[')
                        ++bracketDepth;
                    else if (character == ']')
                        --bracketDepth;
                }
            };
            countBrackets(lines->at(index));
            while (bracketDepth > 0 && valueEnd + 1 < end) {
                ++valueEnd;
                countBrackets(lines->at(valueEnd));
            }
            if (bracketDepth == 0 && lines->at(index).contains('[')) {
                const QRegularExpression continuation(
                    QStringLiteral("^\\s*(?:[-+]?(?:\\d+(?:\\.\\d*)?|\\.\\d+)\\s*,?\\s*)+$"));
                while (valueEnd + 1 < end &&
                       (continuation.match(lines->at(valueEnd + 1)).hasMatch() ||
                        lines->at(valueEnd + 1).trimmed() == "]")) {
                    ++valueEnd;
                }
            }
            (*lines)[index] = QStringLiteral("%1 = %2").arg(key, value);
            while (valueEnd > index)
                lines->removeAt(valueEnd--);
            return;
        }
    }
    lines->insert(end, QStringLiteral("%1 = %2").arg(key, value));
}
} // namespace

#ifndef ATLAS_VERSION
#define ATLAS_VERSION "No version"
#endif

#ifndef ATLAS_BUILD_STRING
#define ATLAS_BUILD_STRING ""
#endif

void EditorWindow::showProjectSettings() {
    QDialog dialog(this);
    dialog.setObjectName("projectSettingsDialog");
    dialog.setWindowTitle("Project Settings");
    dialog.resize(820, 680);
    auto *layout = new QVBoxLayout(&dialog);
    auto *header = new QFrame(&dialog);
    header->setObjectName("dialogHero");
    auto *headerLayout = new QHBoxLayout(header);
    auto *headerIcon = new QLabel(header);
    headerIcon->setObjectName("dialogHeroIcon");
    headerIcon->setPixmap(
        styling::icon(styling::Icon::Gear, "#8498A8").pixmap(28, 28));
    auto *headerCopy = new QVBoxLayout();
    auto *headerTitle = new QLabel("Project Settings", header);
    headerTitle->setObjectName("dialogHeroTitle");
    auto *headerSubtitle = new QLabel("Configure runtime, rendering, controls, "
                                      "and packaging for this project.",
                                      header);
    headerSubtitle->setObjectName("dialogHeroSubtitle");
    headerCopy->addWidget(headerTitle);
    headerCopy->addWidget(headerSubtitle);
    headerLayout->addWidget(headerIcon);
    headerLayout->addLayout(headerCopy, 1);
    layout->addWidget(header);
    auto *tabs = new QTabWidget(&dialog);
    const QString settingsDirectory =
        QDir(QFileInfo(projectFile).absolutePath()).filePath(".atlas");
    QDir().mkpath(settingsDirectory);
    QSettings settings(QDir(settingsDirectory).filePath("project-settings.ini"),
                       QSettings::IniFormat);
    QStringList projectLines;
    QFile projectManifest(projectFile);
    if (projectManifest.open(QIODevice::ReadOnly | QIODevice::Text)) {
        projectLines =
            QString::fromUtf8(projectManifest.readAll()).split('\n');
        projectManifest.close();
    }
    const QString configuredRenderer =
        tomlValue(projectLines, "renderer", "default");
    const bool configuredGlobalIllumination =
        tomlValue(projectLines, "renderer", "global_illumination") == "true";
    const QString rendererDisplay =
        configuredRenderer == "pathtracing"
            ? QStringLiteral("Path Tracing")
            : configuredGlobalIllumination ? QStringLiteral("PBR + DDGI")
                                           : QStringLiteral("PBR");
    const QString dimensionsValue =
        tomlValue(projectLines, "window", "dimensions");
    const auto dimensionsMatch =
        QRegularExpression(QStringLiteral(
                               "^\\[\\s*(\\d+)\\s*,\\s*(\\d+)\\s*\\]$"))
            .match(dimensionsValue);
    const int configuredWidth =
        dimensionsMatch.hasMatch()
            ? dimensionsMatch.captured(1).toInt()
            : settings.value("project/windowWidth", 1280).toInt();
    const int configuredHeight =
        dimensionsMatch.hasMatch()
            ? dimensionsMatch.captured(2).toInt()
            : settings.value("project/windowHeight", 720).toInt();
    const QString upscalingValue =
        tomlValue(projectLines, "renderer", "use_upscaling");
    const bool configuredUpscaling =
        upscalingValue.isEmpty()
            ? settings.value("project/useUpscaling", true).toBool()
            : upscalingValue == "true";
    bool scaleValid = false;
    const double configuredScaleValue =
        tomlValue(projectLines, "renderer", "upscaling_ratio")
            .toDouble(&scaleValid);
    const int configuredScale =
        scaleValid
            ? std::clamp(qRound(configuredScaleValue * 100.0), 25, 100)
            : settings.value("project/internalScale", 67).toInt();
    bool samplesValid = false;
    const int configuredSamples =
        tomlValue(projectLines, "renderer", "samples_per_pixel")
            .toInt(&samplesValid);
    bool bouncesValid = false;
    const int configuredBounces =
        tomlValue(projectLines, "renderer", "max_bounces")
            .toInt(&bouncesValid);
    bool accumulationValid = false;
    const int configuredAccumulation =
        tomlValue(projectLines, "renderer", "accumulation_frames")
            .toInt(&accumulationValid);
    const QString denoisingValue =
        tomlValue(projectLines, "renderer", "denoising");
    auto photonFeatureEnabled = [&projectLines](const QString &key) {
        const QString value = tomlValue(projectLines, "renderer", key);
        return value.isEmpty() || value == "true";
    };
    auto addPage = [tabs](const QString &name, styling::Icon icon,
                          const QColor &color) {
        auto *page = new QWidget(tabs);
        auto *form = new QFormLayout(page);
        form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
        tabs->addTab(page, styling::icon(icon, color), name);
        return form;
    };
    auto *general = addPage("General", styling::Icon::Gear, "#8498A8");
    auto *defaultScene = new QComboBox(&dialog);
    QDirIterator sceneIterator(QFileInfo(projectFile).absolutePath(),
                               {"*.ascene"}, QDir::Files,
                               QDirIterator::Subdirectories);
    while (sceneIterator.hasNext()) {
        const QString scene = sceneIterator.next();
        defaultScene->addItem(
            QDir(QFileInfo(projectFile).absolutePath()).relativeFilePath(scene),
            scene);
    }
    const QString configuredScene =
        settings.value("project/defaultScene", "main.ascene").toString();
    int defaultSceneIndex = defaultScene->findText(configuredScene);
    if (defaultSceneIndex < 0)
        defaultSceneIndex = 0;
    defaultScene->setCurrentIndex(defaultSceneIndex);
    auto *companyName = new QLineEdit(
        settings.value("project/company", "Neutral Software").toString(),
        &dialog);
    auto *gameVersion = new QLineEdit(
        settings.value("project/version", "1.0.0").toString(), &dialog);
    auto *windowWidth = new QSpinBox(&dialog);
    windowWidth->setRange(320, 16384);
    windowWidth->setValue(configuredWidth);
    auto *windowHeight = new QSpinBox(&dialog);
    windowHeight->setRange(240, 16384);
    windowHeight->setValue(configuredHeight);
    auto *resolutionPreset = new QComboBox(&dialog);
    resolutionPreset->addItem("HD · 1280 × 720", QSize(1280, 720));
    resolutionPreset->addItem("Full HD · 1920 × 1080", QSize(1920, 1080));
    resolutionPreset->addItem("QHD · 2560 × 1440", QSize(2560, 1440));
    resolutionPreset->addItem("4K UHD · 3840 × 2160", QSize(3840, 2160));
    resolutionPreset->addItem("Custom", QSize());
    int matchingResolution = resolutionPreset->count() - 1;
    for (int index = 0; index < resolutionPreset->count() - 1; ++index) {
        if (resolutionPreset->itemData(index).toSize() ==
            QSize(configuredWidth, configuredHeight)) {
            matchingResolution = index;
            break;
        }
    }
    resolutionPreset->setCurrentIndex(matchingResolution);
    connect(resolutionPreset, &QComboBox::currentIndexChanged, &dialog,
            [resolutionPreset, windowWidth, windowHeight](int index) {
                const QSize resolution = resolutionPreset->itemData(index).toSize();
                if (!resolution.isValid())
                    return;
                windowWidth->setValue(resolution.width());
                windowHeight->setValue(resolution.height());
            });
    auto syncResolutionPreset = [=] {
        int index = resolutionPreset->count() - 1;
        const QSize resolution(windowWidth->value(), windowHeight->value());
        for (int candidate = 0; candidate < resolutionPreset->count() - 1;
             ++candidate) {
            if (resolutionPreset->itemData(candidate).toSize() == resolution) {
                index = candidate;
                break;
            }
        }
        QSignalBlocker blocker(resolutionPreset);
        resolutionPreset->setCurrentIndex(index);
    };
    connect(windowWidth, &QSpinBox::valueChanged, &dialog,
            syncResolutionPreset);
    connect(windowHeight, &QSpinBox::valueChanged, &dialog,
            syncResolutionPreset);
    auto *fullscreen = new QCheckBox("Start in fullscreen", &dialog);
    fullscreen->setChecked(
        settings.value("project/fullscreen", false).toBool());
    general->addRow("Default scene", defaultScene);
    general->addRow("Company", companyName);
    general->addRow("Version", gameVersion);
    general->addRow("Output resolution", resolutionPreset);
    general->addRow("Window width", windowWidth);
    general->addRow("Window height", windowHeight);
    general->addRow(QString(), fullscreen);
    auto *rendering = addPage("Rendering", styling::Icon::Aperture, "#9E897D");
    auto *renderer = new QComboBox(&dialog);
    renderer->addItems({"PBR", "PBR + DDGI", "Path Tracing"});
    renderer->setCurrentText(rendererDisplay);
    auto *frameLimit = new QSpinBox(&dialog);
    frameLimit->setRange(0, 1000);
    frameLimit->setValue(settings.value("project/frameLimit", 0).toInt());
    auto *ssr = new QCheckBox("Enable screen-space reflections", &dialog);
    const QString configuredSSR =
        tomlValue(projectLines, "renderer", "ssr");
    ssr->setChecked(configuredSSR.isEmpty()
                        ? settings.value("project/ssr", false).toBool()
                        : configuredSSR == "true");
    auto *ssrQuality = new QComboBox(&dialog);
    ssrQuality->addItems({"Low · 67%", "Medium · 85%", "High · 100%"});
    bool ssrQualityValid = false;
    const int configuredSSRQuality =
        tomlValue(projectLines, "renderer", "ssr_quality")
            .toInt(&ssrQualityValid);
    ssrQuality->setCurrentIndex(std::clamp(
        ssrQualityValid ? configuredSSRQuality
                        : settings.value("project/ssrQuality", 1).toInt(),
        0, 2));
    auto *ssrDebug = new QCheckBox("Show SSR hit confidence", &dialog);
    const QString configuredSSRDebug =
        tomlValue(projectLines, "renderer", "ssr_debug");
    ssrDebug->setChecked(
        configuredSSRDebug.isEmpty()
            ? settings.value("project/ssrDebug", false).toBool()
            : configuredSSRDebug == "true");
    auto *upscaling = new QCheckBox("Enable Metal upscaling", &dialog);
    upscaling->setChecked(configuredUpscaling);
    auto *upscalingQuality = new QComboBox(&dialog);
    upscalingQuality->addItem("Quality", 75);
    upscalingQuality->addItem("Balanced", 67);
    upscalingQuality->addItem("Performance", 50);
    upscalingQuality->addItem("Ultra Performance", 33);
    upscalingQuality->addItem("Custom", -1);
    auto *internalScale = new QSpinBox(&dialog);
    internalScale->setRange(25, 100);
    internalScale->setSuffix("%");
    internalScale->setValue(configuredScale);
    int matchingScale = upscalingQuality->count() - 1;
    for (int index = 0; index < upscalingQuality->count() - 1; ++index) {
        if (upscalingQuality->itemData(index).toInt() == configuredScale) {
            matchingScale = index;
            break;
        }
    }
    upscalingQuality->setCurrentIndex(matchingScale);
    const bool configuredCinematic =
        tomlValue(projectLines, "renderer", "cinematic_mode") == "true";
    auto *cinematicMode = new QCheckBox("Cinematic Mode", &dialog);
    cinematicMode->setChecked(configuredCinematic);
    cinematicMode->setToolTip("Accumulate a sample target for stills at native resolution, with full bounce depth.");
    auto *samplesPerPixel = new QSpinBox(&dialog);
    samplesPerPixel->setRange(1, configuredCinematic ? 1048576 : 256);
    samplesPerPixel->setValue(samplesValid ? configuredSamples : 4);
    auto *maxBounces = new QSpinBox(&dialog);
    maxBounces->setRange(1, configuredCinematic ? 1024 : 16);
    maxBounces->setValue(bouncesValid ? configuredBounces : 8);
    auto *denoising = new QCheckBox("Variance-guided denoising", &dialog);
    denoising->setChecked(denoisingValue.isEmpty() || denoisingValue == "true");
    auto *accumulationFrames = new QSpinBox(&dialog);
    accumulationFrames->setRange(1, 2048);
    accumulationFrames->setValue(accumulationValid ? configuredAccumulation
                                                   : 512);
    auto *photonFeatures = new QGroupBox("Rendering Features", &dialog);
    auto *photonFeaturesLayout = new QGridLayout(photonFeatures);
    auto createPhotonFeature = [&](const QString &label, const QString &key,
                                   int row, int column) {
        auto *checkbox = new QCheckBox(label, photonFeatures);
        checkbox->setChecked(photonFeatureEnabled(key));
        photonFeaturesLayout->addWidget(checkbox, row, column);
        return checkbox;
    };
    auto *directLighting =
        createPhotonFeature("Direct lighting", "direct_lighting", 0, 0);
    auto *shadows = createPhotonFeature("Shadows", "shadows", 0, 1);
    auto *environmentLighting = createPhotonFeature(
        "Environment lighting", "environment_lighting", 0, 2);
    auto *emissiveLighting = createPhotonFeature(
        "Emissive lighting", "emissive_lighting", 1, 0);
    auto *indirectLighting = createPhotonFeature(
        "Indirect lighting", "indirect_lighting", 1, 1);
    auto *transmission = createPhotonFeature(
        "Transmission / refraction", "transmission", 1, 2);
    auto *dispersion =
        createPhotonFeature("Spectral dispersion", "dispersion", 2, 0);
    auto *iridescence =
        createPhotonFeature("Iridescence", "iridescence", 2, 1);
    auto *caustics = createPhotonFeature("Caustics", "caustics", 2, 2);
    auto *volumes = createPhotonFeature("Volumes", "volumes", 3, 0);
    auto *subsurfaceScattering = createPhotonFeature(
        "Subsurface scattering", "subsurface_scattering", 3, 1);
    auto *normalMaps =
        createPhotonFeature("Normal maps", "normal_maps", 3, 2);
    auto *materialTextures =
        createPhotonFeature("Material textures", "material_textures", 4, 0);
    auto *alphaTransparency = createPhotonFeature(
        "Alpha transparency", "alpha_transparency", 4, 1);
    const std::array<QCheckBox *, 14> photonFeatureControls = {
        directLighting,       shadows,       environmentLighting,
        emissiveLighting,     indirectLighting,
        transmission,         dispersion,    iridescence,
        caustics,              volumes,       subsurfaceScattering,
        normalMaps,            materialTextures,
        alphaTransparency};
    auto currentPhotonFeatureFlags = [=] {
        uint32_t flags = 0;
        if (directLighting->isChecked())
            flags |= photon::DirectLighting;
        if (shadows->isChecked())
            flags |= photon::Shadows;
        if (environmentLighting->isChecked())
            flags |= photon::EnvironmentLighting;
        if (emissiveLighting->isChecked())
            flags |= photon::EmissiveLighting;
        if (indirectLighting->isChecked())
            flags |= photon::IndirectLighting;
        if (transmission->isChecked())
            flags |= photon::Transmission;
        if (dispersion->isChecked())
            flags |= photon::Dispersion;
        if (iridescence->isChecked())
            flags |= photon::Iridescence;
        if (caustics->isChecked())
            flags |= photon::Caustics;
        if (volumes->isChecked())
            flags |= photon::Volumes;
        if (subsurfaceScattering->isChecked())
            flags |= photon::SubsurfaceScattering;
        if (normalMaps->isChecked())
            flags |= photon::NormalMaps;
        if (materialTextures->isChecked())
            flags |= photon::MaterialTextures;
        if (alphaTransparency->isChecked())
            flags |= photon::AlphaTransparency;
        return flags;
    };
    auto *internalResolution = new QLabel(&dialog);
    auto updateInternalResolution = [=] {
        const int scale = upscaling->isChecked() ? internalScale->value() : 100;
        internalResolution->setText(
            QStringLiteral("%1 × %2 internal → %3 × %4 output")
                .arg(std::max(1, windowWidth->value() * scale / 100))
                .arg(std::max(1, windowHeight->value() * scale / 100))
                .arg(windowWidth->value())
                .arg(windowHeight->value()));
    };
    connect(upscalingQuality, &QComboBox::currentIndexChanged, &dialog,
            [upscalingQuality, internalScale](int index) {
                const int scale = upscalingQuality->itemData(index).toInt();
                if (scale > 0)
                    internalScale->setValue(scale);
            });
    connect(internalScale, &QSpinBox::valueChanged, &dialog,
            [upscalingQuality](int value) {
                const int index = upscalingQuality->findData(value);
                QSignalBlocker blocker(upscalingQuality);
                upscalingQuality->setCurrentIndex(
                    index >= 0 ? index : upscalingQuality->count() - 1);
            });
    connect(upscaling, &QCheckBox::toggled, &dialog,
            [internalScale, upscalingQuality](bool enabled) {
                internalScale->setEnabled(enabled);
                upscalingQuality->setEnabled(enabled);
            });
    for (auto *spinBox : {windowWidth, windowHeight, internalScale}) {
        connect(spinBox, &QSpinBox::valueChanged, &dialog,
                updateInternalResolution);
    }
    connect(upscaling, &QCheckBox::toggled, &dialog,
            updateInternalResolution);
    internalScale->setEnabled(upscaling->isChecked());
    upscalingQuality->setEnabled(upscaling->isChecked());
    updateInternalResolution();
    rendering->addRow("Renderer", renderer);
    rendering->addRow(QString(), ssr);
    rendering->addRow("SSR quality", ssrQuality);
    rendering->addRow(QString(), ssrDebug);
    rendering->addRow(QString(), upscaling);
    rendering->addRow("Upscaling quality", upscalingQuality);
    rendering->addRow("Internal render scale", internalScale);
    rendering->addRow("Effective resolution", internalResolution);
    rendering->addRow(cinematicMode);
    rendering->addRow("Samples per pixel", samplesPerPixel);
    rendering->addRow("Maximum light bounces", maxBounces);
    rendering->addRow(QString(), denoising);
    rendering->addRow("Accumulation frames", accumulationFrames);
    rendering->addRow(photonFeatures);
    rendering->addRow("Frame limit (0 = unlimited)", frameLimit);
    auto updatePathTracingControls = [=] {
        const bool pathTracing = renderer->currentText() == "Path Tracing";
        const bool ddgi = renderer->currentText() == "PBR + DDGI";
        ssr->setEnabled(!pathTracing);
        ssrQuality->setEnabled(!pathTracing && ssr->isChecked());
        ssrDebug->setEnabled(!pathTracing && ssr->isChecked());
        cinematicMode->setEnabled(pathTracing);
        samplesPerPixel->setRange(1, cinematicMode->isChecked() ? 1048576 : 256);
        maxBounces->setRange(1, cinematicMode->isChecked() ? 1024 : 16);
        samplesPerPixel->setToolTip(cinematicMode->isChecked()
            ? "Total samples per pixel. Accumulates in batches and stops at the target; camera or scene changes restart it."
            : "Samples per pixel per frame.");
        upscaling->setEnabled(!cinematicMode->isChecked());
        if (cinematicMode->isChecked())
            upscaling->setChecked(false);
        samplesPerPixel->setEnabled(pathTracing);
        maxBounces->setEnabled(pathTracing);
        denoising->setEnabled(pathTracing);
        accumulationFrames->setEnabled(pathTracing && !cinematicMode->isChecked());
        for (auto *control : photonFeatureControls)
            control->setEnabled(pathTracing);
        directLighting->setEnabled(true);
        shadows->setEnabled(true);
        environmentLighting->setEnabled(true);
        transmission->setEnabled(true);
        dispersion->setEnabled(true);
        indirectLighting->setEnabled(pathTracing || ddgi);
        volumes->setEnabled(pathTracing || ddgi);
    };
    connect(renderer, &QComboBox::currentTextChanged, &dialog,
            updatePathTracingControls);
    connect(ssr, &QCheckBox::toggled, &dialog, updatePathTracingControls);
    connect(cinematicMode, &QCheckBox::toggled, &dialog, [=](bool enabled) {
        updatePathTracingControls();
        if (enabled) {
            samplesPerPixel->setValue(std::max(samplesPerPixel->value(), 4096));
            maxBounces->setValue(std::max(maxBounces->value(), 32));
        }
    });
    updatePathTracingControls();
    auto *physics = addPage("Physics", styling::Icon::Wrench, "#A1957D");
    auto *gravity = new QLineEdit(
        settings.value("project/gravity", "0, -9.81, 0").toString(), &dialog);
    auto *fixedStep = new QLineEdit(
        settings.value("project/fixedStep", "0.0166667").toString(), &dialog);
    physics->addRow("Gravity", gravity);
    physics->addRow("Fixed timestep", fixedStep);
    auto *input = addPage("Input", styling::Icon::GameController, "#849589");
    auto *inputMap = new QLineEdit(
        settings.value("project/inputMap", "input.json").toString(), &dialog);
    auto *controller = new QComboBox(&dialog);
    controller->addItems({"Automatic", "Keyboard + Mouse", "Gamepad"});
    controller->setCurrentText(
        settings.value("project/controller", "Automatic").toString());
    input->addRow("Input map", inputMap);
    input->addRow("Primary controller", controller);
    auto *build = addPage("Build && Run", styling::Icon::Package, "#A1957D");
    const QString defaultBuildCommand =
        "atlas pack --backend " + defaultBuildBackend();
    auto *buildCommand = new QLineEdit(
        settings.value("project/buildCommand", defaultBuildCommand)
            .toString(),
        &dialog);
    auto *runCommand = new QLineEdit(
        settings.value("project/runCommand", "atlas run project.atlas")
            .toString(),
        &dialog);
    build->addRow("Build command", buildCommand);
    build->addRow("Run command", runCommand);
    auto *atlasHud =
        new QCheckBox("Display Atlas performance HUD when running", &dialog);
    atlasHud->setChecked(settings.value("project/atlasHud", false).toBool());
    build->addRow(QString(), atlasHud);
    auto *editor = addPage("Editor", styling::Icon::Layout, "#7E929C");
    auto *autosave = new QSpinBox(&dialog);
    autosave->setRange(0, 120);
    autosave->setValue(settings.value("project/autosaveMinutes", 5).toInt());
    auto *snap = new QLineEdit(
        settings.value("project/snapIncrement", "0.5").toString(), &dialog);
    editor->addRow("Autosave interval (minutes)", autosave);
    editor->addRow("Transform snapping", snap);
    auto *packaging = addPage("Packaging", styling::Icon::Export, "#8498A8");
    auto *identifier = new QLineEdit(
        settings
            .value("project/bundleIdentifier",
                   "org.atlasengine." + projectName.toLower().replace(' ', '-'))
            .toString(),
        &dialog);
    auto *iconPath = new QLineEdit(
        settings.value("project/icon", "none").toString(), &dialog);
    auto *backend = new QComboBox(&dialog);
#ifdef Q_OS_MACOS
    backend->addItems({"METAL", "VULKAN"});
#else
    backend->addItem("VULKAN");
#endif
    backend->setCurrentText(
        settings.value("project/exportBackend", defaultBuildBackend())
            .toString());
    packaging->addRow("Bundle identifier", identifier);
    packaging->addRow("Application icon", iconPath);
    packaging->addRow("Renderer backend", backend);
    layout->addWidget(tabs);
    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Cancel | QDialogButtonBox::Save, &dialog);
    buttons->button(QDialogButtonBox::Save)
        ->setIcon(styling::icon(styling::Icon::FloppyDisk, "#A1957D"));
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    if (dialog.exec() != QDialog::Accepted)
        return;
    bool manifestUpdated = false;
    QFile manifest(projectFile);
    if (manifest.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QStringList lines = QString::fromUtf8(manifest.readAll()).split('\n');
        manifest.close();
        setTomlValue(&lines, QString(), "backend",
                     tomlQuoted(backend->currentText()));
        setTomlValue(&lines, "game", "main_scene",
                     tomlQuoted(defaultScene->currentText()));
        setTomlValue(&lines, "pack", "identifier",
                     tomlQuoted(identifier->text()));
        setTomlValue(&lines, "pack", "version",
                     tomlQuoted(gameVersion->text()));
        setTomlValue(&lines, "pack", "icon", tomlQuoted(iconPath->text()));
        setTomlValue(&lines, "window", "dimensions",
                     QStringLiteral("[%1, %2]")
                         .arg(windowWidth->value())
                         .arg(windowHeight->value()));
        setTomlValue(&lines, "window", "fullscreen",
                     fullscreen->isChecked() ? "true" : "false");
        const QString rendererName = renderer->currentText() == "Path Tracing"
                                         ? "pathtracing"
                                         : "deferred";
        setTomlValue(&lines, "renderer", "default", tomlQuoted(rendererName));
        setTomlValue(&lines, "renderer", "global_illumination",
                     renderer->currentText() == "PBR + DDGI" ? "true"
                                                             : "false");
        setTomlValue(&lines, "renderer", "ssr",
                     ssr->isChecked() ? "true" : "false");
        setTomlValue(&lines, "renderer", "ssr_quality",
                     QString::number(ssrQuality->currentIndex()));
        setTomlValue(&lines, "renderer", "ssr_debug",
                     ssrDebug->isChecked() ? "true" : "false");
        setTomlValue(&lines, "renderer", "use_upscaling",
                     upscaling->isChecked() ? "true" : "false");
        setTomlValue(&lines, "renderer", "upscaling_ratio",
                     QString::number(internalScale->value() / 100.0, 'f', 2));
        setTomlValue(&lines, "renderer", "cinematic_mode",
                     cinematicMode->isChecked() ? "true" : "false");
        setTomlValue(&lines, "renderer", "samples_per_pixel",
                     QString::number(samplesPerPixel->value()));
        setTomlValue(&lines, "renderer", "max_bounces",
                     QString::number(maxBounces->value()));
        setTomlValue(&lines, "renderer", "denoising",
                     denoising->isChecked() ? "true" : "false");
        setTomlValue(&lines, "renderer", "accumulation_frames",
                     QString::number(accumulationFrames->value()));
        setTomlValue(&lines, "renderer", "direct_lighting",
                     directLighting->isChecked() ? "true" : "false");
        setTomlValue(&lines, "renderer", "shadows",
                     shadows->isChecked() ? "true" : "false");
        setTomlValue(&lines, "renderer", "environment_lighting",
                     environmentLighting->isChecked() ? "true" : "false");
        setTomlValue(&lines, "renderer", "emissive_lighting",
                     emissiveLighting->isChecked() ? "true" : "false");
        setTomlValue(&lines, "renderer", "indirect_lighting",
                     indirectLighting->isChecked() ? "true" : "false");
        setTomlValue(&lines, "renderer", "transmission",
                     transmission->isChecked() ? "true" : "false");
        setTomlValue(&lines, "renderer", "dispersion",
                     dispersion->isChecked() ? "true" : "false");
        setTomlValue(&lines, "renderer", "iridescence",
                     iridescence->isChecked() ? "true" : "false");
        setTomlValue(&lines, "renderer", "caustics",
                     caustics->isChecked() ? "true" : "false");
        setTomlValue(&lines, "renderer", "volumes",
                     volumes->isChecked() ? "true" : "false");
        setTomlValue(&lines, "renderer", "subsurface_scattering",
                     subsurfaceScattering->isChecked() ? "true" : "false");
        setTomlValue(&lines, "renderer", "normal_maps",
                     normalMaps->isChecked() ? "true" : "false");
        setTomlValue(&lines, "renderer", "material_textures",
                     materialTextures->isChecked() ? "true" : "false");
        setTomlValue(&lines, "renderer", "alpha_transparency",
                     alphaTransparency->isChecked() ? "true" : "false");
        QSaveFile outputFile(projectFile);
        const QByteArray contents = lines.join('\n').toUtf8();
        if (!outputFile.open(QIODevice::WriteOnly) ||
            outputFile.write(contents) != contents.size() ||
            !outputFile.commit()) {
            QMessageBox::warning(
                this, "Project Settings",
                QStringLiteral("The project manifest could not be updated.\n\n%1\n%2")
                    .arg(QFileInfo(projectFile).absoluteFilePath(),
                         outputFile.errorString()));
        } else {
            manifestUpdated = true;
        }
    }
    else {
        QMessageBox::warning(
            this, "Project Settings",
            QStringLiteral("The project manifest could not be read.\n\n%1\n%2")
                .arg(QFileInfo(projectFile).absoluteFilePath(),
                     manifest.errorString()));
    }
    if (!manifestUpdated)
        return;
    settings.setValue("project/defaultScene", defaultScene->currentText());
    settings.setValue("project/company", companyName->text());
    settings.setValue("project/version", gameVersion->text());
    settings.setValue("project/windowWidth", windowWidth->value());
    settings.setValue("project/windowHeight", windowHeight->value());
    settings.setValue("project/fullscreen", fullscreen->isChecked());
    settings.setValue("project/renderer", renderer->currentText());
    settings.setValue("project/frameLimit", frameLimit->value());
    settings.setValue("project/ssr", ssr->isChecked());
    settings.setValue("project/ssrQuality", ssrQuality->currentIndex());
    settings.setValue("project/ssrDebug", ssrDebug->isChecked());
    settings.setValue("project/useUpscaling", upscaling->isChecked());
    settings.setValue("project/internalScale", internalScale->value());
    settings.setValue("project/cinematicMode", cinematicMode->isChecked());
    settings.setValue("project/pathTracingSamples", samplesPerPixel->value());
    settings.setValue("project/pathTracingBounces", maxBounces->value());
    settings.setValue("project/pathTracingDenoising", denoising->isChecked());
    settings.setValue("project/pathTracingAccumulation",
                      accumulationFrames->value());
    settings.setValue("project/pathTracingFeatureFlags",
                      currentPhotonFeatureFlags());
    settings.setValue("project/gravity", gravity->text());
    settings.setValue("project/fixedStep", fixedStep->text());
    settings.setValue("project/inputMap", inputMap->text());
    settings.setValue("project/controller", controller->currentText());
    settings.setValue("project/buildCommand", buildCommand->text());
    settings.setValue("project/runCommand", runCommand->text());
    settings.setValue("project/atlasHud", atlasHud->isChecked());
    settings.remove("project/metalHud");
    settings.setValue("project/autosaveMinutes", autosave->value());
    settings.setValue("project/snapIncrement", snap->text());
    settings.setValue("project/bundleIdentifier", identifier->text());
    settings.setValue("project/icon", iconPath->text());
    settings.setValue("project/exportBackend", backend->currentText());
    settings.sync();
    if (viewportPanel != nullptr) {
        viewportPanel->applyPathTracingSettings(
            samplesPerPixel->value(), maxBounces->value(),
            denoising->isChecked(), accumulationFrames->value(),
            upscaling->isChecked(), internalScale->value() / 100.0f,
            currentPhotonFeatureFlags(), cinematicMode->isChecked());
    }
}

void EditorWindow::showExportDialog() {
    QDialog dialog(this);
    dialog.setObjectName("exportDialog");
    dialog.setWindowTitle("Export Atlas Project");
    dialog.resize(660, 460);
    auto *layout = new QVBoxLayout(&dialog);
    auto *header = new QFrame(&dialog);
    header->setObjectName("dialogHero");
    auto *headerLayout = new QHBoxLayout(header);
    auto *headerIcon = new QLabel(header);
    headerIcon->setObjectName("dialogHeroIcon");
    headerIcon->setPixmap(
        styling::icon(styling::Icon::Export, "#849589").pixmap(28, 28));
    auto *headerCopy = new QVBoxLayout();
    auto *headerTitle = new QLabel("Export Project", header);
    headerTitle->setObjectName("dialogHeroTitle");
    auto *headerSubtitle = new QLabel(
        "Package the current project into a distributable application.",
        header);
    headerSubtitle->setObjectName("dialogHeroSubtitle");
    headerCopy->addWidget(headerTitle);
    headerCopy->addWidget(headerSubtitle);
    headerLayout->addWidget(headerIcon);
    headerLayout->addLayout(headerCopy, 1);
    layout->addWidget(header);
    auto *form = new QFormLayout;
    auto *platform = new QComboBox(&dialog);
#ifdef Q_OS_MACOS
    platform->addItem("macOS");
#elif defined(Q_OS_WIN)
    platform->addItem("Windows");
#else
    platform->addItem("Linux");
#endif
    platform->setEnabled(false);
    auto *configuration = new QComboBox(&dialog);
    configuration->addItems({"Release", "Debug"});
    const QString settingsDirectory =
        QDir(QFileInfo(projectFile).absolutePath()).filePath(".atlas");
    QDir().mkpath(settingsDirectory);
    QSettings settings(QDir(settingsDirectory).filePath("project-settings.ini"),
                       QSettings::IniFormat);
    auto *backend = new QComboBox(&dialog);
#ifdef Q_OS_MACOS
    backend->addItems({"METAL", "VULKAN"});
#else
    backend->addItem("VULKAN");
#endif
    backend->setCurrentText(
        settings.value("project/exportBackend", defaultBuildBackend())
            .toString());
    auto *output = new QLineEdit(
        settings
            .value(
                "project/exportDirectory",
                QDir(QFileInfo(projectFile).absolutePath()).filePath("Exports"))
            .toString(),
        &dialog);
    auto *browse = new styling::Button("Choose…", &dialog);
    browse->setIcon(styling::icon(styling::Icon::FolderOpen, "#7E929C"));
    auto *outputRow = new QWidget(&dialog);
    auto *outputLayout = new QHBoxLayout(outputRow);
    outputLayout->setContentsMargins(0, 0, 0, 0);
    outputLayout->addWidget(output, 1);
    outputLayout->addWidget(browse);
    form->addRow("Platform", platform);
    form->addRow("Configuration", configuration);
    form->addRow("Backend", backend);
    form->addRow("Destination", outputRow);
    layout->addLayout(form);
    auto *summary =
        new QLabel("Atlas will save the current scene and package the "
                   "configured runtime with the project resources.",
                   &dialog);
    summary->setObjectName("exportSummary");
    summary->setWordWrap(true);
    layout->addWidget(summary);
    auto *progress = new QProgressBar(&dialog);
    progress->setRange(0, 0);
    progress->setVisible(false);
    layout->addWidget(progress);
    auto *log = new QPlainTextEdit(&dialog);
    log->setObjectName("exportLog");
    log->setReadOnly(true);
    log->setPlaceholderText("Packaging output will appear here.");
    layout->addWidget(log, 1);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto *exportButton =
        buttons->addButton("Export", QDialogButtonBox::AcceptRole);
    exportButton->setIcon(
        styling::icon(styling::Icon::RocketLaunch, "#849589"));
    auto *revealButton =
        buttons->addButton("Reveal Export", QDialogButtonBox::ActionRole);
    revealButton->setIcon(styling::icon(styling::Icon::FolderOpen, "#7E929C"));
    revealButton->setEnabled(false);
    layout->addWidget(buttons);
    connect(browse, &QPushButton::clicked, &dialog, [&dialog, output] {
        const QString directory = QFileDialog::getExistingDirectory(
            &dialog, "Export Destination", output->text());
        if (!directory.isEmpty())
            output->setText(directory);
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(revealButton, &QPushButton::clicked, &dialog, [output] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(output->text()));
    });
    auto *process = new QProcess(&dialog);
    connect(
        process, &QProcess::readyReadStandardOutput, &dialog, [process, log] {
            log->appendPlainText(
                QString::fromUtf8(process->readAllStandardOutput()).trimmed());
        });
    connect(
        process, &QProcess::readyReadStandardError, &dialog, [process, log] {
            log->appendPlainText(
                QString::fromUtf8(process->readAllStandardError()).trimmed());
        });
    connect(process, &QProcess::errorOccurred, &dialog,
            [process, progress, exportButton, log](QProcess::ProcessError) {
                progress->setVisible(false);
                exportButton->setEnabled(true);
                log->appendPlainText(process->errorString());
            });
    connect(
        process, &QProcess::finished, &dialog,
        [this, process, progress, exportButton, revealButton, output,
         log](int exitCode, QProcess::ExitStatus status) {
            progress->setVisible(false);
            exportButton->setEnabled(true);
            if (status != QProcess::NormalExit || exitCode != 0) {
                log->appendPlainText("Export failed.");
                return;
            }
            const QString dist =
                QDir(QFileInfo(projectFile).absolutePath()).filePath("dist");
            QDir destination(output->text());
            if (!destination.exists() && !QDir().mkpath(destination.path())) {
                log->appendPlainText(
                    "Could not create the export destination.");
                return;
            }
            const QFileInfoList packages = QDir(dist).entryInfoList(
                QDir::NoDotAndDotDot | QDir::AllEntries | QDir::Hidden);
            if (packages.isEmpty()) {
                log->appendPlainText(
                    "Atlas Pack produced no distributable files.");
                return;
            }
            QString error;
            for (const QFileInfo &package : packages) {
                const QString target = destination.filePath(package.fileName());
                if (QFileInfo(target).isDir())
                    QDir(target).removeRecursively();
                else
                    QFile::remove(target);
                if (!copyExportPath(package.absoluteFilePath(), target,
                                    &error)) {
                    log->appendPlainText(error);
                    return;
                }
            }
            log->appendPlainText(
                QStringLiteral("Export complete: %1").arg(destination.path()));
            revealButton->setEnabled(true);
        });
    connect(
        exportButton, &QPushButton::clicked, &dialog,
        [this, process, output, platform, configuration, backend, progress,
         exportButton, revealButton, log] {
            const QString program = atlasCliPath();
            QStringList arguments;
            if (program.isEmpty()) {
                QMessageBox::warning(this, "Export Project",
                                     "Atlas CLI was not found. Install it or "
                                     "place it beside Atlas Editor.");
                return;
            }
            QSettings settings(QDir(QFileInfo(projectFile).absolutePath())
                                   .filePath(".atlas/project-settings.ini"),
                               QSettings::IniFormat);
            settings.setValue("project/exportDirectory", output->text());
            settings.setValue("project/exportPlatform",
                              platform->currentText());
            settings.setValue("project/exportConfiguration",
                              configuration->currentText());
            settings.setValue("project/exportBackend", backend->currentText());
            settings.sync();
            if (viewportPanel != nullptr)
                viewportPanel->saveRuntimeScene();
            log->clear();
            log->appendPlainText("Starting Atlas Pack…");
            progress->setVisible(true);
            exportButton->setEnabled(false);
            revealButton->setEnabled(false);
            arguments << "pack" << "--backend" << backend->currentText();
            if (configuration->currentText() == "Release")
                arguments << "--release" << "1";
            process->setWorkingDirectory(QFileInfo(projectFile).absolutePath());
            process->start(program, arguments);
        });
    connect(&dialog, &QDialog::finished, process, [process] {
        if (process->state() == QProcess::NotRunning)
            return;
        process->terminate();
        if (!process->waitForFinished(1000)) {
            process->kill();
            process->waitForFinished(1000);
        }
    });
    dialog.exec();
}
