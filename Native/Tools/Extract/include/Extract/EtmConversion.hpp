#pragma once

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

#include "Extract/AnimationAuthoring.hpp"
#include "Extract/ShpModelConversion.hpp"
#include "Extract/WorkshopRecipeConversion.hpp"

// The etm-png converter (ASSET_PIPELINE.md §6.2.3, #207): each OBJ\E*.ETM
// effect texture sheet becomes one indexed PNG with an .image.json sidecar
// per model that draws from it, under textures\actors\<set>\<model>.png
// (Content/EtmFile.hpp), recorded in manifest.json.
//
// A sheet is named after the shared animation set the same BATTLE.PRG entry
// pairs it with (AnimationSetNaming.hpp): OBJ/E010.ETM, paired with
// animation-set.entrance-to-darkness, is actor-texture.entrance-to-darkness.
// Each region image is image.actor-texture.<set>.<model>, after the semantic
// id of the model that draws it (ModelNaming.hpp), as
// image.actor-texture.entrance-to-darkness.ashley-riot in
// textures\actors\entrance-to-darkness\ashley-riot.png. The id the disc file
// suggests (actor-texture.obj.e010) stays a compatibility alias.
//
// The game loads a sheet by the set number its model uses for the paired
// OBJ\E*.ESQ set (BATTLE.PRG's sheet and set file tables), and each set entry
// with a texture row gives that model number its region of the sheet, from
// that line to the next model's. A region converts at its model's texture
// depth: its own texture's, or 8 bits for a model that borrows a texture.
// Its PNG shows the palette of the model that owns the texture only for
// previewing; the game draws with the model's palette. The converter checks
// that every sheet is one the tables name with a set, and that its regions
// cover the sheet. The output records BATTLE.PRG, the set and the SHP files
// the depth and preview palettes come from as dependencies.
namespace VS::Extract {

// The id a sheet's disc file suggests, actor-texture.<directories>.<stem>,
// lowercase (OBJ/E001.ETM -> actor-texture.obj.e001): the sheet's id before
// semantic naming, now a compatibility alias in manifest.json.
[[nodiscard]] std::expected<std::string, std::string> LegacyActorTextureId(
    std::string_view disc_path);

// The id of the sheet paired with the set `set_id`
// (animation-set.entrance-to-darkness -> actor-texture.entrance-to-darkness).
[[nodiscard]] std::expected<std::string, std::string> ActorTextureId(
    std::string_view set_id);

[[nodiscard]] std::expected<std::string_view, std::string> SheetSetOf(
    const Content::ConversionOutput& output);

// The id of the region of sheet `texture_id` that the model `model_id` draws
// (actor-texture.entrance-to-darkness, model.character.ashley-riot ->
// image.actor-texture.entrance-to-darkness.ashley-riot).
[[nodiscard]] std::string ActorTextureRegionId(std::string_view texture_id,
                                               std::string_view model_id);

// Moves etm-png version 1 outputs to their semantic ids: renames each sheet's
// directory and region files, rewrites the region images' ids, keeps the id
// each disc file suggests as an alias and rewrites the request table's
// effect_texture ids. Edits are kept; a run interrupted after moving files
// resumes. At the current version it only renames request rows still naming
// aliases.
[[nodiscard]] std::expected<AnimationAuthoringReport, std::string>
UpgradeActorTextureIds(const std::filesystem::path& root);

// Converts every ETM files.tsv lists under `root`, then records them in
// root\manifest.json. Every region's image files must read back to the same
// image, and the regions must rebuild the exact sheet. An output whose
// source, dependencies and converter version are unchanged and whose files
// exist is kept as it is (so edits to it survive) unless `force`. Every
// sheet converts before anything is written.
[[nodiscard]] std::expected<ModelConversionReport, std::string>
ConvertDiscActorTextures(const std::filesystem::path& root, bool force);

// Imports catalogs/actors/animation-set-requests.csv (Content/
// AnimationSetRequests.hpp) from the same BATTLE.PRG tables: one row per
// entry naming a set, with the sheet the entry names. Needs the sets' and
// sheets' outputs, so it runs after both converters. An existing table is
// kept (authored edits survive) unless `force`; nothing is done without
// BATTLE.PRG and a set.
[[nodiscard]] std::expected<TableConversionReport, std::string>
ConvertDiscAnimationSetRequests(const std::filesystem::path& root, bool force);

}  // namespace VS::Extract
