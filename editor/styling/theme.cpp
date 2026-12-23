/*
* theme.cpp
* As part of the Atlas project
* Created by Max Van den Eynde in 2026
* --------------------------------------
* Description: Theme definition for the Atlas Editor
* Copyright (c) 2026 Max Van den Eynde
*/

#include <qpalette.h>
#include <QApplication>

#include "editor/application/styling.h"
#include "editor/core/themes.h"
#include "editor/styling/palette.h"

void styling::applyColorPalette(QApplication& app) {
    using namespace styling::palette;
    QPalette p;
    p.setColor(QPalette::Window, QColor(Canvas));
    p.setColor(QPalette::WindowText, QColor(Text));
    p.setColor(QPalette::Base, QColor(Surface));
    p.setColor(QPalette::AlternateBase, QColor(Raised));
    p.setColor(QPalette::ToolTipBase, QColor(Raised));
    p.setColor(QPalette::ToolTipText, QColor(Text));
    p.setColor(QPalette::Text, QColor(Text));
    p.setColor(QPalette::Button, QColor(Raised));
    p.setColor(QPalette::ButtonText, QColor(Text));
    p.setColor(QPalette::BrightText, QColor(Text));
    p.setColor(QPalette::Light, QColor(Hover));
    p.setColor(QPalette::Midlight, QColor(Hover));
    p.setColor(QPalette::Mid, QColor(Border));
    p.setColor(QPalette::Dark, QColor(Surface));
    p.setColor(QPalette::Shadow, QColor(Canvas));
    p.setColor(QPalette::Highlight, QColor(Selected));
    p.setColor(QPalette::HighlightedText, QColor(Text));
    p.setColor(QPalette::PlaceholderText, QColor(Faint));
    p.setColor(QPalette::Link, QColor(Accent));
    for (const auto role : {QPalette::WindowText, QPalette::Text,
                            QPalette::ButtonText})
        p.setColor(QPalette::Disabled, role, QColor(Faint));
    p.setColor(QPalette::Disabled, QPalette::Button, QColor(Surface));
    p.setColor(QPalette::Disabled, QPalette::Base, QColor(Surface));
    p.setColor(QPalette::Disabled, QPalette::Highlight, QColor(Raised));

    app.setPalette(p);
}

void styling::applyTheme(QApplication& app) {
    applyColorPalette(app);
    app.setStyleSheet(QString::fromUtf8(DARK_THEME));
}
