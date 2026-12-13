#include "Diagnostics/CharacterInspection.hpp"

#include <algorithm>
#include <format>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "Actors/ActorGeometry.hpp"
#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawning.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/ActorTexture.hpp"
#include "Actors/NativeAnimationLive.hpp"
#include "Content/ActorArchetype.hpp"
#include "Content/ActorAssetsLive.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/WepModelFiles.hpp"

namespace VS::Game {
namespace {

std::expected<CharacterChannelInspection, std::string> InspectChannel(
    const Actors::ActorRecord& actor, std::size_t channel,
    std::shared_ptr<const Content::AnimationSetTextureSource> source) {
  const auto& slot = actor.texture_animation_slots[channel];
  const auto& frames = actor.texture_animation_frames[channel];
  const auto& origin = actor.texture_cell_origins[channel];
  CharacterChannelInspection result{
      .playback = {.timeline = slot.timeline,
                   .mode = static_cast<Actors::TextureAnimationMode>(slot.mode),
                   .current_frame = slot.current_frame,
                   .key_index = slot.key_index,
                   .ticks = slot.ticks},
      .sheet = Actors::ChannelCellSheet(
          {.overlay = frames.overlay_index,
           .source_x = frames.source_x,
           .source_y = frames.source_y,
           .columns = frames.columns},
          {.x = origin.x, .y = origin.y, .columns = origin.columns},
          static_cast<int>(channel)),
      .source = std::move(source)};
  if (result.sheet) {
    const auto overlay = result.sheet->overlay;
    if (overlay == 0 || overlay > Actors::kTextureOverlayCount) {
      return std::unexpected(
          std::format("channel {}: invalid overlay {}", channel, overlay));
    }
    const auto& stored = actor.texture_overlays[overlay - 1];
    result.overlay = {stored.x, stored.y, stored.width, stored.height};
  }
  return result;
}

std::vector<CharacterBankPeer> InspectBankPeers(
    const std::shared_ptr<const Content::SeqBank>& bank,
    const std::shared_ptr<Actors::ActorTextureInstance>& texture,
    int selected_actor) {
  std::vector<CharacterBankPeer> peers;
  for (std::size_t slot = 0; slot < Actors::actorRecords.size(); ++slot) {
    const auto* actor = Actors::actorRecords[slot];
    if (static_cast<int>(slot) == selected_actor || actor == nullptr) continue;
    const auto* animation = Actors::LiveNativeAnimation(*actor);
    if (animation == nullptr) continue;
    CharacterBankPeer peer{.actor_slot = static_cast<int>(slot)};
    for (std::size_t shared = 0; shared < animation->shared_banks.size();
         ++shared) {
      // Different entries can alias the same set owner, but not the same bank.
      if (animation->shared_banks[shared] == bank) {
        peer.shared_slots.push_back(shared);
      }
    }
    if (peer.shared_slots.empty()) continue;
    peer.playing = animation->pose.bank == bank;
    if (peer.playing) {
      peer.clip = animation->pose.clip;
      peer.pose_frame = actor->pose.frame;
    }
    if (const auto other_texture = Actors::LiveActorTexture(*actor)) {
      peer.shares_texture_instance = other_texture == texture;
    }
    peers.push_back(std::move(peer));
  }
  return peers;
}

void InspectSharedBanks(
    const Actors::NativeAnimationInstance& animation,
    const std::shared_ptr<Actors::ActorTextureInstance>& texture,
    CharacterInspection& result) {
  for (std::size_t slot = 0; slot < animation.shared_banks.size(); ++slot) {
    const auto definition =
        Content::LiveSharedAnimationSet(static_cast<int>(slot));
    if (!animation.shared_banks[slot]) continue;
    CharacterBankInspection bank{
        .slot = slot,
        .playing = animation.pose.bank == animation.shared_banks[slot],
        .peers = InspectBankPeers(animation.shared_banks[slot], texture,
                                  result.actor_slot)};
    if (definition) {
      const auto& entries = definition->entries;
      for (std::size_t entry = 0; entry < entries.size(); ++entry) {
        if (&entries[entry].animation.bank ==
            animation.shared_banks[slot].get()) {
          bank.source = definition->source;
          bank.entry = entry;
          bank.source_selector = entries[entry].source_selector;
          break;
        }
      }
    }
    result.shared_banks.push_back(std::move(bank));
  }
}

void InspectOwnSequences(const Actors::NativeAnimationInstance& animation,
                         const Content::ShpModelDocument& model,
                         CharacterInspection& result) {
  for (std::size_t kind = 0; kind < animation.banks.size(); ++kind) {
    const auto& bank = animation.banks[kind];
    if (!bank) continue;
    CharacterSequenceInspection sequence{
        .kind = static_cast<Content::ActorSequenceKind>(kind),
        .clips = bank->clips.size(),
        .playing = animation.pose.bank == bank};
    if (model.embedded_sequence && &*model.embedded_sequence == bank.get()) {
      sequence.id = model.id;
      sequence.source = model.source;
    } else if (const auto owned = std::ranges::find_if(
                   model.sequences,
                   [&](const Content::ShpSequenceBankDocument& document) {
                     return &document.animation.file.bank == bank.get();
                   });
               owned != model.sequences.end()) {
      sequence.id = owned->id;
      sequence.source = owned->animation.source;
    }
    result.sequences.push_back(std::move(sequence));
  }
  const auto& pose = animation.pose;
  if (pose.bank && pose.clip < pose.bank->clips.size()) {
    result.clip_length = pose.bank->clips[pose.clip].length;
  }
}

Content::NativeImage CropImage(const Content::NativeImage& image,
                               const Render::TexturePatch& patch,
                               std::size_t palette) {
  Content::NativeImage result{.depth = image.depth,
                              .width = patch.width,
                              .height = patch.height,
                              .indices = {},
                              .texels = {},
                              .palettes = {image.palettes[palette]}};
  result.indices.reserve(std::size_t{patch.width} * patch.height);
  for (std::uint32_t row = 0; row < patch.height; ++row) {
    const auto begin = image.indices.begin() +
                       (std::ptrdiff_t{patch.target_y} + row) * image.width +
                       patch.target_x;
    result.indices.insert(result.indices.end(), begin, begin + patch.width);
  }
  return result;
}

// Resources are deduplicated by content, so an equal definition is the same
// binding.
template <typename T>
bool SameResource(const T* live, const T& declared) {
  return live != nullptr && (live == &declared || *live == declared);
}

}  // namespace

std::string_view CharacterArchetypeRoleName(
    CharacterArchetypeRole role) noexcept {
  switch (role) {
    case CharacterArchetypeRole::kBody:
      return "body";
    case CharacterArchetypeRole::kWeapon:
      return "weapon";
    case CharacterArchetypeRole::kShield:
      return "shield";
    case CharacterArchetypeRole::kCommonAnimation:
      return "common";
    case CharacterArchetypeRole::kBattleAnimation:
      return "battle";
  }
  return "unknown";
}

CharacterArchetypeInspection InspectCharacterArchetype(
    const Content::ActorArchetypeDefinition& archetype,
    std::string_view enemy_id, const CharacterArchetypeBindings& live) {
  CharacterArchetypeInspection result{.enemy_id = std::string(enemy_id),
                                      .id = archetype.id,
                                      .source = archetype.source};
  const auto declared = [](const std::optional<std::string>& id) {
    return id.value_or(std::string{});
  };
  if (archetype.body) {
    result.parts.push_back({.role = CharacterArchetypeRole::kBody,
                            .declared_id = declared(archetype.body_model_id),
                            .resource_id = archetype.body->id,
                            .source = archetype.body->source,
                            .bound = SameResource(live.body, *archetype.body)});
  }
  const auto equipment = [&](CharacterArchetypeRole role, const auto& model,
                             const auto& id,
                             const Content::WepModelDocument* bound) {
    if (!model) return;
    result.parts.push_back({.role = role,
                            .declared_id = declared(id),
                            .resource_id = model->id,
                            .source = model->source,
                            .bound = SameResource(bound, *model)});
  };
  equipment(CharacterArchetypeRole::kWeapon, archetype.weapon,
            archetype.weapon_model_id, live.weapon);
  equipment(CharacterArchetypeRole::kShield, archetype.shield,
            archetype.shield_model_id, live.shield);
  const auto animation = [&](CharacterArchetypeRole role, const auto& file,
                             const auto& id, const Content::SeqBank* bound) {
    if (!file) return;
    result.parts.push_back({.role = role,
                            .declared_id = declared(id),
                            .bound = SameResource(bound, file->bank)});
  };
  animation(CharacterArchetypeRole::kCommonAnimation,
            archetype.common_animation, archetype.common_animation_id,
            live.common_animation);
  animation(CharacterArchetypeRole::kBattleAnimation,
            archetype.battle_animation, archetype.battle_animation_id,
            live.battle_animation);
  return result;
}

std::expected<CharacterInspection, std::string> InspectLiveCharacter(int slot) {
  if (slot < 0 ||
      static_cast<std::size_t>(slot) >= Actors::actorRecords.size()) {
    return std::unexpected(
        std::format("actor slot {} is outside the table", slot));
  }
  const auto* actor = Actors::actorRecords[slot];
  if (actor == nullptr) {
    return std::unexpected(std::format("actor slot {} is not loaded", slot));
  }
  const auto* geometry = Actors::LiveActorGeometry(*actor);
  const auto texture = Actors::LiveActorTexture(*actor);
  if (geometry == nullptr || !texture) {
    return std::unexpected(
        std::format("actor {} has no owned native model/texture", slot));
  }
  CharacterInspection result{
      .texture = texture->Texture(),
      .actor_slot = slot,
      .source_model = actor->model_id,
      .model_source = geometry->resource->definition->source,
      .texture_source = texture->Resource().definition->source,
      .bones = geometry->resource->definition->shp.bones.size(),
      .animation = actor->pose.animation_id,
      .pose_frame = actor->pose.frame,
      .selected_shared_slot = Actors::sharedSequenceBankIndex};
  const auto* animation = Actors::LiveNativeAnimation(*actor);
  if (animation != nullptr) {
    if (animation->pose.bank) result.clip = animation->pose.clip;
    InspectOwnSequences(*animation, *geometry->resource->definition, result);
    InspectSharedBanks(*animation, texture, result);
  }
  if (result.selected_shared_slot >= Content::kActorSequenceRefs) {
    return std::unexpected(
        "selected shared bank is outside the native bindings");
  }
  for (std::size_t channel = 0; channel < result.channels.size(); ++channel) {
    auto inspected = InspectChannel(
        *actor, channel,
        animation != nullptr
            ? animation->shared_textures[result.selected_shared_slot]
            : nullptr);
    if (!inspected) return std::unexpected(inspected.error());
    result.channels[channel] = *std::move(inspected);
  }
  const auto identity =
      Actors::LiveActorIdentityAt(static_cast<std::size_t>(slot));
  if (const auto archetype = Actors::LiveActorArchetype(identity)) {
    CharacterArchetypeBindings live{.body =
                                        geometry->resource->definition.get()};
    const auto equipment = [&](Actors::ActorRecordPart part) {
      return Content::LiveNativeWeaponModelDefinition(
                 static_cast<int>(Actors::ActorPartRecordSlot(
                     static_cast<std::size_t>(slot), part)))
          .get();
    };
    live.weapon = equipment(Actors::ActorRecordPart::kWeapon);
    live.shield = equipment(Actors::ActorRecordPart::kShield);
    if (animation != nullptr) {
      live.common_animation = animation
                                  ->banks[static_cast<std::size_t>(
                                      Content::ActorSequenceKind::kCommon)]
                                  .get();
      live.battle_animation = animation
                                  ->banks[static_cast<std::size_t>(
                                      Content::ActorSequenceKind::kBattle)]
                                  .get();
    }
    result.archetype = InspectCharacterArchetype(
        *archetype, Actors::LiveActorEnemyIdentity(identity).value_or(""),
        live);
  }
  return result;
}

std::expected<Content::NativeImage, std::string> InspectCharacterExpression(
    const CharacterInspection& character, CharacterExpressionFrame expression,
    std::size_t palette) {
  const auto channel = expression.channel;
  const auto frame = expression.frame;
  if (channel >= character.channels.size()) {
    return std::unexpected(
        "expression channel is outside the actor's channels");
  }
  const auto& binding = character.channels[channel];
  if (!binding.source || !binding.source->image || !binding.sheet) {
    return std::unexpected(
        "expression channel has no native source/sheet binding");
  }
  const auto& sheet = *binding.sheet;
  const auto& overlay = binding.overlay;
  if (sheet.columns == 0 || overlay.width == 0 || overlay.height == 0 ||
      frame > static_cast<std::size_t>(std::numeric_limits<int>::max() -
                                       sheet.source_y) /
                  overlay.height) {
    return std::unexpected(
        "expression frame has an empty or overflowing rectangle");
  }
  if (!Content::IsIndexed(character.texture.Image().depth)) {
    return std::unexpected("actor expressions require an indexed texture");
  }
  const auto depth =
      character.texture.Image().depth == Content::ImageDepth::kIndexed8
          ? Actors::TextureDepth::k8Bit
          : Actors::TextureDepth::k4Bit;
  const auto move = Actors::TextureFramePixels(sheet, overlay, depth,
                                               static_cast<int>(frame));
  if (move.source_x < 0 || move.source_y < 0 || move.width <= 0 ||
      move.height <= 0) {
    return std::unexpected("expression frame has an invalid copy rectangle");
  }
  const auto source_y = std::uint64_t{binding.source->origin_y} +
                        static_cast<std::uint32_t>(move.source_y);
  if (!std::in_range<std::uint32_t>(source_y)) {
    return std::unexpected(
        "expression source row overflows the image coordinates");
  }
  const Render::TexturePatch patch{
      .source = std::shared_ptr<const Content::NativeImage>(
          binding.source->image, &binding.source->image->image),
      .source_x = static_cast<std::uint32_t>(move.source_x),
      .source_y = static_cast<std::uint32_t>(source_y),
      .width = static_cast<std::uint32_t>(move.width),
      .height = static_cast<std::uint32_t>(move.height),
      .target_x = static_cast<std::uint32_t>(move.target_x),
      .target_y = static_cast<std::uint32_t>(move.target_y)};
  auto texture = character.texture;
  if (const auto copied = texture.CopyPixels(patch); !copied) {
    return std::unexpected(copied.error());
  }
  if (const auto bound = texture.ValidatePalette(palette); !bound) {
    return std::unexpected(bound.error());
  }
  return CropImage(texture.Image(), patch, palette);
}

}  // namespace VS::Game
