// Pixel helpers. All pixel data in WIISB Paint is premultiplied ARGB32 (0xAARRGGBB),
// identical to QImage::Format_ARGB32_Premultiplied on little-endian machines.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace wp {
using u8 = uint8_t;
using u32 = uint32_t;

inline constexpr u32 pack(int a, int r, int g, int b) { return (u32(a) << 24) | (u32(r) << 16) | (u32(g) << 8) | u32(b); }
inline constexpr int pA(u32 p) { return int(p >> 24); }
inline constexpr int pR(u32 p) { return int((p >> 16) & 255); }
inline constexpr int pG(u32 p) { return int((p >> 8) & 255); }
inline constexpr int pB(u32 p) { return int(p & 255); }
inline int mul255(int a, int b) { int t = a * b + 128; return (t + (t >> 8)) >> 8; }
inline int clamp255(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }

// premultiplied source over premultiplied destination
inline u32 over(u32 dst, u32 src) {
    const int sa = pA(src);
    if (sa == 255) return src;
    if (sa == 0) return dst;
    const int ia = 255 - sa;
    return pack(sa + mul255(pA(dst), ia), pR(src) + mul255(pR(dst), ia), pG(src) + mul255(pG(dst), ia), pB(src) + mul255(pB(dst), ia));
}
// scale all channels of a premultiplied pixel
inline u32 scale(u32 p, int k /*0..255*/) {
    if (k >= 255) return p;
    if (k <= 0) return 0;
    return pack(mul255(pA(p), k), mul255(pR(p), k), mul255(pG(p), k), mul255(pB(p), k));
}
inline u32 premultiply(int a, int r, int g, int b) { return pack(a, mul255(r, a), mul255(g, a), mul255(b, a)); }

enum class Blend : u8 { Normal = 0, Multiply, Screen, Overlay, Add };
inline const char* blendName(Blend b) {
    switch (b) {
    case Blend::Multiply: return "Multiply";
    case Blend::Screen: return "Screen";
    case Blend::Overlay: return "Overlay";
    case Blend::Add: return "Add";
    default: return "Normal";
    }
}
inline float blendChannel(Blend m, float cb, float cs) {
    switch (m) {
    case Blend::Multiply: return cb * cs;
    case Blend::Screen: return cb + cs - cb * cs;
    case Blend::Overlay: return cb <= 0.5f ? 2.f * cb * cs : 1.f - 2.f * (1.f - cb) * (1.f - cs);
    case Blend::Add: return std::min(1.f, cb + cs);
    default: return cs;
    }
}
// Composite premultiplied src (already scaled by opacity) onto premultiplied dst with blend mode m.
inline u32 blendPixel(u32 dst, u32 src, Blend m) {
    if (m == Blend::Normal) return over(dst, src);
    const int sa8 = pA(src);
    if (sa8 == 0) return dst;
    const int da8 = pA(dst);
    if (da8 == 0) return src;
    const float sa = sa8 / 255.f, da = da8 / 255.f;
    const float inv_s = 1.f / sa, inv_d = 1.f / da;
    const float sc[3] = {pR(src) / 255.f * inv_s, pG(src) / 255.f * inv_s, pB(src) / 255.f * inv_s};
    const float dc[3] = {pR(dst) / 255.f * inv_d, pG(dst) / 255.f * inv_d, pB(dst) / 255.f * inv_d};
    const float ra = sa + da * (1.f - sa);
    int out[3];
    for (int i = 0; i < 3; ++i) {
        const float b = blendChannel(m, dc[i], sc[i]);
        const float c = sa * (1.f - da) * sc[i] + sa * da * b + (1.f - sa) * da * dc[i];
        out[i] = clamp255(int(c * 255.f + 0.5f));
    }
    const int oa = clamp255(int(ra * 255.f + 0.5f));
    return pack(oa, std::min(out[0], oa), std::min(out[1], oa), std::min(out[2], oa));
}
// Clip src onto base: result keeps base alpha; src (premultiplied, opacity-scaled) is restricted to base coverage.
inline u32 blendClipped(u32 base, u32 src, Blend m) {
    const int ba8 = pA(base), sa8 = pA(src);
    if (ba8 == 0 || sa8 == 0) return base;
    const float ba = ba8 / 255.f, sa = sa8 / 255.f;
    const float ib = 1.f / ba, is = 1.f / sa;
    int out[3];
    const float bc[3] = {pR(base) / 255.f * ib, pG(base) / 255.f * ib, pB(base) / 255.f * ib};
    const float sc[3] = {pR(src) / 255.f * is, pG(src) / 255.f * is, pB(src) / 255.f * is};
    for (int i = 0; i < 3; ++i) {
        const float b = blendChannel(m, bc[i], sc[i]);
        const float mix = (1.f - sa) * bc[i] + sa * b;
        out[i] = clamp255(int(mix * ba * 255.f + 0.5f));
    }
    return pack(ba8, std::min(out[0], ba8), std::min(out[1], ba8), std::min(out[2], ba8));
}
inline float luminance(int r, int g, int b) { return (0.2126f * r + 0.7152f * g + 0.0722f * b) / 255.f; }
} // namespace wp
