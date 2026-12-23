#include "editor/views/shell/omnibar.h"

#include "editor/core/modelAsset.h"
#include "editor/styling/icons.h"
#include "editor/styling/workbench.h"
#include "editor/views/viewport.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QThreadPool>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>

namespace {

enum Kind { Command, Object, Asset, Nothing };
constexpr int KindRole = Qt::UserRole + 1;
constexpr int ValueRole = Qt::UserRole + 2;
constexpr int MaximumResults = 60;
constexpr int MaximumAssets = 50000;

int matchScore(const QString &text, const QString &query) {
    if (query.isEmpty())
        return 0;
    const qsizetype at = text.indexOf(query, 0, Qt::CaseInsensitive);
    if (at == 0)
        return text.size() == query.size() ? 0 : 1;
    if (at > 0)
        return text.at(at - 1).isLetterOrNumber() ? 3 : 2;
    qsizetype cursor = 0;
    for (const QChar character : query) {
        cursor = text.indexOf(character, cursor, Qt::CaseInsensitive);
        if (cursor < 0)
            return -1;
        ++cursor;
    }
    return 6;
}

QIcon assetIcon(const QString &path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == "ascene" || editor::isModelAssetPath(path))
        return styling::icon(styling::Icon::CubeFocus);
    if (suffix == "amat" || suffix == "material")
        return styling::icon(styling::Icon::Material);
    if (suffix == "aui")
        return styling::icon(styling::Icon::Layout);
    if (suffix == "ts" || suffix == "js" || suffix == "json")
        return styling::icon(styling::Icon::FileCode);
    if (suffix == "png" || suffix == "jpg" || suffix == "jpeg" ||
        suffix == "hdr" || suffix == "exr" || suffix == "tga")
        return styling::icon(styling::Icon::Image);
    if (suffix == "wav" || suffix == "mp3" || suffix == "ogg" ||
        suffix == "flac")
        return styling::icon(styling::Icon::MusicNote);
    return styling::icon(styling::Icon::File);
}

}

Omnibar::Omnibar(ViewportPanel *viewport, const QString &projectRoot,
                 QWidget *parent)
    : QDialog(parent, Qt::Dialog | Qt::FramelessWindowHint),
      viewport(viewport), projectRoot(projectRoot) {
    setObjectName("omnibar");
    setWindowTitle(tr("Search Atlas"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 4, 6, 4);
    layout->setSpacing(4);
    search = new QLineEdit(this);
    search->setObjectName("omnibarSearch");
    search->setPlaceholderText(tr("Search objects, assets and commands"));
    search->installEventFilter(this);
    results = new QListWidget(this);
    results->setObjectName("omnibarResults");
    results->setUniformItemSizes(true);
    results->setFocusPolicy(Qt::NoFocus);
    results->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *hint = new QLabel(
        tr("↑↓ move    ↵ open    > commands    # objects    / assets"), this);
    hint->setObjectName("paletteHint");
    layout->addWidget(search);
    layout->addWidget(results, 1);
    layout->addWidget(hint);
    connect(search, &QLineEdit::textChanged, this, &Omnibar::refresh);
    connect(search, &QLineEdit::returnPressed, this,
            &Omnibar::activateCurrent);
    connect(results, &QListWidget::itemClicked, this,
            [this](QListWidgetItem *) { activateCurrent(); });
}

void Omnibar::setCommands(const QList<QAction *> &actions) {
    commands.clear();
    QStringList seen;
    for (QAction *action : actions) {
        const QString text = action->text().remove('&');
        if (text.isEmpty() || action->isSeparator() ||
            action->menu() != nullptr || seen.contains(text))
            continue;
        seen.append(text);
        commands.append(action);
    }
}

void Omnibar::present() {
    if (isVisible()) {
        hide();
        return;
    }
    collectObjects();
    indexAssets();
    const QWidget *owner = parentWidget();
    const QSize size(std::min(620, owner->width() - 80),
                     std::min(440, owner->height() - 120));
    resize(size);
    move(owner->mapToGlobal(QPoint((owner->width() - size.width()) / 2, 48)));
    search->clear();
    refresh();
    show();
    raise();
    activateWindow();
    search->setFocus();
}

bool Omnibar::event(QEvent *event) {
    if (event->type() == QEvent::WindowDeactivate && isVisible())
        hide();
    return QDialog::event(event);
}

bool Omnibar::eventFilter(QObject *watched, QEvent *event) {
    if (watched == search && event->type() == QEvent::KeyPress) {
        switch (static_cast<QKeyEvent *>(event)->key()) {
        case Qt::Key_Down:
            moveSelection(1);
            return true;
        case Qt::Key_Up:
            moveSelection(-1);
            return true;
        case Qt::Key_PageDown:
            moveSelection(8);
            return true;
        case Qt::Key_PageUp:
            moveSelection(-8);
            return true;
        default:
            break;
        }
    }
    return QDialog::eventFilter(watched, event);
}

void Omnibar::indexAssets() {
    if (indexing)
        return;
    indexing = true;
    const QPointer<Omnibar> self(this);
    const QString root = projectRoot;
    QThreadPool::globalInstance()->start([self, root] {
        static const QStringList ignored{".git", ".jj", "node_modules", "build",
                                         "dist", "target", ".atlas",
                                         ".atlas-script-build"};
        QStringList found;
        QStringList pending{root};
        while (!pending.isEmpty() && found.size() < MaximumAssets) {
            const QDir directory(pending.takeLast());
            const QFileInfoList entries = directory.entryInfoList(
                QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot |
                QDir::NoSymLinks);
            for (const QFileInfo &entry : entries) {
                if (!entry.isDir())
                    found.append(entry.absoluteFilePath());
                else if (!ignored.contains(entry.fileName()))
                    pending.append(entry.absoluteFilePath());
            }
        }
        QMetaObject::invokeMethod(
            qApp,
            [self, found = std::move(found)] {
                if (self == nullptr)
                    return;
                self->indexing = false;
                if (self->assets == found)
                    return;
                self->assets = found;
                if (self->isVisible())
                    self->refresh();
            },
            Qt::QueuedConnection);
    });
}

void Omnibar::collectObjects() {
    objects.clear();
    std::function<void(const QJsonArray &)> collect =
        [&](const QJsonArray &nodes) {
            for (const QJsonValue &value : nodes) {
                const QJsonObject object = value.toObject();
                const int id = object.value("id").toInt(-1);
                const QString name = object.value("name").toString();
                if (id >= 0 && !name.isEmpty()) {
                    Entry entry;
                    entry.kind = Object;
                    entry.title = name;
                    entry.detail = object.value("type").toString();
                    entry.icon = styling::icon(styling::Icon::Cube);
                    entry.value = id;
                    objects.append(entry);
                }
                collect(object.value("children").toArray());
            }
        };
    collect(viewport->sceneData().value("objects").toArray());
}

void Omnibar::refresh() {
    QString query = search->text().trimmed();
    int only = -1;
    if (query.startsWith('>'))
        only = Command;
    else if (query.startsWith('#'))
        only = Object;
    else if (query.startsWith('/'))
        only = Asset;
    if (only >= 0)
        query = query.mid(1).trimmed();

    QList<Entry> matches;
    if (only < 0 || only == Command) {
        for (const QPointer<QAction> &action : commands) {
            if (action == nullptr || !action->isEnabled())
                continue;
            Entry entry;
            entry.kind = Command;
            entry.title = action->text().remove('&');
            entry.score = matchScore(entry.title, query);
            if (entry.score < 0)
                continue;
            entry.shortcut =
                action->shortcut().isEmpty()
                    ? action->property("atlasShortcut").toString()
                    : action->shortcut().toString(QKeySequence::NativeText);
            entry.icon = action->icon();
            entry.value = QVariant::fromValue<QObject *>(action.data());
            matches.append(entry);
        }
    }
    if (only == Object || (only < 0 && !query.isEmpty())) {
        for (Entry entry : objects) {
            entry.score = matchScore(entry.title, query);
            if (entry.score >= 0)
                matches.append(entry);
        }
    }
    if (only == Asset || (only < 0 && !query.isEmpty())) {
        const QDir root(projectRoot);
        for (const QString &path : assets) {
            const QString name = path.mid(path.lastIndexOf('/') + 1);
            const int score = matchScore(name, query);
            if (score < 0)
                continue;
            Entry entry;
            entry.kind = Asset;
            entry.score = score;
            entry.title = name;
            entry.detail = root.relativeFilePath(path);
            entry.value = path;
            matches.append(entry);
        }
    }
    std::stable_sort(matches.begin(), matches.end(),
                     [](const Entry &left, const Entry &right) {
                         return left.score < right.score;
                     });
    if (matches.size() > MaximumResults)
        matches.resize(MaximumResults);

    results->clear();
    for (const Entry &entry : matches) {
        const QString trail =
            entry.kind == Command ? entry.shortcut : entry.detail;
        auto *item = new QListWidgetItem(
            trail.isEmpty() ? entry.title : entry.title + '\t' + trail,
            results);
        item->setIcon(entry.kind == Asset
                          ? assetIcon(entry.value.toString())
                          : entry.icon);
        item->setData(KindRole, entry.kind);
        item->setData(ValueRole, entry.value);
        item->setData(Qt::AccessibleTextRole, entry.title);
    }
    if (matches.isEmpty()) {
        auto *item = new QListWidgetItem(tr("Nothing matches"), results);
        item->setData(KindRole, Nothing);
        item->setFlags(Qt::NoItemFlags);
        return;
    }
    results->setCurrentRow(0);
}

void Omnibar::moveSelection(int offset) {
    if (results->count() == 0)
        return;
    const int last = results->count() - 1;
    int row = results->currentRow() + offset;
    if (offset == 1 && row > last)
        row = 0;
    else if (offset == -1 && row < 0)
        row = last;
    results->setCurrentRow(std::clamp(row, 0, last));
}

void Omnibar::activateCurrent() {
    const QListWidgetItem *item = results->currentItem();
    if (item == nullptr)
        return;
    const int kind = item->data(KindRole).toInt();
    const QVariant value = item->data(ValueRole);
    if (kind == Nothing)
        return;
    hide();
    if (kind == Object) {
        emit objectChosen(value.toInt());
    } else if (kind == Asset) {
        emit assetChosen(value.toString());
    } else if (auto *action =
                   qobject_cast<QAction *>(value.value<QObject *>())) {
        action->trigger();
    }
}
