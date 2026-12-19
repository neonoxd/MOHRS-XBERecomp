// Keycaps for the menus' button prompts (src/common/key_caps.h): drawing, the palette, the swizzle and .xsh files.
// Build and run:
//   cmd //c "tools\\dev.bat clang++ -std=c++20 -D_CRT_SECURE_NO_WARNINGS -Isrc tests/key_caps_test.cpp
//     src/common/key_caps.cpp -lgdi32 -luser32 -o re/key_caps_test.exe" && ./re/key_caps_test.exe [sheet.bmp]
// With a path it also writes every cap at 64 and 32 texels, decoded back from the palette, on grey and black.
#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>

#include "common/key_caps.h"

static int g_failures = 0;
#define CHECK(c)                                                       \
    do {                                                               \
        if (!(c)) {                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);   \
            g_failures++;                                              \
        }                                                              \
    } while (0)

using namespace keycaps;

static void Put32(std::vector<uint8_t>& d, size_t at, uint32_t v) { std::memcpy(d.data() + at, &v, 4); }
static uint32_t Get32(const std::vector<uint8_t>& d, size_t at) {
    uint32_t v;
    std::memcpy(&v, d.data() + at, 4);
    return v;
}

// an .xsh as the game's button images are: header, 8-bit image, palette of `count` entries, a name record
static std::vector<uint8_t> MakeXsh(uint16_t size, uint32_t count) {
    std::vector<uint8_t> f(0x70, 0);
    std::memcpy(f.data(), "SHPX", 4);
    Put32(f, 8, 1);
    Put32(f, 0x14, 0x70);
    uint32_t pixels = uint32_t(size) * size;
    size_t image = f.size();
    f.resize(image + 0x10 + pixels);
    Put32(f, image, 0x7B | ((0x10 + pixels) << 8));
    std::memcpy(f.data() + image + 4, &size, 2);
    std::memcpy(f.data() + image + 6, &size, 2);
    Put32(f, image + 0xC, 0x2000);
    for (uint32_t i = 0; i < pixels; i++) f[image + 0x10 + i] = uint8_t(i % count);
    size_t pal = f.size();
    f.resize(pal + 0x10 + count * 4);
    Put32(f, pal, 0x2A | ((0x10 + count * 4) << 8));
    Put32(f, pal + 4, count | (1u << 16));
    for (uint32_t i = 0; i < count; i++) Put32(f, pal + 0x10 + i * 4, 0xFF000000u | i * 0x010101u);
    size_t name = f.size();
    f.resize(name + 0x20);
    Put32(f, name, 0x70);  // last record
    std::memcpy(f.data() + name + 4, "button", 6);
    Put32(f, 4, uint32_t(f.size()));
    return f;
}

static void TestSwizzle() {
    // a bijection, and the console's order: x's bit, then y's, from the low end
    for (uint32_t size : {32u, 64u, 128u}) {
        std::set<uint32_t> seen;
        for (uint32_t y = 0; y < size; y++)
            for (uint32_t x = 0; x < size; x++) seen.insert(Swizzle(x, y, size, size));
        CHECK(seen.size() == size * size && *seen.rbegin() == size * size - 1);
    }
    CHECK(Swizzle(1, 0, 64, 64) == 1);
    CHECK(Swizzle(0, 1, 64, 64) == 2);
    CHECK(Swizzle(2, 0, 64, 64) == 4);
    CHECK(Swizzle(3, 3, 64, 64) == 15);
    // wider than tall: y's bits stop first
    CHECK(Swizzle(0, 1, 4, 2) == 2);
    CHECK(Swizzle(2, 0, 4, 2) == 4);
}

static void TestDrawEncode() {
    for (Mark m : {Mark::Text, Mark::Enter, Mark::Backspace, Mark::Arrows}) {
        for (uint32_t size : {32u, 64u, 128u}) {
            std::vector<uint8_t> px = Draw({m, "ESC"}, size);
            CHECK(px.size() == size_t(size) * size * 4);
            if (px.empty()) continue;
            // clear corners, an opaque middle, and dark marks on the light face
            CHECK(px[3] == 0);
            const uint8_t* mid = px.data() + (size_t(size / 2) * size + size / 2) * 4;
            CHECK(mid[3] == 255);
            size_t dark = 0, light = 0;
            for (uint32_t y = size / 4; y < size * 3 / 5; y++)
                for (uint32_t x = size / 4; x < size * 3 / 4; x++) {
                    const uint8_t* p = px.data() + (size_t(y) * size + x) * 4;
                    if (p[3] == 255 && p[1] < 80) dark++;
                    if (p[3] == 255 && p[1] > 200) light++;
                }
            CHECK(dark > 0 && light > 0);
            Paletted p = Encode(px, size, size);
            CHECK(p.indices.size() == size_t(size) * size);
            CHECK(p.palette[0] == 0);
            CHECK(p.indices[Swizzle(0, 0, size, size)] == 0);
            uint32_t centre = p.palette[p.indices[Swizzle(size / 2, size / 2, size, size)]];
            CHECK(centre >> 24 == 0xFF);
        }
    }
    // a long name still draws
    CHECK(!Draw({Mark::Text, "BACKSPACE"}, 64).empty());
}

static void TestXsh() {
    for (uint32_t count : {16u, 255u, 256u}) {
        std::vector<uint8_t> f = MakeXsh(64, count);
        Shape s;
        CHECK(Parse(f, s));
        CHECK(s.width == 64 && s.height == 64 && s.pixels == 0x80 && s.count == count);
        std::vector<uint8_t> full = WithFullPalette(f);
        Shape t;
        CHECK(Parse(full, t));
        CHECK(t.count == 256 && t.pixels == s.pixels && t.colours == s.colours);
        CHECK(Get32(full, 4) == full.size());
        CHECK(full.size() == f.size() + (256 - count) * 4);
        CHECK(std::memcmp(full.data() + t.pixels, f.data() + s.pixels, 64 * 64) == 0);
        CHECK(std::memcmp(full.data() + t.colours, f.data() + s.colours, count * 4) == 0);
        CHECK(Get32(full, t.colours + 255 * 4) == (count == 256 ? 0xFFFFFFFFu : 0u));
        // the name record follows, unchanged
        size_t name = t.palette + (Get32(full, t.palette) >> 8);
        CHECK(name + 0x20 == full.size() && full[name] == 0x70 && std::memcmp(full.data() + name + 4, "button", 6) == 0);
    }
    std::vector<uint8_t> bad = MakeXsh(64, 16);
    bad[0x70] = 0x7D;
    Shape s;
    CHECK(!Parse(bad, s));
    CHECK(WithFullPalette(bad).empty());
    CHECK(!Parse(std::vector<uint8_t>(16, 0), s));
}

// every cap decoded back through its palette, on grey and on black
static void WriteSheet(const char* path) {
    const Cap caps[] = {{Mark::Enter, ""},    {Mark::Text, "ESC"},   {Mark::Backspace, ""}, {Mark::Arrows, ""},
                        {Mark::Text, "E"},    {Mark::Text, "TAB"},   {Mark::Text, "SPACE"}, {Mark::Text, "R"},
                        {Mark::Text, "F5"},   {Mark::Text, "CTRL"}};
    constexpr uint32_t kCell = 72;
    const uint32_t n = uint32_t(std::size(caps));
    const uint32_t w = n * kCell, h = kCell * 4;
    std::vector<uint8_t> img(size_t(w) * h * 3);
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++) {
            uint8_t bg = (y / kCell) % 2 ? 8 : 90;
            uint8_t* p = img.data() + (size_t(y) * w + x) * 3;
            p[0] = p[1] = p[2] = bg;
        }
    for (uint32_t i = 0; i < n; i++) {
        for (uint32_t row = 0; row < 4; row++) {
            uint32_t size = row < 2 ? 64 : 32;
            Paletted p = Encode(Draw(caps[i], size), size, size);
            for (uint32_t y = 0; y < size; y++)
                for (uint32_t x = 0; x < size; x++) {
                    uint32_t c = p.palette[p.indices[Swizzle(x, y, size, size)]];
                    float a = float(c >> 24) / 255.0f;
                    uint8_t* d = img.data() + (size_t(row * kCell + 4 + y) * w + i * kCell + 4 + x) * 3;
                    for (int ch = 0; ch < 3; ch++) d[ch] = uint8_t(float((c >> (ch * 8)) & 0xFF) * a + d[ch] * (1 - a));
                }
        }
    }
    std::ofstream out(path, std::ios::binary);
    uint32_t row = (w * 3 + 3) & ~3u;
    uint32_t file_size = 54 + row * h;
    uint8_t head[54] = {'B', 'M'};
    std::memcpy(head + 2, &file_size, 4);
    head[10] = 54;
    head[14] = 40;
    std::memcpy(head + 18, &w, 4);
    int32_t neg = -int32_t(h);
    std::memcpy(head + 22, &neg, 4);
    head[26] = 1;
    head[28] = 24;
    out.write(reinterpret_cast<char*>(head), 54);
    std::vector<uint8_t> line(row, 0);
    for (uint32_t y = 0; y < h; y++) {
        std::memcpy(line.data(), img.data() + size_t(y) * w * 3, w * 3);
        out.write(reinterpret_cast<char*>(line.data()), row);
    }
}

int main(int argc, char** argv) {
    TestSwizzle();
    TestDrawEncode();
    TestXsh();
    if (argc > 1) WriteSheet(argv[1]);
    if (g_failures) {
        std::printf("%d failures\n", g_failures);
        return 1;
    }
    std::printf("key caps: ok\n");
    return 0;
}
