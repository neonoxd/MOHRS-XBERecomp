#include "common/font_faces.h"

#include <windows.h>

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>

#include "core/log.h"

namespace fontfaces {

namespace {

// where a TrueType font comes from: a file in the Windows fonts folder, or a resource of the executable
// (src/fonts.rc.in)
struct Source {
    const char* what;
    const char* system_file;  // nullptr: none
    const char* resource;     // nullptr: none
};

constexpr Source kGaramondMedium{"EB Garamond Medium", nullptr, "MOHRS_FONT_GARAMOND_MEDIUM"};
constexpr Source kGaramondRegular{"EB Garamond Regular", nullptr, "MOHRS_FONT_GARAMOND_REGULAR"};
constexpr Source kLucidaConsole{"Lucida Console", "lucon.ttf", nullptr};
constexpr Source kCousine{"Cousine", nullptr, "MOHRS_FONT_COUSINE"};
constexpr Source kArial{"Arial", "arial.ttf", nullptr};

// the game fonts by the start of their file names, and the fonts to try for each, in order
struct Use {
    const char* prefix;
    const Source* sources[2];
};
constexpr Use kUses[] = {
    {"FEFont", {&kGaramondMedium, nullptr}},
    {"PauseScreenFont", {&kGaramondRegular, nullptr}},
    {"subtitleFont", {&kLucidaConsole, &kCousine}},
    {"objFont", {&kLucidaConsole, &kCousine}},
    {"Arial", {&kArial, nullptr}},
    {"debugFont", {&kArial, nullptr}},
};

std::vector<uint8_t> FromSystem(const char* file) {
    wchar_t dir[MAX_PATH];
    UINT n = GetWindowsDirectoryW(dir, MAX_PATH);
    if (!n || n >= MAX_PATH) return {};
    std::wstring path = std::wstring(dir) + L"\\Fonts\\";
    for (const char* c = file; *c; c++) path += wchar_t(*c);
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), {});
}

std::vector<uint8_t> FromResource(const char* name) {
    HMODULE module = GetModuleHandleW(nullptr);
    HRSRC found = FindResourceA(module, name, MAKEINTRESOURCEA(10));  // RT_RCDATA
    if (!found) return {};
    HGLOBAL loaded = LoadResource(module, found);
    const void* data = loaded ? LockResource(loaded) : nullptr;
    DWORD size = SizeofResource(module, found);
    if (!data || !size) return {};
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    return std::vector<uint8_t>(bytes, bytes + size);
}

// each source read once (guest thread)
const std::vector<uint8_t>& Load(const Source& s) {
    static std::map<const Source*, std::vector<uint8_t>> loaded;
    auto it = loaded.find(&s);
    if (it != loaded.end()) return it->second;
    std::vector<uint8_t> bytes = s.system_file ? FromSystem(s.system_file) : FromResource(s.resource);
    if (bytes.empty()) LOGW("Fonts: %s not found (%s)", s.what, s.system_file ? s.system_file : s.resource);
    return loaded.emplace(&s, std::move(bytes)).first->second;
}

}  // namespace

const std::vector<uint8_t>* For(const std::string& name, std::string* what) {
    if (const char* v = std::getenv("MOHRS_FONTS"); v && _stricmp(v, "upscaled") == 0) return nullptr;
    for (const Use& use : kUses) {
        if (_strnicmp(name.c_str(), use.prefix, std::strlen(use.prefix)) != 0) continue;
        for (const Source* s : use.sources) {
            if (!s) continue;
            const std::vector<uint8_t>& bytes = Load(*s);
            if (bytes.empty()) continue;
            if (what) *what = s->what;
            return &bytes;
        }
        return nullptr;
    }
    return nullptr;
}

}  // namespace fontfaces
