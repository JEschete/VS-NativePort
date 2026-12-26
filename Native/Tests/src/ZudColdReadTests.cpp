#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/ActorArchetype.hpp"
#include "Content/ActorAssets.hpp"
#include "Content/ConvertedModels.hpp"
#include "Content/DataStore.hpp"
#include "Content/JsonText.hpp"
#include "Content/SeqFile.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/WepModelFiles.hpp"
#include "Content/ZudFile.hpp"
#include "Menu/EnemyPreviewFakeHost.hpp"
#include "Menu/Score/EncyclopediaPreview.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/SeqClipPlayback.hpp"

// The seeded enemy archetype cold read (#200,
// Docs/pipeline/ZUD_COLD_READ.md): each sampled record of the extracted
// archetypes takes the authoring edit its reading names. The edited JSON reads
// and writes back, undoes to the original, and resolves as a load resolves it;
// a header edit changes the identity bytes and the encyclopedia preview's
// requests as recorded, a part edit swaps in the part it names, and a motion
// edit leaves a bank that validates, still encodes to a SEQ file that plays as
// it does, and plays or maps differently.
namespace {

namespace content = VS::Content;
namespace score = VS::Menu::Score;
using Definition = std::shared_ptr<const content::ActorArchetypeDefinition>;
using JsonPointer = content::JsonDocument::json_pointer;
using Requests = std::vector<content::ActorAssetRequest>;
using VS::test_support::ColdReadEdited;
using VS::test_support::ErrorOf;
using VS::test_support::PlayClip;
using VS::test_support::Required;

// A preview code that names an enemy without a companion.
constexpr int kPreviewCode = 7;

// `record` with each own bank it names by its bones read from `json`.
content::JsonDocument Resolved(const content::JsonDocument& json,
                               content::JsonDocument record) {
  for (content::JsonDocument& edit : record.at("edits")) {
    if (!edit.contains("from_bones")) continue;
    const content::JsonDocument& value =
        json.at(JsonPointer(edit.at("pointer").get<std::string>()));
    REQUIRE(value.size() == 2);
    REQUIRE(value.contains("bank"));
    REQUIRE(value.at("bones") == edit.at("from_bones"));
    edit["from"] = value;
  }
  return record;
}

// The edits outside the record that go with it, as a record of their own.
content::JsonDocument CompanionEdits(const content::JsonDocument& record) {
  return {{"record", ""},
          {"edits", record.value("with", content::JsonDocument::array())}};
}

template <typename Part>
bool SamePart(const std::shared_ptr<const Part>& left,
              const std::shared_ptr<const Part>& right) {
  if (left == nullptr || right == nullptr) return left == right;
  return *left == *right;
}

void CheckSameParts(const content::ActorArchetypeDefinition& left,
                    const content::ActorArchetypeDefinition& right) {
  CHECK(SamePart(left.body, right.body));
  CHECK(SamePart(left.weapon, right.weapon));
  CHECK(SamePart(left.shield, right.shield));
  CHECK(SamePart(left.common_animation, right.common_animation));
  CHECK(SamePart(left.battle_animation, right.battle_animation));
}

void CheckSameDefinition(const content::ActorArchetypeDefinition& left,
                         const content::ActorArchetypeDefinition& right) {
  CHECK(left.id == right.id);
  CHECK(left.source == right.source);
  CHECK(left.source_sha256 == right.source_sha256);
  CHECK(left.header == right.header);
  CheckSameParts(left, right);
  CHECK(left.body_model_id == right.body_model_id);
  CHECK(left.weapon_model_id == right.weapon_model_id);
  CHECK(left.shield_model_id == right.shield_model_id);
  CHECK(left.common_animation_id == right.common_animation_id);
  CHECK(left.battle_animation_id == right.battle_animation_id);
}

// The identity bytes that differ between the two definitions.
std::vector<std::size_t> IdentityChanges(
    const content::DataStore& store,
    const content::ActorArchetypeDefinition& before,
    const content::ActorArchetypeDefinition& after) {
  const auto left = content::ZudIdentityOf(
      Required(content::ResolveArchetypeHeader(before.header, store.Items())));
  const auto right = content::ZudIdentityOf(
      Required(content::ResolveArchetypeHeader(after.header, store.Items())));
  std::vector<std::size_t> changed;
  for (std::size_t index = 0; index < left.size(); ++index) {
    if (left.at(index) != right.at(index)) changed.push_back(index);
  }
  return changed;
}

// The requests the encyclopedia preview queues for `definition`.
Requests PreviewRequests(const Definition& definition) {
  VS::test_support::EnemyPreviewFakeHost host;
  auto assets = std::make_shared<score::EnemyPreviewAssets>(
      *VS::test_support::NativePreviewAssets());
  assets->archetype = definition;
  host.file.native_assets = assets;
  score::EnemyPreviewState state;
  REQUIRE(score::QueueEnemyModelRead(host, state, kPreviewCode));
  CHECK(score::LoadEnemyModelParts(host, state) == 1);
  CHECK(host.refusals.empty());
  score::FreeEnemyPreview(host, state);
  return host.queued;
}

// The preview request `request` is: the body, weapon, shield, battle or
// common bank of `definition`.
std::string_view PreviewPart(
    const content::ActorAssetRequest& request,
    const content::ActorArchetypeDefinition& definition) {
  using Kind = content::ActorAssetKind;
  if (request.kind == static_cast<std::uint8_t>(Kind::kActorModelParse)) {
    return "body";
  }
  if (request.kind == static_cast<std::uint8_t>(Kind::kWeaponModelParse)) {
    return request.target_slot == score::kEnemyPreviewWeaponSlot ? "weapon"
                                                                 : "shield";
  }
  return request.native_sequence == definition.battle_animation ? "battle"
                                                                : "common";
}

const content::ActorAssetRequest* FindPreviewPart(
    const Requests& requests,
    const content::ActorArchetypeDefinition& definition,
    std::string_view part) {
  for (const content::ActorAssetRequest& request : requests) {
    if (PreviewPart(request, definition) == part) return &request;
  }
  return nullptr;
}

// What an edit changes in one preview request: "<part>.<member>", or the
// part with + or - when the edit adds or drops its request. A bank request
// keeps the material of the request before it, which its parse never reads.
void AddRequestChanges(const content::ActorAssetRequest& before,
                       const content::ActorAssetRequest& after,
                       const std::string& part,
                       std::vector<std::string>& changes) {
  CHECK(before.kind == after.kind);
  CHECK(before.target_slot == after.target_slot);
  CHECK(before.sub_kind == after.sub_kind);
  CHECK(before.texture_slot == after.texture_slot);
  CHECK(before.variant == after.variant);
  CHECK(SamePart(before.native_texture, after.native_texture));
  const bool bank = before.native_sequence != nullptr;
  if (before.model_id != after.model_id) changes.push_back(part + ".model_id");
  if (!bank && before.material != after.material) {
    changes.push_back(part + ".material");
  }
  if (!SamePart(before.native_model, after.native_model) ||
      !SamePart(before.native_weapon, after.native_weapon) ||
      !SamePart(before.native_sequence, after.native_sequence)) {
    changes.push_back(part + ".part");
  }
}

std::vector<std::string> PreviewChanges(const Definition& before,
                                        const Definition& after) {
  const Requests left = PreviewRequests(before);
  const Requests right = PreviewRequests(after);
  std::vector<std::string> changes;
  for (const std::string_view name :
       {"body", "weapon", "shield", "battle", "common"}) {
    const std::string part(name);
    const auto* const was = FindPreviewPart(left, *before, part);
    const auto* const is = FindPreviewPart(right, *after, part);
    if (was == nullptr && is == nullptr) continue;
    if (was == nullptr || is == nullptr) {
      changes.push_back((was == nullptr ? "+" : "-") + part);
      continue;
    }
    AddRequestChanges(*was, *is, part, changes);
  }
  return changes;
}

// A part record's edit swaps in the part its new reference names.
void CheckPart(content::ActorModelResourceScope& scope,
               const content::JsonDocument& record,
               const content::ActorArchetypeDefinition& edited) {
  const auto part = record.at("kind").get<std::string>();
  const content::JsonDocument& to = record.at("edits").at(0).at("to");
  if (to.contains("model")) {
    const auto id = to.at("model").get<std::string>();
    if (part == "body") {
      CHECK(edited.body_model_id == id);
      CHECK(SamePart(edited.body, Required(scope.Character(id))));
      return;
    }
    const auto weapon = Required(scope.Weapon(id));
    const bool shield = part == "shield";
    CHECK((shield ? edited.shield_model_id : edited.weapon_model_id) == id);
    CHECK(SamePart(shield ? edited.shield : edited.weapon, weapon));
    return;
  }
  const auto id = to.at("animation").get<std::string>();
  const auto bank = Required(scope.Animation(id));
  const bool common = part == "common_animation";
  CHECK((common ? edited.common_animation_id : edited.battle_animation_id) ==
        id);
  const auto& file = common ? edited.common_animation : edited.battle_animation;
  REQUIRE(file != nullptr);
  CHECK(*file == bank->animation.file);
}

// The original bank encodes to its ZUD section byte for byte; the edited bank
// validates and encodes to a SEQ file that plays as it does: the same map,
// and each clip the same keys and events.
void CheckEncodes(const content::DataStore& store,
                  const content::ActorArchetypeDefinition& before,
                  const content::SeqFile& original,
                  const content::SeqFile& edited, content::ZudSection section,
                  std::span<const std::uint8_t> events) {
  const content::DataStore::Entry* const entry = store.Find(before.source);
  REQUIRE(entry != nullptr);
  const auto disc = Required(store.ReadAll(*entry));
  const content::ZudFile zud =
      Required(content::DecodeZudFile(std::as_bytes(std::span(disc))));
  CHECK(Required(content::EncodeSeqFile(original, events)) ==
        zud.Section(section));
  const auto valid = content::ValidateSeqBank(edited.bank, edited.bones);
  INFO(ErrorOf(valid));
  CHECK(valid.has_value());
  const auto encoded = Required(content::EncodeSeqFile(edited, events));
  const auto decoded = Required(content::DecodeSeqFile(encoded, events));
  CHECK(decoded.bones == edited.bones);
  CHECK(decoded.bank.map == edited.bank.map);
  const auto bank = std::make_shared<const content::SeqBank>(edited.bank);
  const auto rebuilt = std::make_shared<const content::SeqBank>(decoded.bank);
  REQUIRE(rebuilt->clips.size() == bank->clips.size());
  for (std::size_t clip = 0; clip < bank->clips.size(); ++clip) {
    CAPTURE(clip);
    CHECK(PlayClip(rebuilt, clip, decoded.bones) ==
          PlayClip(bank, clip, edited.bones));
  }
}

// A motion record's edit leaves a bank that encodes and plays, and that maps
// its animation to the new clip or plays its clip differently.
void CheckMotion(const content::DataStore& store,
                 const content::JsonDocument& record,
                 const content::ActorArchetypeDefinition& before,
                 const content::ActorArchetypeDefinition& after,
                 std::span<const std::uint8_t> events) {
  const bool common =
      record.at("record").get<std::string>().starts_with("/common_animation");
  const auto& original =
      common ? before.common_animation : before.battle_animation;
  const auto& edited = common ? after.common_animation : after.battle_animation;
  REQUIRE(original != nullptr);
  REQUIRE(edited != nullptr);
  CHECK(*edited != *original);
  CheckEncodes(store, before, *original, *edited,
               common ? content::ZudSection::kCommonAnimation
                      : content::ZudSection::kBattleAnimation,
               events);
  if (record.contains("animation")) {
    const auto animation = record.at("animation").get<std::size_t>();
    const content::JsonDocument& to = record.at("edits").at(0).at("to");
    std::optional<std::uint8_t> clip;
    if (!to.is_null()) clip = to.get<std::uint8_t>();
    CHECK(Required(content::ResolveSeqMapping(edited->bank, animation)) ==
          clip);
  }
  if (record.contains("clip")) {
    const auto clip = record.at("clip").get<std::size_t>();
    const std::shared_ptr<const content::SeqBank> was(original,
                                                      &original->bank);
    const std::shared_ptr<const content::SeqBank> is(edited, &edited->bank);
    CHECK(PlayClip(was, clip, original->bones) !=
          PlayClip(is, clip, edited->bones));
  }
}

// The archetype `json` holds, checked to write back as it reads.
std::shared_ptr<const content::ActorArchetypeDocument> DocumentOf(
    const content::JsonDocument& json, std::string_view id) {
  auto document = Required(content::ActorArchetypeOf(json, id));
  CHECK(Required(content::ActorArchetypeOf(
            VS::test_support::Reparsed(content::ActorArchetypeJson(document)),
            id)) == document);
  return std::make_shared<const content::ActorArchetypeDocument>(
      std::move(document));
}

void CheckColdReadEdit(const content::DataStore& store,
                       const content::JsonDocument& record,
                       std::span<const std::uint8_t> events) {
  const auto id = record.at("archetype").get<std::string>();
  const auto family = record.at("family").get<std::string>();
  CAPTURE(id, record.at("record").get<std::string>());
  const std::string stem(id.substr(id.find('.') + 1));
  const content::JsonDocument json = Required(content::ParseJsonText(
      VS::test_support::ReadModel(store.Root() / content::kArchetypeDirectory /
                                  (stem + ".json")),
      id));
  const content::JsonDocument edits = Resolved(json, record);
  const content::JsonDocument with = CompanionEdits(record);
  content::JsonDocument edited_json = ColdReadEdited(json, edits, false);
  if (!with.at("edits").empty()) {
    edited_json = ColdReadEdited(edited_json, with, false);
    CHECK(ColdReadEdited(ColdReadEdited(edited_json, with, true), edits,
                         true) == json);
  } else {
    CHECK(ColdReadEdited(edited_json, edits, true) == json);
  }
  CHECK(edited_json.at(JsonPointer(record.at("record").get<std::string>())) !=
        json.at(JsonPointer(record.at("record").get<std::string>())));

  content::ActorModelResourceScope scope(store);
  const Definition loaded = Required(scope.Archetype(id));
  const Definition before =
      Required(scope.ResolveArchetype(id, DocumentOf(json, id)));
  CheckSameDefinition(*before, *loaded);
  const auto after = scope.ResolveArchetype(id, DocumentOf(edited_json, id));
  INFO(ErrorOf(after));
  REQUIRE(after.has_value());

  CHECK(IdentityChanges(store, *before, **after) ==
        record.at("identity").get<std::vector<std::size_t>>());
  CHECK(PreviewChanges(before, *after) ==
        record.at("preview").get<std::vector<std::string>>());
  if (family == "parts") CheckPart(scope, record, **after);
  if (family == "motion") CheckMotion(store, record, *before, **after, events);
}

}  // namespace

TEST_CASE("Each seeded archetype cold-read edit resolves and previews",
          "[content-models][zud][zud-cold-read][extract]") {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  content::DataStore::ScopedOverride restore;
  const content::DataStore* const store =
      &VS::test_support::ExtractedSharedStore(*models);
  const auto events = VS::test_support::ExtractedEventLengths(*models);
  const content::JsonDocument fixture =
      VS::test_support::JsonFixture("models/zud-cold-read-edits.json");
  const content::JsonDocument& records = fixture.at("records");
  // Five records from each family.
  CHECK(records.size() == 15);
  for (const content::JsonDocument& record : records) {
    CheckColdReadEdit(*store, record, events);
  }
}
