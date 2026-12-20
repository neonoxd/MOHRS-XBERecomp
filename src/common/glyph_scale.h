#pragma once
// A font's texture made finer for the font copies (src/common/font_caps.h, docs/menus.md "Font texture").
//
// The game's fonts are grey: each texel is a coverage (its alpha) and a grey level where it shows (white fill, black
// outline or shadow). Filtering the texels up as the GPU does only gives the same soft text with more texels. This
// draws the outlines again at the finer size:
// - a font with partly covered texels at its edges (anti-aliased: FEFont, Arial, PauseScreenFont, debugFont) gets its
//   edges sharpened, each of its texels keeping its coverage: the finer texels under a texel average to it;
// - a font whose texels are all or nothing (objFont, subtitleFont, comicFont) has its outline smoothed, its steps
//   rounded into slopes and curves, before it is cut at half coverage.
// Either way an edge ends up about one finer texel wide.
#include <cstdint>
#include <vector>

namespace glyphscale {

// texels in rows from the top, each 0 to 1
struct Grey {
    uint32_t width = 0, height = 0;
    std::vector<float> alpha;  // coverage
    std::vector<float> grey;   // the colour's level where alpha is not 0
};

// true when hardly any covered texel is only partly covered
bool AllOrNothing(const Grey& in);

// factor times as wide and high
Grey Upscale(const Grey& in, uint32_t factor);
// the same, all_or_nothing saying which kind of font the texels are from (a single glyph cannot tell)
Grey Upscale(const Grey& in, uint32_t factor, bool all_or_nothing);

// the texels as palette indices: a colour an entry in use (not free) is close to takes that entry, the others take
// free entries (marked used then), the most common first, the rest the nearest entry in use; uncovered texels take
// clear. palette: BGRA, 256 entries.
std::vector<uint8_t> Indexed(const Grey& in, uint32_t palette[256], bool free[256], uint8_t clear);

}  // namespace glyphscale
