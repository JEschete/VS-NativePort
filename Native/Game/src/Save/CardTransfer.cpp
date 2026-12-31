#include "Save/CardTransfer.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

#include "Actors/RoomActorCache.hpp"
#include "Content/ConvertedRooms.hpp"
#include "Content/ConvertedZones.hpp"
#include "Content/DataStore.hpp"
#include "Content/SaveScreenAssets.hpp"
#include "Core/Log.hpp"
#include "Items/InventoryModel.hpp"
#include "Save/FileMenu.hpp"
#include "Save/MemoryCard/ActionUnlockCodec.hpp"
#include "Save/MemoryCard/CardImage.hpp"
#include "Save/MemoryCard/SaveImage.hpp"
#include "Save/NativeFilePresentation.hpp"
#include "Save/NativeFiles.hpp"
#include "Save/RuntimeSnapshot.hpp"
#include "State/GameClock.hpp"

namespace VS::Game::Save {
namespace {
namespace card = VS::Save::MemoryCard;
namespace fs = std::filesystem;
using Image = VS::Save::GameSaveImage;
using Store = Content::DataStore;
template <class T>
using Result = std::expected<T, std::string>;
using Summaries = std::array<std::byte, card::SummaryTable::extent>;
constexpr int kTileSize = 128;
constexpr int kQuarterTurn = 1024;
constexpr int kFacingShift = 6;
constexpr int kMaxEntryTile = 31;
static_assert(sizeof(Image) == card::kSaveImageBytes);

template <typename T>
auto Bytes(T& object) {
  static_assert(std::is_trivially_copyable_v<T>);
  return std::as_writable_bytes(std::span<T, 1>(&object, 1));
}

template <typename T, typename U>
void CopyRecord(T& target, const U& source) {
  static_assert(sizeof(T) == sizeof(U) && std::is_trivially_copyable_v<U>);
  std::ranges::copy(std::as_bytes(std::span<const U, 1>(&source, 1)),
                    Bytes(target).begin());
}

Result<std::unique_ptr<Image>> ReadImage(const card::CardImage& source,
                                         int file) {
  auto data = source.Read(file);
  if (!data) return std::unexpected(data.error());
  auto image = std::make_unique<Image>();
  std::ranges::copy(*data, Bytes(*image).begin());
  const auto checked = card::DecodeCardFile(Bytes(*image));
  if (!checked) {
    const auto error = checked.error();
    const auto reason = error == card::SaveImageError::kChecksumMismatch
                            ? "checksum mismatch"
                        : error == card::SaveImageError::kSignatureMismatch
                            ? "unsupported save version"
                            : "invalid room history";
    return std::unexpected(std::format("Card file {}: {}", file, reason));
  }
  const auto& base = image->protected_header.cipher_header.slot_header;
  if (static_cast<std::uint32_t>(base.slot_state) <
          card::kFirstInUseSlotState ||
      base.generation == 0) {
    return std::unexpected(
        std::format("Card file {}: invalid save identity", file));
  }
  return image;
}

Result<std::uint64_t> PlayTicks(State::PlayTime time) {
  if (time.frames < 0 || time.frames >= State::kFramesPerSecond ||
      time.seconds < 0 || time.seconds >= State::kSecondsPerMinute ||
      time.minutes < 0 || time.minutes >= State::kMinutesPerHour ||
      time.hours < 0 || time.hours > State::kMaxPlayTimeHours) {
    return std::unexpected("Invalid memory card play time");
  }
  return ((static_cast<std::uint64_t>(time.hours) * State::kMinutesPerHour +
           time.minutes) *
              State::kSecondsPerMinute +
          time.seconds) *
             State::kFramesPerSecond +
         time.frames;
}

void ReadRooms(Snapshot& state, const Image& image) {
  card::LegacySection rooms{};
  CopyRecord(rooms, image.recent_room_enemy_states);
  state.room_cache_slot = static_cast<std::uint32_t>(image.room_state_slot);
  for (std::size_t i = 0; i < rooms.size(); ++i) {
    const auto& from = rooms.at(i);
    auto& to = state.room_cache.at(i);
    to.recency = from.recency;
    to.zone = from.zone_id;
    to.map = from.map_id;
    to.next_slot = from.next_slot;
    std::ranges::transform(from.actor_states, to.actors.begin(),
                           Actors::FromLegacy);
  }
}

void ReadEntry(Document& document, const Image& image) {
  const auto& door = image.entry_door;
  auto& location = document.state.location;
  location.zone = door.destination_zone_id;
  location.room = door.destination_room_id;
  if (image.protected_header.summary.save_location ==
      card::kClearSaveLocation) {
    document.new_game_entry = door;
    return;
  }
  document.card_entry = door;
  location.floor_layer =
      static_cast<std::uint8_t>(door.tile_location.entry_surface);
  location.facing = door.entry_facing * kQuarterTurn;
  location.position = {door.entry_tile_x * kTileSize + kTileSize / 2, 0,
                       door.entry_tile_z * kTileSize + kTileSize / 2};
  location.previous_tile = {static_cast<std::uint8_t>(door.entry_tile_x),
                            static_cast<std::uint8_t>(door.entry_tile_z),
                            location.floor_layer};
  location.saved_placement = {
      location.previous_tile,
      static_cast<std::uint8_t>(door.entry_facing << kFacingShift)};
}

Result<NativeFileSummary> TransferSummary(Document& document,
                                          const Store& store,
                                          TransferDirection direction) {
  if (document.new_game_entry) return DescribeNativeFile(document);
  auto& location = document.state.location;
  auto id = Content::ZoneSlotRoomId(store, location.zone, location.room);
  if (!id) return std::unexpected(id.error());
  auto room = Content::LoadSaveRoom(store, *id);
  if (!room) return std::unexpected(room.error());
  if (direction == TransferDirection::kImport) {
    if (!room->environment) {
      return std::unexpected(*id + ": missing environment");
    }
    const auto scene = room->environment->area_map_scene;
    if (!std::in_range<std::uint16_t>(scene)) {
      return std::unexpected(*id + ": invalid area map scene");
    }
    location.scene = static_cast<std::uint16_t>(scene);
  }
  return DescribeNativeFile(document, &room->navigation);
}

Result<Document> ImportDocument(const Image& image, const Store& store) {
  Document document;
  auto& state = document.state;
  const auto time = PlayTicks(image.protected_header.summary.game_time);
  if (!time) return std::unexpected(time.error());
  state.play_ticks = *time;
  CopyRecord(state.script_flags, image.state_flags);
  CopyRecord(state.visits, image.map_status);
  state.score = image.score_data;
  state.arts = image.arts_status;
  state.settings = card::DecodeSettings(image.settings);
  state.ashley = State::DecodeCardAshley(image.ashley_snapshot).stats;
  ReadRooms(state, image);
  ReadEntry(document, image);
  auto unlocked = card::DecodeActionUnlocks(
      std::as_bytes(std::span(image.learned_actions)), *store.Actions());
  if (!unlocked) return std::unexpected(unlocked.error());
  state.learned_actions.assign(unlocked->begin(), unlocked->end());
  auto inventory = Items::InventoryModel::FromRecords(
      store.ItemsShared(), image.inventory, image.inventory_indices,
      Items::OrderImport::kCompact);
  if (!inventory) return std::unexpected("Carried items: " + inventory.error());
  auto storage = Items::InventoryModel::FromRecords(store.ItemsShared(),
                                                    image.container_data);
  if (!storage) return std::unexpected("Storage: " + storage.error());
  state.inventory = inventory->State();
  state.storage = storage->State();
  return document;
}

Result<void> Import(const CardTransfer& request, const card::CardImage& source,
                    const Store& store) {
  auto image = ReadImage(source, request.card_file);
  if (!image) return std::unexpected(image.error());
  auto document = ImportDocument(**image, store);
  if (!document) return std::unexpected(document.error());
  auto summary = TransferSummary(*document, store, request.direction);
  if (!summary) return std::unexpected(summary.error());
  auto files = Files::Open(request.saves);
  if (!files) return std::unexpected(files.error());
  const int slot = request.native_slot - 1;
  auto prior = files->Inspect(slot);
  if (!prior) return std::unexpected(prior.error());
  if (prior->status == FileStatus::kInvalid ||
      prior->status == FileStatus::kRecovered) {
    return std::unexpected(
        "Resolve the damaged native slot before replacing it: " +
        prior->message);
  }
  auto next = Menu::Files::NextFileGeneration(
      prior->document ? prior->document->generation : 0);
  if (!next) return std::unexpected("Native save generation limit reached");
  document->generation = *next;
  const auto now = std::chrono::system_clock::now().time_since_epoch();
  document->saved_unix_ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
  return files->Write(slot, *document,
                      request.overwrite ? VS::Save::WriteConsent::kNormal
                                        : VS::Save::WriteConsent::kCreateOnly);
}

Result<void> WriteRooms(Image& image, const Snapshot& state) {
  card::LegacySection rooms{};
  bool exact = true;
  for (std::size_t i = 0; i < rooms.size(); ++i) {
    auto& to = rooms.at(i);
    const auto& from = state.room_cache.at(i);
    to.recency = from.recency;
    to.zone_id = from.zone;
    to.map_id = from.map;
    to.next_slot = from.next_slot;
    std::ranges::transform(
        from.actors, to.actor_states.begin(),
        [&exact](const auto& actor) { return Actors::ToLegacy(actor, exact); });
  }
  if (!exact) {
    return std::unexpected("Room history exceeds the memory card format");
  }
  CopyRecord(image.recent_room_enemy_states, rooms);
  image.room_state_slot = static_cast<std::int32_t>(state.room_cache_slot);
  return {};
}

Result<Field::MpdDoorRecord> ExportEntry(const Document& document) {
  if (document.new_game_entry) return *document.new_game_entry;
  if (document.card_entry) return *document.card_entry;
  const auto& location = document.state.location;
  const int x = location.position[0] / kTileSize;
  const int z = location.position[2] / kTileSize;
  if (x > kMaxEntryTile || z > kMaxEntryTile) {
    return std::unexpected(
        "The native position is outside the card tile range");
  }
  Field::MpdDoorRecord entry{};
  entry.destination_zone_id = static_cast<std::uint8_t>(location.zone);
  entry.destination_room_id = static_cast<std::uint8_t>(location.room);
  entry.required_flag_id = location.scene;
  entry.tile_location.entry_surface = location.floor_layer;
  entry.entry_tile_x = static_cast<unsigned>(x);
  entry.entry_tile_z = static_cast<unsigned>(z);
  entry.entry_facing = static_cast<unsigned>(location.facing / kQuarterTurn);
  return entry;
}

Result<void> WriteState(Image& image, const Document& document,
                        const Store& store) {
  const auto& state = document.state;
  auto entry = ExportEntry(document);
  if (!entry) return std::unexpected(entry.error());
  image.entry_door = *entry;
  auto settings = card::EncodeSettings(state.settings);
  if (!settings) return std::unexpected(settings.error());
  image.settings = *settings;
  auto ashley =
      State::EncodeCardAshley({.stats = state.ashley, .reserved_dc = {}});
  if (!ashley) {
    return std::unexpected("Recovery timer exceeds the memory card format");
  }
  image.ashley_snapshot = *ashley;
  auto learned = card::EncodeActionUnlocks(
      {state.learned_actions.begin(), state.learned_actions.end()},
      *store.Actions());
  if (!learned) return std::unexpected(learned.error());
  CopyRecord(image.learned_actions, *learned);
  CopyRecord(image.state_flags, state.script_flags);
  CopyRecord(image.map_status, state.visits);
  image.arts_status = state.arts;
  image.score_data = state.score;
  auto carried = Items::InventoryModel::FromState(
      store.ItemsShared(), Items::kCarriedPolicy, state.inventory);
  if (!carried) return std::unexpected(carried.error());
  auto records = carried->ToInventoryRecords();
  if (!records) return std::unexpected(records.error());
  image.inventory = records->items;
  image.inventory_indices = records->order;
  auto storage = StorageInventory(state.storage);
  if (!storage) return std::unexpected(storage.error());
  auto container = storage->ToContainerRecords();
  if (!container) return std::unexpected(container.error());
  image.container_data = *container;
  return WriteRooms(image, state);
}

class ExportHost final : public card::SaveStateHost {
 public:
  ExportHost(Image& image, const Content::SaveScreenAssets& assets,
             const Document& document, int artwork, unsigned completion)
      : image_(image),
        assets_(assets),
        location_(document.new_game_entry
                      ? card::kClearSaveLocation
                      : static_cast<std::uint8_t>(artwork + 1)),
        completion_(static_cast<std::uint8_t>(completion)) {
    auto ticks = document.state.play_ticks;
    State::PlayTime time;
    time.frames = static_cast<std::int8_t>(ticks % State::kFramesPerSecond);
    ticks /= State::kFramesPerSecond;
    time.seconds = static_cast<std::int8_t>(ticks % State::kSecondsPerMinute);
    ticks /= State::kSecondsPerMinute;
    time.minutes = static_cast<std::int8_t>(ticks % State::kMinutesPerHour);
    time.hours = static_cast<std::int8_t>(ticks / State::kMinutesPerHour);
    time_ = State::PackPlayTime(time);
    cipher_.seed = static_cast<std::uint32_t>(document.saved_unix_ms) | 1U;
  }

  std::span<std::byte> Section(card::SaveSection section) override {
    const auto layout = card::LayoutOf(section);
    return Bytes(image_).subspan(layout.offset, layout.size);
  }
  std::uint32_t PlayTime() override { return time_; }
  void SetPlayTime(std::uint32_t time) override { time_ = time; }
  bool CaptureSnapshot() override { return false; }
  void SetSoundOutput(Input::SoundOutput) override {}
  std::uint8_t SaveLocation() override { return location_; }
  std::uint8_t MapCompletion() override { return completion_; }
  bool KeepsContainerData() override { return true; }
  std::uint32_t NextKeystreamBits(std::int32_t bits) override {
    return card::NextCipherBits(cipher_, bits);
  }
  std::span<const std::byte> FileIconPalette(std::int32_t index) override {
    return std::as_bytes(std::span(assets_.icon_palettes.at(index)));
  }
  std::span<const std::byte> FileIconBitmap(std::int32_t index) override {
    return assets_.icon_bitmaps.at(index);
  }

 private:
  Image& image_;
  const Content::SaveScreenAssets& assets_;
  std::uint8_t location_;
  std::uint8_t completion_;
  std::uint32_t time_ = 0;
  card::CipherState cipher_;
};

Result<Summaries> CardSummaries(const card::CardImage& target) {
  Summaries summaries{};
  for (int file = 1; file <= static_cast<int>(card::kSlotCount); ++file) {
    if (!target.HasFile(file)) continue;
    auto prior = ReadImage(target, file);
    if (!prior) return std::unexpected(prior.error());
    const auto& header = (*prior)->protected_header;
    if (header.cipher_header.slot_header.generation ==
        std::numeric_limits<std::uint32_t>::max()) {
      return std::unexpected("Card generation limit reached");
    }
    const auto offset = static_cast<std::size_t>(file - 1) * card::kRecordBytes;
    std::ranges::copy(std::as_bytes(std::span(&header, 1)),
                      std::span(summaries).subspan(offset).begin());
  }
  return summaries;
}

Result<void> WriteCardFile(const CardTransfer& request, card::CardImage& target,
                           const Store& store, Document& document) {
  if (target.HasFile(request.card_file) && !request.overwrite) {
    return std::unexpected(
        "Card file is occupied. Confirm replacement or choose another file.");
  }
  const auto summaries = CardSummaries(target);
  if (!summaries) return std::unexpected(summaries.error());
  auto image = std::make_unique<Image>();
  if (auto state = WriteState(*image, document, store); !state) {
    return state;
  }
  auto summary = TransferSummary(document, store, request.direction);
  if (!summary) return std::unexpected(summary.error());
  if (!store.Conversions() || !store.FieldLocations()) {
    return std::unexpected("Missing prepared save icons or field locations");
  }
  Content::SaveScreenAssets assets;
  if (auto icons = Content::LoadSaveScreenCompanions(
          store.Root(), *store.Conversions(), assets);
      !icons) {
    return std::unexpected(icons.error());
  }
  ExportHost host(*image, assets, document, summary->location_artwork,
                  FileMapCompletion(document.state.visits,
                                    store.FieldLocations()->Countable()));
  auto output = std::make_unique<Image>();
  auto packaged = card::PackageCardCopy(host, {Bytes(*output), Bytes(*image)},
                                        *summaries, request.card_file - 1);
  if (!packaged) return std::unexpected("Failed to package the card file");
  if (auto placed =
          target.Put(request.card_file, Bytes(*output), request.overwrite);
      !placed) {
    return placed;
  }
  auto verified = ReadImage(target, request.card_file);
  if (!verified) return std::unexpected(verified.error());
  return target.Commit(request.card);
}

Result<void> Export(const CardTransfer& request, card::CardImage& target,
                    const Store& store) {
  auto files = Files::Open(request.saves);
  if (!files) return std::unexpected(files.error());
  auto loaded = files->Load(request.native_slot - 1);
  if (!loaded) return std::unexpected(loaded.error());
  if (loaded->recovered) {
    return std::unexpected(
        "Recover this native save in game before exporting: " +
        loaded->recovery_reason);
  }
  return WriteCardFile(request, target, store, loaded->document);
}
}  // namespace

Result<std::array<bool, kTransferCardFiles>> CardSlots(const fs::path& path) {
  auto image = card::CardImage::Open(path);
  if (!image) return std::unexpected(image.error());
  std::array<bool, card::kSlotCount> slots{};
  for (std::size_t i = 0; i < slots.size(); ++i) {
    slots.at(i) = image->HasFile(static_cast<int>(i + 1));
  }
  return slots;
}

Result<std::array<bool, kTransferSlots>> NativeSlots(const fs::path& saves) {
  auto store = VS::Save::SaveStore::Open(saves);
  if (!store) return std::unexpected(store.error());
  std::array<bool, kTransferSlots> slots{};
  for (std::size_t i = 0; i < slots.size(); ++i) {
    auto present = store->SlotExists(static_cast<int>(i));
    if (!present) return std::unexpected(present.error());
    slots.at(i) = *present;
  }
  return slots;
}

namespace {
Result<void> CheckSelection(const CardTransfer& request) {
  if (request.native_slot < 1 || request.native_slot > kTransferSlots ||
      request.card_file < 1 ||
      request.card_file > static_cast<int>(card::kSlotCount)) {
    return std::unexpected(
        "Select a native slot from 1 to 99 and a card file from 1 to 5.");
  }
  if (request.saves.empty() || request.data.empty()) {
    return std::unexpected(
        "Select the native saves and prepared assets folders.");
  }
  if (request.direction != TransferDirection::kImport &&
      request.direction != TransferDirection::kExport) {
    return std::unexpected("Unknown save transfer direction.");
  }
  const auto extension = request.card.extension().wstring();
  if (_wcsicmp(extension.c_str(), L".srm") != 0 &&
      _wcsicmp(extension.c_str(), L".mcd") != 0) {
    return std::unexpected("Select a raw .srm or .mcd memory card.");
  }
  return {};
}
}  // namespace

Result<bool> ConfirmCardDestination(
    CardTransfer& request, const std::function<bool(const std::string&)>& ask) {
  request.overwrite = false;
  if (auto valid = CheckSelection(request); !valid) {
    return std::unexpected(valid.error());
  }
  const bool importing = request.direction == TransferDirection::kImport;
  const auto& path = importing ? request.saves : request.card;
  std::error_code error;
  if (!fs::exists(path, error)) {
    if (error) {
      return std::unexpected("Cannot inspect destination: " + error.message());
    }
    return true;
  }
  if (importing) {
    const auto slots = NativeSlots(path);
    if (!slots) return std::unexpected(slots.error());
    if (!slots->at(request.native_slot - 1)) return true;
    request.overwrite = ask(std::format(
        "Overwrite native slot {} with card file {}?\n\n"
        "The current native save will replace this slot's .bak backup.",
        request.native_slot, request.card_file));
  } else {
    const auto slots = CardSlots(path);
    if (!slots) return std::unexpected(slots.error());
    if (!slots->at(request.card_file - 1)) return true;
    request.overwrite = ask(std::format(
        "Overwrite card file {} with native slot {}?\n\n"
        "The current memory card will be backed up beside the card file.",
        request.card_file, request.native_slot));
  }
  return request.overwrite;
}

namespace {
Result<card::CardImage> OpenTransferCard(const CardTransfer& request) {
  std::error_code error;
  const bool exists = fs::exists(request.card, error);
  if (error) {
    return std::unexpected("Cannot inspect memory card: " + error.message());
  }
  const bool importing = request.direction == TransferDirection::kImport;
  if (!exists && !importing) return card::CardImage::Blank();
  return card::CardImage::Open(request.card);
}

Result<void> CopyFailure(std::string message, std::string_view detail) {
  Core::LogWarn("card.transfer", "{}: {}", message, detail);
  return std::unexpected(std::move(message));
}
}  // namespace

Result<void> CopyCardFile(const fs::path& saves, FileInfo& selection, bool srm,
                          int card_file) {
  const auto* store = Store::Get();
  if (!store || store->IsSaveTransfer() || !store->Actions() ||
      !store->ItemsShared()) {
    return CopyFailure("Missing game data", "No live transfer catalogs");
  }
  const bool importing = selection.status == FileStatus::kEmpty;
  if ((!importing && selection.status != FileStatus::kValid) ||
      importing == selection.document.has_value() || selection.slot < 0 ||
      selection.slot >= kTransferSlots) {
    return CopyFailure("Unavailable slot",
                       "Cannot transfer the selected preview");
  }
  const CardTransfer request{
      .direction =
          importing ? TransferDirection::kImport : TransferDirection::kExport,
      .card = saves / (srm ? "transfer.srm" : "transfer.mcd"),
      .saves = saves,
      .data = store->Root(),
      .native_slot = selection.slot + 1,
      .card_file = card_file};
  if (const auto valid = CheckSelection(request); !valid) {
    return CopyFailure("Invalid selection", valid.error());
  }
  auto image = OpenTransferCard(request);
  if (!image) return CopyFailure("Cannot read card", image.error());
  if (image->HasFile(card_file) != importing) {
    return CopyFailure(importing ? "Card file empty" : "Card file in use",
                       "Select a different card file");
  }
  const auto copied =
      importing ? Import(request, *image, *store)
                : WriteCardFile(request, *image, *store, *selection.document);
  if (!copied) {
    return CopyFailure(importing ? "Import failed" : "Export failed",
                       copied.error());
  }
  Core::LogInfo("card.transfer", "{} native slot {} card {} file {}",
                importing ? "Imported" : "Exported", request.native_slot,
                srm ? "SRM" : "MCD", card_file);
  return {};
}

Result<void> TransferSave(const CardTransfer& request) {
  if (auto valid = CheckSelection(request); !valid) {
    return valid;
  }
  const bool importing = request.direction == TransferDirection::kImport;
  auto image = OpenTransferCard(request);
  if (!image) return std::unexpected(image.error());
  if (importing && !image->HasFile(request.card_file)) {
    return std::unexpected("The selected card file is empty.");
  }
  Store::ScopedOverride restore;
  if (auto opened = restore.OpenSaveTransfer(request.data); !opened) {
    return std::unexpected("Open prepared assets: " + opened.error());
  }
  const auto* store = Store::Get();
  if (!store) return std::unexpected("Missing transfer data store.");
  return importing ? Import(request, *image, *store)
                   : Export(request, *image, *store);
}
}  // namespace VS::Game::Save
