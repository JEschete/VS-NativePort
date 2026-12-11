#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "Content/ActorAssets.hpp"

namespace VS::Content {
struct SeqBank;

// Immutable compiled resources consumed by the existing renderer and
// playback adapters. Their format retirement remains EC-04-T-SHP/WEP/SEQ;
// no resource owns or borrows an actor record or a game-heap allocation.
class ActorSequenceResource final {
 public:
  ActorSequenceResource(std::span<const std::byte> bytes,
                        std::uint8_t animation_count)
      : bytes_(bytes.begin(), bytes.end()), animation_count_(animation_count) {}

  [[nodiscard]] std::span<const std::byte> Bytes() const { return bytes_; }
  [[nodiscard]] std::uint8_t AnimationCount() const { return animation_count_; }

 private:
  std::vector<std::byte> bytes_;
  std::uint8_t animation_count_ = 0;
};

class ActorModelResource final {
 public:
  ActorModelResource(
      ActorAssetRecord definition, std::span<const std::byte> geometry,
      std::span<const std::byte, kActorTextureLayoutBytes> layout,
      std::shared_ptr<const ActorSequenceResource> embedded_sequence)
      : definition_(definition),
        geometry_(geometry.begin(), geometry.end()),
        embedded_sequence_(std::move(embedded_sequence)) {
    ClearInstanceFields();
    for (std::size_t i = 0; i < layout_.size(); ++i) layout_[i] = layout[i];
  }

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
  [[nodiscard]] std::span<const std::byte> Geometry() const {
    return geometry_;
  }
  [[nodiscard]] std::span<const std::byte> Layout() const { return layout_; }
  [[nodiscard]] const std::shared_ptr<const ActorSequenceResource>&
  EmbeddedSequence() const {
    return embedded_sequence_;
  }

 private:
  void ClearInstanceFields() {
    definition_.model = AssetAddress::kNone;
    definition_.owned_sequence = AssetAddress::kNone;
    definition_.common_sequence = AssetAddress::kNone;
    definition_.battle_sequence = AssetAddress::kNone;
    definition_.shared_sequences.fill(AssetAddress::kNone);
    definition_.native_shared_sequences.fill(nullptr);
    definition_.slot = 0;
    definition_.companion_slot = 0;
    definition_.companion = {};
  }

  ActorAssetRecord definition_;
  std::vector<std::byte> geometry_;
  std::array<std::byte, kActorTextureLayoutBytes> layout_{};
  std::shared_ptr<const ActorSequenceResource> embedded_sequence_;
  std::shared_ptr<const ShpModelDocument> native_definition_;
  std::shared_ptr<const ShpModelDocument> native_texture_;
};

class WeaponModelResource final {
 public:
  WeaponModelResource(WeaponAssetRecord definition,
                      std::span<const std::byte> geometry,
                      std::span<const std::byte> bones)
      : definition_(definition),
        geometry_(geometry.begin(), geometry.end()),
        bones_(bones.begin(), bones.end()) {
    definition_.geometry = AssetAddress::kNone;
    definition_.actor_id = 0;
    definition_.attachment_slot = 0;
    definition_.attachment_bone.reset();
  }

  WeaponModelResource(WeaponAssetRecord definition,
                      std::shared_ptr<const WepModelDocument> native_definition)
      : WeaponModelResource(definition, {}, {}) {
    native_definition_ = std::move(native_definition);
  }

  [[nodiscard]] const std::shared_ptr<const WepModelDocument>&
  NativeDefinition() const {
    return native_definition_;
  }

  [[nodiscard]] const WeaponAssetRecord& Definition() const {
    return definition_;
  }
  [[nodiscard]] std::span<const std::byte> Geometry() const {
    return geometry_;
  }
  [[nodiscard]] std::span<const std::byte> Bones() const { return bones_; }

 private:
  WeaponAssetRecord definition_;
  std::vector<std::byte> geometry_;
  std::vector<std::byte> bones_;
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
  std::shared_ptr<const ActorSequenceResource> common;
  std::shared_ptr<const ActorSequenceResource> battle;
  std::uint8_t battle_model = 0;
  std::shared_ptr<const SeqBank> native_common{};
  std::shared_ptr<const SeqBank> native_battle{};
};

}  // namespace VS::Content
