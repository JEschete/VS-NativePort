// Hand-maintained (tools/port/owned.csv).
// Live binding for the memory-card save cores (GameFiles.cpp): the libapi
// card calls and libcard events, the card globals both save screens share,
// the adapter's own save workspace, the prologue snapshot disc reads and the
// game state a save carries.
#include "Save/MemoryCard/GameFilesLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <iterator>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

#include "Actors/RoomActorCache.hpp"
#include "Audio/SoundBanksLive.hpp"
#include "Battle/ActionCatalogLive.hpp"
#include "Content/CdDriveLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/DiscLayout.hpp"
#include "Content/DiscQueue.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Core/RandomLive.hpp"
#include "Field/MapLive.hpp"
#include "Field/Mpd.hpp"
#include "Input/ControllerLive.hpp"
#include "Input/Settings.hpp"
#include "Items/InventoryLive.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/FilesLiveState.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Save/MemoryCard/ActionUnlockCodec.hpp"
#include "Save/MemoryCard/GameFiles.hpp"
#include "Save/MemoryCard/SaveImage.hpp"
#include "Save/MenuAssetsLive.hpp"
#include "Save/SnapshotLive.hpp"
#include "State/Ashley.hpp"
#include "State/Location.hpp"
#include "State/PlayTime.hpp"
#include "State/Progress.hpp"
#include "State/RoomCache.hpp"
#include "State/RoomMemory.hpp"
#include "State/StateFlags.hpp"
#include "Title/SaveFiles.hpp"

using VS::Content::disc::Locate;

using VS::Legacy::DIRENTRY;

namespace VS::Save::MemoryCard {
namespace {
constexpr const char* kDiagnosticChannel = "save.card";
constexpr std::int32_t kCardCallFailed = -1;
constexpr std::int32_t kFileIconCount = 7;
constexpr std::size_t kMinimumChecksumBlocks = 2;
constexpr int kEraseFailedMask = 0x80;
constexpr int kKeepContainerRestriction = 0x400;
constexpr int kLiveFailure = 1;
constexpr int kCreateFailed = -1;
// The workspace holds three save images: the outgoing image, the incoming
// image and the one a write stashes.
constexpr std::size_t kWorkspaceImages = 3;
// The image being written carries the slot summary record its write leaves,
// as the fourth 0x80-byte record (260.c:2471).
constexpr std::size_t kWrittenSummaryOffset = 3 * kRecordBytes;

// The save image (savedata_t) and the record and settings layouts the cores
// address as bytes.
static_assert(sizeof(VS::Save::GameSaveImage) == kSaveImageBytes);
static_assert(sizeof(VS::Save::CardFileInfoRecord) == kRecordBytes);
static_assert(offsetof(VS::Save::GameSaveImage, card_header) ==
              kCardMagicOffset);
static_assert(offsetof(VS::Save::GameSaveImage, icon_bitmap) ==
              kIconBitmapOffset);
static_assert(offsetof(VS::Save::GameSaveImage, protected_header) ==
              kSummaryOffset);
static_assert(offsetof(VS::Save::GameSaveImage,
                       protected_header.block_checksums) == kChecksumOffset);
static_assert(offsetof(VS::Save::GameSaveImage, container_data) ==
              kContainerOffset);
static_assert(sizeof(VS::Save::GameSaveImage::container_data) ==
              kContainerBytes);
static_assert(offsetof(VS::Save::CardFileInfoRecord, icon_header_bytes) ==
              kIconPaletteOffset);
static_assert(offsetof(VS::Save::CardFileInfoRecord, summary.card_title_tail) ==
              kCardTitleTailOffset);
static_assert(offsetof(VS::Save::SaveProtectedHeader, summary) ==
              kSummaryStatsOffset);
static_assert(sizeof(VS::Save::SaveFileStats) == kStatsBytes);
static_assert(offsetof(VS::Save::SaveFileStats, map_completion) ==
              kStatsMapCompletionOffset);
static_assert(sizeof(VS::Save::GameSaveImage::settings) == kSettingsBytes);
static_assert(offsetof(VS::State::StateFlags, puzzle_mode) ==
              kStateFlagsPuzzleModeOffset);
// One room of the card's recent-room section (D_80061078_t). The live rooms
// hold native records; only this adapter converts them.
struct LegacyRoomEnemyStates {
  std::uint8_t recency;
  std::uint8_t zone_id;
  std::uint16_t map_id;
  std::uint32_t next_slot;
  std::array<VS::Actors::LegacyRoomActorRecord, VS::State::kRoomActorStateSlots>
      actor_states;
};
static_assert(sizeof(LegacyRoomEnemyStates) == kRoomEnemyStatesBytes);
static_assert(offsetof(LegacyRoomEnemyStates, next_slot) ==
              kRoomEnemyNextSlotOffset);
static_assert(std::extent_v<decltype(VS::State::recentRoomEnemyStates)> ==
              kRoomStateSlotCount);
using LegacySection = std::array<LegacyRoomEnemyStates, kRoomStateSlotCount>;
static_assert(Content::kSaveFileIconCount == kFileIconCount);
static_assert(Content::kSaveFileIconColors * sizeof(std::uint16_t) ==
              kIconPaletteBytes);
static_assert(Content::kSaveFileIconBitmapBytes == kIconBitmapBytes);
static_assert(sizeof(DIRENTRY::name) == kDirectoryNameBytes);
static_assert(kWrittenSummaryOffset + kRecordBytes <= kSaveImageBytes);
static_assert(offsetof(VS::Save::CardFileInfoRecord, summary) ==
              sizeof(VS::Save::CardFileInfoRecord::key));
static_assert(Locate("MENU/OPMCIMG1.BIN").size ==
              Locate("MENU/OPMCIMG2.BIN").size);
static_assert(Locate("MENU/OPMCIMG1.BIN").size <= kSaveImageBytes);

constexpr bool LaysOut(SaveSection section, std::size_t offset,
                       std::size_t size) {
  return LayoutOf(section).offset == offset && LayoutOf(section).size == size;
}
static_assert(LaysOut(SaveSection::kStateFlags,
                      offsetof(VS::Save::GameSaveImage, state_flags),
                      sizeof(VS::State::stateFlags)));
static_assert(LaysOut(SaveSection::kLearnedActions,
                      offsetof(VS::Save::GameSaveImage, learned_actions),
                      sizeof(VS::State::learnedActionFlags)));
static_assert(LaysOut(SaveSection::kMapStatus,
                      offsetof(VS::Save::GameSaveImage, map_status),
                      sizeof(VS::State::roomVisitProgress)));
static_assert(LaysOut(SaveSection::kSettings,
                      offsetof(VS::Save::GameSaveImage, settings),
                      kSettingsBytes));
static_assert(LaysOut(SaveSection::kAshleySnapshot,
                      offsetof(VS::Save::GameSaveImage, ashley_snapshot),
                      sizeof(VS::State::CardAshleySnapshot)));
static_assert(LaysOut(SaveSection::kInventory,
                      offsetof(VS::Save::GameSaveImage, inventory),
                      sizeof(VS::Items::InventoryContents)));
static_assert(LaysOut(SaveSection::kInventoryIndices,
                      offsetof(VS::Save::GameSaveImage, inventory_indices),
                      sizeof(VS::Items::InventoryIndices)));
static_assert(LaysOut(SaveSection::kEntryDoor,
                      offsetof(VS::Save::GameSaveImage, entry_door),
                      sizeof(VS::State::savedEntryDoor)));
static_assert(LaysOut(SaveSection::kScoreData,
                      offsetof(VS::Save::GameSaveImage, score_data),
                      sizeof(VS::State::scoreData)));
static_assert(LaysOut(SaveSection::kRoomStateSlot,
                      offsetof(VS::Save::GameSaveImage, room_state_slot),
                      sizeof(VS::State::currentRoomStateSlot)));
static_assert(LaysOut(SaveSection::kRecentRoomEnemyStates,
                      offsetof(VS::Save::GameSaveImage,
                               recent_room_enemy_states),
                      sizeof(LegacySection)));
static_assert(LaysOut(SaveSection::kArtsStatus,
                      offsetof(VS::Save::GameSaveImage, arts_status),
                      sizeof(VS::State::artsStatus)));

template <typename T>
std::span<std::byte> BytesOf(T& value) {
  return std::as_writable_bytes(std::span<T, 1>{&value, 1});
}

// The live rooms in the card layout. A value beyond a halfword saturates and
// is reported, since the card format cannot hold it (#593).
LegacySection EncodeLiveRooms() {
  LegacySection section{};
  bool exact = true;
  for (std::size_t index = 0; index < section.size(); ++index) {
    const VS::State::RoomEnemyStates& room =
        VS::State::recentRoomEnemyStates[index];
    LegacyRoomEnemyStates& legacy = section[index];
    legacy.recency = room.recency;
    legacy.zone_id = room.zone_id;
    legacy.map_id = room.map_id;
    legacy.next_slot = room.next_slot;
    std::ranges::transform(room.actor_states, legacy.actor_states.begin(),
                           [&exact](const VS::Actors::RoomActorRecord& record) {
                             return VS::Actors::ToLegacy(record, exact);
                           });
  }
  if (!exact) {
    VS::Core::Warnf(kDiagnosticChannel,
                    "A remembered enemy's vitals exceed the memory card's "
                    "halfwords; the card save keeps the nearest values");
  }
  return section;
}

void ApplyLegacyRooms(const LegacySection& section) {
  for (std::size_t index = 0; index < section.size(); ++index) {
    const LegacyRoomEnemyStates& legacy = section[index];
    VS::State::RoomEnemyStates& room = VS::State::recentRoomEnemyStates[index];
    room.recency = legacy.recency;
    room.zone_id = legacy.zone_id;
    room.map_id = legacy.map_id;
    room.next_slot = legacy.next_slot;
    std::ranges::transform(legacy.actor_states, room.actor_states.begin(),
                           [](const VS::Actors::LegacyRoomActorRecord& record) {
                             return VS::Actors::FromLegacy(record);
                           });
  }
}

const char* SaveErrorName(SaveImageError error) {
  switch (error) {
    case SaveImageError::kBlockCountOutOfRange:
      return "checksum block count out of range";
    case SaveImageError::kChecksumMismatch:
      return "checksum mismatch";
    case SaveImageError::kSignatureMismatch:
      return "signature mismatch";
    case SaveImageError::kRoomStateSlotOutOfRange:
      return "recent-room slot out of range";
    case SaveImageError::kRoomEnemySlotOutOfRange:
      return "recent-room actor slot out of range";
    case SaveImageError::kSectionSizeMismatch:
      return "section size mismatch";
    case SaveImageError::kSnapshotNotRepresentable:
      return "action recovery exceeds the memory-card timer";
    case SaveImageError::kFileIconOutOfRange:
      return "file icon out of range";
  }
  return "unknown";
}

// The PS1 card adapter's own workspace (#62): the save images, the slot
// summaries the last scan filled, the directory it published and the last
// transfer's error offset. The save screens open it when their assets load
// and close it when they free them; the native save store never uses it.
struct LiveCardWorkspace {
  alignas(std::max_align_t)
      std::array<std::byte, kWorkspaceImages * kSaveImageBytes> images{};
  std::array<VS::Save::CardFileInfoRecord, kSlotCount> summaries{};
  CardDirectory directory{};
  std::int8_t transfer_error_offset = 0;
};
LiveCardWorkspace liveWorkspace;
bool liveWorkspaceOpen = false;

std::optional<std::span<std::byte, kSaveImageBytes>> WorkspaceImage(
    std::size_t index) {
  if (!liveWorkspaceOpen || index >= kWorkspaceImages) {
    return std::nullopt;
  }
  return std::span<std::byte, kSaveImageBytes>{
      liveWorkspace.images.data() + (index * kSaveImageBytes), kSaveImageBytes};
}

// The image being written and the image last read.
std::optional<SaveWorkspace> LiveWorkspace() {
  const auto outgoing = WorkspaceImage(0);
  const auto incoming = WorkspaceImage(1);
  if (!outgoing || !incoming) {
    VS::Core::Errorf(kDiagnosticChannel, "Memory-card workspace is not loaded");
    return std::nullopt;
  }
  return SaveWorkspace{.outgoing = *outgoing, .incoming = *incoming};
}

std::optional<SummaryTable> LiveSummaries() {
  if (!liveWorkspaceOpen) {
    VS::Core::Errorf(kDiagnosticChannel,
                     "Memory-card slot summaries are not loaded");
    return std::nullopt;
  }
  return std::as_writable_bytes(std::span{liveWorkspace.summaries});
}

SettingsImage LiveSettingsImage() {
  auto encoded = EncodeSettings(Input::LiveSettings());
  if (!encoded) throw std::runtime_error(encoded.error());
  return *encoded;
}

CardDirectoryEntry EntryOf(const DIRENTRY& entry) {
  CardDirectoryEntry copy;
  std::ranges::copy(entry.name, copy.name.begin());
  copy.size = static_cast<std::int32_t>(entry.size);
  return copy;
}

// The directory the last scan published.
CardDirectory PublishedDirectory() { return liveWorkspace.directory; }

// _initSaveFileInfo's firstfile/nextfile targets. The original lists into
// fifteen entries from _dirEntBuf, which holds one; these hold all fifteen.
std::array<DIRENTRY, kDirectoryCapacity> liveDirectoryEntries{};

class LiveCardHost final : public CardHost {
 public:
  // decomp: testMemcardEvents (src/MENU/memcard.h:67; was _testMemcardEvents,
  // src/MENU/MENU7.PRG/260.c:172) polls the kernel's card events with
  // TestEvent. No kernel event is ever delivered natively, so TestEvent's
  // result is the constant 0 (not fired) for every descriptor.
  bool TestEvent(CardEventGroup /*group*/, CardEvent /*event*/) override {
    return false;
  }
  bool StartCardInfo(std::int32_t channel) override {
    return VS::Legacy::_card_info(channel) != 0;
  }
  bool StartCardClear(std::int32_t channel) override {
    return VS::Legacy::_card_clear(channel) != 0;
  }
  bool StartCardLoad(std::int32_t channel) override {
    return VS::Legacy::_card_load(channel) != 0;
  }
  std::optional<std::int32_t> Open(const CardFilename& path,
                                   std::uint32_t flags) override {
    CardFilename name = path;
    const auto file = VS::Legacy::LibApi::open(name.data(), flags);
    if (file == kCardCallFailed) {
      return std::nullopt;
    }
    return static_cast<std::int32_t>(file);
  }
  std::optional<std::int32_t> Read(std::int32_t file,
                                   std::span<std::byte> bytes) override {
    const auto count = VS::Legacy::LibApi::read(
        file, bytes.data(), static_cast<std::int32_t>(bytes.size()));
    if (count == kCardCallFailed) {
      return std::nullopt;
    }
    return static_cast<std::int32_t>(count);
  }
  bool Write(std::int32_t file, std::span<const std::byte> bytes) override {
    // write() only reads the buffer; its libapi signature is not const.
    return VS::Legacy::LibApi::write(file, const_cast<std::byte*>(bytes.data()),
                                     static_cast<std::int32_t>(bytes.size())) !=
           kCardCallFailed;
  }
  void Close(std::int32_t file) override { VS::Legacy::LibApi::close(file); }
  bool Erase(const CardFilename& path) override {
    CardFilename name = path;
    return VS::Legacy::LibApi::erase(name.data()) != 0;
  }
  bool Rename(const CardFilename& from, const CardFilename& to) override {
    CardFilename from_name = from;
    CardFilename to_name = to;
    return VS::Legacy::LibApi::rename(from_name.data(), to_name.data()) != 0;
  }
  std::optional<CardDirectoryEntry> FirstFile(
      const CardFilename& pattern) override {
    CardFilename name = pattern;
    return Publish(0, VS::Legacy::LibApi::firstfile(
                          name.data(), &liveDirectoryEntries.front()));
  }
  std::optional<CardDirectoryEntry> NextFile(std::size_t index) override {
    if (index >= kDirectoryCapacity) {
      return std::nullopt;
    }
    return Publish(
        index, VS::Legacy::LibApi::nextfile(&liveDirectoryEntries.at(index)));
  }

 private:
  // The directory keeps what the calls returned, as _memcardFiles does.
  static std::optional<CardDirectoryEntry> Publish(std::size_t index,
                                                   DIRENTRY* found) {
    if (found == nullptr) {
      liveWorkspace.directory.at(index).reset();
      return std::nullopt;
    }
    liveWorkspace.directory.at(index) = EntryOf(*found);
    return EntryOf(*found);
  }
};

enum class LiveKeystream : std::uint8_t { kInterface, kTitleCipher };

// _keystreamBits' seed. No native TITLE.PRG reload resets it, so it runs on
// from start-up.
CipherState titleCipher;

class LiveSaveState final : public SaveStateHost {
 public:
  explicit LiveSaveState(LiveKeystream keystream, bool importing = false)
      : keystream_(keystream),
        settings_(LiveSettingsImage()),
        importing_(importing) {}

  std::span<std::byte> Section(SaveSection section) override {
    const auto live = LiveSection(section);
    if (!importing_ || section == SaveSection::kInventory ||
        section == SaveSection::kInventoryIndices ||
        section == SaveSection::kSettings ||
        section == SaveSection::kRecentRoomEnemyStates) {
      return live;
    }
    // Applying a legacy image must wait until its native inventory imports
    // successfully; a rejected item must not leave the other live sections
    // changed.
    auto& staged = loaded_sections_.at(static_cast<std::size_t>(section));
    if (staged.empty()) staged.assign(live.begin(), live.end());
    return staged;
  }
  std::span<std::byte> LiveSection(SaveSection section) {
    switch (section) {
      case SaveSection::kStateFlags:
        return BytesOf(VS::State::stateFlags);
      case SaveSection::kLearnedActions:
        if (!importing_) return action_unlocks_;
        return std::as_writable_bytes(std::span{VS::State::learnedActionFlags});
      case SaveSection::kMapStatus:
        return BytesOf(VS::State::roomVisitProgress);
      case SaveSection::kSettings:
        return settings_;
      case SaveSection::kAshleySnapshot:
        return BytesOf(ashley_);
      case SaveSection::kInventory:
        return BytesOf(inventory_.items);
      case SaveSection::kInventoryIndices:
        return BytesOf(inventory_.order);
      case SaveSection::kEntryDoor:
        return BytesOf(VS::State::savedEntryDoor);
      case SaveSection::kScoreData:
        return BytesOf(VS::State::scoreData);
      case SaveSection::kRoomStateSlot:
        return BytesOf(VS::State::currentRoomStateSlot);
      case SaveSection::kRecentRoomEnemyStates:
        return std::as_writable_bytes(std::span{rooms_});
      case SaveSection::kArtsStatus:
        return BytesOf(VS::State::artsStatus);
    }
    return {};
  }
  std::uint32_t PlayTime() override {
    if (loaded_play_time_) return *loaded_play_time_;
    return VS::State::PackPlayTime(VS::State::playTime);
  }
  void SetPlayTime(std::uint32_t play_time) override {
    if (importing_) {
      loaded_play_time_ = play_time;
      return;
    }
    VS::State::playTime = VS::State::UnpackPlayTime(play_time);
  }
  bool StageAshley() {
    const auto encoded = State::EncodeCardAshley(State::ashleySnapshot);
    if (!encoded) {
      Core::Errorf(
          kDiagnosticChannel,
          "Legacy snapshot export refused: recovery timer %u exceeds 65535",
          State::ashleySnapshot.stats.action_recovery_timer);
      return false;
    }
    ashley_ = *encoded;
    return true;
  }
  bool CaptureSnapshot() override {
    VS::Save::CaptureLiveAshleySnapshot();
    return StageAshley();
  }
  // The card section is staged: a package reads the live rooms converted, and
  // an applied load converts the section back.
  void StageLiveRooms() { rooms_ = EncodeLiveRooms(); }
  bool StageLiveInventory() {
    const auto& inventory = Items::LiveInventoryOwner();
    if (!inventory) {
      Core::Errorf(kDiagnosticChannel,
                   "Legacy inventory export refused: the live inventory "
                   "is not initialized");
      return false;
    }
    const auto records = inventory->ToInventoryRecords();
    if (!records) {
      Core::Errorf(kDiagnosticChannel, "Legacy inventory export refused: %s",
                   records.error().c_str());
      return false;
    }
    inventory_ = *records;
    return true;
  }
  bool ValidateActionExport() {
    const auto* store = Content::DataStore::Get();
    const auto* catalog = store != nullptr ? store->Actions() : nullptr;
    if (catalog == nullptr) {
      Core::Errorf(kDiagnosticChannel,
                   "Legacy action export refused: the action catalog is "
                   "unavailable");
      return false;
    }
    const auto encoded =
        EncodeActionUnlocks(VS::State::unlockedActionIds, *catalog);
    if (!encoded) {
      Core::Errorf(kDiagnosticChannel, "Legacy action export refused: %s",
                   encoded.error().c_str());
      return false;
    }
    action_unlocks_ = *encoded;
    return true;
  }
  void CommitClearedMisc() const {
    auto& inventory = Items::LiveInventory();
    const auto stacks = inventory.State().misc;
    for (const auto& stack : stacks) {
      const auto item =
          inventory.HandleAt(Items::InventoryTable::kMisc, stack.slot);
      if (!item) continue;
      const auto removed = inventory.Remove(*item);
      if (!removed) {
        Core::Errorf(kDiagnosticChannel, "Legacy clear inventory refused: %s",
                     removed.error().c_str());
        return;
      }
    }
  }
  bool CommitLoadedInventory() {
    const auto* store = Content::DataStore::Get();
    const auto catalog = store == nullptr ? nullptr : store->ItemsShared();
    if (!catalog) {
      Core::Errorf(kDiagnosticChannel,
                   "Legacy inventory import has no catalog");
      return false;
    }
    const auto* actions = store->Actions();
    if (actions == nullptr) {
      Core::Errorf(kDiagnosticChannel,
                   "Legacy action import refused: the action catalog is "
                   "unavailable");
      return false;
    }
    const auto& staged_actions = loaded_sections_.at(
        static_cast<std::size_t>(SaveSection::kLearnedActions));
    const auto learned_actions = DecodeActionUnlocks(staged_actions, *actions);
    if (!learned_actions) {
      Core::Errorf(kDiagnosticChannel, "Legacy action import refused: %s",
                   learned_actions.error().c_str());
      return false;
    }
    auto inventory = Items::InventoryModel::FromRecords(
        catalog, inventory_.items, inventory_.order,
        Items::OrderImport::kCompact);
    if (!inventory) {
      Core::Errorf(kDiagnosticChannel, "Legacy inventory import refused: %s",
                   inventory.error().c_str());
      return false;
    }
    for (std::size_t value = 0; value < loaded_sections_.size(); ++value) {
      const auto& staged = loaded_sections_[value];
      if (staged.empty()) continue;
      const auto target = LiveSection(static_cast<SaveSection>(value));
      std::ranges::copy(staged, target.begin());
    }
    if (!loaded_sections_
             .at(static_cast<std::size_t>(SaveSection::kAshleySnapshot))
             .empty()) {
      State::ashleySnapshot = State::DecodeCardAshley(ashley_);
    }
    Items::ReplaceLiveInventory(std::move(*inventory));
    VS::State::unlockedActionIds = std::move(*learned_actions);
    VS::Battle::SyncLiveActionUnlockCompatibility();
    CommitSettings();
    CommitLoadedRooms();
    if (loaded_play_time_) {
      VS::State::playTime = VS::State::UnpackPlayTime(*loaded_play_time_);
    }
    if (loaded_sound_output_) {
      VS::Audio::LiveSetSoundOutput(*loaded_sound_output_);
    }
    return true;
  }
  void CommitLoadedRooms() const { ApplyLegacyRooms(rooms_); }
  void CommitSettings() const {
    Input::LiveSettings() = DecodeSettings(settings_);
  }
  void SetSoundOutput(VS::Input::SoundOutput output) override {
    if (importing_) {
      loaded_sound_output_ = output;
      return;
    }
    VS::Audio::LiveSetSoundOutput(output);
  }
  std::uint8_t SaveLocation() override {
    return VS::Menu::Framework::SessionState().save_location_id;
  }
  std::uint8_t MapCompletion() override {
    return static_cast<std::uint8_t>(VS::Field::LiveMapCompletionPercent());
  }
  bool KeepsContainerData() override {
    return (VS::Menu::Framework::SessionState().action_restrictions &
            kKeepContainerRestriction) != 0;
  }
  std::uint32_t NextKeystreamBits(std::int32_t bits) override {
    if (keystream_ == LiveKeystream::kTitleCipher) {
      return NextCipherBits(titleCipher, bits);
    }
    return VS::Core::NextLiveInterfaceRandomBits(bits);
  }
  std::span<const std::byte> FileIconPalette(std::int32_t index) override {
    const Content::SaveScreenAssets* const assets = IconAssets(index);
    if (assets == nullptr) {
      return {};
    }
    return std::as_bytes(
        std::span{assets->icon_palettes[static_cast<std::size_t>(index)]});
  }
  std::span<const std::byte> FileIconBitmap(std::int32_t index) override {
    const Content::SaveScreenAssets* const assets = IconAssets(index);
    if (assets == nullptr) {
      return {};
    }
    return std::span{assets->icon_bitmaps[static_cast<std::size_t>(index)]};
  }

 private:
  // The loaded save-screen assets, or null without them or for an icon
  // outside them.
  static const Content::SaveScreenAssets* IconAssets(std::int32_t index) {
    if (index < 0 || index >= kFileIconCount) {
      return nullptr;
    }
    return LiveSaveScreenAssets();
  }

  LiveKeystream keystream_;
  SettingsImage settings_{};
  Items::InventoryRecords inventory_{};
  LegacySection rooms_{};
  bool importing_ = false;
  std::array<std::vector<std::byte>, kSaveSectionCount> loaded_sections_;
  ActionUnlockImage action_unlocks_{};
  State::CardAshleySnapshot ashley_{};
  std::optional<std::uint32_t> loaded_play_time_;
  std::optional<VS::Input::SoundOutput> loaded_sound_output_;
};

// _loadIntroSaveFile's disc request and high-end image.
class LiveIntroHost final : public IntroSnapshotHost {
 public:
  void BeginLoad(IntroSnapshot snapshot) override {
    if (request_ != nullptr || image_ != nullptr) {
      VS::Core::Errorf(kDiagnosticChannel,
                       "Intro snapshot requested while one is loading");
      return;
    }
    void* allocation =
        VS::Core::Memory::AllocateLiveFromHighEnd(kSaveImageBytes);
    if (allocation == nullptr) {
      return;
    }
    VS::Content::DiscFile file{};
    file.lba = snapshot == IntroSnapshot::kCourtyard
                   ? Locate("MENU/OPMCIMG1.BIN").lba
                   : Locate("MENU/OPMCIMG2.BIN").lba;
    file.size = Locate("MENU/OPMCIMG1.BIN").size;
    request_ = VS::Content::AllocateLiveDiscRequest(&file);
    if (request_ == nullptr) {
      VS::Core::Errorf(kDiagnosticChannel,
                       "No disc request for intro snapshot %d",
                       static_cast<int>(snapshot));
      VS::Core::Memory::FreeLiveFromHighEnd(allocation);
      return;
    }
    image_ = static_cast<std::byte*>(allocation);
    std::ranges::fill(Image(), std::byte{0});
    VS::Content::EnqueueLiveDiscRequest(request_, image_);
  }
  bool LoadQueued() override { return request_ != nullptr; }
  bool LoadComplete() override {
    return request_ != nullptr &&
           request_->state == VS::Content::DiscRequestState::kLoaded;
  }
  SaveImage TakeImage() override {
    VS::Content::ReleaseLiveDiscRequest(request_);
    request_ = nullptr;
    return Image();
  }
  void FreeImage() override {
    VS::Core::Memory::FreeLiveFromHighEnd(image_);
    image_ = nullptr;
  }

 private:
  [[nodiscard]] SaveImage Image() const {
    return SaveImage{image_, kSaveImageBytes};
  }

  VS::Content::DiscQueueSlot* request_ = nullptr;
  std::byte* image_ = nullptr;
};

LiveCardHost liveCard;
CardReadinessState liveReadiness;
CardReadinessState liveTitleReadiness;
SaveReadState liveRead;
SaveWriteState liveWrite;
LiveIntroHost liveIntro;
CardFilename liveSaveFilename{};
CardFilename liveTemporaryFilename{};

TransferProgress LoadProgress() {
  return TransferProgress{.position = VS::Title::transferProgressPosition,
                          .previous = VS::Title::previousTransferProgress,
                          .target = VS::Title::transferProgressTarget,
                          .error_offset = liveWorkspace.transfer_error_offset};
}

void StoreProgress(const TransferProgress& progress) {
  VS::Title::transferProgressPosition = progress.position;
  VS::Title::previousTransferProgress = progress.previous;
  VS::Title::transferProgressTarget = progress.target;
  liveWorkspace.transfer_error_offset = progress.error_offset;
}

void ReportPackageError(const std::expected<void, SaveImageError>& packaged) {
  if (!packaged.has_value()) {
    VS::Core::Errorf(kDiagnosticChannel, "Save not packaged: %s",
                     SaveErrorName(packaged.error()));
  }
}
}  // namespace

char* BuildLiveSaveFilename(int channel, int file_number) {
  liveSaveFilename = BuildSaveFilename(channel, file_number);
  return liveSaveFilename.data();
}

char* BuildLiveTemporaryFilename(int channel, int file_number) {
  liveTemporaryFilename = BuildTemporaryFilename(channel, file_number);
  return liveTemporaryFilename.data();
}

int NewestLiveSaveSlot() {
  const auto summaries = LiveSummaries();
  if (!summaries.has_value()) {
    return 0;
  }
  return static_cast<int>(NewestSaveSlot(*summaries));
}

int FindLiveMatchingSaveSlot() {
  const auto summaries = LiveSummaries();
  if (!summaries.has_value()) {
    return 0;
  }
  const auto slot = FindMatchingSaveSlot(*summaries, LiveSettingsImage());
  return slot.has_value() ? static_cast<int>(*slot) + 1 : 0;
}

int ParseLiveSaveFileNumber(const char* name) {
  if (name == nullptr) {
    return 0;
  }
  const std::span<const char, kDirectoryNameBytes> bytes{name,
                                                         kDirectoryNameBytes};
  const auto end = std::ranges::find(bytes, '\0');
  const auto number = ParseSaveFileNumber(std::string_view{bytes.begin(), end});
  if (!number.has_value()) {
    return 0;
  }
  return number->temporary ? -number->number : number->number;
}

int HasLiveChecksumError(const VS::Save::GameSaveImage* image,
                         int block_count) {
  if (image == nullptr || block_count < 0 ||
      block_count > static_cast<int>(kImageBlockCount)) {
    return kLiveFailure;
  }
  const auto blocks = static_cast<std::size_t>(block_count);
  const std::span<const std::byte> bytes{
      reinterpret_cast<const std::byte*>(image),
      std::max(blocks, kMinimumChecksumBlocks) * kBlockBytes};
  const auto error = HasChecksumError(bytes, blocks);
  return !error.has_value() || *error ? kLiveFailure : 0;
}

void DecodeLiveSaveBytes(std::uint32_t key, void* bytes, std::size_t count) {
  if (bytes == nullptr) {
    return;
  }
  DecodeSaveBytes(key, std::span{static_cast<std::byte*>(bytes), count});
}

int DeleteLiveRedundantTemporaryFiles(int channel) {
  const auto erased =
      DeleteRedundantTemporaryFiles(liveCard, PublishedDirectory(), channel);
  return erased.has_value() ? *erased : kEraseFailedMask;
}

int ScanLiveSaveDirectory(int port) {
  liveWorkspace.directory = CardDirectory{};
  const auto summaries = LiveSummaries();
  if (!summaries.has_value()) {
    return kLiveFailure;
  }
  CardDirectory directory;
  return ScanSaveDirectory(liveCard, directory, *summaries, port).has_value()
             ? 0
             : kLiveFailure;
}

int CreateLiveSaveFile(int port, int file_number) {
  return CreateSaveFile(liveCard, port, file_number).has_value()
             ? 0
             : kCreateFailed;
}

int AdvanceLiveCardReadiness(int begin_port) {
  return static_cast<int>(
      AdvanceCardReadiness(liveReadiness, liveCard, begin_port));
}

int AdvanceLiveTitleCardReadiness(int begin_port) {
  return static_cast<int>(
      AdvanceCardReadiness(liveTitleReadiness, liveCard, begin_port));
}

int ValidateAndApplyLiveLoadedSave(int apply) {
  const auto workspace = LiveWorkspace();
  if (!workspace.has_value()) {
    return kLiveFailure;
  }
  LiveSaveState state{LiveKeystream::kInterface, true};
  if (!ValidateAndApplyLoadedSave(state, workspace->incoming, apply != 0)) {
    return kLiveFailure;
  }
  if (apply != 0) {
    if (!state.CommitLoadedInventory()) return kLiveFailure;
  }
  return 0;
}

void PackageLiveGameSave(int target_file) {
  const auto workspace = LiveWorkspace();
  const auto summaries = LiveSummaries();
  if (!workspace.has_value() || !summaries.has_value()) {
    return;
  }
  LiveSaveState state{LiveKeystream::kInterface};
  if (!state.ValidateActionExport()) return;
  if (!state.StageLiveInventory()) return;
  state.StageLiveRooms();
  const auto result =
      PackageGameSave(state, *workspace, *summaries, target_file);
  state.CommitSettings();
  ReportPackageError(result);
}

int ReadLiveSaveStep(int request) {
  const auto workspace = LiveWorkspace();
  if (!workspace.has_value()) {
    return static_cast<int>(TransferStatus::kFailed);
  }
  TransferProgress progress = LoadProgress();
  SaveTransfer transfer{
      .card = liveCard,
      .progress = progress,
      .progress_counter = VS::Menu::Files::fileProgressCounter,
      .workspace = *workspace};
  const TransferStatus status = ReadSaveStep(liveRead, transfer, request);
  StoreProgress(progress);
  return static_cast<int>(status);
}

int WriteLiveSaveStep(int request) {
  const auto workspace = LiveWorkspace();
  if (!workspace.has_value()) {
    return static_cast<int>(TransferStatus::kFailed);
  }
  TransferProgress progress = LoadProgress();
  SaveTransfer transfer{
      .card = liveCard,
      .progress = progress,
      .progress_counter = VS::Menu::Files::fileProgressCounter,
      .workspace = *workspace};
  const TransferStatus status = WriteSaveStep(liveWrite, liveRead, transfer,
                                              PublishedDirectory(), request);
  StoreProgress(progress);
  return static_cast<int>(status);
}

int LoadLiveIntroSnapshotStep(int action) {
  LiveSaveState state{LiveKeystream::kInterface, true};
  const IntroSnapshotResult result =
      LoadIntroSnapshotStep(liveIntro, state, action);
  if (result == IntroSnapshotResult::kApplied) {
    if (!state.CommitLoadedInventory()) return kLiveFailure;
  }
  return result == IntroSnapshotResult::kPending ? 0 : 1;
}

std::uint32_t NextLiveTitleCipherBits(int bits) {
  return NextCipherBits(titleCipher, bits);
}

void PackageLiveClearSave(int target_file) {
  const auto workspace = LiveWorkspace();
  const auto summaries = LiveSummaries();
  if (!workspace.has_value() || !summaries.has_value()) {
    return;
  }
  LiveSaveState state{LiveKeystream::kTitleCipher};
  if (!state.ValidateActionExport()) return;
  if (!state.StageAshley()) return;
  if (!state.StageLiveInventory()) return;
  state.StageLiveRooms();
  const auto result =
      PackageClearSave(state, *workspace, *summaries, target_file);
  if (result) state.CommitClearedMisc();
  state.CommitSettings();
  ReportPackageError(result);
}

void ResetLiveCardWorkspace() {
  // Opening the workspace clears the images and summaries a save screen
  // starts from; the published directory and the last transfer's error
  // offset carry over, as the original's globals did.
  std::ranges::fill(liveWorkspace.images, std::byte{0});
  liveWorkspace.summaries = {};
  liveWorkspaceOpen = true;
}

void CloseLiveCardWorkspace() { liveWorkspaceOpen = false; }

VS::Save::CardFileInfoRecord* LiveCardSummary(int slot) {
  if (!liveWorkspaceOpen || slot < 0 || slot >= static_cast<int>(kSlotCount)) {
    return nullptr;
  }
  return &liveWorkspace.summaries.at(static_cast<std::size_t>(slot));
}

std::byte* LiveCardWorkspaceImage(std::size_t index) {
  const auto image = WorkspaceImage(index);
  return image ? image->data() : nullptr;
}

bool MoveLiveSaveImage(std::size_t to, std::size_t from) {
  const auto target = WorkspaceImage(to);
  const auto source = WorkspaceImage(from);
  if (!target || !source) {
    return false;
  }
  if (to != from) {
    std::ranges::copy(*source, target->begin());
  }
  return true;
}

bool LoadLiveWrittenSummary(int slot) {
  VS::Save::CardFileInfoRecord* const record = LiveCardSummary(slot);
  const auto written = WorkspaceImage(0);
  if (record == nullptr || !written) {
    return false;
  }
  std::memcpy(record, written->data() + kWrittenSummaryOffset, sizeof *record);
  DecodeLiveSaveBytes(record->key, &record->summary.base.slot_state,
                      sizeof *record - sizeof record->key);
  return true;
}

void ClearLiveCardDirectory() { liveWorkspace.directory = CardDirectory{}; }

std::int8_t LiveTransferErrorOffset() {
  return liveWorkspace.transfer_error_offset;
}
}  // namespace VS::Save::MemoryCard
