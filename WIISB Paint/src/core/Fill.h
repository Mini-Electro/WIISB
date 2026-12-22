// Reference-aware flood fill with gap closing and expansion under anti-aliased line art.
#pragma once
#include "Surface.h"
#include <QImage>
#include <QPoint>
#include <vector>

namespace wp {
struct FillOptions {
    int tolerance = 32;   // 0..255 colour distance from the clicked reference pixel
    int gapClose = 0;     // px of line-art gap to bridge
    int expand = 2;       // px to grow under the lines
    bool contiguous = true;
};
struct FillResult {
    QRect bounds;                 // bounding rect of region
    std::vector<uint8_t> region;  // w*h flags (1 = fill) in document coordinates
    int w = 0, h = 0;
    qint64 area = 0;
    bool touchesEdge = false;
    bool risky = false;           // large or leaking region: show a preview before committing
    bool seedAdjusted = false;
    bool valid() const { return area > 0; }
};
FillResult computeFill(const QImage& ref, QPoint seed, const FillOptions& opt, const Surface* selection);
// Write the region into the target plane. alphaLock keeps the existing alpha.
void applyFill(Surface& target, const FillResult& r, u32 rgb, float opacity, bool alphaLock, const Surface* selection);
QImage fillPreview(const FillResult& r, u32 rgb, float opacity);
} // namespace wp
