#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Battle/ActionCatalogLive.hpp"
#include "Battle/ActionCategoryCatalogLive.hpp"
#include "Battle/DamagePolicies.hpp"
#include "Content/ActionCatalog.hpp"
#include "Content/AssetCatalog.hpp"
#include "Content/DataStore.hpp"
#include "Content/EffectPackageLoading.hpp"
#include "Content/EffectPackages.hpp"
#include "Content/LearningCatalog.hpp"
#include "Content/ModuleData.hpp"
#include "Effects/BoneTrailLiveState.hpp"
#include "Effects/EffectScriptLive.hpp"
#include "Effects/Particles.hpp"
#include "Effects/Plugins/PluginData.hpp"
#include "Effects/Runtime.hpp"
#include "Extract/ActionConversion.hpp"
#include "Extract/ConverterBatch.hpp"
#include "TestSupport/ActionRoot.hpp"
#include "TestSupport/EffectTemplateSources.hpp"

namespace {
namespace content = VS::Content;
namespace extract = VS::Extract;
namespace battle = VS::Battle;
namespace support = VS::test_support;

constexpr std::size_t kRecord = extract::kActionRecordBytes;
constexpr std::size_t kHandBuilt = 9;
constexpr std::size_t kFirstWithHit = 1;
// Byte offsets inside a source record (G01904).
constexpr std::size_t kIdAt = 0;
constexpr std::size_t kPackedAt = 2;
constexpr std::size_t kFlagsAt = 13;
constexpr std::size_t kAiAt = 14;
constexpr std::size_t kHitAt = 20;
constexpr std::size_t kNameAt = 28;

std::string ReadText(const std::filesystem::path& file) {
  std::ifstream stream(file, std::ios::binary);
  REQUIRE(stream.good());
  return {std::istreambuf_iterator<char>(stream), {}};
}

std::vector<std::byte> SyntheticSection() {
  const auto bytes =
      extract::ReconstructActionSource(support::SyntheticActions());
  REQUIRE(bytes);
  return bytes.value_or(std::vector<std::byte>{});
}

// The synthetic executable as `root`'s extracted SLUS_010.40, under `prefix`
// unless it is empty.
void Source(support::ScratchDataRoot& root, std::string_view prefix) {
  const auto bytes = support::SyntheticActionExecutable();
  const std::string at = prefix.empty() ? "" : std::string(prefix) + "/";
  root.Write(at + "disc/SLUS_010.40", bytes);
  root.Write(at + "files.tsv", "lba\tsize\tform\tpath\n24\t" +
                                   std::to_string(bytes.size()) +
                                   "\traw\tSLUS_010.40\n");
}

// The action table of the configured extracted executable; empty when the
// executable is not extracted.
std::vector<std::byte> ConfiguredSection() {
  const auto path =
      std::filesystem::path("Native\\data") / "disc" / content::kActionSource;
  if (!std::filesystem::is_regular_file(path)) return {};
  const auto bytes = extract::ReadFileBytes(path);
  if (!bytes || bytes->size() < extract::kActionSourceOffset +
                                    extract::kActionSourceBytes) {
    FAIL("configured executable is shorter than the action table");
  }
  const auto section = std::span(*bytes).subspan(extract::kActionSourceOffset,
                                                 extract::kActionSourceBytes);
  return {section.begin(), section.end()};
}

// The synthetic source with the hand-built record's fields set as the tests
// describe, decoded.
std::optional<extract::ImportedActions> DecodeHandBuilt() {
  auto bytes = SyntheticSection();
  const auto record = std::span(bytes).subspan(kHandBuilt * kRecord, kRecord);
  // Menu action, break art, category 14.
  record[kPackedAt] = std::byte{0x01 | (3 << 1) | (14 << 4)};
  // Reserved bits 0xA, camera zoom 2, hits first obstruction.
  record[kFlagsAt] = std::byte{0x0A | (2 << 4) | 0x40};
  record[kAiAt] = std::byte{0x23};
  record[kAiAt + 1] = std::byte{0x81};
  const std::uint32_t hit = 42 | (9 << 7) | (3 << 13) | (2 << 16) | (7 << 22) |
                            (2U << 27) | (3U << 29);
  for (std::size_t byte = 0; byte < 4; ++byte) {
    record[kHitAt + byte] = static_cast<std::byte>(hit >> (8 * byte));
  }
  auto decoded = extract::DecodeActions(bytes);
  REQUIRE(decoded);
  if (!decoded) return std::nullopt;
  return std::move(*decoded);
}

// The source of the synthetic actions after setting one field of the first
// hit of action 4, which the synthetic actions give a hit.
template <typename T>
std::vector<std::byte> SourceWithHitField(T content::ActionHit::* field,
                                          T value) {
  constexpr std::size_t kActionWithHit = 4;
  auto actions = support::SyntheticActions();
  auto& hit = actions.definitions.actions[kActionWithHit].hits[0];
  REQUIRE(hit.has_value());
  if (!hit) return {};
  (*hit).*field = value;
  const auto bytes = extract::ReconstructActionSource(actions);
  REQUIRE(bytes);
  return bytes.value_or(std::vector<std::byte>{});
}

// The synthetic tables as the authoring files spell them.
struct ActionTables {
  content::ActionCatalog catalog = support::SyntheticActions().definitions;
  std::string actions = content::FormatActions(catalog);
  std::string hits = content::FormatActionHits(catalog);
};
// The first hit of the synthetic action 1, with its effect by name and by
// legacy code.
constexpr std::string_view kNamedEffect{
    "action.move-ab,first,apply-intelligence-down,",
};
constexpr std::string_view kNumericEffect = "action.move-ab,first,2,";
// The effect of the synthetic action 7 (action.rend), package 35.
constexpr std::string_view kNamedPackage = ",effect.rend,";
constexpr std::uint32_t kNamedPackageNumber = 35;
constexpr std::size_t kNamedPackageAction = 7;

// The action tables and their schemas under `root`, in that order.
std::vector<std::string> AuthoredActionFiles(
    const std::filesystem::path& root) {
  std::vector<std::string> files;
  for (const std::string_view path :
       {content::kActionsPath, content::kActionHitsPath,
        std::string_view{"catalogs/battle/actions.schema.json"},
        std::string_view{"catalogs/battle/action-hits.schema.json"}}) {
    files.push_back(ReadText(root / path));
  }
  return files;
}

bool Parses(const std::string& actions, const std::string& hits) {
  return content::ParseActionCatalog(actions, hits).has_value();
}

std::string Replaced(std::string text, std::string_view from,
                     std::string_view to) {
  const auto at = text.find(from);
  REQUIRE(at != std::string::npos);
  text.replace(at, from.size(), to);
  return text;
}

// `hits` with every renamed hit value spelled by its earlier name, and how
// many cells that respelled.
std::pair<std::string, std::size_t> WithEarlierNames(std::string hits) {
  constexpr std::array<std::pair<std::string_view, std::string_view>, 4>
      kRenamed{{
          {",can-apply-analyze,", ",can-apply-banish,"},
          {",can-apply-instant-defeat-undead,", ",can-apply-exorcise,"},
          {",can-apply-instant-defeat-living,", ",can-apply-drain,"},
          {",shield-pp,", ",equipped-shield-dp,"},
      }};
  std::size_t respelled = 0;
  for (const auto& [current, earlier] : kRenamed) {
    std::size_t cells = 0;
    // The next search starts at the replaced cell's closing comma.
    for (auto at = hits.find(current); at != std::string::npos;
         at = hits.find(current, at + earlier.size() - 1)) {
      hits.replace(at, current.size(), earlier);
      ++cells;
    }
    CHECK(cells != 0);
    respelled += cells;
  }
  return {std::move(hits), respelled};
}

// `actions` as authored before effects were named: the effect_id header,
// action 7's package by its asset id and every other by its number. Also how
// many cells that respelled.
std::pair<std::string, std::size_t> WithEffectIds(std::string actions) {
  actions = Replaced(std::move(actions), ",effect_package,", ",effect_id,");
  std::size_t respelled = 0;
  for (const auto& [number, id] :
       support::SyntheticActions().effects.ByNumber()) {
    actions = Replaced(std::move(actions), std::format(",{},", id),
                       number == kNamedPackageNumber
                           ? std::format(",asset.effect.e{:03}.p,", number)
                           : std::format(",{},", number));
    ++respelled;
  }
  return {std::move(actions), respelled};
}
}  // namespace

TEST_CASE("Action source fields decode from their original bytes",
          "[action-catalog]") {
  const auto decoded = DecodeHandBuilt();
  if (!decoded) return;
  const auto& rule = decoded->definitions.actions[kHandBuilt];
  CHECK(rule.kind == 3);
  CHECK(rule.category.policy ==
        content::ActionCategoryPolicy::kDirectLimbOrObject);
  CHECK(rule.camera_zoom == 2);
  CHECK(rule.behavior == (0x8120 | content::kBehaviorMenuAction |
                          content::kBehaviorHitsFirstObstruction));
  CHECK(decoded->originals[kHandBuilt].unused_ai_bits == 3);
  CHECK(decoded->originals[kHandBuilt].reserved_d_bit0 == 0x0A);
}

TEST_CASE("Action hit words decode into their named fields",
          "[action-catalog]") {
  const auto decoded = DecodeHandBuilt();
  if (!decoded) return;
  CHECK(
      decoded->definitions.actions[kHandBuilt].hits[0] ==
      content::ActionHit{.effect = content::HitEffect::kRecoverHpOnPhysicalHit,
                         .prerequisite = 9,
                         .hit_function = 3,
                         .stat_calculator = 2,
                         .stat_factor = 7,
                         .damage_type = 2,
                         .affinity = 3});
}

TEST_CASE("Action source reloads offline from its provenance",
          "[action-catalog]") {
  const auto synthetic = support::SyntheticActions();
  const auto bytes = SyntheticSection();
  const auto decoded = extract::DecodeActions(bytes);
  REQUIRE(decoded);
  if (!decoded) return;
  CHECK(decoded->definitions == synthetic.definitions);
  CHECK(decoded->originals == synthetic.originals);
  const auto text =
      extract::FormatActionProvenance(*decoded, std::string(64, 'a'));
  const auto restored =
      extract::ParseActionProvenance(std::as_bytes(std::span(text)));
  REQUIRE(restored);
  if (!restored) return;
  CHECK(*restored == synthetic.originals);
  CHECK(extract::ReconstructActionSource(
            {*restored, decoded->definitions, decoded->effects}) == bytes);
}

TEST_CASE("Action source refuses malformed and unrebuildable bytes",
          "[action-catalog]") {
  const auto bytes = SyntheticSection();
  auto truncated = bytes;
  truncated.pop_back();
  CHECK_FALSE(extract::DecodeActions(truncated));
  auto misnumbered = bytes;
  misnumbered[5 * kRecord + kIdAt] = std::byte{6};
  CHECK_FALSE(extract::DecodeActions(misnumbered));
  auto unterminated = bytes;
  std::fill(unterminated.begin() + 3 * kRecord + kNameAt,
            unterminated.begin() + 4 * kRecord, std::byte{0x21});
  CHECK_FALSE(extract::DecodeActions(unterminated));
  auto lost_tail = extract::DecodeActions(bytes);
  REQUIRE(lost_tail);
  if (!lost_tail) return;
  lost_tail->originals[3].name_tail.pop_back();
  CHECK_FALSE(extract::ReconstructActionSource(*lost_tail));
}

TEST_CASE("Action export refuses native-only records instead of dropping them",
          "[action-catalog]") {
  auto imported = support::SyntheticActions();
  imported.definitions.native_actions.emplace_back().id = "action.extra";
  const auto result = extract::ReconstructActionSource(imported);
  REQUIRE_FALSE(result);
  CHECK(result.error().contains("action.extra"));
}

TEST_CASE("Wide action costs round trip natively and refuse legacy export",
          "[action-catalog][wide-cost]") {
  auto imported = support::SyntheticActions();
  auto& catalog = imported.definitions;
  catalog.actions[kFirstWithHit].cost = 70000;
  const auto csv = content::FormatActions(catalog);
  const auto hits = content::FormatActionHits(catalog);
  CHECK(content::ParseActionCatalog(csv, hits) == catalog);
  const auto legacy = extract::ReconstructActionSource(imported);
  REQUIRE_FALSE(legacy);
  CHECK(legacy.error().contains("cost"));
  CHECK_FALSE(content::ParseActionCatalog(
      Replaced(csv, ",70000,", ",2147483648,"), hits));
}

TEST_CASE("Native recovery delays extend past the imported weapon sentinel",
          "[action-catalog][wide-recovery]") {
  auto imported = support::SyntheticActions();
  auto& catalog = imported.definitions;
  catalog.actions[kFirstWithHit].recovery_delay = 512;
  CHECK(content::ParseActionCatalog(content::FormatActions(catalog),
                                    content::FormatActionHits(catalog)) ==
        catalog);
  const auto legacy = extract::ReconstructActionSource(imported);
  REQUIRE_FALSE(legacy);
  CHECK(legacy.error().contains("recovery delay"));
}

TEST_CASE("Action export refuses lossy packed fields and absent-hit aliases",
          "[action-catalog]") {
  auto imported = support::SyntheticActions();
  auto& rule = imported.definitions.actions[kFirstWithHit];
  REQUIRE(rule.hits[0]);
  if (!rule.hits[0]) return;
  SECTION("four-bit category") {
    rule.category.policy = static_cast<content::ActionCategoryPolicy>(16);
  }
  SECTION("native category") {
    rule.category.native_id = "action-category.extra";
  }
  SECTION("range angle") { rule.range.angle = 32; }
  SECTION("area shape") { rule.area.shape = 8; }
  SECTION("unknown behavior") { rule.behavior |= 1U << 20; }
  SECTION("AI provenance") {
    imported.originals[kFirstWithHit].unused_ai_bits = 16;
  }
  SECTION("five-bit factor") { rule.hits[0]->stat_factor = 32; }
  SECTION("empty second hit") { rule.hits[1] = content::ActionHit{}; }
  const auto result = extract::ReconstructActionSource(imported);
  REQUIRE_FALSE(result);
  CHECK(result.error().contains(rule.id));
}

TEST_CASE("Action source refuses codes the schema cannot name",
          "[action-catalog]") {
  constexpr std::uint8_t kUnnamed = 63;
  const auto prerequisite =
      SourceWithHitField(&content::ActionHit::prerequisite, kUnnamed);
  const auto refused = extract::DecodeActions(prerequisite);
  REQUIRE_FALSE(refused);
  CHECK(refused.error().contains("prerequisite"));
  const auto calculator =
      SourceWithHitField(&content::ActionHit::stat_calculator, kUnnamed);
  const auto unnamed = extract::DecodeActions(calculator);
  REQUIRE_FALSE(unnamed);
  CHECK(unnamed.error().contains("stat_calculator"));
  constexpr auto kPastEffects = static_cast<content::HitEffect>(70);
  const auto effect =
      SourceWithHitField(&content::ActionHit::effect, kPastEffects);
  const auto unknown = extract::DecodeActions(effect);
  REQUIRE_FALSE(unknown);
  CHECK(unknown.error().contains("effect"));
}

TEST_CASE(
    "Action tables lead with a plain-text name and spell every value in words",
    "[action-catalog][content-tables]") {
  const auto synthetic = support::SyntheticActions().definitions;
  const auto actions = content::FormatActions(synthetic);
  const auto hits = content::FormatActionHits(synthetic);
  CHECK(actions.starts_with(
      "id,name,legacy_id,kind,category,cost,recovery_delay,camera_zoom,"
      "effect_package,range_x,"));
  CHECK(actions.contains(
      "action.placeholder-empty,untitled,0,none,action-category.environment,"));
  CHECK(actions.contains("action.rend,Rend {level},7,trap,"));
  CHECK(actions.contains(kNamedPackage));
  CHECK(hits.starts_with(
      "action,slot,effect,prerequisite,hit_function,stat_calculator,"
      "stat_factor,damage_type,affinity\n"));
  CHECK(hits.contains(kNamedEffect));
  CHECK(content::ParseActionCatalog(actions, hits) == synthetic);
}

TEST_CASE("Committed action schemas match the authoring contract",
          "[action-catalog][content-tables]") {
  const std::filesystem::path folder{
      "Native\\Content\\schemas\\catalogs\\battle"};
  auto actions = ReadText(folder / "actions.schema.json");
  auto hits = ReadText(folder / "action-hits.schema.json");
  std::erase(actions, '\r');
  std::erase(hits, '\r');
  CHECK(actions == content::FormatTableSchema(content::ActionsSpec()));
  CHECK(hits == content::FormatTableSchema(content::ActionHitsSpec()));
}

TEST_CASE("Action schema refuses unknown duplicate and unfit values",
          "[action-catalog]") {
  const ActionTables tables;
  const auto& [synthetic, actions, hits] = tables;
  CHECK(Parses(actions, hits));
  CHECK_FALSE(Parses(Replaced(actions, ",trap,", ",imaginary,"), hits));
  const auto numeric =
      content::ParseActionCatalog(Replaced(actions, ",trap,", ",7,"), hits);
  REQUIRE(numeric);
  if (numeric) CHECK(*numeric == synthetic);
  CHECK_FALSE(Parses(Replaced(actions, ",trap,", ",8,"), hits));
  CHECK_FALSE(Parses(Replaced(actions, "action-category.environment",
                              "action-category.imaginary"),
                     hits));
  CHECK_FALSE(Parses(Replaced(actions, "harmful", "bit15"), hits));
  CHECK_FALSE(Parses(
      Replaced(actions, "menu-action", "menu-action|menu-action"), hits));
}

TEST_CASE(
    "Placeholder aliases never override authored actions or retarget edited "
    "slots",
    "[action-catalog][action-roles]") {
  auto catalog = support::SyntheticActions().definitions;
  constexpr auto kOld = "action.untitled-000";
  CHECK(catalog.RuleByIdentity(kOld) == &catalog.actions.front());
  catalog.actions.front().id = "action.authored-replacement";
  CHECK_FALSE(catalog.RuntimeIndex(kOld));
  catalog.actions.front().id = "action.placeholder-empty";
  catalog.native_actions.emplace_back().id = kOld;
  CHECK(catalog.RuleByIdentity(kOld) == &catalog.native_actions.front());
  CHECK_FALSE(catalog.LegacyId(kOld));
}

TEST_CASE("Action catalog addresses authored actions by identity",
          "[action-catalog]") {
  ActionTables tables;
  tables.actions +=
      "action.native-test,Native test,,none,action-category.environment,"
      "0,0,follow,none,0,0,0,none,0,0,0,0,none,0,none\n";

  auto catalog = content::ParseActionCatalog(tables.actions, tables.hits);

  REQUIRE(catalog);
  REQUIRE(catalog->native_actions.size() == 1);
  CHECK(catalog->RuleByIdentity("action.native-test") ==
        &catalog->native_actions.front());
  CHECK(catalog->RuleByRuntimeIndex(256) == &catalog->native_actions.front());
  CHECK(catalog->RuntimeIndex("action.native-test") == 256);
  CHECK_FALSE(catalog->LegacyId("action.native-test"));
  CHECK(content::ParseActionCatalog(content::FormatActions(*catalog),
                                    content::FormatActionHits(*catalog)) ==
        catalog);
}

TEST_CASE(
    "Action catalog parses runtime indices beyond the legacy halfword range",
    "[action-catalog]") {
  ActionTables tables;
  constexpr std::size_t runtime_index = 65536;
  const std::size_t last_native_index = runtime_index - content::kActionCount;
  for (std::size_t index = 0; index <= last_native_index; ++index) {
    tables.actions += std::format(
        "action.native-{0},Native,,none,action-category.environment,"
        "0,0,follow,none,0,0,0,none,0,0,0,0,none,0,none\n",
        index);
  }

  const auto catalog = content::ParseActionCatalog(tables.actions, tables.hits);

  REQUIRE(catalog);
  CHECK(catalog->RuntimeIndex(
            std::format("action.native-{}", last_native_index)) ==
        static_cast<int>(runtime_index));
  CHECK(catalog->RuleByRuntimeIndex(static_cast<int>(runtime_index)) !=
        nullptr);
}

TEST_CASE("Action catalog runtime indices exceed the legacy halfword range",
          "[action-catalog]") {
  content::ActionCatalog catalog;
  constexpr std::size_t runtime_index = 70000;
  catalog.native_actions.resize(runtime_index - content::kActionCount + 1);
  catalog.native_actions.back().id = "action.native-wide";

  CHECK(catalog.RuntimeIndex("action.native-wide") ==
        static_cast<int>(runtime_index));
  CHECK(catalog.RuleByRuntimeIndex(static_cast<int>(runtime_index)) ==
        &catalog.native_actions.back());
}

TEST_CASE("Action hit effects read by name or by legacy code",
          "[action-catalog]") {
  const ActionTables tables;
  const auto& [synthetic, actions, hits] = tables;
  const auto numeric_effect = content::ParseActionCatalog(
      actions, Replaced(hits, kNamedEffect, kNumericEffect));
  REQUIRE(numeric_effect);
  if (numeric_effect) CHECK(*numeric_effect == synthetic);
  CHECK_FALSE(Parses(actions,
                     Replaced(hits, kNamedEffect, "action.move-ab,first,70,")));
  CHECK_FALSE(Parses(
      actions, Replaced(hits, kNamedEffect, "action.move-ab,first,heal,")));
}

TEST_CASE("Action effects name each package by its first titled action",
          "[action-catalog]") {
  extract::PerAction<std::uint8_t> numbers{};
  content::ActionIds ids;
  ids[0] = "action.untitled-000";
  numbers[0] = 9;
  ids[1] = "action.normal";
  numbers[1] = 9;
  ids[2] = "action.rend";
  numbers[2] = 9;
  ids[3] = "action.untitled-003";
  numbers[3] = 40;
  ids[4] = "action.gust";
  const auto effects = extract::ActionEffectIds(numbers, ids);
  REQUIRE(effects);
  if (!effects) return;
  // Package 9 takes the first titled action's name; package 40, played only
  // by an untitled action, its number. Package 0 plays none.
  CHECK(effects->ByNumber() ==
        std::map<std::uint32_t, std::string>{{9, "effect.normal"},
                                             {40, "effect.untitled-040"}});
  CHECK(extract::PlayedEffectId(*effects, 9) == "effect.normal");
  CHECK(extract::PlayedEffectId(*effects, 77) == "effect.untitled-077");
}

TEST_CASE("Action effects resolve through the published effect ids",
          "[action-catalog][live]") {
  support::ActionRoot root;
  CHECK(content::DataStore::Get()->ActionEffect(0) == 0);
  CHECK_FALSE(content::DataStore::Get()->ActionEffect(256));
  CHECK_FALSE(content::DataStore::Get()->ActionEffect(-1));
  CHECK(content::DataStore::Get()->ActionEffect(kNamedPackageAction) ==
        kNamedPackageNumber);

  // A layer may play another published effect, but no unpublished one.
  root.Write(
      "catalog-layers.json",
      R"({"schema":"vs.catalog-layers","schema_version":1,"layers":["mods/fx"]})");
  root.Write("mods/fx/catalogs/battle/actions.csv",
             "id,effect_package\naction.rend,effect.move-ab\n");
  root.Open();
  CHECK(content::DataStore::Get()->ActionEffect(kNamedPackageAction) == 5);
  root.Write("mods/fx/catalogs/battle/actions.csv",
             "id,effect_package\naction.rend,effect.imaginary\n");
  const auto refused = content::DataStore::Open(root.Root());
  REQUIRE_FALSE(refused);
  CHECK(refused.error().contains("effect.imaginary"));
}

TEST_CASE("Legacy action export refuses a named package above a byte",
          "[action-catalog]") {
  auto imported = support::SyntheticActions();
  REQUIRE(imported.effects.Add(300, "effect.high-package"));
  imported.definitions.actions[kNamedPackageAction].effect =
      "effect.high-package";
  const auto encoded = extract::ReconstructActionSource(imported);
  REQUIRE_FALSE(encoded);
  CHECK(encoded.error().contains("effect.high-package"));
}

TEST_CASE("Action schema refuses unfit names and inconsistent tables",
          "[action-catalog]") {
  const ActionTables tables;
  const auto& [synthetic, actions, hits] = tables;
  CHECK_FALSE(
      Parses(Replaced(actions, "Rend {level},7,", "Rend {level},6,"), hits));
  CHECK_FALSE(Parses(Replaced(actions, "Rend {level}", ""), hits));
  CHECK_FALSE(Parses(Replaced(actions, "Rend {level}", "Rend\tlevel"), hits));
  CHECK(Parses(Replaced(actions, "Rend {level}", "Abcdefghijklmnopqrstuvw"),
               hits));
  CHECK(Parses(Replaced(actions, "Rend {level}", "Abcdefghijklmnopqrstuvwx"),
               hits));
  CHECK_FALSE(
      Parses(Replaced(actions, "Rend {level}", "Rend{value:item}"), hits));
  const auto invalid = content::ParseActionCatalog(
      Replaced(actions, "Rend {level}", "Rend \xE2\x98\x83"), hits);
  REQUIRE_FALSE(invalid);
  CHECK(invalid.error().contains("action.rend"));
  CHECK(invalid.error().contains("token 5"));
  CHECK_FALSE(Parses(actions.substr(0, actions.rfind("\naction.") + 1), hits));
  CHECK_FALSE(Parses(
      actions, Replaced(hits, "action.move-ab,first", "action.move,first")));
  auto empty = synthetic;
  empty.actions[kFirstWithHit].hits[0] = content::ActionHit{};
  CHECK_FALSE(Parses(actions, content::FormatActionHits(empty)));
}

TEST_CASE(
    "Layered categories retain their identity beyond the original and byte "
    "domains",
    "[action-category-catalog][action-catalog][live]") {
  support::ActionRoot root;
  root.Write(
      "catalog-layers.json",
      R"({"schema":"vs.catalog-layers","schema_version":1,"layers":["mod"]})");
  std::string categories =
      "id,selection,extent,includes_user,aim,target_kinds\n";
  for (int i = 0; i < 260; ++i) {
    categories += std::format(
        "action-category.extra-{},chosen,single,no,limb,hostile\n", i);
  }
  root.Write("mod/catalogs/battle/action-categories.csv", categories);
  root.Write("mod/catalogs/battle/actions.csv",
             "id,category\naction.move-ab,action-category.extra-259\n");
  root.Open();
  const auto* rule = battle::LiveActionRule(kFirstWithHit);
  REQUIRE(rule != nullptr);
  CHECK(rule->category.Identity() == "action-category.extra-259");
  CHECK(battle::RequireLiveActionCategory(rule->category).target_kinds == 4);
  CHECK(battle::DamageDistribution(rule->category.policy) ==
        battle::LimbDistribution::kSplash);
  const auto& published = battle::RequireLiveActionCategoryCatalog();
  CHECK(content::ParseActionCategoryCatalog(
            content::FormatActionCategories(published)) == published);
  const auto* actions = content::DataStore::Get()->Actions();
  REQUIRE(actions != nullptr);
  const auto csv = content::FormatActions(*actions);
  const auto hits = content::FormatActionHits(*actions);
  CHECK(content::ParseActionCatalog(csv, hits, published) == *actions);
  CHECK_FALSE(content::ParseActionCatalog(csv, hits));
}

TEST_CASE(
    "Action hit slots extend in order and refuse sparse or duplicate aliases",
    "[action-catalog][action-hits]") {
  const ActionTables tables;
  const auto extra = [](std::string_view slot) {
    return std::format(
        "action.move-ab,{},apply-strength-up,always-1,gem-modifier,none,0,none,"
        "light\n",
        slot);
  };
  const auto parsed = content::ParseActionCatalog(
      tables.actions, tables.hits + extra("3") + extra("2"));
  REQUIRE(parsed);
  if (!parsed) return;
  const auto& rule = parsed->actions[kFirstWithHit];
  REQUIRE(rule.hits.size() == 4);
  CHECK(content::HitAt(rule, 3).effect == content::HitEffect::kApplyStrengthUp);
  CHECK(content::ParseActionCatalog(
            tables.actions, content::FormatActionHits(*parsed)) == *parsed);
  auto imported = support::SyntheticActions();
  imported.definitions = *parsed;
  CHECK_FALSE(extract::ReconstructActionSource(imported));
  CHECK_FALSE(
      content::ParseActionCatalog(tables.actions, tables.hits + extra("0")));
  CHECK_FALSE(
      content::ParseActionCatalog(tables.actions, tables.hits + extra("3")));
  CHECK_FALSE(content::ParseActionCatalog(tables.actions,
                                          tables.hits + extra("2147483646")));
}

TEST_CASE("An action layer adds a third hit without replacing the first two",
          "[action-catalog][action-hits][live]") {
  support::ActionRoot root;
  root.Write(
      "catalog-layers.json",
      R"({"schema":"vs.catalog-layers","schema_version":1,"layers":["mod"]})");
  root.Write("mod/catalogs/battle/action-hits.csv",
             "action,slot,effect,prerequisite,hit_function,stat_calculator,"
             "stat_factor,damage_type,affinity\n"
             "action.move-ab,2,recover-hp,always-1,gem-modifier,item-recovery,"
             "37,none,light\n");
  root.Open();
  const auto* rule = battle::LiveActionRule(kFirstWithHit);
  REQUIRE(rule != nullptr);
  REQUIRE(rule->hits.size() == 3);
  CHECK(rule->hits[0] == root.definitions.actions[kFirstWithHit].hits[0]);
  CHECK(rule->hits[1] == root.definitions.actions[kFirstWithHit].hits[1]);
  CHECK(content::HitAt(*rule, 2).stat_factor == 37);
}

namespace {
void CheckActionStartup() {
  namespace effects = VS::Effects;
  auto saved = effects::plugins::BoundTemplates();
  const content::EffectStyles styles{
      effects::trailAdditiveColors, effects::trailColors,
      effects::actionVariantValues, effects::pairedParticleColorPresets,
      effects::particleColorPresetTable};
  const auto failed =
      content::LoadCatalogBackedGlobals(*content::DataStore::Get());
  effects::BindLiveEffectStyles(styles);
  REQUIRE(effects::plugins::BindTemplates(std::move(saved)));
  CHECK(failed == 0);
}

void PublishStartupEffects(const support::ActionRoot& root) {
  support::WriteTemplateSources(root);
  const auto published_effects =
      extract::ConvertEffectTemplates(root.Root(), false);
  if (!published_effects) FAIL(published_effects.error());
  root.Open();
  const auto* published = content::DataStore::Get()->Actions();
  REQUIRE(published != nullptr);
  CHECK(*published == root.definitions);
}
}  // namespace

TEST_CASE("Action layer reaches the live table and a missing catalog",
          "[action-catalog][live]") {
  support::ActionRoot root;
  PublishStartupEffects(root);
  CheckActionStartup();

  root.Write(
      "catalog-layers.json",
      R"({"schema":"vs.catalog-layers","schema_version":1,"layers":["mods/tweak"]})");
  root.Write("mods/tweak/catalogs/battle/actions.csv",
             "id,cost\naction.move-ab,99\n");
  root.Write("mods/tweak/catalogs/battle/action-hits.csv",
             "action,slot,stat_factor\naction.move-ab,first,31\n");
  root.Open();
  CheckActionStartup();
  const auto* layered = battle::LiveActionRule(kFirstWithHit);
  REQUIRE(layered != nullptr);
  if (layered == nullptr) return;
  CHECK(layered->cost == 99);
  const auto& first = layered->hits[0];
  REQUIRE(first.has_value());
  if (first) CHECK(first->stat_factor == 31);
  const auto* other = battle::LiveActionRule(2);
  REQUIRE(other != nullptr);
  if (other != nullptr) CHECK(other->cost == root.definitions.actions[2].cost);
}

TEST_CASE("Native hit factors exceed five bits without wrapping at a byte",
          "[action-catalog][live]") {
  support::ActionRoot root;
  root.Write(
      "catalog-layers.json",
      R"({"schema":"vs.catalog-layers","schema_version":1,"layers":["mod"]})");
  constexpr auto kPatch = "mod/catalogs/battle/action-hits.csv";
  root.Write(kPatch, "action,slot,stat_factor\naction.move-ab,first,255\n");
  root.Open();
  const auto* rule = battle::LiveActionRule(kFirstWithHit);
  REQUIRE(rule != nullptr);
  CHECK(content::HitAt(*rule, 0).stat_factor == 255);
  root.Write(kPatch, "action,slot,stat_factor\naction.move-ab,first,256\n");
  const auto refused = content::DataStore::Open(root.Root());
  REQUIRE_FALSE(refused);
  CHECK(refused.error().contains("stat_factor"));
  CHECK(battle::LiveActionRule(kFirstWithHit) == rule);
}

TEST_CASE("Action table is left alone when the catalog is not published",
          "[action-catalog][live]") {
  support::ActionRoot published;
  const auto* original = battle::LiveActionRule(kFirstWithHit);
  REQUIRE(original != nullptr);
  {
    support::ActionCategoryRoot root;
    CHECK(content::DataStore::Get()->Actions() == nullptr);
    CHECK(content::LoadCatalogBackedGlobals(*content::DataStore::Get()) == 1);
    CHECK(battle::LiveActionRule(kFirstWithHit) == nullptr);
  }
  CHECK(battle::LiveActionRule(kFirstWithHit) == original);
}

// Keep the historical regression names. Only the offline exporter rebuilds
// records; its inputs are the live rules and the import-only provenance.
TEST_CASE("Action table bridge reproduces the original record layout",
          "[action-catalog][extract]") {
  support::ActionRoot root;
  auto imported = support::SyntheticActions();
  const auto* store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  REQUIRE(store->Actions() != nullptr);
  imported.definitions = *store->Actions();
  CHECK(extract::ReconstructActionSource(imported) == SyntheticSection());
  root.definitions.actions[3].name = "Abcdefghijklmnopqrstuvwx";
  root.Write(content::kActionsPath, content::FormatActions(root.definitions));
  REQUIRE(content::DataStore::Open(root.Root()));
  const auto* loaded = content::DataStore::Get();
  REQUIRE(loaded != nullptr);
  REQUIRE(loaded->Actions() != nullptr);
  imported.definitions = *loaded->Actions();
  CHECK(imported.definitions.actions[3].name ==
        root.definitions.actions[3].name);
  const auto refused = extract::ReconstructActionSource(imported);
  REQUIRE_FALSE(refused);
  CHECK(refused.error().contains(root.definitions.actions[3].id));
  root.definitions.actions[3].name = "Spell {bad}";
  root.Write(content::kActionsPath, content::FormatActions(root.definitions));
  CHECK_FALSE(content::DataStore::Open(root.Root()));
  CHECK(content::DataStore::Get() == loaded);
  CHECK(*loaded->Actions() == imported.definitions);
}

TEST_CASE("Action bridge fills the live table from the configured disc",
          "[action-catalog][content-tables][extract]") {
  const auto section = ConfiguredSection();
  if (section.empty()) SKIP("configured extracted executable is unavailable");
  auto imported = extract::DecodeActions(section);
  REQUIRE(imported);
  if (!imported) return;
  const content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::OpenShared("Native\\data"));
  const auto* actions = content::DataStore::Get()->Actions();
  REQUIRE(actions != nullptr);
  for (std::size_t i = 0; i < actions->actions.size(); ++i) {
    const auto index = static_cast<int>(i);
    CHECK(battle::LiveActionRule(index) == &actions->actions[i]);
    CHECK(battle::RequireLiveActionEffect(index) ==
          std::to_integer<std::uint8_t>(section[i * kRecord + 1]));
  }
  imported->definitions = *actions;
  CHECK(extract::ReconstructActionSource(*imported) == section);
}

TEST_CASE("Action catalog without action categories is refused with the fix",
          "[action-catalog]") {
  support::ScratchDataRoot root("test-action");
  root.Write(content::DataStore::ManifestName, "lba\tsize\tform\tpath\n");
  content::ConversionManifest manifest;
  support::AddActionCatalog(root.Root(),
                            support::SyntheticActions().definitions, manifest);
  const auto written = extract::WriteConversionManifest(root.Root(), manifest);
  REQUIRE(written);
  const auto opened = content::DataStore::Open(root.Root());
  REQUIRE_FALSE(opened);
  CHECK(opened.error().contains("action categories"));
}

TEST_CASE(
    "Action converter preserves ownership edits and repairs missing schemas",
    "[action-catalog]") {
  support::ActionRoot root;
  Source(root, "source");
  const auto data = root.Root() / "source";
  REQUIRE(extract::ConvertDiscActions(data, false));
  const auto csv = data / content::kActionsPath;
  const auto text = ReadText(csv);
  const auto stamp = std::filesystem::last_write_time(csv);
  std::filesystem::remove(data / "catalogs/battle/actions.schema.json");
  REQUIRE(extract::ConvertDiscActions(data, false));
  CHECK(ReadText(csv) == text);
  CHECK(std::filesystem::last_write_time(csv) == stamp);
  const auto repeat = extract::ConvertDiscActions(data, false);
  REQUIRE(repeat);
  if (repeat) CHECK(repeat->unchanged == 1);
  Source(root, "foreign");
  root.Write("foreign/catalogs/battle/actions.csv", "not owned");
  CHECK_FALSE(extract::ConvertDiscActions(root.Root() / "foreign", true));
}

TEST_CASE(
    "Action converter refuses stale sources without replacing authored data",
    "[action-catalog]") {
  support::ActionRoot root;
  Source(root, "source");
  const auto data = root.Root() / "source";
  REQUIRE(extract::ConvertDiscActions(data, false));
  const auto csv = data / content::kActionsPath;
  const auto original = ReadText(csv);
  auto source = ReadText(data / "disc/SLUS_010.40");
  source.front() = 'x';
  root.Write("source/disc/SLUS_010.40", source);
  CHECK_FALSE(extract::ConvertDiscActions(data, false));
  CHECK(ReadText(csv) == original);
}

TEST_CASE(
    "Action authoring skips a root without tables and refuses half of one",
    "[action-catalog]") {
  support::ScratchDataRoot root("test-action");
  const auto absent = extract::UpgradeActionAuthoring(root.Root());
  REQUIRE(absent);
  if (absent) CHECK(absent->written == 0);
  root.Write(content::kActionsPath, ActionTables{}.actions);
  CHECK_FALSE(extract::UpgradeActionAuthoring(root.Root()));
}

TEST_CASE("Native categories survive authoring but cannot alias an import slot",
          "[action-catalog][action-category-catalog]") {
  auto imported = support::SyntheticActions();
  auto categories = support::OriginalActionCategories();
  auto& category = imported.definitions.actions[kFirstWithHit].category;
  category = {content::ActionCategoryPolicy::kDirectLimb,
              "action-category.strike"};
  REQUIRE(categories.AddNativeRule(
      category.native_id,
      content::ActionCategoryRule{.needs_target_selection = true,
                                  .targets_body_parts = true,
                                  .target_kinds = 4}));
  const auto packed = extract::ReconstructActionSource(imported);
  REQUIRE_FALSE(packed);
  CHECK(packed.error().contains(category.native_id));
  support::ScratchDataRoot root("test-action");
  const auto actions = content::FormatActions(imported.definitions);
  root.Write(content::kActionsPath, actions);
  root.Write(content::kActionHitsPath,
             content::FormatActionHits(imported.definitions));
  CHECK_FALSE(extract::UpgradeActionAuthoring(root.Root()));
  root.Write(content::kActionCategoriesPath,
             content::FormatActionCategories(categories));
  REQUIRE(extract::UpgradeActionAuthoring(root.Root()));
  CHECK(AuthoredActionFiles(root.Root()).front() == actions);
  const auto repeat = extract::UpgradeActionAuthoring(root.Root());
  REQUIRE(repeat);
  if (repeat) CHECK(repeat->written == 0);
}

TEST_CASE("Action authoring names numeric effects and refreshes schemas once",
          "[action-catalog]") {
  using Counts = std::pair<std::size_t, std::size_t>;
  support::ScratchDataRoot root("test-action");
  const ActionTables tables;
  const auto& [synthetic, actions, hits] = tables;
  root.Write(content::kActionsPath, actions);
  root.Write(content::kActionHitsPath,
             Replaced(hits, kNamedEffect, kNumericEffect));
  root.Write("catalogs/battle/action-hits.schema.json", "{}\n");
  const auto upgraded = extract::UpgradeActionAuthoring(root.Root());
  REQUIRE(upgraded);
  if (!upgraded) return;
  CHECK(Counts{upgraded->named_values, upgraded->written} == Counts{1, 3});
  CHECK(AuthoredActionFiles(root.Root()) ==
        std::vector<std::string>{
            actions, hits, content::FormatTableSchema(content::ActionsSpec()),
            content::FormatTableSchema(content::ActionHitsSpec())});
  const auto repeat = extract::UpgradeActionAuthoring(root.Root());
  REQUIRE(repeat);
  if (repeat) CHECK(Counts{repeat->named_values, repeat->written} == Counts{});
}

TEST_CASE("Action hits read and rewrite the earlier names of renamed values",
          "[action-catalog]") {
  using Counts = std::pair<std::size_t, std::size_t>;
  const ActionTables tables;
  const auto& [synthetic, actions, hits] = tables;
  const auto [earlier, respelled] = WithEarlierNames(hits);
  const auto read = content::ParseActionCatalog(actions, earlier);
  REQUIRE(read);
  if (read) CHECK(*read == synthetic);
  support::ScratchDataRoot root("test-action");
  root.Write(content::kActionsPath, actions);
  root.Write(content::kActionHitsPath, earlier);
  const auto upgraded = extract::UpgradeActionAuthoring(root.Root());
  REQUIRE(upgraded);
  if (!upgraded) return;
  const Counts wanted{respelled, 3};
  CHECK(wanted == Counts{upgraded->named_values, upgraded->written});
  CHECK(AuthoredActionFiles(root.Root()).at(1) == hits);
  const auto repeat = extract::UpgradeActionAuthoring(root.Root());
  REQUIRE(repeat);
  if (repeat) CHECK(Counts{repeat->named_values, repeat->written} == Counts{});
}

TEST_CASE("Action authoring renames effect_id and names its packages once",
          "[action-catalog]") {
  using Counts = std::array<std::size_t, 3>;
  const ActionTables tables;
  const auto& [synthetic, actions, hits] = tables;
  const auto [legacy, respelled] = WithEffectIds(actions);
  // The effect ids come from the root's executable.
  support::ScratchDataRoot root("test-action");
  Source(root, "");
  root.Write(content::kActionsPath, legacy);
  root.Write(content::kActionHitsPath, hits);
  const auto upgraded = extract::UpgradeActionAuthoring(root.Root());
  REQUIRE(upgraded);
  if (!upgraded) return;
  const Counts wanted{1, respelled, 3};
  CHECK(wanted == Counts{upgraded->renamed_columns, upgraded->named_values,
                         upgraded->written});
  CHECK(AuthoredActionFiles(root.Root()).at(0) == actions);
  const auto repeat = extract::UpgradeActionAuthoring(root.Root());
  REQUIRE(repeat);
  if (repeat) {
    const Counts again{repeat->renamed_columns, repeat->named_values,
                       repeat->written};
    CHECK(again == Counts{});
  }
}

TEST_CASE("Action effects are the effect packages the data publishes",
          "[action-catalog][content-tables][extract]") {
  const auto section = ConfiguredSection();
  if (section.empty()) SKIP("configured extracted executable is unavailable");
  if (!content::DataStore::OpenShared("Native\\data")) {
    SKIP("Extracted Native/data is unavailable");
  }
  const auto* store = content::DataStore::Get();
  const auto* manifest = store == nullptr ? nullptr : store->Conversions();
  REQUIRE(manifest != nullptr);
  if (manifest == nullptr) return;
  const auto published = content::PublishedEffectIds(*manifest);
  REQUIRE(published);
  const auto imported = extract::DecodeActions(section);
  REQUIRE(imported);
  if (!published || !imported) return;
  // Every package an action plays is a package file, published under the id
  // the action table names it by.
  for (const auto& [number, id] : imported->effects.ByNumber()) {
    INFO(id);
    CHECK(store->Find(std::format("EFFECT/E{:03}.P", number)) != nullptr);
    const std::string* bound = published->IdOf(number);
    CHECK((bound != nullptr && *bound == id));
  }
}

TEST_CASE("Action configured executable reloads all 256 actions exactly",
          "[action-catalog][content-tables][extract]") {
  const auto section = ConfiguredSection();
  if (section.empty()) SKIP("configured extracted executable is unavailable");
  const auto imported = extract::DecodeActions(section);
  REQUIRE(imported);
  if (!imported) return;
  CHECK(extract::ReconstructActionSource(*imported) == section);
}

TEST_CASE(
    "Action persisted provenance and tables reload the configured executable",
    "[action-catalog][content-tables][extract]") {
  const auto section = ConfiguredSection();
  if (section.empty()) SKIP("configured extracted executable is unavailable");
  const auto imported = extract::DecodeActions(section);
  REQUIRE(imported);
  if (!imported) return;
  const auto data = std::filesystem::path("Native\\data");
  const auto provenance =
      extract::ReadFileBytes(data / extract::kActionImportPath);
  REQUIRE(provenance);
  if (!provenance) return;
  const auto restored = extract::ParseActionProvenance(*provenance);
  REQUIRE(restored);
  if (!restored) return;
  CHECK(extract::ReconstructActionSource(
            {*restored, imported->definitions, imported->effects}) == section);
  const auto published =
      content::ParseActionCatalog(ReadText(data / content::kActionsPath),
                                  ReadText(data / content::kActionHitsPath));
  REQUIRE(published);
  if (published) CHECK(*published == imported->definitions);
}

TEST_CASE("Action catalog names the original actions of the configured disc",
          "[action-catalog][content-tables][extract]") {
  const auto section = ConfiguredSection();
  if (section.empty()) SKIP("configured extracted executable is unavailable");
  const auto imported = extract::DecodeActions(section);
  REQUIRE(imported);
  if (!imported) return;
  const auto& actions = imported->definitions.actions;
  constexpr std::size_t kNormal = 1;
  constexpr std::size_t kWhistleSting = 184;
  CHECK(actions[kNormal].id == "action.normal");
  CHECK(actions[kNormal].name == "Normal");
  CHECK(actions[0].id == "action.placeholder-empty");
  for (const auto& role : content::PlaceholderActions()) {
    const auto& catalog = imported->definitions;
    CHECK(catalog.LegacyId(role.previous) == role.legacy);
    CHECK(catalog.RuleByIdentity(role.previous) == &actions.at(role.legacy));
    CHECK(catalog.RuleByIdentity(role.id) == &actions.at(role.legacy));
  }
  CHECK(actions[kWhistleSting].id == "action.whistle-sting");
}

TEST_CASE("Action ids match the break art slugs of the learning catalog",
          "[action-catalog][content-tables][extract]") {
  const auto section = ConfiguredSection();
  if (section.empty()) SKIP("configured extracted executable is unavailable");
  const auto imported = extract::DecodeActions(section);
  REQUIRE(imported);
  if (!imported) return;
  const auto& actions = imported->definitions.actions;
  // The learning catalog names every break art by the slug the action table
  // derives from its in-game name.
  const auto& learning = content::BreakArtLearningSpec().columns;
  const auto action_column =
      std::ranges::find(learning, "action", &content::ColumnSpec::name);
  REQUIRE(action_column != learning.end());
  if (action_column == learning.end()) return;
  CHECK(action_column->type == content::ColumnType::kId);
  for (int category = 0; category < 10; ++category) {
    for (int tier = 1; tier <= 4; ++tier) {
      const auto action = content::BreakArtLearningAction(category, tier);
      CHECK(content::BreakArtActionIdentity(category, tier) ==
            actions[static_cast<std::size_t>(action)].id);
    }
  }
}

namespace {
// Use the real effect identities without loading any package or touching the
// installed catalogs. The three tables below are the only editable inputs.
void PublishActionSample(const support::ScratchDataRoot& root) {
  const std::filesystem::path data{"Native\\data"};
  auto input = content::LoadConversionManifest(data);
  if (!input) FAIL(input.error());
  if (!*input) SKIP("Extracted action catalogs unavailable");
  content::ConversionManifest sample;
  for (const auto& output : (*input)->outputs) {
    const bool table = output.id == content::kActionOutputId ||
                       output.id == content::kActionCategoryOutputId;
    if (!table && output.converter != content::kEffectPackageConverter.name) {
      continue;
    }
    sample.converters.emplace(output.converter,
                              (*input)->converters.at(output.converter));
    sample.outputs.push_back(output);
    if (table) {
      for (const auto& file : output.files) {
        root.Write(file, support::ReadTestFile(data / file));
      }
    }
  }
  root.Write(content::DataStore::ManifestName, "lba\tsize\tform\tpath\n");
  const auto written = extract::WriteConversionManifest(root.Root(), sample);
  if (!written) FAIL(written.error());
  root.Open();
}

// Selection and field meanings: ACTION_HITS_COLD_READ.md, seed 520:<family>:2.
void WriteActionSampleEdits(const support::ScratchDataRoot& root) {
  root.Write(
      "catalog-layers.json",
      R"({"schema":"vs.catalog-layers","schema_version":1,"layers":["mod"]})");
  root.Write("mod/catalogs/battle/actions.csv",
             "id,camera_zoom\n"
             "action.acid-flow,follow\n"
             "action.acrid-ooze,zoom-out\n"
             "action.enlighten,hold\n"
             "action.herakles,follow\n"
             "action.explosion-4,zoom-in\n");
  root.Write("mod/catalogs/battle/action-hits.csv",
             "action,slot,effect\n"
             "action.gravity,first,drain-mp\n"
             "action.raven-eye,second,apply-curse\n"
             "action.hp-up,first,random-max-mp-increase\n"
             "action.blasphemous-howl,first,drain-weapon-pp\n"
             "action.int-up,first,random-agility-increase\n");
  root.Write("mod/catalogs/battle/action-categories.csv",
             "id,target_kinds\n"
             "action-category.environment,leader\n"
             "action-category.source-area-limb-including-user,leader|hostile\n"
             "action-category.ground-area-limb,hostile\n"
             "action-category.direct-actor-including-user,leader|neutral\n"
             "action-category.unused,neutral\n");
}

void ApplyExpectedActionEdits(content::ActionCatalog& actions,
                              content::ActionCategoryCatalog& categories) {
  const auto rule = [&](std::string_view id) -> content::ActionRule& {
    const auto slot = actions.LegacyId(id);
    if (!slot) FAIL(id);
    return actions.actions.at(*slot);
  };
  rule("action.acid-flow").camera_zoom = 0;
  rule("action.acrid-ooze").camera_zoom = 2;
  rule("action.enlighten").camera_zoom = 3;
  rule("action.herakles").camera_zoom = 0;
  rule("action.explosion-4").camera_zoom = 1;
  const auto hit = [&](std::string_view id, std::size_t slot,
                       content::HitEffect effect) {
    auto& selected = rule(id).hits.at(slot);
    if (!selected) FAIL(id);
    selected->effect = effect;
  };
  using enum content::HitEffect;
  hit("action.gravity", 0, kDrainMp);
  hit("action.raven-eye", 1, kApplyCurse);
  hit("action.hp-up", 0, kRandomMaxMpIncrease);
  hit("action.blasphemous-howl", 0, kDrainWeaponPp);
  hit("action.int-up", 0, kRandomAgilityIncrease);
  const auto mask = [&](content::ActionCategoryPolicy policy, unsigned kinds) {
    categories.rules.at(static_cast<std::size_t>(policy)).target_kinds = kinds;
  };
  using enum content::ActionCategoryPolicy;
  mask(kEnvironment, 1);
  mask(kSourceAreaLimbIncludingUser, 5);
  mask(kGroundAreaLimb, 4);
  mask(kDirectActorIncludingUser, 3);
  mask(kUnused, 2);
}

void CheckActionSample(const content::ActionCatalog& actions,
                       const content::ActionCategoryCatalog& categories) {
  const auto* live = battle::LiveActionCatalog();
  REQUIRE(live != nullptr);
  CHECK(*live == actions);
  CHECK(battle::RequireLiveActionCategoryCatalog() == categories);
  CHECK(content::ParseActionCategoryCatalog(
            content::FormatActionCategories(categories)) == categories);
  CHECK(content::ParseActionCatalog(content::FormatActions(*live),
                                    content::FormatActionHits(*live),
                                    categories) == actions);
}
}  // namespace

TEST_CASE(
    "Seeded actions hits and categories survive layered publication and "
    "removal",
    "[action-cold-read][action-catalog][extract]") {
  const support::ScratchDataRoot root("action-cold-read");
  PublishActionSample(root);
  const auto* original = battle::LiveActionCatalog();
  REQUIRE(original != nullptr);
  const auto actions = *original;
  const auto categories = battle::RequireLiveActionCategoryCatalog();
  auto edited = actions;
  auto edited_categories = categories;
  ApplyExpectedActionEdits(edited, edited_categories);
  WriteActionSampleEdits(root);
  root.Open();
  CheckActionSample(edited, edited_categories);
  root.Open();
  CheckActionSample(edited, edited_categories);
  REQUIRE(std::filesystem::remove(root.Root() / "catalog-layers.json"));
  root.Open();
  CheckActionSample(actions, categories);
}
