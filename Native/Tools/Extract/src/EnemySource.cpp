#include "Extract/EnemySource.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/ConversionManifest.hpp"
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

namespace {

// The id of the `converter` output that converts `path`, which an earlier
// converter registered.
std::expected<std::string, std::string> RegisteredIdOf(
    const Content::ConversionManifest& manifest, std::string_view converter,
    const std::string& path) {
  const Content::ConversionOutput* const output =
      manifest.FindSource(converter, path);
  if (output == nullptr) {
    return std::unexpected(std::format(
        "{} has no {} output; convert the models first", path, converter));
  }
  return output->id;
}

}  // namespace

std::expected<ImportedEnemyActorBinding, std::string> ImportEnemyActorBinding(
    const SourceFile& battle, const SourceFile& executable,
    std::span<const Content::DataStore::Entry> files,
    const Content::ConversionManifest& manifest, std::uint8_t template_model) {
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
  auto model = RegisteredIdOf(manifest, Content::kShpModelConverterName,
                              (*source)->path);
  if (!model) return std::unexpected(model.error());
  imported.actor.secondary_body = std::move(*model);
  imported.secondary_source = (*source)->path;
  return imported;
}

std::expected<ImportedEnemyAnimationBinding, std::string>
ImportEnemyAnimationBinding(const SourceFile& battle,
                            std::span<const Content::DataStore::Entry> files,
                            const Content::ConversionManifest& manifest,
                            const Content::ActorArchetypeDefinition& archetype,
                            std::uint8_t template_model,
                            std::uint8_t weapon_category,
                            std::uint16_t source_action,
                            std::uint8_t source_selection) {
  constexpr std::uint8_t kSelectionMask = 15;
  constexpr std::uint8_t kCategoryBankModel = 2;
  constexpr std::uint16_t kFirstSpecialAnimationAction = 141;
  constexpr std::uint16_t kFirstItemAction = 224;
  if (source_action >= Content::kActionCount) {
    return std::unexpected("special animation: invalid source action");
  }
  const auto selected = source_selection & kSelectionMask;
  if (selected == 0 ||
      (source_action != 0 && (source_action < kFirstSpecialAnimationAction ||
                              source_action >= kFirstItemAction))) {
    return ImportedEnemyAnimationBinding{};
  }
  const auto slot = static_cast<std::uint8_t>(selected - 1);
  if (template_model == kCategoryBankModel) {
    auto read =
        WeaponCategorySpecialSequenceRead(battle, weapon_category, slot);
    if (!read) return std::unexpected(read.error());
    auto source = ZoneFileRead(files, *read, Content::kSeqExtension);
    if (!source) return std::unexpected(source.error());
    auto id = RegisteredIdOf(manifest, Content::kSeqAnimationConverterName,
                             (*source)->path);
    if (!id) return std::unexpected(id.error());
    return ImportedEnemyAnimationBinding{std::move(*id), (*source)->path};
  }
  if (!archetype.body) {
    return std::unexpected(archetype.id + ": missing special-animation body");
  }
  const auto& slots = archetype.body->sequence_bank_ids.special;
  if (slot >= slots.size()) {
    return std::unexpected(std::format("{}: missing special-animation slot {}",
                                       archetype.id, selected));
  }
  const auto& bank_id = slots.at(slot);
  if (!bank_id) {
    const auto bytes =
        archetype.body->shp.layout.special_sequence_sizes.at(slot);
    if (bytes / Content::DataStore::kDataSectorBytes == 0) {
      return ImportedEnemyAnimationBinding{.animation = std::nullopt,
                                           .source = std::nullopt,
                                           .refuse_animation = true};
    }
    return std::unexpected(std::format("{}: missing special-animation slot {}",
                                       archetype.id, selected));
  }
  const auto& id = *bank_id;
  const auto bank = std::ranges::find(archetype.body->sequences, id,
                                      &Content::ShpSequenceBankDocument::id);
  if (bank == archetype.body->sequences.end()) {
    return std::unexpected(archetype.id + ": missing special-animation bank " +
                           id);
  }
  return ImportedEnemyAnimationBinding{id, bank->animation.source};
}

namespace enemy_source {
namespace {

std::expected<Fields, std::string> ReadFields(Content::ZoneTable table,
                                              const Content::TableRow& row) {
  const auto& spec = Content::ZoneTableSpec(table);
  auto checked = Content::ReadTableRow(spec, row.cells, row.source, row.line);
  if (!checked) return std::unexpected(checked.error());
  Fields fields;
  for (std::size_t at = 0; at < spec.columns.size(); ++at) {
    const auto& column = spec.columns[at];
    std::string text = checked->cells[at];
    if (column.type == Content::ColumnType::kEnum) {
      const auto domain =
          Content::RowDomain(spec.columns, column, checked->cells);
      const auto value = std::ranges::find(domain, checked->values[at],
                                           &Content::EnumValue::code);
      if (value != domain.end()) text = value->name;
    } else if (column.type == Content::ColumnType::kFlags) {
      text = Content::FormatFlags(
          column.enumeration, static_cast<std::uint32_t>(checked->values[at]));
    }
    fields.emplace(column.name, Field{std::move(text), checked->values[at]});
  }
  return fields;
}

std::vector<std::string> PartSlots() {
  std::vector<std::string> slots{"weapon.blade", "weapon.grip", "shield.base",
                                 "accessory"};
  for (const auto equipment : {"weapon", "shield"}) {
    for (std::size_t at = 0; at < kSourceGems; ++at) {
      slots.push_back(std::format("{}.gem{}", equipment, at + 1));
    }
  }
  for (std::size_t at = 0; at < kSourceLimbs; ++at) {
    slots.push_back(std::format("limb{}.armor", at));
  }
  return slots;
}

std::string_view SourceColumn(std::string_view column) {
  constexpr std::array kRenamed{std::pair{"range_x", "range"},
                                std::pair{"attack_pitch", "attack_angle"},
                                std::pair{"gem_capacity", "gem_slots"},
                                std::pair{"effect", "gem_effects"}};
  for (const auto& [native, source] : kRenamed) {
    if (column == native) return source;
  }
  return column;
}
}  // namespace

std::expected<SourceFields, std::string> ReadSourceFields(
    const Content::ZoneEnemyFields& source) {
  if (source.limbs.size() != kSourceLimbs ||
      source.parts.size() != kSourceParts) {
    return std::unexpected("enemy import requires every source slot");
  }
  auto enemy = ReadFields(Content::ZoneTable::kEnemies, source.enemy);
  if (!enemy) return std::unexpected(enemy.error());
  SourceFields fields{.enemy = std::move(*enemy), .limbs = {}, .parts = {}};
  const auto& owner = fields.enemy.at("id").text;
  for (const auto& row : source.limbs) {
    auto limb = ReadFields(Content::ZoneTable::kLimbs, row);
    if (!limb) return std::unexpected(limb.error());
    const auto at = static_cast<std::size_t>(limb->at("limb").value);
    if (limb->at("enemy").text != owner || !fields.limbs.at(at).empty()) {
      return std::unexpected(owner + ": foreign or repeated source limb");
    }
    fields.limbs.at(at) = std::move(*limb);
  }
  for (const auto& row : source.parts) {
    auto part = ReadFields(Content::ZoneTable::kParts, row);
    if (!part) return std::unexpected(part.error());
    const auto slot = part->at("part").text;
    if (part->at("enemy").text != owner ||
        !fields.parts.emplace(slot, std::move(*part)).second) {
      return std::unexpected(owner + ": foreign or repeated equipment part");
    }
  }
  for (const auto& slot : PartSlots()) {
    if (!fields.parts.contains(slot)) {
      return std::unexpected(owner + ": missing source part " + slot);
    }
  }
  return fields;
}

std::expected<Cells, std::string> Project(const Content::TableSpec& spec,
                                          const Fields& fields,
                                          const Overrides& overrides) {
  Cells cells;
  for (const auto& column : spec.columns) {
    if (const auto found = overrides.find(column.name);
        found != overrides.end()) {
      cells.push_back(found->second);
    } else if (const auto field = fields.find(SourceColumn(column.name));
               field != fields.end()) {
      cells.push_back(field->second.text);
    } else {
      return std::unexpected(std::format(
          "{}: no import mapping for column '{}'", spec.name, column.name));
    }
  }
  return cells;
}

std::expected<void, std::string> AppendRow(
    std::vector<EnemySourceTable>& tables, const Content::TableSpec& spec,
    Cells cells, std::string_view owner) {
  auto checked = Content::ReadTableRow(spec, cells, owner, 1);
  if (!checked) return std::unexpected(checked.error());
  for (auto& table : tables) {
    if (table.source.spec.name == spec.name) {
      table.rows.push_back(std::move(cells));
      return {};
    }
  }
  return std::unexpected("unregistered enemy import table " +
                         std::string(spec.name));
}
}  // namespace enemy_source

}  // namespace VS::Extract
