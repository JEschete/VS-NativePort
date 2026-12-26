#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Items/ItemRecords.hpp"

namespace VS::Battle {
struct Actor;
struct ActorStats;
}  // namespace VS::Battle
namespace VS::Content {
struct ActorArchetypeDefinition;
}
namespace VS::Battle::Ai {
struct ActorAiState;
struct ActionCandidateRecord;
}  // namespace VS::Battle::Ai
namespace VS::Field {
struct GimmickInstance;
}

// Stable actor identity and ownership (#55). The original addressed an actor
// only by its slot in vs_battle_actors, and its removal (removeActorById,
// 146C.c:582) chose what to release from the actor's kind, a field scripts
// rewrite. Natively each allocation gets a generation-checked SpawnedActor and
// an immutable ActorDefinition when its storage is allocated. The instance
// table, not the mutable actor record, says which slot resources the actor
// owns, and removal claims them once.
namespace VS::Actors {
struct ActorRecord;
struct ActorModelSlot;

struct ActorLimbAction {
  int action_id = 0;
  std::size_t index = 0;
  std::uint8_t effect_model = 0;

  friend bool operator==(const ActorLimbAction&,
                         const ActorLimbAction&) = default;
};

struct ActorLimbActionMetadata {
  bool usable = false;
  bool excludes_self = false;
  bool ignores_obstruction = false;
  std::uint8_t kind = 0;
  bool long_range = false;
  bool fallback_eligible = false;
  std::uint16_t radius = 0;
  std::uint32_t range_squared = 0;

  friend bool operator==(const ActorLimbActionMetadata&,
                         const ActorLimbActionMetadata&) = default;
};

struct ActorActionSlotSelection {
  std::size_t limb = 0;
  std::size_t index = 0;
  std::size_t target_limb = 0;
  // Retained with the owning actor when the candidate word cannot hold it.
  std::optional<unsigned> extended_action{};

  friend constexpr bool operator==(const ActorActionSlotSelection&,
                                   const ActorActionSlotSelection&) = default;
};
// The slots room actors, scripted actors and gimmicks use.
inline constexpr std::size_t kSpawnActorSlots = 16;
inline constexpr int kActorTableSlots = 17;
// The second body's model takes model slot actor + 4.
inline constexpr std::size_t kSecondBodySlotOffset = 4;

// An actor allocation the host owns, before and after it joins its slot.
// The low byte stores slot + 1; the upper bits store a nonzero generation.
// This token never contains the actor's address.
enum class SpawnedActor : std::uint64_t { kNone = 0 };

struct ActorAiBinding {
  SpawnedActor actor = SpawnedActor::kNone;
  std::uint64_t generation = 0;
};

struct ActorInstanceBinding {
  Battle::Actor* actor = nullptr;
  SpawnedActor identity = SpawnedActor::kNone;
};

using ActorBindings = std::array<ActorInstanceBinding, kSpawnActorSlots>;

struct ActorModelBinding {
  ActorRecord* record = nullptr;
  SpawnedActor identity = SpawnedActor::kNone;
};

using ActorModelBindings = std::array<ActorModelBinding, kActorTableSlots>;

enum class ActorShape : std::uint8_t {
  // A gimmick actor: the actor, its stats and its model (allocation kind 0).
  kAuxiliary,
  // An actor with weapon and shield model slots (allocation kind 1).
  kEquipped,
  // An enemy with an independently owned second body (allocation kind 2).
  kSecondaryBody,
};

// The slot resources an actor owns; removing the actor releases each once.
struct ActorResources {
  // The gimmick instance in the actor's slot.
  bool gimmick = false;
  // The model in the actor's slot.
  bool model = false;
  // The second body's model, kSecondBodySlotOffset slots on.
  bool second_model = false;

  friend constexpr bool operator==(const ActorResources&,
                                   const ActorResources&) = default;
};

// What an actor is, fixed when its storage is allocated.
struct ActorDefinition {
  ActorShape shape = ActorShape::kEquipped;
  // The source model chosen at creation, not the instance's current model
  // after a script or equipment reload.
  std::uint16_t model_id = 0;

  // A gimmick actor owns its slot's gimmick instance; any other actor owns its
  // slot's model, and a second body also owns the model four slots on. The
  // original tested the actor's kind (0x10) and allocation kind (2) instead.
  [[nodiscard]] constexpr ActorResources Resources() const {
    switch (shape) {
      case ActorShape::kAuxiliary:
        return {.gimmick = true};
      case ActorShape::kEquipped:
        return {.model = true};
      case ActorShape::kSecondaryBody:
        return {.model = true, .second_model = true};
    }
    return {};
  }

  friend constexpr bool operator==(const ActorDefinition&,
                                   const ActorDefinition&) = default;
};

// Component addresses are fixed at registration, independently of the
// mutable actor's compatibility views.
struct ActorInstanceComponents {
  Battle::ActorStats* stats = nullptr;
  ActorRecord* body = nullptr;
  ActorRecord* second_body = nullptr;
  Field::GimmickInstance* gimmick = nullptr;
  std::array<ActorModelSlot*, 2> equipment{};
  void* allocation = nullptr;
  void (*destroy_allocation)(void*) = nullptr;
};

// The actor instances of the spawn slots: each slot's allocation, generation,
// definition and removal state. An address is retained only in this table and
// is never part of a handle.
class ActorInstanceTable {
 public:
  // Records a new allocation of `definition` for `slot`, pending until
  // Publish; kNone when the slot already has a live or pending instance. A
  // room enemy also keeps the archetype its parts load from.
  [[nodiscard]] SpawnedActor Begin(
      std::size_t slot, std::uintptr_t address, ActorDefinition definition,
      bool owns_storage = false, ActorInstanceComponents components = {},
      std::string enemy_id = {},
      std::shared_ptr<const Content::ActorArchetypeDefinition> archetype = {}) {
    if (slot >= entries_.size() || address == 0) {
      return SpawnedActor::kNone;
    }
    Entry& entry = entries_[slot];
    if (entry.address != 0) {
      return SpawnedActor::kNone;
    }
    Advance(entry);
    entry.address = address;
    entry.installed = false;
    entry.definition = definition;
    entry.enemy_id = std::move(enemy_id);
    entry.archetype = std::move(archetype);
    entry.removing = false;
    entry.owns_storage = owns_storage;
    entry.components = components;
    entry.drop_chances = {};
    std::string{}.swap(entry.display_name);
    entry.limb_actions.clear();
    entry.limb_action_metadata.clear();
    entry.candidate_action_slots.clear();
    entry.command_action_slot.reset();
    return Encode(slot, entry.generation);
  }

  // Lookup never creates, replaces or retires an identity.
  [[nodiscard]] SpawnedActor AllocatedAt(std::size_t slot) const {
    if (slot >= entries_.size() || entries_[slot].address == 0) {
      return SpawnedActor::kNone;
    }
    return Encode(slot, entries_[slot].generation);
  }

  [[nodiscard]] SpawnedActor At(std::size_t slot) const {
    if (slot >= entries_.size()) {
      return SpawnedActor::kNone;
    }
    const Entry& entry = entries_[slot];
    return entry.installed ? Encode(slot, entry.generation)
                           : SpawnedActor::kNone;
  }

  [[nodiscard]] bool Publish(std::size_t slot, SpawnedActor actor) {
    Entry* entry = Find(actor, slot);
    if (entry == nullptr || entry->installed) {
      return false;
    }
    entry->installed = true;
    return true;
  }

  [[nodiscard]] std::uintptr_t Resolve(SpawnedActor actor) const {
    const Entry* entry = Find(actor);
    return entry != nullptr ? entry->address : 0;
  }

  [[nodiscard]] bool Installed(SpawnedActor actor) const {
    const Entry* entry = Find(actor);
    return entry != nullptr && entry->installed;
  }

  [[nodiscard]] bool Removing(SpawnedActor actor) const {
    const Entry* entry = Find(actor);
    return entry != nullptr && entry->removing;
  }

  [[nodiscard]] bool OwnsStorage(SpawnedActor actor) const {
    const Entry* entry = Find(actor);
    return entry != nullptr && entry->owns_storage;
  }

  [[nodiscard]] std::optional<ActorInstanceComponents> Components(
      SpawnedActor actor) const {
    const Entry* entry = Find(actor);
    return entry != nullptr ? std::optional(entry->components) : std::nullopt;
  }

  // The stable room-enemy identity, valid only while its actor handle lives.
  [[nodiscard]] std::optional<std::string_view> EnemyIdentity(
      SpawnedActor actor) const {
    const Entry* entry = Find(actor);
    return entry != nullptr && !entry->enemy_id.empty()
               ? std::optional<std::string_view>(entry->enemy_id)
               : std::nullopt;
  }

  // The archetype a room enemy was spawned from, while its handle lives.
  [[nodiscard]] std::shared_ptr<const Content::ActorArchetypeDefinition>
  EnemyArchetype(SpawnedActor actor) const {
    const Entry* entry = Find(actor);
    return entry != nullptr ? entry->archetype : nullptr;
  }

  [[nodiscard]] bool SetDropChances(SpawnedActor actor,
                                    Items::EquipmentDropChances drop_chances) {
    Entry* entry = Find(actor);
    if (entry == nullptr || entry->removing) return false;
    entry->drop_chances = drop_chances;
    return true;
  }

  [[nodiscard]] std::optional<Items::EquipmentDropChances> DropChancesFor(
      SpawnedActor actor) const {
    const Entry* entry = Find(actor);
    return entry != nullptr ? std::optional(entry->drop_chances) : std::nullopt;
  }

  [[nodiscard]] bool SetDisplayName(SpawnedActor actor, std::string name) {
    Entry* entry = Find(actor);
    if (entry == nullptr || entry->removing) return false;
    entry->display_name = std::move(name);
    return true;
  }

  [[nodiscard]] std::optional<std::string_view> DisplayNameFor(
      SpawnedActor actor) const {
    const Entry* entry = Find(actor);
    return entry != nullptr && !entry->display_name.empty()
               ? std::optional<std::string_view>(entry->display_name)
               : std::nullopt;
  }

  [[nodiscard]] char* DisplayNameData(SpawnedActor actor) {
    Entry* entry = Find(actor);
    return entry != nullptr && !entry->display_name.empty()
               ? entry->display_name.data()
               : nullptr;
  }

  [[nodiscard]] bool SetLimbActions(
      SpawnedActor actor,
      std::span<const std::vector<ActorLimbAction>> actions) {
    Entry* entry = Find(actor);
    if (entry == nullptr || entry->removing) return false;
    entry->limb_actions.assign(actions.begin(), actions.end());
    entry->limb_action_metadata.clear();
    entry->limb_action_metadata.resize(entry->limb_actions.size());
    for (std::size_t limb = 0; limb < entry->limb_actions.size(); ++limb) {
      entry->limb_action_metadata[limb].resize(
          entry->limb_actions[limb].size());
    }
    return true;
  }

  [[nodiscard]] std::optional<std::span<const ActorLimbAction>> LimbActionsFor(
      SpawnedActor actor, std::size_t limb) const {
    const Entry* entry = Find(actor);
    if (entry == nullptr || limb >= entry->limb_actions.size()) {
      return std::nullopt;
    }
    return std::span<const ActorLimbAction>(entry->limb_actions[limb]);
  }

  [[nodiscard]] std::optional<std::size_t> LimbActionCountFor(
      SpawnedActor actor, std::size_t limb) const {
    const Entry* entry = Find(actor);
    if (entry == nullptr || limb >= entry->limb_actions.size()) {
      return std::nullopt;
    }
    return entry->limb_actions[limb].size();
  }

  [[nodiscard]] std::optional<ActorLimbActionMetadata> LimbActionMetadataFor(
      SpawnedActor actor, std::size_t limb, std::size_t index) const {
    const Entry* entry = Find(actor);
    if (entry == nullptr || limb >= entry->limb_action_metadata.size() ||
        index >= entry->limb_action_metadata[limb].size()) {
      return std::nullopt;
    }
    return entry->limb_action_metadata[limb][index];
  }

  [[nodiscard]] bool SetLimbActionMetadata(SpawnedActor actor, std::size_t limb,
                                           std::size_t index,
                                           ActorLimbActionMetadata metadata) {
    Entry* entry = Find(actor);
    if (entry == nullptr || entry->removing ||
        limb >= entry->limb_action_metadata.size() ||
        index >= entry->limb_action_metadata[limb].size()) {
      return false;
    }
    entry->limb_action_metadata[limb][index] = metadata;
    return true;
  }

  [[nodiscard]] bool SetCandidateActionSlot(
      SpawnedActor actor, const Battle::Ai::ActionCandidateRecord* candidate,
      ActorActionSlotSelection selection) {
    Entry* entry = Find(actor);
    if (entry == nullptr || entry->removing || candidate == nullptr) {
      return false;
    }
    for (auto& binding : entry->candidate_action_slots) {
      if (binding.candidate == candidate) {
        binding.selection = selection;
        return true;
      }
    }
    entry->candidate_action_slots.push_back({candidate, selection});
    return true;
  }

  [[nodiscard]] std::optional<ActorActionSlotSelection> CandidateActionSlot(
      SpawnedActor actor,
      const Battle::Ai::ActionCandidateRecord* candidate) const {
    const Entry* entry = Find(actor);
    if (entry == nullptr || candidate == nullptr) return std::nullopt;
    for (const auto& binding : entry->candidate_action_slots) {
      if (binding.candidate == candidate) return binding.selection;
    }
    return std::nullopt;
  }

  [[nodiscard]] std::optional<ActorActionSlotSelection> CandidateActionSlot(
      const Battle::Ai::ActionCandidateRecord* candidate) const {
    if (candidate == nullptr) return std::nullopt;
    for (const Entry& entry : entries_) {
      for (const auto& binding : entry.candidate_action_slots) {
        if (binding.candidate == candidate) return binding.selection;
      }
    }
    return std::nullopt;
  }

  [[nodiscard]] bool CopyCandidateActionSlot(
      const Battle::Ai::ActionCandidateRecord* source,
      const Battle::Ai::ActionCandidateRecord* destination) {
    if (destination == nullptr) return false;
    Entry* owner = nullptr;
    ActorActionSlotSelection selection;
    for (Entry& entry : entries_) {
      for (const auto& binding : entry.candidate_action_slots) {
        if (binding.candidate == source) {
          owner = &entry;
          selection = binding.selection;
          break;
        }
      }
      if (owner != nullptr) break;
    }
    ClearCandidateActionSlot(destination);
    if (owner == nullptr) return false;
    owner->candidate_action_slots.push_back({destination, selection});
    return true;
  }

  void ClearCandidateActionSlot(
      const Battle::Ai::ActionCandidateRecord* candidate) {
    for (Entry& entry : entries_) {
      std::erase_if(entry.candidate_action_slots,
                    [candidate](const auto& slot) {
                      return slot.candidate == candidate;
                    });
    }
  }

  void ClearCandidateActionSlots(SpawnedActor actor) {
    Entry* entry = Find(actor);
    if (entry != nullptr) entry->candidate_action_slots.clear();
  }

  [[nodiscard]] bool SetCommandActionSlot(SpawnedActor actor, std::size_t limb,
                                          std::size_t index,
                                          std::size_t target_limb = 0) {
    Entry* entry = Find(actor);
    if (entry == nullptr || entry->removing) return false;
    entry->command_action_slot =
        ActorActionSlotSelection{limb, index, target_limb};
    return true;
  }

  [[nodiscard]] std::optional<ActorActionSlotSelection> CommandActionSlot(
      SpawnedActor actor) const {
    const Entry* entry = Find(actor);
    return entry != nullptr ? entry->command_action_slot : std::nullopt;
  }

  void ClearCommandActionSlot(SpawnedActor actor) {
    Entry* entry = Find(actor);
    if (entry != nullptr) entry->command_action_slot.reset();
  }

  [[nodiscard]] Battle::Ai::ActorAiState* AiState(SpawnedActor actor) const {
    const Entry* entry = Find(actor);
    return entry != nullptr ? entry->ai_state : nullptr;
  }

  [[nodiscard]] std::optional<ActorAiBinding> AiBinding(
      SpawnedActor actor) const {
    const Entry* entry = Find(actor);
    return entry != nullptr
               ? std::optional(ActorAiBinding{actor, entry->ai_generation})
               : std::nullopt;
  }

  [[nodiscard]] Battle::Ai::ActorAiState* ResolveAiBinding(
      ActorAiBinding binding) const {
    const Entry* entry = Find(binding.actor);
    return entry != nullptr && entry->ai_generation == binding.generation
               ? entry->ai_state
               : nullptr;
  }

  [[nodiscard]] bool BindAiState(SpawnedActor actor,
                                 Battle::Ai::ActorAiState* state) {
    Entry* entry = Find(actor);
    if (entry == nullptr || !entry->installed || entry->removing ||
        entry->ai_state != nullptr || state == nullptr) {
      return false;
    }
    entry->ai_state = state;
    ++entry->ai_generation;
    return true;
  }

  [[nodiscard]] bool UnbindAiState(SpawnedActor actor,
                                   Battle::Ai::ActorAiState* expected) {
    Entry* entry = Find(actor);
    if (entry == nullptr || expected == nullptr ||
        entry->ai_state != expected) {
      return false;
    }
    entry->ai_state = nullptr;
    return true;
  }

  void ResetAiBindings() {
    for (Entry& entry : entries_) entry.ai_state = nullptr;
  }

  // The unpublished allocation at `address`; kNone when no pending instance
  // has it. This changes nothing.
  [[nodiscard]] SpawnedActor Pending(std::uintptr_t address) const {
    if (address == 0) {
      return SpawnedActor::kNone;
    }
    for (std::size_t slot = 0; slot < entries_.size(); ++slot) {
      const Entry& entry = entries_[slot];
      if (entry.address == address && !entry.installed) {
        return Encode(slot, entry.generation);
      }
    }
    return SpawnedActor::kNone;
  }

  // The definition `actor` was allocated with; nothing for a stale handle.
  [[nodiscard]] std::optional<ActorDefinition> Definition(
      SpawnedActor actor) const {
    const Entry* entry = Find(actor);
    return entry != nullptr ? std::optional(entry->definition) : std::nullopt;
  }

  // The slot `actor` names; nothing for a stale or invalid handle.
  [[nodiscard]] std::optional<std::size_t> Slot(SpawnedActor actor) const {
    std::size_t slot = 0;
    std::uint64_t generation = 0;
    if (Find(actor) == nullptr || !Decode(actor, slot, generation)) {
      return std::nullopt;
    }
    return slot;
  }

  // Starts removing the installed `actor` in `slot` and hands over the
  // resources it owns, once. A stale handle, an unpublished allocation or an
  // actor already being removed claims nothing.
  [[nodiscard]] std::optional<ActorResources> ClaimRemoval(std::size_t slot,
                                                           SpawnedActor actor) {
    Entry* entry = Find(actor, slot);
    if (entry == nullptr || !entry->installed || entry->removing) {
      return std::nullopt;
    }
    entry->removing = true;
    return entry->definition.Resources();
  }

  [[nodiscard]] bool Discard(SpawnedActor actor) {
    Entry* entry = Find(actor);
    if (entry == nullptr || entry->installed) {
      return false;
    }
    Clear(*entry);
    return true;
  }

  [[nodiscard]] bool Remove(std::size_t slot, SpawnedActor actor) {
    Entry* entry = Find(actor, slot);
    if (entry == nullptr || !entry->installed) {
      return false;
    }
    Clear(*entry);
    return true;
  }

  void Reset() {
    for (Entry& entry : entries_) {
      Clear(entry);
    }
  }

 private:
  static constexpr unsigned kSlotBits = 8;
  static constexpr std::uint64_t kSlotMask =
      (std::uint64_t{1} << kSlotBits) - 1;
  static constexpr std::uint64_t kGenerationMask =
      std::numeric_limits<std::uint64_t>::max() >> kSlotBits;

  struct Entry {
    std::uintptr_t address = 0;
    std::uint64_t generation = 0;
    ActorDefinition definition;
    bool installed = false;
    bool removing = false;
    bool owns_storage = false;
    ActorInstanceComponents components;
    std::string enemy_id{};
    std::shared_ptr<const Content::ActorArchetypeDefinition> archetype{};
    Items::EquipmentDropChances drop_chances{};
    std::string display_name{};
    std::vector<std::vector<ActorLimbAction>> limb_actions{};
    std::vector<std::vector<ActorLimbActionMetadata>> limb_action_metadata{};
    struct CandidateActionSlot {
      const Battle::Ai::ActionCandidateRecord* candidate = nullptr;
      ActorActionSlotSelection selection{};
    };
    std::vector<CandidateActionSlot> candidate_action_slots{};
    std::optional<ActorActionSlotSelection> command_action_slot{};
    Battle::Ai::ActorAiState* ai_state = nullptr;
    std::uint64_t ai_generation = 0;
  };

  [[nodiscard]] static constexpr SpawnedActor Encode(std::size_t slot,
                                                     std::uint64_t generation) {
    // The enum's nonzero values encode slot-generation pairs.
    // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
    return static_cast<SpawnedActor>((generation << kSlotBits) |
                                     (static_cast<std::uint64_t>(slot) + 1));
  }

  [[nodiscard]] static constexpr bool Decode(SpawnedActor actor,
                                             std::size_t& slot,
                                             std::uint64_t& generation) {
    const std::uint64_t value = static_cast<std::uint64_t>(actor);
    const std::uint64_t encoded_slot = value & kSlotMask;
    generation = value >> kSlotBits;
    if (encoded_slot == 0 || encoded_slot > kSpawnActorSlots ||
        generation == 0) {
      return false;
    }
    slot = static_cast<std::size_t>(encoded_slot - 1);
    return true;
  }

  // The live entry `actor` names, or null for a stale or invalid handle.
  [[nodiscard]] Entry* Find(SpawnedActor actor) {
    std::size_t slot = 0;
    std::uint64_t generation = 0;
    if (!Decode(actor, slot, generation)) {
      return nullptr;
    }
    Entry& entry = entries_[slot];
    return entry.generation == generation && entry.address != 0 ? &entry
                                                                : nullptr;
  }
  [[nodiscard]] const Entry* Find(SpawnedActor actor) const {
    std::size_t slot = 0;
    std::uint64_t generation = 0;
    if (!Decode(actor, slot, generation)) {
      return nullptr;
    }
    const Entry& entry = entries_[slot];
    return entry.generation == generation && entry.address != 0 ? &entry
                                                                : nullptr;
  }
  // As Find, for a handle that must name `slot`.
  [[nodiscard]] Entry* Find(SpawnedActor actor, std::size_t slot) {
    Entry* entry = Find(actor);
    return entry != nullptr && slot < entries_.size() &&
                   entry == &entries_[slot]
               ? entry
               : nullptr;
  }

  static void Advance(Entry& entry) {
    entry.generation =
        entry.generation == kGenerationMask ? 1 : entry.generation + 1;
  }

  static void Clear(Entry& entry) {
    entry.address = 0;
    entry.installed = false;
    entry.definition = {};
    entry.removing = false;
    entry.owns_storage = false;
    entry.components = {};
    entry.drop_chances = {};
    std::string{}.swap(entry.display_name);
    std::vector<std::vector<ActorLimbAction>>{}.swap(entry.limb_actions);
    std::vector<std::vector<ActorLimbActionMetadata>>{}.swap(
        entry.limb_action_metadata);
    std::vector<Entry::CandidateActionSlot>{}.swap(
        entry.candidate_action_slots);
    entry.command_action_slot.reset();
    std::string{}.swap(entry.enemy_id);
    entry.archetype.reset();
    entry.ai_state = nullptr;
    Advance(entry);
  }

  std::array<Entry, kSpawnActorSlots> entries_{};
};
}  // namespace VS::Actors
