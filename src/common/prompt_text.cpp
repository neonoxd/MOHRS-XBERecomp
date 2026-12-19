#include "common/prompt_text.h"

#include <cstring>
#include <iterator>

namespace prompts {

namespace {

// A control's word in one of the game's languages, upper case unless it may only follow a word (before) or come
// before some text (after). Latin-1, as the strings are. Longer words first where one starts another.
struct Word {
    const char* text;
    Control control;
    const char* before = nullptr;  // the word just before it, a space between
    const char* after = nullptr;   // the text just after it
};
constexpr Word kWords[] = {
    // English
    {"ACTION", Control::Action},
    {"Action", Control::Action, "Press"},
    {"action", Control::Action, "press"},
    {"action", Control::Action, "Press"},
    {"action", Control::Action, "the", " button"},
    {"JUMP", Control::Jump},
    {"CROUCH", Control::Crouch},
    {"crouch", Control::Crouch, "Press"},
    {"FIRE", Control::Fire},
    {"START", Control::Pause},
    {"BACK", Control::Back},
    {"SELECT", Control::Back},
    {"CALL HQ", Control::Back},
    {"INFORMATION", Control::Back},
    {"AIM", Control::Aim},
    {"Grenade", Control::Grenade, nullptr, " button"},
    {"directional button", Control::Zoom, "Use"},
    // French
    {"Action", Control::Action, "sur"},
    {"SAUTER", Control::Jump},
    {"S'ACCROUPIR", Control::Crouch},
    {"TIRER", Control::Fire},
    {"APPEL PC", Control::Back},
    {"VISEE", Control::Aim},
    {"LANCER GRENADE", Control::Grenade},
    // German
    {"AKTION", Control::Action},
    {"SPRINGEN", Control::Jump},
    {"KRIECHEN", Control::Crouch},
    {"Ducken", Control::Crouch, nullptr, "-Taste"},
    {"SCHIESSEN", Control::Fire},
    {"HQ RUFEN", Control::Back},
    {"ZIELEN", Control::Aim},
    // Spanish
    {"ACCI\xD3N", Control::Action},
    {"SALTO", Control::Jump},
    {"AGACHARSE", Control::Crouch},
    {"Agacharse", Control::Crouch, "Pulsa"},
    {"DISPARO", Control::Fire},
    {"LLAMAR CG", Control::Back},
    {"APUNTAR", Control::Aim},
    // Italian
    {"AZIONE", Control::Action},
    {"START (avvio)", Control::Pause},
    {"SALTA", Control::Jump},
    {"ABBASSATI", Control::Crouch},
    {"FUOCO", Control::Fire},
    {"CHIAMA QG", Control::Back},
    {"MIRA", Control::Aim},
    {"LANCIA GRANATA", Control::Grenade},
    // Dutch
    {"ACTIE", Control::Action},
    {"HURKEN", Control::Crouch},
    {"VUREN", Control::Fire},
    {"HOOFDKWARTIER", Control::Back},
    {"RICHTEN", Control::Aim},
    {"GRANAAT", Control::Grenade},
    // Danish
    {"HANDLING", Control::Action},
    {"HOP", Control::Jump},
    {"KN\xC6L", Control::Crouch},
    {"SKYD", Control::Fire},
    {"TILBAGE", Control::Back},
    {"TILKALD HK", Control::Back},
    {"SIGT", Control::Aim},
    // Swedish
    {"KOMMANDO", Control::Action},
    {"HOPPA", Control::Jump},
    {"DUCKA", Control::Crouch},
    {"SKJUT", Control::Fire},
    {"ANROPA H\xD6GKVARTERET", Control::Back},
    {"SIKTA", Control::Aim},
};

bool Letter(char c) {
    auto u = uint8_t(c);
    return (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') || (u >= 0xC0 && u != 0xD7 && u != 0xF7);
}

bool At(const std::string& s, size_t at, const char* text) {
    size_t n = std::strlen(text);
    return at + n <= s.size() && s.compare(at, n, text) == 0;
}

// the word just before at, at its end (one space between)
bool WordBefore(const std::string& s, size_t at, const char* word) {
    size_t n = std::strlen(word);
    if (at < n + 1 || s[at - 1] != ' ') return false;
    size_t start = at - 1 - n;
    return s.compare(start, n, word) == 0 && (start == 0 || !Letter(s[start - 1]));
}

bool Mouse(const std::string& key) {
    return key.find("Mouse") != std::string::npos || key.find("Wheel") != std::string::npos;
}

}  // namespace

std::string Rewrite(const std::string& text, const Keys& keys) {
    if (text.find('%') != std::string::npos) return text;
    // a control's name alone is a label (the controller layout's), not a hint
    for (const Word& w : kWords)
        if (!w.before && !w.after && text == w.text) return text;
    std::string out;
    bool changed = false;
    size_t i = 0;
    while (i < text.size()) {
        const Word* hit = nullptr;
        if (i == 0 || !Letter(text[i - 1])) {
            for (const Word& w : kWords) {
                size_t n = std::strlen(w.text);
                if (!At(text, i, w.text) || (i + n < text.size() && Letter(text[i + n]))) continue;
                if (w.before && !WordBefore(text, i, w.before)) continue;
                if (w.after && !At(text, i + n, w.after)) continue;
                if (keys[w.control].empty()) continue;
                if (!hit || n > std::strlen(hit->text)) hit = &w;
            }
        }
        if (!hit) {
            out += text[i++];
            continue;
        }
        const std::string& name = keys[hit->control];
        const std::string& shown = keys.shown[size_t(hit->control)];
        const std::string& key = shown.empty() ? name : shown;
        size_t end = i + std::strlen(hit->text);
        // quoted ('ACTION' or `ACTION'): the quotes go with it
        if (!out.empty() && (out.back() == '\'' || out.back() == '`') && end < text.size() && text[end] == '\'') {
            out.pop_back();
            end++;
        }
        bool the = out.size() >= 4 && out.compare(out.size() - 4, 4, "the ") == 0;
        if (At(text, end, " button")) {
            // "the ACTION button" names the key, "ACTION button" is the key
            end += 7;
            out += key;
            if (the) out += Mouse(name) ? " button" : " key";
        } else {
            out += key;
        }
        changed = true;
        i = end;
    }
    return changed ? out : text;
}

}  // namespace prompts
