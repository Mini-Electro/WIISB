#include "Selection.h"
#include <QPainter>
#include <algorithm>
#include <vector>

namespace wp::sel {
std::shared_ptr<Surface> fromPath(int w, int h, const QPainterPath& path) {
    auto s = std::make_shared<Surface>(w, h, 0);
    QRect r = path.boundingRect().toAlignedRect().adjusted(-1, -1, 1, 1).intersected(QRect(0, 0, w, h));
    if (r.isEmpty()) return s;
    QImage img(r.size(), QImage::Format_ARGB32_Premultiplied);
    img.fill(0);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.translate(-r.topLeft());
    p.fillPath(path, Qt::white);
    p.end();
    s->blit(img, r.x(), r.y(), true);
    s->trimUniform();
    return s;
}
static std::vector<QPoint> unionTiles(const Surface* a, const Surface* b) {
    std::vector<uint64_t> keys;
    if (a) for (auto& kv : a->tiles()) keys.push_back(kv.first);
    if (b) for (auto& kv : b->tiles()) keys.push_back(kv.first);
    std::sort(keys.begin(), keys.end());
    keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
    std::vector<QPoint> out;
    for (auto k : keys) out.push_back(QPoint(keyX(k), keyY(k)));
    return out;
}
std::shared_ptr<Surface> combine(const Surface* base, const Surface& shape, Op op, int w, int h) {
    auto out = std::make_shared<Surface>(w, h, 0);
    if (op == Op::Replace || !base) {
        if (!base && (op == Op::Subtract || op == Op::Intersect)) {
            if (op == Op::Intersect) *out = shape;
            // subtract from "everything" => invert of shape
            else return invert(&shape, w, h);
            return out;
        }
        *out = shape;
        return out;
    }
    for (const QPoint& t : unionTiles(base, &shape)) {
        const Tile* a = base->tile(t.x(), t.y());
        const Tile* b = shape.tile(t.x(), t.y());
        Tile* o = out->writableTile(t.x(), t.y());
        for (int i = 0; i < kTile * kTile; ++i) {
            const int av = a ? pA(a->px[i]) : pA(base->fill());
            const int bv = b ? pA(b->px[i]) : pA(shape.fill());
            int v = 0;
            switch (op) {
            case Op::Add: v = av + bv - mul255(av, bv); break;
            case Op::Subtract: v = av - mul255(av, bv); break;
            case Op::Intersect: v = mul255(av, bv); break;
            default: v = bv; break;
            }
            o->px[i] = pack(v, v, v, v);
        }
    }
    out->trimUniform();
    return out;
}
std::shared_ptr<Surface> invert(const Surface* s, int w, int h) {
    auto out = std::make_shared<Surface>(w, h, 0);
    if (!s) return out;
    *out = Surface(w, h, 0xFFFFFFFFu);
    for (auto& kv : s->tiles()) {
        Tile* o = out->writableTile(keyX(kv.first), keyY(kv.first));
        for (int i = 0; i < kTile * kTile; ++i) { const int v = 255 - pA(kv.second->px[i]); o->px[i] = pack(v, v, v, v); }
    }
    out->trimUniform();
    return out;
}
std::shared_ptr<Surface> feather(const Surface& s, double radius) {
    const int w = s.width(), h = s.height();
    QRect b = bounds(s);
    if (b.isEmpty() || radius < 0.5) return std::make_shared<Surface>(s);
    const int r = int(std::ceil(radius));
    b = b.adjusted(-r * 2, -r * 2, r * 2, r * 2).intersected(QRect(0, 0, w, h));
    const int bw = b.width(), bh = b.height();
    std::vector<float> a(size_t(bw) * bh), t(size_t(bw) * bh);
    for (int y = 0; y < bh; ++y) for (int x = 0; x < bw; ++x) a[size_t(y) * bw + x] = pA(s.pixel(b.x() + x, b.y() + y));
    auto blur = [&](std::vector<float>& src, std::vector<float>& dst, bool horiz) {
        const int n = horiz ? bw : bh, m = horiz ? bh : bw;
        for (int j = 0; j < m; ++j) {
            double sum = 0;
            auto at = [&](int i) { i = std::clamp(i, 0, n - 1); return src[horiz ? size_t(j) * bw + i : size_t(i) * bw + j]; };
            for (int i = -r; i <= r; ++i) sum += at(i);
            for (int i = 0; i < n; ++i) {
                dst[horiz ? size_t(j) * bw + i : size_t(i) * bw + j] = float(sum / (2 * r + 1));
                sum += at(i + r + 1) - at(i - r);
            }
        }
    };
    for (int pass = 0; pass < 3; ++pass) { blur(a, t, true); blur(t, a, false); }
    auto out = std::make_shared<Surface>(w, h, 0);
    for (int y = 0; y < bh; ++y)
        for (int x = 0; x < bw; ++x) {
            const int v = clamp255(int(a[size_t(y) * bw + x] + 0.5f));
            if (v) out->setPixel(b.x() + x, b.y() + y, pack(v, v, v, v));
        }
    return out;
}
std::shared_ptr<Surface> fromColourRange(const QImage& ref, int sx, int sy, int tol, bool contiguous) {
    const int w = ref.width(), h = ref.height();
    auto out = std::make_shared<Surface>(w, h, 0);
    if (unsigned(sx) >= unsigned(w) || unsigned(sy) >= unsigned(h)) return out;
    const u32 seed = reinterpret_cast<const u32*>(ref.constScanLine(sy))[sx];
    auto similar = [&](u32 p) {
        return std::max({std::abs(pA(p) - pA(seed)), std::abs(pR(p) - pR(seed)), std::abs(pG(p) - pG(seed)), std::abs(pB(p) - pB(seed))}) <= tol;
    };
    std::vector<uint8_t> mark(size_t(w) * h, 0);
    if (!contiguous) {
        for (int y = 0; y < h; ++y) {
            const u32* row = reinterpret_cast<const u32*>(ref.constScanLine(y));
            for (int x = 0; x < w; ++x) mark[size_t(y) * w + x] = similar(row[x]);
        }
    } else {
        std::vector<QPoint> st{QPoint(sx, sy)};
        mark[size_t(sy) * w + sx] = 2;
        while (!st.empty()) {
            QPoint p = st.back(); st.pop_back();
            static const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
            for (int k = 0; k < 4; ++k) {
                const int nx = p.x() + dx[k], ny = p.y() + dy[k];
                if (unsigned(nx) >= unsigned(w) || unsigned(ny) >= unsigned(h) || mark[size_t(ny) * w + nx]) continue;
                if (similar(reinterpret_cast<const u32*>(ref.constScanLine(ny))[nx])) { mark[size_t(ny) * w + nx] = 2; st.push_back(QPoint(nx, ny)); }
                else mark[size_t(ny) * w + nx] = 1;
            }
        }
        for (auto& m : mark) m = m == 2;
    }
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) if (mark[size_t(y) * w + x]) out->setPixel(x, y, 0xFFFFFFFFu);
    return out;
}
QRect bounds(const Surface& s) { return s.contentBounds(); }

void paintThroughMask(Surface& target, const Surface& mask, u32 rgb, float opacity, bool alphaLock, const Surface* selection) {
    const int op = clamp255(int(opacity * 255.f + 0.5f));
    const int cr = int((rgb >> 16) & 255), cg = int((rgb >> 8) & 255), cb = int(rgb & 255);
    for (auto& kv : mask.tiles()) {
        const int tx = keyX(kv.first), ty = keyY(kv.first);
        const Tile* selT = selection ? selection->tile(tx, ty) : nullptr;
        if (selection && !selT && pA(selection->fill()) == 0) continue;
        Tile* d = target.writableTile(tx, ty);
        for (int i = 0; i < kTile * kTile; ++i) {
            int m = pA(kv.second->px[i]);
            if (!m) continue;
            if (selection) m = mul255(m, selT ? pA(selT->px[i]) : pA(selection->fill()));
            const int a = mul255(m, op);
            if (!a) continue;
            if (alphaLock) {
                const u32 q = d->px[i];
                const int da = pA(q);
                if (!da) continue;
                const int ia = 255 - a;
                d->px[i] = pack(da, std::min(mul255(mul255(cr, a), da) + mul255(pR(q), ia), da),
                                std::min(mul255(mul255(cg, a), da) + mul255(pG(q), ia), da),
                                std::min(mul255(mul255(cb, a), da) + mul255(pB(q), ia), da));
            } else {
                d->px[i] = over(d->px[i], pack(a, mul255(cr, a), mul255(cg, a), mul255(cb, a)));
            }
        }
    }
}
} // namespace wp::sel
