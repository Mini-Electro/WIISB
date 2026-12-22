#pragma once
#include "core/Document.h"
#include "core/History.h"
#include "core/StrokeSession.h"
#include "core/Brush.h"
#include <cmath>
#include <functional>

namespace th {
using namespace wp;
inline BrushPreset brushById(const char* id) {
    for (auto& b : builtinBrushes()) if (b.id == id) return b;
    return builtinBrushes().first();
}
inline StrokeParams params(const BrushPreset& b, double size, double stab = 0) {
    StrokeParams p;
    p.brush = b; p.size = size; p.stabilisation = stab;
    return p;
}
// Feed samples through a session. batch = how many samples are "delivered" between takeDirty() calls.
inline void runStroke(Document& doc, History& h, const StrokeParams& p, const StrokeTarget& t, const std::vector<InputSample>& s, size_t batch = 1) {
    StrokeSession sess(doc, h, p, t);
    sess.begin(s.front());
    size_t n = 0;
    for (size_t i = 1; i < s.size(); ++i) {
        sess.add(s[i]);
        if (++n % batch == 0) sess.takeDirty();
    }
    sess.end();
}
inline std::vector<InputSample> line(double x0, double y0, double x1, double y1, int n, std::function<float(double)> pressure, double dtMs = 5.0) {
    std::vector<InputSample> v;
    for (int i = 0; i <= n; ++i) {
        const double t = double(i) / n;
        v.push_back({x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, pressure(t), i * dtMs});
    }
    return v;
}
// Number of pixels in column x whose alpha >= thr.
inline int columnHeight(const Layer& l, int x, int thr = 128) {
    int c = 0;
    for (int y = 0; y < l.pixels.height(); ++y) if (pA(l.pixels.pixel(x, y)) >= thr) ++c;
    return c;
}
inline int alphaCount(const Surface& s, int thr = 1) {
    int c = 0;
    for (int y = 0; y < s.height(); ++y) for (int x = 0; x < s.width(); ++x) if (pA(s.pixel(x, y)) >= thr) ++c;
    return c;
}
inline bool sameSurface(const Surface& a, const Surface& b) {
    if (a.width() != b.width() || a.height() != b.height()) return false;
    for (int y = 0; y < a.height(); ++y) for (int x = 0; x < a.width(); ++x) if (a.pixel(x, y) != b.pixel(x, y)) return false;
    return true;
}
} // namespace th
