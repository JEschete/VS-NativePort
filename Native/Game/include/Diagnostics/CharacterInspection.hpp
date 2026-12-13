#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Actors/TextureAnimation.hpp"
#include "Content/ActorAssetResources.hpp"
#include "Content/AnimationSet.hpp"
#include "Content/SeqFile.hpp"
#include "Render/TextureInstance.hpp"

namespace VS::Content {
struct ActorArchetypeDefinition;
struct ShpModelDocument;
struct WepModelDocument;
}  // namespace VS::Content

namespace VS::Game {

// One of the actor's own bound banks. The model's embedded bank is named by
// the model; an OBJ SEQ bank by its stable bank ID. A bank the model does not
// own (the material sequence) keeps an empty ID.
struct CharacterSequenceInspection {
  Content::ActorSequenceKind kind{};
  std::string id{};
  std::string source{};
  std::size_t clips = 0;
  bool playing = false;
};

struct CharacterBankPeer {
  int actor_slot = 0;
  std::vector<std::size_t> shared_slots{};
  bool playing = false;
  std::optional<std::size_t> clip{};
  std::optional<int> pose_frame{};
  std::optional<bool> shares_texture_instance{};
};

struct CharacterBankInspection {
  std::size_t slot = 0;
  std::string source{};
  // The set entry the bank is, and that entry's imported selector (none for
  // an entry authored natively).
  std::optional<std::size_t> entry{};
  std::optional<std::uint16_t> source_selector{};
  bool playing = false;
  std::vector<CharacterBankPeer> peers{};
};

struct CharacterChannelInspection {
  Actors::TextureAnimationSlot playback{};
  std::optional<Actors::TextureCellSheet> sheet{};
  Actors::TextureOverlay overlay{};
  std::shared_ptr<const Content::AnimationSetTextureSource> source{};
};

enum class CharacterArchetypeRole : std::uint8_t {
  kBody,
  kWeapon,
  kShield,
  kCommonAnimation,
  kBattleAnimation,
};

[[nodiscard]] std::string_view CharacterArchetypeRoleName(
    CharacterArchetypeRole role) noexcept;

// A part the spawn's archetype declares. `declared_id` is the archetype's
// reference (empty for an inline part), `resource_id` the model's own ID
// (empty for an animation). `bound` is true only while the actor draws or
// plays that very resource: the binder skips a battle bank whose bones do
// not match the body.
struct CharacterArchetypePart {
  CharacterArchetypeRole role{};
  std::string declared_id{};
  std::string resource_id{};
  std::string source{};
  bool bound = false;
};

struct CharacterArchetypeInspection {
  std::string enemy_id{};
  std::string id{};
  std::string source{};
  std::vector<CharacterArchetypePart> parts{};
};

// What the actor draws and plays; null for a part it lacks.
struct CharacterArchetypeBindings {
  const Content::ShpModelDocument* body = nullptr;
  const Content::WepModelDocument* weapon = nullptr;
  const Content::WepModelDocument* shield = nullptr;
  const Content::SeqBank* common_animation = nullptr;
  const Content::SeqBank* battle_animation = nullptr;
};

// Parts are listed in role order; absent parts are omitted.
[[nodiscard]] CharacterArchetypeInspection InspectCharacterArchetype(
    const Content::ActorArchetypeDefinition& archetype,
    std::string_view enemy_id, const CharacterArchetypeBindings& live);

// A presentation-time snapshot, not a second animation player or authoring
// format.
struct CharacterInspection {
  Render::TextureInstance texture;
  int actor_slot = 0;
  int source_model = 0;
  std::string model_source{};
  std::string texture_source{};
  std::size_t bones = 0;
  int animation = 0;
  int pose_frame = 0;
  std::optional<std::size_t> clip{};
  std::optional<std::uint16_t> clip_length{};
  std::vector<CharacterSequenceInspection> sequences{};
  std::size_t selected_shared_slot = 0;
  std::vector<CharacterBankInspection> shared_banks{};
  std::array<CharacterChannelInspection, Actors::kTextureAnimationChannels>
      channels{};
  // Present for a room enemy spawned from a converted archetype.
  std::optional<CharacterArchetypeInspection> archetype{};
};

[[nodiscard]] std::expected<CharacterInspection, std::string>
InspectLiveCharacter(int slot);

struct CharacterExpressionFrame {
  std::size_t channel = 0;
  std::size_t frame = 0;
};

// Uses the production frame rectangle and current actor palette bindings.
[[nodiscard]] std::expected<Content::NativeImage, std::string>
InspectCharacterExpression(const CharacterInspection& character,
                           CharacterExpressionFrame expression,
                           std::size_t palette);

}  // namespace VS::Game
