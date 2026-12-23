#pragma once
// ==== Free Play characters ==== full characters (assets/full_character.hpp: a cosmetics pack's "character": true entry, a whole
// skater in one .glb, Edit Skater > Body Mods > Characters) in the Free Play picker's Custom Skaters category (user 2026-12-22).
// Built at run time from the pack's own glb and cached to private/cas/full_characters/<id>.s3skater like the Skate 1 / Skate 2
// marquee skaters are, so the free play model pipeline (freeplay_row_model -> marquee_character -> the scene's load) needs no new
// path. The bundle carries the skin's rest/driven set (the S3RST01 chunk, skater_model.hpp), which is what the renderer's
// retarget_full_character_poses reads (debug_viewer.cpp guards on !skin->rest.empty()), so the character animates on its own
// skeleton exactly as Edit Skater wears it. The board stays the stock one (character_board() falls through for this folder).
#include "skate3/assets/cas_parts.hpp"
#include "skate3/assets/full_character.hpp"
#include "skate3/assets/skater_model.hpp"
#include "skate3/io/long_path.hpp"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>

namespace skate3::viewer::host {

// Builds one installed full character to his cached .s3skater bundle. `reference` provides the game's default skater of the
// character's gender (cas_live_skater().full_character_skeleton(female) when the CAS system is up, else the default skater model
// on disk; the picker's worker can run before CAS opens): build_full_character retargets the character's driven joints from it.
// Returns the bundle path, or nullopt (logged) when the character is not installed, no reference is readable, or the glb fails.
inline std::optional<std::filesystem::path> full_character_skater_cached(
    std::uint64_t id,
    const std::function<std::shared_ptr<const assets::SkaterModel>(bool female)>& reference,
    const std::filesystem::path& dir = "private/cas/full_characters") {

    const auto c = assets::full_character(id);
    if (!c) { std::cout << "FULL_CHARACTER 0x" << std::hex << id << std::dec << " is not installed\n"; return std::nullopt; }
    char hex[17];
    std::snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(id));
    std::error_code ec;
    const auto model = dir / (std::string(hex) + ".s3skater");
    const auto base = (dir / hex).string();

    std::shared_ptr<const assets::SkaterModel> ref;
    try {
        ref = reference(c->female);
    } catch (const std::exception& e) {
        std::cout << "FULL_CHARACTER " << c->name << ": no reference skeleton: " << e.what() << '\n';
        return std::nullopt;
    }
    if (!ref) { std::cout << "FULL_CHARACTER " << c->name << ": no reference skeleton\n"; return std::nullopt; }

    // The cache key: the character's glb (path, size, mtime), its gender (the reference skeleton it builds on) and its foot / hand
    // IK flag (the pack's "ik"). Both sources of the reference are the game's own default skater of that gender (the disk model is
    // built from the same default recipe), so unlike the Skate 1 rebind no source flag is needed.
    std::ostringstream key;
    key << "full_character_skater 2\n"
        << hex << '\n'
        << (c->female ? "female\n" : "male\n")
        << (c->ik ? "ik\n" : "noik\n")
        << c->mesh.string() << '\n'
        << skate3::io::file_size(c->mesh, ec) << '\n'
        << skate3::io::last_write_time(c->mesh, ec).time_since_epoch().count() << '\n';

    {
        skate3::io::ifstream in(base + ".key", std::ios::binary);
        std::stringstream had;
        had << in.rdbuf();
        if (in && had.str() == key.str() && skate3::io::exists(model, ec) && skate3::io::exists(base + ".materials.s3matx", ec))
            return model;
    }

    try {
        const auto began = std::chrono::steady_clock::now();
        const auto glb = assets::read_full_character_glb(c->mesh);
        auto built = assets::build_full_character(glb, *ref, c->name, c->ik);
        skate3::io::create_directories(dir, ec);
        assets::save_skater_model(built.model, model);
        // The build's maps are the host PBR maps (kinds 11-15), so they go in the .materials sidecar the load reads as the host
        // maps (skater_material_maps); the .native sidecar stays empty, as the Skate 1 marquee builder's .materials does.
        assets::save_material_maps(built.maps, base + ".materials.s3matx");
        assets::save_material_maps({}, base + ".native.s3matx");
        skate3::io::ofstream(base + ".key", std::ios::binary) << key.str();

        std::cout << "FULL_CHARACTER " << c->name << " built: " << built.model.vertices.size() << " vertices, "
                  << (built.model.skin ? built.model.skin->joint_names.size() : 0) << " joints, " << built.maps.size() << " maps, "
                  << built.driven << " driven / " << built.extra << " extra / " << built.moved << " moved joints in "
                  << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count() << " ms\n";
        return model;
    } catch (const std::exception& e) {
        std::cout << "FULL_CHARACTER " << c->name << " not built: " << e.what() << '\n';
        return std::nullopt;
    }
}

} // namespace skate3::viewer::host
