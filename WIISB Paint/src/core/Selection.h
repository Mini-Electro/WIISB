// Selections are alpha-only surfaces (255 = fully selected). A null selection means "everything".
#pragma once
#include "Surface.h"
#include <QPainterPath>
#include <memory>

namespace wp::sel {
enum class Op { Replace, Add, Subtract, Intersect };
std::shared_ptr<Surface> fromPath(int w, int h, const QPainterPath& path);
std::shared_ptr<Surface> combine(const Surface* base, const Surface& shape, Op op, int w, int h);
std::shared_ptr<Surface> invert(const Surface* s, int w, int h);
std::shared_ptr<Surface> feather(const Surface& s, double radius);
std::shared_ptr<Surface> fromColourRange(const QImage& ref, int x, int y, int tolerance, bool contiguous);
QRect bounds(const Surface& s);
// Paint a solid colour through a mask into a layer plane (used by Lasso Fill and Fill). alphaLock preserves dst alpha.
void paintThroughMask(Surface& target, const Surface& mask, u32 rgb, float opacity, bool alphaLock, const Surface* selection);
} // namespace wp::sel
