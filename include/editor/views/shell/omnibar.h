#ifndef ATLAS_EDITOR_OMNIBAR_H
#define ATLAS_EDITOR_OMNIBAR_H

#include <QDialog>
#include <QIcon>
#include <QList>
#include <QPointer>
#include <QStringList>

class QAction;
class QLineEdit;
class QListWidget;
class ViewportPanel;

class Omnibar : public QDialog {
    Q_OBJECT

  public:
    Omnibar(ViewportPanel *viewport, const QString &projectRoot,
            QWidget *parent = nullptr);
    void setCommands(const QList<QAction *> &actions);
    void present();

  signals:
    void objectChosen(int id);
    void assetChosen(const QString &path);

  protected:
    bool event(QEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

  private:
    struct Entry {
        int kind = 0;
        int score = 0;
        QString title;
        QString detail;
        QString shortcut;
        QIcon icon;
        QVariant value;
    };

    void indexAssets();
    void collectObjects();
    void refresh();
    void activateCurrent();
    void moveSelection(int offset);

    ViewportPanel *viewport = nullptr;
    QString projectRoot;
    QLineEdit *search = nullptr;
    QListWidget *results = nullptr;
    QList<QPointer<QAction>> commands;
    QList<Entry> objects;
    QStringList assets;
    bool indexing = false;
};

#endif
