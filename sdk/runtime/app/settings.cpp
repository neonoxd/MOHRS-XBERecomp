// the settings file beside the exe
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <fstream>
#include <mutex>
#include <sstream>

#include <toml++/toml.hpp>

#include "app/app.h"
#include "audio/audio.h"
#include "core/log.h"
#include "gpu/backend.h"

namespace app {

namespace {

const char* kModes[] = {"fullscreen", "borderless", "windowed"};
// by Renderer
const char* kRenderers[] = {"d3d11", "d3d12", "vulkan"};

// settings files before the renderer key had direct3d = 11 or 12
Renderer ParseRenderer(const toml::table& t, Renderer fallback) {
    std::string name = t["renderer"].value_or(std::string());
    for (uint32_t i = 0; i < std::size(kRenderers); i++) {
        if (name == kRenderers[i]) return Renderer(i);
    }
    if (auto old = t["direct3d"].value<int64_t>()) return *old == 11 ? Renderer::D3D11 : Renderer::D3D12;
    return fallback;
}

std::filesystem::path File() { return ExeDir() / kGame.settings; }

}  // namespace

// Wine and Proton run Vulkan natively and Direct3D through a translation layer
Renderer DefaultRenderer() {
    if (GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version")) return Renderer::Vulkan;
    return gpu::D3D12Supported() ? Renderer::D3D12 : Renderer::D3D11;
}

Settings& Get() {
    static Settings s;
    return s;
}

void Load() {
    Settings& s = Get();
    toml::table t;
    std::error_code ec;
    if (!std::filesystem::exists(File(), ec)) return;  // first start: the defaults
    try {
        t = toml::parse_file(File().string());
    } catch (const toml::parse_error& e) {
        LOGE("settings: %s does not parse, using the defaults: %s (line %u)", File().string().c_str(),
             std::string(e.description()).c_str(), unsigned(e.source().begin.line));
        return;
    }
    std::string mode = t["display_mode"].value_or(std::string(kModes[uint32_t(s.display_mode)]));
    for (uint32_t i = 0; i < 3; i++)
        if (mode == kModes[i]) s.display_mode = DisplayMode(i);
    s.width = t["width"].value_or(s.width);
    s.height = t["height"].value_or(s.height);
    s.render_percent = t["render_percent"].value_or(s.render_percent);
    s.fps_cap = t["fps_cap"].value_or(s.fps_cap);
    s.vsync = t["vsync"].value_or(s.vsync);
    s.gamma = float(t["gamma"].value_or(double(s.gamma)));
    s.brightness = int32_t(t["brightness"].value_or(int64_t(s.brightness)));
    s.aniso = t["anisotropic_filtering"].value_or(s.aniso);
    s.renderer = ParseRenderer(t, s.renderer);
    s.custom_textures = t["custom_textures"].value_or(s.custom_textures);
    s.dump_textures = t["dump_textures"].value_or(s.dump_textures);
    s.texture_dump_format = std::min(t["texture_dump_format"].value_or(s.texture_dump_format), 1u);
    s.join_ip = t["join_ip"].value_or(s.join_ip);
    s.check_game_hash = t["check_game_hash"].value_or(s.check_game_hash);
    s.audio_output = std::min(t["audio_output"].value_or(s.audio_output), audio::kOutputMono);
    for (const Option& o : kGame.options) {
        if (o.flag) *o.flag = t[o.key].value_or(*o.flag);
        else *o.value = t[o.key].value_or(*o.value);
    }
    if (kGame.load) kGame.load(&t);
    audio::SetOutputMode(s.audio_output);
}

namespace {

toml::table Table() {
    const Settings& s = Get();
    toml::table t{{"display_mode", kModes[uint32_t(s.display_mode)]},
                  {"width", int64_t(s.width)},
                  {"height", int64_t(s.height)},
                  {"render_percent", int64_t(s.render_percent)},
                  {"fps_cap", int64_t(s.fps_cap)},
                  {"vsync", s.vsync},
                  {"gamma", std::round(double(s.gamma) * 100.0) / 100.0},
                  {"brightness", int64_t(s.brightness)},
                  {"anisotropic_filtering", int64_t(s.aniso)},
                  {"renderer", kRenderers[uint32_t(s.renderer)]},
                  {"custom_textures", s.custom_textures},
                  {"dump_textures", s.dump_textures},
                  {"texture_dump_format", int64_t(s.texture_dump_format)},
                  {"join_ip", s.join_ip},
                  {"check_game_hash", s.check_game_hash},
                  {"audio_output", int64_t(s.audio_output)}};
    for (const Option& o : kGame.options) {
        if (o.flag) t.insert(o.key, *o.flag);
        else t.insert(o.key, int64_t(*o.value));
    }
    if (kGame.save) kGame.save(&t);
    return t;
}

}  // namespace

// written beside the real file and renamed over it, so a crash mid save keeps the old settings
void Save() {
    std::filesystem::path tmp = File();
    tmp += ".tmp";
    std::ofstream f(tmp);
    // strings in double quotes, as RecompLauncher writes its settings into the file: a value reads the same both ways
    constexpr auto flags = toml::toml_formatter::default_flags & ~toml::format_flags::allow_literal_strings;
    f << toml::toml_formatter(Table(), flags) << "\n";
    f.close();
    if (f) MoveFileExW(tmp.c_str(), File().c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

void LogSettings() {
    std::ostringstream text;
    text << Table();
    std::istringstream lines(text.str());
    LOGR("Settings:");
    for (std::string line; std::getline(lines, line);)
        if (!line.empty()) LOGR("  %s", line.c_str());
}

Mode Desktop() {
    HMONITOR mon = MonitorFromWindow(static_cast<HWND>(Window()), MONITOR_DEFAULTTOPRIMARY);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (GetMonitorInfoW(mon, &mi) && EnumDisplaySettingsW(mi.szDevice, ENUM_REGISTRY_SETTINGS, &dm))
        return {dm.dmPelsWidth, dm.dmPelsHeight};
    return {uint32_t(GetSystemMetrics(SM_CXSCREEN)), uint32_t(GetSystemMetrics(SM_CYSCREEN))};
}

Mode Output() {
    const Settings& s = Get();
    if (s.width && s.height) return {s.width, s.height};
    return Desktop();
}

// Output for every frame: the desktop mode lookup reads the registry, so it runs again only when the resolution
// setting or the window's monitor changes
Mode CachedOutput() {
    struct Key {
        uint32_t width;
        uint32_t height;
        HMONITOR monitor;
        bool operator==(const Key&) const = default;
    };
    static std::mutex lock;
    static Key key{};
    static Mode mode{};
    const Settings& s = Get();
    Key now{s.width, s.height, MonitorFromWindow(static_cast<HWND>(Window()), MONITOR_DEFAULTTOPRIMARY)};
    std::lock_guard<std::mutex> guard(lock);
    if (!(now == key) || !mode.height) {
        key = now;
        mode = Output();
    }
    return mode;
}

namespace {

// the window's monitor, looked up again at most every 100 ms: Widescreen is asked per HUD quad
HMONITOR WindowMonitor() {
    static std::atomic<uint64_t> next{0};
    static std::atomic<HMONITOR> monitor{nullptr};
    uint64_t now = GetTickCount64();
    if (now >= next.load(std::memory_order_relaxed)) {
        next.store(now + 100, std::memory_order_relaxed);
        monitor.store(MonitorFromWindow(static_cast<HWND>(Window()), MONITOR_DEFAULTTOPRIMARY),
                      std::memory_order_relaxed);
    }
    return monitor.load(std::memory_order_relaxed);
}

// the output's shape, worked out again only when the resolution setting or the window's monitor changes: Widescreen
// and FrameAspect are asked per frame and per HUD quad
std::atomic<uint64_t> g_shape_key{~0ull};
std::atomic<bool> g_wide{true};
std::atomic<float> g_wide_aspect{16.0f / 9.0f};

void UpdateShape() {
    const Settings& s = Get();
    uint64_t k = (uint64_t(s.width) << 32 | s.height) ^ uint64_t(uintptr_t(WindowMonitor())) * 0x9E3779B97F4A7C15ull;
    // a plain load first: the locked exchange on every call showed up in the render thread's profile
    if (g_shape_key.load(std::memory_order_relaxed) == k || g_shape_key.exchange(k) == k) return;
    Mode m = CachedOutput();
    float shape = m.height ? float(m.width) / float(m.height) : 16.0f / 9.0f;
    g_wide = m.width * 2 >= m.height * 3;  // 3:2 or wider
    g_wide_aspect = kGame.widest_aspect > 16.0f / 9.0f ? std::min(shape, kGame.widest_aspect) : 16.0f / 9.0f;
}

}  // namespace

bool Widescreen() {
    if (!kGame.widescreen || (kGame.widescreen_option && !*kGame.widescreen_option)) return false;
    UpdateShape();
    return g_wide;
}

float FrameAspect() { return Widescreen() ? g_wide_aspect.load(std::memory_order_relaxed) : 4.0f / 3.0f; }

float RenderScale(uint32_t guest_height) {
    float h = CachedOutput().height * (Get().render_percent / 100.0f);
    return guest_height ? std::max(h / guest_height, 0.1f) : 1.0f;
}

}  // namespace app
