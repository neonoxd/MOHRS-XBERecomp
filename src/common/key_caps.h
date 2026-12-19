#pragma once
// Keyboard keycaps drawn on the host for the menus' button prompts (docs/menus.md "Button prompts"), and the game's
// .xsh image files they go into.
//
// A cap is drawn with GDI at four times its size, white shapes on black as coverage, and box-filtered down: a dark
// rim, a light top face over a darker front edge and a soft shadow, with a key name or a mark on the face. It is
// stored as the menus' button images are: 8-bit palette indices in the console's swizzled order, with a palette of 16
// alpha levels by 16 shades of one warm grey (index = alpha * 16 + shade).
//
// An .xsh file is "SHPX", its total size at +4, the offset of its first record at +0x14. A record starts with a type
// byte and the offset of the next record in the next three bytes (0 for the last), width and height at +4 and +6, its
// data at +0x10. Type 0x7B is an 8-bit image, 0x2A its palette (BGRA, the entries the width says), others name and
// describe it. The game's draw reads 256 palette entries whatever the record holds.
#include <array>
#include <cstdint>
#include <string>
#include <cstddef>
#include <vector>

namespace keycaps {

enum class Mark : uint8_t {
    Text,       // the key's name
    Enter,      // a return arrow
    Backspace,  // a left-pointing tag with a cross
    Arrows,     // four arrowheads, the arrow keys
    Up,         // one arrowhead, an arrow key
    Down,
    Left,
    Right,
    MouseLeft,  // a mouse with that button filled (DrawGlyph only: no key around it)
    MouseRight,
    MouseMiddle,
    WheelUp,    // a mouse with its wheel filled and an arrowhead
    WheelDown,
};

struct Cap {
    Mark mark = Mark::Text;
    std::string text;  // Mark::Text: what the face says, short and upper case reads best
};

// size x size straight-alpha BGRA, rows from the top; empty when GDI could not draw
std::vector<uint8_t> Draw(const Cap& cap, uint32_t size);

// A glyph for the game's fonts (src/common/font_caps.h): one channel of coverage, the key filled and its name or mark
// cut out of it (a mouse is drawn as itself), height rows high and as wide as the name needs, at most three heights
struct Mask {
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> alpha;  // rows from the top
};
Mask DrawGlyph(const Cap& cap, uint32_t height);

// the cap for a key's label as the bindings name it ("E", "Left Mouse", "Wheel Up", "Enter", "Up")
Cap CapFor(const std::string& label);

// palette indices (swizzled) and the 256 entries (BGRA)
struct Paletted {
    std::vector<uint8_t> indices;
    std::array<uint32_t, 256> palette{};
};
Paletted Encode(const std::vector<uint8_t>& bgra, uint32_t width, uint32_t height);

// the console's texel order for a swizzled power-of-two texture: the offset of (x, y)
uint32_t Swizzle(uint32_t x, uint32_t y, uint32_t width, uint32_t height);

// where an 8-bit .xsh image keeps its pieces; offsets into the file
struct Shape {
    uint32_t image = 0;    // the image record
    uint32_t pixels = 0;   // its indices
    uint32_t width = 0, height = 0;
    uint32_t palette = 0;  // the palette record
    uint32_t colours = 0;  // its entries
    uint32_t count = 0;    // entries room for, from the record's size
};
// false when the file is not one 8-bit image with a palette
bool Parse(const std::vector<uint8_t>& file, Shape& out);

// the file with a palette record of 256 entries in place of its own (the entries it had first, the rest zero), every
// other record as it was; empty when Parse fails
std::vector<uint8_t> WithFullPalette(const std::vector<uint8_t>& file);

// A file of WithFullPalette's with its image factor times as wide and high (the image record's data on 128 bytes, the
// records after it as they were), the image filtered up as the GPU filters it (UpscaleIndexed); the image loaders
// draw a swizzled texture by fractions of it, so the art shows the same, finer. Empty when Parse fails.
std::vector<uint8_t> Scaled(const std::vector<uint8_t>& full, uint32_t factor);

// rows of palette indices width x height, factor times as wide and high: each texel the colours around its centre
// filtered as the GPU's bilinear filter does. A colour that is in no entry in use takes an entry free allows (marked
// used then), the most common first; the rest take the entry in use nearest them. palette: BGRA, 256 entries.
std::vector<uint8_t> UpscaleIndexed(const std::vector<uint8_t>& rows, uint32_t width, uint32_t height,
                                    uint32_t factor, uint32_t palette[256], bool free[256]);
// the same for 8-bit alpha
std::vector<uint8_t> UpscaleAlpha(const std::vector<uint8_t>& rows, uint32_t width, uint32_t height,
                                  uint32_t factor);

}  // namespace keycaps
