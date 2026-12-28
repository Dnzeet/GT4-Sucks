// The pictures of the Realistic exhaust flame: a short, ragged blue puff with a pink-white core, made here (no game data).
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace gt4r::race::puff {

constexpr int kSize = 128;
constexpr int kFrames = 6; // ignition, two of the full puff, breaking up, wisps, the last trace

inline float hash(int x, int y, int seed) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + uint32_t(seed) * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float((h ^ (h >> 16)) & 0xFFFF) / 65535.0f;
}

inline float noise(float x, float y, int seed) {
    const int ix = int(std::floor(x)), iy = int(std::floor(y));
    float fx = x - float(ix), fy = y - float(iy);
    fx = fx * fx * (3 - 2 * fx), fy = fy * fy * (3 - 2 * fy);
    const float a = hash(ix, iy, seed), b = hash(ix + 1, iy, seed), c = hash(ix, iy + 1, seed), d = hash(ix + 1, iy + 1, seed);
    return a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy;
}

inline float fbm(float x, float y, int seed) {
    return 0.55f * noise(x, y, seed) + 0.30f * noise(x * 2.1f, y * 2.1f, seed + 1) + 0.15f * noise(x * 4.3f, y * 4.3f, seed + 2);
}

inline float step01(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

// RGBA8, kSize x kSize. Side view: u runs away from the pipe's mouth (at u = 0). End view: round, seen along the pipe.
inline std::vector<uint8_t> picture(int frame, int seed, bool end_view) {
    //                                     reach  half-width  ragged  core   strength
    static const float kShape[kFrames][5] = {{0.38f, 0.20f, 0.35f, 1.00f, 1.00f}, {0.80f, 0.40f, 0.80f, 0.95f, 1.00f},
                                             {0.95f, 0.47f, 1.10f, 0.60f, 0.95f}, {1.00f, 0.48f, 1.50f, 0.30f, 0.75f},
                                             {1.00f, 0.46f, 1.90f, 0.10f, 0.50f}, {1.00f, 0.42f, 2.30f, 0.00f, 0.28f}};
    const float* k = kShape[frame];
    std::vector<uint8_t> out(size_t(kSize) * kSize * 4);
    for (int j = 0; j < kSize; ++j)
        for (int i = 0; i < kSize; ++i) {
            const float u = (float(i) + 0.5f) / kSize, v = (float(j) + 0.5f) / kSize - 0.5f;
            const float n = fbm(u * 6.0f - float(frame) * 0.9f, v * 6.0f, seed), m = fbm(u * 11.0f, v * 11.0f - float(frame), seed + 7);
            float r, core_r;
            if (end_view) {
                const float du = u - 0.5f;
                r = std::sqrt(du * du + v * v) / (k[1] + 0.001f);
                core_r = r / 0.45f;
            } else {
                // The puff's middle leaves the mouth as it grows; narrow at the pipe.
                const float mid = k[0] * 0.52f, long_r = k[0] * 0.50f;
                const float wide = k[1] * (0.35f + 0.65f * step01(0.0f, mid, u));
                const float du = (u - mid) / long_r, dv = v / (wide + 0.001f);
                r = std::sqrt(du * du + dv * dv);
                const float cu = (u - k[0] * 0.32f) / (k[0] * 0.26f), cv = v / (k[1] * 0.40f + 0.001f);
                core_r = std::sqrt(cu * cu + cv * cv);
            }
            float a = 1.0f - step01(0.35f, 1.0f, r + (n - 0.5f) * k[2] * 1.4f);
            a *= std::clamp(1.0f - k[2] * 0.45f + m * k[2] * 0.9f, 0.0f, 1.0f) * k[4];
            // Nothing may reach the picture's edge (the quad would show).
            a *= 1.0f - step01(0.42f, 0.50f, std::fabs(v));
            a *= 1.0f - step01(0.90f, 1.00f, u);
            if (end_view) a *= step01(0.0f, 0.08f, u);
            const float core = k[3] * (1.0f - step01(0.2f, 1.1f, core_r + (m - 0.5f) * 1.2f));
            uint8_t* px = &out[(size_t(j) * kSize + i) * 4];
            px[0] = uint8_t(20.0f + 235.0f * core);
            px[1] = uint8_t(130.0f + 90.0f * core);
            px[2] = uint8_t(255.0f - 20.0f * core);
            px[3] = uint8_t(255.0f * std::clamp(a + core * 0.5f * a, 0.0f, 1.0f));
        }
    return out;
}

} // namespace gt4r::race::puff
