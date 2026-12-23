#ifndef ATLAS_POSTPROCESSING_H
#define ATLAS_POSTPROCESSING_H

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QWidget>

class QComboBox;
class QToolButton;
class QVBoxLayout;
class ViewportPanel;

class PostProcessingPanel : public QWidget {
    Q_OBJECT

  public:
    explicit PostProcessingPanel(ViewportPanel *viewport,
                                 QWidget *parent = nullptr);

    int contentHeight() const;

  public slots:
    void applyScene(const QJsonObject &scene);

  signals:
    void settingsChanged();
    void contentHeightChanged();

  protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

  private:
    void rebuildTargetList();
    void rebuildEditor();
    void addTarget();
    void removeTarget();
    void addEffect(const QString &type);
    void removeEffect(int effectIndex);
    void moveEffect(int effectIndex, int offset);
    void setTargetValue(const QString &path, const QJsonValue &value);
    void setEffectValue(int effectIndex, const QString &key,
                        const QJsonValue &value);
    void setBloomThreshold(double value);
    void replaceTargets();

    ViewportPanel *viewport = nullptr;
    QComboBox *targetSelector = nullptr;
    QToolButton *removeTargetButton = nullptr;
    QWidget *body = nullptr;
    QVBoxLayout *bodyLayout = nullptr;
    QJsonArray targets;
    QJsonObject environment;
    int targetIndex = -1;
    bool applying = false;
};

#endif
