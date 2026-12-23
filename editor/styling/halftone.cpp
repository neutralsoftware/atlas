#include "editor/styling/halftone.h"

#include "editor/styling/palette.h"

#include <QImage>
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

QPixmap styling::halftoneOrb(const QSize &size, qreal devicePixelRatio) {
    return dither(size, devicePixelRatio, [](qreal u, qreal v) {
        const qreal x = u * 2.0 - 1.0;
        const qreal y = v * 2.0 - 1.0;
        const qreal distance = x * x + y * y;
        if (distance > 0.92)
            return std::pair<qreal, qreal>(0.0, 0.0);
        const qreal z = std::sqrt(0.92 - distance);
        const qreal diffuse = std::max(0.0, x * -0.5 + y * -0.62 + z * 0.6);
        const qreal rim = std::pow(1.0 - z, 3.0) * 0.45;
        const qreal light = std::pow(diffuse, 1.35) * 0.98 + rim;
        return std::pair<qreal, qreal>(light, diffuse * diffuse);
    });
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
