#pragma once
// The TrueType fonts the game's fonts are drawn from (src/common/font_vector.h, docs/menus.md "Font texture").
//
// | Game font | TrueType font |
// |---|---|
// | FEFont12-26 (menus) | EB Garamond Medium, in the executable |
// | PauseScreenFont | EB Garamond Regular, in the executable |
// | subtitleFont, objFont | Lucida Console from the Windows fonts folder, else Cousine, in the executable |
// | Arial14, Arial16, debugFont | Arial from the Windows fonts folder |
// | comicFont | none (its own glyphs, made finer) |
//
// MOHRS_FONTS=upscaled leaves every font with its own glyphs.
#include <cstdint>
#include <string>
#include <vector>

namespace fontfaces {

// the TrueType font for a game font by its file name (FEFont14.xfn), nullptr for none; *what names it for the log
const std::vector<uint8_t>* For(const std::string& name, std::string* what = nullptr);

}  // namespace fontfaces
