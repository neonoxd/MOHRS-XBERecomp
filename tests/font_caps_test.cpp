// Keycap glyphs in the game's fonts (src/common/font_caps.h).
// Build and run:
//   cmd //c "tools\\dev.bat clang++ -std=c++20 -D_CRT_SECURE_NO_WARNINGS -Isrc tests/font_caps_test.cpp
//     src/common/font_caps.cpp src/common/key_caps.cpp -lgdi32 -luser32 -o re/font_caps_test.exe"
//     && ./re/font_caps_test.exe [font.xfn ... [--sheet out.bmp]]
// Without fonts it checks a font it makes up; with the game's .xfn files (shell.viv, pause.viv, a level's level.viv)
// it extends each, puts keycaps in, checks every glyph the font had still reads the same, and with --sheet draws a
// line of text in each the way the game's draw places glyphs.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "common/font_caps.h"

using fontcaps::Layout;

static int g_failures = 0;
#define CHECK(c)                                                    \
    do {                                                            \
        if (!(c)) {                                                 \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            g_failures++;                                           \
        }                                                           \
    } while (0)

static uint32_t R32(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}
static uint16_t R16(const uint8_t* p) {
    uint16_t v;
    std::memcpy(&v, p, 2);
    return v;
}

// the texel at (x, y) of a font's texture, and its alpha (the palette's, for a paletted one)
struct Texture {
    const uint8_t* font;
    uint32_t rec, w, h;
    bool swizzled, paletted;
    const uint8_t* palette = nullptr;
    explicit Texture(const uint8_t* f) : font(f) {
        rec = R32(f + 0x1C);
        w = R16(f + rec + 4);
        h = R16(f + rec + 6);
        swizzled = (R32(f + rec + 0xC) & 0x2000) != 0;
        paletted = f[rec] == 0x7B;
        if (paletted) {
            uint32_t at = rec;
            for (int n = 0; n < 16; n++) {
                uint32_t step = R32(f + at) >> 8;
                if (!step) break;
                at += step;
                if (f[at] == 0x2A) {
                    palette = f + at + 0x10;
                    break;
                }
            }
        }
    }
    uint8_t Raw(uint32_t x, uint32_t y) const {
        return font[rec + 0x10 + (swizzled ? keycaps::Swizzle(x, y, w, h) : y * w + x)];
    }
    uint32_t Colour(uint32_t x, uint32_t y) const {  // BGRA
        uint8_t v = Raw(x, y);
        if (!paletted) return (uint32_t(v) << 24) | 0xFFFFFF;
        return palette ? R32(palette + v * 4) : 0;
    }
    // as the GPU's bilinear filter reads it at (u, v) in the font's units, a texture scale times as fine: BGRA
    uint32_t Sample(float u, float v, uint32_t scale) const {
        float x = u * float(scale) - 0.5f, y = v * float(scale) - 0.5f;
        int x0 = int(std::floor(x)), y0 = int(std::floor(y));
        float tx = x - float(x0), ty = y - float(y0);
        float sum[4] = {};
        for (int j = 0; j < 2; j++) {
            for (int i = 0; i < 2; i++) {
                uint32_t cx = uint32_t(std::clamp(x0 + i, 0, int(w) - 1)), cy = uint32_t(std::clamp(y0 + j, 0, int(h) - 1));
                float wgt = (i ? tx : 1 - tx) * (j ? ty : 1 - ty);
                uint32_t c = Colour(cx, cy);
                float a = float(c >> 24);
                for (int ch = 0; ch < 3; ch++) sum[ch] += wgt * float((c >> (ch * 8)) & 0xFF) * a / 255.0f;
                sum[3] += wgt * a;
            }
        }
        uint32_t out = uint32_t(std::lround(std::clamp(sum[3], 0.0f, 255.0f))) << 24;
        if (sum[3] > 0.5f)
            for (int ch = 0; ch < 3; ch++)
                out |= uint32_t(std::clamp(std::lround(sum[ch] * 255.0f / sum[3]), 0L, 255L)) << (ch * 8);
        return out;
    }
};

static std::vector<uint8_t> Load(const char* path) {
    std::ifstream in(path, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), {});
}

// an image of text lines, white on a dark grey, BGRA rows from the top
struct Sheet {
    uint32_t w = 900, h = 0;
    std::vector<uint32_t> px;
    void Grow(uint32_t rows) {
        px.resize(size_t(w) * (h + rows), 0xFF303438);
        h += rows;
    }
    void Blend(int x, int y, uint32_t c) {
        if (x < 0 || y < 0 || uint32_t(x) >= w || uint32_t(y) >= h) return;
        uint32_t a = c >> 24;
        uint32_t& d = px[size_t(y) * w + x];
        uint32_t o = 0xFF000000;
        for (int ch = 0; ch < 24; ch += 8) {
            uint32_t s = (c >> ch) & 0xFF, t = (d >> ch) & 0xFF;
            o |= ((s * a + t * (255 - a)) / 255) << ch;
        }
        d = o;
    }
    void Save(const char* path) const {
        std::ofstream out(path, std::ios::binary);
        uint32_t bytes = w * h * 4;
        uint8_t head[54] = {'B', 'M'};
        auto put = [&](int at, uint32_t v) { std::memcpy(head + at, &v, 4); };
        put(2, 54 + bytes), put(10, 54), put(14, 40), put(18, w), put(22, uint32_t(-int32_t(h)));
        head[26] = 1, head[28] = 32;
        put(34, bytes);
        out.write(reinterpret_cast<char*>(head), 54);
        out.write(reinterpret_cast<const char*>(px.data()), bytes);
    }
};

// the game's draw (default.xbe 0x181710) magnified three times as a 1440p window shows the menus: each glyph a quad
// from its offset + 0.5 to + width + 1.5 reading the texture from u - 0.5 to u + width + 0.5, filtered; the pen moved
// by its advance (no kerning)
static void DrawText(Sheet& s, const uint8_t* font, uint32_t scale, const std::string& text, int x, int y) {
    Texture t(font);
    constexpr int kScale = 3;
    for (unsigned char ch : text) {
        uint32_t g = fontcaps::Find(font, ch);
        if (!g) g = fontcaps::Find(font, 0x7F);
        if (!g) continue;
        const uint8_t* e = font + g;
        uint32_t gw = e[2], gh = e[3], u = R16(e + 4), v = R16(e + 6);
        int xo = int8_t(e[9]), yo = int8_t(e[10]);
        for (int py = 0; py < int(gh + 1) * kScale; py++) {
            for (int px = 0; px < int(gw + 1) * kScale; px++) {
                float fu = float(u) - 0.5f + (float(px) + 0.5f) / kScale, fv = float(v) - 0.5f + (float(py) + 0.5f) / kScale;
                s.Blend(x + int((xo + 0.5f) * kScale) + px, y + int((yo + 0.5f) * kScale) + py, t.Sample(fu, fv, scale));
            }
        }
        x += int8_t(e[8]) * kScale;
    }
}

static const char* kKeys[] = {"E", "Space", "Left Mouse", "Right Mouse", "Esc", "Tab", "Enter", "Wheel Up",
                              "Wheel Down", "Up", "F5", "Ctrl", "Caps Lock", "Backspace", "Middle Mouse", "Mouse 4"};

// extends a font, puts every key above in, checks the copy; true when it could be extended
static bool Check(const std::vector<uint8_t>& file, const char* name, Sheet* sheet) {
    Layout l;
    std::string why;
    std::vector<uint8_t> copy = fontcaps::Extend(file, l, &why);
    if (copy.empty()) {
        std::printf("  %s: not extended (%s)\n", name, why.c_str());
        return false;
    }
    for (uint32_t i = 0; i < std::size(kKeys); i++) {
        keycaps::Mask m = keycaps::DrawGlyph(keycaps::CapFor(kKeys[i]), l.cell_h * l.scale);
        CHECK(m.height == l.cell_h * l.scale && m.width > 0);
        fontcaps::Put(copy.data(), l, i, m);
    }
    // every glyph it had is where it was and reads about the same, filtered as the GPU filters it (a finer texture
    // reads its in-between colours from its own palette entries); the new codes are found
    Texture a(file.data()), b(copy.data());
    uint32_t count = R16(file.data() + 0xA), table = R32(file.data() + 0x14), same = 0, glyphs = 0;
    double worst = 0;
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t* e = file.data() + table + i * 12;
        uint32_t code = R16(e);
        if (code >= fontcaps::kFirst && code < fontcaps::kFirst + fontcaps::kSlots) continue;
        glyphs++;
        uint32_t g = fontcaps::Find(copy.data(), code);
        if (!g || std::memcmp(copy.data() + g, e, 12) != 0) {
            std::printf("    glyph %02X not found as it was\n", code);
            continue;
        }
        double off = 0;
        uint32_t n = 0;
        for (uint32_t y = 0; y < e[3]; y++) {
            for (uint32_t x = 0; x < e[2]; x++) {
                // between the texel centres, where filtering mixes them
                for (float d : {0.25f, 0.5f, 0.75f}) {
                    float fu = float(R16(e + 4) + x) + d, fv = float(R16(e + 6) + y) + d;
                    uint32_t ca = a.Sample(fu, fv, 1), cb = b.Sample(fu, fv, l.scale);
                    for (int ch = 0; ch < 32; ch += 8) off += std::abs(int((ca >> ch) & 0xFF) - int((cb >> ch) & 0xFF)) * ((ca >> 24) + (cb >> 24)) / 510.0;
                    n += 4;
                }
            }
        }
        double mean = n ? off / n : 0;
        worst = std::max(worst, mean);
        same += mean < 12.0;  // filtering twice: a little softer between texels
    }
    CHECK(same == glyphs);
    for (uint32_t i = 0; i < fontcaps::kSlots; i++) CHECK(fontcaps::Find(copy.data(), fontcaps::kFirst + i) == l.entry[i]);
    CHECK(b.h == l.height && b.w == l.width);
    CHECK(b.w == a.w * l.scale);
    if (const char* dir = std::getenv("FONT_CAPS_DUMP")) {
        std::ofstream(std::string(dir) + "/" + name + ".copy", std::ios::binary)
            .write(reinterpret_cast<const char*>(copy.data()), std::streamsize(copy.size()));
    }
    std::printf("  %s: %ux%u -> %ux%u (x%u), keycaps %ux%u, %u of %u glyphs read the same (worst mean %.1f)\n", name,
                a.w, a.h, b.w, b.h, l.scale, l.cell_w, l.cell_h, same, glyphs, worst);
    if (sheet) {
        uint32_t rows = l.cell_h * 3 * 2 + 16;
        uint32_t y = sheet->h;
        sheet->Grow(rows);
        std::string line1 = std::string(name) + ": Press \x80 to Open Door. Hold \x82 to aim, \x81 to jump. \x84 pauses";
        std::string line2 = "Fire \x82\x83 Zoom \x87\x88 Move \x89 Save \x8A Crouch \x8B\x8C \x8D \x8E \x8F \x85 \x86 Abc";
        DrawText(*sheet, copy.data(), l.scale, line1, 8, int(y) + 4);
        if (std::getenv("FONT_CAPS_BOTH")) {
            // the font's own text from its own texture, to compare
            uint32_t at = sheet->h;
            sheet->Grow(l.cell_h * 3 + 8);
            DrawText(*sheet, file.data(), 1, std::string(name) + ": Press E to Open Door. Hold", 8, int(at) + 4);
        }
        DrawText(*sheet, copy.data(), l.scale, line2, 8, int(y + l.cell_h * 3 + 10));
    }
    return true;
}

// a font of the shape the game's are: glyphs 0x20 to 0x7F, an 8-bit alpha texture 64x32, its "i" record after it
static std::vector<uint8_t> MadeUp() {
    std::vector<uint8_t> f(0x80, 0);
    std::memcpy(f.data(), "FntX", 4);
    uint32_t count = 0x60;
    auto w16 = [&](size_t at, uint16_t v) { std::memcpy(f.data() + at, &v, 2); };
    auto w32 = [&](size_t at, uint32_t v) { std::memcpy(f.data() + at, &v, 4); };
    w16(0xA, uint16_t(count));
    w32(0x14, 0x80);
    for (uint32_t i = 0; i < count; i++) {
        uint8_t g[12] = {};
        uint16_t code = uint16_t(0x20 + i), u = uint16_t((i % 8) * 8), v = uint16_t((i / 8) % 4 * 8);
        std::memcpy(g, &code, 2);
        g[2] = 6, g[3] = 7;
        std::memcpy(g + 4, &u, 2);
        std::memcpy(g + 6, &v, 2);
        g[8] = 7, g[9] = 0, g[10] = 1;
        f.insert(f.end(), g, g + 12);
    }
    uint32_t rec = uint32_t((f.size() + 0x10 + 0x7F) & ~size_t(0x7F)) - 0x10;  // its data on 128 bytes
    f.resize(rec, 0);
    w32(0x1C, rec);
    uint8_t head[16] = {0x64};
    uint32_t step = 0x10 + 64 * 32;
    uint32_t first = (step << 8) | 0x64;
    std::memcpy(head, &first, 4);
    uint16_t w = 64, h = 32;
    std::memcpy(head + 4, &w, 2);
    std::memcpy(head + 6, &h, 2);
    f.insert(f.end(), head, head + 16);
    for (uint32_t i = 0; i < 64u * 32u; i++) f.push_back(uint8_t(i * 7));
    uint8_t info[0x50] = {0x69};
    info[6] = 0x10;
    f.insert(f.end(), info, info + sizeof(info));
    return f;
}

int main(int argc, char** argv) {
    // keycaps for every kind of label
    for (const char* k : kKeys) {
        keycaps::Mask m = keycaps::DrawGlyph(keycaps::CapFor(k), 14);
        CHECK(m.height == 14 && m.width >= 8 && m.width <= 56 && m.alpha.size() == size_t(m.width) * m.height);
        uint32_t on = 0;
        for (uint8_t a : m.alpha) on += a > 128;
        CHECK(on > m.alpha.size() / 5);
    }
    CHECK(keycaps::CapFor("Wheel Up").mark == keycaps::Mark::WheelUp);
    CHECK(keycaps::CapFor("Page Down").text == "PGDN");
    CHECK(keycaps::CapFor("NumpadPlus").text == "N+");

    std::printf("made-up font:\n");
    CHECK(Check(MadeUp(), "made-up", nullptr));

    Sheet sheet;
    const char* sheet_path = nullptr;
    for (int i = 1; i < argc; i++) {
        if (std::strcmp(argv[i], "--sheet") == 0 && i + 1 < argc) {
            sheet_path = argv[++i];
            continue;
        }
        std::vector<uint8_t> f = Load(argv[i]);
        const char* name = std::strrchr(argv[i], '/') ? std::strrchr(argv[i], '/') + 1 : argv[i];
        if (const char* b = std::strrchr(name, '\\')) name = b + 1;
        CHECK(Check(f, name, &sheet));
    }
    if (sheet_path && sheet.h) sheet.Save(sheet_path);
    if (g_failures) {
        std::printf("font caps: %d failures\n", g_failures);
        return 1;
    }
    std::printf("font caps: ok\n");
    return 0;
}
