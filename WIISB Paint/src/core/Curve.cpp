#include "Curve.h"
#include <algorithm>
#include <cmath>

namespace wp {
Curve::Curve() : m_pts{{0, 0}, {1, 1}} { rebuild(); }
Curve Curve::linear() { return Curve(); }
Curve Curve::soft() {
    Curve c;
    c.setPoints({{0, 0}, {0.1, 0.2}, {0.25, 0.42}, {0.5, 0.7}, {0.75, 0.89}, {1, 1}});
    return c;
}
Curve Curve::firm() {
    Curve c;
    c.setPoints({{0, 0}, {0.25, 0.1}, {0.5, 0.31}, {0.75, 0.6}, {0.9, 0.82}, {1, 1}});
    return c;
}
void Curve::setPoints(std::vector<QPointF> pts) {
    if (pts.size() < 2) pts = {{0, 0}, {1, 1}};
    std::sort(pts.begin(), pts.end(), [](const QPointF& a, const QPointF& b) { return a.x() < b.x(); });
    for (auto& p : pts) { p.setX(std::clamp(p.x(), 0.0, 1.0)); p.setY(std::clamp(p.y(), 0.0, 1.0)); }
    pts.front().setX(0);
    pts.back().setX(1);
    // drop duplicate x
    std::vector<QPointF> u;
    for (auto& p : pts) if (u.empty() || p.x() - u.back().x() > 1e-4) u.push_back(p);
    if (u.size() < 2) u = {{0, 0}, {1, 1}};
    m_pts = std::move(u);
    rebuild();
}
int Curve::movePoint(int idx, QPointF p) {
    if (idx < 0 || idx >= int(m_pts.size())) return idx;
    const bool end = idx == 0 || idx == int(m_pts.size()) - 1;
    if (end) p.setX(m_pts[idx].x());
    else {
        const double lo = m_pts[idx - 1].x() + 0.01, hi = m_pts[idx + 1].x() - 0.01;
        p.setX(std::clamp(p.x(), lo, std::max(lo, hi)));
    }
    p.setY(std::clamp(p.y(), 0.0, 1.0));
    m_pts[idx] = p;
    rebuild();
    return idx;
}
int Curve::addPoint(QPointF p) {
    p.setX(std::clamp(p.x(), 0.02, 0.98));
    p.setY(std::clamp(p.y(), 0.0, 1.0));
    auto it = std::lower_bound(m_pts.begin(), m_pts.end(), p, [](const QPointF& a, const QPointF& b) { return a.x() < b.x(); });
    const int idx = int(it - m_pts.begin());
    m_pts.insert(it, p);
    rebuild();
    return idx;
}
void Curve::removePoint(int idx) {
    if (idx <= 0 || idx >= int(m_pts.size()) - 1) return;
    m_pts.erase(m_pts.begin() + idx);
    rebuild();
}
bool Curve::isLinear() const {
    for (int i = 0; i < kLut; ++i) if (std::fabs(m_lut[i] - i / float(kLut - 1)) > 1e-3f) return false;
    return true;
}
void Curve::rebuild() {
    const int n = int(m_pts.size());
    std::vector<double> h(n - 1), d(n - 1), m(n);
    for (int i = 0; i < n - 1; ++i) {
        h[i] = m_pts[i + 1].x() - m_pts[i].x();
        d[i] = (m_pts[i + 1].y() - m_pts[i].y()) / h[i];
    }
    if (n == 2) m[0] = m[1] = d[0];
    else {
        for (int i = 1; i < n - 1; ++i) {
            if (d[i - 1] * d[i] <= 0) m[i] = 0;
            else {
                const double w1 = 2 * h[i] + h[i - 1], w2 = h[i] + 2 * h[i - 1];
                m[i] = (w1 + w2) / (w1 / d[i - 1] + w2 / d[i]);
            }
        }
        auto endSlope = [&](double h0, double h1, double d0, double d1) {
            double s = ((2 * h0 + h1) * d0 - h0 * d1) / (h0 + h1);
            if (s * d0 <= 0) s = 0;
            else if (d0 * d1 <= 0 && std::fabs(s) > 3 * std::fabs(d0)) s = 3 * d0;
            return s;
        };
        m[0] = endSlope(h[0], h[1], d[0], d[1]);
        m[n - 1] = endSlope(h[n - 2], h[n - 3 < 0 ? 0 : n - 3], d[n - 2], d[n - 3 < 0 ? 0 : n - 3]);
    }
    m_lut.assign(kLut, 0.f);
    int seg = 0;
    for (int i = 0; i < kLut; ++i) {
        const double x = i / double(kLut - 1);
        while (seg < n - 2 && x > m_pts[seg + 1].x()) ++seg;
        const double t = (x - m_pts[seg].x()) / h[seg];
        const double t2 = t * t, t3 = t2 * t;
        const double y = (2 * t3 - 3 * t2 + 1) * m_pts[seg].y() + (t3 - 2 * t2 + t) * h[seg] * m[seg] +
                         (-2 * t3 + 3 * t2) * m_pts[seg + 1].y() + (t3 - t2) * h[seg] * m[seg + 1];
        m_lut[i] = float(std::clamp(y, 0.0, 1.0));
    }
}
QJsonArray Curve::toJson() const {
    QJsonArray a;
    for (auto& p : m_pts) a.append(QJsonArray{p.x(), p.y()});
    return a;
}
Curve Curve::fromJson(const QJsonArray& a) {
    std::vector<QPointF> pts;
    for (auto v : a) {
        auto p = v.toArray();
        if (p.size() == 2) pts.push_back({p[0].toDouble(), p[1].toDouble()});
    }
    Curve c;
    if (pts.size() >= 2) c.setPoints(pts);
    return c;
}
} // namespace wp
