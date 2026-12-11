#include "Actors/NativeAnimationLive.hpp"

#include <bit>
#include <cstring>
#include <memory>
#include <utility>
#include <variant>

#include "Actors/ActorRecord.hpp"
#include "Actors/Animation.hpp"
#include "Actors/AnimationControl.hpp"
#include "Actors/AnimationPoseLive.hpp"
#include "Actors/SequencePlaybackLive.hpp"
#include "Content/ActorAssetResources.hpp"
#include "Content/SeqFile.hpp"
#include "Core/Diagnostics.hpp"

namespace VS::Actors {
namespace {
using Content::ActorSequenceKind;

std::shared_ptr<const Content::SeqBank> NativeBank(
    const ActorRecord& actor, const AnimationEntry& entry) {
  const auto* instance = LiveNativeAnimation(actor);
  if (instance == nullptr) return {};
  ActorSequenceKind kind{};
  switch (entry.bank) {
    case AnimationBank::kOwned:
      kind = ActorSequenceKind::kEmbedded;
      break;
    case AnimationBank::kCommon:
      kind = ActorSequenceKind::kCommon;
      break;
    case AnimationBank::kBattle:
      kind = ActorSequenceKind::kBattle;
      break;
    case AnimationBank::kShared:
      if (const auto& shared = instance->shared_banks.at(entry.shared_slot)) {
        return shared;
      }
      if (entry.shared_slot != kSpecialSharedSlot) return {};
      kind = ActorSequenceKind::kSpecial;
      break;
    case AnimationBank::kWork:
      return LiveNativeMaterialSequence();
  }
  return instance->banks.at(static_cast<std::size_t>(kind));
}
}  // namespace

NativePosePlayback* LiveNativePose(const ActorRecord& actor,
                                   const AnimationPose& pose) {
  auto* instance = LiveNativeAnimation(actor);
  if (instance == nullptr) return nullptr;
  if (&pose == &actor.pose) return &instance->pose;
  if (&pose == &actor.blend_pose) return &instance->blend_pose;
  return nullptr;
}

AnimationLookup LookupLiveActorAnimation(const ActorRecord& actor,
                                         int animation) {
  const auto entry =
      SelectAnimationEntry(animation, LiveAnimationBankLimits(actor));
  if (entry) {
    if (auto bank = NativeBank(actor, *entry)) {
      const auto index = static_cast<std::size_t>(entry->index);
      if (index >= bank->map.size()) {
        Core::Errorf("actors.sequence", "native animation %d map overrun",
                     animation);
        return {};
      }
      const auto mapping = Content::ResolveSeqMapping(*bank, index);
      if (!mapping) {
        Core::Errorf("actors.sequence", "native animation %d refused: %s",
                     animation, mapping.error().c_str());
        lastResolvedSequenceIndex = std::bit_cast<char>(std::uint8_t{kNoClip});
        return {.resolved_set = kNoClip,
                .native_bank = std::move(bank),
                .refused = true};
      }
      const auto clip = *mapping;
      lastResolvedSequenceIndex = std::bit_cast<char>(clip.value_or(kNoClip));
      const auto length = clip ? bank->clips[*clip].length : 0;
      return {.has_entry = clip.has_value(),
              .length = static_cast<std::int16_t>(length),
              .resolved_set = clip.value_or(kNoClip),
              .native_bank = std::move(bank)};
    }
  }
  const auto header = FindLiveAnimationHeader(actor, animation);
  const bool found = header.status == AnimationHeaderStatus::kFound;
  const bool selected =
      found || header.status == AnimationHeaderStatus::kNoClip;
  std::uint16_t length = 0;
  if (found) {
    std::memcpy(&length, header.bank.subspan(header.header_offset).data(),
                sizeof length);
  }
  return {
      .bank = selected
                  ? static_cast<SequenceHandle>(
                        reinterpret_cast<std::uintptr_t>(header.bank.data()))
                  : SequenceHandle::kNone,
      .has_entry = found,
      .length = static_cast<std::int16_t>(length),
      .resolved_set = static_cast<std::uint8_t>(lastResolvedSequenceIndex)};
}

std::optional<NativeEventCursor> NativePoseEvents(
    const NativePosePlayback& pose) {
  if (!pose.bank) return std::nullopt;
  if (pose.clip >= pose.bank->clips.size()) {
    Core::Errorf("actors.sequence", "native pose has no bound clip");
    return std::nullopt;
  }
  const auto index = pose.bank->clips[pose.clip].events;
  if (!index) return std::nullopt;
  const auto* events =
      *index < pose.bank->motion.size()
          ? std::get_if<Content::SeqEvents>(&pose.bank->motion[*index])
          : nullptr;
  if (events == nullptr || events->events.empty()) {
    Core::Errorf("actors.sequence", "native bound clip has invalid events");
    return std::nullopt;
  }
  return NativeEventCursor{
      .events = std::shared_ptr<const Content::SeqEvents>(pose.bank, events)};
}

bool InitializeLiveNativePose(ActorRecord& actor, AnimationPose& pose) {
  const auto lookup = LookupLiveActorAnimation(actor, actor.animation_id);
  if (!lookup.native_bank) return false;
  auto* playback = LiveNativePose(actor, pose);
  if (playback == nullptr || !lookup.has_entry) {
    Core::Errorf("actors.sequence", "native pose start has no bound clip");
    return true;
  }
  auto keys = LoadLiveSkeletalPose(pose);
  const auto tracks =
      StartNativePoseTracks(*lookup.native_bank, lookup.resolved_set,
                            actor.instance.bone_count, keys);
  if (!tracks) {
    Core::Errorf("actors.sequence", "native pose start refused: %s",
                 tracks.error().c_str());
    return true;
  }
  NativePosePlayback next{.bank = lookup.native_bank,
                          .clip = lookup.resolved_set,
                          .tracks = *tracks,
                          .events = std::nullopt};
  next.events = NativePoseEvents(next);
  StoreLiveSkeletalPose(keys, pose);
  pose.frame = 0;
  pose.event_wait = 0;
  pose.holding_last_frame = 0;
  pose.animation_id = actor.animation_id;
  pose.event_script = nullptr;
  pose.next_event_frame =
      next.events ? next.events->events->events.front().frame : kNoEventFrame;
  *playback = std::move(next);
  return true;
}

void CopyLiveActorPose(ActorRecord& actor, AnimationPose& destination,
                       const AnimationPose& source) {
  auto* target = LiveNativePose(actor, destination);
  const auto* from = LiveNativePose(actor, source);
  if (target != nullptr) {
    if (from == nullptr) {
      Core::Errorf("actors.sequence",
                   "native pose copy requires an owned pose");
      return;
    }
    *target = *from;
  }
  destination = source;
}
}  // namespace VS::Actors
