#pragma once

#include <array>
#include <cstdint>

namespace game {

// The loading picture's sprite vertices, in the order read by 0xB6DD0 / 0xAB670.
struct LoadingVertex {
    float u, v, x, y, z;
    uint32_t color;
};
static_assert(sizeof(LoadingVertex) == 24);

// The title is part of the picture. Put two seams in the black margins so the HUD shader squeezes
// the title like the stars, stretching only black out to the edges. Below the title keep the full quad.
using LoadingTriangles = std::array<LoadingVertex, 24>;
inline LoadingTriangles LoadingPicture(const LoadingVertex& bottom_right) {
    LoadingTriangles vertices;
    auto out = vertices.begin();
    auto vertex = [&](float u, float v) -> LoadingVertex {
        return {u, v, u * bottom_right.x, v * bottom_right.y, bottom_right.z, bottom_right.color};
    };
    auto rect = [&](float left, float top, float right, float bottom) {
        *out++ = vertex(left, top);
        *out++ = vertex(right, top);
        *out++ = vertex(right, bottom);
        *out++ = vertex(left, top);
        *out++ = vertex(right, bottom);
        *out++ = vertex(left, bottom);
    };
    constexpr float margin = 1.0f / 16, split = 1.0f / 6;  // row 85 of 512, between lettering and gold rule
    rect(0, 0, margin, split);
    rect(margin, 0, 1 - margin, split);
    rect(1 - margin, 0, 1, split);
    rect(0, split, 1, 1);
    return vertices;
}

// The 256x256 P8 scope has two faint copies of the horizontal wire in its alpha channel.
// Match the exact pattern across the clear aperture before touching either row. The vertical
// wire, both main rows and the soft rim outside this span stay as authored.
inline void CleanScopeMask(uint8_t* bgra, uint32_t pitch) {
    auto alpha = [&](int x, int y) -> uint8_t& { return bgra[y * pitch + x * 4 + 3]; };
    constexpr int left = 55, right = 200, wire = 129;
    for (int x = left; x <= right; ++x) {
        if (x == wire) {
            if (alpha(x, 124) != 255 || alpha(x, 131) != 255) return;
        } else if (alpha(x, 124) != 6 || alpha(x, 127) != 228 || alpha(x, 128) != 156 || alpha(x, 131) != 2) {
            return;
        }
    }
    for (int x = left; x <= right; ++x)
        if (x != wire) alpha(x, 124) = alpha(x, 131) = 0;
}

}  // namespace game
