// Keycap glyphs in the game's fonts (src/common/font_caps.h).
// Build and run:
//   cmd //c "tools\\dev.bat clang++ -std=c++20 -D_CRT_SECURE_NO_WARNINGS -Isrc tests/font_caps_test.cpp
//     src/common/font_caps.cpp src/common/font_vector.cpp src/common/glyph_scale.cpp src/common/key_caps.cpp
//     -Iout/build/release/_deps/imgui-src -lgdi32 -luser32 -o re/font_caps_test.exe"
//     && ./re/font_caps_test.exe [--face FEFont=EBGaramond-Bold.ttf ...] [font.xfn ... [--sheet out.bmp]]
// Without fonts it checks a font it makes up; with the game's .xfn files (shell.viv, pause.viv, a level's level.viv)
// it extends each, puts keycaps in, checks every glyph the font had keeps its ink, and with --sheet draws a
// line of text in each the way the game's draw places glyphs. --face draws the glyphs of the fonts whose names start
// with its prefix from that TrueType font (src/common/font_vector.h).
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
    // as the GPU's bilinear filter reads it at (u, v) in the font's units, a texture scale times as fine: BGRA. The
    // GPU filters the decoded colours as they are, a clear texel's colour weighed like any other (FONT_CAPS_PREMULTIPLY:
    // weighed by alpha, as a premultiplied texture would)
    uint32_t Sample(float u, float v, uint32_t scale) const {
        static const bool premultiply = std::getenv("FONT_CAPS_PREMULTIPLY") != nullptr;
        float x = u * float(scale) - 0.5f, y = v * float(scale) - 0.5f;
        int x0 = int(std::floor(x)), y0 = int(std::floor(y));
        float tx = x - float(x0), ty = y - float(y0);
        float sum[4] = {};
        for (int j = 0; j < 2; j++) {
            for (int i = 0; i < 2; i++) {
                uint32_t cx = uint32_t(std::clamp(x0 + i, 0, int(w) - 1)), cy = uint32_t(std::clamp(y0 + j, 0, int(h) - 1));
                float wgt = (i ? tx : 1 - tx) * (j ? ty : 1 - ty);
                uint32_t c = Colour(cx, cy);
                float a = float(c >> 24), k = premultiply ? a / 255.0f : 1.0f;
                for (int ch = 0; ch < 3; ch++) sum[ch] += wgt * float((c >> (ch * 8)) & 0xFF) * k;
                sum[3] += wgt * a;
            }
        }
        uint32_t out = uint32_t(std::lround(std::clamp(sum[3], 0.0f, 255.0f))) << 24;
        if (!premultiply) {
            for (int ch = 0; ch < 3; ch++) out |= uint32_t(std::clamp(std::lround(sum[ch]), 0L, 255L)) << (ch * 8);
        } else if (sum[3] > 0.5f) {
            for (int ch = 0; ch < 3; ch++)
                out |= uint32_t(std::clamp(std::lround(sum[ch] * 255.0f / sum[3]), 0L, 255L)) << (ch * 8);
        }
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
// TrueType fonts by the start of the game fonts' names (--face)
struct Face {
    std::string prefix;
    std::vector<uint8_t> ttf;
};
static std::vector<Face> g_faces;

static bool Check(const std::vector<uint8_t>& file, const char* name, Sheet* sheet) {
    Layout l;
    std::string why;
    const std::vector<uint8_t>* ttf = nullptr;
    for (const Face& f : g_faces)
        if (std::strncmp(name, f.prefix.c_str(), f.prefix.size()) == 0) ttf = &f.ttf;
    fontvector::Result drawn;
    std::vector<uint8_t> copy = fontcaps::Extend(file, l, &why, ttf, &drawn);
    if (copy.empty()) {
        std::printf("  %s: not extended (%s)\n", name, why.c_str());
        return false;
    }
    if (ttf) {
        CHECK(drawn.drawn > 0);
        std::printf("  %s TrueType: %u glyphs drawn, %u not in it, width x%.2f, ink x%.2f, shadow (%d, %d), most clipped %02X %.0f%%%s%s\n",
                    name, drawn.drawn, drawn.skipped, drawn.width, drawn.ink, drawn.shadow_x, drawn.shadow_y, drawn.clipped_code,
                    drawn.clipped * 100, why.empty() ? "" : ", ", why.c_str());
    }
    for (uint32_t i = 0; i < std::size(kKeys); i++) {
        keycaps::Mask m = keycaps::DrawGlyph(keycaps::CapFor(kKeys[i]), l.cell_h * l.scale);
        CHECK(m.height == l.cell_h * l.scale && m.width > 0);
        fontcaps::Put(copy.data(), l, i, m);
    }
    // every glyph it had is found, its box moved and grown, and keeps its ink: over its box, the coverage and the
    // lit part (coverage times grey) of the finer texels add up to about the font's (glyph_scale.h moves edges by a
    // fraction of a texel and rounds corners); the new codes are found
    Texture a(file.data()), b(copy.data());
    uint32_t count = R16(file.data() + 0xA), table = R32(file.data() + 0x14), same = 0, glyphs = 0;
    double worst = 0;
    auto ink = [](const Texture& t, int x0, int y0, int x1, int y1, double& cover, double& lit) {
        cover = lit = 0;
        for (int y = std::max(y0, 0); y < std::min(y1, int(t.h)); y++) {
            for (int x = std::max(x0, 0); x < std::min(x1, int(t.w)); x++) {
                uint32_t c = t.Colour(uint32_t(x), uint32_t(y));
                double al = double(c >> 24) / 255.0;
                cover += al;
                lit += al * double((c & 0xFF) + ((c >> 8) & 0xFF) + ((c >> 16) & 0xFF)) / 765.0;
            }
        }
    };
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t* e = file.data() + table + i * 12;
        uint32_t code = R16(e);
        if (code >= fontcaps::kFirst && code < fontcaps::kFirst + fontcaps::kSlots) continue;
        glyphs++;
        uint32_t g = fontcaps::Find(copy.data(), code);
        // its box moved and grown by kRoom on each side, its advance and kerning as they were
        const uint8_t* n = g ? copy.data() + g : nullptr;
        const int room = e[2] && e[3] ? int(fontvector::kRoom) : 0;
        if (!n || n[8] != e[8] || n[11] != e[11] || n[2] != e[2] + 2 * room || n[3] != e[3] + 2 * room ||
            int8_t(n[9]) != int8_t(e[9]) - room || int8_t(n[10]) != int8_t(e[10]) - room) {
            std::printf("    glyph %02X not found as it was\n", code);
            continue;
        }
        if (!room) {
            same++;
            continue;
        }
        // its box in the font (the texels around it are other glyphs'), the grown box in the copy
        const int k = int(l.scale), x0 = R16(e + 4), y0 = R16(e + 6), x1 = x0 + e[2], y1 = y0 + e[3];
        const int u = R16(n + 4), v = R16(n + 6);
        double ca, la, cb, lb;
        ink(a, x0, y0, x1, y1, ca, la);
        ink(b, u * k, v * k, (u + n[2]) * k, (v + n[3]) * k, cb, lb);
        cb /= k * k, lb /= k * k;
        // a few texels of slack: the corners rounded off a dot or a small ring (the degree sign) are a texel or two
        double off = std::max(std::abs(cb - ca) / (ca + 10.0), std::abs(lb - la) / (la + 10.0));
        worst = std::max(worst, off);
        if (off < 0.15) same++;
        else if (!ttf) std::printf("    glyph %02X: coverage %.1f -> %.1f, lit %.1f -> %.1f\n", code, ca, cb, la, lb);
    }
    // drawn from a TrueType font the glyphs are another design's: about the game's weight, and in their boxes
    if (ttf) {
        CHECK(drawn.ink > 0.75f && drawn.ink < 1.3f);
        CHECK(drawn.clipped < 0.35f);
    } else {
        CHECK(same == glyphs);
    }
    for (uint32_t i = 0; i < fontcaps::kSlots; i++) CHECK(fontcaps::Find(copy.data(), fontcaps::kFirst + i) == l.entry[i]);
    CHECK(b.h == l.height && b.w == l.width);
    CHECK(b.w == a.w * l.scale || b.w == 2 * a.w * l.scale);  // the glyphs packed again, maybe twice as wide
    // what the draw reads for a glyph (its box and a texel around it) holds no other glyph's box and stays in the
    // texture; the font's own packing, edge to edge, for comparison
    auto touching = [](const uint8_t* font, uint32_t tw, uint32_t th, bool& outside) {
        const uint8_t* t = font + R32(font + 0x14);
        const uint32_t n = R16(font + 0xA);
        uint32_t count = 0;
        outside = false;
        for (uint32_t i = 0; i < n; i++) {
            const uint8_t* e = t + i * 12;
            if (!e[2] || !e[3]) continue;
            const int x0 = R16(e + 4) - 1, y0 = R16(e + 6) - 1, x1 = R16(e + 4) + e[2] + 1, y1 = R16(e + 6) + e[3] + 1;
            if (x0 < 0 || y0 < 0 || x1 > int(tw) || y1 > int(th)) outside = true;
            for (uint32_t j = 0; j < n; j++) {
                const uint8_t* o = t + j * 12;
                if (j == i || !o[2] || !o[3]) continue;
                const int u0 = R16(o + 4), v0 = R16(o + 6), u1 = u0 + o[2], v1 = v0 + o[3];
                if (u0 < x1 && x0 < u1 && v0 < y1 && y0 < v1) {
                    count++;
                    break;
                }
            }
        }
        return count;
    };
    bool font_out = false, copy_out = false;
    const uint32_t font_touch = touching(file.data(), a.w, a.h, font_out);
    const uint32_t copy_touch = touching(copy.data(), b.w / l.scale, b.h / l.scale, copy_out);
    if (font_touch || copy_touch)
        std::printf("    glyphs reading a neighbour: font %u, copy %u\n", font_touch, copy_touch);
    CHECK(copy_touch == 0 && !copy_out);
    if (const char* dir = std::getenv("FONT_CAPS_DUMP")) {
        std::ofstream(std::string(dir) + "/" + name + ".copy", std::ios::binary)
            .write(reinterpret_cast<const char*>(copy.data()), std::streamsize(copy.size()));
    }
    std::printf("  %s: %ux%u -> %ux%u (x%u), keycaps %ux%u, %u of %u glyphs keep their ink (worst %.0f%%)\n", name,
                a.w, a.h, b.w, b.h, l.scale, l.cell_w, l.cell_h, same, glyphs, worst * 100);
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
        if (std::strcmp(argv[i], "--face") == 0 && i + 1 < argc) {
            std::string arg = argv[++i];
            size_t eq = arg.find('=');
            Face f{arg.substr(0, eq), Load(arg.substr(eq + 1).c_str())};
            CHECK(eq != std::string::npos && !f.ttf.empty());
            g_faces.push_back(std::move(f));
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
