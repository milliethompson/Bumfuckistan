// SPDX-License-Identifier: GPL-3.0-only
// ==== Custom Music ==== the settings the mod and the game exchange (custom_music.hpp).
#include "skate3/modding/custom_music.hpp"

namespace skate3::modding {
namespace {
CustomMusicSettings g_settings;
}

const CustomMusicSettings& custom_music() { return g_settings; }
void set_custom_music(const CustomMusicSettings& s) { g_settings = s; }

} // namespace skate3::modding
