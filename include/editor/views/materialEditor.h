#ifndef ATLAS_MATERIALEDITOR_H
#define ATLAS_MATERIALEDITOR_H

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSplitter;
class QTimer;
class QVBoxLayout;
class MaterialPreviewWidget;
class ViewportPanel;

class QListWidget;
class QShowEvent;
class MaterialEditorPanel : public QWidget {
    Q_OBJECT

  public:
    explicit MaterialEditorPanel(ViewportPanel *viewport,
                                 QWidget *parent = nullptr);
    ~MaterialEditorPanel() override;
    void flushPendingSave();

  public slots:
    void openMaterial(const QString &path);
    void saveMaterial();
    void undo();
    void redo();

  signals:
    void materialSaved(const QString &path);
    void createRequested();

  protected:
    void showEvent(QShowEvent *event) override;

  private:
    void showEmptyState();
    void refreshLibrary();
    void selectInLibrary(const QString &path);
    void showMaterial();
    void rebuildBody();
    void setColor(const QString &key, QPushButton *button);
    void chooseTexture(const QString &key);
    void clearTexture(const QString &key);
    void updateTextureField(const QString &key);
    void materialChanged();
    void refreshEditedMaterial();
    void recordHistory(const QJsonObject &previous);
    void assignToSelectedObject();
    QJsonObject normalizedMaterial(const QJsonObject &source) const;

    QListWidget *library = nullptr;
    QWidget *body = nullptr;
    bool indexing = false;
    QVBoxLayout *bodyLayout = nullptr;
    MaterialPreviewWidget *preview = nullptr;
    QSplitter *materialSplitter = nullptr;
    QLabel *titleLabel = nullptr;
    QLabel *statusLabel = nullptr;
    QPushButton *albedoButton = nullptr;
    QPushButton *emissiveButton = nullptr;
    QPushButton *attenuationColorButton = nullptr;
    QPushButton *volumeAbsorptionColorButton = nullptr;
    QPushButton *volumeScatteringColorButton = nullptr;
    QPushButton *volumeEmissionColorButton = nullptr;
    QPushButton *subsurfaceColorButton = nullptr;
    QPushButton *subsurfaceRadiusButton = nullptr;
    QDoubleSpinBox *metallicField = nullptr;
    QDoubleSpinBox *roughnessField = nullptr;
    QDoubleSpinBox *aoField = nullptr;
    QDoubleSpinBox *reflectivityField = nullptr;
    QDoubleSpinBox *emissiveIntensityField = nullptr;
    QDoubleSpinBox *normalStrengthField = nullptr;
    QDoubleSpinBox *textureScaleUField = nullptr;
    QDoubleSpinBox *textureScaleVField = nullptr;
    QDoubleSpinBox *textureOffsetUField = nullptr;
    QDoubleSpinBox *textureOffsetVField = nullptr;
    QDoubleSpinBox *transmittanceField = nullptr;
    QDoubleSpinBox *iorField = nullptr;
    QDoubleSpinBox *abbeNumberField = nullptr;
    QDoubleSpinBox *attenuationDistanceField = nullptr;
    QDoubleSpinBox *volumeDensityField = nullptr;
    QDoubleSpinBox *volumeAbsorptionStrengthField = nullptr;
    QDoubleSpinBox *volumeScatteringStrengthField = nullptr;
    QDoubleSpinBox *volumeAnisotropyField = nullptr;
    QDoubleSpinBox *volumeEmissionStrengthField = nullptr;
    QDoubleSpinBox *subsurfaceWeightField = nullptr;
    QDoubleSpinBox *subsurfaceScaleField = nullptr;
    QDoubleSpinBox *subsurfaceAnisotropyField = nullptr;
    QDoubleSpinBox *iridescenceFactorField = nullptr;
    QDoubleSpinBox *iridescenceIorField = nullptr;
    QDoubleSpinBox *iridescenceAbbeNumberField = nullptr;
    QDoubleSpinBox *iridescenceThicknessField = nullptr;
    QCheckBox *normalMapField = nullptr;
    QCheckBox *volumeField = nullptr;
    QHash<QString, QLineEdit *> textureFields;
    QHash<QString, QLabel *> texturePreviews;
    QTimer *saveTimer = nullptr;
    ViewportPanel *viewport = nullptr;
    QString materialPath;
    QJsonObject material;
    QList<QJsonObject> undoHistory;
    QList<QJsonObject> redoHistory;
    int assignedObjectId = -1;
    bool loading = false;
};

#endif
