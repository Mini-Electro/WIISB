#include "Fill.h"
#include "Selection.h"
#include <algorithm>
#include <deque>

namespace wp {
namespace {
inline u32 refPx(const QImage& img, int x, int y) { return reinterpret_cast<const u32*>(img.constScanLine(y))[x]; }

void dilate(std::vector<uint8_t>& m, int w, int h, int steps, const std::vector<uint8_t>* blockedBy) {
    // each step grows by 1 px (4-neighbourhood alternating with 8 to approximate a disc)
    std::vector<uint8_t> next;
    for (int s = 0; s < steps; ++s) {
        next = m;
        const bool eight = (s & 1);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const size_t i = size_t(y) * w + x;
                if (m[i]) continue;
                if (blockedBy && (*blockedBy)[i]) continue;
                bool hit = (x > 0 && m[i - 1]) || (x + 1 < w && m[i + 1]) || (y > 0 && m[i - w]) || (y + 1 < h && m[i + w]);
                if (!hit && eight) hit = (x > 0 && y > 0 && m[i - w - 1]) || (x + 1 < w && y > 0 && m[i - w + 1]) ||
                                         (x > 0 && y + 1 < h && m[i + w - 1]) || (x + 1 < w && y + 1 < h && m[i + w + 1]);
                if (hit) next[i] = 1;
            }
        m.swap(next);
    }
}
} // namespace

FillResult computeFill(const QImage& ref0, QPoint seed, const FillOptions& opt, const Surface* selection) {
    FillResult res;
    QImage ref = ref0.format() == QImage::Format_ARGB32_Premultiplied ? ref0 : ref0.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const int w = ref.width(), h = ref.height();
    res.w = w; res.h = h;
    if (unsigned(seed.x()) >= unsigned(w) || unsigned(seed.y()) >= unsigned(h)) return res;
    const u32 sp = refPx(ref, seed.x(), seed.y());
    auto similar = [&](u32 p) {
        return std::max({std::abs(pA(p) - pA(sp)), std::abs(pR(p) - pR(sp)), std::abs(pG(p) - pG(sp)), std::abs(pB(p) - pB(sp))}) <= opt.tolerance;
    };
    // barrier = not similar to the clicked pixel
    std::vector<uint8_t> barrier(size_t(w) * h);
    for (int y = 0; y < h; ++y) {
        const u32* row = reinterpret_cast<const u32*>(ref.constScanLine(y));
        for (int x = 0; x < w; ++x) barrier[size_t(y) * w + x] = !similar(row[x]);
    }
    std::vector<uint8_t> blocked = barrier; // barrier dilated by the gap radius
    const int g = std::clamp(opt.gapClose, 0, 40);
    if (g > 0) dilate(blocked, w, h, g, nullptr);
    QPoint s = seed;
    if (blocked[size_t(s.y()) * w + s.x()]) {
        // clicked within the gap-closing margin of a line: look for the nearest open pixel
        bool found = false;
        for (int r = 1; r <= g + 2 && !found; ++r)
            for (int dy = -r; dy <= r && !found; ++dy)
                for (int dx = -r; dx <= r && !found; ++dx) {
                    const int nx = seed.x() + dx, ny = seed.y() + dy;
                    if (unsigned(nx) < unsigned(w) && unsigned(ny) < unsigned(h) && !blocked[size_t(ny) * w + nx]) { s = QPoint(nx, ny); found = true; }
                }
        if (!found) { blocked = barrier; s = seed; }
        res.seedAdjusted = found;
    }
    std::vector<uint8_t>& region = res.region;
    region.assign(size_t(w) * h, 0);
    if (opt.contiguous) {
        std::vector<int> stack;
        stack.push_back(s.y() * w + s.x());
        region[stack.back()] = 1;
        while (!stack.empty()) {
            const int i = stack.back(); stack.pop_back();
            const int x = i % w, y = i / w;
            auto push = [&](int ni) { if (!region[ni] && !blocked[ni]) { region[ni] = 1; stack.push_back(ni); } };
            if (x > 0) push(i - 1);
            if (x + 1 < w) push(i + 1);
            if (y > 0) push(i - w);
            if (y + 1 < h) push(i + w);
        }
    } else {
        for (size_t i = 0; i < region.size(); ++i) region[i] = !blocked[i];
    }
    if (g > 0) dilate(region, w, h, g, &barrier);             // grow back toward the lines, not across them
    if (opt.expand > 0) dilate(region, w, h, std::clamp(opt.expand, 0, 40), nullptr); // tuck under the line art
    // selection clips the result
    if (selection) {
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const size_t i = size_t(y) * w + x;
                if (region[i] && pA(selection->pixel(x, y)) == 0) region[i] = 0;
            }
    }
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (region[size_t(y) * w + x]) {
                ++res.area;
                x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y);
                if (x == 0 || y == 0 || x == w - 1 || y == h - 1) res.touchesEdge = true;
            }
    if (res.area > 0) res.bounds = QRect(x0, y0, x1 - x0 + 1, y1 - y0 + 1);
    res.risky = res.area > (qint64(w) * h) / 2 || (res.touchesEdge && res.area > (qint64(w) * h) / 3);
    return res;
}

void applyFill(Surface& target, const FillResult& r, u32 rgb, float opacity, bool alphaLock, const Surface* selection) {
    if (!r.valid()) return;
    Surface mask(r.w, r.h, 0);
    for (int y = r.bounds.top(); y <= r.bounds.bottom(); ++y)
        for (int x = r.bounds.left(); x <= r.bounds.right(); ++x)
            if (r.region[size_t(y) * r.w + x]) mask.setPixel(x, y, 0xFFFFFFFFu);
    sel::paintThroughMask(target, mask, rgb, opacity, alphaLock, selection);
}

QImage fillPreview(const FillResult& r, u32 rgb, float opacity) {
    QImage img(r.w, r.h, QImage::Format_ARGB32_Premultiplied);
    img.fill(0);
    const int a = clamp255(int(opacity * 255.f * 0.55f));
    const u32 px = pack(a, mul255(int((rgb >> 16) & 255), a), mul255(int((rgb >> 8) & 255), a), mul255(int(rgb & 255), a));
    for (int y = r.bounds.top(); y <= r.bounds.bottom() && r.valid(); ++y) {
        u32* row = reinterpret_cast<u32*>(img.scanLine(y));
        for (int x = r.bounds.left(); x <= r.bounds.right(); ++x) if (r.region[size_t(y) * r.w + x]) row[x] = px;
    }
    return img;
}
} // namespace wp
