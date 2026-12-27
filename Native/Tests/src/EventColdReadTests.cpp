#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/DataStore.hpp"
#include "Content/DialogText.hpp"
#include "Content/EventReferences.hpp"
#include "Content/EventScript.hpp"
#include "Content/EventScriptLoading.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/NativeText.hpp"
#include "Content/RoomReferences.hpp"
#include "Event/ScriptProgram.hpp"
#include "Input/Controller.hpp"
#include "TestSupport/ColdReadJsonEdits.hpp"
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

// The record's instruction in `edited` carries the edits.
void CheckInstructionChanged(const event::ScriptProgram& original,
                             const event::ScriptProgram& edited,
                             const content::JsonDocument& record,
                             std::size_t index) {
  REQUIRE(index < edited.commands.size());
  const event::ScriptCommand& command = edited.commands[index];
  CHECK(command != original.commands[index]);
  const content::EventOpcodeSpec* spec =
      content::FindEventOpcode(command.opcode);
  REQUIRE(spec != nullptr);
  CHECK(spec->name == record.at("kind").get<std::string>());
  for (const content::JsonDocument& edit : record.at("edits")) {
    const auto name = JsonPointer(edit.at("pointer").get<std::string>()).back();
    const auto slot = content::EventArgumentIndex(*spec, name);
    REQUIRE(slot.has_value());
    if (slot) CHECK(command[*slot] == edit.at("to").get<std::int32_t>());
  }
}

// The record's dialog line in `edited` holds the edited text.
void CheckTextChanged(const event::ScriptProgram& original,
                      const event::ScriptProgram& edited,
                      const content::JsonDocument& record,
                      const std::string& pointer) {
  const std::size_t index = IndexAfter(pointer, kText);
  const auto line = event::ProgramDialogLine(edited, index);
  REQUIRE(line.has_value());
  if (!line) return;
  CHECK(edited.dialog[index] != original.dialog[index]);
  const auto expected = Required(content::ParseDialogText(
      record.at("edits")[0].at("to").get<std::string>(), pointer));
  CHECK(std::ranges::equal(*line, expected));
}

// The record's frame style in `edited` takes the script's shape.
void CheckFrameStyleChanged(const event::ScriptProgram& original,
                            const event::ScriptProgram& edited,
                            const content::EventScript& script, int style) {
  const VS::Menu::FrameDefinition* frame =
      event::ProgramFrameStyle(edited, style);
  REQUIRE(frame != nullptr);
  if (frame == nullptr) return;
  CHECK(!SameFrame(frame, event::ProgramFrameStyle(original, style)));
  const auto& shape = script.frame_styles[static_cast<std::size_t>(
      style - content::kEventFrameStyleFirst)];
  REQUIRE(shape.has_value());
  if (shape) CHECK(frame->vertices == shape->vertices);
}

// A pattern's frames and levels, motor by motor, each motor ending with its
// end level.
std::vector<int> VibrationValues(const VS::Input::VibrationSteps& steps) {
  std::vector<int> values;
  for (const VS::Input::VibrationMotorSteps& motor : steps.motors) {
    for (const VS::Input::VibrationStep& step : motor.steps) {
      values.push_back(step.frames);
      values.push_back(step.level);
    }
    values.push_back(motor.end_level);
  }
  return values;
}

// The record's vibration pattern in `edited` differs in the edited value alone.
void CheckVibrationChanged(const event::ScriptProgram& original,
                           const event::ScriptProgram& edited,
                           const content::JsonDocument& record,
                           std::size_t pattern) {
  const VS::Input::VibrationSteps* before =
      event::ProgramVibration(original, static_cast<int>(pattern));
  const VS::Input::VibrationSteps* after =
      event::ProgramVibration(edited, static_cast<int>(pattern));
  REQUIRE(before != nullptr);
  REQUIRE(after != nullptr);
  if (before == nullptr || after == nullptr) return;
  const std::vector<int> from = VibrationValues(*before);
  const std::vector<int> to = VibrationValues(*after);
  REQUIRE(to.size() == from.size());
  REQUIRE(record.at("edits").size() == 1);
  const content::JsonDocument& edit = record.at("edits")[0];
  std::size_t changed = 0;
  for (std::size_t at = 0; at < from.size(); ++at) {
    if (from[at] == to[at]) continue;
    ++changed;
    CHECK(from[at] == edit.at("from").get<int>());
    CHECK(to[at] == edit.at("to").get<int>());
  }
  CHECK(changed == 1);
}

// The record's instruction or table in `edited` carries the edits.
void CheckRecordChanged(const event::ScriptProgram& original,
                        const event::ScriptProgram& edited,
                        const content::EventScript& script,
                        const content::JsonDocument& record) {
  const auto pointer = record.at("record").get<std::string>();
  if (pointer.starts_with(kInstructions)) {
    CheckInstructionChanged(original, edited, record,
                            IndexAfter(pointer, kInstructions));
  } else if (pointer.starts_with(kText)) {
    CheckTextChanged(original, edited, record, pointer);
  } else if (pointer.starts_with(kFrameStyles)) {
    CheckFrameStyleChanged(original, edited, script,
                           static_cast<int>(IndexAfter(pointer, kFrameStyles)));
  } else {
    REQUIRE(pointer.starts_with(kVibrations));
    CheckVibrationChanged(original, edited, record,
                          IndexAfter(pointer, kVibrations));
  }
}

void ApplyDialogEdit(content::EventDocument& edited, std::string_view pointer,
                     const content::JsonDocument& record,
                     const content::ImageFileReader& files) {
  const auto& role = edited.script.text.at(IndexAfter(pointer, kText)).id;
  const auto& edit = record.at("edits").at(0);
  CHECK(edit.at("pointer") == "/strings/" + role);
  const auto bytes = files(std::string(content::kSaveTextPath));
  if (!bytes) FAIL("missing dialog catalog");
  auto strings = Required(content::ParseJsonText(*bytes, edited.id));
  auto& entry = strings.at("strings").at(role);
  REQUIRE(entry == edit.at("from"));
  entry = edit.at("to");
  const auto catalog = Required(
      content::ParseNativeStrings(Bytes(content::FormatJsonText(strings))));
  REQUIRE(content::ResolveEventText(edited.script, &catalog, edited.id));
}

void CheckEditedDocument(const content::EventDocument& edited,
                         content::JsonDocument& json,
                         const content::RoomReferences* references,
                         const content::ActionCatalog* actions) {
  const auto valid = content::ValidateEventScript(edited.script, edited.id);
  INFO((valid ? std::string() : valid.error()));
  CHECK(valid.has_value());

  // It writes back to the JSON its author wrote, less the informational
  // label the labels pass adds.
  const std::string written =
      content::FormatEventDocument(edited, references, actions);
  json.erase(std::string(content::kDisplayName));
  CHECK(Required(content::ParseJsonText(Bytes(written), edited.id)) == json);
}

// The fixture's `record` edit of its event reads back, writes the author's
// JSON and builds a program that differs in the record alone.
void CheckColdReadEdit(const content::DataStore& store,
                       const content::RoomReferences* references,
                       const content::ActionCatalog* actions,
                       const content::ImageFileReader& files,
                       const content::JsonDocument& record) {
  const auto id = record.at("event").get<std::string>();
  const auto pointer = record.at("record").get<std::string>();
  INFO(id << " " << pointer);
  const auto text = files(content::EventPath(id));
  if (!text) FAIL("missing event document");

  // The unedited event reads as the game loads it.
  auto original =
      Required(content::ParseEventDocument(*text, id, references, actions));
  const auto* assets = store.SaveText();
  if (!assets) FAIL("missing shared strings");
  REQUIRE(content::ResolveEventText(original.script, &assets->catalog, id));
  const auto loaded = Required(content::LoadEventScript(store, id));
  CHECK(*loaded == original.script);

  content::JsonDocument json = Required(content::ParseJsonText(*text, id));
  if (!pointer.starts_with(kText)) {
    VS::test_support::ApplyColdReadJsonEdits(json, record);
  }
  const std::string edited_text = content::FormatJsonText(json);
  auto edited = Required(
      content::ParseEventDocument(Bytes(edited_text), id, references, actions));
  if (pointer.starts_with(kText)) {
    ApplyDialogEdit(edited, pointer, record, files);
  } else {
    REQUIRE(content::ResolveEventText(edited.script, &assets->catalog, id));
  }
  CHECK(edited.script != original.script);
  CheckEditedDocument(edited, json, references, actions);

  const auto before = Required(event::MakeScriptProgram(original.script, id));
  const auto after = Required(event::MakeScriptProgram(edited.script, id));
  CheckRecordChanged(*before, *after, edited.script, record);
  CheckRestUnchanged(*before, *after, pointer);
}

}  // namespace

TEST_CASE("Each seeded event cold-read edit reads back and builds its program",
          "[event-script][extract]") {
  const content::DataStore& store = ExtractedStore();
  const auto references = Required(content::LoadEventReferences(store));
  const content::ActionCatalog* actions = store.Actions();
  const auto files = content::DirectoryFileReader(store.Root());
  const std::string fixture_text = VS::test_support::ReadTestFile(
      "Native\\Tests\\data\\events\\cold-read-edits.json");
  const content::JsonDocument fixture =
      Required(content::ParseJsonText(Bytes(fixture_text), "fixture"));
  REQUIRE(fixture.at("records").size() == 10);
  for (const content::JsonDocument& record : fixture.at("records")) {
    CheckColdReadEdit(store, references.get(), actions, files, record);
  }
}
