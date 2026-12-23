#ifndef ATLAS_EDITOR_PALETTE_H
#define ATLAS_EDITOR_PALETTE_H

#include <QColor>

namespace styling::palette {

inline constexpr QRgb Canvas = 0xFF0C0C0B;
inline constexpr QRgb Surface = 0xFF151513;
inline constexpr QRgb Raised = 0xFF1E1D1A;
inline constexpr QRgb Hover = 0xFF282621;
inline constexpr QRgb Selected = 0xFF43311E;
inline constexpr QRgb Border = 0xFF302E29;
inline constexpr QRgb BorderStrong = 0xFF47433B;
inline constexpr QRgb Text = 0xFFF5F2EB;
inline constexpr QRgb Muted = 0xFFAAA69E;
inline constexpr QRgb Faint = 0xFF716D66;
inline constexpr QRgb Accent = 0xFFFFAD55;
inline constexpr QRgb AccentStrong = 0xFFFFC578;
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
