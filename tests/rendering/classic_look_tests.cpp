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

    // mod off, the effects switch off: HUD Style's pick, the map's own colours, the game's own bloom, whatever the rows say
    for (const G map : games)
        for (const G pick : games)
            CHECK((resolve_look({false, P::skate1, P::skate2, P::skate1, P::off}, map, pick, true, true, false, false) == LookNow{pick, map, G::skate3, false}));

    // Match Map (the defaults) follows the map, not HUD Style
    for (const G map : games) CHECK((resolve_look({.on = true}, map, G::skate2, true, true, false, true) == LookNow{map, map, map, false, map}));

    // each row's own pick over Look
    CHECK((resolve_look({true, P::skate2, P::skate1, P::same_as_look, P::skate3}, G::skate3, G::skate3, true, true, false, true) ==
           LookNow{G::skate1, G::skate2, G::skate3, false, G::skate2}));
    CHECK((resolve_look({true, P::match_map, P::same_as_look, P::skate3, P::skate2}, G::skate1, G::skate3, true, true, false, true) ==
           LookNow{G::skate1, G::skate3, G::skate2, false, G::skate1}));
    // effects off (the row, the switch on)
    CHECK((resolve_look({true, P::skate1, P::same_as_look, P::same_as_look, P::off}, G::skate1, G::skate3, true, true, false, true) ==
           LookNow{G::skate1, G::skate1, G::skate3, true, G::skate1}));
    // Look = Skate 1 on a Skate 3 map
    CHECK((resolve_look({true, P::skate1}, G::skate3, G::skate3, true, true, false, true) == LookNow{G::skate1, G::skate1, G::skate1, false, G::skate1}));
    // the camera's own pick, and Skate 3's without the disc
    CHECK((resolve_look({.on = true, .look = P::skate1, .camera = P::skate2}, G::skate1, G::skate3, true, true, false, true).camera == G::skate2));
    CHECK((resolve_look({.on = true, .look = P::skate1, .camera = P::skate2}, G::skate1, G::skate3, true, false, false, true).camera == G::skate3));
    // a missing disc falls back, part by part
    CHECK((resolve_look({true, P::skate1, P::skate2}, G::skate3, G::skate3, false, true, false, true) == LookNow{G::skate2, G::skate3, G::skate3, false, G::skate3}));
    CHECK((resolve_look({true, P::match_map, P::same_as_look, P::skate1}, G::skate2, G::skate3, true, false, false, true) ==
           LookNow{G::skate3, G::skate1, G::skate3, false, G::skate3}));

    // Video Settings > Classic Effects: without the mod each map has its own game's effects and nothing else changes; off, no row brings one
    for (const G map : games) CHECK((resolve_look({}, map, G::skate2, true, true, false, true) == LookNow{G::skate2, map, map, false}));
    CHECK((resolve_look({}, G::skate1, G::skate3, false, true, false, true).effects == G::skate3)); // no disc
    for (const P pick : {P::same_as_look, P::skate1, P::skate2, P::skate3, P::off})
        CHECK((resolve_look({.on = true, .look = P::skate1, .effects = pick}, G::skate2, G::skate3, true, true, false, false) ==
               LookNow{G::skate1, G::skate1, G::skate3, false, G::skate1}));

    // the setters publish the HUD; look_revision moves only when the result changes (nothing here depends on the discs)
    const auto start = look_revision();
    set_map_game(G::skate3);
    set_hud_style_pick(G::skate3);
    set_classic_look({});
    CHECK(look_revision() == start);
    set_hud_style_pick(G::skate2);
    CHECK(look_revision() == start + 1 && look_now().hud == G::skate2 && hud_style_request().game == G::skate2);
    set_classic_look({true, P::skate3});
    CHECK(look_revision() == start + 2 && hud_style_request().game == G::skate3);
    set_hud_style_pick(G::skate1); // HUD Style's row or stop() while Classic Look is on
    set_map_game(G::skate2);       // Look = Skate 3: the map changes nothing
    CHECK(look_revision() == start + 2 && hud_style_request().game == G::skate3 && map_game() == G::skate2);
    set_classic_look({}); // off again: HUD Style's own pick comes back, the map's colours
    CHECK(look_revision() == start + 3 && hud_style_request().game == G::skate1 && look_now().colours == G::skate2);

    // ==== HUD Style owns the HUD while its mod runs (user 2026-12-28) ====
    // resolver: Classic Look on with its hud row Skate 1, HUD Style's pick Skate 2, active -> Skate 2's HUD,
    // every other part still Classic Look's
    CHECK((resolve_look({true, P::skate1, P::skate1, P::same_as_look, P::same_as_look}, G::skate3, G::skate2, true, true, true, true) ==
           LookNow{G::skate2, G::skate1, G::skate1, false, G::skate1}));
    // inactive: Classic Look's hud row decides, as before
    CHECK((resolve_look({true, P::skate1, P::skate1, P::same_as_look, P::same_as_look}, G::skate3, G::skate2, true, true, false, true) ==
           LookNow{G::skate1, G::skate1, G::skate1, false, G::skate1}));
    // setters: active flips the published HUD and back, and only then
    const auto before_active = look_revision();
    set_classic_look({true, P::skate3}); // on, Look = Skate 3: its hud row gives Skate 3
    set_hud_style_pick(G::skate1);
    CHECK(hud_style_request().game == G::skate3); // Classic Look's row still owns it while HUD Style is inactive
    set_hud_style_active(true);
    CHECK(look_revision() == before_active + 2 && hud_style_request().game == G::skate1 && look_now().hud == G::skate1);
    set_hud_style_active(false);
    CHECK(look_revision() == before_active + 3 && hud_style_request().game == G::skate3);
    set_classic_look({});

    if (!failures) std::printf("classic_look: all checks passed\n");
    return failures ? 1 : 0;
}
