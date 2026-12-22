// Procedural, original grain textures used by the pencil, bristle and canvas brushes.
#pragma once
#include <cstdint>

namespace wp {
// Tileable paper grain in 0..1, sampled at (x,y) in grain pixels.
float paperGrain(float x, float y);
// Bristle streaks: v is the position across the tip (px), u the distance along the stroke (px).
float bristleGrain(float v, float u, float scale);
float canvasWeave(float x, float y);
inline uint32_t hash32(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
    return x;
}
inline float hashf(uint32_t x) { return (hash32(x) & 0xFFFFFF) / float(0x1000000); }
} // namespace wp
