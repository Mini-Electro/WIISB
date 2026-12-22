#include "Texture.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace wp {
namespace {
constexpr int N = 256;
struct PaperTable {
    std::vector<float> t;
    PaperTable() : t(N * N) {
        // multi-octave tileable value noise
        auto lattice = [](int ix, int iy, int period, uint32_t seed) {
            ix = ((ix % period) + period) % period;
            iy = ((iy % period) + period) % period;
            return hashf(uint32_t(ix) * 73856093u ^ uint32_t(iy) * 19349663u ^ seed);
        };
        auto smooth = [](float f) { return f * f * (3 - 2 * f); };
        const int periods[4] = {16, 32, 64, 128};
        const float amp[4] = {0.22f, 0.3f, 0.3f, 0.18f};
        std::vector<float> acc(N * N, 0.f);
        for (int o = 0; o < 4; ++o) {
            const int per = periods[o];
            const float cell = float(N) / per;
            for (int y = 0; y < N; ++y)
                for (int x = 0; x < N; ++x) {
                    const float fx = x / cell, fy = y / cell;
                    const int ix = int(fx), iy = int(fy);
                    const float tx = smooth(fx - ix), ty = smooth(fy - iy);
                    const uint32_t seed = 1000u * (o + 1);
                    const float a = lattice(ix, iy, per, seed), b = lattice(ix + 1, iy, per, seed);
                    const float c = lattice(ix, iy + 1, per, seed), d = lattice(ix + 1, iy + 1, per, seed);
                    acc[y * N + x] += amp[o] * ((a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty);
                }
        }
        // normalise to full 0..1 range so thresholds behave predictably
        float lo = 1e9f, hi = -1e9f;
        for (float v : acc) { lo = std::min(lo, v); hi = std::max(hi, v); }
        for (int i = 0; i < N * N; ++i) t[i] = (acc[i] - lo) / (hi - lo);
    }
};
const PaperTable& paper() { static PaperTable p; return p; }
float vnoise1(float x, uint32_t seed) {
    const int i = int(std::floor(x));
    const float f = x - i, s = f * f * (3 - 2 * f);
    const float a = hashf(uint32_t(i) * 2654435761u ^ seed), b = hashf(uint32_t(i + 1) * 2654435761u ^ seed);
    return a + (b - a) * s;
}
} // namespace

float paperGrain(float x, float y) {
    const auto& t = paper().t;
    float fx = x - std::floor(x / N) * N, fy = y - std::floor(y / N) * N;
    int x0 = int(fx), y0 = int(fy);
    const float tx = fx - x0, ty = fy - y0;
    const int x1 = (x0 + 1) & (N - 1), y1 = (y0 + 1) & (N - 1);
    x0 &= (N - 1); y0 &= (N - 1);
    const float a = t[y0 * N + x0], b = t[y0 * N + x1], c = t[y1 * N + x0], d = t[y1 * N + x1];
    return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
}
float bristleGrain(float v, float u, float scale) {
    const float cell = std::max(0.5f, 2.2f * scale);
    const float n1 = vnoise1(v / cell, 77u);
    const float n2 = vnoise1(v / (cell * 0.43f) + 9.1f, 191u);
    const float along = vnoise1(u / (30.f * std::max(0.3f, scale)) + v * 0.07f, 313u);
    float g = 0.5f + (n1 - 0.5f) * 1.5f + (n2 - 0.5f) * 0.7f + (along - 0.5f) * 0.55f;
    return std::clamp(g, 0.f, 1.f);
}
float canvasWeave(float x, float y) {
    const float a = 0.5f + 0.5f * std::sin(x * 1.9f), b = 0.5f + 0.5f * std::sin(y * 1.9f);
    return std::clamp(0.35f + 0.4f * a * b + 0.25f * paperGrain(x * 0.7f, y * 0.7f), 0.f, 1.f);
}
} // namespace wp
