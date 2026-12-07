#include "Extract/EnemySource.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <string>
#include <utility>

#include "Content/ShpModelFiles.hpp"
#include "Extract/RoomNaming.hpp"
#include "Extract/ShpModelConversion.hpp"

namespace VS::Extract {
namespace {

constexpr std::size_t kTerrainMasksAt = 0x1418;
constexpr std::size_t kPerceptionRangesAt = 0x141C;
constexpr std::size_t kWanderPresetsAt = 0x143C;
constexpr std::size_t kViewAnglesAt = 0x88FB8;
constexpr std::size_t kStepHeightsAt = 0x88FC8;
constexpr std::size_t kFacingScalesAt = 0x88FD8;
constexpr std::size_t kChoiceCount = 4;
constexpr std::size_t kWordBytes = 4;
constexpr std::size_t kHalfwordBytes = 2;
constexpr std::size_t kWanderBytes = 6;
constexpr std::size_t kWanderRestAt = 2;
constexpr std::size_t kWanderRateAt = 4;
constexpr std::uint32_t kRestartMask = 31;
constexpr std::uint16_t kFirstOrbitingKind = 0xAC;
constexpr std::uint16_t kLastOrbitingKind = 0xAD;
constexpr std::size_t kSecondaryPolicyAt = 0x40688;
constexpr std::size_t kSourceModelCount = 256;
constexpr std::uint8_t kModelLessSelector = 0x7F;
constexpr std::size_t kModelOffsetsAt = 0x7FE60;
constexpr std::size_t kModelSectorsAt = 0x80060;
constexpr std::uint32_t kModelFirstSector = 95000;

struct Setting {
  unsigned shift;
  std::uint32_t mask;

  constexpr std::uint32_t Of(std::uint32_t word) const {
    return (word >> shift) & mask;
  }
};

constexpr Setting kFacing{2, 3};
constexpr Setting kWander{4, 7};
constexpr Setting kApproach{7, 1};
constexpr Setting kStep{8, 3};
constexpr Setting kTileLimit{10, 3};
constexpr Setting kWaypoints{12, 1};
constexpr Setting kChase{13, 1};
constexpr Setting kAreaLock{14, 1};
constexpr Setting kIgnoreSight{15, 1};
constexpr Setting kView{16, 3};
constexpr Setting kPerception{18, 7};
constexpr Setting kRelation{21, 3};
constexpr Setting kDecay{23, 1};
constexpr Setting kShareHostility{24, 1};
constexpr Setting kHarm{25, 1};
constexpr Setting kUnprovokedHarm{26, 1};
constexpr Setting kAlly{27, 1};
constexpr Setting kFlee{28, 3};
constexpr Setting kTerrain{30, 3};

std::expected<const Content::DataStore::Entry*, std::string>
SecondaryModelSource(const SourceFile& battle,
                     std::span<const Content::DataStore::Entry> files,
                     std::uint8_t template_model) {
  // Adding one to a byte selector can request sector entry 256. Resolve
  // the native zero-sector substitution before checking the offset index.
  if (battle.bytes.size() < kModelSectorsAt + kSourceModelCount + 1) {
    return std::unexpected(battle.path + ": truncated SHP source tables");
  }
  std::size_t selected = std::size_t{template_model} + 1;
  auto sectors =
      source_bytes::Read(battle.bytes, kModelSectorsAt + selected, 1);
  if (sectors == 0) {
    selected = 0;
    sectors = source_bytes::Read(battle.bytes, kModelSectorsAt, 1);
  }
  if (selected >= kSourceModelCount || sectors == 0) {
    return std::unexpected(std::format("{}: no SHP source read for model {}",
                                       battle.path, selected));
  }
  const auto offset = source_bytes::Read(
      battle.bytes, kModelOffsetsAt + selected * kHalfwordBytes,
      kHalfwordBytes);
  const Content::ZndFileEntry read{
      .sector = static_cast<std::int32_t>(kModelFirstSector + offset),
      .bytes = static_cast<std::int32_t>(sectors *
                                         Content::DataStore::kDataSectorBytes)};
  auto file = ZoneFileRead(files, read, Content::kShpExtension);
  if (!file) {
    return std::unexpected(
        std::format("{} model {}: {}", battle.path, selected, file.error()));
  }
  return *file;
}

}  // namespace

std::expected<Content::EnemyAiParameters, std::string> ImportEnemyAiParameters(
    const SourceFile& battle, std::uint32_t settings,
    std::uint16_t source_kind) {
  if (battle.bytes.size() < kFacingScalesAt + kChoiceCount) {
    return std::unexpected(
        std::format("{} is too short for enemy AI tables through {:#x}",
                    battle.path, kFacingScalesAt + kChoiceCount));
  }
  const auto read = [&battle](std::size_t at, std::size_t width) {
    return source_bytes::Read(battle.bytes, at, width);
  };
  const auto wander = kWanderPresetsAt + kWander.Of(settings) * kWanderBytes;
  return Content::EnemyAiParameters{
      .facing_turn_scale = read(kFacingScalesAt + kFacing.Of(settings), 1),
      .wander_move_period = read(wander, kHalfwordBytes),
      .wander_rest_period = read(wander + kWanderRestAt, kHalfwordBytes),
      .wander_restart_exponent = read(wander + kWanderRateAt, 1) & kRestartMask,
      .step_height = read(kStepHeightsAt + kStep.Of(settings) * kWordBytes,
                          kHalfwordBytes),
      .tile_step_limit = kTileLimit.Of(settings) + 1,
      .view_angle =
          read(kViewAnglesAt + kView.Of(settings) * kWordBytes, kHalfwordBytes),
      .perception_range_squared =
          read(kPerceptionRangesAt + kPerception.Of(settings) * kWordBytes,
               kWordBytes),
      .relation_category = kRelation.Of(settings),
      .flee_rule = kFlee.Of(settings),
      .avoided_trap_marks = read(kTerrainMasksAt + kTerrain.Of(settings), 1),
      .approaches_target_point = kApproach.Of(settings) != 0,
      .walks_to_waypoints = kWaypoints.Of(settings) != 0,
      .chases_lost_target = kChase.Of(settings) != 0,
      .area_lock = kAreaLock.Of(settings) != 0,
      .ignores_line_of_sight = kIgnoreSight.Of(settings) != 0,
      .decays_hostility = kDecay.Of(settings) != 0,
      .shares_ally_hostility = kShareHostility.Of(settings) != 0,
      .hostile_on_harm = kHarm.Of(settings) != 0,
      .hostile_on_unprovoked_harm = kUnprovokedHarm.Of(settings) != 0,
      .can_ally_with_ashley = kAlly.Of(settings) != 0,
      .orbiting_boss = source_kind >= kFirstOrbitingKind &&
                       source_kind <= kLastOrbitingKind};
}

std::expected<ImportedEnemyActorBinding, std::string> ImportEnemyActorBinding(
    const SourceFile& battle, const SourceFile& executable,
    std::span<const Content::DataStore::Entry> files,
    std::uint8_t template_model) {
  if (executable.bytes.size() < kSecondaryPolicyAt + kSourceModelCount) {
    return std::unexpected(executable.path +
                           ": truncated secondary body policy");
  }
  ImportedEnemyActorBinding imported{
      .actor = {.legacy_model_id = template_model,
                .secondary_body = std::nullopt,
                .model_less = template_model == kModelLessSelector},
      .secondary_source = std::nullopt};
  if (imported.actor.model_less ||
      executable.bytes[kSecondaryPolicyAt + template_model] == std::byte{0}) {
    return imported;
  }
  auto source = SecondaryModelSource(battle, files, template_model);
  if (!source) return std::unexpected(source.error());
  auto model = ShpModelIdForDiscPath((*source)->path);
  if (!model) return std::unexpected(model.error());
  imported.actor.secondary_body = std::move(*model);
  imported.secondary_source = (*source)->path;
  return imported;
}

}  // namespace VS::Extract
