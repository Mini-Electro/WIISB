#include "StrokeEngine.h"
#include "Texture.h"
#include <algorithm>
#include <cmath>

namespace wp {
namespace {
constexpr double kPi = 3.14159265358979323846;
inline double smoothstep(double e0, double e1, double x) {
    const double t = std::clamp((x - e0) / (e1 - e0), 0.0, 1.0);
    return t * t * (3 - 2 * t);
}
inline double lerp(double a, double b, double t) { return a + (b - a) * t; }
inline double selectionAlphaAt(const Surface& s, int x, int y) { return pA(s.pixel(x, y)) / 255.0; }
} // namespace

StrokeEngine::StrokeEngine(const StrokeParams& p, Surface* cov, Surface* smudgeTarget, const Surface* selection, QRect bounds)
    : m_p(p), m_cov(cov), m_smudge(smudgeTarget), m_sel(selection), m_bounds(bounds) {
    m_stab = p.stabilisation >= 0 ? p.stabilisation : p.brush.stabilisation;
}

float StrokeEngine::tablet(float raw) const {
    if (m_p.constantPressure) return m_p.fixedPressure;
    return m_p.tabletCurve.eval(std::clamp(raw, 0.f, 1.f));
}

double StrokeEngine::dabSize(const StrokeParams& p, float pressure, double speedPxMs, double arc) {
    const BrushPreset& b = p.brush;
    double f = 1.0;
    if (b.sizePressure > 0) {
        const double curved = lerp(b.minSize, 1.0, b.sizeCurve.eval(pressure));
        f = lerp(1.0, curved, std::clamp(b.sizePressure, 0.0, 1.0));
    }
    if (b.speedSize != 0) {
        const double s = std::clamp(speedPxMs / 3.0, 0.0, 1.0);
        f *= std::max(0.15, 1.0 + b.speedSize * s);
    }
    double taper = 1.0;
    if (b.taperStart > 0) {
        const double len = std::max(1.0, b.taperStart * p.size);
        taper = lerp(b.taperStartMin, 1.0, smoothstep(0, 1, arc / len));
    }
    return std::max(0.0, p.size * f * taper);
}

void StrokeEngine::begin(const InputSample& s) {
    if (m_started) return;
    m_started = true;
    m_raw.push_back(s);
    const float p = tablet(s.pressure);
    m_fx = s.x; m_fy = s.y; m_dfx = m_dfy = 0; m_fp = p; m_lastT = s.tMs; m_haveFilter = true;
    Knot k{s.x, s.y, p, s.tMs, 0};
    m_knots.push_back(k);
    m_carry = 0;
    m_nextStep = 0;
    m_arc = 0;
    emitDab(s.x, s.y, p, 0, 0);
}

void StrokeEngine::add(const InputSample& s) {
    if (!m_started || m_finished) return;
    m_raw.push_back(s);
    const double dt = std::max(0.5, s.tMs - m_lastT);
    const float praw = tablet(s.pressure);
    double nx = s.x, ny = s.y;
    if (m_stab > 0.0) {
        // One-Euro style adaptive low-pass: steady at low speed, responsive (corner-preserving) at speed.
        const double tauMin = m_stab * 3.0;                     // ms
        const double dx = (s.x - m_fx), dy = (s.y - m_fy);
        const double speedScr = std::hypot(dx, dy) / dt * 1000.0 * m_p.viewScale; // screen px/s
        const double fcMin = 1000.0 / (2 * kPi * tauMin);       // Hz
        const double fc = fcMin + 0.018 * speedScr;
        const double tau = 1000.0 / (2 * kPi * fc);
        const double a = 1.0 / (1.0 + tau / dt);
        nx = m_fx + dx * a;
        ny = m_fy + dy * a;
    }
    // pressure is smoothed separately from position
    double pp = praw;
    if (m_p.brush.pressureSmooth > 0 && !m_p.constantPressure) {
        const double tau = m_p.brush.pressureSmooth * 60.0;
        const double a = 1.0 / (1.0 + tau / dt);
        pp = m_fp + (praw - m_fp) * a;
    }
    const double dist = std::hypot(nx - m_fx, ny - m_fy);
    const double speed = dist / dt;
    m_fx = nx; m_fy = ny; m_fp = pp; m_lastT = s.tMs;
    m_lastKnotSpeed = m_lastKnotSpeed * 0.6 + speed * 0.4;
    Knot k{nx, ny, float(pp), s.tMs, m_lastKnotSpeed};
    pushKnot(k, false);
}

void StrokeEngine::pushKnot(const Knot& k, bool flush) {
    const Knot& last = m_knots.back();
    if (!flush && std::hypot(k.x - last.x, k.y - last.y) < 0.05) {
        m_knots.back().p = k.p; // stationary: follow pressure only
        m_knots.back().t = k.t;
        return;
    }
    m_knots.push_back(k);
    const int n = int(m_knots.size());
    if (n >= 2) {
        // segment (n-2 -> n-1) needs its neighbours: knots n-3 and the new one as p3 is knots[n-1]'s successor.
        // We emit the previous segment (n-3 -> n-2) now that knot n-1 has arrived.
        if (n >= 3) {
            const Knot& p0 = m_knots[std::max(0, n - 4)];
            const Knot& p1 = m_knots[n - 3];
            const Knot& p2 = m_knots[n - 2];
            const Knot& p3 = m_knots[n - 1];
            auto turn = [](const Knot& a, const Knot& b, const Knot& c) {
                const double ux = b.x - a.x, uy = b.y - a.y, vx = c.x - b.x, vy = c.y - b.y;
                const double lu = std::hypot(ux, uy), lv = std::hypot(vx, vy);
                if (lu < 1e-6 || lv < 1e-6) return 1.0;
                return (ux * vx + uy * vy) / (lu * lv);
            };
            const bool c1 = (n - 3 > 0) && turn(m_knots[n - 4], p1, p2) < 0.35;
            const bool c2 = turn(p1, p2, p3) < 0.35;
            emitSegment(p0, p1, p2, p3, c1, c2);
        }
    }
}

void StrokeEngine::emitSegment(const Knot& p0, const Knot& p1, const Knot& p2, const Knot& p3, bool corner1, bool corner2) {
    const double L = std::hypot(p2.x - p1.x, p2.y - p1.y);
    if (L < 1e-6) return;
    auto tangent = [&](const Knot& a, const Knot& b, bool corner, double len, double fx, double fy, double& tx, double& ty) {
        if (corner) { tx = fx; ty = fy; return; }
        const double dx = b.x - a.x, dy = b.y - a.y, l = std::hypot(dx, dy);
        if (l < 1e-9) { tx = fx; ty = fy; return; }
        tx = dx / l * len; ty = dy / l * len;
    };
    double m1x, m1y, m2x, m2y;
    const double cx = p2.x - p1.x, cy = p2.y - p1.y;
    tangent(p0, p2, corner1, L, cx, cy, m1x, m1y);
    tangent(p1, p3, corner2, L, cx, cy, m2x, m2y);
    const int steps = std::clamp(int(std::ceil(L / 1.5)), 2, 48);
    double px = p1.x, py = p1.y;
    float ppr = p1.p;
    double psp = p1.speed;
    for (int i = 1; i <= steps; ++i) {
        const double t = double(i) / steps, t2 = t * t, t3 = t2 * t;
        const double h00 = 2 * t3 - 3 * t2 + 1, h10 = t3 - 2 * t2 + t, h01 = -2 * t3 + 3 * t2, h11 = t3 - t2;
        const double x = h00 * p1.x + h10 * m1x + h01 * p2.x + h11 * m2x;
        const double y = h00 * p1.y + h10 * m1y + h01 * p2.y + h11 * m2y;
        const float pr = float(lerp(p1.p, p2.p, t));
        const double sp = lerp(p1.speed, p2.speed, t);
        const double ang = std::atan2(y - py, x - px);
        walk(px, py, ppr, psp, x, y, pr, sp, ang);
        px = x; py = y; ppr = pr; psp = sp;
    }
}

void StrokeEngine::walk(double x0, double y0, float pr0, double sp0, double x1, double y1, float pr1, double sp1, double angle) {
    const double L = std::hypot(x1 - x0, y1 - y0);
    if (L < 1e-9) return;
    double pos = 0;
    const double minStep = m_p.brush.snapToGrid ? 0.5 : 0.3;
    for (;;) {
        if (m_nextStep <= 0) {
            // first step after a dab: compute from the size at the current position
            const double sz = dabSize(m_p, pr0, sp0, m_arc);
            m_nextStep = std::max(minStep, m_p.brush.spacing * std::max(sz, 1.0));
        }
        const double need = m_nextStep - m_carry;
        if (need > L - pos) { m_carry += L - pos; m_arc += L - pos; break; }
        pos += need;
        m_arc += need;
        m_carry = 0;
        const double t = pos / L;
        emitDab(lerp(x0, x1, t), lerp(y0, y1, t), float(lerp(pr0, pr1, t)), lerp(sp0, sp1, t), angle);
        const Dab& d = m_dabs.back();
        m_nextStep = std::max(minStep, m_p.brush.spacing * std::max<double>(d.size, 1.0));
    }
}

void StrokeEngine::emitDab(double x, double y, float pressure, double speed, double angle) {
    const BrushPreset& b = m_p.brush;
    Dab d{};
    d.x = float(x); d.y = float(y);
    d.pressure = pressure;
    d.size = float(dabSize(m_p, pressure, speed, m_arc));
    if (b.minSize > 0 || b.sizePressure >= 0) d.size = std::max(d.size, 0.6f);
    double a = 1.0;
    a *= lerp(1.0, b.opacityCurve.eval(pressure), std::clamp(b.opacityPressure, 0.0, 1.0));
    a *= lerp(1.0, b.flowCurve.eval(pressure), std::clamp(b.flowPressure, 0.0, 1.0));
    d.alpha = float(std::clamp(b.flow * a, 0.0, 1.0));
    // tip angle: manual angle, optionally relative to the stroke direction
    double ang = (b.angle + m_p.angleOffset) * kPi / 180.0;
    if (b.followDirection) {
        if (!m_haveAngle) { m_lastAngle = angle; m_haveAngle = true; }
        // low-pass the direction so wobble does not spin the tip
        double da = angle - m_lastAngle;
        while (da > kPi) da -= 2 * kPi;
        while (da < -kPi) da += 2 * kPi;
        m_lastAngle += da * 0.35;
        ang += m_lastAngle;
    }
    d.angle = float(ang);
    d.arc = float(m_arc);
    m_dabs.push_back(d);
    if (b.kind == BrushKind::Smudge) smudgeDab(d);
    else stamp(d, 1.0);
}

void StrokeEngine::end() {
    if (!m_started || m_finished) return;
    // catch up the stabiliser lag so the line reaches the pen, without a blob or a long tail
    if (m_stab > 0.0 && !m_raw.empty()) {
        const InputSample last = m_raw.back();
        InputSample s = last;
        for (int i = 0; i < 90; ++i) {
            if (std::hypot(last.x - m_fx, last.y - m_fy) < 0.35) break;
            s.tMs = m_lastT + 8.0;
            // keep catching up using the final raw sample; pressure follows the (usually falling) last value
            add(s);
        }
    }
    // flush: duplicate the last knot so the final segment is emitted
    if (m_knots.size() >= 2) {
        const Knot last = m_knots.back();
        pushKnot(Knot{last.x + 1e-3, last.y, last.p, last.t, last.speed}, true);
        if (m_knots.size() >= 3) {
            const int n = int(m_knots.size());
            emitSegment(m_knots[n - 3], m_knots[n - 2], m_knots[n - 1], m_knots[n - 1], false, true);
        }
    }
    m_finished = true;
    if (m_p.brush.taperEnd > 0 && m_p.brush.kind != BrushKind::Smudge && m_dabs.size() > 1) restampAll();
}

void StrokeEngine::restampAll() {
    if (m_cov) {
        QRect r = m_bounds2;
        m_cov->clearAll(0);
        m_dirty = m_dirty.united(r);
    }
    const double total = m_arc;
    const double len = std::max(1.0, m_p.brush.taperEnd * m_p.size);
    for (const Dab& d : m_dabs) {
        const double rem = total - d.arc;
        const double f = lerp(m_p.brush.taperEndMin, 1.0, smoothstep(0, 1, rem / len));
        stamp(d, f);
    }
}

QRect StrokeEngine::takeDirty() {
    QRect r = m_dirty;
    m_dirty = QRect();
    return r;
}

void StrokeEngine::stamp(const Dab& dab, double endFactor) {
    if (!m_cov) return;
    const BrushPreset& b = m_p.brush;
    double size = dab.size * endFactor;
    if (size < 0.5) size = 0.5;
    double cx = dab.x, cy = dab.y;
    if (b.snapToGrid) {
        size = std::max(1.0, std::round(size));
        if (int(size) % 2) { cx = std::floor(cx) + 0.5; cy = std::floor(cy) + 0.5; }
        else { cx = std::round(cx); cy = std::round(cy); }
    }
    const double rx = size * 0.5, ry = std::max(0.25, rx * std::clamp(b.roundness, 0.04, 1.0));
    const double ca = std::cos(dab.angle), sa = std::sin(dab.angle);
    const double ex = std::sqrt(rx * rx * ca * ca + ry * ry * sa * sa) + 1.5;
    const double ey = std::sqrt(rx * rx * sa * sa + ry * ry * ca * ca) + 1.5;
    QRect box(int(std::floor(cx - ex)), int(std::floor(cy - ey)), int(std::ceil(2 * ex)) + 1, int(std::ceil(2 * ey)) + 1);
    box = box.intersected(m_bounds);
    if (box.isEmpty()) return;
    const double alphaBase = dab.alpha * std::min(1.0, kPi * std::min(rx, ry) * std::min(rx, ry) / std::min(1.0, std::min(rx, ry) + 0.5));
    const double hard = std::clamp(b.hardness, 0.0, 1.0);
    const bool square = b.squareTip;
    const bool aa = b.antialias;
    const double edgeR = std::max(0.5, std::min(rx, ry));
    const int texKind = int(b.texture);
    const double texDepth = b.texDepth;
    const double tex = std::clamp(texDepth * (1.0 - b.texPressure * dab.pressure), 0.0, 1.0);
    const float texScale = float(std::max(0.2, b.texScale));
    const bool useTex = texKind != 0 && texDepth > 0.001;
    const float arc = dab.arc;

    const int tx0 = box.left() >> kTileShift, tx1 = box.right() >> kTileShift;
    const int ty0 = box.top() >> kTileShift, ty1 = box.bottom() >> kTileShift;
    for (int ty = ty0; ty <= ty1; ++ty)
        for (int tx = tx0; tx <= tx1; ++tx) {
            const Tile* selTile = nullptr;
            u32 selFill = 0;
            if (m_sel) {
                selTile = m_sel->tile(tx, ty);
                selFill = m_sel->fill();
                if (!selTile && pA(selFill) == 0) continue;
            }
            const QRect tr = box.intersected(QRect(tx * kTile, ty * kTile, kTile, kTile));
            if (tr.isEmpty()) continue;
            Tile* t = m_cov->writableTile(tx, ty);
            for (int y = tr.top(); y <= tr.bottom(); ++y) {
                u32* row = t->px + ((y & kTileMask) << kTileShift);
                const double dy = y + 0.5 - cy;
                for (int x = tr.left(); x <= tr.right(); ++x) {
                    const double dx = x + 0.5 - cx;
                    const double u = dx * ca + dy * sa, v = -dx * sa + dy * ca;
                    const double ru = u / rx, rv = v / ry;
                    double rr = square ? std::max(std::fabs(ru), std::fabs(rv)) : std::sqrt(ru * ru + rv * rv);
                    if (rr > 1.0 + 1.0 / edgeR) continue;
                    double cov;
                    if (!aa) {
                        if (rr > 1.0) continue;
                        cov = 1.0;
                    } else {
                        cov = std::clamp((1.0 - rr) * edgeR + 0.5, 0.0, 1.0);
                    }
                    if (cov <= 0.0) continue;
                    if (hard < 0.999 && rr > hard) {
                        const double tt = std::clamp((rr - hard) / (1.0 - hard), 0.0, 1.0);
                        cov *= 1.0 - tt * tt * (3 - 2 * tt);
                    }
                    if (useTex) {
                        float g;
                        if (texKind == int(TexKind::Paper)) g = paperGrain(float(x) / texScale, float(y) / texScale);
                        else if (texKind == int(TexKind::Bristle)) g = bristleGrain(float(v), arc + float(u), texScale);
                        else g = canvasWeave(float(x) / texScale, float(y) / texScale);
                        // grain above the threshold passes; lower pressure => higher threshold => more broken
                        cov *= smoothstep(tex * 0.95 - 0.12, tex * 0.95 + 0.12, g);
                    }
                    double a = cov * alphaBase;
                    if (m_sel) {
                        const u32 sp = selTile ? selTile->px[((y & kTileMask) << kTileShift) | (x & kTileMask)] : selFill;
                        a *= pA(sp) / 255.0;
                    }
                    const int a8 = int(a * 255.0 + 0.5);
                    if (a8 <= 0) continue;
                    u32& d = row[x & kTileMask];
                    const int da = pA(d);
                    const int na = da + a8 - mul255(da, a8);
                    d = pack(na, na, na, na);
                }
            }
        }
    m_dirty = m_dirty.united(box);
    m_bounds2 = m_bounds2.united(box);
}

void StrokeEngine::smudgeDab(const Dab& d) {
    if (!m_smudge) return;
    const BrushPreset& b = m_p.brush;
    const double size = std::max(1.0, double(d.size));
    const double r = size * 0.5;
    QRect box(int(std::floor(d.x - r - 1)), int(std::floor(d.y - r - 1)), int(std::ceil(size)) + 3, int(std::ceil(size)) + 3);
    box = box.intersected(m_bounds);
    if (box.isEmpty()) return;
    // sample the colour under the dab (weighted average, premultiplied)
    float sample[4] = {0, 0, 0, 0};
    double wsum = 0;
    const int grid = 7;
    for (int gy = 0; gy < grid; ++gy)
        for (int gx = 0; gx < grid; ++gx) {
            const double ox = ((gx + 0.5) / grid * 2 - 1) * r * 0.7, oy = ((gy + 0.5) / grid * 2 - 1) * r * 0.7;
            const double w = std::max(0.0, 1.0 - std::hypot(ox, oy) / (r * 0.7 + 1e-6));
            const u32 p = m_smudge->pixel(int(std::floor(d.x + ox)), int(std::floor(d.y + oy)));
            sample[0] += float(w * pA(p)); sample[1] += float(w * pR(p)); sample[2] += float(w * pG(p)); sample[3] += float(w * pB(p));
            wsum += w;
        }
    if (wsum > 0) for (float& s : sample) s = float(s / wsum);
    if (!m_carryValid) {
        std::copy(sample, sample + 4, m_carryC);
        m_carryValid = true;
        return; // first dab only picks up colour
    }
    const double strength = std::clamp(b.smudgeStrength, 0.0, 1.0) * std::clamp(double(d.alpha), 0.0, 1.0);
    const double hard = std::clamp(b.hardness, 0.0, 1.0);
    for (int y = box.top(); y <= box.bottom(); ++y)
        for (int x = box.left(); x <= box.right(); ++x) {
            const double dist = std::hypot(x + 0.5 - d.x, y + 0.5 - d.y) / r;
            if (dist >= 1.0) continue;
            double c = (hard >= 0.999 || dist <= hard) ? 1.0 : 1.0 - smoothstep(hard, 1.0, dist);
            c *= strength * 0.45;
            if (m_sel) c *= selectionAlphaAt(*m_sel, x, y);
            if (c <= 0.002) continue;
            const u32 p = m_smudge->pixel(x, y);
            const float k = float(c);
            const int na = clamp255(int(pA(p) + (m_carryC[0] - pA(p)) * k + 0.5f));
            const int nr = clamp255(int(pR(p) + (m_carryC[1] - pR(p)) * k + 0.5f));
            const int ng = clamp255(int(pG(p) + (m_carryC[2] - pG(p)) * k + 0.5f));
            const int nb = clamp255(int(pB(p) + (m_carryC[3] - pB(p)) * k + 0.5f));
            m_smudge->setPixel(x, y, pack(na, std::min(nr, na), std::min(ng, na), std::min(nb, na)));
        }
    const float rate = float(0.04 + 0.5 * (1.0 - std::clamp(b.smudgePickup, 0.0, 1.0)) * 0.35 + 0.25 * b.smudgePickup);
    for (int i = 0; i < 4; ++i) m_carryC[i] += (sample[i] - m_carryC[i]) * rate;
    m_dirty = m_dirty.united(box);
    m_bounds2 = m_bounds2.united(box);
}
} // namespace wp
