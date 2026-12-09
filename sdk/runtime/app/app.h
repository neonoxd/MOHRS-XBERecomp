#pragma once
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace input {
struct Pad;
}

// the host side: window, settings
namespace app {

enum class DisplayMode : uint32_t { Fullscreen, Borderless, Windowed };
inline constexpr uint32_t kFpsCapRefresh = 1;  // fps_cap: just under the monitor's refresh rate
// the highest frame rate, also with fps_cap 0 (off): the game steps time in fractions of a 60 Hz tick, and some of
// its steps stop advancing when those get too short (MOHRS physics above 3,840 FPS)
inline constexpr uint32_t kMaxFps = 2400;

// what draws the frame
enum class Renderer : uint32_t { D3D11, D3D12, Vulkan };
inline const char* RendererName(Renderer r) {
    if (r == Renderer::D3D11) return "Direct3D 11";
    return r == Renderer::Vulkan ? "Vulkan" : "Direct3D 12";
}
Renderer DefaultRenderer();  // Vulkan on Wine and Proton, Direct3D 12 where it runs, else Direct3D 11

struct Settings {
    DisplayMode display_mode = DisplayMode::Borderless;
    uint32_t width = 0, height = 0;  // 0 is the desktop mode
    uint32_t render_percent = 100;   // of the output height
    uint32_t fps_cap = 60;           // 0 unlimited, kFpsCapRefresh the monitor's refresh rate
    bool vsync = true;
    float gamma = 1.0f;              // the frame's colour to 1 / this power, kGammaMin to kGammaMax
    int32_t brightness = 0;          // black level in steps of kBlackStep, -kBrightnessMax to kBrightnessMax
    uint32_t aniso = 0;              // 0 as the game asks
    Renderer renderer = DefaultRenderer();  // one that fails to start, or loses the GPU, gives way to the others
    bool custom_textures = true;     // images in textures\replacement\ beside the exe replace the game's
    bool dump_textures = false;      // each texture once into textures\dumps\ beside the exe
    uint32_t texture_dump_format = 0;  // 0 PNG, 1 DDS
    uint32_t audio_output = 0;         // audio::kOutputAuto, Stereo, Surround or Mono
    std::string join_ip;                   // co-op: a host past the LAN the system link search also asks
    bool check_game_hash = true;           // false: a release the build does not know starts without asking
};

Settings& Get();
// the picture settings as the frame is shown with them
inline constexpr float kGammaMin = 0.5f, kGammaMax = 2.0f;
inline constexpr int32_t kBrightnessMax = 10;
inline constexpr float kBlackStep = 0.025f;
inline float PictureGamma(const Settings& s) {
    if (!(s.gamma == s.gamma)) return 1.0f;  // NaN from the file
    return s.gamma < kGammaMin ? kGammaMin : s.gamma > kGammaMax ? kGammaMax : s.gamma;
}
inline float PictureBlack(const Settings& s) {
    int32_t b = s.brightness < -kBrightnessMax ? -kBrightnessMax : s.brightness > kBrightnessMax ? kBrightnessMax : s.brightness;
    return float(b) * kBlackStep;
}
void Load();
void Save();
void LogSettings();  // every setting, as the settings file has them
void LogSystem();    // the machine and the settings, at a run's start
void ApplyDisplay();  // any thread
struct Mode {
    uint32_t width, height;
};
Mode Desktop();
Mode Output();
float RenderScale(uint32_t guest_height);
// the output is 3:2 or wider: the console reports a widescreen TV and the frame is shown 16:9, else 4:3 as on a 4:3 TV
bool Widescreen();
// the width over the height the frame is shown at: 4:3 without widescreen, else 16:9, or with GameInfo::widest_aspect
// the output's own shape up to that
float FrameAspect();

std::filesystem::path ExeDir();
// exit codes, also named in recomplauncher.json: 0 a normal quit (also the player's Quit or Exit before the game runs)
inline constexpr int kExitFailed = 1;  // the game could not start or stopped on an error; the log says why
inline constexpr int kExitNoGame = 2;  // no usable copy of the game
// --name on a command line, as --name=value or --name value; value, when given, gets what follows (empty for a flag)
bool CommandArgument(const wchar_t* line, std::wstring_view name, std::wstring* value = nullptr);
// RecompLauncher's setup step (--prepare): no window and no questions, what the player must fix goes to stdout as a
// "wrong-input game <reason>" line and progress as "progress <0-1> <text>" lines (game_files.cpp)
bool& SetupStep();
void SetupPrint(std::wstring_view line);  // one UTF-8 line on stdout (the parent console's without a pipe), and the log
// the game (game_files.cpp): its folder and this executable's xbe, from the extracted files or a disc image (.iso),
// which it mounts as D:. --game <path> names the disc image or the folder of extracted files; without it they are
// looked for in assets. False after telling the player what is missing; declined, when given, is set when the player
// chose not to start an unknown release.
struct GameFiles {
    std::filesystem::path dir;
    std::vector<uint8_t> xbe;
};
bool FindGame(GameFiles& game, bool* declined = nullptr);
std::string Sha1(const std::vector<uint8_t>& data);  // lower case hex
// the recompiled code, <exe>.dll, built from the game when missing or out of date (game_code.cpp) and loaded; false
// after telling the player why the game cannot start, or when they chose not to start it yet (declined set)
bool PrepareGameCode(const GameFiles& game, bool* declined = nullptr);
// the setup step's build: what is stale, with no window, progress on stdout; the process's exit code
int PrepareGameCodeStep(const GameFiles& game);
int Instance();  // --instance N on the command line, 0 without: a second copy on this PC for system link tests
void* Window();  // HWND
// boot splash: GameInfo::splash .bmp or .png beside the exe, up before the game window
bool OpenSplash();        // window thread, at launch; false without one, and the game window opens at once
void SplashFirstFrame();  // the game's first Swap: waits out the splash's minimum, then opens the game window
void CloseSplash();       // window thread
void OpenGameWindow(bool apply = true);  // any thread but the window thread's; returns once the window is up
// relaunched: the previous instance keeps its window up until this one has shown its first frames (handover.cpp)
bool StartHandover();   // window thread, at launch; true: the game window starts hidden
bool HandingOver();
void FinishHandover();  // any thread but the window thread's: opens the game window, lets the old instance go

// held around ImGui: the window thread's messages and the renderer's frame
std::recursive_mutex& UiLock();

// what the game repo defines once
struct Option {  // a setting in the settings file, flag or value
    const char* key;
    bool* flag;
    uint32_t* value;
};
struct GameInfo {
    const wchar_t* title;        // window and splash
    const wchar_t* short_title;  // message boxes
    const wchar_t* name;         // window classes, crash dumps, handover event
    const char* log;             // log prefix
    const char* settings;        // settings file beside the exe
    const wchar_t* splash;       // .bmp or .png beside the exe
    const wchar_t* missing;      // message when neither the game files nor a disc image are found
    std::vector<std::pair<const char*, const char*>> images;  // xbe file name, executable name
    std::vector<Option> options;
    // the settings file's toml::table, for what options cannot hold
    void (*load)(const void* table);
    void (*save)(void* table);
    void (*init)();                // after the settings load, before the window and boot
    void (*loaded)();              // image in memory, before its entry runs
    void (*window)(void* hwnd);    // the game window is up, before boot
    // window thread, each message after ImGui's; true returns result instead of the host's handling
    bool (*message)(void* hwnd, uint32_t msg, uintptr_t wp, intptr_t lp, intptr_t* result);
    void (*ui)(double fps);        // each frame inside the ImGui frame, UiLock held
    void (*pad)(int port, input::Pad& pad);  // a polled pad before the game gets it
    void (*rumble)(int port, uint16_t& left, uint16_t& right);
    // the title has a 16:9 mode it picks from the console's widescreen setting; false shows it at 4:3 on any output,
    // as a console set to 4:3 would, for titles that draw 4:3 whatever the setting says
    bool widescreen = true;
    // a game setting that turns widescreen off when false (the frame is then 4:3 on any output); null: always on
    const bool* widescreen_option = nullptr;
    // a title that widens its own 4:3 view to the frame (Hor+) can have the frame take the output's shape, 16:10, 21:9
    // or 32:9, up to this width over height; 0 shows a widescreen frame at 16:9
    float widest_aspect = 0;
    // Map a guest port to an SDL controller slot for reads/motors; -1 means no physical controller.
    // GameInfo::pad still receives the original guest port. Null keeps the SDK's one-to-one mapping.
    int (*controller_port)(int port, bool rumble) = nullptr;
    // Additional compatible releases: xbe file name, SHA-1. The exact build hash remains preferred.
    std::vector<std::pair<const char*, const char*>> supported_hashes;
    // xbe file name, SHA-1: other releases the executable runs, each from its own [xbe] named config
    std::vector<std::pair<const char*, const char*>> releases;
    // an in-place reboot (kernel/reboot.cpp), every guest thread ended, before the image starts again: the game's host
    // state goes back to what a new process has
    void (*reboot)() = nullptr;
};
extern const GameInfo kGame;

// sleeps out the rest of the frame for the fps cap
void Pace();

}  // namespace app
