/*
 * This file is part of MicronSDR, a modified version of ExpertSDR (GPL v3 or later).
 *
 * Theme - the colours of the program in one place (v295). The theme file (themes/deep_ocean.json,
 * after the theme Deep Ocean of AetherSDR, https://github.com/ten9876/AetherSDR, GPL-3) names
 * every colour: "color.gray.900": "#002b36", ...; a value may name another one ("{color.gray.900}").
 * The style sheets (styles/*.qss, the style sheets of the .ui forms, those set in the code) write
 * a colour as {{color.name}}; Theme puts the values in.
 */
#ifndef MICRON_THEME_H
#define MICRON_THEME_H

#include <QColor>
#include <QString>

class QWidget;

namespace Theme
{
QString color(const QString &token);            // its value as written ("#002b36", "rgba(...)")
QColor qcolor(const QString &token);
QString resolve(const QString &css);            // {{token}} -> its value
QString styleSheet(const QString &path);        // a .qss file (resource), resolved
void applyToWidgetTree(QWidget *root);          // root and its children: their own style sheets resolved
}

#endif // MICRON_THEME_H
