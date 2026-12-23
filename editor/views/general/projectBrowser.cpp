#include "editor/styling/workbench.h"

#include <editor/views/projectBrowser.h>

#include <editor/core/windowChrome.h>
#include <editor/project/projectStore.h>
#include <editor/styling/halftone.h>
#include <editor/styling/palette.h>
#include <editor/views/shell/titleBar.h>
#include <editor/styling/icons.h>

#include <QAbstractItemView>
#include <QAction>
#include <QButtonGroup>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QShortcut>
#include <QKeySequence>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollBar>
#include <QSettings>
#include <QStandardPaths>
#include <QStackedWidget>
#include <QStyle>
#include <QSizePolicy>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>
#include <algorithm>

#ifndef ATLAS_VERSION
#define ATLAS_VERSION "No Version"
#endif

namespace {
constexpr int ProjectPathRole = Qt::UserRole;
constexpr int ProjectAvailableRole = Qt::UserRole + 1;

class TemplateCard : public QFrame {
  public:
    TemplateCard(const QString &title, const QString &description,
                 styling::Icon icon, const QColor &color,
                 QWidget *parent = nullptr)
        : QFrame(parent) {
        setProperty("templateCard", true);
        setProperty("selected", false);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setMinimumHeight(112);
        setCursor(Qt::PointingHandCursor);

        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(16, 14, 16, 14);
        layout->setSpacing(8);
        auto *heading = new QHBoxLayout();
        heading->setSpacing(8);
        auto *iconLabel = new QLabel(this);
        iconLabel->setObjectName("templateIcon");
        iconLabel->setPixmap(styling::icon(icon, color).pixmap(24, 24));
        iconLabel->setFixedSize(28, 28);
        iconLabel->setAlignment(Qt::AlignCenter);
        option = new QRadioButton(title, this);
        option->setObjectName("templateOption");
        option->setCursor(Qt::PointingHandCursor);
        heading->addWidget(iconLabel);
        heading->addWidget(option, 1);
        layout->addLayout(heading);
        auto *descriptionLabel = new QLabel(description, this);
        descriptionLabel->setObjectName("templateDescription");
        descriptionLabel->setWordWrap(true);
        descriptionLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
        layout->addWidget(descriptionLabel);
        layout->addStretch();
        connect(option, &QRadioButton::toggled, this, [this](bool selected) {
            setProperty("selected", selected);
            style()->unpolish(this);
            style()->polish(this);
            update();
        });
    }

    QRadioButton *button() const { return option; }

  protected:
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton) {
            option->setChecked(true);
        }
        QFrame::mousePressEvent(event);
    }

  private:
    QRadioButton *option = nullptr;
};

class CreateProjectDialog : public QDialog {
  public:
    explicit CreateProjectDialog(QWidget *parent = nullptr) : QDialog(parent) {
        setWindowTitle("Create an Atlas project");
        setModal(true);
        setMinimumWidth(760);
        setObjectName("createProjectDialog");

        auto *root = new QVBoxLayout(this);
        root->setContentsMargins(28, 26, 28, 24);
        root->setSpacing(18);

        auto *title = new QLabel("Create a new project", this);
        title->setObjectName("dialogTitle");
        root->addWidget(title);
        auto *subtitle = new QLabel(
            "Choose a renderer template. You can change these settings later.",
            this);
        subtitle->setObjectName("dialogSubtitle");
        root->addWidget(subtitle);

        auto *templateLayout = new QHBoxLayout();
        templateLayout->setSpacing(12);
        templateGroup = new QButtonGroup(this);
        templateGroup->setExclusive(true);
        auto *pbr = new TemplateCard(
            "PBR", "Deferred physically based rendering for most 3D projects.",
            styling::Icon::Cube, "#8498A8", this);
        auto *ddgi = new TemplateCard(
            "PBR + DDGI",
            "PBR with dynamic diffuse global illumination enabled.",
            styling::Icon::Sun, "#A1957D", this);
        auto *pathTracing = new TemplateCard(
            "Path Tracing",
            "Progressive ray-traced lighting for high-fidelity scenes.",
            styling::Icon::Aperture, "#9E897D", this);
        templateGroup->addButton(pbr->button(),
                                 static_cast<int>(AtlasProjectTemplate::Pbr));
        templateGroup->addButton(
            ddgi->button(), static_cast<int>(AtlasProjectTemplate::PbrDdgi));
        templateGroup->addButton(
            pathTracing->button(),
            static_cast<int>(AtlasProjectTemplate::PathTracing));
        pbr->button()->setChecked(true);
        templateLayout->addWidget(pbr);
        templateLayout->addWidget(ddgi);
        templateLayout->addWidget(pathTracing);
        root->addLayout(templateLayout);

        auto *fields = new QVBoxLayout();
        fields->setSpacing(8);
        auto *nameLabel = new QLabel("Project name", this);
        nameLabel->setObjectName("fieldLabel");
        fields->addWidget(nameLabel);
        nameField = new QLineEdit(this);
        nameField->setPlaceholderText("My Atlas Project");
        nameField->setClearButtonEnabled(true);
        fields->addWidget(nameField);

        auto *locationLabel = new QLabel("Location", this);
        locationLabel->setObjectName("fieldLabel");
        fields->addWidget(locationLabel);
        auto *locationLayout = new QHBoxLayout();
        locationField = new QLineEdit(this);
        QSettings settings("Neutral Software", "Atlas Engine");
        QString defaultLocation =
            settings.value("projects/lastCreatedLocation").toString();
        if (defaultLocation.isEmpty() || !QDir(defaultLocation).exists()) {
            defaultLocation = QStandardPaths::writableLocation(
                QStandardPaths::DocumentsLocation);
        }
        if (defaultLocation.isEmpty()) {
            defaultLocation = QDir::homePath();
        }
        locationField->setText(defaultLocation);
        locationLayout->addWidget(locationField, 1);
        auto *browse = new styling::Button("Browse…", this);
        browse->setProperty("secondary", true);
        browse->setIcon(styling::icon(styling::Icon::FolderOpen, "#7E929C"));
        locationLayout->addWidget(browse);
        fields->addLayout(locationLayout);
        root->addLayout(fields);

        errorLabel = new QLabel(this);
        errorLabel->setObjectName("dialogError");
        errorLabel->setWordWrap(true);
        errorLabel->hide();
        root->addWidget(errorLabel);

        auto *actions = new QHBoxLayout();
        actions->addStretch();
        auto *cancel = new styling::Button("Cancel", this);
        cancel->setProperty("secondary", true);
        actions->addWidget(cancel);
        createButton = new styling::Button("Create project", this);
        createButton->setObjectName("primaryAction");
        createButton->setIcon(
            styling::icon(styling::Icon::RocketLaunch));
        createButton->setDefault(true);
        createButton->setEnabled(false);
        actions->addWidget(createButton);
        root->addLayout(actions);

        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        connect(browse, &QPushButton::clicked, this, [this] {
            const QString directory = QFileDialog::getExistingDirectory(
                this, "Choose a project location", locationField->text());
            if (!directory.isEmpty()) {
                locationField->setText(directory);
            }
        });
        const auto updateAvailability = [this] {
            createButton->setEnabled(!nameField->text().trimmed().isEmpty() &&
                                     QDir(locationField->text()).exists());
            errorLabel->hide();
        };
        connect(nameField, &QLineEdit::textChanged, this, updateAvailability);
        connect(locationField, &QLineEdit::textChanged, this,
                updateAvailability);
        connect(createButton, &QPushButton::clicked, this, [this] {
            QString error;
            const auto projectTemplate =
                static_cast<AtlasProjectTemplate>(templateGroup->checkedId());
            createdProjectFile = ProjectStore::createProject(
                nameField->text(), locationField->text(), projectTemplate,
                &error);
            if (createdProjectFile.isEmpty()) {
                errorLabel->setText(error);
                errorLabel->show();
                return;
            }
            QSettings settings("Neutral Software", "Atlas Engine");
            settings.setValue("projects/lastCreatedLocation",
                              QDir(locationField->text()).absolutePath());
            accept();
        });
        nameField->setFocus();
    }

    QString projectFile() const { return createdProjectFile; }

  private:
    QButtonGroup *templateGroup = nullptr;
    QLineEdit *nameField = nullptr;
    QLineEdit *locationField = nullptr;
    QLabel *errorLabel = nullptr;
    QPushButton *createButton = nullptr;
    QString createdProjectFile;
};

class ProjectRow : public QFrame {
  public:
    explicit ProjectRow(const AtlasProjectInfo &project,
                        QWidget *parent = nullptr)
        : QFrame(parent) {
        setObjectName("projectRow");
        setProperty("available", project.available);
        auto *layout = new QHBoxLayout(this);
        layout->setContentsMargins(12, 0, 8, 0);
        layout->setSpacing(12);

        auto *projectIcon = new QLabel(this);
        projectIcon->setObjectName("projectIcon");
        projectIcon->setPixmap(
            styling::icon(styling::Icon::GameController).pixmap(18, 18));
        projectIcon->setFixedSize(20, 20);
        projectIcon->setAlignment(Qt::AlignCenter);
        layout->addWidget(projectIcon);

        auto *copy = new QVBoxLayout();
        copy->setSpacing(1);
        auto *title = new styling::ElidedLabel(project.name, this);
        title->setObjectName("projectName");
        auto *path = new styling::ElidedLabel(project.directory, this);
        path->setObjectName("projectPath");
        copy->addStretch();
        copy->addWidget(title);
        copy->addWidget(path);
        copy->addStretch();
        layout->addLayout(copy, 1);

        auto *renderer = new QLabel(project.renderer, this);
        renderer->setObjectName("rendererBadge");
        layout->addWidget(renderer);

        auto *date =
            new QLabel(project.available && project.lastModified.isValid()
                           ? project.lastModified.toString("d MMM yyyy")
                           : QStringLiteral("Unavailable"),
                       this);
        date->setObjectName("projectDate");
        date->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        date->setMinimumWidth(84);
        layout->addWidget(date);

        moreButton = new styling::ToolButton(this);
        moreButton->setObjectName("projectMoreButton");
        moreButton->setIcon(
            styling::icon(styling::Icon::DotsVertical, "#8490A4"));
        moreButton->setToolTip("Project options");
        layout->addWidget(moreButton);
    }

    QToolButton *optionsButton() const { return moreButton; }

  private:
    QToolButton *moreButton = nullptr;
};

class LauncherCanvas : public QWidget {
  public:
    using QWidget::QWidget;

  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        QColor canvas(styling::palette::Canvas);
        canvas.setAlpha(editor::chrome::glassAlpha(150));
        painter.fillRect(rect(), canvas);
        const QSize horizonSize(width(), std::min(260, height() / 3));
        if (horizon.isNull() || horizon.deviceIndependentSize() != horizonSize)
            horizon = styling::halftoneHorizon(horizonSize, devicePixelRatioF());
        painter.drawPixmap(0, height() - horizonSize.height(), horizon);
    }

  private:
    QPixmap horizon;
};

class Composer : public QWidget {
  public:
    using QWidget::QWidget;

  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        QColor fill(styling::palette::Raised);
        fill.setAlpha(editor::chrome::glassAlpha(150));
        painter.setPen(QColor(255, 255, 255, 38));
        painter.setBrush(fill);
        const qreal radius = height() / 2.0 - 0.5;
        painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5),
                                radius, radius);
    }
};

#ifdef Q_OS_MACOS
constexpr auto RevealLabel = "Show in Finder";
#elif defined(Q_OS_WIN)
constexpr auto RevealLabel = "Show in File Explorer";
#else
constexpr auto RevealLabel = "Show in File Manager";
#endif
} // namespace

ProjectBrowser::ProjectBrowser(QWidget *parent) : QMainWindow(parent) {
    setWindowTitle("Atlas Engine — Projects");
    setMinimumSize(720, 520);
    resize(1040, 700);
    setupUi();
    editor::chrome::install(this);
    reloadProjects();
}

void ProjectBrowser::setupUi() {
    auto *root = new LauncherCanvas(this);
    root->setObjectName("projectBrowserRoot");
    setCentralWidget(root);
    auto *rootLayout = new QVBoxLayout(root);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    caption = new QWidget(root);
    caption->setFixedHeight(40);
    auto *captionLayout = new QHBoxLayout(caption);
    captionLayout->setContentsMargins(14, 0, 0, 0);
    captionLayout->setSpacing(8);
    auto *mark = new QLabel(caption);
    mark->setPixmap(styling::brandMark(QSize(18, 18)));
    mark->setProperty("windowDrag", true);
    auto *version = new QLabel(QStringLiteral(ATLAS_VERSION), caption);
    version->setObjectName("launcherVersion");
    version->setProperty("windowDrag", true);
    captionLayout->addWidget(mark);
    captionLayout->addWidget(version);
    captionLayout->addStretch();
    if (editor::chrome::available())
        captionLayout->addWidget(new WindowButtons(this, caption));
    rootLayout->addWidget(caption);

    auto *columnRow = new QHBoxLayout();
    columnRow->setContentsMargins(32, 0, 32, 20);
    auto *column = new QWidget(root);
    column->setMaximumWidth(680);
    columnRow->addStretch(1);
    columnRow->addWidget(column, 100);
    columnRow->addStretch(1);
    rootLayout->addLayout(columnRow, 1);
    auto *contentLayout = new QVBoxLayout(column);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    contentLayout->setSpacing(0);

    auto *star = new QLabel(column);
    star->setPixmap(styling::asciiStar(QSize(150, 147), devicePixelRatioF()));
    star->setAlignment(Qt::AlignCenter);
    auto *title = new QLabel("What are we building today?", column);
    title->setObjectName("launcherTitle");
    title->setAlignment(Qt::AlignCenter);
    contentLayout->addSpacing(4);
    contentLayout->addWidget(star);
    contentLayout->addSpacing(6);
    contentLayout->addWidget(title);
    contentLayout->addSpacing(22);

    auto *composer = new Composer(column);
    composer->setFixedHeight(48);
    auto *composerLayout = new QHBoxLayout(composer);
    composerLayout->setContentsMargins(16, 0, 8, 0);
    composerLayout->setSpacing(6);
    auto *searchIcon = new QLabel(composer);
    searchIcon->setPixmap(
        styling::icon(styling::Icon::MagnifyingGlass).pixmap(16, 16));
    searchField = new QLineEdit(composer);
    searchField->setObjectName("projectSearch");
    searchField->setPlaceholderText("Find a project");
    auto *openButton = new styling::Button("Open existing", composer);
    openButton->setIcon(styling::icon(styling::Icon::FolderOpen));
    auto *createButton = new styling::Button("New project", composer);
    createButton->setObjectName("primaryAction");
    createButton->setIcon(styling::icon(styling::Icon::Plus));
    createButton->setDefault(true);
    composerLayout->addWidget(searchIcon);
    composerLayout->addWidget(searchField, 1);
    composerLayout->addWidget(openButton);
    composerLayout->addWidget(createButton);
    contentLayout->addWidget(composer);
    contentLayout->addSpacing(16);

    projectStack = new QStackedWidget(column);
    projectList = new QListWidget(projectStack);
    projectList->setObjectName("projectList");
    projectList->setSelectionMode(QAbstractItemView::SingleSelection);
    projectList->setContextMenuPolicy(Qt::CustomContextMenu);
    projectList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    projectStack->addWidget(projectList);

    auto *empty = new QWidget(projectStack);
    auto *emptyLayout = new QVBoxLayout(empty);
    emptyLayout->setContentsMargins(40, 28, 40, 28);
    emptyTitle = new QLabel("No projects yet", empty);
    emptyTitle->setObjectName("emptyStateTitle");
    emptyTitle->setAlignment(Qt::AlignCenter);
    emptyLayout->addWidget(emptyTitle);
    auto *emptySubtitle = new QLabel(
        "Create your first world, or open one from disk.", empty);
    emptySubtitle->setObjectName("emptyStateSubtitle");
    emptySubtitle->setAlignment(Qt::AlignCenter);
    emptyLayout->addWidget(emptySubtitle);
    emptyLayout->addStretch();
    projectStack->addWidget(empty);
    contentLayout->addWidget(projectStack, 1);

    connect(createButton, &QPushButton::clicked, this,
            &ProjectBrowser::createProject);
    connect(openButton, &QPushButton::clicked, this,
            &ProjectBrowser::openExistingProject);
    connect(searchField, &QLineEdit::textChanged, this,
            &ProjectBrowser::filterProjects);
    connect(searchField, &QLineEdit::returnPressed, this,
            &ProjectBrowser::openSelectedProject);
    auto *next = new QShortcut(QKeySequence(Qt::Key_Down), searchField);
    next->setContext(Qt::WidgetShortcut);
    connect(next, &QShortcut::activated, this, [this] { moveSelection(1); });
    auto *previous = new QShortcut(QKeySequence(Qt::Key_Up), searchField);
    previous->setContext(Qt::WidgetShortcut);
    connect(previous, &QShortcut::activated, this,
            [this] { moveSelection(-1); });
    searchField->setFocus();
    auto *openShortcut = new QShortcut(QKeySequence(Qt::Key_Return), projectList);
    openShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(openShortcut, &QShortcut::activated, this, &ProjectBrowser::openSelectedProject);
    connect(projectList, &QListWidget::itemDoubleClicked, this,
            [this] { openSelectedProject(); });
    connect(projectList, &QListWidget::customContextMenuRequested, this,
            &ProjectBrowser::showProjectMenu);
}

void ProjectBrowser::reloadProjects() {
    projectList->clear();
    const QList<AtlasProjectInfo> projects = ProjectStore::recentProjects();
    for (const AtlasProjectInfo &project : projects) {
        auto *item = new QListWidgetItem(projectList);
        item->setData(ProjectPathRole, project.projectFile);
        item->setData(ProjectAvailableRole, project.available);
        item->setSizeHint(QSize(0, 48));
        auto *row = new ProjectRow(project, projectList);
        projectList->setItemWidget(item, row);
        connect(row->optionsButton(), &QToolButton::clicked, this,
                [this, item, row] {
                    projectList->setCurrentItem(item);
                    const QPoint menuPosition =
                        projectList->viewport()->mapFromGlobal(
                            row->optionsButton()->mapToGlobal(
                                QPoint(0, row->optionsButton()->height())));
                    showProjectMenu(menuPosition);
                });
    }
    filterProjects(searchField->text());
}

void ProjectBrowser::filterProjects(const QString &query) {
    const QString normalized = query.trimmed();
    int visibleCount = 0;
    for (int index = 0; index < projectList->count(); ++index) {
        QListWidgetItem *item = projectList->item(index);
        QWidget *row = projectList->itemWidget(item);
        const QString path = item->data(ProjectPathRole).toString();
        const bool matches =
            normalized.isEmpty() ||
            path.contains(normalized, Qt::CaseInsensitive) ||
            (row != nullptr &&
             row->findChild<QLabel *>("projectName") != nullptr &&
             row->findChild<QLabel *>("projectName")
                 ->text()
                 .contains(normalized, Qt::CaseInsensitive));
        item->setHidden(!matches);
        if (matches) {
            ++visibleCount;
        }
    }
    emptyTitle->setText(normalized.isEmpty() ? "No projects yet"
                                             : "No matching projects");
    projectStack->setCurrentIndex(visibleCount > 0 ? 0 : 1);
    if (projectList->currentItem() == nullptr ||
        projectList->currentItem()->isHidden()) {
        projectList->setCurrentRow(-1);
        moveSelection(1);
    }
}

void ProjectBrowser::moveSelection(int offset) {
    for (int row = projectList->currentRow() + offset;
         row >= 0 && row < projectList->count(); row += offset) {
        if (projectList->item(row)->isHidden())
            continue;
        projectList->setCurrentRow(row);
        return;
    }
}

bool ProjectBrowser::nativeEvent(const QByteArray &eventType, void *message,
                                 qintptr *result) {
    if (caption != nullptr &&
        editor::chrome::handleNativeEvent(this, caption, eventType, message,
                                          result))
        return true;
    return QMainWindow::nativeEvent(eventType, message, result);
}

void ProjectBrowser::createProject() {
    CreateProjectDialog dialog(this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    reloadProjects();
    emit openProjectRequested(dialog.projectFile());
}

void ProjectBrowser::openExistingProject() {
    const QString projectFile = QFileDialog::getOpenFileName(
        this, "Open an Atlas project", QDir::homePath(),
        "Atlas projects (*.atlas)");
    if (projectFile.isEmpty()) {
        return;
    }
    if (!ProjectStore::isProjectFile(projectFile)) {
        QMessageBox::warning(this, "Invalid project",
                             "Choose a readable .atlas project file.");
        return;
    }
    ProjectStore::addRecentProject(projectFile);
    reloadProjects();
    emit openProjectRequested(projectFile);
}

void ProjectBrowser::openSelectedProject() {
    QListWidgetItem *item = projectList->currentItem();
    if (item == nullptr) {
        return;
    }
    const QString projectFile = item->data(ProjectPathRole).toString();
    if (!ProjectStore::isProjectFile(projectFile)) {
        QMessageBox::warning(
            this, "Project unavailable",
            "Atlas could not find this project. Remove it from the list or "
            "open it again from its current location.");
        return;
    }
    ProjectStore::addRecentProject(projectFile);
    emit openProjectRequested(projectFile);
}

void ProjectBrowser::showProjectMenu(const QPoint &position) {
    QListWidgetItem *item = projectList->itemAt(position);
    if (item == nullptr) {
        item = projectList->currentItem();
    }
    if (item == nullptr) {
        return;
    }
    projectList->setCurrentItem(item);
    const QString projectFile = item->data(ProjectPathRole).toString();
    const bool available = ProjectStore::isProjectFile(projectFile);

    QMenu menu(this);
    QAction *open =
        menu.addAction(styling::icon(styling::Icon::GameController, "#8498A8"),
                       "Open project");
    open->setEnabled(available);
    QAction *reveal = menu.addAction(
        styling::icon(styling::Icon::FolderOpen, "#7E929C"), RevealLabel);
    reveal->setEnabled(
        QFileInfo::exists(QFileInfo(projectFile).absolutePath()));
    menu.addSeparator();
    QAction *remove = menu.addAction(
        styling::icon(styling::Icon::Trash, "#A17F7F"), "Remove from list");
    QAction *selected =
        menu.exec(projectList->viewport()->mapToGlobal(position));
    if (selected == open) {
        openSelectedProject();
    } else if (selected == reveal) {
        QDesktopServices::openUrl(
            QUrl::fromLocalFile(QFileInfo(projectFile).absolutePath()));
    } else if (selected == remove) {
        ProjectStore::removeRecentProject(projectFile);
        reloadProjects();
    }
}
