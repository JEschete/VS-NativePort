#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Actors/NativeAnimationLive.hpp"
#include "Actors/NativeSequencePlayback.hpp"
#include "Actors/SequencePlayback.hpp"
#include "Content/ActorAssets.hpp"
#include "Content/AnimationSet.hpp"
#include "Content/AnimationSetRequests.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedModels.hpp"
#include "Content/DataStore.hpp"
#include "Content/EsqFile.hpp"
#include "Content/JsonText.hpp"
#include "Content/SeqFile.hpp"
#include "Content/ShpFile.hpp"
#include "Content/ShpModelFiles.hpp"
#include "TestSupport/ModelFixtures.hpp"

// The seeded shared animation set cold read (#206,
// Docs/pipeline/ANIMATION_SETS_COLD_READ.md): each sampled record of the
// extracted sets takes the authoring edit its reading names. The edited set
// reads as production reads it, validates, writes back to the edited file and
// undoes to the original; its bank still fits an ESQ file; its actor models
// bind the edited entry through production binding; and a motion edit changes
// what the clip plays.
namespace {

namespace content = VS::Content;
namespace actors = VS::Actors;
using JsonPointer = content::JsonDocument::json_pointer;
using SetPtr = std::shared_ptr<const content::AnimationSetDocument>;
using VS::test_support::ErrorOf;
using VS::test_support::Required;

// The record's edits applied to `document`, each from the value the cold read
// recorded; `undo` applies them back from their new values.
content::JsonDocument Edited(content::JsonDocument document,
                             const content::JsonDocument& record, bool undo) {
  const auto owner = record.at("record").get<std::string>();
  REQUIRE(!record.at("edits").empty());
  for (const content::JsonDocument& edit : record.at("edits")) {
    const auto pointer = edit.at("pointer").get<std::string>();
    CAPTURE(pointer);
    CHECK(pointer.starts_with(owner));
    REQUIRE(document.contains(JsonPointer(pointer)));
    content::JsonDocument& value = document.at(JsonPointer(pointer));
    const content::JsonDocument& from = edit.at(undo ? "to" : "from");
    REQUIRE(edit.at("to") != edit.at("from"));
    REQUIRE(value == from);
    value = edit.at(undo ? "from" : "to");
  }
  return document;
}

// The set's file as its author sees it.
content::JsonDocument SetJson(const content::DataStore& store,
                              const std::string& id) {
  const content::ConversionOutput* const output =
      store.Conversions() != nullptr ? store.Conversions()->Find(id) : nullptr;
  REQUIRE(output != nullptr);
  REQUIRE(output->files.size() == 1);
  const std::filesystem::path file = store.Root() / output->files.front();
  return Required(
      content::ParseJsonText(VS::test_support::ReadModel(file), id));
}

// The set `json` holds, valid for native publication, which writes it back as
// `json` without its asset label.
SetPtr ReadSet(const content::JsonDocument& json, const std::string& id) {
  auto set = std::make_shared<const content::AnimationSetDocument>(
      Required(content::AnimationSetOf(json, id)));
  const auto valid = content::ValidateAnimationSetDefinition(*set);
  INFO(ErrorOf(valid));
  CHECK(valid.has_value());
  content::JsonDocument unlabeled = json;
  unlabeled.erase("display_name");
  CHECK(content::AnimationSetJson(*set) == unlabeled);
  return set;
}

// The original set fits its ESQ file byte for byte, and the edited set's
// entries still encode to an ESQ file that decodes to them.
void CheckFitsEsq(const content::DataStore& store,
                  const content::AnimationSetDocument& original,
                  const content::AnimationSetDocument& edited,
                  std::span<const std::uint8_t> events) {
  const content::DataStore::Entry* const source = store.Find(original.source);
  REQUIRE(source != nullptr);
  const auto bytes = Required(store.ReadAll(*source));
  CHECK(std::ranges::equal(
      Required(content::EncodeEsqFile(original.file, events)),
      std::as_bytes(std::span(bytes))));
  const auto encoded = Required(content::EncodeEsqFile(edited.file, events));
  CHECK(Required(content::DecodeEsqFile(encoded, events)) == edited.file);
}

// The actor record production builds for registered model `id`: its model,
// legacy identity, bone count and texture depth.
content::ActorAssetRecord ActorFor(const content::DataStore& store,
                                   const content::AnimationSetActorModel& id) {
  content::ActorAssetRecord actor;
  actor.native_model =
      Required(content::LoadCharacterModelDefinition(store, id.model_id));
  const auto lender = Required(
      content::LoadCharacterTextureDefinition(store, *actor.native_model));
  const auto& texture = (lender ? lender : actor.native_model)->shp.texture;
  REQUIRE(texture.has_value());
  actor.is_8bit_texture = texture.has_value() && texture->Is8Bit();
  actor.bone_count =
      static_cast<std::uint8_t>(actor.native_model->shp.bones.size());
  actor.model_id = id.legacy_model_id;
  return actor;
}

// The shared bank production publishes for `set`: the set and, when its
// request row pairs one, the resolved effect texture.
content::SharedSequenceBank Published(const content::DataStore& store,
                                      const std::string& id,
                                      const SetPtr& set) {
  const auto requests = Required(content::LoadAnimationSetRequests(store));
  const content::AnimationSetRequest* row = nullptr;
  for (const content::AnimationSetRequest& request : requests->requests) {
    if (request.animation_set == id) row = &request;
  }
  REQUIRE(row != nullptr);
  content::SharedSequenceBank bank{.native_definition = set,
                                   .native_textures = nullptr};
  if (!row->effect_texture.empty()) {
    bank.native_textures = Required(content::ResolveAnimationSetTextures(
        set, Required(content::LoadActorTextureDefinition(
                 store, row->effect_texture))));
  }
  return bank;
}

// Every actor model of the record's entry binds that entry through
// production binding, with the texture region the set gives it. Returns the
// bank the first binds.
std::shared_ptr<const content::SeqBank> CheckBinds(
    const content::DataStore& store, const std::string& id, const SetPtr& set,
    std::size_t entry) {
  REQUIRE(entry < set->file.entries.size());
  const content::EsqEntry& bound = set->file.entries[entry];
  const auto models = set->actor_models.find(bound.selector);
  REQUIRE(models != set->actor_models.end());
  REQUIRE(!models->second.empty());
  const content::SharedSequenceBank bank = Published(store, id, set);
  std::shared_ptr<const content::SeqBank> first;
  for (const content::AnimationSetActorModel& model : models->second) {
    CAPTURE(model.model_id);
    content::ActorAssetRecord actor = ActorFor(store, model);
    REQUIRE(content::BindSharedActorSequence(bank, 0, actor));
    CHECK(actor.native_shared_sequences[0].get() == &bound.animation.bank);
    CHECK((actor.native_shared_textures[0] != nullptr) ==
          set->texture_bindings.contains(model.legacy_model_id));
    if (!first) first = actor.native_shared_sequences[0];
  }
  return first;
}

// What a pose plays of `clip`: its keys at the start and after each frame,
// and the event script production gives it.
struct Played {
  std::vector<int> keys;
  std::optional<content::SeqEvents> events;
  bool operator==(const Played&) const = default;
};

void AppendKeys(const actors::SkeletalPose& pose, std::vector<int>& keys) {
  for (const auto* array : {&pose.keys.rotations, &pose.keys.scales}) {
    for (const actors::PoseVector& key : *array) {
      keys.insert(keys.end(), {key.x, key.y, key.z});
    }
  }
}

Played Play(const std::shared_ptr<const content::SeqBank>& bank,
            std::size_t clip, std::size_t bones) {
  REQUIRE(bank != nullptr);
  REQUIRE(clip < bank->clips.size());
  Played played;
  actors::SkeletalPose pose;
  auto cursors = actors::StartNativePoseTracks(*bank, clip, bones, pose);
  INFO(ErrorOf(cursors));
  REQUIRE(cursors.has_value());
  if (!cursors) return played;
  AppendKeys(pose, played.keys);
  for (int frame = 1; frame < bank->clips[clip].length; ++frame) {
    const auto result = actors::ApplyNativePoseTracks(
        *bank, clip, bones, {.first = frame, .last = frame}, pose, *cursors);
    CHECK_FALSE(result.overrun);
    AppendKeys(pose, played.keys);
  }
  const actors::NativePosePlayback playback{
      .bank = bank, .clip = clip, .tracks = {}, .events = std::nullopt};
  if (const auto events = actors::NativePoseEvents(playback)) {
    played.events = *events->events;
  }
  return played;
}

void CheckColdReadEdit(const content::DataStore& store,
                       const content::JsonDocument& record,
                       std::span<const std::uint8_t> events) {
  const auto id = record.at("set").get<std::string>();
  const auto entry = record.at("entry").get<std::size_t>();
  CAPTURE(id, record.at("record").get<std::string>());
  const content::JsonDocument json = SetJson(store, id);
  const SetPtr original = ReadSet(json, id);
  CHECK(*original == *Required(content::LoadAnimationSetDefinition(store, id)));

  const content::JsonDocument edited_json = Edited(json, record, false);
  const SetPtr edited = ReadSet(edited_json, id);
  CHECK(*edited != *original);
  CHECK(Edited(edited_json, record, true) == json);
  CheckFitsEsq(store, *original, *edited, events);

  const auto before = CheckBinds(store, id, original, entry);
  const auto after = CheckBinds(store, id, edited, entry);
  if (record.contains("animation")) {
    const auto animation = record.at("animation").get<std::size_t>();
    CHECK(Required(content::ResolveSeqMapping(*after, animation)) ==
          record.at("edits").at(0).at("to").get<std::uint8_t>());
  }
  if (record.contains("clip")) {
    const auto clip = record.at("clip").get<std::size_t>();
    const std::size_t bones = edited->file.entries.at(entry).animation.bones;
    CHECK(Play(before, clip, bones) != Play(after, clip, bones));
  }
}

}  // namespace

TEST_CASE("Each seeded animation set cold-read edit reads back and binds",
          "[content-models][esq][esq-cold-read][extract]") {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  content::DataStore::ScopedOverride restore;
  const auto opened =
      content::DataStore::OpenShared(models->parent_path().parent_path());
  INFO(ErrorOf(opened));
  REQUIRE(opened.has_value());
  const content::DataStore* const store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  const auto events = VS::test_support::ExtractedEventLengths(*models);
  const content::JsonDocument fixture =
      VS::test_support::JsonFixture("animation/cold-read-edits.json");
  const content::JsonDocument& records = fixture.at("records");
  // Five records from each family.
  CHECK(records.size() == 10);
  for (const content::JsonDocument& record : records) {
    CheckColdReadEdit(*store, record, events);
  }
}
