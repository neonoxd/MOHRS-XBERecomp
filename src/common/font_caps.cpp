#include "common/font_caps.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace fontcaps {

namespace {

constexpr uint32_t kGlyph = 12;     // bytes a glyph takes (fonts without flag 0x40000)
constexpr uint32_t kWide = 0x40000;  // 16-byte glyphs
constexpr uint32_t kSwizzled = 0x2000;
constexpr uint32_t kElsewhere = 0x1000;  // a record's data away from its header
constexpr uint8_t kPaletted = 0x7B, kAlpha = 0x64, kPalette = 0x2A;

uint32_t R32(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}
uint16_t R16(const uint8_t* p) {
    uint16_t v;
    std::memcpy(&v, p, 2);
    return v;
}
void W32(uint8_t* p, uint32_t v) { std::memcpy(p, &v, 4); }
void W16(uint8_t* p, uint16_t v) { std::memcpy(p, &v, 2); }

void Fail(std::string* why, const char* text) {
    if (why) *why = text;
}

uint32_t Align(uint32_t v, uint32_t to) { return (v + to - 1) / to * to; }

uint32_t Pow2(uint32_t v) {
    uint32_t p = 1;
    while (p < v) p <<= 1;
    return p;
}

uint32_t Texel(const Layout& l, uint32_t x, uint32_t y) {
    return l.swizzled ? keycaps::Swizzle(x, y, l.width, l.height) : y * l.width + x;
}

}  // namespace

uint32_t Find(const uint8_t* font, uint32_t code) {
    uint32_t count = R16(font + 0xA);
    if (R32(font + 0xC) & kWide) return 0;
    uint32_t table = R32(font + 0x14);
    // the game's search: halve the range, step past the middle when the code is above it
    uint32_t at = table, n = count;
    while (n) {
        uint32_t mid = at + (n >> 1) * kGlyph;
        uint32_t c = R16(font + mid);
        if (c == code) return mid;
        if (code > c) {
            at = mid + kGlyph;
            n--;
        }
        n >>= 1;
    }
    return 0;
}

std::vector<uint8_t> Extend(const std::vector<uint8_t>& file, Layout& out, std::string* why) {
    out = {};
    const uint8_t* f = file.data();
    const uint32_t size = uint32_t(file.size());
    if (size < 0x80 || std::memcmp(f, "FntX", 4) != 0) return Fail(why, "not a font"), std::vector<uint8_t>{};
    if (R32(f + 0xC) & kWide) return Fail(why, "16-byte glyphs"), std::vector<uint8_t>{};
    const uint32_t count = R16(f + 0xA), table = R32(f + 0x14), rec = R32(f + 0x1C);
    if (!count || table + count * kGlyph > size || rec + 0x10 > size)
        return Fail(why, "tables outside the file"), std::vector<uint8_t>{};

    // the texture
    const uint8_t type = f[rec];
    const uint32_t next = R32(f + rec) >> 8, w = R16(f + rec + 4), h = R16(f + rec + 6), flags = R32(f + rec + 0xC);
    const bool swizzled = (flags & kSwizzled) != 0;
    if (type != kPaletted && type != kAlpha) return Fail(why, "texture not 8-bit"), std::vector<uint8_t>{};
    if ((flags & kElsewhere) || (flags >> 28)) return Fail(why, "texture data elsewhere or mipmapped"), std::vector<uint8_t>{};
    if (!w || !h || !next || rec + next > size || rec + 0x10 + w * h > rec + next)
        return Fail(why, "texture outside the file"), std::vector<uint8_t>{};
    if (swizzled ? (w & (w - 1)) || (h & (h - 1)) : (w % 64) != 0)
        return Fail(why, "texture size"), std::vector<uint8_t>{};
    const uint32_t tail = rec + next;

    // the palette, in the records after the texture
    uint32_t palette = 0;
    if (type == kPaletted) {
        for (uint32_t at = tail, n = 0; at + 0x10 <= size && n < 16; n++) {
            uint32_t step = R32(f + at) >> 8;
            if (f[at] == kPalette) {
                uint32_t end = step ? at + step : size;
                if (!(R32(f + at + 0xC) & kElsewhere) && end <= size && end >= at + 0x10 + 256 * 4) palette = at;
                break;
            }
            if (!step) break;
            at += step;
        }
        if (!palette) return Fail(why, "no palette of 256 entries"), std::vector<uint8_t>{};
    }

    // how the capitals sit: a keycap a little taller, as high as they start
    uint32_t cap = 0;
    for (char c : {'E', 'H', 'A', '0'})
        if (!cap) cap = Find(f, uint8_t(c));
    if (!cap || !f[cap + 3]) return Fail(why, "no capitals"), std::vector<uint8_t>{};
    const int cap_h = f[cap + 3], cap_top = int8_t(f[cap + 10]);
    const int pad = std::max(1, (cap_h * 22 + 50) / 100);
    const uint32_t cell_h = uint32_t(cap_h + 2 * pad);
    const uint32_t cell_w = std::min<uint32_t>(std::min<uint32_t>(255, cell_h * 3), w - 2);
    const uint32_t per_row = (w - 1) / (cell_w + 1);
    if (!per_row || cell_h > 120) return Fail(why, "glyph size"), std::vector<uint8_t>{};
    const uint32_t rows = (kSlots + per_row - 1) / per_row;
    uint32_t height = h + rows * (cell_h + 1) + 1;
    if (swizzled) height = Pow2(height);
    // the texture at twice the texels (the glyph table keeps the font's units; ScaleUV): a keycap's edges and words
    // are drawn finer than a font's few rows of texels show them. A keycap of 36 rows is fine as it is.
    uint32_t scale = cell_h >= 36 ? 1 : 2;
    while (scale > 1 && (w * scale > 2048 || height * scale > 2048)) scale /= 2;
    if (height * scale > 2048) return Fail(why, "texture too tall"), std::vector<uint8_t>{};

    // the font's texels as rows, and the index the empty ones have
    std::vector<uint8_t> rows_in(size_t(w) * h, 0);
    const uint8_t* data = f + rec + 0x10;
    std::array<uint32_t, 256> used{};
    for (uint32_t y = 0; y < h; y++) {
        for (uint32_t x = 0; x < w; x++) {
            uint8_t v = data[swizzled ? keycaps::Swizzle(x, y, w, h) : y * w + x];
            rows_in[size_t(y) * w + x] = v;
            used[v]++;
        }
    }
    uint8_t clear = 0;
    if (type == kPaletted) clear = uint8_t(std::max_element(used.begin(), used.end()) - used.begin());

    out.paletted = type == kPaletted;
    out.swizzled = swizzled;
    out.scale = scale;
    out.width = w * scale;
    out.height = height * scale;
    out.cell_w = cell_w;
    out.cell_h = cell_h;
    out.top = int8_t(cap_top - pad);
    out.level[0] = clear;
    uint32_t colours[256] = {};
    if (out.paletted) {
        std::memcpy(colours, f + palette + 0x10, sizeof(colours));
        uint32_t found = 1;
        for (uint32_t i = 0; i < 256 && found < 16; i++)
            if (!used[i] && i != clear) out.level[found++] = uint8_t(i);
        if (found < 16) return Fail(why, "no free palette entries"), std::vector<uint8_t>{};
        for (uint32_t a = 1; a < 16; a++) colours[out.level[a]] = (uint32_t(a * 17) << 24) | 0xFFFFFF;
    }
    for (uint32_t i = 0; i < kSlots; i++) {
        out.cell_x[i] = 1 + (i % per_row) * (cell_w + 1);
        out.cell_y[i] = h + 1 + (i / per_row) * (cell_h + 1);
    }
    // the font's texels filtered up, the in-between colours of a paletted one in entries it does not use
    std::vector<uint8_t> texels(size_t(out.width) * out.height, clear);
    std::vector<uint8_t> big;
    if (out.paletted) {
        bool free[256];
        for (uint32_t i = 0; i < 256; i++) free[i] = !used[i] && i != clear;
        for (uint32_t a = 1; a < 16; a++) free[out.level[a]] = false;
        big = keycaps::UpscaleIndexed(rows_in, w, h, scale, colours, free);
    } else {
        big = keycaps::UpscaleAlpha(rows_in, w, h, scale);
    }
    std::copy(big.begin(), big.end(), texels.begin());

    // the copy: the file, the glyph table with the keycaps' codes, the texture, the records after it
    std::vector<uint8_t> copy(file);
    copy.resize(Align(uint32_t(copy.size()), 16), 0);
    std::vector<std::array<uint8_t, kGlyph>> glyphs;
    for (uint32_t i = 0; i < count; i++) {
        std::array<uint8_t, kGlyph> g;
        std::memcpy(g.data(), f + table + i * kGlyph, kGlyph);
        uint16_t code = R16(g.data());
        if (code >= kFirst && code < kFirst + kSlots) continue;
        glyphs.push_back(g);
    }
    for (uint32_t i = 0; i < kSlots; i++) {
        std::array<uint8_t, kGlyph> g{};
        W16(g.data(), uint16_t(kFirst + i));
        glyphs.push_back(g);
    }
    std::stable_sort(glyphs.begin(), glyphs.end(), [](const auto& a, const auto& b) { return R16(a.data()) < R16(b.data()); });
    out.table = uint32_t(copy.size());
    for (const auto& g : glyphs) {
        uint16_t code = R16(g.data());
        if (code >= kFirst && code < kFirst + kSlots) out.entry[code - kFirst] = uint32_t(copy.size());
        copy.insert(copy.end(), g.begin(), g.end());
    }
    // the texture's data on a 128-byte boundary, as the console's textures are
    copy.resize(Align(uint32_t(copy.size()) + 0x10, 128) - 0x10, 0);
    const uint32_t record = uint32_t(copy.size());
    const uint32_t bytes = out.width * out.height;
    const uint32_t step = Align(0x10 + bytes, 128);
    copy.resize(record + step, 0);
    std::memcpy(copy.data() + record, f + rec, 0x10);
    W32(copy.data() + record, (step << 8) | type);
    W16(copy.data() + record + 4, uint16_t(out.width));
    W16(copy.data() + record + 6, uint16_t(out.height));
    out.pixels = record + 0x10;
    for (uint32_t y = 0; y < out.height; y++)
        for (uint32_t x = 0; x < out.width; x++)
            copy[out.pixels + Texel(out, x, y)] = texels[size_t(y) * out.width + x];
    const uint32_t moved = uint32_t(copy.size()) - tail;  // the records after the texture, from here on
    copy.insert(copy.end(), file.begin() + tail, file.end());
    if (out.paletted) std::memcpy(copy.data() + palette + moved + 0x10, colours, sizeof(colours));
    copy.resize(Align(uint32_t(copy.size()), 16), 0);
    out.fake = uint32_t(copy.size());
    copy.resize(copy.size() + 16, 0);

    W16(copy.data() + 0xA, uint16_t(glyphs.size()));
    W32(copy.data() + 0x14, out.table);
    W32(copy.data() + 0x1C, record);
    return copy;
}

void Put(uint8_t* copy, const Layout& l, uint32_t slot, const keycaps::Mask& mask) {
    if (slot >= kSlots || !l.entry[slot]) return;
    const uint32_t k = l.scale;
    const uint32_t x0 = l.cell_x[slot], y0 = l.cell_y[slot];
    // in texels: the cell, and the mask in it
    const uint32_t cw = l.cell_w * k, ch = l.cell_h * k;
    const uint32_t mw = std::min(mask.width, cw), mh = std::min(mask.height, ch);
    uint8_t* pixels = copy + l.pixels;
    for (uint32_t y = 0; y < ch; y++) {
        for (uint32_t x = 0; x < cw; x++) {
            uint8_t a = x < mw && y < mh ? mask.alpha[size_t(y) * mask.width + x] : 0;
            pixels[Texel(l, x0 * k + x, y0 * k + y)] = l.paletted ? l.level[(a + 8) / 17] : a;
        }
    }
    // the glyph in the font's units
    const uint32_t w = (mw + k - 1) / k, h = mh ? l.cell_h : 0;
    uint8_t* g = copy + l.entry[slot];
    g[2] = uint8_t(w);
    g[3] = uint8_t(h);
    W16(g + 4, uint16_t(x0));
    W16(g + 6, uint16_t(y0));
    g[8] = uint8_t(w ? w + 2 : 0);  // advance: the cap and a gap
    g[9] = 1;
    g[10] = uint8_t(l.top);
    g[11] = 0;  // no kerning pairs
}

void ScaleUV(uint8_t* font, const Layout& l) {
    if (l.scale <= 1) return;
    // as the font's init sets them (default.xbe 0x181DE0): 1/width and 1/height of a swizzled texture, else 1
    float u = l.swizzled ? float(l.scale) / float(l.width) : float(l.scale);
    float v = l.swizzled ? float(l.scale) / float(l.height) : float(l.scale);
    std::memcpy(font + 0x7C, &u, 4);
    std::memcpy(font + 0x78, &v, 4);
}

}  // namespace fontcaps
