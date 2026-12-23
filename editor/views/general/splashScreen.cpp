#include <editor/views/splashScreen.h>
#include <editor/styling/halftone.h>
#include <editor/styling/icons.h>
#include <editor/styling/palette.h>

#include <QGuiApplication>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QScreen>
#include <QVBoxLayout>

#ifndef ATLAS_VERSION
#define ATLAS_VERSION "No version"
#endif

#ifndef ATLAS_BUILD_STRING
#define ATLAS_BUILD_STRING ""
#endif

SplashScreen::SplashScreen(QWidget *parent)
    : QDialog(parent, Qt::SplashScreen | Qt::FramelessWindowHint) {
    setAttribute(Qt::WA_TranslucentBackground);
    setModal(true);
    setObjectName("atlasSplash");
    setFixedSize(400, 236);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 22, 24, 18);
    layout->setSpacing(0);
    auto *star = new QLabel(this);
    star->setPixmap(styling::asciiStar(QSize(110, 105), devicePixelRatioF()));
    star->setAlignment(Qt::AlignCenter);
    auto *title = new QLabel("Atlas Engine", this);
    title->setObjectName("splashTitle");
    title->setAlignment(Qt::AlignCenter);
    auto *version = new QLabel(this);
    version->setObjectName("splashVersion");
    version->setAlignment(Qt::AlignCenter);
#ifdef ATLAS_RELEASE_BUILD
    version->setText(QStringLiteral(ATLAS_VERSION));
#else
    version->setText(QStringLiteral("%1 · Development %2")
                         .arg(QStringLiteral(ATLAS_VERSION),
                              QStringLiteral(ATLAS_BUILD_STRING)));
#endif
    statusLabel = new QLabel(this);
    statusLabel->setObjectName("splashStatus");
    statusLabel->setAlignment(Qt::AlignCenter);
    layout->addWidget(star);
    layout->addSpacing(12);
    layout->addWidget(title);
    layout->addSpacing(2);
    layout->addWidget(version);
    layout->addStretch();
    layout->addWidget(statusLabel);
}

void SplashScreen::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QColor(styling::palette::BorderStrong));
    painter.setBrush(QColor(styling::palette::Canvas));
    painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 14,
                            14);
}

void SplashScreen::start(const QString &statusText) {
    setStatus(statusText);
    const QRect available =
        QGuiApplication::primaryScreen()->availableGeometry();
    move(available.left() + (available.width() - width()) / 2,
         available.top() + (available.height() - height()) / 2);
    show();
    raise();
}

void SplashScreen::setStatus(const QString &statusText) {
    QString displayStatus = statusText;
    displayStatus.replace(QChar(0x2026), "...");
    statusLabel->setText(displayStatus);
    statusLabel->repaint();
}

void SplashScreen::finish() {
    hide();
    emit ready();
}
