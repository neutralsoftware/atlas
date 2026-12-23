#ifndef ATLAS_VIEWPORTTOOLS_H
#define ATLAS_VIEWPORTTOOLS_H

#include "editor/views/shell/stage.h"

class QLabel;
class QToolButton;

class ViewportTools : public Overlay {
    Q_OBJECT

  public:
    ViewportTools(ViewportPanel *viewport, bool pathTracingProject,
                  QWidget *parent = nullptr);
    void setIssueCount(int count);

  signals:
    void issuesRequested();

  private:
    ViewportPanel *viewport = nullptr;
    QToolButton *issuesButton = nullptr;
    QLabel *metricLabel = nullptr;
};

class TerrainTools : public Overlay {
    Q_OBJECT

  public:
    explicit TerrainTools(ViewportPanel *viewport, QWidget *parent = nullptr);

  signals:
    void visibilityChanged();

  private:
    ViewportPanel *viewport = nullptr;
    int playbackState = 0;
};

#endif
