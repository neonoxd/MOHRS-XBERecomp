#pragma once
// The game's hint and popup text names its controls by the action ("Press ACTION to Open Door", "Press START button
// to View Objectives", "Press the `ACTION' button to board the plane"), in each language with its own words
// (AKTION-Taste, ACCIÓN, AZIONE). For a keyboard player those words become the keys bound to the actions: "Press E
// to Open Door", "Press Esc to View Objectives", "Press the E key to board the plane" (docs/menus.md "Button
// prompts"). Strings are Latin-1, as the game's are.
#include <string>

namespace prompts {

// the controls the text names
enum class Control { Action, Jump, Crouch, Fire, Pause, Back, Aim, Grenade, Zoom, Count };

// each control's key as the text should name it ("E", "Left Mouse", "Mouse Wheel"); an empty one keeps the game's
// word. shown, when not empty, is what the text has in the name's place: the key's keycap in the game's fonts
// (codes 0x80 to 0x9F, src/common/font_caps.h)
struct Keys {
    std::string name[size_t(Control::Count)];
    std::string shown[size_t(Control::Count)];
    const std::string& operator[](Control c) const { return name[size_t(c)]; }
    std::string& operator[](Control c) { return name[size_t(c)]; }
};

// the text with its control words replaced; the text as it was when it names none, is only a control's name (the
// controller layout's labels) or is a format string
std::string Rewrite(const std::string& text, const Keys& keys);

}  // namespace prompts
