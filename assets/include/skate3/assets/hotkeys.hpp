// SPDX-License-Identifier: GPL-3.0-only
#pragma once

// ==== hotkeys ==== HOST: the keyboard keys of play that a player can change (the launcher's Settings > Game > Hotkeys). config.ini
// `hotkeys` holds the changed ones only ("chat:Y record_clip:R"); everything else has its default key. The launcher has the same
// two tables (launcher/backend/hotkeys.py; its tests compare them with this file).
#include <algorithm>
#include <array>
#include <cstddef>
#include <functional>
#include <sstream>
#include <string>
#include <string_view>

namespace skate3::assets {

enum class Hotkey { free_camera, record_clip, save_last_run, chat, pb_leaderboard, online_games, realistic_window, controller_setup,
                    bounce_pop, frame_cap, brighter, darker };
struct HotkeyBinding { std::string id; int key; std::string name; }; // its word in config.ini, the Windows virtual key, the key's name
using Hotkeys = std::array<HotkeyBinding, 12>;                       // in Hotkey's order

inline Hotkeys default_hotkeys() {
    return {{{"free_camera", 0x71, "F2"}, {"record_clip", 0x78, "F9"}, {"save_last_run", 0x79, "F10"}, {"chat", 0x54, "T"},
             {"pb_leaderboard", 0x09, "Tab"}, {"online_games", 0x75, "F6"}, {"realistic_window", 0x7B, "F12"}, {"controller_setup", 0x77, "F8"},
             {"bounce_pop", 0x74, "F5"}, {"frame_cap", 0x72, "F3"}, {"brighter", 0x26, "Up"}, {"darker", 0x28, "Down"}}};
}

// Keys no hotkey can have: the mouse, the modifiers, the keys the game's screens use themselves, and the punctuation keys that are another
// character on another country's keyboard.
inline constexpr std::array fixed_keys{
    0x01, 0x02, 0x04, 0x05, 0x06, 0x08, 0x0D, 0x10, 0x11, 0x12, 0x1B, 0x21, 0x22, 0x24, 0x2C, 0x2D, 0x2E, 0x31, 0x32, 0x33, 0x34, 0x5B, 0x5C, 0x5D,
    0x70, 0x73, 0x76, 0x7A, 0x90, 0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xBA, 0xBF, 0xC0, 0xDB, 0xDC, 0xDD, 0xDE};

// `text` = config.ini's hotkeys, key_code = a key's name -> its virtual key (0: no such key). A word that is no "action:key" and a
// fixed key change nothing; of two actions on one key the first goes back to its default.
inline Hotkeys parse_hotkeys(std::string_view text, const std::function<int(const std::string&)>& key_code) {
    const Hotkeys defaults = default_hotkeys();
    Hotkeys keys = defaults;
    std::istringstream words{std::string(text)};
    for (std::string word; words >> word;) {
        const auto colon = word.find(':');
        if (colon == std::string::npos) continue;
        const std::string name = word.substr(colon + 1);
        const int key = key_code(name);
        if (key <= 0 || key > 0xFF || std::find(fixed_keys.begin(), fixed_keys.end(), key) != fixed_keys.end()) continue;
        for (auto& k : keys) if (k.id == word.substr(0, colon)) k.key = key, k.name = name;
    }
    const auto shared = [&](std::size_t i) {
        return keys[i].key != defaults[i].key && std::count_if(keys.begin(), keys.end(), [&](const auto& k) { return k.key == keys[i].key; }) > 1;
    };
    for (std::size_t i = 0; i < keys.size();) // from the top again after each: an action put back can meet another's new key
        if (shared(i)) { keys[i] = defaults[i]; i = 0; } else ++i;
    return keys;
}

// The keys of this run (main.cpp sets them once, from the first config.ini it reads).
inline Hotkeys& hotkeys() { static Hotkeys keys = default_hotkeys(); return keys; }
inline int hotkey_key(Hotkey h) { return hotkeys()[static_cast<std::size_t>(h)].key; }
inline const std::string& hotkey_name(Hotkey h) { return hotkeys()[static_cast<std::size_t>(h)].name; }

} // namespace skate3::assets
