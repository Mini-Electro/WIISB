#include "Surface.h"
#include <cstring>

namespace wp {
Tile* Surface::writableTile(int tx, int ty) {
    const uint64_t key = tileKey(tx, ty);
    auto it = m_tiles.find(key);
    if (it == m_tiles.end()) {
        auto t = std::make_shared<Tile>();
        std::fill(t->px, t->px + kTile * kTile, m_fill);
        auto* raw = t.get();
        m_tiles.emplace(key, std::move(t));
        return raw;
    }
    if (it->second.use_count() > 1) it->second = std::make_shared<Tile>(*it->second);
    return it->second.get();
}
void Surface::trimUniform() {
    for (auto it = m_tiles.begin(); it != m_tiles.end();) {
        const u32* p = it->second->px;
        bool uniform = true;
        for (int i = 0; i < kTile * kTile; ++i) if (p[i] != m_fill) { uniform = false; break; }
        it = uniform ? m_tiles.erase(it) : std::next(it);
    }
}
bool Surface::isBlank() const {
    for (auto& kv : m_tiles) {
        const u32* p = kv.second->px;
        for (int i = 0; i < kTile * kTile; ++i) if (p[i] != m_fill) return false;
    }
    return true;
}
QImage Surface::toImage(const QRect& r0) const {
    const QRect r = r0.intersected(rect());
    QImage img(r.size(), QImage::Format_ARGB32_Premultiplied);
    if (r.isEmpty()) return img;
    for (int y = 0; y < r.height(); ++y) {
        u32* dst = reinterpret_cast<u32*>(img.scanLine(y));
        const int sy = r.top() + y;
        int x = 0;
        while (x < r.width()) {
            const int sx = r.left() + x;
            const int run = std::min(r.width() - x, kTile - (sx & kTileMask));
            const Tile* t = tile(sx >> kTileShift, sy >> kTileShift);
            if (!t) std::fill(dst + x, dst + x + run, m_fill);
            else std::memcpy(dst + x, t->px + (((sy & kTileMask) << kTileShift) | (sx & kTileMask)), size_t(run) * 4);
            x += run;
        }
    }
    return img;
}
QImage Surface::toImage() const { return toImage(rect()); }
void Surface::blit(const QImage& src, int ox, int oy, bool replace) {
    QImage img = src.format() == QImage::Format_ARGB32_Premultiplied ? src : src.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < img.height(); ++y) {
        const int dy = oy + y;
        if (unsigned(dy) >= unsigned(m_h)) continue;
        const u32* s = reinterpret_cast<const u32*>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            const int dx = ox + x;
            if (unsigned(dx) >= unsigned(m_w)) continue;
            const u32 v = s[x];
            if (replace) {
                if (v == 0 && !tile(dx >> kTileShift, dy >> kTileShift) && m_fill == 0) continue;
                setPixel(dx, dy, v);
            } else if (pA(v) != 0) {
                setPixel(dx, dy, over(pixel(dx, dy), v));
            }
        }
    }
}
void Surface::place(const QImage& src, int ox, int oy) {
    const QImage img = src.format() == QImage::Format_ARGB32_Premultiplied ? src : src.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const QRect at = QRect(ox, oy, img.width(), img.height()).intersected(rect());
    if (at.isEmpty()) return;
    for (int ty = at.top() >> kTileShift; ty <= (at.bottom() >> kTileShift); ++ty)
        for (int tx = at.left() >> kTileShift; tx <= (at.right() >> kTileShift); ++tx) {
            const QRect part = at.intersected(QRect(tx * kTile, ty * kTile, kTile, kTile));
            Tile* t = writableTile(tx, ty);
            for (int y = part.top(); y <= part.bottom(); ++y)
                std::memcpy(t->px + ((y & kTileMask) << kTileShift) + (part.left() & kTileMask),
                            reinterpret_cast<const u32*>(img.constScanLine(y - oy)) + (part.left() - ox), size_t(part.width()) * 4);
        }
}
QRect Surface::contentBounds() const {
    int x0 = m_w, y0 = m_h, x1 = -1, y1 = -1;
    for (auto& kv : m_tiles) {
        const int tx = keyX(kv.first), ty = keyY(kv.first);
        const u32* p = kv.second->px;
        const int w = std::min(kTile, m_w - tx * kTile), h = std::min(kTile, m_h - ty * kTile);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (pA(p[(y << kTileShift) | x]) != 0) {
                    x0 = std::min(x0, tx * kTile + x); x1 = std::max(x1, tx * kTile + x);
                    y0 = std::min(y0, ty * kTile + y); y1 = std::max(y1, ty * kTile + y);
                }
    }
    if (x1 < 0) return QRect();
    return QRect(x0, y0, x1 - x0 + 1, y1 - y0 + 1);
}
} // namespace wp
