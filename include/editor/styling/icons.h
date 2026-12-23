#ifndef ATLAS_EDITOR_ICONS_H
#define ATLAS_EDITOR_ICONS_H

#include <QColor>
#include <QIcon>
#include <QSize>
#include <QPixmap>

namespace styling {

enum class Icon {
    Aperture,
    ArrowClockwise,
    ArrowCounterClockwise,
    ArrowLeft,
    ArrowRight,
    ArrowUp,
    ArrowsOutCardinal,
    Assign,
    BoundingBox,
    Camera,
    CaretDown,
    CaretLeft,
    CaretRight,
    CaretUp,
    Check,
    Close,
    Cloud,
    Code,
    Crosshair,
    Component,
    Cube,
    CubeFocus,
    CubeTransparent,
    CursorClick,
    Database,
    DotsVertical,
    DotsNine,
    Export,
    Eye,
    EyeSlash,
    File,
    FileCode,
    FilmStrip,
    FloppyDisk,
    Folder,
    FolderOpen,
    GameController,
    Gear,
    Globe,
    Hand,
    HardDrives,
    Image,
    Info,
    Layout,
    Lightbulb,
    MagnifyingGlass,
    Magnet,
    Material,
    Menu,
    Monitor,
    MonitorPlay,
    Mountains,
    MusicNote,
    Package,
    PaintBrush,
    Palette,
    Pause,
    Play,
    Plus,
    RocketLaunch,
    Rows,
    Sidebar,
    PanelBottom,
    PanelRight,
    SkipForward,
    SlidersHorizontal,
    Sparkle,
    SpeakerHigh,
    Sphere,
    SquaresFour,
    Stack,
    Stop,
    Sun,
    TerminalWindow,
    Trash,
    TreeStructure,
    Warning,
    Waveform,
    Wrench
};

QPixmap brandMark(const QSize &size);
QIcon icon(Icon icon, const QColor &color = QColor("#A1A1A1"));
QIcon colorSwatch(const QColor &color, const QSize &size = QSize(18, 18));

}

#endif
