#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <system_error>

#include <catch2/catch_test_macros.hpp>

#include "Content/DataStore.hpp"
#include "Content/EventReferences.hpp"
#include "Content/EventScript.hpp"
#include "Content/EventScriptLoading.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Event/ScriptProgram.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

// The seeded event script cold read (#202, Docs/pipeline/EVENTS_COLD_READ.md):
// each sampled record of the extracted event scripts takes the authoring edit
// its reading names. The edited event reads with the store's references,
// writes back to the JSON its author wrote, and builds a program in which the
// sampled instruction or table carries the new value and nothing else changes.
namespace {

namespace content = VS::Content;
namespace event = VS::Event;
using JsonPointer = content::JsonDocument::json_pointer;
using VS::test_support::Required;

constexpr std::string_view kInstructions = "/script/instructions/";
constexpr std::string_view kText = "/script/text/";
constexpr std::string_view kFrameStyles = "/script/frame_styles/";
constexpr std::string_view kVibrations = "/script/vibrations/";

const content::DataStore& ExtractedStore() {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  return VS::test_support::ExtractedSharedStore(*models);
}

std::span<const std::byte> Bytes(std::string_view text) {
  return std::as_bytes(std::span(text));
}

// The number that ends `pointer` after `prefix` ("/script/text/8" -> 8).
std::size_t IndexAfter(std::string_view pointer, std::string_view prefix) {
  REQUIRE(pointer.starts_with(prefix));
  pointer.remove_prefix(prefix.size());
  std::size_t index = 0;
  const auto [end, error] =
      std::from_chars(pointer.data(), pointer.data() + pointer.size(), index);
  REQUIRE(error == std::errc{});
  REQUIRE(end == pointer.data() + pointer.size());
  return index;
}

// Applies the record's edits to `document` once each value there is the one
// the cold read recorded. Each edit changes a member of the record.
void EditRecord(content::JsonDocument& document,
                const content::JsonDocument& record) {
  const auto owner = record.at("record").get<std::string>();
  REQUIRE(document.contains(JsonPointer(owner)));
  REQUIRE(!record.at("edits").empty());
  for (const content::JsonDocument& edit : record.at("edits")) {
    const auto pointer = edit.at("pointer").get<std::string>();
    CAPTURE(pointer);
    CHECK(pointer.starts_with(owner + "/"));
    REQUIRE(document.contains(JsonPointer(pointer)));
    content::JsonDocument& value = document.at(JsonPointer(pointer));
    REQUIRE(edit.at("to") != edit.at("from"));
    REQUIRE(value == edit.at("from"));
    value = edit.at("to");
  }
}

bool SameFrame(const VS::Menu::FrameDefinition* left,
               const VS::Menu::FrameDefinition* right) {
  if (left == nullptr || right == nullptr) return left == right;
  return left->base_vertices == right->base_vertices &&
         left->base_faces == right->base_faces &&
         left->vertices == right->vertices && left->faces == right->faces &&
         left->parts.size() == right->parts.size();
}

// The tables and commands of `edited` other than the record's are those of
// `original`.
void CheckRestUnchanged(const event::ScriptProgram& original,
                        const event::ScriptProgram& edited,
                        std::string_view record) {
  REQUIRE(edited.commands.size() == original.commands.size());
  for (std::size_t index = 0; index < original.commands.size(); ++index) {
    if (record.starts_with(kInstructions) &&
        index == IndexAfter(record, kInstructions)) {
      continue;
    }
    CHECK(edited.commands[index] == original.commands[index]);
  }
  REQUIRE(edited.dialog.size() == original.dialog.size());
  for (std::size_t index = 0; index < original.dialog.size(); ++index) {
    if (record.starts_with(kText) && index == IndexAfter(record, kText)) {
      continue;
    }
    CHECK(edited.dialog[index] == original.dialog[index]);
  }
  for (int style = content::kEventFrameStyleFirst;
       style < content::kEventFrameStyleEnd; ++style) {
    if (record.starts_with(kFrameStyles) &&
        static_cast<std::size_t>(style) == IndexAfter(record, kFrameStyles)) {
      continue;
    }
    CHECK(SameFrame(event::ProgramFrameStyle(edited, style),
                    event::ProgramFrameStyle(original, style)));
  }
  for (std::size_t pattern = 0; pattern < content::kEventVibrationPatterns;
       ++pattern) {
    if (record.starts_with(kVibrations) &&
        pattern == IndexAfter(record, kVibrations)) {
      continue;
    }
    CHECK(edited.vibrations[pattern] == original.vibrations[pattern]);
  }
}

// The record's instruction or table in `edited` carries the edits.
void CheckRecordChanged(const event::ScriptProgram& original,
                        const event::ScriptProgram& edited,
                        const content::EventScript& script,
                        const content::JsonDocument& record) {
  const auto pointer = record.at("record").get<std::string>();
  if (pointer.starts_with(kInstructions)) {
    const std::size_t index = IndexAfter(pointer, kInstructions);
    REQUIRE(index < edited.commands.size());
    const event::ScriptCommand& command = edited.commands[index];
    CHECK(command != original.commands[index]);
    const content::EventOpcodeSpec* spec =
        content::FindEventOpcode(command.opcode);
    REQUIRE(spec != nullptr);
    CHECK(spec->name == record.at("kind").get<std::string>());
    for (const content::JsonDocument& edit : record.at("edits")) {
      const auto name =
          JsonPointer(edit.at("pointer").get<std::string>()).back();
      const auto slot = content::EventArgumentIndex(*spec, name);
      REQUIRE(slot.has_value());
      if (slot) CHECK(command[*slot] == edit.at("to").get<std::int32_t>());
    }
    return;
  }
  if (pointer.starts_with(kText)) {
    const std::size_t index = IndexAfter(pointer, kText);
    const auto line = event::ProgramDialogLine(edited, index);
    REQUIRE(line.has_value());
    if (!line) return;
    CHECK(edited.dialog[index] != original.dialog[index]);
    const auto encoded = Required(content::EncodeEventText(
        record.at("edits")[0].at("to").get<std::string>(), pointer));
    CHECK(std::ranges::equal(*line, encoded, {}, {}, [](std::byte value) {
      return std::to_integer<std::uint8_t>(value);
    }));
    return;
  }
  if (pointer.starts_with(kFrameStyles)) {
    const auto style = static_cast<int>(IndexAfter(pointer, kFrameStyles));
    const VS::Menu::FrameDefinition* frame =
        event::ProgramFrameStyle(edited, style);
    REQUIRE(frame != nullptr);
    CHECK(!SameFrame(frame, event::ProgramFrameStyle(original, style)));
    const auto& shape = script.frame_styles[static_cast<std::size_t>(
        style - content::kEventFrameStyleFirst)];
    REQUIRE(shape.has_value());
    if (shape) CHECK(frame->vertices == shape->vertices);
    return;
  }
  REQUIRE(pointer.starts_with(kVibrations));
  const std::size_t pattern = IndexAfter(pointer, kVibrations);
  const auto before =
      event::ProgramVibration(original, static_cast<int>(pattern));
  const auto after = event::ProgramVibration(edited, static_cast<int>(pattern));
  REQUIRE(after.size() == before.size());
  REQUIRE(record.at("edits").size() == 1);
  const content::JsonDocument& edit = record.at("edits")[0];
  std::size_t changed = 0;
  for (std::size_t at = 0; at < before.size(); ++at) {
    if (before[at] == after[at]) continue;
    ++changed;
    CHECK(std::to_integer<int>(before[at]) == edit.at("from").get<int>());
    CHECK(std::to_integer<int>(after[at]) == edit.at("to").get<int>());
  }
  CHECK(changed == 1);
}

}  // namespace

TEST_CASE("Each seeded event cold-read edit reads back and builds its program",
          "[event-script][extract]") {
  const content::DataStore& store = ExtractedStore();
  const auto references = Required(content::LoadEventReferences(store));
  const auto files = content::DirectoryFileReader(store.Root());
  const std::string fixture_text = VS::test_support::ReadTestFile(
      "Native\\Tests\\data\\events\\cold-read-edits.json");
  const content::JsonDocument fixture =
      Required(content::ParseJsonText(Bytes(fixture_text), "fixture"));
  REQUIRE(fixture.at("records").size() == 10);
  for (const content::JsonDocument& record : fixture.at("records")) {
    const auto id = record.at("event").get<std::string>();
    const auto pointer = record.at("record").get<std::string>();
    INFO(id << " " << pointer);
    const auto text = files(content::EventPath(id));
    REQUIRE(text.has_value());
    if (!text) continue;

    // The unedited event reads as the game loads it.
    const auto original =
        Required(content::ParseEventDocument(*text, id, references.get()));
    const auto loaded = Required(content::LoadEventScript(store, id));
    CHECK(*loaded == original.script);

    content::JsonDocument json = Required(content::ParseJsonText(*text, id));
    EditRecord(json, record);
    const std::string edited_text = content::FormatJsonText(json);
    const auto edited =
        content::ParseEventDocument(Bytes(edited_text), id, references.get());
    INFO((edited ? std::string() : edited.error()));
    REQUIRE(edited.has_value());
    if (!edited) continue;
    CHECK(edited->script != original.script);
    const auto valid = content::ValidateEventScript(edited->script, id);
    INFO((valid ? std::string() : valid.error()));
    CHECK(valid.has_value());

    // It writes back to the JSON its author wrote, less the informational
    // label the labels pass adds.
    const std::string written =
        content::FormatEventDocument(*edited, references.get());
    json.erase(std::string(content::kDisplayName));
    CHECK(Required(content::ParseJsonText(Bytes(written), id)) == json);

    const auto before = Required(event::MakeScriptProgram(original.script, id));
    const auto after = Required(event::MakeScriptProgram(edited->script, id));
    CheckRecordChanged(*before, *after, edited->script, record);
    CheckRestUnchanged(*before, *after, pointer);
  }
}
