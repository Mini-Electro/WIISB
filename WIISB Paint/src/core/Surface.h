// Sparse tiled pixel plane (premultiplied ARGB32). Tiles are shared copy-on-write so that a whole
// document snapshot (used by undo) is just a copy of pointer maps.
#pragma once
#include "Pixel.h"
#include <QImage>
#include <QRect>
#include <memory>
#include <unordered_map>

namespace wp {
constexpr int kTile = 256;
constexpr int kTileShift = 8;
constexpr int kTileMask = 255;
constexpr size_t kTileBytes = size_t(kTile) * kTile * 4;
struct Tile { u32 px[kTile * kTile]; };
using TilePtr = std::shared_ptr<Tile>;
using TileMap = std::unordered_map<uint64_t, TilePtr>;
inline uint64_t tileKey(int tx, int ty) { return (uint64_t(uint32_t(ty)) << 32) | uint32_t(tx); }
inline int keyX(uint64_t k) { return int(uint32_t(k)); }
inline int keyY(uint64_t k) { return int(uint32_t(k >> 32)); }

class Surface {
public:
    Surface() = default;
    Surface(int w, int h, u32 fill = 0) : m_w(w), m_h(h), m_fill(fill) {}
    int width() const { return m_w; }
    int height() const { return m_h; }
    QRect rect() const { return QRect(0, 0, m_w, m_h); }
    u32 fill() const { return m_fill; }
    int tilesX() const { return (m_w + kTile - 1) >> kTileShift; }
    int tilesY() const { return (m_h + kTile - 1) >> kTileShift; }

    u32 pixel(int x, int y) const {
        if (unsigned(x) >= unsigned(m_w) || unsigned(y) >= unsigned(m_h)) return 0;
        auto it = m_tiles.find(tileKey(x >> kTileShift, y >> kTileShift));
        if (it == m_tiles.end()) return m_fill;
        return it->second->px[((y & kTileMask) << kTileShift) | (x & kTileMask)];
    }
    const Tile* tile(int tx, int ty) const {
        auto it = m_tiles.find(tileKey(tx, ty));
        return it == m_tiles.end() ? nullptr : it->second.get();
    }
    Tile* writableTile(int tx, int ty);
    void setPixel(int x, int y, u32 v) {
        if (unsigned(x) >= unsigned(m_w) || unsigned(y) >= unsigned(m_h)) return;
        writableTile(x >> kTileShift, y >> kTileShift)->px[((y & kTileMask) << kTileShift) | (x & kTileMask)] = v;
    }
    void clearAll(u32 fill = 0) { m_tiles.clear(); m_fill = fill; }
    // Remove tiles whose every pixel equals the fill value.
    void trimUniform();
    bool isBlank() const; // true when nothing but fill remains
    QImage toImage() const;
    QImage toImage(const QRect& r) const;
    // Copy image pixels (converted to premultiplied) into the surface at offset. replace=false composites over.
    void blit(const QImage& img, int x, int y, bool replace = true);
    // The same for a fully opaque picture (a video frame), copied a tile at a time.
    void place(const QImage& opaque, int x, int y);
    TileMap& tiles() { return m_tiles; }
    const TileMap& tiles() const { return m_tiles; }
    size_t tileCount() const { return m_tiles.size(); }
    QRect contentBounds() const; // alpha>0 bounds
    QRect tileRect(int tx, int ty) const { return QRect(tx * kTile, ty * kTile, kTile, kTile).intersected(rect()); }

private:
    int m_w = 0, m_h = 0;
    u32 m_fill = 0;
    TileMap m_tiles;
};
} // namespace wp
