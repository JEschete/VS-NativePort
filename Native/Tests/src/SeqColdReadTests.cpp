#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "Content/ActorAnimation.hpp"
#include "Content/ConvertedModels.hpp"
#include "Content/DataStore.hpp"
#include "Content/JsonText.hpp"
#include "Content/SeqFile.hpp"
#include "Content/ShpModelFiles.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/ModelGltfFiles.hpp"
#include "TestSupport/SeqClipPlayback.hpp"

// The seeded SEQ bank cold read (#205, Docs/pipeline/SEQ_COLD_READ.md): each
// sampled record of the extracted character banks takes the authoring edit its
// reading names. The edited glTF reads as production reads it, undoes to the
// original, and its bank validates and still encodes to a SEQ file that plays
// as it does; a mapping edit resolves the animation to the new clip, and a
// clip or motion edit changes what the clip plays.
namespace {

namespace content = VS::Content;
using ModelPtr = std::shared_ptr<const content::ShpModelDocument>;
using VS::test_support::ColdReadEdited;
using VS::test_support::DecodedModel;
using VS::test_support::ErrorOf;
using VS::test_support::ModelFiles;
using VS::test_support::ModelFilesOf;
using VS::test_support::PlayClip;
using VS::test_support::Required;

// The bank `model` owns as `id`.
const content::ShpSequenceBankDocument& BankOf(
    const content::ShpModelDocument& model, const std::string& id) {
  const auto bank = std::ranges::find(model.sequences, id,
                                      &content::ShpSequenceBankDocument::id);
  REQUIRE(bank != model.sequences.end());
  return *bank;
}

// The original bank encodes to its disc file byte for byte; the edited bank
// validates and encodes to a SEQ file that plays as it does (#618): the same
// map, and each clip the same keys and events. Elements the edit left no clip
// reading come back as unread bytes.
void CheckEncodes(const content::DataStore& store,
                  const content::ActorAnimationDocument& original,
                  const content::ActorAnimationDocument& edited,
                  std::span<const std::uint8_t> events) {
  const content::DataStore::Entry* const source = store.Find(original.source);
  REQUIRE(source != nullptr);
  const auto disc = Required(store.ReadAll(*source));
  CHECK(std::ranges::equal(
      Required(content::EncodeSeqFile(original.file, events)),
      std::as_bytes(std::span(disc))));
  const auto valid =
      content::ValidateSeqBank(edited.file.bank, edited.file.bones);
  INFO(ErrorOf(valid));
  CHECK(valid.has_value());
  const auto encoded = Required(content::EncodeSeqFile(edited.file, events));
  const auto decoded = Required(content::DecodeSeqFile(encoded, events));
  CHECK(decoded.bones == edited.file.bones);
  CHECK(decoded.bank.map == edited.file.bank.map);
  const auto bank = std::make_shared<const content::SeqBank>(edited.file.bank);
  const auto rebuilt = std::make_shared<const content::SeqBank>(decoded.bank);
  REQUIRE(rebuilt->clips.size() == bank->clips.size());
  for (std::size_t clip = 0; clip < bank->clips.size(); ++clip) {
    CAPTURE(clip);
    CHECK(PlayClip(rebuilt, clip, decoded.bones) ==
          PlayClip(bank, clip, edited.file.bones));
  }
}

// The bank as playback holds it, owned by its model.
std::shared_ptr<const content::SeqBank> Playable(
    const ModelPtr& model, const content::ShpSequenceBankDocument& bank) {
  return {model, &bank.animation.file.bank};
}

void CheckColdReadEdit(const content::DataStore& store,
                       const content::JsonDocument& record,
                       std::span<const std::uint8_t> events) {
  const auto id = record.at("model").get<std::string>();
  const auto bank_id = record.at("bank").get<std::string>();
  CAPTURE(id, bank_id, record.at("record").get<std::string>());
  const ModelFiles files = ModelFilesOf(store, id);
  const ModelPtr original = DecodedModel(files, files.gltf);
  CHECK(*original ==
        *Required(content::LoadCharacterModelDefinition(store, id)));
  const content::ShpSequenceBankDocument& before = BankOf(*original, bank_id);
  CHECK(before ==
        *Required(content::LoadCharacterAnimationDefinition(store, bank_id)));

  const content::JsonDocument edited_json =
      ColdReadEdited(files.gltf, record, false);
  const ModelPtr edited = DecodedModel(files, edited_json);
  CHECK(*edited != *original);
  CHECK(ColdReadEdited(edited_json, record, true) == files.gltf);
  const content::ShpSequenceBankDocument& after = BankOf(*edited, bank_id);
  CHECK(after != before);
  CheckEncodes(store, before.animation, after.animation, events);

  const std::size_t bones = after.animation.file.bones;
  if (record.contains("animation")) {
    const auto animation = record.at("animation").get<std::size_t>();
    const content::JsonDocument& to = record.at("edits").at(0).at("to");
    std::optional<std::uint8_t> clip;
    if (!to.is_null()) clip = to.get<std::uint8_t>();
    CHECK(Required(content::ResolveSeqMapping(after.animation.file.bank,
                                              animation)) == clip);
  }
  if (record.contains("clip")) {
    const auto clip = record.at("clip").get<std::size_t>();
    CHECK(PlayClip(Playable(original, before), clip, bones) !=
          PlayClip(Playable(edited, after), clip, bones));
  }
}

}  // namespace

TEST_CASE("Each seeded SEQ bank cold-read edit reads back and plays",
          "[content-models][seq][seq-cold-read][extract]") {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  content::DataStore::ScopedOverride restore;
  const content::DataStore* const store =
      &VS::test_support::ExtractedSharedStore(*models);
  const auto events = VS::test_support::ExtractedEventLengths(*models);
  const content::JsonDocument fixture =
      VS::test_support::JsonFixture("animation/seq-cold-read-edits.json");
  const content::JsonDocument& records = fixture.at("records");
  // Five records from each family.
  CHECK(records.size() == 10);
  for (const content::JsonDocument& record : records) {
    CheckColdReadEdit(*store, record, events);
  }
}
