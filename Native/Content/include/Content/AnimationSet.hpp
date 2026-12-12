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
// model written as JSON: one object per entry, in the order the game searches
// them, with
//   selector     the model number or model kind the entry is for
//   source_texture_row  the imported row for offline reconstruction, or null
//   texture_region      a native region's model ID and image-local origin_y,
//                       or null to bind no texture
//   bones, bank  the entry's animation bank, as vs.actor-animation writes it
//                (ActorAnimation.hpp)
// The reader checks each value's type and range and names the member at
// fault, and refuses a selector an earlier entry already has (the game would
// never reach the later one). Unavailable source mappings are explicit
// provenance, not native clip references. Native banks use ValidateSeqBank;
// offline reconstruction uses EncodeEsqFile.
namespace VS::Content {

inline constexpr std::string_view kAnimationSetSchema = "vs.animation-set";
inline constexpr std::uint32_t kAnimationSetSchemaVersion = 6;
// The esq-json converter writes each OBJ\E*.ESQ as <directory>/<STEM>.json.
inline constexpr std::string_view kEsqAnimationSetConverterName = "esq-json";
inline constexpr std::uint32_t kEsqAnimationSetConverterVersion = 6;
inline constexpr auto kAnimationSetDirectory = "models/animation-sets";

struct AnimationSetTextureBinding {
  std::string model_id;
  std::uint32_t origin_y = 0;

  bool operator==(const AnimationSetTextureBinding&) const = default;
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
  // Exact-model selectors bind textures independently of animation-kind
  // selection. The model ID selects a region, not the actor's geometry/lender.
  std::map<std::uint16_t, AnimationSetTextureBinding> texture_bindings{};
  std::map<std::uint16_t, AnimationSkeleton> skeletons{};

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

// Strict version-5 input for the source-verified authoring upgrade only.
// Its missing skeleton contracts prevent native publication.
[[nodiscard]] std::expected<AnimationSetDocument, std::string>
AnimationSetUpgradeSourceOf(const JsonDocument& json, std::string_view where);

[[nodiscard]] std::expected<void, std::string> ValidateAnimationSetDefinition(
    const AnimationSetDocument& document);

}  // namespace VS::Content
