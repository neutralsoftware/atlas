#ifndef ATLAS_EDITOR_WINDOW_CHROME_H
#define ATLAS_EDITOR_WINDOW_CHROME_H

#include <QByteArray>
#include <QtGlobal>

class QWidget;

namespace editor::chrome {

bool available();
void install(QWidget *window);
void styleCaption(QWidget *window);
bool glass();
int glassAlpha(int alpha);
void seeThrough(QWidget *child, int alpha);
bool handleNativeEvent(QWidget *window, QWidget *caption,
                       const QByteArray &eventType, void *message,
                       qintptr *result);
bool passThroughResizeBorder(QWidget *child, const QByteArray &eventType,
                             void *message, qintptr *result);

}

#endif
