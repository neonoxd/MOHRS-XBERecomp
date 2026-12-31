#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "cpu/x86_context.h"

// The menus' button prompts and the hint text show keyboard keys while the keyboard and mouse were used last, the
// console's buttons while a controller was (docs/menus.md "Button prompts").
//
// The prompt images (X_button.xsh A, Tri_button.xsh B, DPad_blank.xsh the dpad, Squ_button.xsh X, Cir_button.xsh Y)
// are drawn straight from the file's bytes: the archive lookup hands back the file in the archive's memory and the
// image's texture and palette point into it. The lookup gives the game a guest copy of each instead, made once
// (a palette of 256 entries in place of the file's own, src/common/key_caps.h), and each FEng update writes into that
// copy either the console's art or a keycap; the renderer sees the bytes change and uploads them again.
//
// The controller layout screens (ControllerPreset1-4.fng, CustomController.fng, CustomController2.fng) draw the same
// files as labels on the pad's picture, so their image paths are renamed in place, controller_buttons to
// pad_layout_buttons (the same length): the image loaders key their caches by the whole path while the archive
// finds a file by its name alone, so those screens load the archive's own files and keep the console's art.
namespace game {

using GuestFunction = void (*)(X86Context&, uint8_t*);

// the archive's file lookup (cdecl: archive, path, flags): true when the prompts took the call (ctx.eax set),
// false to leave it to the caller
bool PromptFile(X86Context& ctx, uint8_t* base, GuestFunction original, const std::string& path);
// guest thread, each FEng update (engine: its this): every copy shows what the device used last presses, and so
// does the pause screen's "Press START to resume mission" line
void PromptFrame(uint32_t engine);
// Each joined slot has its own MPWaitingJoin.fng instance and input mask.
void ReadyPrompt(uint32_t package, bool keyboard);

// the hint and popup text table's string by index (thiscall: table, index; ret 4; default.xbe 0x11E7D0): for a
// keyboard player the controls it names become the keys bound (src/common/prompt_text.h). Its callers copy the
// string or keep the pointer while they show it, so a hint keeps the words it was shown with.
void PromptString(X86Context& ctx, uint8_t* base, GuestFunction original);

// a font's init (cdecl: font; default.xbe 0x181DE0, through the font driver's table), which makes its texture from
// the texture record and sets the texture coordinate scale from its size: for a font copy with a finer texture the
// scale is set again to match its glyph table (src/common/font_caps.h ScaleUV)
void PromptFontInit(X86Context& ctx, uint8_t* base, GuestFunction original);

// what a key is called on a keycap: upper case and short ("ESC", "SPACE", "PGUP")
std::string CapText(const std::string& label);

// Keys in text (docs/menus.md "Keys in text"): every font the archive lookup gives is a copy with 32 glyphs of our
// own at codes 0x80 to 0x9F (src/common/font_caps.h), each a key's keycap drawn at that font's size. The keys as
// text of those codes, a space between, a key taking a code while it is shown; "" when the fonts have none, or for
// no keys. Guest thread.
std::string KeyCaps(const std::vector<std::string>& labels);

}  // namespace game
