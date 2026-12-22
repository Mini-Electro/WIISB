// Original, code-drawn icons (no third-party artwork). Draw at any size in any colour.
#pragma once
#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QString>

namespace wp {
QPixmap drawIcon(const QString& name, int size, const QColor& colour, qreal dpr = 1.0);
QIcon makeIcon(const QString& name, const QColor& colour, const QColor& active);
QIcon appIcon();                       // the nib-shaped application icon
QPixmap appIconPixmap(int size);
bool writeIco(const QString& path);    // multi-size .ico for the executable
} // namespace wp
