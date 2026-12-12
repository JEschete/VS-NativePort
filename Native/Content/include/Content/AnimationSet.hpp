#pragma once

#include <cstdint>
#include <expected>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/EsqFile.hpp"
#include "Content/JsonText.hpp"

// The animation-set form of an ESQ shared animation set (ASSET_PIPELINE.md
// §6.2.2, #206), in schema vs.animation-set
// (Native/Content/schemas/animation-set.schema.json). It is EsqFile.hpp's
// model written as JSON: one object per entry, with
//   source_selector     the imported selector, kept for offline
//                       reconstruction; not a runtime identity
//   actor_models        the actor models the entry animates: each model's
//                       registration and the numeric model identity live
//                       actors carry, with that model's texture region (a
//                       native region's model ID and image-local origin_y)
//                       or null to bind no texture
//   source_texture_row  the imported row for offline reconstruction, or null
//   bones, skeleton, bank  the entry's animation bank, as vs.actor-animation
//                       writes it (ActorAnimation.hpp), and the joint
//                       hierarchy it needs
// An actor binds the entry that lists its model; a model may be listed once
// per set, so there is no search order or model-kind table. The reader checks
// each value's type and range and names the member at fault. Unavailable
// source mappings are explicit provenance, not native clip references. Native
// banks use ValidateSeqBank; offline reconstruction uses EncodeEsqFile.
namespace VS::Content {

inline constexpr std::string_view kAnimationSetSchema = "vs.animation-set";
inline constexpr std::uint32_t kAnimationSetSchemaVersion = 7;
// The esq-json converter writes each OBJ\E*.ESQ as <directory>/<slug>.json
// under its semantic id animation-set.<slug> (Extract/AnimationSetNaming.hpp);
// version 8 named the sets.
inline constexpr std::string_view kEsqAnimationSetConverterName = "esq-json";
inline constexpr std::uint32_t kEsqAnimationSetConverterVersion = 8;
inline constexpr auto kAnimationSetDirectory = "models/animation-sets";

struct AnimationSetTextureBinding {
  std::string model_id;
  std::uint32_t origin_y = 0;

  bool operator==(const AnimationSetTextureBinding&) const = default;
};

// An actor model an entry animates: the model's registration (model.obj.3b)
// and the numeric model identity live actors still carry
// (ActorAssetRecord::model_id), an explicit compatibility mapping.
struct AnimationSetActorModel {
  std::string model_id;
  std::uint16_t legacy_model_id = 0;

  bool operator==(const AnimationSetActorModel&) const = default;
};

struct ShpBone;
using AnimationSkeleton = std::vector<std::optional<std::uint16_t>>;

[[nodiscard]] AnimationSkeleton AnimationSkeletonOf(
    std::span<const ShpBone> bones);

// One animation set and where it came from.
// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
struct AnimationSetDocument {
  std::string source;  // the disc path, e.g. OBJ/E001.ESQ
  std::string source_sha256;
  EsqFile file;
  // By the legacy model identity of the actor model that uses it (in version
  // 5 and 6 upgrade sources, the selector of an exact-model entry, which the
  // game matched against that identity). The model ID selects a region, not
  // the actor's geometry/lender.
  std::map<std::uint16_t, AnimationSetTextureBinding> texture_bindings{};
  // By each entry's source selector, which is unique within a set.
  std::map<std::uint16_t, AnimationSkeleton> skeletons{};
  std::map<std::uint16_t, std::vector<AnimationSetActorModel>> actor_models{};

  bool operator==(const AnimationSetDocument&) const = default;
};

struct ActorTextureDefinition;
struct ImageDocument;

struct AnimationSetTextureSource {
  std::shared_ptr<const ImageDocument> image;
  std::uint32_t origin_y = 0;
};

struct AnimationSetTextures {
  std::shared_ptr<const AnimationSetDocument> animation_set;
  std::shared_ptr<const ActorTextureDefinition> texture;
  // By the legacy model identity of the actor model that uses each region.
  std::map<std::uint16_t, AnimationSetTextureSource> bindings;
};

[[nodiscard]]
std::expected<std::shared_ptr<const AnimationSetTextures>, std::string>
ResolveAnimationSetTextures(
    std::shared_ptr<const AnimationSetDocument> animation_set,
    std::shared_ptr<const ActorTextureDefinition> texture);

[[nodiscard]] JsonDocument AnimationSetJson(
    const AnimationSetDocument& document);
// The set `json` holds; errors name the member at fault under `where`.
[[nodiscard]] std::expected<AnimationSetDocument, std::string> AnimationSetOf(
    const JsonDocument& json, std::string_view where);

// Strict version-5 or version-6 input for the source-verified authoring
// upgrade only. Version 5 has no skeleton contracts, and neither version has
// actor model bindings, so both prevent native publication.
[[nodiscard]] std::expected<AnimationSetDocument, std::string>
AnimationSetUpgradeSourceOf(const JsonDocument& json, std::string_view where);

// The entry that lists actor model `legacy_model_id`, or null.
[[nodiscard]] const EsqEntry* FindAnimationSetEntry(
    const AnimationSetDocument& document, std::uint16_t legacy_model_id);

[[nodiscard]] std::expected<void, std::string> ValidateAnimationSetDefinition(
    const AnimationSetDocument& document);

}  // namespace VS::Content
