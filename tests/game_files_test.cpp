// Host test with tiny synthetic XDVDFS images; no game files, game window or message boxes.
// tools\dev.bat clang++ -std=c++20 -Isdk/runtime -Igenerated/game tests/game_files_test.cpp
//     sdk/runtime/kernel/disc.cpp sdk/runtime/kernel/crypto.cpp -luser32 -lgdi32 -lshell32 -o re/game_files_test.exe
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string_view>

#include "app/app.h"
#include "core/log.h"
#include "kernel/disc.h"
#include "image_symbols.h"

namespace {
std::filesystem::path exe_dir;
std::wstring command_line = L"test.exe";
LPWSTR TestCommandLine() { return command_line.data(); }
int messages = 0, saves = 0, reply = IDCANCEL;
UINT message_flags = 0;
int TestMessageBox(HWND, LPCWSTR, LPCWSTR, UINT flags) {
    ++messages;
    message_flags = flags;
    return reply;
}
}

// Exercise the production finder while keeping its unknown-release confirmation headless.
#define MessageBoxW TestMessageBox
#define GetCommandLineW TestCommandLine
#include "../sdk/runtime/app/game_files.cpp"
#undef GetCommandLineW
#undef MessageBoxW

extern const char kImageSha1[] = "01bada152405b958af7e5fe4c072d1cee851aa3b";  // "baseline"
const app::GameInfo app::kGame = {
    .short_title = L"game files test",
    .missing = L"missing fixture",
    .supported_hashes = {
        {IMAGE_XBE, "18bc5956dbf1cc6c9a5baeb624c9e7e472a04c2e"},  // "USA"
        {IMAGE_XBE, "576347ec826f38428d8c8a6f8ec4acb2bceab911"},  // "Europe"
        {std::string_view(IMAGE_XBE) == "default.xbe" ? "moh3rdc.xbe" : "default.xbe",
         "a88a3dbaba203a8299bad3c2037aaaf2ea2f55c1"},  // "other-image"
    },
};
std::filesystem::path app::ExeDir() { return exe_dir; }
app::Renderer app::DefaultRenderer() { return app::Renderer::D3D12; }
app::Settings& app::Get() {
    static Settings s;
    return s;
}
void app::Save() { ++saves; }
void logx::Write(Level, const char*, ...) {}

namespace {
namespace fs = std::filesystem;

void Check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "%s\n", what); std::exit(1); }
}

fs::path Begin(const char* name) {
    kernel::MountDisc(nullptr);
    messages = 0;
    saves = 0;
    reply = IDCANCEL;
    message_flags = 0;
    exe_dir = fs::absolute(fs::path("re/game-files-test") / std::to_string(GetCurrentProcessId()) / name / "bin");
    fs::path assets = exe_dir.parent_path() / "assets";
    fs::create_directories(assets);
    return assets;
}

void WriteFile(const fs::path& path, std::string_view data) {
    std::ofstream out(path, std::ios::binary);
    out.write(data.data(), data.size());
    Check(out.good(), "write loose fixture");
}

void WriteIso(const fs::path& path, std::string_view data) {
    constexpr uint32_t sector = 2048;
    std::vector<uint8_t> bytes(35 * sector);
    auto put32 = [&](size_t at, uint32_t value) { std::memcpy(&bytes[at], &value, 4); };
    constexpr char magic[] = "MICROSOFT*XBOX*MEDIA";
    std::memcpy(&bytes[32 * sector], magic, sizeof(magic) - 1);
    std::memcpy(&bytes[32 * sector + 0x7EC], magic, sizeof(magic) - 1);
    put32(32 * sector + 0x14, 33);
    std::string_view name = IMAGE_XBE;
    put32(32 * sector + 0x18, uint32_t((14 + name.size() + 3) & ~size_t(3)));
    put32(33 * sector + 4, 34);
    put32(33 * sector + 8, uint32_t(data.size()));
    bytes[33 * sector + 13] = uint8_t(name.size());
    std::memcpy(&bytes[33 * sector + 14], name.data(), name.size());
    std::memcpy(&bytes[34 * sector], data.data(), data.size());
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    Check(out.good(), "write disc fixture");
}

// the setup step's stdout, a pipe read back after each step
HANDLE step_out = nullptr;
std::string StepOutput() {
    std::string text;
    DWORD ready = 0;
    while (PeekNamedPipe(step_out, nullptr, 0, nullptr, &ready, nullptr) && ready) {
        std::string chunk(ready, '\0');
        DWORD got = 0;
        ReadFile(step_out, chunk.data(), ready, &got, nullptr);
        text.append(chunk.data(), got);
    }
    return text;
}

void Expect(std::string_view data, const char* disc = nullptr, const fs::path& dir = {}) {
    app::GameFiles game;
    Check(app::FindGame(game), "supported fixture accepted");
    Check(dir.empty() || game.dir == dir, "the game's folder is the named copy's");
    Check(std::string_view(reinterpret_cast<const char*>(game.xbe.data()), game.xbe.size()) == data, "correct XBE selected");
    Check(messages == 0, "supported release never prompts");
    const auto* mounted = kernel::MountedDisc();
    Check(disc ? mounted && mounted->Path().filename() == disc : !mounted, "selected XBE and disc stay paired");
}
}

int main() {
    auto assets = Begin("baseline");
    WriteIso(assets / "baseline.iso", "baseline");
    Expect("baseline", "baseline.iso");

    assets = Begin("usa");
    WriteIso(assets / "usa.iso", "USA");
    Expect("USA", "usa.iso");

    assets = Begin("europe");
    WriteIso(assets / "europe.iso", "Europe");
    Expect("Europe", "europe.iso");

    assets = Begin("all");
    WriteIso(assets / "a-europe.iso", "Europe");
    WriteIso(assets / "b-usa.iso", "USA");
    WriteIso(assets / "z-baseline.iso", "baseline");
    Expect("baseline", "z-baseline.iso");

    assets = Begin("unknown-before-supported");
    WriteIso(assets / "a-unknown.iso", "unknown");
    WriteIso(assets / "b-usa.iso", "USA");
    Expect("USA", "b-usa.iso");

    assets = Begin("loose-supported");
    WriteFile(assets / IMAGE_XBE, "USA");
    WriteIso(assets / "europe.iso", "Europe");
    Expect("USA");

    assets = Begin("disc-exact-before-loose-supported");
    WriteFile(assets / IMAGE_XBE, "USA");
    WriteIso(assets / "baseline.iso", "baseline");
    Expect("baseline", "baseline.iso");

    assets = Begin("wrong-image-hash");
    WriteIso(assets / "wrong.iso", "other-image");
    app::GameFiles game;
    Check(!app::FindGame(game) && messages == 1, "a supported hash for another XBE still prompts");

    assets = Begin("unknown");
    WriteIso(assets / "unknown.iso", "unknown");
    Check(!app::FindGame(game) && messages == 1 && (message_flags & MB_ICONWARNING), "unknown release retains warning and rejection");
    Check((message_flags & MB_DEFBUTTON3) && (message_flags & MB_YESNOCANCEL), "Quit is the default answer");
    reply = IDYES;
    Check(app::FindGame(game) && messages == 2 && kernel::MountedDisc(), "unknown release can still be explicitly accepted");
    Check(saves == 0 && app::Get().check_game_hash, "Start asks again next time");
    kernel::MountDisc(nullptr);

    assets = Begin("unknown-dont-ask-again");
    WriteIso(assets / "unknown.iso", "unknown");
    reply = IDNO;
    Check(app::FindGame(game) && messages == 1 && kernel::MountedDisc(), "Don't ask again starts it");
    Check(saves == 1 && !app::Get().check_game_hash, "Don't ask again saves check_game_hash = false");
    kernel::MountDisc(nullptr);
    Check(app::FindGame(game) && messages == 1 && saves == 1, "and the next start does not ask");
    app::Get().check_game_hash = true;
    kernel::MountDisc(nullptr);

    assets = Begin("unknown-unchecked");
    WriteIso(assets / "unknown.iso", "unknown");
    app::Get().check_game_hash = false;
    Check(app::FindGame(game) && messages == 0 && kernel::MountedDisc(), "check_game_hash = false starts it unasked");
    app::Get().check_game_hash = true;
    kernel::MountDisc(nullptr);

    // the command line's arguments
    std::wstring value;
    Check(app::CommandArgument(L"x.exe --game=C:\\a\\g.iso", L"--game", &value) && value == L"C:\\a\\g.iso", "--game=path");
    Check(app::CommandArgument(L"x.exe --game \"C:\\a b\\g.iso\" --prepare", L"--game", &value) &&
              value == L"C:\\a b\\g.iso", "--game path, quoted");
    Check(app::CommandArgument(L"x.exe \"--game=C:\\a b\\g.iso\"", L"--game", &value) && value == L"C:\\a b\\g.iso",
          "--game=path, quoted whole");
    Check(app::CommandArgument(L"x.exe --game --prepare", L"--game", &value) && value.empty(), "--game with no path");
    Check(app::CommandArgument(L"x.exe --game=g.iso --prepare", L"--prepare"), "a flag");
    Check(!app::CommandArgument(L"x.exe --gamer=1 --games", L"--game", &value), "only the whole name");
    Check(!app::CommandArgument(L"--game=x.iso", L"--game"), "not the program's own name");

    // --game names a disc image anywhere: the one in assets is not looked at
    assets = Begin("named-iso");
    WriteIso(assets / "baseline.iso", "baseline");
    fs::path picked = assets.parent_path() / "picked folder";
    fs::create_directories(picked);
    WriteIso(picked / "game.iso", "USA");
    command_line = L"test.exe \"--game=" + (picked / "game.iso").wstring() + L"\"";
    Expect("USA", "game.iso", picked);

    // or the folder of extracted files
    assets = Begin("named-folder");
    WriteIso(assets / "baseline.iso", "baseline");
    picked = assets.parent_path() / "extracted";
    fs::create_directories(picked);
    WriteFile(picked / IMAGE_XBE, "Europe");
    command_line = L"test.exe --game \"" + picked.wstring() + L"\"";
    Expect("Europe", nullptr, picked);

    assets = Begin("named-missing");
    WriteIso(assets / "baseline.iso", "baseline");
    command_line = L"test.exe --game=" + (assets / "gone.iso").wstring();
    bool declined = true;
    Check(!app::FindGame(game, &declined) && messages == 1 && !declined, "a missing named copy is told, not declined");

    assets = Begin("named-folder-empty");
    command_line = L"test.exe --game=" + assets.wstring();
    Check(!app::FindGame(game, &declined) && messages == 1 && !declined, "a named folder without the xbe is told");

    assets = Begin("declined");
    command_line = L"test.exe";
    WriteIso(assets / "unknown.iso", "unknown");
    Check(!app::FindGame(game, &declined) && messages == 1 && declined, "Quit on the unknown release is declined");

    // the setup step: no message boxes, the reason as the launcher's wrong-input line
    HANDLE write = nullptr;
    Check(CreatePipe(&step_out, &write, nullptr, 1 << 16) && SetStdHandle(STD_OUTPUT_HANDLE, write), "stdout pipe");
    app::SetupStep() = true;
    assets = Begin("step-missing");
    command_line = L"test.exe --prepare --game=" + (assets / "gone.iso").wstring();
    Check(!app::FindGame(game, &declined) && messages == 0 && !declined, "setup step: missing copy, no message box");
    std::string out = StepOutput();
    Check(out.rfind("wrong-input game ", 0) == 0 && out.ends_with("gone.iso was not found.\n"), "setup step: wrong-input line");

    assets = Begin("step-unknown");
    WriteIso(assets / "unknown.iso", "unknown");
    command_line = L"test.exe --prepare --game=" + (assets / "unknown.iso").wstring();
    Check(!app::FindGame(game, &declined) && messages == 0 && !declined, "setup step: unknown release is not asked");
    out = StepOutput();
    Check(out.rfind("wrong-input game unknown.iso is a different release", 0) == 0 && out.find('\n') == out.size() - 1,
          "setup step: unknown release on one wrong-input line");
    app::Get().check_game_hash = false;
    Check(app::FindGame(game) && messages == 0 && StepOutput().empty(), "setup step: check_game_hash = false builds it");
    app::Get().check_game_hash = true;
    kernel::MountDisc(nullptr);

    assets = Begin("step-not-a-disc");
    WriteFile(assets / "notes.iso", "not a disc");
    command_line = L"test.exe --prepare --game=" + (assets / "notes.iso").wstring();
    Check(!app::FindGame(game) && messages == 0, "setup step: not a disc image");
    out = StepOutput();
    Check(out.rfind("wrong-input game notes.iso cannot be used: no Xbox disc image. Pick", 0) == 0, "setup step: says why");
    app::SetupStep() = false;
    command_line = L"test.exe";

    std::puts("game files: supported releases, exact-hash priority, disc pairing, unknown-release, --game and setup step "
              "checks passed");
}
