#include "common/button_prompts.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <vector>

#include "common/feng.h"
#include "common/font_caps.h"
#include "common/font_faces.h"
#include "common/guest_block.h"
#include "common/key_caps.h"
#include "common/mouse_keyboard.h"
#include "common/options_package.h"
#include "common/prompt_text.h"
#include "core/log.h"
#include "gpu/texture.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"

namespace game {

namespace {

using keycaps::Cap;
using keycaps::Mark;

enum class Role : uint8_t { A, B, DPad, X, Y };
struct Image {
    const char* file;
    Role role;
};
constexpr Image kImages[] = {{"X_button.xsh", Role::A},
                             {"Tri_button.xsh", Role::B},
                             {"DPad_blank.xsh", Role::DPad},
                             {"Squ_button.xsh", Role::X},
                             {"Cir_button.xsh", Role::Y}};

constexpr const char* kPadPackages[] = {"ControllerPreset1.fng", "ControllerPreset2.fng", "ControllerPreset3.fng",
                                        "ControllerPreset4.fng", "CustomController.fng",  "CustomController2.fng"};
// while one of these is open the whole screen is about the controller: every prompt shows its buttons
constexpr const char* kPadScreens[] = {"ControllerPreset1.fng", "ControllerPreset2.fng", "ControllerPreset3.fng",
                                       "ControllerPreset4.fng", "CustomController.fng",  "CustomController2.fng",
                                       "MPControllerLayout.fng", "MPCustomControllerOverlay.fng",
                                       "ControllerBackground.fng"};
bool g_pad_screen = false;  // guest thread: one of kPadScreens is open
constexpr char kFolder[] = "\\controller_buttons\\";
constexpr char kPadFolder[] = "\\pad_layout_buttons\\";
static_assert(sizeof(kFolder) == sizeof(kPadFolder), "renamed in place");
constexpr uint32_t kMaxImage = 1u << 20;

// MOHRS_PROMPTS: keys or pad shows those always (test runs)
enum class Force { None, Keys, Pad };
Force Forced() {
    static const Force f = [] {
        const char* v = std::getenv("MOHRS_PROMPTS");
        if (!v) return Force::None;
        if (_stricmp(v, "keys") == 0) return Force::Keys;
        if (_stricmp(v, "pad") == 0) return Force::Pad;
        return Force::None;
    }();
    return f;
}

std::string Lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](char c) { return char(std::tolower(uint8_t(c))); });
    return s;
}

std::string FileName(const std::string& path) {
    size_t slash = path.find_last_of("\\/");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

uint64_t Fnv(const uint8_t* p, size_t n) {
    uint64_t h = 0xCBF29CE484222325ull;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x100000001B3ull;
    return h;
}

// A copy holds the game's runtime state as the archive's file would: the texture header the image loaders keep in
// its "i" record, a font's fields. A new load of the archive (a level's, the pause screen's) gives the game the file
// as it is on disc, so a copy of it starts again from the file. Eight bytes at +0x60 of the archive's file, zero in
// the fonts and these images, name the copy made from this load of it; a new load has them zero again.
constexpr uint32_t kLoadMark = 0x60;
constexpr uint32_t kLoadMagic = 0x7061434B;  // "KCap"

// true when the archive's file at original still names copy, the copy made from this load of it
bool SameLoad(uint32_t original, uint32_t copy) {
    if (!original || !copy || !mem::IsCommittedRange(original + kLoadMark, 8)) return false;
    return kernel::R32(original + kLoadMark) == kLoadMagic && kernel::R32(original + kLoadMark + 4) == copy;
}

// names copy in the archive's file, where those bytes are free
void MarkLoad(uint32_t original, uint32_t copy) {
    if (!mem::IsCommittedRange(original + kLoadMark, 8)) return;
    uint32_t a = kernel::R32(original + kLoadMark), b = kernel::R32(original + kLoadMark + 4);
    if ((a || b) && a != kLoadMagic) return;
    kernel::W32(original + kLoadMark, kLoadMagic);
    kernel::W32(original + kLoadMark + 4, copy);
}

// a prompt image the game was given: the archive's file it stands for and the guest copy
struct Copy {
    Role role;
    std::string name;
    uint64_t hash = 0;           // of the archive's file
    std::vector<uint8_t> file;   // that file with a full palette: the console's art
    keycaps::Shape shape;
    GuestBlock block{GuestBlock::Memory::Contiguous};  // the texture's data: where D3D's physical address reaches
    uint32_t original = 0;       // the archive's file it was last given for
};
std::deque<Copy> g_copies;  // guest thread

struct Drawn {
    Mark mark;
    std::string text;
    uint32_t size, inner;
    keycaps::Paletted image;
};
std::deque<Drawn> g_drawn;  // guest thread, each cap drawn once at each size

// a cap inner texels wide in the middle of an image size texels wide
const keycaps::Paletted* DrawnCap(const Cap& cap, uint32_t size, uint32_t inner) {
    for (const Drawn& d : g_drawn)
        if (d.mark == cap.mark && d.text == cap.text && d.size == size && d.inner == inner) return &d.image;
    std::vector<uint8_t> px = keycaps::Draw(cap, inner);
    if (px.empty()) {
        LOGE("Prompts: could not draw the %s keycap", cap.text.c_str());
        return nullptr;
    }
    if (inner != size) {
        std::vector<uint8_t> framed(size_t(size) * size * 4, 0);
        uint32_t at = (size - inner) / 2;
        for (uint32_t y = 0; y < inner; y++)
            std::memcpy(framed.data() + ((size_t(y) + at) * size + at) * 4, px.data() + size_t(y) * inner * 4, size_t(inner) * 4);
        px = std::move(framed);
    }
    g_drawn.push_back({cap.mark, cap.text, size, inner, keycaps::Encode(px, size, size)});
    return &g_drawn.back().image;
}

// the key B's prompt names: the pause key where it backs out, else Backspace (src/common/mouse_keyboard.h)
Cap BackCap() {
    if (input::PauseKeyBacks()) {
        std::string key = input::PromptKey("pause");
        bool mouse = key.find("Mouse") != std::string::npos || key.find("Wheel") != std::string::npos;
        if (!key.empty() && !mouse) {
            std::string text = CapText(key);
            if (text == "BACKSPACE") return {Mark::Backspace, ""};
            if (text == "ENTER") return {Mark::Enter, ""};
            return {Mark::Text, text};
        }
    }
    return {Mark::Backspace, ""};
}

// the keyboard and mouse used last, unless MOHRS_PROMPTS says: the keys the text names
bool KeysInText() {
    Force force = Forced();
    return force == Force::Keys || (force == Force::None && input::KeyboardActive());
}

// the same for the prompt images, but never on a controller layout screen
bool KeysShown() { return !g_pad_screen && KeysInText(); }

// what each role shows for a keyboard player this frame; false keeps the console's art
struct Wanted {
    bool keys = false;
    bool has[5] = {};
    Cap cap[5];
};
Wanted WantNow() {
    Wanted w;
    w.keys = KeysShown();
    if (!w.keys) return w;
    auto set = [&](Role r, Cap c) {
        w.has[size_t(r)] = true;
        w.cap[size_t(r)] = std::move(c);
    };
    set(Role::A, {Mark::Enter, ""});
    set(Role::B, BackCap());
    set(Role::DPad, {Mark::Arrows, ""});
    for (Role r : {Role::X, Role::Y}) {
        std::string key = input::MenuButtonKey(r == Role::X ? 2 : 3);
        if (!key.empty()) set(r, {Mark::Text, CapText(key)});
    }
    return w;
}

void Show(Copy& c, const Wanted& w) {
    uint32_t va = c.block.Current();
    if (!va) return;
    const keycaps::Shape& s = c.shape;
    const uint8_t* pixels = c.file.data() + s.pixels;
    const uint8_t* colours = c.file.data() + s.colours;
    size_t r = size_t(c.role);
    if (w.keys && w.has[r]) {
        // the dpad's image is drawn a third larger than the buttons' (32 units to their 24): its key as large as theirs
        uint32_t inner = c.role == Role::DPad ? (s.width * 3 / 4) & ~1u : s.width;
        if (const keycaps::Paletted* p = DrawnCap(w.cap[r], s.width, inner)) {
            pixels = p->indices.data();
            colours = reinterpret_cast<const uint8_t*>(p->palette.data());
        }
    }
    uint8_t* guest = static_cast<uint8_t*>(kernel::HostPtr(va));
    size_t count = size_t(s.width) * s.height;
    if (std::memcmp(guest + s.pixels, pixels, count) != 0) std::memcpy(guest + s.pixels, pixels, count);
    if (std::memcmp(guest + s.colours, colours, 256 * 4) != 0) std::memcpy(guest + s.colours, colours, 256 * 4);
}

// a controller layout package: its images loaded from paths of their own
void RenamePadFolders(uint32_t va, const std::string& name) {
    if (!va || !mem::IsCommittedRange(va, 8) || kernel::R32(va) != 0xE76E4546) return;
    uint32_t size = 8 + kernel::R32(va + 4);
    if (size > (8u << 20) || !mem::IsCommittedRange(va, size)) return;
    uint8_t* p = static_cast<uint8_t*>(kernel::HostPtr(va));
    constexpr size_t n = sizeof(kFolder) - 1;
    int renamed = 0;
    for (size_t at = 0; at + n <= size; at++) {
        if (std::memcmp(p + at, kFolder, n) != 0) continue;
        std::memcpy(p + at, kPadFolder, n);
        renamed++;
        at += n - 1;
    }
    if (renamed) LOGR("Prompts: %s keeps the controller's buttons (%d images)", name.c_str(), renamed);
}

std::string KeyText(const std::string& label);  // below, with the fonts

// the keys the text names for each control (src/common/prompt_text.h)
prompts::Keys BoundKeys() {
    using prompts::Control;
    prompts::Keys keys;
    keys[Control::Action] = input::PromptKey("action");
    keys[Control::Jump] = input::PromptKey("jump");
    keys[Control::Crouch] = input::PromptKey("crouch");
    keys[Control::Fire] = input::PromptKey("fire");
    keys[Control::Pause] = input::PromptKey("pause");
    keys[Control::Back] = input::PromptKey("back");
    keys[Control::Aim] = input::PromptKey("aim_mode");
    keys[Control::Grenade] = input::PromptKey("grenade_throw");
    std::string up = input::PromptKey("sniper_zoom_up"), down = input::PromptKey("sniper_zoom_down");
    if (up == "Wheel Up" && down == "Wheel Down") keys[Control::Zoom] = "Mouse Wheel";
    else if (!up.empty() && !down.empty()) keys[Control::Zoom] = up + "/" + down;
    return keys;
}

// the keys with their keycaps, where the fonts have them
prompts::Keys ShownKeys() {
    prompts::Keys keys = BoundKeys();
    for (size_t c = 0; c < size_t(prompts::Control::Count); c++) {
        // the wheel as both its ways
        const std::string& name = keys.name[c];
        keys.shown[c] = KeyText(name == "Mouse Wheel" ? "Wheel Up/Wheel Down" : name);
    }
    return keys;
}

// The pause screen's "Press START to resume mission" (pause.loc, PRESS_START_TO_RESUME_MISSION and its
// _MINUS_BUTTON_WORD form) is a string object of Pause.fng and MPPause.fng. A string object keeps its text at +0x60:
// a wide buffer and its capacity in characters (room for one more, the end), as the screens' set text helper
// (default.xbe 0x138A40) fills it, with flag 0x400000 at +0x1C to have it laid out again. The line is written there
// in place, and only when it fits: the game's own line always does.
constexpr uint32_t kTextChanged = 0x400000;
struct PauseLine {
    std::string game;   // the text the game gave the object
    std::string shown;  // the text written over it
};
std::map<uint32_t, PauseLine> g_pause_lines;  // guest thread, by object

bool ReadWide(uint32_t object, std::string& out) {
    uint32_t buffer = kernel::R32(object + 0x60), capacity = kernel::R32(object + 0x64);
    if (!capacity || capacity > 1024 || !mem::IsCommittedRange(buffer, (capacity + 1) * 2)) return false;
    out.clear();
    for (uint32_t i = 0; i <= capacity; i++) {
        uint16_t c = kernel::R16(buffer + i * 2);
        if (!c) return true;
        if (c > 0xFF) return false;  // not Latin-1: a language the rewrite has no words for
        out += char(c);
    }
    return false;
}

// fits: the characters the buffer holds before its end, at least the game's line read from it
bool WriteWide(uint32_t object, const std::string& text, size_t fits) {
    uint32_t buffer = kernel::R32(object + 0x60);
    if (text.size() > fits || !mem::IsCommittedRange(buffer, uint32_t(fits + 1) * 2)) return false;
    for (size_t i = 0; i < text.size(); i++) kernel::W16(buffer + uint32_t(i) * 2, uint8_t(text[i]));
    kernel::W16(buffer + uint32_t(text.size()) * 2, 0);
    kernel::W32(object + 0x1C, kernel::R32(object + 0x1C) | kTextChanged);
    return true;
}

void ShowPauseLine(uint32_t object, bool keys) {
    std::string now;
    if (!ReadWide(object, now)) return;
    auto it = g_pause_lines.find(object);
    // the object holds the game's text unless it still holds what was written
    if (it == g_pause_lines.end() || now != it->second.shown) it = g_pause_lines.insert_or_assign(object, PauseLine{now, now}).first;
    PauseLine& line = it->second;
    std::string want = keys ? prompts::Rewrite(line.game, ShownKeys()) : line.game;
    size_t fits = std::max<size_t>(kernel::R32(object + 0x64), line.game.size());
    if (want != now && WriteWide(object, want, fits)) line.shown = want;
}

template <typename F>
void EachObject(uint32_t object, const F& visit, int depth, size_t& budget) {
    for (; depth <= 32 && budget && mem::IsCommittedRange(object, 0x68); object = kernel::R32(object + 4)) {
        --budget;
        if (kernel::R32(object + 0x18) == 5) EachObject(kernel::R32(object + 0x60), visit, depth + 1, budget);
        else visit(object, kernel::R32(object + 0x10));
    }
}

// the engine's open packages (+0xE4, next at +4, name at +0x0C)
template <typename F>
void EachPackage(uint32_t engine, F&& f) {
    if (!mem::IsCommittedRange(engine, 0x110)) return;
    for (uint32_t p = kernel::R32(engine + 0xE4), n = 0; mem::IsCommittedRange(p, 0xA4) && n < 128;
         p = kernel::R32(p + 4), n++) {
        uint32_t name = kernel::R32(p + 0x0C);
        if (mem::IsCommittedRange(name, 16)) f(p, kernel::ReadCString(name, 63));
    }
}

// a controller layout screen is in the engine's packages: shown, or previewed (the pause screen's Preferences page
// shows ControllerBackground.fng and the current preset beside its buttons)
bool PadScreenOpen(uint32_t engine) {
    bool open = false;
    EachPackage(engine, [&](uint32_t, const std::string& file) {
        for (const char* name : kPadScreens) open = open || _stricmp(file.c_str(), name) == 0;
    });
    return open;
}

void PauseLines(uint32_t engine, bool keys) {
    EachPackage(engine, [&](uint32_t p, const std::string& file) {
        if (_stricmp(file.c_str(), "Pause.fng") != 0 && _stricmp(file.c_str(), "MPPause.fng") != 0) return;
        size_t budget = 4096;
        EachObject(kernel::R32(p + 0x40), [keys](uint32_t object, uint32_t hash) {
            static const uint32_t kLines[] = {feng::Hash("Press START Text"), feng::Hash("Press START Text Minus Button Word")};
            if (hash == kLines[0] || hash == kLines[1]) ShowPauseLine(object, keys);
        }, 0, budget);
    });
}

// Keys in text (docs/menus.md "Keys in text"): every font the archive lookup gives gets a copy with glyphs for
// codes 0x80 to 0x9F (src/common/font_caps.h), and a key named in text takes one of them: its keycap is drawn into
// every font copy, at that font's size. A key keeps its code while it is used; the one used longest ago gives its
// code up when all are taken.
struct FontCopy {
    std::string name;
    uint64_t hash = 0;                  // of the archive's file
    std::vector<uint8_t> file;          // the copy as made, the keycaps not in it yet
    fontcaps::Layout layout;
    GuestBlock block{GuestBlock::Memory::Contiguous};
    uint32_t original = 0;
};
std::deque<FontCopy> g_fonts;  // guest thread

struct Slot {
    std::string label;  // the key it shows, "" free
    uint64_t used = 0;
};
// MPJoin.fng is cached across visits. Its Enter glyph must keep its code.
Slot g_slots[fontcaps::kSlots] = {{"Enter"}};  // guest thread
uint64_t g_slot_clock = 0;

struct DrawnMask {
    std::string label;
    uint32_t height;
    keycaps::Mask mask;
};
std::deque<DrawnMask> g_masks;  // guest thread, each keycap drawn once at each height

const keycaps::Mask& MaskFor(const std::string& label, uint32_t height) {
    for (const DrawnMask& d : g_masks)
        if (d.label == label && d.height == height) return d.mask;
    g_masks.push_back({label, height, keycaps::DrawGlyph(keycaps::CapFor(label), height)});
    if (g_masks.back().mask.alpha.empty()) LOGE("Prompts: could not draw the %s keycap", label.c_str());
    return g_masks.back().mask;
}

// the renderer uploads a texture again when its bytes change; a big one is only sampled, so the change is told
// through a texture header of our own naming the data (gpu::MarkDirty reads its type and physical address)
void Changed(const FontCopy& f, uint32_t va) {
    uint32_t header = va + f.layout.fake;
    kernel::W32(header, 0x00040001);  // a texture, one reference
    kernel::W32(header + 4, (va + f.layout.pixels) & 0x0FFFFFFF);
    gpu::MarkDirty(header);
}

void PutSlot(FontCopy& f, uint32_t slot) {
    uint32_t va = f.block.Current();
    if (!va) return;
    const std::string& label = g_slots[slot].label;
    keycaps::Mask none;
    fontcaps::Put(static_cast<uint8_t*>(kernel::HostPtr(va)), f.layout, slot,
                  label.empty() ? none : MaskFor(label, f.layout.cell_h * f.layout.scale));
}

// the font file at data: its length, to the end of the "i" record that ends its records; 0 when not a font. The
// header's +4 is not it: in a paletted font it ends before the palette.
uint32_t FontLength(uint32_t data) {
    if (!data || !mem::IsCommittedRange(data, 0x80) || kernel::R32(data) != 0x58746E46) return 0;  // "FntX"
    uint32_t at = kernel::R32(data + 0x1C);
    for (int n = 0; n < 16 && at < (4u << 20) && mem::IsCommittedRange(data + at, 0x10); n++) {
        uint32_t head = kernel::R32(data + at);
        if (!(head >> 8)) {
            if ((head & 0xFF) != 0x69) return 0;
            uint32_t end = at + 0x10 + kernel::R16(data + at + 4);
            return mem::IsCommittedRange(data, end) ? end : 0;
        }
        at += head >> 8;
    }
    return 0;
}

// the font at data given as a copy with keycap glyphs; false leaves the archive's file to the game
bool FontFile(X86Context& ctx, const std::string& name) {
    uint32_t data = ctx.eax;
    uint32_t size = FontLength(data);
    if (!size) return false;
    const uint8_t* bytes = static_cast<const uint8_t*>(kernel::HostPtr(data));
    // the marks this makes in the file are not part of it
    std::vector<uint8_t> file(bytes, bytes + size);
    std::memset(file.data() + kLoadMark, 0, 8);
    uint64_t hash = Fnv(file.data(), file.size());
    FontCopy* font = nullptr;
    for (FontCopy& f : g_fonts)
        if (f.hash == hash && f.original == data) font = &f;
    for (FontCopy& f : g_fonts)
        if (!font && f.hash == hash && !SameLoad(f.original, f.block.Current())) font = &f;
    if (!font) {
        fontcaps::Layout layout;
        std::string why, face;
        const std::vector<uint8_t>* ttf = fontfaces::For(name, &face);
        fontvector::Result drawn;
        std::vector<uint8_t> copy = fontcaps::Extend(file, layout, &why, ttf, &drawn);
        if (copy.empty()) {
            LOGE("Prompts: %s left without keycaps (%s)", name.c_str(), why.c_str());
            return false;
        }
        g_fonts.push_back({name, hash, std::move(copy), layout, GuestBlock(GuestBlock::Memory::Contiguous), 0});
        font = &g_fonts.back();
        LOGR("Prompts: %s given with keycaps (%ux%u, keycaps %u high)", name.c_str(), layout.width, layout.height,
             layout.cell_h);
        if (drawn.drawn)
            LOGR("Fonts: %s drawn from %s (%u glyphs, %u its own; width x%.2f, weight x%.2f, shadow %d,%d)",
                 name.c_str(), face.c_str(), drawn.drawn, drawn.skipped, drawn.width, drawn.ink, drawn.shadow_x,
                 drawn.shadow_y);
        else if (ttf)
            LOGW("Fonts: %s keeps its own glyphs (%s)", name.c_str(), why.c_str());
    }
    bool fresh = false;
    uint32_t va = font->block.Hold(font->file, &fresh);
    if (!va) return false;
    if (fresh || !SameLoad(data, va)) {
        if (!fresh) std::memcpy(kernel::HostPtr(va), font->file.data(), font->file.size());
        for (uint32_t i = 0; i < fontcaps::kSlots; i++)
            if (!g_slots[i].label.empty()) PutSlot(*font, i);
        Changed(*font, va);
    }
    font->original = data;
    MarkLoad(data, va);
    ctx.eax = va;
    return true;
}

// the font copies the game has made textures for (or only the one at font): their texture coordinate scale for the
// finer texture, where the init set it from the texture's size (+0x74 the texture record it was made from)
void ScaleFonts(uint32_t font) {
    for (FontCopy& f : g_fonts) {
        uint32_t va = f.block.Current();
        if (!va || (font && font != va) || f.layout.scale <= 1) continue;
        if (kernel::R32(va + 0x74) != va + kernel::R32(va + 0x1C)) continue;
        fontcaps::ScaleUV(static_cast<uint8_t*>(kernel::HostPtr(va)), f.layout);
    }
}

// the code showing the key, taking one for it if it has none; 0 without fonts to show it in
char KeyCode(const std::string& label) {
    if (label.empty() || g_fonts.empty()) return 0;
    uint32_t slot = fontcaps::kSlots;
    for (uint32_t i = 0; i < fontcaps::kSlots; i++)
        if (g_slots[i].label == label) slot = i;
    if (slot == fontcaps::kSlots) {
        slot = 1;
        for (uint32_t i = 2; i < fontcaps::kSlots; i++)
            if (g_slots[i].used < g_slots[slot].used) slot = i;
        if (!g_slots[slot].label.empty())
            LOGR("Prompts: the keycap of %s gives its code to %s", g_slots[slot].label.c_str(), label.c_str());
        g_slots[slot].label = label;
        for (FontCopy& f : g_fonts) {
            if (!f.block.Current()) continue;
            PutSlot(f, slot);
            Changed(f, f.block.Current());
        }
    }
    g_slots[slot].used = ++g_slot_clock;
    return char(fontcaps::kFirst + slot);
}

// a label as text shows it: its keycap's code, or "Q/E" as two
std::string KeyText(const std::string& label) {
    if (label.empty()) return "";
    size_t slash = label.find('/');
    if (slash != std::string::npos && slash > 0 && slash + 1 < label.size()) {
        std::string a = KeyText(label.substr(0, slash)), b = KeyText(label.substr(slash + 1));
        return a.empty() || b.empty() ? "" : a + "/" + b;
    }
    char code = KeyCode(label);
    return code ? std::string(1, code) : "";
}

}  // namespace

std::string KeyCaps(const std::vector<std::string>& labels) {
    std::string out;
    for (const std::string& label : labels) {
        std::string cap = KeyText(label);
        if (cap.empty()) return "";
        if (!out.empty()) out += ' ';
        out += cap;
    }
    return out;
}

std::string CapText(const std::string& label) {
    static constexpr struct {
        const char* label;
        const char* cap;
    } kShort[] = {{"Esc", "ESC"},         {"Escape", "ESC"},   {"Caps Lock", "CAPS"}, {"Page Up", "PGUP"},
                  {"Page Down", "PGDN"},  {"Insert", "INS"},   {"Delete", "DEL"},     {"Backtick", "`"},
                  {"NumpadPlus", "NUM+"}, {"NumpadMinus", "NUM-"}, {"NumpadStar", "NUM*"}, {"NumpadSlash", "NUM/"},
                  {"NumpadPeriod", "NUM."}};
    for (const auto& s : kShort)
        if (_stricmp(label.c_str(), s.label) == 0) return s.cap;
    std::string out;
    if (label.rfind("Numpad", 0) == 0) out = "NUM" + label.substr(6);
    else out = label;
    out.erase(std::remove(out.begin(), out.end(), ' '), out.end());
    std::transform(out.begin(), out.end(), out.begin(), [](char c) { return char(std::toupper(uint8_t(c))); });
    return out;
}

bool PromptFile(X86Context& ctx, uint8_t* base, GuestFunction original, const std::string& path) {
    std::string file = FileName(path);
    if (file.size() > 4 && _stricmp(file.c_str() + file.size() - 4, ".xfn") == 0) {
        original(ctx, base);
        FontFile(ctx, file);
        return true;
    }
    for (const char* name : kPadPackages) {
        if (_stricmp(file.c_str(), name) != 0) continue;
        original(ctx, base);
        RenamePadFolders(ctx.eax, file);
        return true;
    }
    const Image* image = nullptr;
    for (const Image& i : kImages)
        if (_stricmp(file.c_str(), i.file) == 0) image = &i;
    if (!image || Lower(path).find(kPadFolder) != std::string::npos) return false;
    original(ctx, base);
    uint32_t data = ctx.eax;
    if (!data || !mem::IsCommittedRange(data, 8)) return true;
    uint32_t size = kernel::R32(data + 4);
    if (size < 0x20 || size > kMaxImage || !mem::IsCommittedRange(data, size)) return true;
    // the marks this makes in the file are not part of it
    std::vector<uint8_t> bytes(static_cast<const uint8_t*>(kernel::HostPtr(data)),
                               static_cast<const uint8_t*>(kernel::HostPtr(data)) + size);
    if (size >= kLoadMark + 8) std::memset(bytes.data() + kLoadMark, 0, 8);
    uint64_t hash = Fnv(bytes.data(), size);
    Copy* copy = nullptr;
    // the copy for this file of the archive, else one whose archive has gone
    for (Copy& c : g_copies)
        if (c.role == image->role && c.hash == hash && c.original == data) copy = &c;
    for (Copy& c : g_copies)
        if (!copy && c.role == image->role && c.hash == hash && !SameLoad(c.original, c.block.Current())) copy = &c;
    if (!copy) {
        std::vector<uint8_t> full = keycaps::WithFullPalette(bytes);
        keycaps::Shape shape;
        // the dpad's 32 texels drawn over 32 units: four times as many, the console's art filtered up
        if (image->role == Role::DPad && keycaps::Parse(full, shape) && shape.width < 128 && 128 % shape.width == 0)
            full = keycaps::Scaled(full, 128 / shape.width);
        if (full.empty() || !keycaps::Parse(full, shape) || shape.width != shape.height) {
            LOGE("Prompts: %s is not the 8-bit image expected, left as it is", file.c_str());
            return true;
        }
        g_copies.push_back({image->role, file, hash, std::move(full), shape, GuestBlock(GuestBlock::Memory::Contiguous)});
        copy = &g_copies.back();
        LOGR("Prompts: %s (%ux%u) given from a copy of our own", file.c_str(), shape.width, shape.height);
    }
    bool fresh = false;
    uint32_t va = copy->block.Hold(copy->file, &fresh);
    if (!va) return true;
    if (!fresh && !SameLoad(data, va)) std::memcpy(kernel::HostPtr(va), copy->file.data(), copy->file.size());
    copy->original = data;
    MarkLoad(data, va);
    Show(*copy, WantNow());
    ctx.eax = va;
    return true;
}

void PromptFontInit(X86Context& ctx, uint8_t* base, GuestFunction original) {
    uint32_t font = kernel::R32(ctx.esp + 4);
    original(ctx, base);
    ScaleFonts(font);
}

void PromptString(X86Context& ctx, uint8_t* base, GuestFunction original) {
    original(ctx, base);
    if (!ctx.eax || !KeysInText()) return;
    std::string text = kernel::ReadCString(ctx.eax, 1024);
    std::string out = prompts::Rewrite(text, ShownKeys());
    if (out == text) return;
    // each text made once, kept: a hint on screen holds the pointer (src/common/guest_block.h)
    static std::map<std::string, GuestBlock> made;  // guest thread
    if (uint32_t va = made[out].HoldText(out)) ctx.eax = va;
}

void ReadyPrompt(uint32_t package, bool keyboard) {
    static const uint32_t kButton = feng::Hash("Cir_button"), kKey = feng::Hash(menu::kReadyKey);
    uint32_t button = 0, key = 0;
    size_t budget = 128;
    EachObject(kernel::R32(package + 0x40), [&](uint32_t object, uint32_t hash) {
        if (hash == kButton) button = object;
        if (hash == kKey) key = object;
    }, 0, budget);
    if (!button || !key) return;
    if (Forced() != Force::None) keyboard = Forced() == Force::Keys;
    if (keyboard) {
        std::string now, want = KeyText(input::MenuButtonKey(3));
        keyboard = !want.empty() && ReadWide(key, now) &&
                   (want == now || WriteWide(key, want, kernel::R32(key + 0x64)));
    }
    // The FEng render list skips objects with zero alpha (0x93180 / 0x85AE0).
    uint32_t pad = kernel::R32(button + 0x2C), cap = kernel::R32(key + 0x2C);
    if (!mem::IsCommittedRange(pad, 16) || !mem::IsCommittedRange(cap, 16)) return;
    kernel::W32(pad + 0x0C, keyboard ? 0 : 255);
    kernel::W32(cap + 0x0C, keyboard ? 255 : 0);
}

void PromptFrame(uint32_t engine) {
    ScaleFonts(0);
    g_pad_screen = PadScreenOpen(engine);
    PauseLines(engine, KeysInText());
    if (g_copies.empty()) return;
    Wanted w = WantNow();
    for (Copy& c : g_copies) Show(c, w);
}

}  // namespace game
