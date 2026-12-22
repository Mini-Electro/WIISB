// Charcoal workspace, graphite panels, warm off-white labels and a single mint accent. All values in one place.
#pragma once
#include <QColor>
#include <QString>

namespace wp {
struct Theme {
    QColor workspace, panel, panelAlt, border, text, textDim, accent, accentText, canvasSurround, danger;
    bool dark = true;
    static Theme dark_();
    static Theme light_();
};
QString buildStyleSheet(const Theme& t, double uiScale);
} // namespace wp
