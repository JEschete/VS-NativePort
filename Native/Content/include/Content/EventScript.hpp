#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/JsonText.hpp"

// Event scripts as typed programs (ASSET_PIPELINE.md 6.10, #202): the
// cutscene and room scripts the event VM runs, authored as JSON instructions
// with named operations and arguments, labels for branch targets, dialog
// lines as text markup, and the text box frame shapes and vibration patterns
// the script uses. VS.Extract evt-json imports EVENT/NNNN.EVT and BATTLE.PRG's
// built-in subroutine; the room converter imports the MPD room scripts into
// room.json in the same form.
namespace VS::Content {
class RoomReferences;
struct ActionCatalog;

// Version 7 binds imported dialog by semantic catalog ID.
inline constexpr ConverterVersion kEventScriptConverter{
    .name = "evt-json",
    .version = 7,
};
inline constexpr std::string_view kEventScriptSchema = "vs.event-script";
inline constexpr std::uint32_t kEventScriptSchemaVersion = 1;
inline constexpr std::int32_t kUnlockActionOperation = 3;
inline constexpr std::string_view kEventScriptDirectory = "events";
inline constexpr std::string_view kEventScriptSchemaPath{
    "events/event-script.schema.json",
};
// The schema's $id, which room-gameplay.schema.json references.
inline constexpr std::string_view kEventScriptSchemaId{
    "https://vs-nativeport/schemas/events/event-script.schema.json",
};
// BATTLE.PRG's built-in subroutine (special operation 16).
inline constexpr std::string_view kEventSubroutineId = "subroutine";
inline constexpr std::string_view kEventSubroutineSource = "BATTLE/BATTLE.PRG";
inline constexpr std::uint32_t kEventSubroutineOffset = 0x8135C;
inline constexpr std::size_t kEventSubroutineBytes = 132;

// What an argument's value means, and what the validator checks.
enum class EventArgumentKind : std::uint8_t {
  kUnsigned,
  kSigned,
  kBoolean,
  // A named value of the argument's domain.
  kEnum,
  // An instruction of the same program, by label. The original holds the
  // signed distance in bytes from the instruction.
  kBranch,
  // An instruction of the same program, by label; the original holds the
  // signed distance back.
  kBranchBack,
  // A dialog line of the same program, by id.
  kText,
  // A text box frame style the program defines (9 to 15), or a built-in one.
  kFrameStyle,
  // A vibration pattern of the program (0 to 7).
  kVibration,
  // Another scene by role; event-NNNN is the original slot spelling.
  kEventFile,
  // A script flag (0 to 255 unless the field is wider).
  kScriptFlag,
  // A script actor slot.
  kActor,
  // One of the 16 loop counters.
  kLoopCounter,
  // One of the 4 script threads.
  kThread,
  // The numbers of the catalogs the game loads by number. JSON names each
  // by its stable id when the catalogs bind the number (EventReferences.hpp),
  // else by the number. A zone by its number (legacy_zone).
  kZone,
  // A destination zone: 0 is the current zone ("current" in JSON).
  kDestinationZone,
  // A room by its slot in the zone the instruction's zone argument names,
  // which a room id must belong to. A room of the current zone stays a slot.
  kRoom,
  // An item by its number.
  kItem,
  // An action by its identity; numbers name the original action table.
  kAction,
  // A shared animation set by the request number that loads it.
  kAnimationSetRequest,
  // A music file by its music number.
  kMusic,
  // A sound effect bank by its bank number.
  kSoundBank,
  // A splash image by its entry in SplashImages.hpp.
  kSplashImage,
  // An effect by its package number (EffectPackages.hpp).
  kEffect,
};

// Where an argument's bits lay in the original instruction: `bits` bits from
// bit `shift` of the little-endian `width`-byte value at byte `offset` (from
// the opcode byte), placed at bit `value_shift` of the argument.
inline constexpr std::uint8_t kEventByteBits = 8;

struct EventArgumentBits {
  std::uint8_t offset = 0;
  std::uint8_t width = 1;
  std::uint8_t shift = 0;
  std::uint8_t bits = kEventByteBits;
  std::uint8_t value_shift = 0;
};

struct EventEnumValue {
  std::int32_t value = 0;
  std::string_view name;
};

inline constexpr std::size_t kMaximumArgumentSegments = 3;

struct EventArgumentSpec {
  std::string_view name;
  EventArgumentKind kind = EventArgumentKind::kUnsigned;
  bool is_signed = false;
  std::array<EventArgumentBits, kMaximumArgumentSegments> segments{};
  std::uint8_t segment_count = 1;
  // The value's unit ("frames", "1/4096 turn", ...) or empty for a count,
  // index or code.
  std::string_view unit;
  std::string_view role;
  std::span<const EventEnumValue> values;

  [[nodiscard]] std::span<const EventArgumentBits> Segments() const {
    return std::span(segments).first(segment_count);
  }
  // The total bits the original field holds, and the values they hold.
  [[nodiscard]] std::uint32_t Bits() const;
  [[nodiscard]] std::int64_t Minimum() const;
  [[nodiscard]] std::int64_t Maximum() const;
};

// Bits no handler reads. The importer keeps their values as provenance and
// the canonical encoding writes them as zero.
struct EventReservedBits {
  std::uint8_t offset = 0;
  std::uint8_t width = 1;
  std::uint8_t shift = 0;
  std::uint8_t bits = kEventByteBits;
};

inline constexpr std::size_t kMaximumEventArguments = 16;

struct EventOpcodeSpec {
  std::uint8_t code = 0;
  std::string_view name;
  // The original instruction's bytes, opcode included.
  std::uint8_t length = 0;
  std::span<const EventArgumentSpec> arguments;
  std::span<const EventReservedBits> reserved;
  std::string_view summary;
  // The native handler that defines the semantics.
  std::string_view source;
};

// The executable operations, by code; nothing for an opcode the VM refuses.
[[nodiscard]] const EventOpcodeSpec* FindEventOpcode(std::uint8_t code);
[[nodiscard]] const EventOpcodeSpec* FindEventOpcode(std::string_view name);
[[nodiscard]] std::span<const EventOpcodeSpec> EventOpcodes();
// The index of `spec`'s argument named `name`, if any.
[[nodiscard]] std::optional<std::size_t> EventArgumentIndex(
    const EventOpcodeSpec& spec, std::string_view name);

// One instruction: its operation and its arguments in the operation's order.
// A branch argument holds the target's instruction index.
struct EventInstruction {
  std::uint8_t opcode = 0;
  std::array<std::int32_t, kMaximumEventArguments> arguments{};
  // The name branches use for this instruction; empty when none does.
  std::string label;

  friend bool operator==(const EventInstruction&,
                         const EventInstruction&) = default;
};

// Shared lines are references in documents. Loading resolves their markup
// against the current text layers; room-local scripts can still own a line.
struct EventLine {
  std::string id;
  std::string markup;
  [[nodiscard]] bool Shared() const { return id.starts_with("text.event."); }

  friend bool operator==(const EventLine&, const EventLine&) = default;
};

// A line's markup as game-encoded text (E7-terminated), or the token at fault.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
EncodeEventText(std::string_view markup, std::string_view id);
// Game-encoded text up to its E7 as markup; every byte sequence decodes.
[[nodiscard]] std::expected<std::string, std::string> DecodeEventText(
    std::span<const std::byte> bytes, std::string_view id);

// A text box frame shape (Menu/TextBoxFrames.hpp): its vertices (x, y in
// 256ths of the box's width and height from its corner), the first
// `base_vertices` of which form the outline, the faces always drawn, and the
// selectable parts. A part replaces the outline from `start_edge` to
// `resume_edge` with the next `vertex_count` vertices and adds its faces. A
// face lists four vertices; a triangle ends with kEventFrameTriangle.
inline constexpr std::uint8_t kEventFrameTriangle = 255;
inline constexpr std::size_t kEventFrameFaceVertices = 4;
using EventFrameFace = std::array<std::uint8_t, kEventFrameFaceVertices>;

struct EventFramePart {
  std::uint8_t start_edge = 0;
  std::uint8_t resume_edge = 0;
  std::uint8_t vertex_count = 0;
  std::vector<EventFrameFace> faces;

  friend bool operator==(const EventFramePart&,
                         const EventFramePart&) = default;
};

struct EventFrameShape {
  std::uint8_t base_vertices = 0;
  std::vector<std::array<std::uint8_t, 2>> vertices;
  std::vector<EventFrameFace> faces;
  std::vector<EventFramePart> parts;

  friend bool operator==(const EventFrameShape&,
                         const EventFrameShape&) = default;
};

// A motor's envelope (Input/Controller.cpp AdvanceEnvelope): each step moves
// the motor towards the next step's level over `frames` frames; the end's
// level is where the last step heads.
struct EventVibrationStep {
  std::uint8_t frames = 0;
  std::uint8_t level = 0;

  friend bool operator==(const EventVibrationStep&,
                         const EventVibrationStep&) = default;
};

struct EventVibrationEnvelope {
  std::vector<EventVibrationStep> steps;
  std::uint8_t end_level = 0;

  friend bool operator==(const EventVibrationEnvelope&,
                         const EventVibrationEnvelope&) = default;
};

struct EventVibration {
  EventVibrationEnvelope small_motor;
  EventVibrationEnvelope large_motor;

  friend bool operator==(const EventVibration&,
                         const EventVibration&) = default;
};

// The frame styles a script may define: 9 to 15 (lower styles are built in).
inline constexpr int kEventFrameStyleFirst = 9;
inline constexpr int kEventFrameStyleEnd = 16;
inline constexpr std::size_t kEventFrameStyles{
    kEventFrameStyleEnd - kEventFrameStyleFirst,
};
inline constexpr std::size_t kEventVibrationPatterns = 8;

struct EventScript {
  std::vector<EventInstruction> instructions;
  std::vector<EventLine> text;
  std::array<std::optional<EventFrameShape>, kEventFrameStyles> frame_styles{};
  std::array<std::optional<EventVibration>, kEventVibrationPatterns>
      vibrations{};

  friend bool operator==(const EventScript&, const EventScript&) = default;
};

// The value of argument `argument` of `spec` in the original instruction
// bytes, and the bytes of an instruction (reserved bits zero).
[[nodiscard]] std::int32_t ReadEventArgument(const EventArgumentSpec& argument,
                                             std::span<const std::byte> bytes);

// --- The original byte form (import and offline exactness only)

// A script's code: instructions from the start of `code` up to and including
// the first that ends the program at the outermost level, refusing invalid
// opcodes, truncated instructions and branches outside instruction
// boundaries. `consumed` is the bytes the instructions take.
struct DecodedEventCode {
  std::vector<EventInstruction> instructions;
  std::size_t consumed = 0;
};
[[nodiscard]] std::expected<DecodedEventCode, std::string> DecodeEventCode(
    std::span<const std::byte> code, std::string_view where);
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
EncodeEventCode(std::span<const EventInstruction> instructions,
                std::string_view where);

// A byte the original holds as `canonical ^ bits`.
struct EventBytePatch {
  std::uint32_t offset = 0;
  std::uint8_t bits = 0;
  friend bool operator==(const EventBytePatch&,
                         const EventBytePatch&) = default;
};

struct DialogPatch {
  std::string id;
  std::size_t offset = 0;
  std::string original;
  std::string native;
  friend bool operator==(const DialogPatch&, const DialogPatch&) = default;
};

// What the canonical encoding does not reproduce: the original's size (the
// canonical bytes padded with zeros) and the bytes that differ (reserved
// bits, ignored text bits, gaps and padding).
struct EventScriptImport {
  std::uint32_t bytes = 0;
  std::vector<EventBytePatch> patches;
  std::vector<DialogPatch> dialog{};
  friend bool operator==(const EventScriptImport&,
                         const EventScriptImport&) = default;
};

struct DecodedEventScript {
  EventScript script;
  EventScriptImport import;
};

// A whole script with its header (code, dialog strings, frame style and
// vibration tables). `where` names it in errors.
[[nodiscard]] std::expected<DecodedEventScript, std::string>
DecodeEventScriptBytes(std::span<const std::byte> bytes,
                       std::string_view where);
// The canonical encoding, or with `import` the original bytes.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
EncodeEventScriptBytes(const EventScript& script,
                       const EventScriptImport* import, std::string_view where);
// The patches that turn `canonical` into `original`; refuses an original
// shorter than its canonical encoding.
[[nodiscard]] std::expected<EventScriptImport, std::string> DiffEventBytes(
    std::span<const std::byte> canonical, std::span<const std::byte> original,
    std::string_view where);
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
ApplyEventImport(std::vector<std::byte> canonical,
                 const EventScriptImport& import, std::string_view where);

// --- Validation and JSON

// Nothing when the VM can run `script`; otherwise the first problem, naming
// its instruction ("instruction 12 (show_text_box): ...").
[[nodiscard]] std::expected<void, std::string> ValidateEventScript(
    const EventScript& script, std::string_view where);

// The script as a JSON object (instructions, text, frame_styles,
// vibrations), shared by event documents and room.json scripts. Writing
// names each catalog argument by the id `references` binds to its number;
// reading resolves those ids and refuses one when `references` is null.
[[nodiscard]] JsonDocument EventScriptJson(
    const EventScript& script, const RoomReferences* references = nullptr,
    const ActionCatalog* actions = nullptr);
[[nodiscard]] std::expected<EventScript, std::string> EventScriptOf(
    const JsonDocument& json, std::string_view where,
    const RoomReferences* references = nullptr,
    const ActionCatalog* actions = nullptr);

// events/<id>.json: one event, with its id, the disc file it came from (none
// for an authored event) and its script.
struct EventDocument {
  std::string id;
  std::optional<JsonSource> origin;
  EventScript script;
};

[[nodiscard]] std::string FormatEventDocument(
    const EventDocument& document, const RoomReferences* references = nullptr,
    const ActionCatalog* actions = nullptr);
[[nodiscard]] std::expected<EventDocument, std::string> ParseEventDocument(
    std::span<const std::byte> text, std::string_view where,
    const RoomReferences* references = nullptr,
    const ActionCatalog* actions = nullptr);
// The committed JSON Schema (Native\Content\schemas\events\).
[[nodiscard]] std::string FormatEventScriptSchema();

// events/import/<id>.json: the original's size and the patches that rebuild
// it from the canonical encoding, for offline exactness checks only.
inline constexpr std::string_view kEventImportSchema = "vs.event-import";
inline constexpr std::uint32_t kEventImportSchemaVersion = 1;
[[nodiscard]] std::string FormatEventImport(std::string_view id,
                                            const EventScriptImport& import);
[[nodiscard]] std::expected<EventScriptImport, std::string> ParseEventImport(
    std::span<const std::byte> text, std::string_view id,
    std::string_view where);
[[nodiscard]] JsonDocument EventScriptImportJson(
    const EventScriptImport& import);
[[nodiscard]] std::expected<EventScriptImport, std::string> EventScriptImportOf(
    const JsonDocument& json, std::string_view where);

// Authored scene identities are stable across display-name and dialog edits.
// The manifest and paths retain the import slot as their storage key.
struct EventIdentity {
  std::uint32_t number;
  std::string_view id;
};
[[nodiscard]] std::span<const EventIdentity> EventIdentities();
[[nodiscard]] std::string EventId(std::uint32_t number);
[[nodiscard]] std::optional<std::uint32_t> EventNumber(std::string_view id);
[[nodiscard]] std::string EventStorageKey(std::string_view id);
[[nodiscard]] std::string EventPath(std::string_view id);
[[nodiscard]] std::string EventImportPath(std::string_view id);
// The conversion manifest output that publishes event `id` (events.<id>).
[[nodiscard]] std::string EventOutputId(std::string_view id);
}  // namespace VS::Content
