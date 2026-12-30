#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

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
#include "TestSupport/ScratchDataRoot.hpp"
#include "TestSupport/SeqClipPlayback.hpp"

// The seeded shared animation set cold read (#206,
// Docs/pipeline/ANIMATION_SETS_COLD_READ.md): each sampled record of the
// extracted sets takes the authoring edit its reading names. The edited set
// reads as production reads it, validates, writes back to the edited file and
// undoes to the original; its bank still fits an ESQ file; its actor models
// bind the edited entry through production binding; and a motion edit changes
// what the clip plays.
namespace {

namespace content = VS::Content;
using SetPtr = std::shared_ptr<const content::AnimationSetDocument>;
using VS::test_support::ColdReadEdited;
using VS::test_support::ErrorOf;
using VS::test_support::PlayClip;
using VS::test_support::Required;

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
      Required(content::EncodeEsqFile(
          Required(content::AnimationSetSourceFileOf(original)), events)),
      std::as_bytes(std::span(bytes))));
  const auto file = Required(content::AnimationSetSourceFileOf(edited));
  const auto encoded = Required(content::EncodeEsqFile(file, events));
  CHECK(Required(content::DecodeEsqFile(encoded, events)) == file);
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
    std::size_t entry, int slot = 0) {
  REQUIRE(entry < set->entries.size());
  const content::AnimationSetEntry& bound = set->entries[entry];
  REQUIRE(!bound.actor_models.empty());
  const content::SharedSequenceBank bank = Published(store, id, set);
  std::shared_ptr<const content::SeqBank> first;
  for (const content::AnimationSetActorModel& model : bound.actor_models) {
    CAPTURE(model.model_id);
    content::ActorAssetRecord actor = ActorFor(store, model);
    REQUIRE(content::BindSharedActorSequence(bank, slot, actor));
    CHECK(actor.native_shared_sequences.at(slot).get() ==
          &bound.animation.bank);
    CHECK((actor.native_shared_textures.at(slot) != nullptr) ==
          model.texture_region.has_value());
    if (!first) first = actor.native_shared_sequences.at(slot);
  }
  return first;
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

  const content::JsonDocument edited_json = ColdReadEdited(json, record, false);
  const SetPtr edited = ReadSet(edited_json, id);
  CHECK(*edited != *original);
  CHECK(ColdReadEdited(edited_json, record, true) == json);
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
    const std::size_t bones = edited->entries.at(entry).animation.bones;
    CHECK(PlayClip(before, clip, bones) != PlayClip(after, clip, bones));
  }
}

void CheckAliasMap(const content::SeqBank& source,
                   const content::SeqBank& bound, std::size_t requested) {
  REQUIRE_FALSE(source.map.empty());
  CHECK_FALSE(content::ResolveSeqMapping(source, requested));
  CHECK(std::ranges::starts_with(bound.map, source.map));
  CHECK(Required(content::ResolveSeqMapping(bound, requested)) ==
        Required(content::ResolveSeqMapping(source, source.map.size() - 1)));
  CHECK_FALSE(content::ResolveSeqMapping(bound, requested + 1));
}

void CheckPlaybackAlias(const content::DataStore& store, const std::string& id,
                        std::uint16_t model, int slot, std::size_t requested) {
  const auto original =
      Required(content::LoadAnimationSetDefinition(store, id));
  const auto* entry = content::FindAnimationSetEntry(*original, model);
  if (!entry) FAIL("missing shared actor " << model);
  const auto index = static_cast<std::size_t>(entry - original->entries.data());
  const auto source = CheckBinds(store, id, original, index, slot);
  const auto playback = Required(content::LoadPlayableAnimationSet(store, id));
  const auto bound = CheckBinds(store, id, playback, index, slot);
  CheckAliasMap(*source, *bound, requested);
  const auto selected = Required(content::ResolveSeqMapping(*bound, requested));
  if (!selected) FAIL("missing scripted pose");
  CHECK(PlayClip(bound, *selected, entry->animation.bones) ==
        PlayClip(source, 0, entry->animation.bones));
  for (std::size_t i = 0; i < original->entries.size(); ++i) {
    if (i != index) CHECK(playback->entries.at(i) == original->entries.at(i));
  }
}
}  // namespace

TEST_CASE("The MAP138 shared animation plays the same clip as its frame seek",
          "[content-models][esq][ending-animation][extract]") {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  content::DataStore::ScopedOverride restore;
  const auto& store = VS::test_support::ExtractedSharedStore(*models);
  CheckPlaybackAlias(store,
                     "animation-set.scene-secondary-residence-one-week-later",
                     113, 0, 1);
}

TEST_CASE(
    "Attract scripts resolve the headquarters bank switch and demo replay",
    "[content-models][esq][attract-animation][extract]") {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  content::DataStore::ScopedOverride restore;
  const auto& store = VS::test_support::ExtractedSharedStore(*models);
  SECTION("MAP213 switches to the second shared slot for animation 223") {
    CheckPlaybackAlias(store, "animation-set.scene-headquarters-night-2", 122,
                       1, 3);
  }
  SECTION("Event 14 restarts the shared clip as animation 221") {
    CheckPlaybackAlias(store, "animation-set.scene-demo-standoff", 130, 0, 1);
  }
}

TEST_CASE("The picnic vision seeks the replacement actor's only shared clip",
          "[content-models][esq][picnic-animation][extract]") {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  content::DataStore::ScopedOverride restore;
  const auto& store = VS::test_support::ExtractedSharedStore(*models);
  CheckPlaybackAlias(store, "animation-set.scene-picnic-vision-2", 173, 1, 1);
}

TEST_CASE("Headquarters playback respects authored maps and replacement models",
          "[content-models][esq][attract-animation][extract]") {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  content::DataStore::ScopedOverride restore;
  const auto& store = VS::test_support::ExtractedSharedStore(*models);
  const std::string id = "animation-set.scene-headquarters-night-2";
  auto json = SetJson(store, id);
  const auto* manifest = store.Conversions();
  if (!manifest) FAIL("missing conversions");
  const auto* output = manifest->Find(id);
  if (!output) FAIL("missing headquarters set");
  const auto source = [&](const std::string& path) {
    return VS::Extract::SourceFile{
        .path = path,
        .bytes = VS::test_support::ReadModel(store.Root() / "disc" / path)};
  };
  std::vector<VS::Extract::SourceFile> inputs{source(output->source)};
  for (const auto& dependency : output->dependencies) {
    inputs.push_back(source(dependency.source));
  }
  const VS::test_support::ModelRoot root(inputs);
  content::ConversionManifest subset;
  subset.converters = manifest->converters;
  subset.outputs.push_back(*output);
  REQUIRE(VS::Extract::WriteConversionManifest(root.Root(), subset));

  auto& entry = json.at("entries").front();
  SECTION("explicit no-clip request") {
    entry.at("bank").at("map") = {nullptr, 0, nullptr, nullptr};
  }
  SECTION("changed original map") { entry.at("bank").at("map") = {0, 0}; }
  SECTION("different character") {
    entry.at("actor_models").front().at("model") = "model.character.custom";
  }
  VS::test_support::WriteTestFile(root.Root(), output->files.front(),
                                  content::FormatJsonText(json));
  const auto edited = Required(content::DataStore::LoadResources(root.Root()));
  const auto playable =
      Required(content::LoadPlayableAnimationSet(*edited, id));
  CHECK(*playable == Required(content::AnimationSetOf(json, id)));
}

TEST_CASE("Each seeded animation set cold-read edit reads back and binds",
          "[content-models][esq][esq-cold-read][extract]") {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  content::DataStore::ScopedOverride restore;
  const content::DataStore* const store =
      &VS::test_support::ExtractedSharedStore(*models);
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
