#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>

#include "Content/CatalogTable.hpp"
#include "Content/GameplayDomains.hpp"
#include "Content/JsonText.hpp"
#include "Content/SeqFile.hpp"
#include "Content/ZudFile.hpp"

// The actor-archetype form of a MAP\*.ZUD enemy bundle (ASSET_PIPELINE.md
// §6.2.5, #200), in schema vs.actor-archetype
// (Native/Content/schemas/actor-archetype.schema.json). It names the parts
// ZudFile.hpp holds instead of copying them:
//   header       the identity bytes under their meanings: model, the blade
//                and shield by item id (blade.rapier, shield.buckler), weapon
//                category and materials by name, and the movement class as
//                kEnemyMovementFlags names
//   body         {"model": id}, a converted character model, or
//                {"file": "<slug>.gltf"}, a model of its own beside the JSON
//   weapon,      null or {"model": id}, a converted weapon
//   shield
//   common_animation, battle_animation
//                null, {"animation": id}, a converted bank, or
//                {"bones": n, "bank": ...}, a bank of its own as
//                vs.actor-animation writes it (ActorAnimation.hpp)
// An id is a conversion output id (e.g. model.character.ashley-riot,
// model.weapon.battle-knife, animation.ashley-riot.dagger), so an edit to that
// output reaches every archetype that names it. The reader checks each value's
// type and range and names the member at fault; the loader checks that each id
// names an output of the right kind.
namespace VS::Content {

inline constexpr std::string_view kActorArchetypeSchema = "vs.actor-archetype";
inline constexpr std::uint32_t kActorArchetypeSchemaVersion = 6;
// The zud-json converter writes each MAP\*.ZUD archetype.<slug> as
// <directory>/<slug>.json, and a body no converted model matches as
// <directory>/<slug>.gltf, model model.archetype.<slug>.
inline constexpr std::string_view kZudArchetypeConverterName = "zud-json";
inline constexpr std::uint32_t kZudArchetypeConverterVersion = 10;
inline constexpr auto kArchetypeDirectory = "models/archetypes";

// The equipped weapon category of an archetype without a blade
// (func_80077240's i = 0xA); 1-9 are the blade's kBladeCategories.
inline constexpr std::uint8_t kBareHandsWeaponCategory = 10;
// A shield's header byte is its item's legacy id minus this; 0 is no shield.
inline constexpr std::uint32_t kArchetypeShieldItemOffset = 31;

// The header's weapon categories: the blade categories, then bare hands as
// the learning catalog names it. 0 never occurs; loadSeq would read it as the
// common sequence.
inline constexpr auto kArchetypeWeaponCategories = [] {
  std::array<EnumValue, kBareHandsWeaponCategory> values{};
  for (std::size_t index = 1; index < kBladeCategories.size(); ++index) {
    values.at(index - 1) = kBladeCategories.at(index);
  }
  values.back() = {.code = kBareHandsWeaponCategory, .name = "bare-hands"};
  return values;
}();

class ItemCatalog;

// Original ZUD import/export identity bytes; the file's eighth byte is zero.
struct ArchetypeHeader {
  // The SHP's model id: its sharing key and, for a converted body, the
  // OBJ/<hex>.SHP number.
  std::uint8_t model_id = 0;
  std::uint8_t blade_item_id = 0;  // 0 for none
  // The battle SEQ sharing key: 1-9 the blade's category, else
  // kBareHandsWeaponCategory (the <shape>_BT<n> suffix, A for 10).
  std::uint8_t weapon_category = 0;
  std::uint8_t weapon_material = 0;  // kMaterials
  // The shield's item id minus kArchetypeShieldItemOffset; 0 for none.
  std::uint8_t shield = 0;
  std::uint8_t shield_material = 0;  // kMaterials
  // The shape's PlaceActorInRoom movement class (ActorPlacement.hpp); the
  // decomp's defaultMaterial.
  std::uint8_t movement_class = 0;

  bool operator==(const ArchetypeHeader&) const = default;
};

// The header a ZUD's identity bytes give, ignoring the pad byte, and the
// identity bytes a header gives back, with a zero pad.
[[nodiscard]] ArchetypeHeader ArchetypeHeaderOf(
    const std::array<std::uint8_t, kZudIdentityBytes>& identity) noexcept;
[[nodiscard]] std::array<std::uint8_t, kZudIdentityBytes> ZudIdentityOf(
    const ArchetypeHeader& header) noexcept;

// The header as an archetype document holds it: the blade and shield by item
// id (Content/ItemCatalog.hpp), nothing for none, so an edit names the item
// instead of its number.
struct ArchetypeHeaderDocument {
  std::uint8_t model_id = 0;
  std::optional<std::string> blade;  // blade.rapier
  std::uint8_t weapon_category = 0;
  std::uint8_t weapon_material = 0;
  std::optional<std::string> shield;  // shield.buckler
  std::uint8_t shield_material = 0;
  std::uint8_t movement_class = 0;  // kEnemyMovementFlags bits

  bool operator==(const ArchetypeHeaderDocument&) const = default;
};

// A live header needs item identities of the right kind, not legacy numbers.
[[nodiscard]] std::expected<void, std::string> CheckArchetypeItems(
    const ArchetypeHeaderDocument& header, const ItemCatalog* items);
// Only an original-format export requires each item to have a header byte.
[[nodiscard]] std::expected<ArchetypeHeader, std::string>
ResolveArchetypeHeader(const ArchetypeHeaderDocument& header,
                       const ItemCatalog* items);
// The document form of `header`: each item byte must number a blade or shield
// definition of `items`.
[[nodiscard]] std::expected<ArchetypeHeaderDocument, std::string>
NameArchetypeHeader(const ArchetypeHeader& header, const ItemCatalog* items);
// The header member ActorArchetypeJson writes.
[[nodiscard]] JsonDocument ArchetypeHeaderJson(
    const ArchetypeHeaderDocument& header);

// A part that is another conversion output, named by its id.
struct ArchetypeReference {
  std::string id;

  bool operator==(const ArchetypeReference&) const = default;
};

// A body model of the archetype's own: a glTF file name in its directory.
struct ArchetypeOwnModel {
  std::string file;  // e.g. nothing.gltf

  bool operator==(const ArchetypeOwnModel&) const = default;
};

using ArchetypeBody = std::variant<ArchetypeReference, ArchetypeOwnModel>;
// No bank, a converted bank, or a bank of the archetype's own.
using ArchetypeAnimation =  // NOLINTNEXTLINE(whitespace/indent_namespace)
    std::variant<std::monostate, ArchetypeReference, SeqFile>;

// One archetype and where it came from.
struct ActorArchetypeDocument {
  std::string source;  // the disc path, e.g. MAP/Z001U00.ZUD
  std::string source_sha256;
  ArchetypeHeaderDocument header;
  ArchetypeBody body;
  std::optional<ArchetypeReference> weapon;
  std::optional<ArchetypeReference> shield;
  ArchetypeAnimation common_animation;
  ArchetypeAnimation battle_animation;

  bool operator==(const ActorArchetypeDocument&) const = default;
};

struct ShpModelDocument;
struct WepModelDocument;

// Declared resources, not playback bindings: an imported battle bank can be
// incompatible with the body and deliberately ignored by the actor binder.
struct ActorArchetypeDefinition {
  std::string id;
  std::string source;
  std::string source_sha256;
  ArchetypeHeaderDocument header;
  std::shared_ptr<const ShpModelDocument> body;
  std::shared_ptr<const WepModelDocument> weapon;
  std::shared_ptr<const WepModelDocument> shield;
  std::shared_ptr<const SeqFile> common_animation;
  std::shared_ptr<const SeqFile> battle_animation;
  // Declared names, not resolved file-owner IDs; empty for inline/absent parts.
  std::optional<std::string> body_model_id;
  std::optional<std::string> weapon_model_id;
  std::optional<std::string> shield_model_id;
  std::optional<std::string> common_animation_id;
  std::optional<std::string> battle_animation_id;
};

// Special-action replacement banks use the body's index-based track layout.
// This is separate from retaining an imported, inactive battle bank.
[[nodiscard]] std::expected<void, std::string> ValidateActorAnimationBinding(
    const ActorArchetypeDefinition& archetype, const SeqFile& animation);

[[nodiscard]] JsonDocument ActorArchetypeJson(
    const ActorArchetypeDocument& document);
// The archetype `json` holds; errors name the member at fault under `where`.
[[nodiscard]] std::expected<ActorArchetypeDocument, std::string>
ActorArchetypeOf(const JsonDocument& json, std::string_view where);

// The stem of an own model's file name ("nothing" for "nothing.gltf"), or
// nothing when it is not a plain .gltf name in the archetype's directory.
[[nodiscard]] std::optional<std::string_view> ArchetypeModelStem(
    std::string_view file) noexcept;

}  // namespace VS::Content
