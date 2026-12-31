// tools\dev.bat clang++ -std=c++20 -Isrc tests/hud_art_test.cpp -o re/hud_art_test.exe
#include "common/hud_art.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>

static void Loading() {
    auto mesh = game::LoadingPicture({1, 1, 640, 480, 1, 0xff808080});
    for (auto v : mesh) {
        assert(v.x == v.u * 640 && v.y == v.v * 480);
        assert(v.z == 1 && v.color == 0xff808080);
    }
    // Midnight Raid (load1_3) occupies columns 194..827. The illustration starts below row 97.
    constexpr float left = 194.f / 1024, right = 828.f / 1024;
    assert(mesh[6].u < left && mesh[7].u > right);
    assert(mesh[8].v > 75.f / 512 && mesh[8].v < 97.f / 512);
    for (float aspect : {4.f / 3, 16.f / 10, 16.f / 9, 21.f / 9, 32.f / 9}) {
        float widen = aspect / (4.f / 3);
        auto squeeze = [&](float x) { return 320 + (x - 320) / widen; };
        auto shown = [&](float x) { return x <= .5f || x >= 638.5f ? x : squeeze(x); };
        auto title = [&](float u) {
            float t = (u - mesh[6].u) / (mesh[7].u - mesh[6].u);
            return std::lerp(shown(mesh[6].x), shown(mesh[7].x), t);
        };
        assert(title(left) > squeeze(80 + 16));
        assert(title(right) < squeeze(560 - 16));
        assert(std::fabs((title(.75f) - title(.25f)) * widen - 320) < .001f);
        assert(shown(mesh[18].x) == 0 && shown(mesh[19].x) == 640);
        float area = 0;
        for (size_t i = 0; i < mesh.size(); i += 3) {
            auto a = mesh[i], b = mesh[i + 1], c = mesh[i + 2];
            float twice = (shown(b.x) - shown(a.x)) * (c.y - a.y) - (shown(c.x) - shown(a.x)) * (b.y - a.y);
            assert(twice > 0);
            area += twice / 2;
        }
        assert(std::fabs(area - 640 * 480) < .1f);
    }
}

static void Scope() {
    constexpr int pitch = 256 * 4 + 16;
    std::vector<uint8_t> pixels(256 * pitch, 255);
    auto alpha = [&](int x, int y) -> uint8_t& { return pixels[y * pitch + x * 4 + 3]; };
    for (int y = 30; y <= 225; ++y)
        for (int x = 55; x <= 200; ++x)
            if (x != 129) alpha(x, y) = 0;
    alpha(128, 24) = 40;
    alpha(130, 24) = 42;
    for (int x = 55; x <= 200; ++x) {
        if (x == 129) continue;
        alpha(x, 127) = 228;
        alpha(x, 128) = 156;
        alpha(x, 124) = 6;
        alpha(x, 131) = 2;
    }
    auto other = pixels;
    other[128 * pitch + 200 * 4 + 3] = 0;
    auto saved = other;
    game::CleanScopeMask(other.data(), pitch);
    assert(other == saved);
    game::CleanScopeMask(pixels.data(), pitch);
    for (int x : {55, 100, 129, 200}) {
        assert(alpha(x, 124) == 0 && alpha(x, 131) == 0);
        assert(alpha(x, 127) == 192 && alpha(x, 128) == 192);
    }
    for (int y : {30, 124, 131, 225}) {
        assert(alpha(127, y) == 192 && alpha(128, y) == 192);
        assert(alpha(129, y) == 0);
    }
    assert(alpha(129, 24) == 41 && alpha(127, 0) == 255);
    assert(alpha(127, 127) == alpha(128, 128) && alpha(127, 127) > 192);
    auto clean = pixels;
    game::CleanScopeMask(pixels.data(), pitch);
    assert(pixels == clean);
}

int main() {
    Loading();
    Scope();
    std::puts("HUD art tests passed");
}
