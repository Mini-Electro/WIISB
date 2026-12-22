#include "ShapeFit.h"
#include <algorithm>
#include <cmath>

namespace wp {
namespace {
constexpr double kPi = 3.14159265358979323846;
double dist(QPointF a, QPointF b) { return std::hypot(a.x() - b.x(), a.y() - b.y()); }
std::vector<QPointF> resample(const std::vector<QPointF>& p, int n) {
    std::vector<double> cum{0};
    for (size_t i = 1; i < p.size(); ++i) cum.push_back(cum.back() + dist(p[i], p[i - 1]));
    std::vector<QPointF> out;
    const double L = cum.back();
    if (L < 1e-9) return {p.front()};
    size_t j = 1;
    for (int i = 0; i < n; ++i) {
        const double t = L * i / (n - 1);
        while (j < cum.size() - 1 && cum[j] < t) ++j;
        const double seg = cum[j] - cum[j - 1];
        const double f = seg > 1e-9 ? (t - cum[j - 1]) / seg : 0;
        out.push_back(p[j - 1] + (p[j] - p[j - 1]) * f);
    }
    return out;
}
} // namespace

ShapeFit fitShape(const std::vector<QPointF>& raw) {
    ShapeFit best;
    if (raw.size() < 4) return best;
    std::vector<QPointF> p = resample(raw, 96);
    if (p.size() < 8) return best;
    double L = 0;
    for (size_t i = 1; i < p.size(); ++i) L += dist(p[i], p[i - 1]);
    if (L < 24) return best;
    const bool closed = dist(p.front(), p.back()) < 0.22 * L;
    // ---- line (total least squares)
    {
        QPointF c(0, 0);
        for (auto& q : p) c += q;
        c /= double(p.size());
        double sxx = 0, syy = 0, sxy = 0;
        for (auto& q : p) { const double dx = q.x() - c.x(), dy = q.y() - c.y(); sxx += dx * dx; syy += dy * dy; sxy += dx * dy; }
        const double th = 0.5 * std::atan2(2 * sxy, sxx - syy);
        const QPointF dir(std::cos(th), std::sin(th)), nrm(-dir.y(), dir.x());
        double err = 0, tmin = 1e18, tmax = -1e18;
        for (auto& q : p) {
            const QPointF d = q - c;
            err += std::fabs(d.x() * nrm.x() + d.y() * nrm.y());
            const double t = d.x() * dir.x() + d.y() * dir.y();
            tmin = std::min(tmin, t); tmax = std::max(tmax, t);
        }
        err /= p.size();
        const double span = tmax - tmin;
        if (!closed && span > 0.6 * L) {
            ShapeFit f; f.type = ShapeFit::Line; f.error = err / span * 4.0;
            // order the endpoints by the original drawing direction
            QPointF e0 = c + dir * tmin, e1 = c + dir * tmax;
            if (QPointF::dotProduct(p.back() - p.front(), e1 - e0) < 0) std::swap(e0, e1);
            f.a = e0; f.b = e1;
            if (f.error < 0.12) best = f;
        }
    }
    // ---- closed shapes: ellipse and rectangle
    if (closed) {
        QPointF c(0, 0);
        for (auto& q : p) c += q;
        c /= double(p.size());
        double sxx = 0, syy = 0, sxy = 0;
        for (auto& q : p) { const double dx = q.x() - c.x(), dy = q.y() - c.y(); sxx += dx * dx; syy += dy * dy; sxy += dx * dy; }
        const double th = 0.5 * std::atan2(2 * sxy, sxx - syy);
        const double ct = std::cos(th), st = std::sin(th);
        double umin = 1e18, umax = -1e18, vmin = 1e18, vmax = -1e18;
        for (auto& q : p) {
            const double u = (q.x() - c.x()) * ct + (q.y() - c.y()) * st, v = -(q.x() - c.x()) * st + (q.y() - c.y()) * ct;
            umin = std::min(umin, u); umax = std::max(umax, u); vmin = std::min(vmin, v); vmax = std::max(vmax, v);
        }
        ShapeFit e;
        e.type = ShapeFit::Ellipse;
        const double uc = (umin + umax) / 2, vc = (vmin + vmax) / 2;
        e.center = QPointF(c.x() + uc * ct - vc * st, c.y() + uc * st + vc * ct);
        e.rx = std::max(1.0, (umax - umin) / 2); e.ry = std::max(1.0, (vmax - vmin) / 2); e.rot = th;
        double err = 0;
        for (auto& q : p) {
            const double u = (q.x() - c.x()) * ct + (q.y() - c.y()) * st - uc, v = -(q.x() - c.x()) * st + (q.y() - c.y()) * ct - vc;
            err += std::fabs(std::hypot(u / e.rx, v / e.ry) - 1.0);
        }
        e.error = err / p.size();
        // rectangle: minimum-area oriented box
        ShapeFit r; r.type = ShapeFit::Rectangle;
        double bestArea = 1e30;
        for (int d = 0; d < 90; ++d) {
            const double a = d * kPi / 180, ca = std::cos(a), sa = std::sin(a);
            double u0 = 1e18, u1 = -1e18, v0 = 1e18, v1 = -1e18;
            for (auto& q : p) {
                const double u = q.x() * ca + q.y() * sa, v = -q.x() * sa + q.y() * ca;
                u0 = std::min(u0, u); u1 = std::max(u1, u); v0 = std::min(v0, v); v1 = std::max(v1, v);
            }
            const double area = (u1 - u0) * (v1 - v0);
            if (area < bestArea) {
                bestArea = area; r.rot = a; r.rx = (u1 - u0) / 2; r.ry = (v1 - v0) / 2;
                const double uc2 = (u0 + u1) / 2, vc2 = (v0 + v1) / 2;
                r.center = QPointF(uc2 * ca - vc2 * sa, uc2 * sa + vc2 * ca);
            }
        }
        r.rx = std::max(1.0, r.rx); r.ry = std::max(1.0, r.ry);
        double rerr = 0;
        {
            const double ca = std::cos(r.rot), sa = std::sin(r.rot);
            for (auto& q : p) {
                const double u = (q.x() - r.center.x()) * ca + (q.y() - r.center.y()) * sa;
                const double v = -(q.x() - r.center.x()) * sa + (q.y() - r.center.y()) * ca;
                const double du = r.rx - std::fabs(u), dv = r.ry - std::fabs(v);
                rerr += std::min(std::fabs(du), std::fabs(dv)) / std::min(r.rx, r.ry);
            }
        }
        r.error = rerr / p.size();
        ShapeFit pick = e.error <= r.error * 1.25 ? e : r;
        if (pick.type == ShapeFit::Rectangle && e.error < 0.06 && r.error > 0.045) pick = e;
        if (pick.error < 0.11) best = pick;
    } else if (best.type == ShapeFit::None) {
        // ---- arc: algebraic circle fit (Kasa)
        double sx = 0, sy = 0, sxx = 0, syy = 0, sxy = 0, sxz = 0, syz = 0, sz = 0;
        const double n = double(p.size());
        for (auto& q : p) {
            const double x = q.x(), y = q.y(), z = x * x + y * y;
            sx += x; sy += y; sxx += x * x; syy += y * y; sxy += x * y; sxz += x * z; syz += y * z; sz += z;
        }
        const double a11 = sxx - sx * sx / n, a12 = sxy - sx * sy / n, a22 = syy - sy * sy / n;
        const double b1 = 0.5 * (sxz - sx * sz / n), b2 = 0.5 * (syz - sy * sz / n);
        const double det = a11 * a22 - a12 * a12;
        if (std::fabs(det) > 1e-9) {
            const double cx = (b1 * a22 - b2 * a12) / det + sx / n * 0 + 0;
            const double cy = (a11 * b2 - a12 * b1) / det;
            QPointF c(cx, cy);
            double R = 0;
            for (auto& q : p) R += dist(q, c);
            R /= n;
            double err = 0;
            for (auto& q : p) err += std::fabs(dist(q, c) - R);
            err /= n * R;
            if (R > 8 && R < 4000 && err < 0.035) {
                ShapeFit f; f.type = ShapeFit::Arc; f.center = c; f.rx = f.ry = R; f.error = err * 3;
                double a0 = std::atan2(p.front().y() - c.y(), p.front().x() - c.x());
                double sweep = 0, prev = a0;
                for (auto& q : p) {
                    double a = std::atan2(q.y() - c.y(), q.x() - c.x());
                    double d = a - prev;
                    while (d > kPi) d -= 2 * kPi;
                    while (d < -kPi) d += 2 * kPi;
                    sweep += d; prev = a;
                }
                if (std::fabs(sweep) > 0.35 && std::fabs(sweep) < 2 * kPi * 0.97) {
                    f.a0 = a0; f.a1 = a0 + sweep;
                    best = f;
                }
            }
        }
    }
    return best;
}

ShapeFit constrainShape(ShapeFit s) {
    switch (s.type) {
    case ShapeFit::Line: {
        const QPointF d = s.b - s.a;
        const double len = std::hypot(d.x(), d.y());
        double ang = std::atan2(d.y(), d.x());
        const double step = kPi / 12;
        ang = std::round(ang / step) * step;
        s.b = s.a + QPointF(std::cos(ang), std::sin(ang)) * len;
        break;
    }
    case ShapeFit::Ellipse: { const double r = (s.rx + s.ry) / 2; s.rx = s.ry = r; break; }
    case ShapeFit::Rectangle: { const double r = (s.rx + s.ry) / 2; s.rx = s.ry = r; s.rot = std::round(s.rot / (kPi / 2)) * (kPi / 2); break; }
    default: break;
    }
    return s;
}

std::vector<QPointF> shapeOutline(const ShapeFit& s, double step) {
    std::vector<QPointF> out;
    auto addLine = [&](QPointF a, QPointF b) {
        const double L = dist(a, b);
        const int n = std::max(1, int(std::ceil(L / step)));
        for (int i = (out.empty() ? 0 : 1); i <= n; ++i) out.push_back(a + (b - a) * (double(i) / n));
    };
    switch (s.type) {
    case ShapeFit::Line: addLine(s.a, s.b); break;
    case ShapeFit::Arc: {
        const double sweep = s.a1 - s.a0;
        const int n = std::max(8, int(std::ceil(std::fabs(sweep) * s.rx / step)));
        for (int i = 0; i <= n; ++i) {
            const double a = s.a0 + sweep * i / n;
            out.push_back(s.center + QPointF(std::cos(a), std::sin(a)) * s.rx);
        }
        break;
    }
    case ShapeFit::Ellipse: {
        const double circ = kPi * (3 * (s.rx + s.ry) - std::sqrt((3 * s.rx + s.ry) * (s.rx + 3 * s.ry)));
        const int n = std::max(24, int(std::ceil(circ / step)));
        const double ct = std::cos(s.rot), st = std::sin(s.rot);
        for (int i = 0; i <= n; ++i) {
            const double a = 2 * kPi * i / n;
            const double u = std::cos(a) * s.rx, v = std::sin(a) * s.ry;
            out.push_back(s.center + QPointF(u * ct - v * st, u * st + v * ct));
        }
        break;
    }
    case ShapeFit::Rectangle: {
        const double ct = std::cos(s.rot), st = std::sin(s.rot);
        auto P = [&](double u, double v) { return s.center + QPointF(u * ct - v * st, u * st + v * ct); };
        QPointF c[5] = {P(-s.rx, -s.ry), P(s.rx, -s.ry), P(s.rx, s.ry), P(-s.rx, s.ry), P(-s.rx, -s.ry)};
        for (int i = 0; i < 4; ++i) addLine(c[i], c[i + 1]);
        break;
    }
    default: break;
    }
    return out;
}
} // namespace wp
