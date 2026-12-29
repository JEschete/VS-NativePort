#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/DataStore.hpp"

// Converted character and weapon models the runtime loads in place of
// OBJ\<NN>.SHP and OBJ\<NN>.WEP (ASSET_PIPELINE.md §6.2-6.3, #203, #204), the
// OBJ\*.SEQ animation banks their glTF files hold (§6.2.1, #205), the
// OBJ\E*.ESQ shared animation sets (§6.2.1, #206), the OBJ\E*.ETM effect
// texture sheets (§6.2.1, #207) and the MAP\*.ZUD enemy archetypes (§6.2.5,
// #200).
// Loading never converts; a missing or mismatched output is an error naming
// the file. Cached character models compare captured output contents;
// decoding uses those same contents, not a second file read.
namespace VS::Content {

struct ShpModelDocument;
struct ShpSequenceBankDocument;
struct ActorArchetypeDocument;
struct ActorArchetypeDefinition;
struct ConvertedSource;
struct WepModelDocument;
struct AnimationSetDocument;
struct ImageDocument;

struct ActorTextureRegionDefinition {
  std::shared_ptr<const ShpModelDocument> model;
  // The current base-palette owner, including a model's texture lender.
  std::shared_ptr<const ShpModelDocument> texture;
  std::shared_ptr<const ImageDocument> image;
};

struct ActorTextureDefinition {
  std::string id;
  std::string source;
  std::string source_sha256;
  std::vector<ActorTextureRegionDefinition> regions;
};

// Stable-ID typed readers. Validate converter/source/dependency registration
// and current authored inputs; immutable results outlive the store and cache.
[[nodiscard]]
std::expected<std::shared_ptr<const ShpModelDocument>, std::string>
LoadCharacterModelDefinition(const DataStore& store, std::string_view id);

// Null for a model with its own texture; otherwise the validated lender.
[[nodiscard]]
std::expected<std::shared_ptr<const ShpModelDocument>, std::string>
LoadCharacterTextureDefinition(const DataStore& store,
                               const ShpModelDocument& model);

[[nodiscard]]
std::expected<std::shared_ptr<const ShpSequenceBankDocument>, std::string>
LoadCharacterAnimationDefinition(const DataStore& store, std::string_view id);

[[nodiscard]]
std::expected<std::shared_ptr<const AnimationSetDocument>, std::string>
LoadAnimationSetDefinition(const DataStore& store, std::string_view id);

// Gameplay and previews include proven playback aliases. Authoring and
// reconstruction use LoadAnimationSetDefinition's unmodified maps.
[[nodiscard]]
std::expected<std::shared_ptr<const AnimationSetDocument>, std::string>
LoadPlayableAnimationSet(const DataStore& store, std::string_view id);

// Region dimensions are native image properties. ETM's packed sheet layout
// is checked only by the explicit reconstruction reader.
[[nodiscard]]
std::expected<std::shared_ptr<const ActorTextureDefinition>, std::string>
LoadActorTextureDefinition(const DataStore& store, std::string_view id);

[[nodiscard]]
std::expected<std::shared_ptr<const WepModelDocument>, std::string>
LoadWeaponModelDefinition(const DataStore& store, std::string_view id);

// Only for original script selectors and imported records without a named
// appearance. Aliases must all point at the same file owner.
[[nodiscard]] std::expected<std::string, std::string> ImportedWeaponModelId(
    const ConversionManifest& manifest, int number);

// Resolve and validate all components before publishing the owned archetype.
[[nodiscard]]
std::expected<std::shared_ptr<const ActorArchetypeDefinition>, std::string>
LoadActorArchetypeDefinition(const DataStore& store, std::string_view id);

// Resolve each resource, including nested archetype references, once within
// one immutable read. A new scope rechecks current files and registration.
// Archetype headers name their items from `items`, the store's catalog unless
// a catalog read still loading supplies its own.
class ActorModelResourceScope final {
 public:
  explicit ActorModelResourceScope(const DataStore& store,
                                   const ItemCatalog* items = nullptr);

  [[nodiscard]]
  std::expected<std::shared_ptr<const ActorArchetypeDefinition>, std::string>
  Archetype(std::string_view id);
  // The definition `document`, an edit of archetype `id`'s JSON, resolves to,
  // checked as Archetype checks the file (provenance, body, header and parts)
  // but not kept in the scope, so an editor sees what a load would give.
  [[nodiscard]]
  std::expected<std::shared_ptr<const ActorArchetypeDefinition>, std::string>
  ResolveArchetype(
      std::string_view id,
      const std::shared_ptr<const ActorArchetypeDocument>& document);
  [[nodiscard]]
  std::expected<std::shared_ptr<const ShpModelDocument>, std::string> Character(
      std::string_view id);
  [[nodiscard]]
  std::expected<std::shared_ptr<const ShpSequenceBankDocument>, std::string>
  Animation(std::string_view id);
  [[nodiscard]]
  std::expected<std::shared_ptr<const WepModelDocument>, std::string> Weapon(
      std::string_view id);

 private:
  template <typename Definition>
  using Definitions =
      std::map<std::string, std::shared_ptr<const Definition>, std::less<>>;

  [[nodiscard]]
  std::expected<std::shared_ptr<const ActorArchetypeDefinition>, std::string>
  ResolveArchetypeAt(
      const ConvertedSource& source, std::string_view json,
      const std::shared_ptr<const ActorArchetypeDocument>& document);

  const DataStore& store_;
  const ItemCatalog* items_;
  Definitions<ActorArchetypeDefinition> archetypes_;
  Definitions<ShpModelDocument> characters_;
  Definitions<ShpSequenceBankDocument> animations_;
  Definitions<WepModelDocument> weapons_;
};

// What a read of a model file names: its first sector and its size rounded
// up to whole sectors, as the disc read requested it.
struct ConvertedModelRead {
  std::uint32_t lba = 0;
  std::uint64_t rounded_size = 0;
  // Source strides for explicit legacy reconstruction, not native validation
  // (SeqFile.hpp kSeqEventLengthsAt). Weapons have no event banks.
  std::span<const std::uint8_t> event_lengths;
};

// The SHP bytes rebuilt from the shp-gltf output of the file `read` names,
// checked against the manifest: the model's id, source path and hash.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
LoadConvertedModel(const DataStore& store, const ConvertedModelRead& read);

// The WEP bytes rebuilt from the wep-gltf output of the file `read` names,
// checked against the manifest as LoadConvertedModel checks a model.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
LoadConvertedWeapon(const DataStore& store, const ConvertedModelRead& read);

// The SEQ bytes rebuilt from the glTF of the model that owns the bank `read`
// names: its seq-gltf output names the owner's shp-gltf output, which must be
// current with the hash the bank output records.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
LoadConvertedSequence(const DataStore& store, const ConvertedModelRead& read);

// The ESQ bytes rebuilt from the esq-json output of the set `read` names (its
// one JSON file), checked against the manifest: the set's source path and
// hash.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
LoadConvertedAnimationSet(const DataStore& store,
                          const ConvertedModelRead& read);

// The ETM bytes rebuilt from the etm-png output of the sheet `read` names
// (its region images, EtmFile.hpp EtmSheetOfImages), checked against the
// manifest: each image's source path and hash, and that each region keeps the
// depth its model (loaded from its own conversion) draws its texture at.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
LoadConvertedActorTexture(const DataStore& store,
                          const ConvertedModelRead& read);

// The ZUD bytes rebuilt from the zud-json output of the enemy bundle `read`
// names (its archetype JSON, ActorArchetype.hpp, §6.2.5, #200), checked
// against the manifest: the archetype's source path and hash. Each part it
// names loads from that output as its own read would (LoadConvertedModel,
// LoadConvertedWeapon, LoadConvertedSequence), so an edit to a model reaches
// every archetype naming it; the id must name an output of the right
// converter. A body of the archetype's own loads from its glTF beside the
// JSON, which must name the same source.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
LoadConvertedArchetype(const DataStore& store, const ConvertedModelRead& read);

}  // namespace VS::Content
