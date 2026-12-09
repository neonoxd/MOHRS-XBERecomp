// The game: the disc image (.iso) or folder of extracted files --game names, else the game in assets. The xbe must be
// the one this executable was recompiled from, or a compatible release declared by the game.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cwctype>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>

#include "app/app.h"
#include "core/log.h"
#include "image_symbols.h"
#include "kernel/crypto.h"
#include "kernel/disc.h"

extern const char kImageSha1[];  // the xbe recompiled into this executable, written by CMake

namespace app {

namespace {

namespace fs = std::filesystem;

// assets beside the exe or in any folder above it (the build output)
fs::path FindAssets() {
    auto dir = ExeDir();
    std::error_code ec;
    for (int i = 0; i < 6; i++) {
        if (fs::is_directory(dir / "assets", ec)) return dir / "assets";
        if (!dir.has_parent_path() || dir.parent_path() == dir) break;
        dir = dir.parent_path();
    }
    return {};
}

// the xbe this executable was recompiled from, or another release of it with its own config
bool Runs(const std::string& sha) {
    if (sha == kImageSha1) return true;
    for (auto& [xbe, release] : kGame.releases)
        if (std::string_view(xbe) == IMAGE_XBE && sha == release) return true;
    return false;
}

bool ReadHostFile(const fs::path& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), {});
    return true;
}

// The unknown release question: a message box's Yes, No and Cancel, renamed as it opens (and widened to fit). The
// executable has no common controls 6 manifest, so there is no task dialog to give custom buttons.
constexpr int kStart = IDYES, kAlways = IDNO, kQuit = IDCANCEL;
const std::pair<int, const wchar_t*> kLabels[] = {{kStart, L"&Start"}, {kAlways, L"&Don't ask again"}, {kQuit, L"&Quit"}};
HHOOK g_label_hook;

void LabelButtons(HWND box) {
    HWND buttons[3];
    RECT rects[3];
    for (int i = 0; i < 3; i++) {
        buttons[i] = GetDlgItem(box, kLabels[i].first);
        if (!buttons[i]) return;
        SetWindowTextW(buttons[i], kLabels[i].second);
        GetWindowRect(buttons[i], &rects[i]);
        MapWindowPoints(nullptr, box, reinterpret_cast<POINT*>(&rects[i]), 2);
    }
    // the widest label with the button's height as its padding, all three that wide
    int height = rects[0].bottom - rects[0].top, width = rects[0].right - rects[0].left;
    HDC dc = GetDC(buttons[0]);
    HGDIOBJ font = SelectObject(dc, HGDIOBJ(SendMessageW(buttons[0], WM_GETFONT, 0, 0)));
    for (auto& [id, label] : kLabels) {
        std::wstring text = label;
        std::erase(text, L'&');
        SIZE size{};
        GetTextExtentPoint32W(dc, text.c_str(), int(text.size()), &size);
        width = std::max(width, int(size.cx) + height);
    }
    SelectObject(dc, font);
    ReleaseDC(buttons[0], dc);
    // right aligned as before, the box wider when the row would pass its left margin
    int gap = rects[1].left - rects[0].right;
    RECT client;
    GetClientRect(box, &client);
    int margin = client.right - rects[2].right, left = rects[2].right - (3 * width + 2 * gap);
    if (left < margin) {
        RECT frame;
        GetWindowRect(box, &frame);
        int widen = margin - left;
        SetWindowPos(box, nullptr, frame.left - widen / 2, frame.top, frame.right - frame.left + widen,
                     frame.bottom - frame.top, SWP_NOZORDER | SWP_NOACTIVATE);
        left = margin;
    }
    for (int i = 0; i < 3; i++)
        SetWindowPos(buttons[i], nullptr, left + i * (width + gap), rects[i].top, width, height,
                     SWP_NOZORDER | SWP_NOACTIVATE);
}

LRESULT CALLBACK LabelHook(int code, WPARAM wparam, LPARAM lparam) {
    HHOOK hook = g_label_hook;
    if (code == HCBT_ACTIVATE) {
        UnhookWindowsHookEx(g_label_hook);
        g_label_hook = nullptr;
        LabelButtons(reinterpret_cast<HWND>(wparam));
    }
    return CallNextHookEx(hook, code, wparam, lparam);
}

int AskUnknownRelease(const fs::path& name) {
    std::wstring text = name.filename().wstring() +
                        L" is a different release of the game than this build was made from, and will most likely "
                        L"crash.\n\nStart it anyway?\n\nDon't ask again starts it now and from now on without asking "
                        L"(check_game_hash = false in settings.toml).";
    g_label_hook = SetWindowsHookExW(WH_CBT, LabelHook, nullptr, GetCurrentThreadId());
    int answer = MessageBoxW(nullptr, text.c_str(), kGame.short_title, MB_ICONWARNING | MB_YESNOCANCEL | MB_DEFBUTTON3);
    if (g_label_hook) UnhookWindowsHookEx(g_label_hook);
    g_label_hook = nullptr;
    return answer;
}

std::wstring Wide(const char* text) {
    int size = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
    std::wstring out(size_t(size > 0 ? size - 1 : 0), L'\0');
    if (size > 1) MultiByteToWideChar(CP_UTF8, 0, text, -1, out.data(), size);
    return out;
}

// what the player must fix before the game can start: a message box, or in the setup step the launcher's line
void TellMissing(const std::wstring& text) {
    if (SetupStep()) SetupPrint(L"wrong-input game " + text);
    else MessageBoxW(nullptr, text.c_str(), kGame.short_title, MB_ICONERROR);
}

}  // namespace

bool CommandArgument(const wchar_t* line, std::wstring_view name, std::wstring* value) {
    int count = 0;
    LPWSTR* args = CommandLineToArgvW(line, &count);
    if (!args) return false;
    bool found = false;
    for (int i = 1; i < count && !found; i++) {  // args[0] is the program
        std::wstring_view arg = args[i];
        if (arg == name) {
            found = true;
            bool next = i + 1 < count && std::wstring_view(args[i + 1]).substr(0, 2) != L"--";
            if (value) *value = next ? args[i + 1] : L"";
        } else if (arg.size() > name.size() && arg.substr(0, name.size()) == name && arg[name.size()] == L'=') {
            found = true;
            if (value) *value = arg.substr(name.size() + 1);
        }
    }
    LocalFree(args);
    return found;
}

bool& SetupStep() {
    static bool step = false;
    return step;
}

void SetupPrint(std::wstring_view line) {
    // the launcher's pipe; started from a console instead, this GUI executable writes to that console
    static HANDLE out = [] {
        HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
        if (h && h != INVALID_HANDLE_VALUE) return h;
        if (!AttachConsole(ATTACH_PARENT_PROCESS)) return INVALID_HANDLE_VALUE;
        return CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0,
                           nullptr);
    }();
    std::wstring one(line);
    std::replace(one.begin(), one.end(), L'\n', L' ');  // one line each: the launcher reads them so
    std::erase(one, L'\r');
    int size = WideCharToMultiByte(CP_UTF8, 0, one.data(), int(one.size()), nullptr, 0, nullptr, nullptr);
    std::string text(size_t(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, one.data(), int(one.size()), text.data(), size, nullptr, nullptr);
    LOGR("Setup: %s", text.c_str());
    text += "\n";
    DWORD written = 0;
    if (out != INVALID_HANDLE_VALUE) WriteFile(out, text.data(), DWORD(text.size()), &written, nullptr);
}

std::string Sha1(const std::vector<uint8_t>& data) {
    alignas(8) uint8_t ctx[128];
    uint8_t digest[20];
    crypto::ShaInit(ctx);
    crypto::ShaUpdate(ctx, data.data(), data.size());
    crypto::ShaFinal(ctx, digest);
    std::string hex;
    for (uint8_t b : digest) {
        hex += "0123456789abcdef"[b >> 4];
        hex += "0123456789abcdef"[b & 15];
    }
    return hex;
}

bool FindGame(GameFiles& game, bool* declined) {
    if (declined) *declined = false;
    // --game: the one copy the player picked (RecompLauncher passes it); else the game in assets
    std::wstring named;
    bool given = CommandArgument(GetCommandLineW(), L"--game", &named);
    fs::path loose;              // a folder that may hold the extracted files
    std::vector<fs::path> isos;  // disc images, sorted
    std::wstring reason;         // why the named copy cannot be used, for the player
    std::error_code ec;
    if (given) {
        fs::path path(named);
        if (named.empty() || !fs::exists(path, ec)) {
            TellMissing(named.empty() ? L"--game names no disc image or folder." : path.wstring() + L" was not found.");
            return false;
        }
        if (fs::is_directory(path, ec)) loose = path;
        else isos.push_back(path);
        reason = path.filename().wstring() + L" has no " + Wide(IMAGE_XBE) +
                 L": pick the game's disc image (.iso) or the folder its files were extracted to.";
    } else if (loose = FindAssets(); !loose.empty()) {
        for (auto& e : fs::directory_iterator(loose, ec)) {
            std::wstring ext = e.path().extension().wstring();
            std::transform(ext.begin(), ext.end(), ext.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
            if (ext == L".iso" && e.is_regular_file(ec)) isos.push_back(e.path());
        }
        std::sort(isos.begin(), isos.end());
    }

    // Prefer the exact build hash; otherwise the first supported copy, then offer an unknown release.
    // Within each group, extracted files precede sorted disc images.
    GameFiles supported, other;
    std::unique_ptr<kernel::Disc> supported_disc, other_disc;
    bool have_supported = false;
    fs::path other_name;
    // dir: the game's folder, D: when no disc image is mounted
    auto consider = [&](const fs::path& name, const fs::path& dir, std::vector<uint8_t> xbe,
                        std::unique_ptr<kernel::Disc> disc) {
        std::string sha = Sha1(xbe);
        bool match = Runs(sha);
        bool compatible = std::any_of(kGame.supported_hashes.begin(), kGame.supported_hashes.end(), [&](const auto& entry) {
            return std::string_view(entry.first) == IMAGE_XBE && sha == entry.second;
        });
        LOGR("Game: %s in %s, sha1 %s%s", IMAGE_XBE, name.string().c_str(), sha.c_str(),
             match ? "" : compatible ? ", supported release" : ", another release");
        if (match) {
            game = {dir, std::move(xbe)};
            kernel::MountDisc(std::move(disc));
            return true;
        }
        if (compatible && !have_supported) {
            supported = {dir, std::move(xbe)};
            supported_disc = std::move(disc);
            have_supported = true;
        } else if (!compatible && other_name.empty()) {
            other = {dir, std::move(xbe)};
            other_disc = std::move(disc);
            other_name = name;
        }
        return false;
    };

    std::vector<uint8_t> xbe;
    if (!loose.empty() && ReadHostFile(loose / IMAGE_XBE, xbe) && consider(loose, loose, std::move(xbe), nullptr))
        return true;
    for (const fs::path& iso : isos) {
        auto disc = std::make_unique<kernel::Disc>();
        std::string error;
        if (!disc->Open(iso, error)) {
            LOGW("game: %s: %s", iso.string().c_str(), error.c_str());
            reason = iso.filename().wstring() + L" cannot be used: " + Wide(error.c_str()) +
                     L". Pick the game's Xbox disc image (.iso) or the folder its files were extracted to.";
            continue;
        }
        if (!disc->Load(IMAGE_XBE, xbe)) {
            LOGW("game: %s has no %s", iso.string().c_str(), IMAGE_XBE);
            continue;
        }
        if (consider(iso, given ? iso.parent_path() : loose, std::move(xbe), std::move(disc))) return true;
    }

    if (have_supported) {
        game = std::move(supported);
        kernel::MountDisc(std::move(supported_disc));
        return true;
    }

    if (other_name.empty()) {
        TellMissing(given ? reason : std::wstring(kGame.missing));
        return false;
    }
    // check_game_hash = false: the player knows, and a title launch (a process restart) would ask every time
    if (!Get().check_game_hash) {
        LOGW("Game: %s is another release, started without asking (check_game_hash = false)",
             other_name.string().c_str());
    } else if (SetupStep()) {
        // no questions in the setup step: the launcher shows this, and the player picks another copy
        TellMissing(other_name.filename().wstring() + L" is a different release of the game than this build was made "
                    L"from, and will most likely crash. To use it anyway, set check_game_hash = false in settings.toml.");
        return false;
    } else {
        int answer = AskUnknownRelease(other_name);
        if (answer != kStart && answer != kAlways) {
            if (declined) *declined = true;
            return false;
        }
        if (answer == kAlways) {
            Get().check_game_hash = false;
            Save();
            LOGR("Game: check_game_hash = false (Don't ask again)");
        }
    }
    game = std::move(other);
    kernel::MountDisc(std::move(other_disc));
    return true;
}

}  // namespace app
