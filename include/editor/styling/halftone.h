#ifndef ATLAS_EDITOR_HALFTONE_H
#define ATLAS_EDITOR_HALFTONE_H

#include <QPixmap>
#include <QSize>

namespace styling {

QPixmap halftoneOrb(const QSize &size, qreal devicePixelRatio);
QPixmap halftoneHorizon(const QSize &size, qreal devicePixelRatio);

}

#endif
