// SPDX-License-Identifier: GPL-3.0-only
#pragma once

// ==== Custom Music ==== (docs/MODDING.md "Custom Music"; viewer/src/custom_music.hpp): the player's own songs in the
// Music Player, from the music folder (--music-dir; the playtest's gamedata\music, a dev run's local\music).
// builtin_mods.cpp runs the mod and sets this (the flow mirrors windows_media.hpp's Media Controls); main.cpp reads
// it, scans the folder with viewer::audio::scan_custom_music and feeds the songs to the music system while the mod is
// on, and rescans when the mod's Rescan row increments `rescan`.

#include <cstddef>
#include <cstdint>
#include <string>

namespace skate3::modding {

struct CustomMusicSettings {
    bool on = false;            // the mod is running: main.cpp lists and plays the folder's songs
    std::string folder;         // the music folder, for the mod's page (main.cpp sets it from --music-dir)
    std::size_t song_count = 0; // the last scan's song count (main.cpp sets it; the mod's page shows it)
    std::uint32_t rescan = 0;   // the mod's Rescan row increments this; main.cpp rescans when it changes
};

const CustomMusicSettings& custom_music();
void set_custom_music(const CustomMusicSettings&);

} // namespace skate3::modding
