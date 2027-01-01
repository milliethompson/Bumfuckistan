// SPDX-License-Identifier: GPL-3.0-only
// ==== Classic Look ==== the resolver (assets/classic_look.hpp). Needs no game data.
#include "skate3/assets/classic_look.hpp"
#include <cstdio>

using namespace skate3::assets;

static int failures = 0;
#define CHECK(x) ((x) ? void() : (void)(++failures, std::printf("FAIL line %d: %s\n", __LINE__, #x)))

int main() {
    using G = HudGame;
    using P = LookPick;
    const G games[] = {G::skate1, G::skate2, G::skate3};

    // mod off: Skate 3's HUD, the map's own colours, the game's own bloom, whatever the rows say
    for (const G map : games)
        CHECK((resolve_look({false, P::skate1, P::skate2, P::skate1, P::off}, map, true, true) == LookNow{G::skate3, map, G::skate3, false}));

    // Match Map (the defaults) follows the map
    for (const G map : games) CHECK((resolve_look({.on = true}, map, true, true) == LookNow{map, map, map, false, map}));
    // the HUD row alone (HUD Style's old job, now Classic Look's own row): Look = Skate 3, only the HUD picked
    for (const G map : games) {
        auto was = resolve_look({}, map, true, true);
        was.colours = G::skate3; was.hud = G::skate2;
        CHECK((resolve_look({.on = true, .look = P::skate3, .hud = P::skate2}, map, true, true) == was));
    }

    // each row's own pick over Look
    CHECK((resolve_look({true, P::skate2, P::skate1, P::same_as_look, P::skate3}, G::skate3, true, true) ==
           LookNow{G::skate1, G::skate2, G::skate3, false, G::skate2}));
    CHECK((resolve_look({true, P::match_map, P::same_as_look, P::skate3, P::skate2}, G::skate1, true, true) ==
           LookNow{G::skate1, G::skate3, G::skate2, false, G::skate1}));
    // effects off
    CHECK((resolve_look({true, P::skate1, P::same_as_look, P::same_as_look, P::off}, G::skate1, true, true) ==
           LookNow{G::skate1, G::skate1, G::skate3, true, G::skate1}));
    // Look = Skate 1 on a Skate 3 map
    CHECK((resolve_look({true, P::skate1}, G::skate3, true, true) == LookNow{G::skate1, G::skate1, G::skate1, false, G::skate1}));
    // the camera's own pick, and Skate 3's without the disc
    CHECK((resolve_look({.on = true, .look = P::skate1, .camera = P::skate2}, G::skate1, true, true).camera == G::skate2));
    CHECK((resolve_look({.on = true, .look = P::skate1, .camera = P::skate2}, G::skate1, true, false).camera == G::skate3));
    // a missing disc falls back, part by part
    CHECK((resolve_look({true, P::skate1, P::skate2}, G::skate3, false, true) == LookNow{G::skate2, G::skate3, G::skate3, false, G::skate3}));
    CHECK((resolve_look({true, P::match_map, P::same_as_look, P::skate1}, G::skate2, true, false) ==
           LookNow{G::skate3, G::skate1, G::skate3, false, G::skate3}));

    // the effects row is the mod's own row (no separate switch): mod off, the game's own bloom; on, the row picks
    for (const G map : games) CHECK((resolve_look({}, map, true, true) == LookNow{G::skate3, map, G::skate3, false}));
    CHECK((resolve_look({.on = true, .look = P::skate1, .effects = P::same_as_look}, G::skate2, true, true).effects == G::skate1));
    CHECK((resolve_look({.on = true, .look = P::skate1, .effects = P::skate2}, G::skate2, true, true).effects == G::skate2));
    CHECK((resolve_look({.on = true, .look = P::skate1, .effects = P::off}, G::skate2, true, true).effects_off));

    // the setters publish the HUD; look_revision moves only when the result changes (nothing here depends on the discs)
    const auto start = look_revision();
    set_map_game(G::skate3);
    set_classic_look({});
    CHECK(look_revision() == start);
    set_classic_look({true, P::skate3});
    set_map_game(G::skate2); // Look = Skate 3: the map changes nothing
    CHECK(look_revision() == start && hud_style_request().game == G::skate3 && map_game() == G::skate2);
    set_classic_look({}); // off: the map's colours
    CHECK(look_revision() == start + 1 && hud_style_request().game == G::skate3 && look_now().colours == G::skate2);

    if (!failures) std::printf("classic_look: all checks passed\n");
    return failures ? 1 : 0;
}
