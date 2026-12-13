#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>

#include "Content/ActorAssets.hpp"

namespace VS::Content {
struct SeqBank;

// Immutable resources the loaders share between instances: a record template
// with its native definition. No resource owns or borrows an actor record or
// a game-heap allocation.
class ActorModelResource final {
 public:
  ActorModelResource(
      ActorAssetRecord definition,
      std::shared_ptr<const ShpModelDocument> native_definition,
      std::shared_ptr<const ShpModelDocument> native_texture = {})
      : definition_(definition),
        native_definition_(std::move(native_definition)),
        native_texture_(native_texture ? std::move(native_texture)
                                       : native_definition_) {
    ClearInstanceFields();
  }

  [[nodiscard]] const std::shared_ptr<const ShpModelDocument>&
  NativeDefinition() const {
    return native_definition_;
  }
  [[nodiscard]] const std::shared_ptr<const ShpModelDocument>&
  NativeTextureDefinition() const {
    return native_texture_;
  }

  [[nodiscard]] const ActorAssetRecord& Definition() const {
    return definition_;
  }

 private:
  void ClearInstanceFields() {
    definition_.model = AssetAddress::kNone;
    definition_.owned_sequence = AssetAddress::kNone;
    definition_.common_sequence = AssetAddress::kNone;
    definition_.battle_sequence = AssetAddress::kNone;
    definition_.special_sequence = AssetAddress::kNone;
    definition_.native_shared_sequences.fill(nullptr);
    definition_.slot = 0;
    definition_.companion_slot = 0;
    definition_.companion = {};
  }

  ActorAssetRecord definition_;
  std::shared_ptr<const ShpModelDocument> native_definition_;
  std::shared_ptr<const ShpModelDocument> native_texture_;
};

class WeaponModelResource final {
 public:
  WeaponModelResource(WeaponAssetRecord definition,
                      std::shared_ptr<const WepModelDocument> native_definition)
      : definition_(definition),
        native_definition_(std::move(native_definition)) {
    definition_.geometry = AssetAddress::kNone;
    definition_.actor_id = 0;
    definition_.attachment_slot = 0;
    definition_.attachment_bone.reset();
  }

  [[nodiscard]] const std::shared_ptr<const WepModelDocument>&
  NativeDefinition() const {
    return native_definition_;
  }

  [[nodiscard]] const WeaponAssetRecord& Definition() const {
    return definition_;
  }

 private:
  WeaponAssetRecord definition_;
  std::shared_ptr<const WepModelDocument> native_definition_;
};

enum class ActorSequenceKind : std::uint8_t {
  kEmbedded,
  kCommon,
  kBattle,
  kSpecial
};
inline constexpr std::size_t kActorSequenceKindCount = 4;

struct ActorSequenceResources {
  std::uint8_t battle_model = 0;
  std::shared_ptr<const SeqBank> native_common{};
  std::shared_ptr<const SeqBank> native_battle{};
};

}  // namespace VS::Content
