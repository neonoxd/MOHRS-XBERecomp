// Hint text naming the keys bound instead of the controller's actions (src/common/prompt_text.h).
// Build and run:
//   cmd //c "tools\\dev.bat clang++ -std=c++20 -D_CRT_SECURE_NO_WARNINGS -Isrc tests/prompt_text_test.cpp
//     src/common/prompt_text.cpp -o re/prompt_text_test.exe" && ./re/prompt_text_test.exe [prompts.str prompts.off]
// With a language's string files (Global.viv's prompts.str and prompts.off) it prints every string it changes.
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

#include "common/prompt_text.h"

using prompts::Control;
using prompts::Keys;
using prompts::Rewrite;

static int g_failures = 0;
static void Expect(const std::string& in, const std::string& want, const Keys& keys) {
    std::string got = Rewrite(in, keys);
    if (got == want) return;
    std::printf("FAIL: \"%s\"\n  got  \"%s\"\n  want \"%s\"\n", in.c_str(), got.c_str(), want.c_str());
    g_failures++;
}

static Keys Defaults() {
    Keys k;
    k[Control::Action] = "E";
    k[Control::Jump] = "Space";
    k[Control::Crouch] = "C";
    k[Control::Fire] = "Left Mouse";
    k[Control::Pause] = "Esc";
    k[Control::Back] = "Tab";
    k[Control::Aim] = "Right Mouse";
    k[Control::Grenade] = "G";
    k[Control::Zoom] = "Mouse Wheel";
    return k;
}

int main(int argc, char** argv) {
    Keys k = Defaults();
    Expect("Press ACTION to Open Door", "Press E to Open Door", k);
    Expect("Press START button to View Objectives", "Press Esc to View Objectives", k);
    Expect("Press BACK to call HQ", "Press Tab to call HQ", k);
    Expect("Press CALL HQ for hints", "Press Tab for hints", k);
    Expect("Press JUMP to Get Over Pipes", "Press Space to Get Over Pipes", k);
    Expect("Press crouch again to stand.", "Press C again to stand.", k);
    Expect("Press Action to free POW.", "Press E to free POW.", k);
    Expect("Press action near the part", "Press E near the part", k);
    Expect("Press the `ACTION' button to board the plane.", "Press the E key to board the plane.", k);
    Expect("Press and hold the 'ACTION' button to lift it.", "Press and hold the E key to lift it.", k);
    Expect("Press the action button to set explosives.", "Press the E key to set explosives.", k);
    Expect("Point at the flames and press the 'FIRE' button", "Point at the flames and press the Left Mouse button", k);
    Expect("Press 'ACTION' to get onboard the tank.", "Press E to get onboard the tank.", k);
    Expect("Use AIM to Zoom in on Your Target", "Use Right Mouse to Zoom in on Your Target", k);
    Expect("Use directional button to Zoom", "Use Mouse Wheel to Zoom", k);
    Expect("Tap Grenade button to drop grenade. Hold Grenade button to throw.",
           "Tap G to drop grenade. Hold G to throw.", k);
    // the pause screen's line (pause.loc)
    Expect("Press START button to resume mission", "Press Esc to resume mission", k);
    Expect("Press START to resume mission", "Press Esc to resume mission", k);
    Expect("Dr\xFC" "cke START, um weiterzuspielen.", "Dr\xFC" "cke Esc, um weiterzuspielen.", k);
    Expect("Premi il tasto START (avvio) per riprendere la missione", "Premi il tasto Esc per riprendere la missione", k);
    Expect("Tryck p\xE5 START f\xF6r att forts\xE4tta uppdraget", "Tryck p\xE5 Esc f\xF6r att forts\xE4tta uppdraget", k);
    // other languages' words
    Expect("Appuyez sur ACTION pour ouvrir la porte.", "Appuyez sur E pour ouvrir la porte.", k);
    Expect("Appuyez sur S'ACCROUPIR pour passer.", "Appuyez sur C pour passer.", k);
    Expect("Steige mit der AKTION-Taste in den Panzer.", "Steige mit der E-Taste in den Panzer.", k);
    Expect("START-Taste dr\xFC" "cken", "Esc-Taste dr\xFC" "cken", k);
    Expect("Pulsa ACCI\xD3N para abrir la puerta", "Pulsa E para abrir la puerta", k);
    Expect("Pulsa y mant\xE9n el bot\xF3n 'ACCI\xD3N' para elevar", "Pulsa y mant\xE9n el bot\xF3n E para elevar", k);
    Expect("Premi AZIONE per aprire la porta", "Premi E per aprire la porta", k);
    Expect("Tryk p\xE5 'HANDLING'-knappen", "Tryk p\xE5 E-knappen", k);
    // left alone: no control, a word inside another, a label, a format string, lower case outside a hint
    Expect("Get topside.", "Get topside.", k);
    Expect("Hold your Fire until Clemens is in Position", "Hold your Fire until Clemens is in Position", k);
    Expect("TRANSACTION AIMED", "TRANSACTION AIMED", k);
    Expect("ACTION", "ACTION", k);
    Expect("controller port %d and press START to continue.", "controller port %d and press START to continue.", k);
    Expect("Use the action to win", "Use the action to win", k);
    // an unbound control keeps its word
    // keycaps in the fonts take the names' places; "the ... button" still goes by the name
    Keys caps = k;
    caps.shown[size_t(prompts::Control::Action)] = "\x80";
    caps.shown[size_t(prompts::Control::Fire)] = "\x81";
    Expect("Press ACTION to Open Door", "Press \x80 to Open Door", caps);
    Expect("Press the `ACTION' button to board the plane.", "Press the \x80 key to board the plane.", caps);
    Expect("Press JUMP to Get Over Pipes", "Press Space to Get Over Pipes", caps);
    Keys none = k;
    none[Control::Action] = "";
    Expect("Press ACTION to Open Door", "Press ACTION to Open Door", none);
    Expect("Press JUMP and ACTION", "Press Space and ACTION", none);

    if (argc > 2) {
        // every string of a language's table, with its change
        std::ifstream sf(argv[1], std::ios::binary), of(argv[2], std::ios::binary);
        std::vector<char> s{std::istreambuf_iterator<char>(sf), {}}, o{std::istreambuf_iterator<char>(of), {}};
        auto u16 = [&](size_t at) { return size_t(uint8_t(o[at]) | uint8_t(o[at + 1]) << 8); };
        size_t count = u16(0), at = 0, changed = 0;
        for (size_t i = 0; i < count && at < s.size(); i++) {
            size_t len = u16(2 + 2 * i);
            std::string text(s.data() + at, strnlen(s.data() + at, std::min(len, s.size() - at)));
            at += len;
            std::string out = Rewrite(text, k);
            if (out == text) continue;
            changed++;
            std::printf("%4zu %s\n     %s\n", i, text.c_str(), out.c_str());
        }
        std::printf("%zu of %zu changed\n", changed, count);
    }
    if (g_failures) {
        std::printf("%d failures\n", g_failures);
        return 1;
    }
    std::printf("prompt text: ok\n");
    return 0;
}
