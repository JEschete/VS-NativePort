#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "Content/ConversionManifest.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomGameplayFormat.hpp"

// The rules of ValidateRoomGameplay: what each record means, and the values
// the runtime records hold (RoomGameplayFormat.hpp Check*Domains). The MPD's
// own limits past them are the encoder's.
namespace VS::Content {
namespace {

using Result = std::expected<void, std::string>;

Result Fail(std::string message) { return std::unexpected(std::move(message)); }

Result CheckDrift(const RoomWeatherDrift& drift, std::string_view name) {
  if (drift.interval >= kRoomWeatherIntervals) {
    return Fail(std::format("environment: {} interval {} is not 0 to 3", name,
                            drift.interval));
  }
  return {};
}

Result CheckEnvironment(const std::optional<RoomEnvironment>& environment) {
  if (!environment) return {};
  if (environment->workshop >= kRoomWorkshopKinds) {
    return Fail(std::format("environment: workshop {} is not 0 to 6",
                            environment->workshop));
  }
  if (environment->weather > RoomWeatherKind::kEmbers) {
    return Fail("environment: the weather kind is unknown");
  }
  if (auto drift = CheckDrift(environment->wind_direction, "wind direction");
      !drift) {
    return drift;
  }
  if (auto drift = CheckDrift(environment->intensity, "intensity"); !drift) {
    return drift;
  }
  return CheckDrift(environment->wind_elevation, "wind elevation");
}

template <std::size_t kCorners>
Result CheckIndices(std::span<const std::array<std::uint32_t, kCorners>> table,
                    std::string_view name, std::size_t vertices,
                    std::size_t room) {
  for (std::size_t entry = 0; entry < table.size(); ++entry) {
    for (const std::uint32_t corner : table[entry]) {
      if (corner >= vertices) {
        return Fail(std::format(
            "minimap_scene record {}: {} entry {} names vertex {} of {}", room,
            name, entry, corner, vertices));
      }
    }
  }
  return {};
}

Result CheckMinimapRoom(const RoomMinimapRoom& room, std::size_t index) {
  const std::size_t vertices = room.vertices.size();
  if (auto checked = CheckIndices<kRoomMinimapTriangleCorners>(
          room.triangles, "triangles", vertices, index);
      !checked) {
    return checked;
  }
  if (auto checked = CheckIndices<kRoomMinimapQuadCorners>(room.quads, "quads",
                                                           vertices, index);
      !checked) {
    return checked;
  }
  if (auto checked =
          CheckIndices<2>(room.bright_lines, "bright lines", vertices, index);
      !checked) {
    return checked;
  }
  if (auto checked =
          CheckIndices<2>(room.dim_lines, "dim lines", vertices, index);
      !checked) {
    return checked;
  }
  for (std::size_t door = 0; door < room.doors.size(); ++door) {
    const RoomMinimapDoor& entry = room.doors[door];
    if (entry.vertex >= vertices) {
      return Fail(
          std::format("minimap_scene record {}: door {} names vertex {} of {}",
                      index, door, entry.vertex, vertices));
    }
    if ((entry.state & ~kMinimapDoorStates) != 0) {
      return Fail(std::format(
          "minimap_scene record {}: door {} state {:#x} has unknown bits",
          index, door, entry.state));
    }
  }
  return {};
}

Result CheckContainer(const RoomContainer& container, std::size_t index) {
  const bool keyed = container.lock == RoomContainerLock::kKey ||
                     container.lock == RoomContainerLock::kSigil;
  if (container.lock > RoomContainerLock::kSigil) {
    return Fail(
        std::format("containers record {}: the lock is unknown", index));
  }
  if (keyed != (container.required_item != 0)) {
    return Fail(std::format(
        "containers record {}: key and sigil locks, and only they, name a "
        "required item",
        index));
  }
  const bool storage = container.opened_flag >= kRoomFirstStorageLocation;
  if (storage != (container.kind == RoomContainerKind::kStorage)) {
    return Fail(std::format(
        "containers record {}: loot chests take opened flags below 0x40, "
        "storage locations 0x40 and up",
        index));
  }
  return {};
}

Result CheckTrigger(const RoomTrigger& trigger, std::size_t index,
                    const RoomGameplay& records) {
  const std::string where = std::format("triggers record {}", index);
  if (trigger.requests == 0 || (trigger.requests & ~kTriggerRequests) != 0) {
    return Fail(std::format("{}: requests {:#x} are not a set of 0x01 to 0x20",
                            where, trigger.requests));
  }
  if (trigger.run == RoomTriggerRun::kDoorScript &&
      (trigger.target >= records.door_scripts.size() ||
       !records.door_scripts[trigger.target])) {
    return Fail(std::format("{}: door event selects empty door script {}",
                            where, trigger.target));
  }
  for (std::size_t at = 0; at < trigger.conditions.size(); ++at) {
    const RoomTriggerCondition& condition = trigger.conditions[at];
    if (condition.type == 0 || condition.type > kTriggerConditionTypes) {
      return Fail(std::format("{}: condition {} type {} is unknown", where, at,
                              condition.type));
    }
    const std::size_t operands =
        room_gameplay::TriggerOperandBytes(condition.type);
    if (condition.operands.size() != operands) {
      return Fail(std::format(
          "{}: condition {} type {} takes {} operands, not {}", where, at,
          condition.type, operands, condition.operands.size()));
    }
  }
  return {};
}

Result CheckEnemy(const RoomEnemyPlacement& enemy, std::size_t index) {
  const std::string where = std::format("placements record {}", index);
  const bool untemplated = enemy.enemy == kRoomUntemplatedEnemy;
  if (untemplated && !enemy.enemy_id.empty()) {
    return Fail(
        std::format("{}: the untemplated enemy names no enemy, not '{}'", where,
                    enemy.enemy_id));
  }
  if (enemy.enemy == kRoomNoTemplateSlot && enemy.enemy_id.empty()) {
    return Fail(std::format(
        "{}: an enemy with no zone template slot must name its enemy", where));
  }
  if (!enemy.enemy_id.empty() && !IsContentId(enemy.enemy_id)) {
    return Fail(
        std::format("{}: '{}' is not a content id", where, enemy.enemy_id));
  }
  if (enemy.slot != 0 &&
      (enemy.slot < kRoomFirstEnemySlot || enemy.slot > kRoomLastEnemySlot)) {
    return Fail(
        std::format("{}: actor slot {} is not 0 or 2 to 9", where, enemy.slot));
  }
  if (enemy.ai.decision >= kRoomEnemyDecisions) {
    return Fail(
        std::format("{}: decision {} is not 0 to 8", where, enemy.ai.decision));
  }
  if (enemy.ai.linked_group > kRoomNoLinkedGroup) {
    return Fail(std::format("{}: linked group {} is not 0 to 16", where,
                            enemy.ai.linked_group));
  }
  if (enemy.ai.wander_radius == kRoomWanderRoams &&
      (enemy.ai.wander_x != 0 || enemy.ai.wander_z != 0)) {
    return Fail(std::format("{}: a roaming wander has no centre", where));
  }
  const std::uint32_t layers = untemplated ? kRoomDropInLayer : 1;
  if (enemy.surface > layers || enemy.variant > 1) {
    return Fail(std::format("{}: layer {} is past {} or palette set {} past 1",
                            where, enemy.surface, layers, enemy.variant));
  }
  if (enemy.combat_pose >= kRoomCombatPoses) {
    return Fail(std::format("{}: combat pose {} is not 0 to 2", where,
                            enemy.combat_pose));
  }
  return {};
}

Result CheckObject(const RoomObjectPlacement& object, std::size_t index) {
  constexpr std::uint32_t kMaterialCodes = 8;
  if (object.material >= kMaterialCodes) {
    return Fail(std::format("placements record {}: material {} is unknown",
                            index, object.material));
  }
  if ((object.surface & ~kRoomObjectSurfaceBits) != 0) {
    return Fail(std::format(
        "placements record {}: surface {:#x} is not a layer and raised tiles",
        index, object.surface));
  }
  return {};
}

Result CheckSections(const RoomGameplay& records) {
  if (auto environment = CheckEnvironment(records.environment); !environment) {
    return environment;
  }
  if (records.tiled_background && !IsContentId(records.tiled_background->id)) {
    return Fail(std::format("tiled_background: '{}' is not a content id",
                            records.tiled_background->id));
  }
  for (std::size_t index = 0; index < records.minimap.size(); ++index) {
    if (auto room = CheckMinimapRoom(records.minimap[index], index); !room) {
      return room;
    }
  }
  for (std::size_t index = 0; index < records.containers.size(); ++index) {
    if (auto container = CheckContainer(records.containers[index], index);
        !container) {
      return container;
    }
  }
  for (std::size_t index = 0; index < records.triggers.size(); ++index) {
    if (auto trigger = CheckTrigger(records.triggers[index], index, records);
        !trigger) {
      return trigger;
    }
  }
  return {};
}

}  // namespace

std::expected<void, std::string> ValidateRoomGameplay(
    const RoomGameplay& records) {
  if (auto sections = CheckSections(records); !sections) {
    return sections;
  }
  for (std::size_t index = 0; index < records.placements.size(); ++index) {
    const RoomPlacement& placement = records.placements[index];
    const auto checked =
        std::holds_alternative<RoomEnemyPlacement>(placement)
            ? CheckEnemy(std::get<RoomEnemyPlacement>(placement), index)
            : CheckObject(std::get<RoomObjectPlacement>(placement), index);
    if (!checked) return checked;
  }
  if (auto fits = room_gameplay::CheckRecordDomains(records); !fits) {
    return fits;
  }
  if (auto fits = room_gameplay::CheckMinimapDomains(records); !fits) {
    return fits;
  }
  if (auto fits = room_gameplay::CheckEventDomains(records); !fits) {
    return fits;
  }
  if (auto fits = room_gameplay::CheckPlacementDomains(records.placements);
      !fits) {
    return fits;
  }
  return room_gameplay::CheckLootDomains(records.loot);
}

}  // namespace VS::Content
