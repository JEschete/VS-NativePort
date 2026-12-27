#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <string>
#include <utility>
#include <vector>

#include "Content/ActionCatalog.hpp"
#include "Content/EffectPackage.hpp"
#include "Content/EffectPackages.hpp"
#include "Extract/ActionConversion.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "TestSupport/ActionCategoryRoot.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace VS::test_support {
namespace synthetic_actions {
inline constexpr std::size_t kLetters = 26;
inline constexpr std::size_t kKinds = 8;
inline constexpr std::size_t kCategories = 16;
inline constexpr std::size_t kZooms = 4;
inline constexpr std::size_t kShapes = 8;
inline constexpr std::size_t kAngles = 32;
inline constexpr std::size_t kHighHitEffect = 69;
inline constexpr std::size_t kPrerequisites = 40;
inline constexpr std::size_t kHitFunctions = 8;
inline constexpr std::size_t kStatCalculators = 27;
inline constexpr std::size_t kDamageTypes = 4;
inline constexpr std::size_t kAffinities = 8;
inline constexpr std::size_t kSecondHitEvery = 5;
inline constexpr std::size_t kNoHitEvery = 3;
inline constexpr std::size_t kAiWordMask = 0xFFF;
inline constexpr unsigned kAiShift = 4;
inline constexpr std::size_t kLevelNamed = 7;
inline constexpr std::uint32_t kReservedStep = 0x01010101;

inline std::array<std::string, Content::kActionCount> Names() {
  std::array<std::string, Content::kActionCount> names;
  for (std::size_t index = 0; index < names.size(); ++index) {
    names[index] = index == 0 ? "untitled" : "Move ";
    if (index != 0) {
      names[index] += static_cast<char>('A' + index / kLetters);
      names[index] += static_cast<char>('a' + index % kLetters);
    }
  }
  names[kLevelNamed] = "Rend {level}";
  return names;
}

inline Content::ActionHit Hit(std::size_t index, std::size_t shift) {
  const auto at = index + shift;
  return Content::ActionHit{
      .effect = static_cast<Content::HitEffect>(1 + at % kHighHitEffect),
      .prerequisite = static_cast<std::uint8_t>(at % kPrerequisites),
      .hit_function = static_cast<std::uint8_t>(at % kHitFunctions),
      .stat_calculator = static_cast<std::uint8_t>(at % kStatCalculators),
      .stat_factor = static_cast<std::uint8_t>(at % kAngles),
      .damage_type = static_cast<std::uint8_t>(at % kDamageTypes),
      .affinity = static_cast<std::uint8_t>(at % kAffinities)};
}

// Every field but the id, name and effect, varied with `index`.
inline void FillRule(std::size_t index, Content::ActionRule& rule) {
  const auto byte = [index](std::size_t step) {
    return static_cast<std::uint8_t>(index * step);
  };
  rule.kind = static_cast<std::uint8_t>(index % kKinds);
  rule.category.policy =
      static_cast<Content::ActionCategoryPolicy>(index % kCategories);
  rule.cost = byte(1);
  rule.recovery_delay = byte(3);
  rule.camera_zoom = static_cast<std::uint8_t>(index % kZooms);
  rule.behavior =
      static_cast<std::uint32_t>(((index * 0x11) & kAiWordMask) << kAiShift) |
      ((index & 1) != 0 ? Content::kBehaviorMenuAction : 0) |
      ((index & 2) != 0 ? Content::kBehaviorHitsFirstObstruction : 0) |
      ((index & 4) != 0 ? Content::kBehaviorStartsUnlocked : 0);
  rule.range = {{byte(1), byte(2), byte(3)},
                static_cast<std::uint8_t>(index % kShapes),
                static_cast<std::uint8_t>(index % kAngles)};
  rule.area = {{byte(7), byte(11), byte(13)},
               static_cast<std::uint8_t>((index + 1) % kShapes),
               static_cast<std::uint8_t>((index + 5) % kAngles)};
  if (index % kNoHitEvery != 0) rule.hits[0] = Hit(index, 0);
  if (index % kSecondHitEvery == 0) rule.hits[1] = Hit(index, kLetters);
}

// The offline bits of action `index` named `name`.
inline void FillOriginal(std::size_t index, const std::string& name,
                         Extract::ActionSourceRecord& original) {
  const auto text = Extract::EncodeActionName(name, "synthetic action");
  if (!text) FAIL(text.error());
  const auto terminator =
      std::ranges::find(*text, std::byte{0xE7}) - text->begin() + 1;
  original.unused_ai_bits = static_cast<std::uint8_t>(index & 0xF);
  original.reserved_d_bit0 = static_cast<std::uint8_t>((index >> 1) & 0xF);
  original.reserved10 = std::bit_cast<std::int32_t>(
      static_cast<std::uint32_t>(index) * kReservedStep);
  for (auto at = static_cast<std::size_t>(terminator);
       at < Extract::kActionNameBytes; ++at) {
    original.name_tail.push_back(
        static_cast<std::byte>((index * 7 + at) & 0x7F));
  }
}
}  // namespace synthetic_actions

// A valid 256-action table whose every field varies with the action's index,
// with the offline bits the catalog does not keep. Names are letters only so
// they are distinct; action 0 is the untitled placeholder.
inline Extract::ImportedActions BuildSyntheticActions() {
  Extract::ImportedActions imported;
  const auto names = synthetic_actions::Names();
  const auto identities = Content::ActionIdentities(names);
  // Every action plays package 5 * index (mod 256); action 0 plays none.
  Extract::PerAction<std::uint8_t> effects{};
  for (std::size_t index = 0; index < effects.size(); ++index) {
    effects[index] = static_cast<std::uint8_t>(index * 5);
  }
  auto effect_ids = Extract::ActionEffectIds(effects, identities);
  if (!effect_ids) FAIL(effect_ids.error());
  imported.effects = *std::move(effect_ids);
  for (std::size_t index = 0; index < names.size(); ++index) {
    auto& rule = imported.definitions.actions[index];
    rule.id = identities[index];
    rule.name = names[index];
    synthetic_actions::FillRule(index, rule);
    if (effects[index] != 0) {
      rule.effect = Extract::PlayedEffectId(imported.effects, effects[index]);
    }
    synthetic_actions::FillOriginal(index, rule.name,
                                    imported.originals[index]);
  }
  return imported;
}

// A copy of the synthetic table, built once per process.
inline Extract::ImportedActions SyntheticActions() {
  static const auto built = BuildSyntheticActions();
  return built;
}

// The SLUS_010.40 stand-in that holds a synthetic action section.
inline std::string SyntheticActionExecutable() {
  const auto records = Extract::ReconstructActionSource(SyntheticActions());
  if (!records) FAIL(records.error());
  std::string bytes(Extract::kActionSourceOffset, '\0');
  for (const auto byte : *records) bytes += static_cast<char>(byte);
  return bytes;
}

// The synthetic actions as catalogs/battle/actions.csv text: action 0 is
// action.untitled-000, 1-6 action.move-ab to action.move-ag and 7 action.rend.
inline const std::string& SyntheticActionsText() {
  static const std::string text =
      Content::FormatActions(SyntheticActions().definitions);
  return text;
}

// Registers the effects `effects` names as effect package outputs, without
// their files: the action table's effect references read their ids.
inline void AddEffectIds(const Content::EffectIds& effects,
                         Content::ConversionManifest& manifest) {
  manifest.converters.emplace(Content::kEffectPackageConverter.name,
                              Content::kEffectPackageConverter.version);
  for (const auto& [number, id] : effects.ByNumber()) {
    manifest.outputs.push_back(
        {.id = id,
         .source = std::format("EFFECT/E{:03}.P", number),
         .source_sha256 = std::string(64, 'a'),
         .converter = std::string(Content::kEffectPackageConverter.name),
         .files = {Content::EffectPath(id)},
         .dependencies = {},
         .note = {},
         .alias_of = {}});
  }
}

// Publishes the action tables under `root` and registers their conversion and
// the synthetic effects; the action categories they name must be published
// too.
inline void AddActionCatalog(const std::filesystem::path& root,
                             const Content::ActionCatalog& definitions,
                             Content::ConversionManifest& manifest) {
  if (std::ranges::any_of(
          definitions.actions,
          [](const auto& action) { return !action.effect.empty(); }) ||
      std::ranges::any_of(definitions.native_actions, [](const auto& action) {
        return !action.effect.empty();
      })) {
    AddEffectIds(SyntheticActions().effects, manifest);
  }
  WriteTestFile(root, Content::kActionsPath,
                Content::FormatActions(definitions));
  WriteTestFile(root, Content::kActionHitsPath,
                Content::FormatActionHits(definitions));
  WriteTestFile(root, "catalogs/battle/actions.schema.json",
                Content::FormatTableSchema(Content::ActionsSpec()));
  WriteTestFile(root, "catalogs/battle/action-hits.schema.json",
                Content::FormatTableSchema(Content::ActionHitsSpec()));
  manifest.converters.emplace(Content::kActionCatalogConverter.name,
                              Content::kActionCatalogConverter.version);
  manifest.outputs.push_back(
      {.id = std::string(Content::kActionOutputId),
       .source = std::string(Content::kActionSource),
       .source_sha256 = std::string(64, 'a'),
       .converter = std::string(Content::kActionCatalogConverter.name),
       .files = {std::string(Content::kActionsPath),
                 std::string(Content::kActionHitsPath)},
       .dependencies = {},
       .note = {},
       .alias_of = {}});
}

// The active store with the action categories and the synthetic actions.
class ActionRoot : public ScratchDataRoot {
 public:
  ActionRoot()
      : ScratchDataRoot("test-action"),
        definitions(SyntheticActions().definitions) {
    Publish();
  }

  Content::ActionCatalog definitions;
  void Publish() const {
    Write(Content::DataStore::ManifestName, "lba\tsize\tform\tpath\n");
    Content::ConversionManifest manifest;
    AddActionCategoryCatalog(Root(), OriginalActionCategories(), manifest);
    AddActionCatalog(Root(), definitions, manifest);
    const auto written = Extract::WriteConversionManifest(Root(), manifest);
    if (!written) FAIL(written.error());
    Open();
  }
};
}  // namespace VS::test_support
