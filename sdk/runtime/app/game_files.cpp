// The game in assets: its files, or a disc image (.iso) with this executable's xbe on it. The xbe must be the one
// this executable was recompiled from, or a compatible release declared by the game.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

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

}  // namespace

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

bool FindGame(GameFiles& game) {
    fs::path assets = FindAssets();
    std::vector<fs::path> isos;
    std::error_code ec;
    if (!assets.empty())
        for (auto& e : fs::directory_iterator(assets, ec)) {
            std::wstring ext = e.path().extension().wstring();
            std::transform(ext.begin(), ext.end(), ext.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
            if (ext == L".iso" && e.is_regular_file(ec)) isos.push_back(e.path());
        }
    std::sort(isos.begin(), isos.end());

    // Prefer the exact build hash; otherwise the first supported copy, then offer an unknown release.
    // Within each group, extracted files precede sorted disc images.
    GameFiles supported, other;
    std::unique_ptr<kernel::Disc> supported_disc, other_disc;
    bool have_supported = false;
    fs::path other_name;
    auto consider = [&](const fs::path& name, std::vector<uint8_t> xbe, std::unique_ptr<kernel::Disc> disc) {
        std::string sha = Sha1(xbe);
        bool match = Runs(sha);
        bool compatible = std::any_of(kGame.supported_hashes.begin(), kGame.supported_hashes.end(), [&](const auto& entry) {
            return std::string_view(entry.first) == IMAGE_XBE && sha == entry.second;
        });
        LOGR("Game: %s in %s, sha1 %s%s", IMAGE_XBE, name.string().c_str(), sha.c_str(),
             match ? "" : compatible ? ", supported release" : ", another release");
        if (match) {
            game = {assets, std::move(xbe)};
            kernel::MountDisc(std::move(disc));
            return true;
        }
        if (compatible && !have_supported) {
            supported = {assets, std::move(xbe)};
            supported_disc = std::move(disc);
            have_supported = true;
        } else if (!compatible && other_name.empty()) {
            other = {assets, std::move(xbe)};
            other_disc = std::move(disc);
            other_name = name;
        }
        return false;
    };

    std::vector<uint8_t> xbe;
    if (!assets.empty() && ReadHostFile(assets / IMAGE_XBE, xbe) && consider(assets, std::move(xbe), nullptr)) return true;
    for (const fs::path& iso : isos) {
        auto disc = std::make_unique<kernel::Disc>();
        std::string error;
        if (!disc->Open(iso, error)) {
            LOGW("game: %s: %s", iso.string().c_str(), error.c_str());
            continue;
        }
        if (!disc->Load(IMAGE_XBE, xbe)) {
            LOGW("game: %s has no %s", iso.string().c_str(), IMAGE_XBE);
            continue;
        }
        if (consider(iso, std::move(xbe), std::move(disc))) return true;
    }

    if (have_supported) {
        game = std::move(supported);
        kernel::MountDisc(std::move(supported_disc));
        return true;
    }

    if (other_name.empty()) {
        MessageBoxW(nullptr, kGame.missing, kGame.short_title, MB_ICONERROR);
        return false;
    }
    // check_game_hash = false: the player knows, and a title launch (a process restart) would ask every time
    if (!Get().check_game_hash) {
        LOGW("Game: %s is another release, started without asking (check_game_hash = false)",
             other_name.string().c_str());
    } else {
        int answer = AskUnknownRelease(other_name);
        if (answer != kStart && answer != kAlways) return false;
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
