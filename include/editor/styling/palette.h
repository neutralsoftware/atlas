#ifndef ATLAS_EDITOR_PALETTE_H
#define ATLAS_EDITOR_PALETTE_H

#include <QColor>

namespace styling::palette {

inline constexpr QRgb Canvas = 0xFF0B0A10;
inline constexpr QRgb Surface = 0xFF121118;
inline constexpr QRgb Raised = 0xFF1A1922;
inline constexpr QRgb Hover = 0xFF22212C;
inline constexpr QRgb Selected = 0xFF2C2940;
inline constexpr QRgb Border = 0xFF272531;
inline constexpr QRgb BorderStrong = 0xFF3A3649;
inline constexpr QRgb Text = 0xFFECEAF4;
inline constexpr QRgb Muted = 0xFF9D99AE;
inline constexpr QRgb Faint = 0xFF6A667A;
inline constexpr QRgb Accent = 0xFF9B8AFF;
inline constexpr QRgb AccentStrong = 0xFFB3A6FF;
inline constexpr QRgb Positive = 0xFF6BDCA8;
inline constexpr QRgb Caution = 0xFFE9BC74;
inline constexpr QRgb Danger = 0xFFF2807F;

inline constexpr int Radius = 8;
inline constexpr int ControlRadius = 6;
inline constexpr int Gap = 8;
inline constexpr int RowHeight = 26;
inline constexpr int ControlHeight = 28;

}

#endif
