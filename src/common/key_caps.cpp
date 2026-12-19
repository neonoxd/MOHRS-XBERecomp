#include "common/key_caps.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

namespace keycaps {

namespace {

constexpr uint32_t kSuper = 4;  // drawn at this many times the size, then box-filtered

// the palette's grey, dark to light (B, G, R)
constexpr uint8_t kDark[3] = {11, 14, 16};
constexpr uint8_t kLight[3] = {226, 240, 246};

uint32_t R32(const std::vector<uint8_t>& d, size_t at) {
    uint32_t v = 0;
    if (at + 4 <= d.size()) std::memcpy(&v, d.data() + at, 4);
    return v;
}
uint16_t R16(const std::vector<uint8_t>& d, size_t at) {
    uint16_t v = 0;
    if (at + 2 <= d.size()) std::memcpy(&v, d.data() + at, 2);
    return v;
}
void W32(std::vector<uint8_t>& d, size_t at, uint32_t v) { std::memcpy(d.data() + at, &v, 4); }

uint32_t NextOffset(const std::vector<uint8_t>& d, size_t at) { return R32(d, at) >> 8; }

// a rectangle in fractions of the cap
struct Box {
    float l, t, r, b;
};

// GDI on a 32-bit DIB: each layer is drawn white on black and read back as coverage. Fractions are of the height,
// across as well as down.
class Canvas {
public:
    explicit Canvas(int size) : Canvas(size, size) {}
    Canvas(int width, int height) : width_(width), size_(height) {
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = width;
        bi.bmiHeader.biHeight = -height;  // top-down
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        dc_ = CreateCompatibleDC(nullptr);
        if (dc_) bitmap_ = CreateDIBSection(dc_, &bi, DIB_RGB_COLORS, reinterpret_cast<void**>(&bits_), nullptr, 0);
        if (bitmap_) old_ = SelectObject(dc_, bitmap_);
    }
    ~Canvas() {
        if (old_) SelectObject(dc_, old_);
        if (bitmap_) DeleteObject(bitmap_);
        if (dc_) DeleteDC(dc_);
    }
    bool Ok() const { return bits_ != nullptr; }
    HDC Dc() const { return dc_; }
    int Px(float f) const { return int(std::lround(f * float(size_))); }

    void Clear() {
        GdiFlush();
        std::memset(bits_, 0, size_t(width_) * size_ * 4);
    }
    std::vector<uint8_t> Coverage() {
        GdiFlush();
        std::vector<uint8_t> out(size_t(width_) * size_);
        for (size_t i = 0; i < out.size(); i++) out[i] = bits_[i * 4 + 1];
        return out;
    }

    void Round(const Box& b, float radius) {
        HGDIOBJ brush = SelectObject(dc_, GetStockObject(WHITE_BRUSH));
        HGDIOBJ pen = SelectObject(dc_, GetStockObject(NULL_PEN));
        int r = Px(radius * 2);
        // the null pen leaves the right and bottom edges out: one more pixel each
        RoundRect(dc_, Px(b.l), Px(b.t), Px(b.r) + 1, Px(b.b) + 1, r, r);
        SelectObject(dc_, pen);
        SelectObject(dc_, brush);
    }
    void Fill(const POINT* p, int n) {
        HGDIOBJ brush = SelectObject(dc_, GetStockObject(WHITE_BRUSH));
        HGDIOBJ pen = SelectObject(dc_, GetStockObject(NULL_PEN));
        Polygon(dc_, p, n);
        SelectObject(dc_, pen);
        SelectObject(dc_, brush);
    }
    void Stroke(const POINT* p, int n, float width, bool closed) {
        LOGBRUSH lb{BS_SOLID, RGB(255, 255, 255), 0};
        HPEN pen = ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_FLAT | PS_JOIN_MITER, DWORD(std::max(1, Px(width))),
                                &lb, 0, nullptr);
        HGDIOBJ old = SelectObject(dc_, pen);
        HGDIOBJ brush = SelectObject(dc_, GetStockObject(NULL_BRUSH));
        if (closed) Polygon(dc_, p, n);
        else Polyline(dc_, p, n);
        SelectObject(dc_, brush);
        SelectObject(dc_, old);
        DeleteObject(pen);
    }
    // the text's width in pixels with the font Text uses at this many pixels high
    int TextWidth(const std::string& text, int height) {
        std::wstring w(text.begin(), text.end());
        HFONT font = MakeFont(height);
        if (!font) return 0;
        HGDIOBJ old = SelectObject(dc_, font);
        SIZE extent{};
        GetTextExtentPoint32W(dc_, w.c_str(), int(w.size()), &extent);
        SelectObject(dc_, old);
        DeleteObject(font);
        return int(extent.cx);
    }
    static HFONT MakeFont(int height) {
        return CreateFontW(-height, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
                           CLIP_DEFAULT_PRECIS, NONANTIALIASED_QUALITY, VARIABLE_PITCH | FF_SWISS, L"Arial");
    }
    // the text centred in the box, as tall as fits its height share and the box's width
    void Text(const std::string& text, const Box& b, float height_share) {
        std::wstring w(text.begin(), text.end());
        int box_w = Px(b.r - b.l), box_h = Px(b.b - b.t);
        int height = std::max(4, int(float(box_h) * height_share));
        for (int tries = 0; tries < 8; tries++) {
            HFONT font = MakeFont(height);
            if (!font) return;
            HGDIOBJ old = SelectObject(dc_, font);
            SIZE extent{};
            GetTextExtentPoint32W(dc_, w.c_str(), int(w.size()), &extent);
            int room = int(float(box_w) * 0.86f);
            if (extent.cx > room && tries < 7) {
                SelectObject(dc_, old);
                DeleteObject(font);
                height = std::max(4, height * room / int(extent.cx));
                continue;
            }
            SetTextColor(dc_, RGB(255, 255, 255));
            SetBkMode(dc_, TRANSPARENT);
            RECT r{Px(b.l), Px(b.t), Px(b.r), Px(b.b)};
            DrawTextW(dc_, w.c_str(), int(w.size()), &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            SelectObject(dc_, old);
            DeleteObject(font);
            return;
        }
    }
    // a point at fractions (x, y) of the box
    POINT At(const Box& b, float x, float y) const {
        return POINT{Px(b.l + (b.r - b.l) * x), Px(b.t + (b.b - b.t) * y)};
    }

private:
    int width_;
    int size_;
    HDC dc_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ old_ = nullptr;
    uint8_t* bits_ = nullptr;
};

void DrawMark(Canvas& c, const Cap& cap, const Box& face) {
    switch (cap.mark) {
    case Mark::Text:
        c.Text(cap.text, face, cap.text.size() <= 1 ? 0.62f : 0.50f);
        break;
    case Mark::Enter: {
        // down the right, along the bottom to the left, an arrowhead there
        POINT line[] = {c.At(face, 0.74f, 0.20f), c.At(face, 0.74f, 0.60f), c.At(face, 0.40f, 0.60f)};
        c.Stroke(line, 3, (face.b - face.t) * 0.13f, false);
        POINT head[] = {c.At(face, 0.18f, 0.60f), c.At(face, 0.44f, 0.36f), c.At(face, 0.44f, 0.84f)};
        c.Fill(head, 3);
        break;
    }
    case Mark::Backspace: {
        POINT tag[] = {c.At(face, 0.12f, 0.50f), c.At(face, 0.34f, 0.24f), c.At(face, 0.88f, 0.24f),
                       c.At(face, 0.88f, 0.76f), c.At(face, 0.34f, 0.76f)};
        c.Stroke(tag, 5, (face.b - face.t) * 0.09f, true);
        float w = (face.b - face.t) * 0.10f;
        POINT a[] = {c.At(face, 0.47f, 0.37f), c.At(face, 0.73f, 0.63f)};
        POINT b[] = {c.At(face, 0.47f, 0.63f), c.At(face, 0.73f, 0.37f)};
        c.Stroke(a, 2, w, false);
        c.Stroke(b, 2, w, false);
        break;
    }
    case Mark::Arrows: {
        // four heads pointing out from the middle
        constexpr float tip = 0.08f, base = 0.30f, s = 0.13f;  // from the edge, half a head's width
        POINT up[] = {c.At(face, 0.5f, tip), c.At(face, 0.5f - s, base), c.At(face, 0.5f + s, base)};
        POINT down[] = {c.At(face, 0.5f, 1 - tip), c.At(face, 0.5f - s, 1 - base), c.At(face, 0.5f + s, 1 - base)};
        POINT left[] = {c.At(face, tip, 0.5f), c.At(face, base, 0.5f - s), c.At(face, base, 0.5f + s)};
        POINT right[] = {c.At(face, 1 - tip, 0.5f), c.At(face, 1 - base, 0.5f - s), c.At(face, 1 - base, 0.5f + s)};
        c.Fill(up, 3);
        c.Fill(down, 3);
        c.Fill(left, 3);
        c.Fill(right, 3);
        break;
    }
    case Mark::Up:
    case Mark::Down:
    case Mark::Left:
    case Mark::Right: {
        constexpr float lo = 0.22f, hi = 0.78f, s = 0.30f;  // the head's tip and base across the face
        POINT p[3];
        if (cap.mark == Mark::Up) p[0] = c.At(face, 0.5f, lo), p[1] = c.At(face, 0.5f - s, hi - 0.08f), p[2] = c.At(face, 0.5f + s, hi - 0.08f);
        if (cap.mark == Mark::Down) p[0] = c.At(face, 0.5f, hi), p[1] = c.At(face, 0.5f - s, lo + 0.08f), p[2] = c.At(face, 0.5f + s, lo + 0.08f);
        if (cap.mark == Mark::Left) p[0] = c.At(face, lo, 0.5f), p[1] = c.At(face, hi - 0.08f, 0.5f - s), p[2] = c.At(face, hi - 0.08f, 0.5f + s);
        if (cap.mark == Mark::Right) p[0] = c.At(face, hi, 0.5f), p[1] = c.At(face, lo + 0.08f, 0.5f - s), p[2] = c.At(face, lo + 0.08f, 0.5f + s);
        c.Fill(p, 3);
        break;
    }
    default:
        break;
    }
}

bool MouseMark(Mark m) {
    return m == Mark::MouseLeft || m == Mark::MouseRight || m == Mark::MouseMiddle || m == Mark::WheelUp ||
           m == Mark::WheelDown;
}

// the cap's width in heights, for a glyph: what its name needs, a mark's own shape
float GlyphWidth(Canvas& measure, const Cap& cap, uint32_t big) {
    switch (cap.mark) {
    case Mark::Text: {
        if (cap.text.size() <= 1) return 1.0f;
        int text = measure.TextWidth(cap.text, int(float(big) * 0.62f));
        return std::clamp((float(text) + float(big) * 0.40f) / float(big), 1.0f, 3.0f);
    }
    case Mark::Enter: return 1.3f;
    case Mark::Backspace: return 1.6f;
    default: return MouseMark(cap.mark) ? 0.72f : 1.0f;
    }
}

// a mouse seen from above in the box: its outline, the button or wheel pressed filled
void DrawMouse(Canvas& c, Mark m, const Box& b, std::vector<uint8_t>& out) {
    float w = b.r - b.l, stroke = 0.10f, split = b.t + 0.46f;
    Box body{b.l + 0.04f, b.t + 0.03f, b.r - 0.04f, b.b - 0.03f};
    Box inner{body.l + stroke, body.t + stroke, body.r - stroke, body.b - stroke};
    float radius = w * 0.46f;
    c.Clear();
    c.Round(body, radius);
    std::vector<uint8_t> outer = c.Coverage();
    c.Clear();
    c.Round(inner, radius - stroke);
    std::vector<uint8_t> hollow = c.Coverage();
    // the pressed part: the inside cut by the button split and the middle line
    float mid = (body.l + body.r) / 2, half = stroke * 0.5f;
    Box part{0, 0, 0, 0};
    if (m == Mark::MouseLeft) part = {0, 0, mid - half, split - half};
    if (m == Mark::MouseRight) part = {mid + half, 0, b.r, split - half};
    c.Clear();
    if (part.r > part.l) {
        POINT p[] = {c.At({0, 0, 1, 1}, part.l, part.t), c.At({0, 0, 1, 1}, part.r, part.t),
                     c.At({0, 0, 1, 1}, part.r, part.b), c.At({0, 0, 1, 1}, part.l, part.b)};
        c.Fill(p, 4);
    }
    std::vector<uint8_t> pressed = c.Coverage();
    c.Clear();
    // the split and the middle line, and the wheel
    {
        POINT h[] = {c.At({0, 0, 1, 1}, body.l, split), c.At({0, 0, 1, 1}, body.r, split)};
        c.Stroke(h, 2, stroke * 0.8f, false);
        POINT v[] = {c.At({0, 0, 1, 1}, mid, body.t), c.At({0, 0, 1, 1}, mid, split)};
        c.Stroke(v, 2, stroke * 0.8f, false);
    }
    std::vector<uint8_t> lines = c.Coverage();
    c.Clear();
    bool wheel = m == Mark::MouseMiddle || m == Mark::WheelUp || m == Mark::WheelDown;
    if (wheel) c.Round({mid - 0.09f, body.t + 0.12f, mid + 0.09f, split - 0.04f}, 0.06f);
    if (m == Mark::WheelUp || m == Mark::WheelDown) {
        float tip = m == Mark::WheelUp ? split + 0.12f : b.b - 0.14f, base = m == Mark::WheelUp ? b.b - 0.16f : split + 0.14f;
        POINT a[] = {c.At({0, 0, 1, 1}, mid, tip), c.At({0, 0, 1, 1}, mid - 0.15f, base), c.At({0, 0, 1, 1}, mid + 0.15f, base)};
        c.Fill(a, 3);
    }
    std::vector<uint8_t> marks = c.Coverage();
    out.assign(outer.size(), 0);
    for (size_t i = 0; i < out.size(); i++) {
        bool ring = outer[i] >= 128 && hollow[i] < 128;
        bool in = hollow[i] >= 128;
        bool on = ring || (in && (lines[i] >= 128 || pressed[i] >= 128 || marks[i] >= 128));
        if (m == Mark::MouseMiddle && in && marks[i] >= 128) on = true;
        out[i] = on ? 255 : 0;
    }
}

}  // namespace

Mask DrawGlyph(const Cap& cap, uint32_t height) {
    Mask out;
    if (height < 4 || height > 128) return out;
    const uint32_t big = height * kSuper;
    float across;
    {
        Canvas measure{1, 1};
        if (!measure.Ok()) return out;
        across = GlyphWidth(measure, cap, big);
    }
    uint32_t width = std::max<uint32_t>(1, uint32_t(std::lround(across * float(height))));
    Canvas c{int(width * kSuper), int(big)};
    if (!c.Ok()) return out;
    const Box all{0, 0, float(width) / float(height), 1};
    std::vector<uint8_t> cover;
    if (MouseMark(cap.mark)) {
        DrawMouse(c, cap.mark, all, cover);
    } else {
        // the key filled, its name or mark cut out
        const Box key{0.02f, 0.02f, all.r - 0.02f, 0.98f};
        const Box face{key.l + 0.14f, key.t + 0.12f, key.r - 0.14f, key.b - 0.12f};
        c.Clear();
        c.Round(key, 0.20f);
        std::vector<uint8_t> fill = c.Coverage();
        c.Clear();
        Cap mark = cap;
        if (cap.mark == Mark::Text) c.Text(cap.text, {key.l + 0.10f, key.t, key.r - 0.10f, key.b}, cap.text.size() <= 1 ? 0.78f : 0.62f);
        else DrawMark(c, mark, face);
        std::vector<uint8_t> cut = c.Coverage();
        cover.resize(fill.size());
        for (size_t i = 0; i < cover.size(); i++) cover[i] = fill[i] >= 128 && cut[i] < 128 ? 255 : 0;
    }
    out.width = width;
    out.height = height;
    out.alpha.assign(size_t(width) * height, 0);
    const uint32_t row = width * kSuper;
    for (uint32_t y = 0; y < height; y++) {
        for (uint32_t x = 0; x < width; x++) {
            uint32_t sum = 0;
            for (uint32_t sy = 0; sy < kSuper; sy++)
                for (uint32_t sx = 0; sx < kSuper; sx++) sum += cover[size_t(y * kSuper + sy) * row + x * kSuper + sx];
            out.alpha[size_t(y) * width + x] = uint8_t(sum / (kSuper * kSuper));
        }
    }
    return out;
}

Cap CapFor(const std::string& label) {
    static constexpr struct {
        const char* label;
        Mark mark;
    } kMarks[] = {{"Enter", Mark::Enter},          {"Backspace", Mark::Backspace},     {"Up", Mark::Up},
                  {"Down", Mark::Down},            {"Left", Mark::Left},               {"Right", Mark::Right},
                  {"Left Mouse", Mark::MouseLeft}, {"Right Mouse", Mark::MouseRight}, {"Middle Mouse", Mark::MouseMiddle},
                  {"Wheel Up", Mark::WheelUp},     {"Wheel Down", Mark::WheelDown}};
    for (const auto& m : kMarks)
        if (label == m.label) return {m.mark, ""};
    static constexpr struct {
        const char* label;
        const char* cap;
    } kShort[] = {{"Esc", "ESC"},         {"Escape", "ESC"},       {"Caps Lock", "CAPS"},   {"CapsLock", "CAPS"},
                  {"Page Up", "PGUP"},    {"PageUp", "PGUP"},      {"Page Down", "PGDN"},   {"PageDown", "PGDN"},
                  {"Insert", "INS"},      {"Delete", "DEL"},       {"Backtick", "`"},       {"Mouse 4", "M4"},
                  {"Mouse4", "M4"},       {"Mouse 5", "M5"},       {"Mouse5", "M5"},        {"NumpadPlus", "N+"},
                  {"NumpadMinus", "N-"},  {"NumpadStar", "N*"},    {"NumpadSlash", "N/"},   {"NumpadPeriod", "N."}};
    for (const auto& k : kShort)
        if (_stricmp(label.c_str(), k.label) == 0) return {Mark::Text, k.cap};
    std::string text = label.rfind("Numpad", 0) == 0 ? "N" + label.substr(6) : label;
    text.erase(std::remove(text.begin(), text.end(), ' '), text.end());
    std::transform(text.begin(), text.end(), text.begin(), [](char ch) { return char(std::toupper(uint8_t(ch))); });
    return {Mark::Text, text};
}

uint32_t Swizzle(uint32_t x, uint32_t y, uint32_t width, uint32_t height) {
    uint32_t out = 0, bit = 0;
    for (uint32_t w = width, h = height; w > 1 || h > 1;) {
        if (w > 1) {
            out |= (x & 1) << bit++;
            x >>= 1;
            w >>= 1;
        }
        if (h > 1) {
            out |= (y & 1) << bit++;
            y >>= 1;
            h >>= 1;
        }
    }
    return out;
}

std::vector<uint8_t> Draw(const Cap& cap, uint32_t size) {
    const uint32_t big = size * kSuper;
    Canvas c{int(big)};
    if (!c.Ok() || !size) return {};
    // the shapes, as fractions of the cap
    constexpr float pad = 0.04f, drop = 0.07f, front = 0.13f;
    const Box shadow{pad, pad + drop, 1 - pad, 1 - pad};
    const Box rim{pad, pad, 1 - pad, 1 - pad - drop};
    const Box side{rim.l + 0.035f, rim.t + 0.035f, rim.r - 0.035f, rim.b - 0.035f};
    const Box face{rim.l + 0.085f, rim.t + 0.06f, rim.r - 0.085f, rim.b - front};
    struct Layer {
        std::vector<uint8_t> cover;
        float shade;  // 0 dark .. 1 light; the face's runs down its height
        float alpha;
    };
    std::vector<Layer> layers;
    auto layer = [&](auto draw, float shade, float alpha) {
        c.Clear();
        draw();
        layers.push_back({c.Coverage(), shade, alpha});
    };
    layer([&] { c.Round(shadow, 0.20f); }, 0.0f, 0.45f);
    layer([&] { c.Round(rim, 0.20f); }, 0.04f, 1.0f);
    layer([&] { c.Round(side, 0.17f); }, 0.50f, 1.0f);
    layer([&] { c.Round(face, 0.13f); }, -1.0f, 1.0f);
    layer([&] { DrawMark(c, cap, face); }, 0.06f, 1.0f);

    const float face_top = face.t * float(big), face_h = (face.b - face.t) * float(big);
    std::vector<uint8_t> out(size_t(size) * size * 4);
    for (uint32_t y = 0; y < size; y++) {
        for (uint32_t x = 0; x < size; x++) {
            float sum_c = 0, sum_a = 0;  // premultiplied
            for (uint32_t sy = 0; sy < kSuper; sy++) {
                uint32_t py = y * kSuper + sy;
                for (uint32_t sx = 0; sx < kSuper; sx++) {
                    size_t at = size_t(py) * big + x * kSuper + sx;
                    float pc = 0, pa = 0;
                    for (const Layer& l : layers) {
                        if (l.cover[at] < 128) continue;
                        float shade = l.shade;
                        if (shade < 0) shade = 0.98f - 0.16f * std::clamp((float(py) - face_top) / face_h, 0.0f, 1.0f);
                        pc = shade * l.alpha + pc * (1 - l.alpha);
                        pa = l.alpha + pa * (1 - l.alpha);
                    }
                    sum_c += pc;
                    sum_a += pa;
                }
            }
            constexpr float n = float(kSuper * kSuper);
            float a = sum_a / n, shade = sum_a > 0 ? sum_c / sum_a : 0;
            uint8_t* p = out.data() + (size_t(y) * size + x) * 4;
            for (int ch = 0; ch < 3; ch++) p[ch] = uint8_t(std::lround(kDark[ch] + (kLight[ch] - kDark[ch]) * shade));
            p[3] = uint8_t(std::lround(a * 255));
        }
    }
    return out;
}

Paletted Encode(const std::vector<uint8_t>& bgra, uint32_t width, uint32_t height) {
    Paletted out;
    for (uint32_t a = 0; a < 16; a++) {
        for (uint32_t s = 0; s < 16; s++) {
            uint32_t v = (a * 17) << 24;
            for (int ch = 0; ch < 3; ch++) v |= uint32_t(kDark[ch] + (kLight[ch] - kDark[ch]) * s / 15) << (ch * 8);
            out.palette[a * 16 + s] = a ? v : 0;
        }
    }
    out.indices.assign(size_t(width) * height, 0);
    if (bgra.size() < out.indices.size() * 4) return out;
    for (uint32_t y = 0; y < height; y++) {
        for (uint32_t x = 0; x < width; x++) {
            const uint8_t* p = bgra.data() + (size_t(y) * width + x) * 4;
            // the shade back from green, the widest of the three ranges
            float shade = float(p[1] - kDark[1]) / float(kLight[1] - kDark[1]);
            uint32_t s = uint32_t(std::clamp(std::lround(shade * 15), 0L, 15L));
            uint32_t a = uint32_t(std::lround(p[3] / 17.0));
            out.indices[Swizzle(x, y, width, height)] = uint8_t(a ? a * 16 + s : 0);
        }
    }
    return out;
}

bool Parse(const std::vector<uint8_t>& file, Shape& out) {
    out = {};
    if (file.size() < 0x20 || std::memcmp(file.data(), "SHPX", 4) != 0) return false;
    uint32_t at = R32(file, 0x14);
    for (int records = 0; at && at + 0x10 <= file.size() && records < 16; records++) {
        uint8_t type = file[at];
        uint32_t next = NextOffset(file, at);
        uint32_t end = next ? at + next : uint32_t(file.size());
        if (end > file.size() || end < at + 0x10) return false;
        if (type == 0x7B && !out.image) {
            // data after the header (flag 0x1000 at +0xC puts it elsewhere)
            if (R32(file, at + 0xC) & 0x1000) return false;
            out.image = at;
            out.pixels = at + 0x10;
            out.width = R16(file, at + 4);
            out.height = R16(file, at + 6);
            if (!out.width || !out.height || (out.width & (out.width - 1)) || (out.height & (out.height - 1))) return false;
            if (out.pixels + out.width * out.height > end) return false;
        } else if (type == 0x2A && !out.palette) {
            if (R32(file, at + 0xC) & 0x1000) return false;
            out.palette = at;
            out.colours = at + 0x10;
            out.count = std::min<uint32_t>(256, (end - out.colours) / 4);
        }
        if (!next) break;
        at += next;
    }
    return out.image && out.palette && out.count;
}

std::vector<uint8_t> WithFullPalette(const std::vector<uint8_t>& file) {
    Shape s;
    if (!Parse(file, s)) return {};
    uint32_t next = NextOffset(file, s.palette);
    uint32_t end = next ? s.palette + next : uint32_t(file.size());
    std::vector<uint8_t> out(file.begin(), file.begin() + s.colours);
    out.resize(out.size() + 256 * 4, 0);
    std::memcpy(out.data() + s.colours, file.data() + s.colours, size_t(s.count) * 4);
    if (next) {
        // the record keeps its type, the offset of the next one moves
        uint32_t head = R32(out, s.palette);
        W32(out, s.palette, (head & 0xFF) | ((0x10 + 256 * 4) << 8));
        out.insert(out.end(), file.begin() + end, file.end());
    }
    W32(out, 4, uint32_t(out.size()));
    return out;
}

namespace {

// where texel (x, y) of an image factor times as large samples the original: the two columns and rows around it and
// the weight of the second
struct Tap {
    uint32_t a, b;
    float t;
};
Tap TapAt(uint32_t at, uint32_t factor, uint32_t size) {
    float s = (float(at) + 0.5f) / float(factor) - 0.5f;
    float f = std::floor(s);
    int a = int(f);
    float t = s - f;
    int lo = std::clamp(a, 0, int(size) - 1), hi = std::clamp(a + 1, 0, int(size) - 1);
    return {uint32_t(lo), uint32_t(hi), t};
}

// a colour with its alpha multiplied in, as filtering mixes them
struct Mixed {
    float c[4];  // B, G, R premultiplied; A
};
Mixed Premultiplied(uint32_t bgra) {
    float a = float(bgra >> 24);
    Mixed m;
    for (int ch = 0; ch < 3; ch++) m.c[ch] = float((bgra >> (ch * 8)) & 0xFF) * a / 255.0f;
    m.c[3] = a;
    return m;
}
uint32_t Straight(const Mixed& m) {
    float a = std::clamp(m.c[3], 0.0f, 255.0f);
    uint32_t v = uint32_t(std::lround(a)) << 24;
    if (a < 0.5f) return v;
    for (int ch = 0; ch < 3; ch++) v |= uint32_t(std::clamp(std::lround(m.c[ch] * 255.0f / a), 0L, 255L)) << (ch * 8);
    return v;
}
float Distance(const Mixed& x, const Mixed& y) {
    float d = 0;
    for (int ch = 0; ch < 4; ch++) d += (x.c[ch] - y.c[ch]) * (x.c[ch] - y.c[ch]);
    return d;
}

}  // namespace

std::vector<uint8_t> UpscaleIndexed(const std::vector<uint8_t>& rows, uint32_t width, uint32_t height,
                                    uint32_t factor, uint32_t palette[256], bool free[256]) {
    const uint32_t w = width * factor, h = height * factor;
    std::vector<uint8_t> out(size_t(w) * h, 0);
    if (!width || !height || rows.size() < size_t(width) * height) return out;
    bool used[256] = {};
    for (uint8_t i : rows) used[i] = true;
    Mixed colour[256];
    for (int i = 0; i < 256; i++) colour[i] = Premultiplied(palette[i]);
    // each texel an index, or a mixed colour by its key (6 bits a channel) waiting for one
    constexpr uint32_t kMixed = 0x80000000u;
    std::vector<uint32_t> texel(out.size());
    std::map<uint32_t, uint32_t> counts;
    std::map<uint32_t, Mixed> mixes;
    std::vector<Tap> xs(w), ys(h);
    for (uint32_t x = 0; x < w; x++) xs[x] = TapAt(x, factor, width);
    for (uint32_t y = 0; y < h; y++) ys[y] = TapAt(y, factor, height);
    for (uint32_t y = 0; y < h; y++) {
        const Tap& ty = ys[y];
        for (uint32_t x = 0; x < w; x++) {
            const Tap& tx = xs[x];
            uint8_t i00 = rows[size_t(ty.a) * width + tx.a], i10 = rows[size_t(ty.a) * width + tx.b];
            uint8_t i01 = rows[size_t(ty.b) * width + tx.a], i11 = rows[size_t(ty.b) * width + tx.b];
            size_t at = size_t(y) * w + x;
            if (i00 == i10 && i00 == i01 && i00 == i11) {
                texel[at] = i00;
                continue;
            }
            Mixed m;
            float w00 = (1 - tx.t) * (1 - ty.t), w10 = tx.t * (1 - ty.t), w01 = (1 - tx.t) * ty.t, w11 = tx.t * ty.t;
            for (int ch = 0; ch < 4; ch++)
                m.c[ch] = colour[i00].c[ch] * w00 + colour[i10].c[ch] * w10 + colour[i01].c[ch] * w01 +
                          colour[i11].c[ch] * w11;
            uint32_t key = 0;
            for (int ch = 0; ch < 4; ch++) key |= uint32_t(std::clamp(std::lround(m.c[ch] / 4.0f), 0L, 63L)) << (ch * 6);
            texel[at] = kMixed | key;
            if (counts[key]++ == 0) mixes[key] = m;
        }
    }
    // the mixed colours: an entry in use when one is close, else a free entry, the most common first
    std::vector<std::pair<uint32_t, uint32_t>> order(counts.begin(), counts.end());
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    std::map<uint32_t, uint8_t> index;
    auto nearest = [&](const Mixed& m) {
        int best = -1;
        float d = 0;
        for (int i = 0; i < 256; i++) {
            if (!used[i]) continue;
            float e = Distance(m, colour[i]);
            if (best < 0 || e < d) best = i, d = e;
        }
        return std::pair<int, float>{best, d};
    };
    int next_free = 0;
    for (const auto& [key, count] : order) {
        const Mixed& m = mixes[key];
        auto [best, d] = nearest(m);
        if (best >= 0 && d <= 3.0f * 4.0f * 4.0f) {
            index[key] = uint8_t(best);
            continue;
        }
        while (next_free < 256 && !free[next_free]) next_free++;
        if (next_free < 256) {
            palette[next_free] = Straight(m);
            colour[next_free] = Premultiplied(palette[next_free]);
            used[next_free] = true;
            free[next_free] = false;
            index[key] = uint8_t(next_free);
            continue;
        }
        index[key] = uint8_t(best < 0 ? 0 : best);
    }
    for (size_t i = 0; i < out.size(); i++)
        out[i] = texel[i] & kMixed ? index[texel[i] & ~kMixed] : uint8_t(texel[i]);
    return out;
}

std::vector<uint8_t> UpscaleAlpha(const std::vector<uint8_t>& rows, uint32_t width, uint32_t height,
                                  uint32_t factor) {
    const uint32_t w = width * factor, h = height * factor;
    std::vector<uint8_t> out(size_t(w) * h, 0);
    if (!width || !height || rows.size() < size_t(width) * height) return out;
    for (uint32_t y = 0; y < h; y++) {
        Tap ty = TapAt(y, factor, height);
        for (uint32_t x = 0; x < w; x++) {
            Tap tx = TapAt(x, factor, width);
            float a = rows[size_t(ty.a) * width + tx.a] * (1 - tx.t) * (1 - ty.t) +
                      rows[size_t(ty.a) * width + tx.b] * tx.t * (1 - ty.t) +
                      rows[size_t(ty.b) * width + tx.a] * (1 - tx.t) * ty.t + rows[size_t(ty.b) * width + tx.b] * tx.t * ty.t;
            out[size_t(y) * w + x] = uint8_t(std::clamp(std::lround(a), 0L, 255L));
        }
    }
    return out;
}

std::vector<uint8_t> Scaled(const std::vector<uint8_t>& full, uint32_t factor) {
    Shape s;
    if (!Parse(full, s) || s.count < 256 || factor < 1) return {};
    if (factor == 1) return full;
    std::vector<uint8_t> rows(size_t(s.width) * s.height);
    for (uint32_t y = 0; y < s.height; y++)
        for (uint32_t x = 0; x < s.width; x++)
            rows[size_t(y) * s.width + x] = full[s.pixels + Swizzle(x, y, s.width, s.height)];
    uint32_t palette[256];
    std::memcpy(palette, full.data() + s.colours, sizeof(palette));
    bool free[256];
    bool used[256] = {};
    for (uint8_t i : rows) used[i] = true;
    for (int i = 0; i < 256; i++) free[i] = !used[i];
    std::vector<uint8_t> big = UpscaleIndexed(rows, s.width, s.height, factor, palette, free);
    const uint32_t w = s.width * factor, h = s.height * factor;
    const uint32_t old_next = NextOffset(full, s.image);
    if (!old_next || s.colours < s.image + old_next) return {};  // the palette after the image, as the files have it
    // the record: its header, the data on 128 bytes, then the records after it
    std::vector<uint8_t> out(full.begin(), full.begin() + s.pixels);
    out.resize(out.size() + size_t(w) * h, 0);
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++) out[s.pixels + Swizzle(x, y, w, h)] = big[size_t(y) * w + x];
    out.resize(out.size() + 0x30, 0);
    const uint32_t next = uint32_t(out.size()) - s.image;
    W32(out, s.image, (R32(full, s.image) & 0xFF) | (next << 8));
    uint16_t ww = uint16_t(w), hh = uint16_t(h);
    std::memcpy(out.data() + s.image + 4, &ww, 2);
    std::memcpy(out.data() + s.image + 6, &hh, 2);
    const size_t palette_at = out.size() + (s.colours - (s.image + old_next));
    out.insert(out.end(), full.begin() + s.image + old_next, full.end());
    std::memcpy(out.data() + palette_at, palette, sizeof(palette));
    W32(out, 4, uint32_t(out.size()));
    return out;
}

}  // namespace keycaps
