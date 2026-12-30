#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/DataStore.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/RoomNaming.hpp"

// Semantic character, weapon and animation bank ids (#203, #204, #205, plan
// D26). The ids follow from the extracted disc files alone, so every converter
// that names a model (shp-gltf, seq-gltf, wep-gltf, zud-json, esq-json,
// etm-png, the enemy import) agrees on them.
//
// Each OBJ\<NN>.SHP is model.character.<slug>, after the name of the first
// enemy template, in zone file path then template order, whose ZUD body is
// that model (matched by bytes, as the archetypes match it), as OBJ\01.SHP is
// model.character.guildenstern. Each OBJ\<NN>.WEP is model.weapon.<slug>,
// after the first workshop blade (BLADE.SYD, by item) or shield (SHIELD.SYD)
// that has it as its model, else the weapon name of the first template whose
// ZUD weapon is that model. Otherwise a unique match to a named weapon's
// geometry and rotations supplies a shape role, never a shared texture owner.
// Names read as the game's text (DecodeAssetName).
// Stock characters without a usable template name have reviewed actor roles.
// Unrecognized imports retain untitled-<nnn>, the hexadecimal stem in decimal.
// Repeated names take the next free -2, -3 suffix in path order. A model's
// texture image is image.<kind>.<slug>, and its files are
// models\<kind>s\<slug>.*.
//
// Each OBJ\*.SEQ bank is animation.<owner slug>.<role>, by the model that owns
// it and the slot that names it first (BATTLE.PRG's material tables, then the
// models in path order): a battle slot's weapon category
// (animation.ashley-riot.dagger), special-<n> for special slot n, for
// Ashley's material banks <category>-material (the table is indexed by the
// weapon category), and for model 2's material-model banks
// <category>-special-<n>. A role repeated within one owner takes -2, -3 in
// claim order.
//
// The ids the disc files suggest (model.obj.4f, model.obj.01.wep,
// animation.obj.4f_bt1) stay compatibility aliases in manifest.json.
//
// Each MAP\*.ZUD enemy bundle is archetype.<slug> (#200), after the name of
// the first enemy template, in zone file path then template order, that loads
// it, as MAP/Z009U00.ZUD is archetype.mandel. Otherwise a reviewed body
// and loadout supply the role before any untitled fallback. A repeated id takes
// the next free -2, -3 suffix in path order. Its files are
// models\archetypes\<slug>.*, and a body of its own is
// model.archetype.<slug> with the texture image.archetype.<slug>. The id the
// disc path suggests (archetype.map.z009u00) stays an alias.
namespace VS::Extract {

inline constexpr std::string_view kCharacterModelIdPrefix = "model.character.";
inline constexpr std::string_view kWeaponModelIdPrefix = "model.weapon.";
inline constexpr std::string_view kSequenceBankIdPrefix = "animation.";
inline constexpr std::string_view kArchetypeIdPrefix = "archetype.";

// The converter versions that wrote the ids the disc files suggest; earlier
// upgrade steps end at them, so UpgradeModelIds names their outputs.
inline constexpr std::uint32_t kLegacyShpModelVersion = 7;
inline constexpr std::uint32_t kLegacySeqAnimationVersion = 3;
inline constexpr std::uint32_t kLegacyWepModelVersion = 3;
// The seq-gltf version the semantic ids end at, which still numbers gimmick
// commands; UpgradeGimmickAuthoring names them next.
inline constexpr std::uint32_t kSemanticSeqAnimationVersion = 4;
// The wep-gltf version the semantic ids end at; UpgradeModelAuthoring moves
// its payloads on after them.
inline constexpr std::uint32_t kNamedWepModelVersion = 4;

// By SHP and WEP disc path.
// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
struct ModelIdentities {
  PathIdentities characters;
  PathIdentities weapons;
  std::map<std::string, std::string> previous_ids;
};

// One enemy template's names and the models its ZUD holds (disc paths; empty
// when its section is no extracted model).
struct TemplateModels {
  std::string name;
  std::string weapon_name;
  std::string body;
  std::string weapon;
};

// One workshop result that shows a WEP model: its item name and the model.
struct WorkshopModelName {
  std::string name;
  std::string weapon;  // OBJ/01.WEP
  std::uint32_t item{};
};

[[nodiscard]] std::expected<std::vector<WorkshopModelName>, std::string>
ReadWorkshopModels(const std::filesystem::path& root,
                   std::span<const Content::DataStore::Entry> entries);

// Names every model in `characters` and `weapons` (disc paths) from the
// templates (in zone and template order) and the workshop results (blades,
// then shields, each by legacy id).
[[nodiscard]] std::expected<ModelIdentities, std::string> NameModels(
    std::span<const std::string> characters,
    std::span<const std::string> weapons,
    std::span<const TemplateModels> templates,
    std::span<const WorkshopModelName> workshop);

// NameModels over the extracted files: every raw .SHP and .WEP, the enemy
// templates of every raw ZONE*.ZND whose ZUD reads and decodes, and
// BLADE.SYD and SHIELD.SYD with MENU/ITEMNAME.BIN's names when they are all
// extracted. A zone or ZUD that does not decode names nothing.
[[nodiscard]] std::expected<ModelIdentities, std::string> ReadModelIdentities(
    const std::filesystem::path& root,
    std::span<const Content::DataStore::Entry> entries);

// One enemy template's name and the ZUD it loads (disc path).
struct TemplateArchetype {
  std::string name;
  std::string zud;
};

// Names every ZUD in `zuds` (disc paths) from the templates (in zone and
// template order).
[[nodiscard]] std::expected<PathIdentities, std::string> NameArchetypes(
    std::span<const std::string> zuds,
    std::span<const TemplateArchetype> templates);

// NameArchetypes over the extracted files: every raw .ZUD and the enemy
// templates of every raw ZONE*.ZND that decodes.
[[nodiscard]] std::expected<PathIdentities, std::string>
ReadArchetypeIdentities(const std::filesystem::path& root,
                        std::span<const Content::DataStore::Entry> entries);

[[nodiscard]] std::expected<std::string, std::string> PreviousArchetypeId(
    std::string_view source, std::string_view id);

// The identity of `path`, or an error naming it.
[[nodiscard]] std::expected<const PathIdentity*, std::string> IdentityOf(
    const PathIdentities& identities, std::string_view path);

// The file stem a model with `id` converts to
// (model.character.guildenstern -> guildenstern,
// archetype.guildenstern -> guildenstern).
[[nodiscard]] std::string ModelFileStem(std::string_view id);
// Its texture image's id (model.character.guildenstern ->
// image.character.guildenstern).
[[nodiscard]] std::string ModelImageId(std::string_view id);
// animation.<owner's stem>.<role>.
[[nodiscard]] std::string SequenceBankId(std::string_view owner_id,
                                         std::string_view role);

// Legacy model, set and sheet renames keep their sources until the new files,
// edited references and manifest have committed together.
struct ModelFileMoves {
  const std::filesystem::path& root;
  const std::filesystem::path& staging;
  std::vector<std::string> previous{};

  // False when only `to` exists: resume an interrupted older upgrade.
  [[nodiscard]] std::expected<bool, std::string> MoveUpgradedFile(
      std::string_view from, std::string_view to);
  [[nodiscard]] std::expected<void, std::string> Publish(
      const Content::ConversionManifest& manifest,
      std::span<const OutputBytes> files) const;
};

struct ModelIdUpgradeReport {
  std::size_t renamed = 0;  // outputs given their semantic ids
  std::size_t written = 0;  // files moved or rewritten
};

// Gives the shp-gltf (version 7), seq-gltf (3), wep-gltf (3) and zud-json (8)
// outputs of a manifest their semantic ids: moves their files to the semantic
// stems (an archetype's from models\zud to models\archetypes), records each
// old id as an alias, and rewrites every old id, every alias id an earlier
// upgrade step wrote, and every moved file name in the JSON, glTF and CSV
// files under catalogs, models and textures. An archetype's header names its
// blade and shield by the item catalog's ids as it moves. Resumes after an
// interruption; does nothing once the versions are current.
[[nodiscard]] std::expected<ModelIdUpgradeReport, std::string> UpgradeModelIds(
    const std::filesystem::path& root);

[[nodiscard]] std::expected<std::size_t, std::string> UpgradeActorRoles(
    const std::filesystem::path& root);

}  // namespace VS::Extract
