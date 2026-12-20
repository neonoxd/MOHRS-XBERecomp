#include "common/font_vector.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "imstb_truetype.h"

namespace fontvector {

namespace {

constexpr float kSqueeze = 0.6f;  // the narrowest a glyph is drawn to fit its box, times its width

constexpr uint32_t kGlyph = 12;
constexpr uint32_t kWide = 0x40000;
constexpr uint32_t kFirstCap = 0x80, kCaps = 32;  // the keycaps' codes (font_caps.h)
constexpr float kInk = 0.02f;                     // less coverage than this is no ink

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

struct Box {
    uint32_t code, w, h, u, v;
    int xo, yo;
    uint32_t index;
};

// where a plane's ink is in a box: its edges, a partly covered edge texel counting as that much of it
struct Ink {
    bool any = false;
    float left = 0, right = 0, top = 0, bottom = 0;  // from the box's corner, in texels
};

Ink InkOf(const std::vector<float>& plane, uint32_t width, const Box& b) {
    Ink ink;
    int first_x = -1, last_x = -1, first_y = -1, last_y = -1;
    std::vector<float> cols(b.w, 0.0f), rows(b.h, 0.0f);
    for (uint32_t y = 0; y < b.h; y++) {
        for (uint32_t x = 0; x < b.w; x++) {
            float c = plane[size_t(b.v + y) * width + b.u + x];
            cols[x] = std::max(cols[x], c);
            rows[y] = std::max(rows[y], c);
        }
    }
    for (uint32_t x = 0; x < b.w; x++) {
        if (cols[x] <= kInk) continue;
        if (first_x < 0) first_x = int(x);
        last_x = int(x);
    }
    for (uint32_t y = 0; y < b.h; y++) {
        if (rows[y] <= kInk) continue;
        if (first_y < 0) first_y = int(y);
        last_y = int(y);
    }
    if (first_x < 0 || first_y < 0) return ink;
    ink.any = true;
    ink.left = float(first_x) + 1 - std::min(cols[size_t(first_x)], 1.0f);
    ink.right = float(last_x) + std::min(cols[size_t(last_x)], 1.0f);
    ink.top = float(first_y) + 1 - std::min(rows[size_t(first_y)], 1.0f);
    ink.bottom = float(last_y) + std::min(rows[size_t(last_y)], 1.0f);
    return ink;
}

// the offset of the black copy behind the white fill that explains the texture's coverage best; (0, 0) when the
// texture has hardly any dark ink
void ShadowOf(const glyphscale::Grey& t, const std::vector<float>& fill, int& sx, int& sy) {
    sx = sy = 0;
    double alpha = 0, dark = 0;
    for (size_t i = 0; i < fill.size(); i++) alpha += t.alpha[i], dark += t.alpha[i] - fill[i];
    if (alpha <= 0 || dark < alpha * 0.05) return;
    const int w = int(t.width), h = int(t.height);
    double best = -1;
    for (int dy = -4; dy <= 4; dy++) {
        for (int dx = -4; dx <= 4; dx++) {
            if (!dx && !dy) continue;
            double err = 0;
            for (int y = 0; y < h; y++) {
                for (int x = 0; x < w; x++) {
                    int fx = x - dx, fy = y - dy;
                    float s = fx >= 0 && fy >= 0 && fx < w && fy < h ? fill[size_t(fy) * w + fx] : 0.0f;
                    size_t i = size_t(y) * w + x;
                    err += std::fabs(std::max(fill[i], s) - t.alpha[i]);
                }
            }
            if (best < 0 || err < best) best = err, sx = dx, sy = dy;
        }
    }
}

}  // namespace

bool Redraw(const uint8_t* font, const glyphscale::Grey& t, const std::vector<uint8_t>& ttf, uint32_t k,
            const std::vector<Place>& places, glyphscale::Grey& fine, Result* result, std::string* why) {
    auto fail = [&](const char* text) {
        if (why) *why = text;
        return false;
    };
    Result r;
    if (R32(font + 0xC) & kWide) return fail("16-byte glyphs");
    if (!k || fine.alpha.size() != size_t(fine.width) * fine.height || fine.grey.size() != fine.alpha.size())
        return fail("texture sizes");
    stbtt_fontinfo info;
    if (ttf.size() < 12 || !stbtt_InitFont(&info, ttf.data(), stbtt_GetFontOffsetForIndex(ttf.data(), 0)))
        return fail("not a TrueType font");

    // the game font's glyphs, and its fill: what is white of it (all of an alpha font)
    std::vector<Box> boxes;
    const uint32_t count = R16(font + 0xA), table = R32(font + 0x14);
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t* e = font + table + i * kGlyph;
        Box b{R16(e), e[2], e[3], R16(e + 4), R16(e + 6), int8_t(e[9]), int8_t(e[10]), i};
        if (b.w && b.h && b.u + b.w <= t.width && b.v + b.h <= t.height) boxes.push_back(b);
    }
    std::vector<float> fill(t.alpha.size());
    for (size_t i = 0; i < fill.size(); i++) fill[i] = t.alpha[i] * t.grey[i];
    ShadowOf(t, fill, r.shadow_x, r.shadow_y);

    // the size: the capital E as tall as the game's, standing on its baseline
    const Box* e = nullptr;
    for (const Box& b : boxes)
        if (b.code == 'E') e = &b;
    if (!e) return fail("no capital E");
    Ink e_ink = InkOf(fill, t.width, *e);
    int ex0, ey0, ex1, ey1;
    if (!e_ink.any || !stbtt_GetCodepointBox(&info, 'E', &ex0, &ey0, &ex1, &ey1) || ey1 <= ey0)
        return fail("no capital E to size by");
    const float scale = (e_ink.bottom - e_ink.top) / float(ey1 - ey0);  // texels per font unit
    const float baseline = float(e->yo) + e_ink.bottom - float(ey0) * scale;  // from the line's top

    // the width: letters and digits as wide as the game's, together
    double game_w = 0, ttf_w = 0;
    for (const Box& b : boxes) {
        bool letter = (b.code >= 'A' && b.code <= 'Z') || (b.code >= 'a' && b.code <= 'z') || (b.code >= '0' && b.code <= '9');
        int g = letter ? stbtt_FindGlyphIndex(&info, int(b.code)) : 0;
        int x0, y0, x1, y1;
        if (!g || !stbtt_GetGlyphBox(&info, g, &x0, &y0, &x1, &y1)) continue;
        Ink ink = InkOf(fill, t.width, b);
        if (!ink.any) continue;
        game_w += ink.right - ink.left;
        ttf_w += float(x1 - x0) * scale;
    }
    r.width = ttf_w > 0 ? float(std::clamp(game_w / ttf_w, 0.7, 1.15)) : 1.0f;

    const uint32_t W = fine.width;
    const float fk = float(k);
    const int margin = int(5 * k);  // room around a box for ink that falls outside it and the shadow's offset
    std::vector<uint8_t> bitmap;
    double ink_drawn = 0, ink_game = 0;
    std::vector<const Box*> by_index(count, nullptr);
    for (const Box& b : boxes) by_index[b.index] = &b;
    const int room = int(kRoom * k);  // the grown box's edge to the game box's, finer texels
    for (const Place& place : places) {
        if (place.index >= count || !by_index[place.index]) continue;
        const Box& b = *by_index[place.index];
        if (b.code >= kFirstCap && b.code < kFirstCap + kCaps) continue;
        if ((place.u + b.w + 2 * kRoom) * k > fine.width || (place.v + b.h + 2 * kRoom) * k > fine.height) continue;
        int g = stbtt_FindGlyphIndex(&info, int(b.code));
        int x0, y0, x1, y1;
        Ink ink = InkOf(fill, t.width, b);
        if (!g || !ink.any || !stbtt_GetGlyphBox(&info, g, &x0, &y0, &x1, &y1)) {
            r.skipped++;
            continue;
        }
        // a glyph larger than its box with its shadow (a symbol the two designs draw at other sizes) made smaller
        const float room_w = float(b.w + kRoom) * fk - float(std::abs(r.shadow_x)) * fk;
        const float room_h = float(b.h + kRoom) * fk - float(std::abs(r.shadow_y)) * fk;
        // too high: smaller; then still too wide (a letter the TrueType font gives wider serifs, the l and i of a
        // typewriter font): narrower, down to kSqueeze, what is left past the box's edge cut off
        float fit = 1, squeeze = 1;
        if (y1 > y0 && room_h > 0) fit = std::min(fit, room_h / (float(y1 - y0) * scale * fk));
        if (fit > 0.92f) fit = 1;  // a letter a little higher than the game's keeps its size
        if (x1 > x0 && room_w > 0) squeeze = room_w / (float(x1 - x0) * scale * r.width * fk * fit);
        squeeze = squeeze > 0.92f ? 1 : std::max(squeeze, kSqueeze);
        // the pen in finer texels from the game box's corner: the TrueType ink's middle on the game ink's
        const float sx = scale * r.width * fk * fit * squeeze, sy = scale * fk * fit;
        const float pen_x = (ink.left + ink.right) * 0.5f * fk - float(x0 + x1) * 0.5f * sx;
        float pen_y = (baseline - float(b.yo)) * fk;
        // a glyph the game sets at another height than the TrueType font does (an underscore, a middle dot, a
        // macron), which would leave its box there: its ink's middle on the game ink's too
        const float ink_top = pen_y - float(y1) * sy, ink_bottom = pen_y - float(y0) * sy;
        if (ink_top < -float(room) || ink_bottom > float(b.h) * fk + float(room))
            pen_y += (ink.top + ink.bottom) * 0.5f * fk - (ink_top + ink_bottom) * 0.5f;
        const float px = std::floor(pen_x), py = std::floor(pen_y);
        int ix0, iy0, ix1, iy1;
        stbtt_GetGlyphBitmapBoxSubpixel(&info, g, sx, sy, pen_x - px, pen_y - py, &ix0, &iy0, &ix1, &iy1);
        const int bw = ix1 - ix0, bh = iy1 - iy0;
        if (bw <= 0 || bh <= 0) {
            r.skipped++;
            continue;
        }
        bitmap.assign(size_t(bw) * bh, 0);
        stbtt_MakeGlyphBitmapSubpixel(&info, bitmap.data(), bw, bh, bw, sx, sy, pen_x - px, pen_y - py, g);

        // the fill on the grown box and a margin around it, finer texels from the grown box's corner
        const int box_w = int((b.w + 2 * kRoom) * k), box_h = int((b.h + 2 * kRoom) * k);
        const int area_w = box_w + 2 * margin, area_h = box_h + 2 * margin;
        std::vector<float> f(size_t(area_w) * area_h, 0.0f);
        double total = 0;
        for (int y = 0; y < bh; y++) {
            for (int x = 0; x < bw; x++) {
                float c = float(bitmap[size_t(y) * bw + x]) / 255.0f;
                if (c <= 0) continue;
                int ax = int(px) + ix0 + x + room + margin, ay = int(py) + iy0 + y + room + margin;
                total += c;
                if (ax >= 0 && ay >= 0 && ax < area_w && ay < area_h) f[size_t(ay) * area_w + ax] = c;
            }
        }
        // into the grown box: the fill over its shadow
        const int dx = r.shadow_x * int(k), dy = r.shadow_y * int(k);
        const bool shadow = r.shadow_x || r.shadow_y;
        double inside = 0;
        for (int y = 0; y < box_h; y++) {
            for (int x = 0; x < box_w; x++) {
                int ax = x + margin, ay = y + margin;
                float c = f[size_t(ay) * area_w + ax];
                float s = 0;
                if (shadow) {
                    int sx0 = ax - dx, sy0 = ay - dy;
                    if (sx0 >= 0 && sy0 >= 0 && sx0 < area_w && sy0 < area_h) s = f[size_t(sy0) * area_w + sx0];
                }
                inside += c;
                float a = c + s * (1 - c);
                size_t at = size_t(place.v * k + uint32_t(y)) * W + place.u * k + uint32_t(x);
                fine.alpha[at] = a;
                fine.grey[at] = a > 1.0f / 255.0f ? c / a : 1.0f;
            }
        }
        if ((b.code >= 'A' && b.code <= 'Z') || (b.code >= 'a' && b.code <= 'z') || (b.code >= '0' && b.code <= '9')) {
            ink_drawn += total / double(k * k);
            for (uint32_t y = 0; y < b.h; y++)
                for (uint32_t x = 0; x < b.w; x++) ink_game += fill[size_t(b.v + y) * t.width + b.u + x];
        }
        if (total > 0) {
            float lost = float(1.0 - inside / total);
            if (lost > r.clipped) r.clipped = lost, r.clipped_code = b.code;
        }
        r.drawn++;
    }
    r.ink = ink_game > 0 ? float(ink_drawn / ink_game) : 1.0f;
    if (result) *result = r;
    return true;
}

}  // namespace fontvector
