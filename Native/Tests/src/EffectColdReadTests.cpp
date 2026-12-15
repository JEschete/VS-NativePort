#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/DataStore.hpp"
#include "Content/EffectPackage.hpp"
#include "Content/EffectPackageLoading.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Effects/Curves.hpp"
#include "Effects/EffectResources.hpp"
#include "Effects/EffectScript.hpp"
#include "Effects/EffectTransformDefinitions.hpp"
#include "Effects/PackageBinding.hpp"
#include "Effects/ParticleTextureAnimation.hpp"
#include "Effects/TimelineCommands.hpp"
#include "Effects/TimelinePlayback.hpp"
#include "Effects/TrailEmitter.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

// The seeded effect package cold read (#216,
// Docs/pipeline/EFFECTS_COLD_READ.md): each sampled record of the extracted
// effect packages takes the authoring edit its reading names. The edited
// package reads and validates, writes back to the JSON its author wrote, and
// differs from the original in the record alone; the runtime consumer of the
// record (the opcode handler, the track tick or the definition's reader) shows
// the change the reading predicted.
namespace {

namespace content = VS::Content;
namespace effects = VS::Effects;
using VS::test_support::Required;

// Frames a key trace plays before giving up on its due frame.
constexpr std::int16_t kTraceFrames = 0x200;
// Sprite program steps a trace runs before giving up on its stop.
constexpr int kProgramSteps = 32;
// Where the trace host puts every transform.
constexpr effects::Translation kTransformAt{.x = 16, .y = 32, .z = 48};

const content::DataStore& ExtractedStore() {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  return VS::test_support::ExtractedSharedStore(*models);
}

std::span<const std::byte> Bytes(std::string_view text) {
  return std::as_bytes(std::span(text));
}

// The tokens of a JSON pointer ("/package/script/3" -> package, script, 3).
std::vector<std::string> Tokens(std::string_view pointer) {
  std::vector<std::string> tokens;
  REQUIRE(pointer.starts_with('/'));
  pointer.remove_prefix(1);
  while (true) {
    const auto slash = pointer.find('/');
    tokens.emplace_back(pointer.substr(0, slash));
    if (slash == std::string_view::npos) break;
    pointer.remove_prefix(slash + 1);
  }
  return tokens;
}

std::size_t Number(std::string_view token) {
  std::size_t value = 0;
  const auto [end, error] =
      std::from_chars(token.data(), token.data() + token.size(), value);
  REQUIRE(error == std::errc{});
  REQUIRE(end == token.data() + token.size());
  return value;
}

template <class Block>
Block& Present(std::optional<Block>& block) {
  if (!block) throw std::logic_error("the package lacks the record's block");
  return *block;
}
template <class Block>
const Block& Present(const std::optional<Block>& block) {
  if (!block) throw std::logic_error("the package lacks the record's block");
  return *block;
}

// Applies the record's edits to `document` once each value there is the one
// the cold read recorded. Each edit changes a member of the record.
void EditRecord(content::JsonDocument& document,
                const content::JsonDocument& record) {
  using JsonPointer = content::JsonDocument::json_pointer;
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

// The track tags a key record names, by the alternative its track holds.
std::string_view TrackTag(const content::EffectTrack& track) {
  return std::visit([](const auto& typed) { return typed.kTag; }, track);
}

// Copies key `key` of track `track` of timeline `timeline` from `original`
// into `edited`; the track must be of the same kind in both.
void RestoreKey(content::EffectPackage& edited,
                const content::EffectPackage& original, std::size_t timeline,
                std::size_t track, std::size_t key) {
  content::EffectTrack& to =
      Present(edited.timelines).at(timeline).tracks.at(track);
  const content::EffectTrack& from =
      Present(original.timelines).at(timeline).tracks.at(track);
  REQUIRE(to.index() == from.index());
  std::visit(
      [&](auto& typed) {
        using Track = std::remove_cvref_t<decltype(typed)>;
        const auto& source = std::get<Track>(from);
        if constexpr (requires { typed.keys; }) {
          typed.keys.at(key) = source.keys.at(key);
        } else {
          typed = source;
        }
      },
      to);
}

// Copies the indexed record of `block` from `original` into `edited`.
void RestoreEntry(content::EffectPackage& edited,
                  const content::EffectPackage& original,
                  std::string_view block, std::size_t index) {
  if (block == "script") {
    Present(edited.script).at(index) = Present(original.script).at(index);
  } else if (block == "curves") {
    Present(edited.curves).at(index) = Present(original.curves).at(index);
  } else if (block == "transforms") {
    Present(edited.transforms).at(index) =
        Present(original.transforms).at(index);
  } else if (block == "sprites") {
    Present(edited.sprites).sprites.at(index) =
        Present(original.sprites).sprites.at(index);
  } else {
    REQUIRE(block == "sprite_programs");
    Present(edited.sprite_programs).at(index) =
        Present(original.sprite_programs).at(index);
  }
}

// Copies the record `tokens` names from `original` into `edited`.
void RestoreRecord(content::EffectPackage& edited,
                   const content::EffectPackage& original,
                   const std::vector<std::string>& tokens) {
  REQUIRE(tokens.size() >= 2);
  REQUIRE(tokens[0] == "package");
  const std::string_view block = tokens[1];
  if (block == "parameters") {
    edited.parameters = original.parameters;
  } else if (block == "timelines") {
    REQUIRE(tokens.size() == 7);
    RestoreKey(edited, original, Number(tokens[2]), Number(tokens[4]),
               Number(tokens[6]));
  } else if (block == "sprites") {
    REQUIRE(tokens.size() == 4);
    RestoreEntry(edited, original, block, Number(tokens[3]));
  } else {
    REQUIRE(tokens.size() == 3);
    RestoreEntry(edited, original, block, Number(tokens[2]));
  }
}

// The effect runtime as the opcode handlers drive it, recording each call.
class RecordingScriptHost final : public effects::ScriptEffectHost {
 public:
  std::vector<std::string> calls;

  void LoadTimeline(std::uint8_t index) override {
    calls.push_back(std::format("load timeline {}", index));
  }
  void TickTimeline(std::uint16_t child_script_index) override {
    calls.push_back(std::format("tick timeline {}", child_script_index));
  }
  void FreeTimeline() override { calls.emplace_back("free timeline"); }
  void UpdateTransforms() override { calls.emplace_back("update transforms"); }
  void InitializeTransforms() override {
    calls.emplace_back("initialize transforms");
  }
  void UpdateParticleEnvironment() override {
    calls.emplace_back("update particle environment");
  }
  void SpawnScript(std::uint16_t script_index) override {
    calls.push_back(std::format("spawn script {}", script_index));
  }
  void AttachRenderer(std::uint8_t index, std::int32_t parameters) override {
    calls.push_back(std::format("attach renderer {} parameter {:#x}", index,
                                static_cast<std::uint32_t>(parameters)));
  }
  void UpdateRenderers() override { calls.emplace_back("update renderers"); }
  void EmitParticles(std::uint8_t event) override {
    calls.push_back(std::format("emit particles {}", event));
  }
};

std::string Joined(const std::vector<std::string>& parts,
                   std::string_view separator) {
  std::string text;
  for (const std::string& part : parts) {
    if (!text.empty()) text += separator;
    text += part;
  }
  return text.empty() ? std::string("nothing") : text;
}

// Where the script continues after the branch at the cursor for each value
// its register may hold.
std::string RegisterBranchView(effects::ScriptCursor cursor,
                               const content::EffectInstruction& instruction) {
  const auto reg = instruction.operands[0];
  const std::uint16_t next = cursor.index;
  std::string text =
      std::format("register {} holding 0 1 2 3 continues at", reg);
  for (std::uint8_t value = 0; value < effects::kScriptRegisters; ++value) {
    effects::ScriptRegisters registers{};
    registers.at(reg) = value;
    cursor.index = next;
    const auto step = effects::BranchIfScriptRegisterEqual(cursor, registers);
    CHECK(step.has_value());
    text += std::format(" {}", cursor.index);
  }
  return text;
}

// The register the set_register at the cursor sets, then the timeline a root
// instance's load_register_timeline of that register loads with it.
std::string RegisterTimelineView(
    const content::EffectPackage& package, effects::ScriptCursor cursor,
    const content::EffectInstruction& instruction) {
  effects::ScriptRegisters registers{};
  CHECK(effects::SetScriptRegister(cursor, registers).has_value());
  const auto reg = instruction.operands[0];
  const content::EffectOpcodeSpec* load =
      content::FindEffectOpcode("load_register_timeline");
  REQUIRE(load != nullptr);
  const std::array<content::EffectInstruction, 1> loader{
      content::EffectInstruction{.opcode = load->opcode, .operands = {reg}}};
  effects::TimelineRemap remap{};
  const auto& map = Present(package.parameters).timeline_map;
  for (std::size_t entry = 0; entry < map.size() && entry < remap.map.size();
       ++entry) {
    remap.map.at(entry) = map[entry];
  }
  remap.timeline_count =
      static_cast<std::int32_t>(Present(package.timelines).size());
  effects::ScriptCursor load_cursor{.script = loader, .index = 1};
  RecordingScriptHost host;
  CHECK(
      effects::LoadRegisterTimeline(load_cursor, registers, false, remap, host)
          .has_value());
  return std::format("register {} = {}; {}", reg, registers.at(reg),
                     Joined(host.calls, "; "));
}

// Runs the handler of the script's instruction `index` as the effect script
// loop does, with the cursor already past it.
std::string InstructionView(const content::EffectPackage& package,
                            std::size_t index) {
  const auto& script = Present(package.script);
  const content::EffectInstruction& instruction = script.at(index);
  const content::EffectOpcodeSpec* spec =
      content::FindEffectOpcode(instruction.opcode);
  REQUIRE(spec != nullptr);
  effects::ScriptCursor cursor{.script = script,
                               .index = static_cast<std::uint16_t>(index + 1)};
  RecordingScriptHost host;
  if (spec->name == "attach_renderer") {
    CHECK(effects::AttachScriptRenderer(cursor, 0, host).has_value());
    return Joined(host.calls, "; ");
  }
  if (spec->name == "load_timeline_and_loop") {
    CHECK(effects::LoadTimelineImmediate(cursor, host).has_value());
    return std::format("{}; next {}", Joined(host.calls, "; "), cursor.index);
  }
  if (spec->name == "branch_if_register_equal") {
    return RegisterBranchView(cursor, instruction);
  }
  if (spec->name == "set_particle_color_curves") {
    std::vector<effects::ParticleColorCurves> curves(
        Present(package.particles).size());
    CHECK(effects::SetParticleColorCurves(cursor, curves).has_value());
    const auto particle = instruction.operands[0];
    const effects::ParticleColorCurves& set = curves.at(particle);
    return std::format("particle {} curves {} {} {}", particle, set.red,
                       set.green, set.blue);
  }
  REQUIRE(spec->name == "set_register");
  return RegisterTimelineView(package, cursor, instruction);
}

// The timeline tracks' and action-control commands' calls, by frame.
class RecordingPlayback final : public effects::TimelinePlaybackHost,
                                public effects::ActionControlHost {
 public:
  explicit RecordingPlayback(const content::EffectPackage& package)
      : package_(&package) {}

  std::int16_t frame = 0;
  bool advanced = false;
  std::vector<std::string> calls;

  [[nodiscard]] bool FrameHeld() override { return false; }
  void SampleCurves(std::int16_t /*curve_frame*/) override {}
  void EmitParticles(const effects::ParticleEmission& emission) override {
    Log(std::format("emit particles {}", emission.event));
  }
  void PlayStream(std::int32_t handle) override {
    Log(std::format("stream {}", handle));
  }
  void PlaySfx(std::int32_t group, std::uint16_t effect) override {
    Log(std::format("sfx {:#x} {}", group, effect));
  }
  [[nodiscard]] std::optional<effects::Translation> TransformTranslation(
      std::uint8_t /*transform*/) override {
    return kTransformAt;
  }
  void PlayWorldSfx(std::int32_t group, std::uint16_t effect,
                    const effects::SoundPoint& point) override {
    Log(std::format("world sfx {:#x} {} at {} {} {}", group, effect, point.x,
                    point.y, point.z));
  }
  void AttachRenderer(std::uint8_t renderer, std::int32_t parameters) override {
    const auto& behaviors = package_->behaviors;
    std::string name = std::format("renderer {}", renderer);
    if (renderer < behaviors.size()) {
      if (const auto& behavior = behaviors[renderer]) name = *behavior;
    }
    if (name.ends_with(".Trail")) {
      const effects::TrailEmitterPlan plan =
          effects::PlanTrailEmitter(parameters);
      Log(std::format("{} lifetime {} particle {}", name, plan.lifetime,
                      plan.definition_index));
      return;
    }
    Log(std::format("{} {}", name, parameters));
  }
  void Vibrate(std::uint8_t pattern) override {
    Log(std::format("vibrate {}", pattern));
  }
  void ShakeCamera(const effects::ShakeChannels& channels) override {
    Log(std::format("shake channels {} curve {} amplitude {} step {} random {}",
                    channels.mask, channels.shape, channels.amplitude,
                    channels.step, channels.random));
  }
  [[nodiscard]] bool SpawnChild(std::size_t target,
                                std::optional<std::uint8_t> actor) override {
    Log(std::format("spawn child {} actor {}", target, actor.value_or(0)));
    return true;
  }
  void Perform(const effects::ActionControl& control) override {
    const content::EffectActionCommandSpec* spec =
        content::FindEffectActionCommand(
            static_cast<std::uint8_t>(control.command));
    REQUIRE(spec != nullptr);
    std::string text(spec->name);
    const std::array<std::uint8_t, 2> operands{control.operand0,
                                               control.operand1};
    for (std::size_t at = 0; at < spec->OperandCount(); ++at) {
      text += std::format(" {}={}", spec->operands.at(at), operands.at(at));
    }
    Log(text);
  }
  [[nodiscard]] bool AdvanceKey() override {
    advanced = true;
    return false;
  }

 private:
  void Log(std::string_view call) {
    calls.push_back(std::format("{}: {}", frame, call));
  }

  const content::EffectPackage* package_;
};

// One frame of the tick of `track`'s key `index`, on the host's frame. The
// shake tick counts `key_timer` down from the key's due frame.
effects::TrackStep TickKey(const content::EffectSoundTrack& track,
                           std::size_t index, std::int16_t& /*key_timer*/,
                           RecordingPlayback& host) {
  return effects::TickSoundTrack(track.keys.at(index), host.frame, 0, host);
}
effects::TrackStep TickKey(const content::EffectRendererTrack& track,
                           std::size_t index, std::int16_t& /*key_timer*/,
                           RecordingPlayback& host) {
  return effects::TickRendererTrack(track.keys.at(index), host.frame, host);
}
effects::TrackStep TickKey(const content::EffectVibrationTrack& track,
                           std::size_t index, std::int16_t& /*key_timer*/,
                           RecordingPlayback& host) {
  return effects::TickVibrationTrack(track.keys.at(index), host.frame,
                                     effects::VibrationEndpoints{}, host);
}
effects::TrackStep TickKey(const content::EffectShakeTrack& track,
                           std::size_t index, std::int16_t& key_timer,
                           RecordingPlayback& host) {
  return effects::TickCameraShakeTrack(track.keys.at(index), track.keys.front(),
                                       host.frame, key_timer, host);
}
effects::TrackStep TickKey(const content::EffectActionTrack& track,
                           std::size_t index, std::int16_t& /*key_timer*/,
                           RecordingPlayback& host) {
  static_cast<void>(
      effects::TickActionControlTrack(track.keys.at(index), host.frame, host));
  return host.advanced ? effects::TrackStep::kNextKey
                       : effects::TrackStep::kContinue;
}

// Plays the track's key `index` from frame 0 until its tick moves on.
std::string KeyView(const content::EffectPackage& package,
                    const content::EffectTrack& track, std::size_t index) {
  RecordingPlayback host(package);
  std::visit(
      [&](const auto& typed) {
        std::int16_t key_timer = 1;
        if constexpr (requires { TickKey(typed, index, key_timer, host); }) {
          for (; host.frame < kTraceFrames; ++host.frame) {
            if (TickKey(typed, index, key_timer, host) !=
                effects::TrackStep::kContinue) {
              break;
            }
          }
          CHECK(host.frame < kTraceFrames);
        } else {
          FAIL("no key trace for " << typed.kTag << " tracks");
        }
      },
      track);
  return Joined(host.calls, "; ");
}

class RecordingForces final : public effects::ParticleForceHost {
 public:
  VS::Core::Math::Vec3 gravity{};
  std::int32_t drag = 0;

  void SetParticleGravity(VS::Core::Math::Vec3 value) override {
    gravity = value;
  }
  void SetParticleDrag(std::int32_t value) override { drag = value; }
};

// The definition as the runtime reads it: a curve's samples, a transform's
// rotation, a sprite's drawn texture, the particle forces at the curves'
// sample 0 (the value the live sweep leaves unwritten) or a sprite program's
// frame on each advance.
std::string DefinitionView(const content::EffectPackage& package,
                           const std::vector<std::string>& tokens) {
  const std::string_view block = tokens.at(1);
  if (block == "parameters") {
    RecordingForces forces;
    const std::array<std::int32_t, 1> samples{};
    REQUIRE(effects::UpdateParticleGravityAndDrag(&Present(package.parameters),
                                                  samples, forces) ==
            effects::ParticleForceStatus::kApplied);
    return std::format("gravity {} {} {} drag {}", forces.gravity.x,
                       forces.gravity.y, forces.gravity.z, forces.drag);
  }
  if (block == "sprites") {
    const auto texture = Required(effects::PackageTextureOf(
        Present(package.sprites).sprites.at(Number(tokens.at(3))),
        package.texture_binding));
    return std::format("clut {} tpage {} uv {} {} size {} {}", texture.clut,
                       texture.tpage, texture.u, texture.v, texture.w,
                       texture.h);
  }
  const std::size_t index = Number(tokens.at(2));
  if (block == "curves") {
    const auto& curves = Present(package.curves);
    const effects::EffectCurveBlock curve_block{
        .header_count = static_cast<std::uint32_t>(curves.size()),
        .curves = curves};
    std::vector<std::string> samples;
    for (std::size_t at = 0; at < curves.at(index).size(); ++at) {
      const effects::CurveSample sample = effects::SampleEffectCurve(
          curve_block, static_cast<std::int32_t>(index + 1),
          static_cast<std::int32_t>(at));
      REQUIRE(sample.status == effects::CurveSampleStatus::kSampled);
      samples.push_back(std::to_string(sample.value));
    }
    return Joined(samples, " ");
  }
  if (block == "transforms") {
    const effects::TransformDefinition definition =
        effects::TransformDefinitionOf(Present(package.transforms).at(index));
    return std::format("rotation {} {} {}", definition.rotation_x,
                       definition.rotation_y, definition.rotation_z);
  }
  REQUIRE(block == "sprite_programs");
  const content::EffectSpriteProgram& program =
      Present(package.sprite_programs).at(index);
  effects::TextureAnimationState state{};
  effects::RestartTextureAnimation(state, 0);
  std::vector<std::string> shown;
  std::uint16_t frame = 0;
  for (int step = 0; step < kProgramSteps; ++step) {
    const effects::TextureAnimationAdvance advance =
        effects::AdvanceTextureAnimation(state, program);
    if (advance.step == effects::TextureAnimationStep::kStopped) {
      shown.emplace_back("stop");
      break;
    }
    REQUIRE(advance.step != effects::TextureAnimationStep::kRefused);
    if (advance.step == effects::TextureAnimationStep::kFrame) {
      frame = advance.frame;
    }
    shown.push_back(std::to_string(frame));
  }
  return Joined(shown, " ");
}

// The record's view through its runtime consumer.
std::string ConsumerView(const content::EffectPackage& package,
                         const content::JsonDocument& record) {
  const auto tokens = Tokens(record.at("record").get<std::string>());
  const auto family = record.at("family").get<std::string>();
  const auto kind = record.at("kind").get<std::string>();
  if (family == "instruction") {
    const std::size_t index = Number(tokens.at(2));
    const content::EffectOpcodeSpec* spec =
        content::FindEffectOpcode(Present(package.script).at(index).opcode);
    REQUIRE(spec != nullptr);
    CHECK(spec->name == kind);
    return InstructionView(package, index);
  }
  if (family == "key") {
    const content::EffectTrack& track = Present(package.timelines)
                                            .at(Number(tokens.at(2)))
                                            .tracks.at(Number(tokens.at(4)));
    CHECK(TrackTag(track) == kind);
    return KeyView(package, track, Number(tokens.at(6)));
  }
  REQUIRE(family == "definition");
  return DefinitionView(package, tokens);
}

// Checks the unedited effect reads as the battle loads it.
void CheckReadsAsLoaded(const content::DataStore& store,
                        const content::EffectDocument& original) {
  REQUIRE(original.origin.has_value());
  if (!original.origin) return;
  const auto number = content::EffectPackageNumber(original.origin->source);
  REQUIRE(number.has_value());
  if (!number) return;
  const auto loaded = Required(content::LoadEffectPackage(store, *number));
  CHECK(loaded->package == original.package);
}

// Applies the record's edits to the effect's JSON `text` and reads it back;
// the edited package validates and writes back to the JSON its author wrote,
// less the informational label the labels pass adds.
std::optional<content::EffectDocument> ReadEdited(
    std::span<const std::byte> text, const std::string& id,
    const content::JsonDocument& record) {
  content::JsonDocument json = Required(content::ParseJsonText(text, id));
  EditRecord(json, record);
  const std::string edited_text = content::FormatJsonText(json);
  auto edited = content::ParseEffectDocument(Bytes(edited_text), id);
  INFO((edited ? std::string() : edited.error()));
  REQUIRE(edited.has_value());
  if (!edited) return std::nullopt;
  const auto valid = content::ValidateEffectPackage(edited->package, id);
  INFO((valid ? std::string() : valid.error()));
  CHECK(valid.has_value());
  const std::string written = content::FormatEffectDocument(*edited);
  json.erase(std::string(content::kDisplayName));
  CHECK(Required(content::ParseJsonText(Bytes(written), id)) == json);
  return std::move(*edited);
}

// Checks one fixture record: the edit changes that record alone and its
// consumer shows what the reading predicted, before and after.
void CheckRecord(const content::DataStore& store,
                 const content::ImageFileReader& files,
                 const content::JsonDocument& record) {
  const auto id = record.at("effect").get<std::string>();
  const auto pointer = record.at("record").get<std::string>();
  INFO(id << " " << pointer);
  const auto text = files(content::EffectPath(id));
  REQUIRE(text.has_value());
  if (!text) return;
  const auto original = Required(content::ParseEffectDocument(*text, id));
  CheckReadsAsLoaded(store, original);
  const auto edited = ReadEdited(*text, id, record);
  if (!edited) return;
  CHECK(edited->package != original.package);
  content::EffectPackage restored = edited->package;
  RestoreRecord(restored, original.package, Tokens(pointer));
  CHECK(restored == original.package);
  const content::JsonDocument& consumer = record.at("consumer");
  CHECK(ConsumerView(original.package, record) ==
        consumer.at("before").get<std::string>());
  CHECK(ConsumerView(edited->package, record) ==
        consumer.at("after").get<std::string>());
}

}  // namespace

TEST_CASE("Each seeded effect cold-read edit reads back and plays as read",
          "[effects][extract]") {
  const content::DataStore& store = ExtractedStore();
  const auto files = content::DirectoryFileReader(store.Root());
  const std::string fixture_text = VS::test_support::ReadTestFile(
      "Native\\Tests\\data\\effects\\cold-read-edits.json");
  const content::JsonDocument fixture =
      Required(content::ParseJsonText(Bytes(fixture_text), "fixture"));
  REQUIRE(fixture.at("records").size() == 15);
  for (const content::JsonDocument& record : fixture.at("records")) {
    CheckRecord(store, files, record);
  }
}
