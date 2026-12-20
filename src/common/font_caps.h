#pragma once
// Keycaps in the game's text: the fonts get glyphs for character codes 0x80 to 0x9F that show keys
// (docs/menus.md "Keys in text").
//
// A font (.xfn) is "FntX": glyph count at +0xA, flags at +0xC (0x40000: 16-byte glyphs), the glyph table's offset at
// +0x14, the kerning table's at +0x18, the texture record's at +0x1C, all from the file's start. A glyph is 12 bytes:
// its code, width and height (bytes), u and v in the texture (16 bits each), advance, x and y offsets (signed bytes)
// and its kerning pairs' count; the table is sorted by code. The texture record is one of the .xsh records
// (src/common/key_caps.h): type 0x7B an 8-bit paletted image, 0x64 8-bit alpha, flag 0x2000 at +0xC swizzled; the
// records after it hold the palette (0x2A) and the "i" record whose flag 0x10 gives the game room for the texture's
// runtime header. The font's draw reads it all from the file as loaded, with the text's colour applied.
//
// The copy keeps the file as it is and adds after it a glyph table with 32 more codes (the codes the font had there,
// empty boxes in some, are replaced) and a texture of its own, followed by the records that came after the font's;
// +0x14, +0xA and +0x1C point there. The texture holds the font's glyphs packed again, each box grown by
// fontvector::kRoom on every side (offsets moved to match, advances and kerning kept), and below them a band of
// cells, one per code. It has twice the texels each way: the glyphs drawn again from a TrueType font of the same
// design when one is given (src/common/font_vector.h), the rest made finer (src/common/glyph_scale.h), and keycaps
// drawn at that size; the glyph table stays in the font's units and the font's texture coordinate scale is set to
// match (ScaleUV). A keycap is coverage: white
// with its alpha (a palette of 15 white alpha levels in indices the font does not use, for a paletted font).
#include <cstdint>
#include <string>
#include <vector>

#include "common/font_vector.h"
#include "common/key_caps.h"

namespace fontcaps {

constexpr uint8_t kFirst = 0x80;  // the codes the keycaps take
constexpr uint32_t kSlots = 32;

// where the copy keeps what a keycap writes; offsets into the copy
struct Layout {
    uint32_t table = 0;           // the glyph table
    uint32_t entry[kSlots] = {};  // each code's glyph
    uint32_t pixels = 0;          // the texture's data
    uint32_t width = 0, height = 0;  // the texture's texels
    uint32_t scale = 1;           // texels to the font's units
    bool swizzled = false;
    bool paletted = false;
    uint8_t level[16] = {};       // paletted: the index of each alpha level (0 clear)
    uint32_t cell_x[kSlots] = {}, cell_y[kSlots] = {};  // in the font's units
    uint32_t cell_w = 0, cell_h = 0;  // a cell's room; a keycap is cell_h high (cell_h * scale texels)
    int8_t top = 0;               // a keycap's y offset, as the font's capitals sit
    uint32_t fake = 0;            // 8 bytes for a texture header naming the data (MarkDirty)
};

// the copy, or empty when the file is not a font this can extend (why in *why). With ttf, a TrueType font of the
// same design, the glyphs it has are drawn from it (src/common/font_vector.h, what was drawn in *drawn); a TrueType
// font that cannot be used leaves the font's own glyphs, its reason in *why.
std::vector<uint8_t> Extend(const std::vector<uint8_t>& file, Layout& out, std::string* why = nullptr,
                            const std::vector<uint8_t>* ttf = nullptr, fontvector::Result* drawn = nullptr);

// writes slot's keycap into a copy (mask cell_h * scale texels high; wider ones are cut), its glyph as wide as the
// mask; an empty mask empties the slot
void Put(uint8_t* copy, const Layout& layout, uint32_t slot, const keycaps::Mask& mask);

// the font's texture coordinate scale (+0x7C u, +0x78 v), which its init (default.xbe 0x181DE0) sets from the
// texture's size: scale times that, so the glyph table's units still fall on the same texels
void ScaleUV(uint8_t* font, const Layout& layout);

// the glyph for code in a font file (or copy) as the game's lookup finds it; 0 when none
uint32_t Find(const uint8_t* font, uint32_t code);

}  // namespace fontcaps
