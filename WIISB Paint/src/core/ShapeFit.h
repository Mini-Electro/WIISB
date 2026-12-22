// Draw-and-hold shape correction: fits a line, arc, ellipse or rectangle to a freehand stroke.
#pragma once
#include <QPointF>
#include <vector>

namespace wp {
struct ShapeFit {
    enum Type { None, Line, Arc, Ellipse, Rectangle } type = None;
    QPointF a, b;            // Line endpoints
    QPointF center;          // Arc/Ellipse/Rectangle centre
    double rx = 0, ry = 0;   // radii / half sizes
    double rot = 0;          // rotation, radians
    double a0 = 0, a1 = 0;   // Arc start/end angle (radians, around centre), a1 > a0 sweeps forward
    double error = 1e9;      // normalised fit error (smaller is better)
};
ShapeFit fitShape(const std::vector<QPointF>& pts);
// Re-fit with constraints (shift): straight lines snap to 15 degree steps, ellipse->circle, rect->square.
ShapeFit constrainShape(ShapeFit s);
std::vector<QPointF> shapeOutline(const ShapeFit& s, double step = 2.0);
} // namespace wp
