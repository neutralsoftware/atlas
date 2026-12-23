#include "editor/styling/halftone.h"

#include "editor/styling/palette.h"

#include <QFont>
#include <QFontDatabase>
#include <QImage>
#include <QPainter>
#include <algorithm>
#include <array>
#include <cmath>

namespace {

constexpr std::array<std::array<int, 8>, 8> Bayer{{
    {0, 32, 8, 40, 2, 34, 10, 42},
    {48, 16, 56, 24, 50, 18, 58, 26},
    {12, 44, 4, 36, 14, 46, 6, 38},
    {60, 28, 52, 20, 62, 30, 54, 22},
    {3, 35, 11, 43, 1, 33, 9, 41},
    {51, 19, 59, 27, 49, 17, 57, 25},
    {15, 47, 7, 39, 13, 45, 5, 37},
    {63, 31, 55, 23, 61, 29, 53, 21},
}};

QRgb blend(QRgb from, QRgb to, qreal amount) {
    const auto channel = [amount](int a, int b) {
        return std::clamp(static_cast<int>(std::lround(a + (b - a) * amount)),
                          0, 255);
    };
    return qRgb(channel(qRed(from), qRed(to)),
                channel(qGreen(from), qGreen(to)),
                channel(qBlue(from), qBlue(to)));
}

template <typename Field>
QPixmap dither(const QSize &size, qreal ratio, Field field) {
    constexpr int cell = 3;
    const QSize pixels = size * ratio;
    QImage image(pixels, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    const int step = std::max(2, static_cast<int>(std::lround(cell * ratio)));
    const int dot = std::max(1, step - 1);
    for (int y = 0; y < pixels.height(); y += step) {
        for (int x = 0; x < pixels.width(); x += step) {
            const qreal u = (x + 0.5) / pixels.width();
            const qreal v = (y + 0.5) / pixels.height();
            const auto [light, tint] = field(u, v);
            const qreal threshold =
                (Bayer[(y / step) % 8][(x / step) % 8] + 0.5) / 64.0;
            if (light <= threshold)
                continue;
            const QRgb color =
                blend(styling::palette::Accent, 0xFFF4F1FF,
                      std::clamp(tint, 0.0, 1.0));
            const int alpha = std::clamp(
                static_cast<int>(70 + 185 * std::min(1.0, light)), 0, 255);
            const QRgb pixel = qPremultiply(
                qRgba(qRed(color), qGreen(color), qBlue(color), alpha));
            for (int dy = 0; dy < dot && y + dy < pixels.height(); ++dy) {
                auto *line =
                    reinterpret_cast<QRgb *>(image.scanLine(y + dy));
                for (int dx = 0; dx < dot && x + dx < pixels.width(); ++dx)
                    line[x + dx] = pixel;
            }
        }
    }
    QPixmap result = QPixmap::fromImage(image);
    result.setDevicePixelRatio(ratio);
    return result;
}

}

QPixmap styling::asciiStar(const QSize &size, qreal devicePixelRatio) {
    static const QString ramp = QStringLiteral(".:-=+*o#%@");
    constexpr qreal cellWidth = 5.0;
    constexpr qreal cellHeight = 7.0;
    const int columns = static_cast<int>(size.width() / cellWidth);
    const int rows = static_cast<int>(size.height() / cellHeight);
    const QImage star = QImage(":/editor/assets/atlas-star.png")
                            .scaled(columns * 4, rows * 4,
                                    Qt::IgnoreAspectRatio,
                                    Qt::SmoothTransformation)
                            .convertToFormat(QImage::Format_ARGB32);
    QPixmap result(size * devicePixelRatio);
    result.setDevicePixelRatio(devicePixelRatio);
    result.fill(Qt::transparent);
    if (star.isNull())
        return result;
    QPainter painter(&result);
    painter.setRenderHint(QPainter::TextAntialiasing);
    QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setPixelSize(8);
    font.setWeight(QFont::Bold);
    painter.setFont(font);
    for (int row = 0; row < rows; ++row) {
        for (int column = 0; column < columns; ++column) {
            int coverage = 0;
            for (int y = 0; y < 4; ++y) {
                for (int x = 0; x < 4; ++x)
                    coverage += qAlpha(star.pixel(column * 4 + x, row * 4 + y));
            }
            const qreal amount = coverage / (16.0 * 255.0);
            if (amount < 0.06)
                continue;
            const qreal u = (column + 0.5) / columns;
            const qreal v = (row + 0.5) / rows;
            const qreal light =
                std::clamp(1.18 - 0.55 * u - 0.5 * v, 0.25, 1.0);
            const int index = std::clamp(
                static_cast<int>(std::lround(amount * (0.45 + 0.55 * light) *
                                             (ramp.size() - 1))),
                0, static_cast<int>(ramp.size()) - 1);
            painter.setPen(QColor(
                blend(styling::palette::Accent, 0xFFF4F1FF, light * amount)));
            painter.drawText(QRectF(column * cellWidth - 2, row * cellHeight - 2,
                                    cellWidth + 4, cellHeight + 4),
                             Qt::AlignCenter, ramp.mid(index, 1));
        }
    }
    return result;
}

QPixmap styling::halftoneHorizon(const QSize &size, qreal devicePixelRatio) {
    return dither(size, devicePixelRatio, [](qreal u, qreal v) {
        const qreal ridge = 0.34 + 0.11 * std::sin(u * 5.1 + 0.7) +
                            0.05 * std::sin(u * 11.7 + 2.1) +
                            0.022 * std::sin(u * 27.0);
        const qreal second = 0.62 + 0.09 * std::sin(u * 4.0 + 3.4) +
                             0.03 * std::sin(u * 15.0 + 0.4);
        const qreal fade = 1.0 - std::pow(std::abs(u - 0.5) * 1.7, 2.4);
        const qreal behind = v - ridge;
        const qreal front = v - second;
        qreal light = 0.0;
        if (behind > 0.0)
            light = 0.44 * std::exp(-behind * 7.0);
        if (front > 0.0)
            light = 0.62 * std::exp(-front * 5.5);
        light *= std::max(0.0, fade);
        return std::pair<qreal, qreal>(light, light * 0.9);
    });
}
