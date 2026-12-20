#pragma once
// The game's fonts drawn again from a TrueType font of the same design, for the font copies (src/common/font_caps.h,
// docs/menus.md "Font texture").
//
// Each glyph of the game's font is drawn from the TrueType glyph of its code (Latin-1, the codes are Unicode's) into
// the glyph's own box of the finer texture, grown by a texel each side, so the advances and the layout stay the
// game's. The TrueType font is sized so its capital E is as tall as the game font's, its baseline put where the game
// font's E stands, and each glyph centred where the game glyph's ink is; a glyph too high for its box is drawn
// smaller, one still too wide narrower. A font with a drop shadow (the FEFonts, comicFont:
// a black copy of the white fill moved by a few texels) gets the shadow at the offset its own texture shows.
// Glyphs the TrueType font has no glyph for, and the keycap codes, keep what the finer texture had.
#include <cstdint>
#include <string>
#include <vector>

#include "common/glyph_scale.h"

namespace fontvector {

struct Result {
    uint32_t drawn = 0;     // glyphs drawn from the TrueType font
    uint32_t skipped = 0;   // glyphs it has none for
    float clipped = 0;      // the most of a glyph's ink that fell outside its box (0 to 1)
    uint32_t clipped_code = 0;
    int shadow_x = 0, shadow_y = 0;  // the drop shadow's offset in texels (0, 0: none)
    float width = 1;        // the TrueType glyphs' width scale, to the game font's
    float ink = 1;          // the letters' and digits' fill drawn, to the game font's: its weight
};

// the texels a glyph's box grows by on each side in the copy: the game's boxes end where their ink does, and a
// TrueType glyph's edges, a little wider, need the room
constexpr uint32_t kRoom = 1;

// where a glyph goes: its index in the font's glyph table, and the corner of its grown box in the copy's texture, in
// the font's units
struct Place {
    uint32_t index, u, v;
};

// draws the glyphs of font (an .xfn as the archive has it, texture its texels in rows) that places names into their
// grown boxes in fine, the copy's texture factor times finer; false (fine as it was) when ttf is not a font this can
// read or the game font has no capital E to size it by
bool Redraw(const uint8_t* font, const glyphscale::Grey& texture, const std::vector<uint8_t>& ttf, uint32_t factor,
            const std::vector<Place>& places, glyphscale::Grey& fine, Result* result = nullptr,
            std::string* why = nullptr);

}  // namespace fontvector
