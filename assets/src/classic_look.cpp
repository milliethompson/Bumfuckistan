// SPDX-License-Identifier: GPL-3.0-only
// ==== Classic Look ==== which game each part of the look is drawn from (classic_look.hpp).
#include "skate3/assets/classic_look.hpp"

namespace skate3::assets {

LookNow resolve_look(const ClassicLook& mod, HudGame map, HudGame hud_pick, bool has_skate1, bool has_skate2,
                     bool hud_active) {
    if (!mod.on) return {hud_pick, map, HudGame::skate3, false};
    const HudGame look = mod.look == LookPick::match_map ? map : static_cast<HudGame>(mod.look);
    // a row's game, Skate 3's where the player has not set that game's files up (each part by itself)
    const auto part = [&](LookPick pick) {
        const HudGame game = pick == LookPick::same_as_look ? look : pick == LookPick::off ? HudGame::skate3 : static_cast<HudGame>(pick);
        return (game == HudGame::skate1 && !has_skate1) || (game == HudGame::skate2 && !has_skate2) ? HudGame::skate3 : game;
    };
    LookNow now{part(mod.hud), part(mod.colours), part(mod.effects), mod.effects == LookPick::off, part(mod.camera)};
    // ==== HUD Style ==== while its mod runs its pick owns the HUD and Classic Look's hud row yields to it (user
    // 2026-12-28); the host falls back to Skate 3's when the picked game's files are not set up, as without the mod
    if (hud_active) now.hud = hud_pick;
    return now;
}

namespace {
struct State {
    ClassicLook mod;
    HudGame map = HudGame::skate3, hud_pick = HudGame::skate3;
    bool hud_active = false; // HUD Style's mod running
    LookNow now;
    std::uint64_t revision = 0;
};
State& state() { static State s; return s; }

void update() {
    auto& s = state();
    // the disc lookup only while the mod runs: off, nothing is looked up that the game would not look up without it
    const LookNow now = resolve_look(s.mod, s.map, s.hud_pick, s.mod.on && hud_game_available(HudGame::skate1),
                                     s.mod.on && hud_game_available(HudGame::skate2), s.hud_active);
    if (now != s.now) {
        s.now = now;
        ++s.revision;
    }
    set_hud_style(now.hud);
}
} // namespace

void set_classic_look(const ClassicLook& mod) { state().mod = mod; update(); }
void set_map_game(HudGame game) { state().map = game; update(); }
void set_hud_style_pick(HudGame game) { state().hud_pick = game; update(); }
void set_hud_style_active(bool on) { state().hud_active = on; update(); }
const ClassicLook& classic_look() { return state().mod; }
HudGame map_game() { return state().map; }
const LookNow& look_now() { return state().now; }
std::uint64_t look_revision() { return state().revision; }

} // namespace skate3::assets
