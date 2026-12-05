// Hand-maintained (tools/port/owned.csv).
#include "Field/RoomLoading.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "Content/RoomGameplay.hpp"
#include "Field/RoomEffectsCore.hpp"
#include "Render/TimImage.hpp"

namespace VS::Field {
namespace {
using room_effects::Fits;
using room_effects::Load;
using room_effects::Store;

constexpr std::size_t kWordBytes = 4;
constexpr std::size_t kHalfwordBytes = 2;

// The zone file header (ZoneFileHeader).
constexpr std::size_t kZoneRoomFilesOffsetAt = 0x00;
constexpr std::size_t kZoneRoomFilesSizeAt = 0x04;
constexpr std::size_t kZoneEnemiesOffsetAt = 0x08;
constexpr std::size_t kZoneTexturesOffsetAt = 0x10;
constexpr std::size_t kZoneMusicIdAt = 0x18;
static_assert(offsetof(ZoneFileHeader, room_files_offset) ==
              kZoneRoomFilesOffsetAt);
static_assert(offsetof(ZoneFileHeader, room_files_size) ==
              kZoneRoomFilesSizeAt);
static_assert(offsetof(ZoneFileHeader, enemies_offset) == kZoneEnemiesOffsetAt);
static_assert(offsetof(ZoneFileHeader, textures_offset) ==
              kZoneTexturesOffsetAt);
static_assert(offsetof(ZoneFileHeader, music_id) == kZoneMusicIdAt);

// The enemy section: the count, then the ZUD files.
constexpr std::size_t kZoneEnemyFilesAt = 4;
// A disc file entry: its sector, then its byte size.
constexpr std::size_t kFileEntrySizeAt = 4;

// The texture section: four table sizes, then the tables.
constexpr std::size_t kTextureTableCount = 4;
constexpr std::size_t kTextureTablesAt = kTextureTableCount * kWordBytes;

// The room file header (VS::Field::MpdHeader): word offsets, then halfword
// sizes for the first four sections and word sizes for the last two.
constexpr std::size_t kRoomSectionsOffsetAt = 0x00;
constexpr std::size_t kClearedOffsetAt = 0x08;
constexpr std::size_t kClearedSizeAt = 0x0C;
constexpr std::size_t kScriptOffsetAt = 0x10;
constexpr std::size_t kScriptSizeAt = 0x14;
constexpr std::size_t kDoorOffsetAt = 0x18;
constexpr std::size_t kDoorSizeAt = 0x1C;
constexpr std::size_t kEnemyOffsetAt = 0x20;
constexpr std::size_t kEnemySizeAt = 0x24;
constexpr std::size_t kLootOffsetAt = 0x28;
constexpr std::size_t kLootSizeAt = 0x2C;

// The placement tests (146C.c:14936-15016): the scene test reads script
// flags 1 and 2, the flag test flag 0x82, and the stat test Ashley's hit
// points or the placement's stat flag.
constexpr int kSceneFirstFlag = 1;
constexpr int kSceneSecondFlag = 2;
constexpr int kPlacementFlag = 0x82;
constexpr std::uint32_t kObjectFlagMask = 0x3FF;

// The enemy spawn flags (146C.c:15020-15036) of each disposition.
constexpr int kPeacefulSpawnFlags = 6;
constexpr int kNeutralSpawnFlags = 0;
constexpr int kHostileSpawnFlags = 1;
constexpr int kRetainAfterDefeatSpawnFlag = 0x80;

// An object's material code takes bits 2-4 of its material, above the facing
// quadrant.
constexpr unsigned kObjectMaterialShift = 2;
constexpr std::uint32_t kFacingQuadrantMask = 3;

// The collision map header (VS::Field::MpdCollisionHeader).
constexpr std::size_t kCollisionWidthAt = 0;
constexpr std::size_t kCollisionHeightAt = 2;
constexpr std::size_t kCollisionCellCountAt = 6;

// The collision map's packed dimensions: the width in tile units (16 per
// tile) in the low half, the rows in the top 12 bits. The original's
// rounded shift divides toward zero.
constexpr std::uint32_t kDimensionWidthMask = 0xFFFF;
constexpr std::uint32_t kTileUnits = 16;
constexpr int kDimensionRowsUnit = 0x100000;
// The room record the field loads its room into.
constexpr int kCurrentRoomOwner = 0;
// The entrance facing quadrants that take a step (0-3): even ones step along
// x, odd ones along z.
constexpr std::uint8_t kFacingQuadrants = 4;

// The room enemy memory's most recent room.
constexpr std::uint8_t kMostRecentRoom = 4;
// The raised camera's room (zone 27, room 1).
constexpr int kRaisedCameraZone = 27;
constexpr int kRaisedCameraRoom = 1;
// The screen transition steps a room starts with
// (VS::Field::screenTransitionStep).
constexpr int kFadeInTransitionEffect = 3;
constexpr int kFadeInStartStep = 0;
constexpr int kCoverStep = 3;
constexpr int kExploringStep = 4;

[[nodiscard]] std::int32_t LoadWord(std::span<const std::byte> bytes,
                                    std::size_t offset) {
  return Load<std::int32_t>(bytes, offset);
}

[[nodiscard]] std::uint16_t LoadHalfword(std::span<const std::byte> bytes,
                                         std::size_t offset) {
  return Load<std::uint16_t>(bytes, offset);
}

[[nodiscard]] std::span<const std::byte> Section(
    std::span<const std::byte> file, const ByteRange& range) {
  return file.subspan(range.offset, range.bytes);
}

// A section from `offset` to the file's end; nothing when the offset is
// negative or past the end.
[[nodiscard]] std::optional<ByteRange> RangeToEnd(std::size_t file_bytes,
                                                  std::int32_t offset) {
  if (offset < 0 || static_cast<std::size_t>(offset) > file_bytes) {
    return std::nullopt;
  }
  const auto start = static_cast<std::size_t>(offset);
  return ByteRange{.offset = start, .bytes = file_bytes - start};
}

// A sized section; an empty one is empty wherever its offset points, since
// no reader follows it.
[[nodiscard]] std::optional<ByteRange> SizedRange(std::size_t file_bytes,
                                                  std::int32_t offset,
                                                  std::int64_t bytes) {
  if (bytes == 0) {
    return ByteRange{};
  }
  if (offset < 0 || bytes < 0 ||
      !Fits(file_bytes, static_cast<std::size_t>(offset),
            static_cast<std::size_t>(bytes))) {
    return std::nullopt;
  }
  return ByteRange{.offset = static_cast<std::size_t>(offset),
                   .bytes = static_cast<std::size_t>(bytes)};
}

[[nodiscard]] std::vector<Content::DiscFileExtent> DecodeFileEntries(
    std::span<const std::byte> entries, std::size_t count) {
  std::vector<Content::DiscFileExtent> files;
  files.reserve(count);
  for (std::size_t index = 0; index < count; ++index) {
    const std::size_t at = index * kRoomFileEntryBytes;
    files.push_back({.sector = LoadWord(entries, at),
                     .bytes = LoadWord(entries, at + kFileEntrySizeAt)});
  }
  return files;
}
}  // namespace

// --- Reading the zone and room files

void QueueFileRead(RoomFileReadHost& host, LoadedFile file,
                   Content::DiscFileExtent extent, RoomLoadDiagnostic pending,
                   RoomLoadDiagnostic held) {
  if (host.ReadPending(file)) {
    host.Diagnostic(pending);
  }
  if (host.DataHeld(file)) {
    host.Diagnostic(held);
  }
  host.BeginRead(file, extent);
}

bool AwaitFileRead(RoomFileReadHost& host, LoadedFile file) {
  for (;;) {
    const DiscReadState state = host.PollRead(file);
    if (state == DiscReadState::kLoaded) {
      break;
    }
    if (state == DiscReadState::kFailed) {
      host.ReleaseRead(file);
      host.FreeLoadedData(file);
      host.Refuse(file == LoadedFile::kZone ? RoomLoadRefusal::kZoneReadFailed
                                            : RoomLoadRefusal::kRoomReadFailed,
                  0);
      return false;
    }
    host.UpdateWhileLoading();
  }
  host.ReleaseRead(file);
  return true;
}

// --- The zone file

std::optional<ZoneFileLayout> DecodeZoneFile(std::span<const std::byte> file) {
  if (file.size() < kZoneHeaderBytes) {
    return std::nullopt;
  }
  const auto room_files =
      SizedRange(file.size(), LoadWord(file, kZoneRoomFilesOffsetAt),
                 LoadWord(file, kZoneRoomFilesSizeAt));
  const auto enemies =
      RangeToEnd(file.size(), LoadWord(file, kZoneEnemiesOffsetAt));
  const auto textures =
      RangeToEnd(file.size(), LoadWord(file, kZoneTexturesOffsetAt));
  if (!room_files || !enemies || !textures) {
    return std::nullopt;
  }
  return ZoneFileLayout{.room_files = *room_files,
                        .enemies = *enemies,
                        .textures = *textures,
                        .music_id = LoadWord(file, kZoneMusicIdAt)};
}

std::vector<Content::DiscFileExtent> DecodeRoomFileTable(
    std::span<const std::byte> table) {
  return DecodeFileEntries(table, table.size() / kRoomFileEntryBytes);
}

std::optional<ZoneEnemyTables> DecodeZoneEnemyTables(
    std::span<const std::byte> section) {
  if (section.size() < kWordBytes) {
    return std::nullopt;
  }
  const std::int32_t count = LoadWord(section, 0);
  if (count < 0) {
    return std::nullopt;
  }
  const auto templates_at =
      kZoneEnemyFilesAt +
      (static_cast<std::size_t>(count) * kRoomFileEntryBytes);
  const auto template_bytes =
      static_cast<std::size_t>(count) * kZoneEnemyTemplateBytes;
  if (!Fits(section.size(), templates_at, template_bytes)) {
    return std::nullopt;
  }
  return ZoneEnemyTables{
      .zud_files = DecodeFileEntries(section.subspan(kZoneEnemyFilesAt),
                                     static_cast<std::size_t>(count)),
      .templates = section.subspan(templates_at, template_bytes)};
}

void LoadZoneRoomFileTable(ZoneTableHost& host,
                           std::span<const std::byte> table) {
  if (table.empty()) {
    host.Diagnostic(RoomLoadDiagnostic::kEmptyRoomFileTable);
  }
  host.StoreRoomFiles(DecodeRoomFileTable(table));
}

void LoadZoneEnemyTemplates(ZoneTableHost& host,
                            std::span<const std::byte> section) {
  const auto tables = DecodeZoneEnemyTables(section);
  if (!tables) {
    host.Refuse(RoomLoadRefusal::kMalformedZoneEnemies, 0);
    host.StoreZoneEnemies({}, {});
    return;
  }
  host.StoreZoneEnemies(tables->zud_files, tables->templates);
}
namespace {
// A palette TIM's lines in the room palette rows; lines outside the rows
// are passed over.
void CopyPaletteRows(ZoneTextureHost& host, std::span<const std::byte> pixels,
                     const Render::ScreenRect& area) {
  const auto line_bytes = static_cast<std::size_t>(area.width) * kHalfwordBytes;
  std::size_t at = 0;
  for (int line = area.y; line < area.y + area.height; ++line) {
    const int row = line - kZonePaletteLine;
    if (row >= 0 && row < kZonePaletteRows) {
      host.CopyPaletteRow(pixels.subspan(at, line_bytes),
                          {.row = row,
                           .first_color = area.x - kZonePaletteColumn,
                           .colors = area.width});
    }
    at += line_bytes;
  }
}

void UploadZoneTexture(ZoneTextureHost& host,
                       std::span<const std::byte> tim_bytes) {
  const auto tim = Render::ParseTim(tim_bytes);
  if (!tim) {
    return;
  }
  const Render::TimBlock& image = tim->image;
  const auto pixels = tim_bytes.subspan(image.pixel_offset, image.pixel_bytes);
  if (image.area.x >= kZonePaletteColumn) {
    CopyPaletteRows(host, pixels, image.area);
    return;
  }
  Render::ScreenRect area = image.area;
  area.x = static_cast<std::int16_t>(area.x - kZoneTextureColumnShift);
  area.y = static_cast<std::int16_t>(area.y + kZoneTextureLineShift);
  host.UploadImage(area, pixels);
}

// decomp: BATTLE.PRG finishLoadZnd (src/BATTLE/BATTLE.PRG/146C.c:14697-14755;
// was _finishLoadZnd)
void SwitchZoneMusic(ZoneLoadHost& host, int music_id) {
  host.StopAndFreeCurrentMusic();
  for (int slot = 1; slot <= kZoneMusicSlots; ++slot) {
    host.FreeMusicSlot(slot);
  }
  host.SetMusicSlot(0);
  if (music_id != 0) {
    host.LoadWaveBank(music_id);
    host.SetMusicSlot(host.LoadMusicSlot(music_id, kZoneMusicTargetSlot));
  }
}
}  // namespace

void UploadZoneTextures(ZoneTextureHost& host,
                        std::span<const std::byte> section) {
  if (section.size() < kTextureTablesAt) {
    host.Refuse(RoomLoadRefusal::kMalformedZoneTextures, 0);
    return;
  }
  const std::int32_t first_table_bytes = LoadWord(section, 0);
  if (first_table_bytes <= 0) {
    return;
  }
  const auto table_bytes = static_cast<std::size_t>(first_table_bytes);
  if (table_bytes < kWordBytes ||
      !Fits(section.size(), kTextureTablesAt, table_bytes)) {
    host.Refuse(RoomLoadRefusal::kMalformedZoneTextures, 0);
    return;
  }
  const auto table = section.subspan(kTextureTablesAt, table_bytes);
  const std::int32_t count = LoadWord(table, 0);
  std::size_t at = kWordBytes;
  for (std::int32_t index = 0; index < count; ++index) {
    if (!Fits(table.size(), at, kWordBytes)) {
      host.Refuse(RoomLoadRefusal::kMalformedZoneTextures, index);
      return;
    }
    const std::int32_t tim_size = LoadWord(table, at);
    at += kWordBytes;
    const std::size_t advance =
        tim_size < 0
            ? 0
            : (static_cast<std::size_t>(tim_size) / kWordBytes) * kWordBytes;
    if (tim_size < 0 || !Fits(table.size(), at, advance)) {
      host.Refuse(RoomLoadRefusal::kMalformedZoneTextures, index);
      return;
    }
    UploadZoneTexture(host, table.subspan(at));
    at += advance;
  }
}

bool QueueZoneLoad(ZoneLoadHost& host, int zone_id) {
  if (zone_id < 0 || zone_id >= kZoneCount) {
    host.Refuse(RoomLoadRefusal::kZoneId, zone_id);
    return false;
  }
  QueueFileRead(host, LoadedFile::kZone, host.ZoneFile(zone_id),
                RoomLoadDiagnostic::kZoneReadPending,
                RoomLoadDiagnostic::kZoneDataHeld);
  if (host.MusicFadeEnabled() &&
      host.CurrentMusicId() != host.ZoneMusicId(zone_id)) {
    host.FadeOutCurrentMusic();
  }
  return true;
}

void FinishZoneLoad(ZoneLoadHost& host, int zone_id) {
  if (!host.ReadPending(LoadedFile::kZone) && !QueueZoneLoad(host, zone_id)) {
    return;
  }
  if (!AwaitFileRead(host, LoadedFile::kZone)) {
    return;
  }
  if (host.SceneTimerResetScope() == SceneTimerScope::kZone) {
    host.ResetSceneTimer();
  }
  const auto file = host.LoadedData(LoadedFile::kZone);
  const auto layout = DecodeZoneFile(file);
  if (!layout) {
    host.Refuse(RoomLoadRefusal::kMalformedZoneFile, zone_id);
    host.FreeLoadedData(LoadedFile::kZone);
    return;
  }
  LoadZoneEnemyTemplates(host, Section(file, layout->enemies));
  UploadZoneTextures(host, Section(file, layout->textures));
  LoadZoneRoomFileTable(host, Section(file, layout->room_files));
  const int music_id = layout->music_id;
  host.FreeLoadedData(LoadedFile::kZone);

  if (!host.NativeResumePending()) {
    host.ResetZoneScriptFlags(host.GameEntryMode() == kNewGameEntryMode);
  }
  if (host.CurrentMusicId() != music_id && host.MusicFadeEnabled()) {
    SwitchZoneMusic(host, music_id);
  }
  host.FinishZoneMusic(music_id);
}

void ReleaseZoneData(ZoneReleaseHost& host) {
  host.ReleaseZoneEventResources();
  host.FreeZoneTables();
}

int ZoneSoundFileId(int zone_music_id) { return zone_music_id; }

// --- Room placements

namespace {
using Content::RoomEnemyPlacement;
using Content::RoomObjectPlacement;
using Content::RoomPlacement;

[[nodiscard]] bool SceneTestPasses(Content::RoomSceneTest test,
                                   const PlacementTestHost& host) {
  switch (test) {
    case Content::RoomSceneTest::kFlag1Clear:
      return host.ScriptFlag(kSceneFirstFlag) == 0;
    case Content::RoomSceneTest::kFlag1Set:
      return host.ScriptFlag(kSceneFirstFlag) == 1;
    case Content::RoomSceneTest::kFlag2Set:
      return host.ScriptFlag(kSceneSecondFlag) == 1;
    case Content::RoomSceneTest::kNone:
      break;
  }
  return true;
}

[[nodiscard]] bool FlagTestPasses(const RoomEnemyPlacement& enemy,
                                  const PlacementTestHost& host) {
  const auto flag = [&host] {
    return std::uint32_t{host.ScriptFlag(kPlacementFlag)};
  };
  switch (enemy.flag_test) {
    case Content::RoomFlagTest::kEqual:
      return flag() == enemy.flag_value;
    case Content::RoomFlagTest::kAtMost:
      return flag() <= enemy.flag_value;
    case Content::RoomFlagTest::kAtLeast:
      return flag() >= enemy.flag_value;
    case Content::RoomFlagTest::kNone:
      break;
  }
  return true;
}

[[nodiscard]] bool StatTestPasses(const RoomEnemyPlacement& enemy,
                                  const PlacementTestHost& host) {
  const auto hp = [&host] {
    return static_cast<std::int64_t>(host.AshleyCurrentHp());
  };
  const auto flag = [&host, &enemy] {
    return std::uint32_t{host.ScriptFlag(static_cast<int>(enemy.stat_flag))};
  };
  const auto value = static_cast<std::int64_t>(enemy.stat_value);
  switch (enemy.stat_test) {
    case Content::RoomStatTest::kHpAtMost:
      return hp() <= value;
    case Content::RoomStatTest::kHpAtLeast:
      return hp() >= value;
    case Content::RoomStatTest::kFlagEqual:
      return flag() == enemy.stat_value;
    case Content::RoomStatTest::kFlagAtMost:
      return flag() <= enemy.stat_value;
    case Content::RoomStatTest::kFlagAtLeast:
      return flag() >= enemy.stat_value;
    case Content::RoomStatTest::kNone:
      break;
  }
  return true;
}

// The slot a placement names, which the free slot searches pass over; an
// object without one names kAnyObjectSlot.
[[nodiscard]] std::uint32_t NamedSlot(const RoomPlacement& placement) {
  if (const auto* enemy = std::get_if<RoomEnemyPlacement>(&placement)) {
    return enemy->slot;
  }
  return std::get<RoomObjectPlacement>(placement).slot.value_or(kAnyObjectSlot);
}

// The actor slots the room's placements name, which the free slot searches
// pass over, plus the second bodies already given.
using ReservedSlots = std::array<bool, kRoomActorSlots>;

enum class SlotChoice : std::uint8_t { kChosen, kNoFreeSlot, kRefused };

struct EnemySlot {
  SlotChoice choice = SlotChoice::kChosen;
  int slot = 0;
};

[[nodiscard]] bool SlotFree(const RoomActorSpawnHost& host,
                            const ReservedSlots& reserved, int slot) {
  return !host.ActorSlotOccupied(slot) &&
         !reserved.at(static_cast<std::size_t>(slot));
}

// The first free enemy slot (2-9) whose second body's slot, when it has
// one, is free too; that slot is reserved.
[[nodiscard]] EnemySlot FirstFreeEnemySlot(const RoomActorSpawnHost& host,
                                           ReservedSlots& reserved,
                                           bool secondary) {
  for (int slot = kFirstRoomActorSlot; slot < kRoomEnemySlotEnd; ++slot) {
    if (!SlotFree(host, reserved, slot)) {
      continue;
    }
    if (secondary) {
      const int body = slot + kSecondaryBodySlotOffset;
      if (!SlotFree(host, reserved, body)) {
        continue;
      }
      reserved.at(static_cast<std::size_t>(body)) = true;
    }
    return {.choice = SlotChoice::kChosen, .slot = slot};
  }
  return {.choice = SlotChoice::kNoFreeSlot};
}

// decomp: BATTLE.PRG func_80089114 (src/BATTLE/BATTLE.PRG/146C.c:14772-15008)
[[nodiscard]] EnemySlot ChooseEnemySlot(RoomActorSpawnHost& host,
                                        ReservedSlots& reserved,
                                        std::uint32_t named, bool secondary) {
  if (named == 0) {
    return FirstFreeEnemySlot(host, reserved, secondary);
  }
  const auto slot = static_cast<int>(named);
  if (named >= kRoomActorSlots ||
      (secondary && slot + kSecondaryBodySlotOffset >= kRoomActorSlots)) {
    host.Refuse(RoomLoadRefusal::kActorSlot, slot);
    return {.choice = SlotChoice::kRefused, .slot = slot};
  }
  if (secondary) {
    const int body = slot + kSecondaryBodySlotOffset;
    if (!SlotFree(host, reserved, body)) {
      return {.choice = SlotChoice::kNoFreeSlot, .slot = slot};
    }
    reserved.at(static_cast<std::size_t>(body)) = true;
  }
  return {.choice = SlotChoice::kChosen, .slot = slot};
}

// False when no slot is free, which ends the spawning.
bool SpawnEnemyPlacement(RoomActorSpawnHost& host, ReservedSlots& reserved,
                         const RoomEnemyPlacement& enemy, std::size_t index) {
  const bool templated = enemy.enemy != Content::kRoomUntemplatedEnemy;
  const auto templates =
      static_cast<std::uint32_t>(std::max(host.ZoneEnemyCount(), 0));
  if (templated && enemy.enemy >= templates) {
    host.Refuse(RoomLoadRefusal::kEnemyTemplate, static_cast<int>(index));
    return true;
  }
  if (templated && index >= kRoomPlacementIndexEnd) {
    host.Refuse(RoomLoadRefusal::kPlacementIndex, static_cast<int>(index));
    return true;
  }
  const bool secondary =
      enemy.enemy < templates &&
      host.TemplateUsesSecondaryBody(static_cast<int>(enemy.enemy));
  const EnemySlot slot = ChooseEnemySlot(host, reserved, enemy.slot, secondary);
  if (slot.choice == SlotChoice::kNoFreeSlot) {
    host.Diagnostic(RoomLoadDiagnostic::kNoFreeActorSlot);
    host.FreeCachedZud();
    return false;
  }
  if (slot.choice == SlotChoice::kRefused ||
      !EnemyPlacementVisible(enemy, host.PlacementHidden(index), host)) {
    return true;
  }
  const int flags = EnemySpawnFlags(enemy);
  if (templated) {
    host.SpawnEnemy(slot.slot, index, enemy, flags);
    return true;
  }
  host.SpawnUntemplatedEnemy(
      slot.slot,
      {.tile_x = static_cast<std::uint8_t>(enemy.tile_x),
       .surface = static_cast<std::uint8_t>(enemy.surface),
       .tile_z = static_cast<std::uint8_t>(enemy.tile_z),
       .facing = static_cast<std::uint8_t>(enemy.facing_quadrant *
                                           kFacingQuadrantUnits)},
      flags);
  return true;
}

// False when no slot is free, which ends the spawning.
bool SpawnObjectPlacement(RoomActorSpawnHost& host,
                          const ReservedSlots& reserved,
                          const RoomObjectPlacement& object) {
  if (!ObjectPlacementVisible(object, host)) {
    return true;
  }
  int slot = kRoomActorSlots;
  const std::optional<std::uint32_t> named = object.slot;
  if (named.has_value()) {
    if (*named >= kRoomActorSlots) {
      host.Refuse(RoomLoadRefusal::kActorSlot, static_cast<int>(*named));
      return true;
    }
    slot = static_cast<int>(*named);
  } else {
    for (int free = kFirstRoomActorSlot; free < kRoomActorSlots; ++free) {
      if (SlotFree(host, reserved, free)) {
        slot = free;
        break;
      }
    }
    if (slot == kRoomActorSlots) {
      host.Diagnostic(RoomLoadDiagnostic::kNoFreeActorSlot);
      return false;
    }
  }
  // The object's surface and facing quadrant fill the placement's surface and
  // facing bytes (146C.c:14969-14970).
  const Actors::SpawnPlacement at{
      .tile_x = static_cast<std::uint8_t>(object.tile_x),
      .surface = static_cast<std::uint8_t>(object.surface),
      .tile_z = static_cast<std::uint8_t>(object.tile_z),
      .facing = static_cast<std::uint8_t>(object.facing_quadrant *
                                          kFacingQuadrantUnits)};
  host.SpawnObject(
      slot, static_cast<int>(object.model), at,
      static_cast<int>((object.material << kObjectMaterialShift) |
                       (object.facing_quadrant & kFacingQuadrantMask)));
  return true;
}

void RememberHiddenFlags(RoomActorSpawnHost& host) {
  const std::size_t count =
      std::min(host.Placements().size(), kRememberedHiddenFlags);
  for (std::size_t index = 0; index < count; ++index) {
    host.RememberHidden(static_cast<int>(index), host.PlacementHidden(index));
  }
}
}  // namespace

bool EnemyPlacementVisible(const RoomEnemyPlacement& enemy, std::uint8_t hidden,
                           const PlacementTestHost& host) {
  return hidden == 0 && SceneTestPasses(enemy.scene_test, host) &&
         FlagTestPasses(enemy, host) && StatTestPasses(enemy, host);
}

int EnemySpawnFlags(const RoomEnemyPlacement& enemy) {
  int flags = kPeacefulSpawnFlags;
  switch (enemy.disposition) {
    case Content::RoomDisposition::kNeutral:
      flags = kNeutralSpawnFlags;
      break;
    case Content::RoomDisposition::kHostile:
      flags = kHostileSpawnFlags;
      break;
    case Content::RoomDisposition::kPeaceful:
      break;
  }
  if (enemy.retain_after_defeat) {
    flags |= kRetainAfterDefeatSpawnFlag;
  }
  return flags;
}

bool ObjectPlacementVisible(const RoomObjectPlacement& object,
                            const PlacementTestHost& host) {
  const std::uint32_t value =
      host.ScriptFlag(static_cast<int>(object.flag & kObjectFlagMask));
  return value >= object.flag_min && value <= object.flag_max;
}

void SpawnRoomActors(RoomActorSpawnHost& host) {
  const std::span<const RoomPlacement> placements = host.Placements();
  if (placements.empty()) {
    return;
  }
  ReservedSlots reserved{};
  for (const RoomPlacement& placement : placements) {
    const std::uint32_t named = NamedSlot(placement);
    if (named < kRoomActorSlots) {
      reserved.at(named) = true;
    }
  }
  for (std::size_t index = 0; index < placements.size(); ++index) {
    const RoomPlacement& placement = placements[index];
    const auto* enemy = std::get_if<RoomEnemyPlacement>(&placement);
    const bool spawning =
        enemy != nullptr
            ? SpawnEnemyPlacement(host, reserved, *enemy, index)
            : SpawnObjectPlacement(host, reserved,
                                   std::get<RoomObjectPlacement>(placement));
    if (!spawning) {
      return;
    }
  }
  RememberHiddenFlags(host);
  host.FreeCachedZud();
}

// --- Ashley's entrance

EntryStep EntranceStep(const RoomEntrance& entrance) {
  if (entrance.facing >= kFacingQuadrants) {
    return {};
  }
  if (entrance.facing % 2 == 0) {
    return {.x = kEntryStepDistance, .z = 0};
  }
  return {.x = 0, .z = kEntryStepDistance};
}

void PlaceAshleyAtRoomEntrance(RoomEntranceHost& host) {
  const RoomEntrance entrance = host.PendingEntrance();
  host.PlaceAshley({.tile_x = entrance.tile_x,
                    .surface = entrance.surface,
                    .tile_z = entrance.tile_z,
                    .facing = static_cast<std::uint8_t>(entrance.facing *
                                                        kFacingQuadrantUnits)});
  if (entrance.has_entry_step) {
    host.StepAshley(EntranceStep(entrance));
  }
  host.SettleAshley();
}

std::vector<HiddenFlag> RestoreRoomEnemyCache(
    Actors::RoomEnemyMemory& memory, const CurrentRoom& room,
    std::span<const std::uint8_t> hidden) {
  std::vector<HiddenFlag> flags;
  auto& rooms = memory.rooms;
  const auto remembered = std::find_if(
      rooms.begin(), rooms.end(), [&room](const Actors::RememberedRoom& at) {
        return at.recency != 0 && at.zone == room.zone_id &&
               at.map == room.room_id;
      });
  if (remembered != rooms.end()) {
    memory.current_room =
        static_cast<std::int32_t>(std::distance(rooms.begin(), remembered));
    flags.reserve(hidden.size());
    for (std::size_t index = 0; index < hidden.size(); ++index) {
      const Actors::RememberedEnemy* enemy =
          Actors::FindRememberedEnemy(memory, static_cast<int>(index));
      flags.push_back(
          {.placement_index = index,
           .hidden = enemy != nullptr ? enemy->hidden : hidden[index]});
    }
  } else {
    const auto oldest =
        std::min_element(rooms.begin(), rooms.end(),
                         [](const Actors::RememberedRoom& left,
                            const Actors::RememberedRoom& right) {
                           return left.recency < right.recency;
                         });
    memory.current_room =
        static_cast<std::int32_t>(std::distance(rooms.begin(), oldest));
    *oldest = Actors::RememberedRoom{};
  }
  Actors::RememberedRoom& current =
      rooms.at(static_cast<std::size_t>(memory.current_room));
  for (Actors::RememberedRoom& other : rooms) {
    if (current.recency < other.recency) {
      --other.recency;
    }
  }
  current.recency = kMostRecentRoom;
  current.zone = static_cast<std::uint8_t>(room.zone_id);
  current.map = static_cast<std::uint16_t>(room.room_id);
  return flags;
}

void LoadRoomEnemyPlacements(RoomPlacementHost& host) {
  auto encounter = host.EncounterPlacements();
  if (encounter) {
    host.ReplacePlacements(std::move(*encounter));
  }
}

// --- The room sections

bool ResolveCollisionCellCount(std::span<std::byte> collision_map) {
  if (collision_map.size() < kCollisionCellCountAt + kHalfwordBytes) {
    return false;
  }
  const std::span<const std::byte> header = collision_map;
  const int cells = Load<std::int16_t>(header, kCollisionWidthAt) *
                    Load<std::int16_t>(header, kCollisionHeightAt);
  Store<std::int16_t>(collision_map, kCollisionCellCountAt,
                      static_cast<std::int16_t>(cells));
  return true;
}

namespace {
void MarkMinimapEntrance(RoomSectionHost& host) {
  host.PrepareMinimapScene();
  const int door = host.PendingEnteredDoor();
  if (door == 0) {
    host.MarkEntranceDoor(host.EnteredDoorId());
    return;
  }
  host.MarkEntranceDoor(door - 1);
  host.ClearPendingEnteredDoor();
}

[[nodiscard]] std::span<std::byte> SectionOf(const RoomSections& sections,
                                             RoomSectionId section) {
  return sections.at(static_cast<std::size_t>(section));
}
}  // namespace

bool LoadRoomSections(RoomSectionHost& host, int owner_room_index) {
  host.ClearRoomTint();
  const Content::RoomDefinition* const room = host.ReadRoom();
  if (room == nullptr) {
    host.Refuse(RoomLoadRefusal::kUnconvertedRoom, owner_room_index);
    return false;
  }
  if (*room == Content::RoomDefinition{}) {
    return false;
  }
  host.InstallReadRoom(owner_room_index);
  if (host.HasMinimap()) {
    MarkMinimapEntrance(host);
  }
  host.InitializeRoomSystems();
  return true;
}

bool ReleaseOwnedRoomSections(RoomSectionHost& host, int owner_room_index) {
  const RoomDisplay room = host.LoadedRoom();
  if (!room.loaded || room.owner_room_index != owner_room_index) {
    return false;
  }
  host.ReleaseRoomResources();
  host.FreeRoom();
  return true;
}

std::span<std::byte> RoomAuxiliaryData(const RoomSections& sections) {
  return SectionOf(sections, RoomSectionId::kAuxiliary);
}

std::span<std::byte> RoomSupplementalRecord(const RoomSections& sections,
                                            int index) {
  const auto section = SectionOf(sections, RoomSectionId::kSupplemental);
  if (index < 0) {
    return {};
  }
  const std::size_t at =
      static_cast<std::size_t>(index) * kSupplementalRecordBytes;
  if (!Fits(section.size(), at, kSupplementalRecordBytes)) {
    return {};
  }
  return section.subspan(at, kSupplementalRecordBytes);
}

bool IsRoomAudioSequenceAbsent(
    std::span<const Content::RoomSoundEffect> sound_effects) {
  return sound_effects.empty();
}

int IsCurrentRoomWorkshop(
    const std::optional<Content::RoomEnvironment>& environment) {
  return environment ? static_cast<int>(environment->workshop) : 0;
}

int CurrentSceneId(const std::optional<Content::RoomEnvironment>& environment) {
  return environment ? environment->area_map_scene : 0;
}

std::optional<Content::RoomSlotRef> RoomFallDestination(
    const std::optional<Content::RoomEnvironment>& environment) {
  return environment ? environment->fall_to : std::nullopt;
}

int RoomEnvironmentParameter(
    const std::optional<Content::RoomEnvironment>& environment) {
  return environment ? environment->flight_ceiling : 0;
}

int RoomTrapLevel(const std::optional<Content::RoomEnvironment>& environment) {
  return environment ? static_cast<int>(environment->trap_level) : 0;
}

// --- Loading and unloading the room

std::optional<RoomFileLayout> DecodeRoomFile(std::span<const std::byte> file) {
  if (file.size() < kRoomFileHeaderBytes) {
    return std::nullopt;
  }
  const std::size_t size = file.size();
  const auto room_sections =
      RangeToEnd(size, LoadWord(file, kRoomSectionsOffsetAt));
  const auto cleared = SizedRange(size, LoadWord(file, kClearedOffsetAt),
                                  LoadHalfword(file, kClearedSizeAt));
  const auto script = SizedRange(size, LoadWord(file, kScriptOffsetAt),
                                 LoadHalfword(file, kScriptSizeAt));
  const auto doors = SizedRange(size, LoadWord(file, kDoorOffsetAt),
                                LoadHalfword(file, kDoorSizeAt));
  const auto enemies = SizedRange(size, LoadWord(file, kEnemyOffsetAt),
                                  LoadWord(file, kEnemySizeAt));
  const auto loot = SizedRange(size, LoadWord(file, kLootOffsetAt),
                               LoadWord(file, kLootSizeAt));
  if (!room_sections || !cleared || !script || !doors || !enemies || !loot) {
    return std::nullopt;
  }
  return RoomFileLayout{.room_sections = *room_sections,
                        .cleared = *cleared,
                        .script = *script,
                        .doors = *doors,
                        .enemies = *enemies,
                        .loot = *loot};
}

ZoneTileExtent ZoneTileExtentFromDimensions(int dimensions) {
  const std::uint32_t width =
      static_cast<std::uint32_t>(dimensions) & kDimensionWidthMask;
  return {.columns = static_cast<std::int16_t>(width / kTileUnits),
          .rows = static_cast<std::int16_t>(dimensions / kDimensionRowsUnit)};
}

RoomEntryCamera EntryCamera(const CurrentRoom& room, int initial_distance) {
  const bool raised =
      room.zone_id == kRaisedCameraZone && room.room_id == kRaisedCameraRoom;
  return {.pitch = raised ? kRaisedEntryCameraPitch : kDefaultEntryCameraPitch,
          .mode = initial_distance == kNearEntryCameraDistance
                      ? kNearEntryCameraMode
                      : kFarEntryCameraMode};
}

void BeginSceneActorTransition(RoomLoadHost& host) {
  if (host.SceneTimerResetScope() == SceneTimerScope::kScene) {
    host.ResetSceneTimer();
  }
  host.ClearRoomEnemyMemory();
}

bool QueueRoomLoad(RoomLoadHost& host, int room_id) {
  if (room_id < 0 || room_id >= host.RoomFileCount()) {
    host.Refuse(RoomLoadRefusal::kRoomFileId, room_id);
    return false;
  }
  QueueFileRead(host, LoadedFile::kRoom, host.RoomFile(room_id),
                RoomLoadDiagnostic::kRoomReadPending,
                RoomLoadDiagnostic::kRoomDataHeld);
  return true;
}

namespace {
// The room's scene; a new one clears the room enemy memory.
void EnterRoomScene(RoomLoadHost& host, int room_id) {
  const std::optional<Content::RoomEnvironment> environment =
      host.Environment();
  if (!environment) {
    host.Refuse(RoomLoadRefusal::kNoEnvironment, room_id);
    return;
  }
  const int scene_id = CurrentSceneId(environment);
  if (scene_id != host.LoadedSceneId()) {
    host.SetLoadedSceneId(scene_id);
    BeginSceneActorTransition(host);
  }
}

void SetRoomExtent(RoomLoadHost& host) {
  const ZoneTileExtent extent =
      ZoneTileExtentFromDimensions(host.CollisionMapDimensions());
  host.SetZoneExtent(extent, host.RoomCameraBounds().value_or(
                                 ZoneBounds{.min_x = 0,
                                            .min_z = 0,
                                            .max_x = extent.columns,
                                            .max_z = extent.rows}));
}

// The room's events: the encounter's, or the installed room's. A new game's
// first room is then marked entered.
[[nodiscard]] Event::RoomEventLoad LoadRoomFileEvents(RoomLoadHost& host) {
  Event::RoomEventLoad result;
  if (!host.EncounterUsesRoomEvents()) {
    result = host.LoadEncounterRoomEvents();
  } else {
    result = host.LoadRoomEvents(host.GameEntryMode() == kNewGameEntryMode);
  }
  if (result && host.GameEntryMode() == kNewGameEntryMode) {
    host.SetGameEntryMode(kResumedNewGameEntryMode);
  }
  return result;
}

struct LoadedRoomFile {
  CurrentRoom room;
  Event::RoomEventLoadResult event_result = Event::RoomEventLoadResult::kReady;
};

// Loads the read room's instance, scene, extent, events and placements, then
// frees the read; nothing when the room file is malformed (refused). The
// room's chests and their loot come with its instance (Field/LoadedRoom.hpp).
[[nodiscard]] std::optional<LoadedRoomFile> LoadRoomFileContents(
    RoomLoadHost& host, int room_id) {
  const auto file = host.LoadedData(LoadedFile::kRoom);
  const auto layout = DecodeRoomFile(file);
  if (!layout) {
    host.Refuse(RoomLoadRefusal::kMalformedRoomFile, room_id);
    host.FreeLoadedData(LoadedFile::kRoom);
    return std::nullopt;
  }
  LoadRoomSections(host, kCurrentRoomOwner);
  const CurrentRoom room = host.PendingDestination();
  host.SetCurrentRoom(room);
  EnterRoomScene(host, room_id);
  if (host.SceneTimerResetScope() == SceneTimerScope::kRoom) {
    host.ResetSceneTimer();
  }
  host.MarkRoomVisitPending();
  SetRoomExtent(host);
  host.ClearRoomResetWords();
  host.CaptureBackgroundColors();
  const auto event_result = LoadRoomFileEvents(host);
  if (!event_result) {
    host.Refuse(RoomLoadRefusal::kRoomEventLoad, room_id);
    ReleaseOwnedRoomSections(host, kCurrentRoomOwner);
    host.FreeLoadedData(LoadedFile::kRoom);
    return std::nullopt;
  }
  LoadRoomEnemyPlacements(host);
  host.FreeLoadedData(LoadedFile::kRoom);
  return LoadedRoomFile{.room = room, .event_result = *event_result};
}

void RestoreRoomEnemies(RoomLoadHost& host, const CurrentRoom& room) {
  Actors::RoomEnemyMemory memory = host.LoadRoomEnemyMemory();
  std::vector<std::uint8_t> hidden(host.Placements().size());
  for (std::size_t index = 0; index < hidden.size(); ++index) {
    hidden[index] = host.PlacementHidden(index);
  }
  const auto flags = RestoreRoomEnemyCache(memory, room, hidden);
  host.StoreRoomEnemyMemory(memory);
  for (const HiddenFlag& flag : flags) {
    host.SetPlacementHidden(flag.placement_index, flag.hidden);
  }
}

void StartRoomCamera(RoomLoadHost& host, const CurrentRoom& room) {
  host.ResetRoomEntryState();
  if (host.ScreenTransitionEffect() == kFadeInTransitionEffect) {
    host.SetScreenTransition(kFadeInStartStep, true);
  } else {
    host.SetScreenTransition(kCoverStep, false);
  }
  host.ResetCamera(EntryCamera(room, host.InitialCameraDistance()));
  host.FrameCameraOnAshley();
}

// A continuing or triggered event runs; otherwise the room is explored.
void StartRoomPlay(RoomLoadHost& host,
                   Event::RoomEventLoadResult event_result) {
  if (event_result == Event::RoomEventLoadResult::kContinuingEvent) {
    host.InitializeWeather(true);
    host.PrepareCutsceneActors();
    return;
  }
  if (host.RoomEventTriggered()) {
    host.RequestEventStart();
    host.InitializeWeather(true);
    host.PrepareCutsceneActors();
    return;
  }
  host.EnterExploration();
  const int music_slot = host.RoomMusicSlot();
  if (music_slot != 0) {
    host.PlayRoomMusic(music_slot);
  }
  host.SetScreenTransition(kExploringStep, false);
  host.ShowDisplay();
}
}  // namespace

bool FinishRoomLoad(RoomLoadHost& host, int room_id) {
  host.ResetGameplayInspection();
  const bool read =
      (host.ReadPending(LoadedFile::kRoom) || QueueRoomLoad(host, room_id)) &&
      AwaitFileRead(host, LoadedFile::kRoom);
  // Taken even when the read is refused, so the unload frees what it took.
  host.AllocatePrimitiveBuffers();
  if (!read) {
    return false;
  }
  const auto loaded = LoadRoomFileContents(host, room_id);
  if (!loaded) {
    return false;
  }
  RestoreRoomEnemies(host, loaded->room);
  PlaceAshleyAtRoomEntrance(host);
  SpawnRoomActors(host);
  host.SnapActorsToSupport();
  host.ClearAshleyStatuses(kRoomEntryClearedStatuses);
  StartRoomCamera(host, loaded->room);
  if (host.NativeResumePending() && !host.FinishNativeResume()) {
    host.JumpToTitle();
    return false;
  }
  StartRoomPlay(host, loaded->event_result);
  host.InvalidateControllerConnections();
  return true;
}

void RemoveRoomActors(RoomActorRemovalHost& host) {
  for (int slot = kFirstRoomActorSlot; slot < kRoomActorSlots; ++slot) {
    host.RemoveActor(slot);
  }
}

void UnloadCurrentRoom(RoomUnloadHost& host) {
  host.ResetGameplayInspection();
  for (int frame = 0; frame < kUnloadTransitionFrames; ++frame) {
    host.DrawTransitionFrame();
  }
  host.UpdateWhileLoading();
  host.FreeRoomEventSections();
  host.MarkCurrentRoomVisited();
  ReleaseOwnedRoomSections(host, kCurrentRoomOwner);
  host.FreeScriptedActorAi();
  RemoveRoomActors(host);
  host.ResetRoomActorState();
  host.FreePrimitiveBuffers();
}
}  // namespace VS::Field
