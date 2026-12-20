// The action table's storage and the bridge that fills it from the catalog.
#include "Battle/ActionTable.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Content/ActionCatalog.hpp"
#include "Content/EffectPackages.hpp"

namespace VS::Battle {
namespace {
static_assert(kActionTableCount == Content::kActionCount);
constexpr unsigned kAngleShift = 3;
constexpr std::uint32_t kLastActionEffect = 255;

// The package number the action record stores for the effect id names.
std::expected<std::uint8_t, std::string> EffectNumber(
    const Content::EffectIds& effects, const std::string& id) {
  if (id.empty()) return std::uint8_t{0};
  const std::optional<std::uint32_t> number = effects.NumberOf(id);
  if (!number) {
    return std::unexpected(
        std::format("effect '{}' is not a published effect", id));
  }
  if (*number == 0 || *number > kLastActionEffect) {
    return std::unexpected(std::format(
        "effect '{}' is package {}, which no action record can name", id,
        *number));
  }
  return static_cast<std::uint8_t>(*number);
}

ActionHitParams HitParams(const std::optional<Content::ActionHit>& hit) {
  ActionHitParams params{};
  if (!hit) return params;
  params.effect_id = hit->effect;
  params.prerequisite_function_id = hit->prerequisite;
  params.hit_function_id = hit->hit_function;
  params.stat_calculator_id = hit->stat_calculator;
  params.stat_factor = hit->stat_factor;
  params.damage_type = hit->damage_type;
  params.affinity = hit->affinity;
  return params;
}

std::expected<ActionDefinition, std::string> BuildDefinition(
    const Content::ActionRule& rule, std::size_t runtime_index,
    const Content::EffectIds& effects) {
  const auto name = Content::EncodeActionName(rule.name);
  if (!name) {
    return std::unexpected(
        std::format("action {}: {}", runtime_index, name.error()));
  }
  const auto effect = EffectNumber(effects, rule.effect);
  if (!effect) {
    return std::unexpected(
        std::format("action {}: {}", runtime_index, effect.error()));
  }
  ActionDefinition action{};
  action.id = runtime_index < kActionTableCount
                  ? static_cast<std::uint8_t>(runtime_index)
                  : UINT8_MAX;
  action.effect_id = *effect;
  action.returns_to_menu_on_cancel =
      (rule.behavior & Content::kBehaviorMenuAction) != 0;
  action.type = rule.kind;
  action.category = rule.category;
  action.cost = rule.cost;
  action.range_x = rule.range.extent[0];
  action.range_y = rule.range.extent[1];
  action.range_z = rule.range.extent[2];
  action.shape = rule.range.shape;
  action.angle = rule.range.angle;
  action.area_range_x = rule.area.extent[0];
  action.area_range_y = rule.area.extent[1];
  action.area_range_z = rule.area.extent[2];
  action.area_shape = static_cast<std::uint8_t>(
      rule.area.shape | (rule.area.angle << kAngleShift));
  action.recovery_delay = rule.recovery_delay;
  action.camera_zoom_mode = rule.camera_zoom;
  action.hits_first_obstruction =
      (rule.behavior & Content::kBehaviorHitsFirstObstruction) != 0;
  action.unlocked = (rule.behavior & Content::kBehaviorStartsUnlocked) != 0;
  action.ai_flags = std::bit_cast<ActionAiFlags>(
      static_cast<std::uint16_t>(rule.behavior & Content::kBehaviorAiMask));
  for (std::size_t slot = 0; slot < rule.hits.size(); ++slot) {
    action.hits[slot] = HitParams(rule.hits[slot]);
  }
  std::ranges::transform(*name, action.name.begin(), [](std::byte value) {
    return static_cast<char>(value);
  });
  return action;
}
}  // namespace

// decomp: vs_main_actions (src/SLUS_010.40/actions.h:64)
ActionDefinitionTable actionDefinitions;
std::vector<ActionDefinition> nativeActionDefinitions;

ActionDefinition* ActionDefinitionAt(std::size_t runtime_index) {
  if (runtime_index < actionDefinitions.size()) {
    return &actionDefinitions[runtime_index];
  }
  const std::size_t native_index = runtime_index - actionDefinitions.size();
  return native_index < nativeActionDefinitions.size()
             ? &nativeActionDefinitions[native_index]
             : nullptr;
}

const ActionDefinition* ActionDefinitionAt(
    std::size_t runtime_index, const ActionDefinitionTable& legacy,
    const std::vector<ActionDefinition>& native) {
  if (runtime_index < legacy.size()) return &legacy[runtime_index];
  const std::size_t native_index = runtime_index - legacy.size();
  return native_index < native.size() ? &native[native_index] : nullptr;
}

std::expected<void, std::string> BuildActionTable(
    const Content::ActionCatalog& catalog, const Content::EffectIds& effects,
    ActionDefinitionTable& table) {
  std::vector<ActionDefinition> native;
  return BuildActionTable(catalog, effects, table, native);
}

std::expected<void, std::string> BuildActionTable(
    const Content::ActionCatalog& catalog, const Content::EffectIds& effects,
    ActionDefinitionTable& table, std::vector<ActionDefinition>& native) {
  ActionDefinitionTable built{};
  for (std::size_t index = 0; index < built.size(); ++index) {
    const auto action = BuildDefinition(catalog.actions[index], index, effects);
    if (!action) return std::unexpected(action.error());
    built[index] = *action;
  }
  std::vector<ActionDefinition> built_native;
  built_native.reserve(catalog.native_actions.size());
  for (std::size_t index = 0; index < catalog.native_actions.size(); ++index) {
    const std::size_t runtime_index = built.size() + index;
    const auto action =
        BuildDefinition(catalog.native_actions[index], runtime_index, effects);
    if (!action) return std::unexpected(action.error());
    built_native.push_back(*action);
  }
  table = built;
  native = std::move(built_native);
  return {};
}

}  // namespace VS::Battle
