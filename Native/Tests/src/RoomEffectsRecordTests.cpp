#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/JsonText.hpp"
#include "Content/MpdFields.hpp"
#include "Content/MpdFile.hpp"
#include "Content/RoomEffects.hpp"
#include "Content/RoomGeometryLayout.hpp"
#include "Content/RoomReferences.hpp"
#include "Field/RoomEffectsCore.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/MpdRooms.hpp"

namespace {

namespace content = VS::Content;
namespace fx = VS::Field::room_effects;
using Bytes = std::vector<std::byte>;
using content::MpdFile;
using content::MpdRoomSection;
using content::RoomEffects;
using content::RoomEffectsImport;
using content::RoomGeometryLayout;
using content::RoomPolygonKind;
using content::RoomPolygonRef;
using VS::test_support::ErrorOf;
using VS::test_support::ExtractedRooms;
using VS::test_support::JsonFixture;
using VS::test_support::Reparsed;
using VS::test_support::Required;

constexpr std::uint8_t kTriangleType = 0x34;
constexpr std::size_t kPolygonTypeAt = 0xF;

// --------------------------------------------------------------- sample room

// Group 0: two triangles and a quad; group 1: two quads.
RoomGeometryLayout SampleLayout() {
  return RoomGeometryLayout{
      .groups = {{.triangles = 2, .quads = 1}, {.triangles = 0, .quads = 2}}};
}

// The canonical geometry section `layout` describes; triangles carry the
// type byte the effects read as a triangle.
Bytes Geometry(const RoomGeometryLayout& layout) {
  Bytes bytes(content::RoomGeometryBytes(layout));
  content::mpd::PutU32(bytes, 0,
                       static_cast<std::uint32_t>(layout.groups.size()));
  for (std::uint32_t group = 0; group < layout.groups.size(); ++group) {
    const std::size_t block =
        Required(content::RoomGeometryBlockOffset(layout, group));
    content::mpd::PutU32(bytes,
                         content::RoomGeometryGroupOffset(group) +
                             content::kRoomGeometryBlockOffsetAt,
                         static_cast<std::uint32_t>(block));
    content::mpd::PutU32(bytes, block, layout.groups[group].triangles);
    content::mpd::PutU32(bytes, block + 4, layout.groups[group].quads);
    for (std::uint32_t index = 0; index < layout.groups[group].triangles;
         ++index) {
      const std::size_t at = Required(content::RoomPolygonOffset(
          layout, {.group = group,
                   .kind = RoomPolygonKind::kTriangle,
                   .index = index}));
      content::mpd::PutU8(bytes, at + kPolygonTypeAt, kTriangleType);
    }
  }
  return bytes;
}

MpdFile SampleFile() {
  MpdFile file;
  file.room.emplace();
  file.room->at(static_cast<std::size_t>(MpdRoomSection::kGeometry)) =
      Geometry(SampleLayout());
  return file;
}

content::RoomLightingTriangle LightTriangle(std::int16_t origin,
                                            std::uint8_t shade) {
  content::RoomLightingTriangle triangle;
  triangle.corners = {{{origin, origin},
                       {origin, static_cast<std::int16_t>(origin + 512)},
                       {static_cast<std::int16_t>(origin + 256), origin}}};
  triangle.colors = {{{shade, 128, 64}, {64, shade, 128}, {128, 64, shade}}};
  return triangle;
}

content::RoomLighting SampleLighting() {
  content::RoomLighting lighting;
  lighting.fallback = {.rgb = {0x60, 0x50, 0x40}, .code = 0x30};
  lighting.floor = {LightTriangle(-256, 255)};
  lighting.ceiling = {LightTriangle(128, 32)};
  return lighting;
}

content::RoomTextureEffect Frames() {
  content::RoomTextureFrames frames;
  frames.polygon = {.group = 0, .kind = RoomPolygonKind::kTriangle, .index = 1};
  frames.base = {16, 32};
  frames.frame_size = {8, 8};
  frames.frames = 4;
  frames.columns = 2;
  frames.delay = 3;
  frames.corners = {{0, 0}, {7, 0}, {0, 7}};
  return {.starts_active = true, .effect = frames};
}

content::RoomTextureEffect Images(bool band) {
  content::RoomTextureImages images;
  images.sheet = {.x = 768, .y = 0, .w = 16, .h = 64};
  if (band) {
    images.band_step = 2;
  } else {
    images.cells = content::RoomImageCells{.frames = 4, .columns = 1};
  }
  images.delay = 5;
  images.tick = 1;
  return {.starts_active = band, .effect = images};
}

content::RoomTextureEffect Scroll() {
  content::RoomTextureScroll scroll;
  scroll.polygon = {.group = 1, .kind = RoomPolygonKind::kQuad, .index = 1};
  scroll.base = {0, 64};
  scroll.extent = {32, 32};
  scroll.position = {4, 0};
  scroll.window = {16, 16};
  scroll.step_u = 1;
  scroll.step_v = -1;
  scroll.delay = 1;
  scroll.corners = {{0, 0}, {15, 0}, {0, 15}, {15, 15}};
  return {.starts_active = true, .effect = scroll};
}

content::RoomTextureEffect Swing() {
  content::RoomSwing swing;
  swing.group = 1;
  swing.axis = content::RoomSwingAxis::kX;
  swing.rest_angle = 1024;
  swing.initial_velocity = 16;
  swing.acceleration = -2;
  swing.damping_shift = 2;
  return {.starts_active = false, .effect = swing};
}

content::RoomEffectScript FallingScript() {
  content::RoomEffectScript script;
  script.starts_active = true;
  script.objects = {1, std::nullopt};
  script.commands = {
      content::RoomScriptVelocity{.velocity = {0, -8, 0},
                                  .damping = 15,
                                  .spin = {16, 0, 0},
                                  .spin_damping = 14},
      content::RoomScriptAdvanceMotion{
          .duration = std::nullopt,
          .motion = content::RoomScriptMotion::kGravity},
      content::RoomScriptPlaySound{
          .sound = 3, .mode = content::RoomScriptSoundMode::kCentred},
      content::RoomScriptSetTransform{.position = {160, -320, 480},
                                      .rotation = {-1024, 0, 512}},
      content::RoomScriptStartEffect{
          {.kind = content::RoomEffectSlotKind::kTextureEffect, .index = 4}},
      content::RoomScriptShowGroup{1},
      content::RoomScriptHideGroup{0},
      content::RoomScriptJump{1},
  };
  return script;
}

content::RoomEffectScript BurstScript() {
  content::RoomEffectScript script;
  script.objects = {0};
  script.commands = {
      content::RoomScriptRadialVelocity{
          .centre = {100, -50, 25}, .speed = 300, .damping = 7},
      content::RoomScriptSkip{},
      content::RoomScriptHideObject{},
      content::RoomScriptStopSound{3},
      content::RoomScriptStartEffect{
          {.kind = content::RoomEffectSlotKind::kScript, .index = 0}},
      content::RoomScriptStopScript{0},
      content::RoomScriptAdvanceMotion{
          .duration = 30, .motion = content::RoomScriptMotion::kDamped},
      content::RoomScriptJump{8},
  };
  return script;
}

RoomEffects SampleEffects() {
  RoomEffects effects;
  effects.lighting = SampleLighting();
  effects.texture_effects = {Frames(), Images(false), Images(true), Scroll(),
                             Swing()};
  effects.effect_scripts = {FallingScript(), BurstScript()};
  return effects;
}

RoomEffectsImport SampleImport() {
  RoomEffectsImport import;
  import.lighting_corner_tags = {{.layer = content::RoomLightingLayer::kFloor,
                                  .triangle = 0,
                                  .tags = {0x31, 1, 2}}};
  content::RoomTextureEffectImport frames;
  frames.slot = 0;
  frames.needs_reset = 0;
  frames.hidden_corner = content::RoomEffectUv{5, 6};
  content::RoomTextureEffectImport band;
  band.slot = 2;
  band.band_cells = content::RoomImageCells{.frames = 31, .columns = 8};
  content::RoomTextureEffectImport scroll;
  scroll.slot = 3;
  scroll.scroll_byte_13 = 7;
  scroll.scroll_padding = std::array<std::uint8_t, 4>{1, 2, 3, 4};
  content::RoomTextureEffectImport swing;
  swing.slot = 4;
  swing.swing_angle = 100;
  swing.swing_velocity = -5;
  import.texture_effects = {frames, band, scroll, swing};
  import.script_commands = {
      {.script = 0, .command = 3, .rotation_high = {1, 2, 3}}};
  return import;
}

MpdFile Encoded(const RoomEffects& effects,
                const RoomEffectsImport* import = nullptr) {
  MpdFile file = SampleFile();
  const auto encoded =
      content::EncodeRoomEffects(effects, import, SampleLayout(), file);
  INFO(ErrorOf(encoded));
  REQUIRE(encoded.has_value());
  return file;
}

Bytes& SectionOf(MpdFile& file, MpdRoomSection section) {
  return file.room->at(static_cast<std::size_t>(section));
}

std::string DecodeError(const MpdFile& file) {
  return ErrorOf(content::DecodeRoomEffects(file));
}

// The error decoding the sample after `edit` changes a section.
template <class Edit>
std::string EditedError(MpdRoomSection section, const Edit& edit) {
  MpdFile file = Encoded(SampleEffects());
  edit(SectionOf(file, section));
  return DecodeError(file);
}

void Put16(Bytes& bytes, std::size_t at, std::int32_t value) {
  content::mpd::PutU16(bytes, at, static_cast<std::uint16_t>(value));
}

void Put32(Bytes& bytes, std::size_t at, std::int64_t value) {
  content::mpd::PutU32(bytes, at, static_cast<std::uint32_t>(value));
}

void Put8(Bytes& bytes, std::size_t at, std::int32_t value) {
  content::mpd::PutU8(bytes, at, static_cast<std::uint8_t>(value));
}

std::string ValidateError(const RoomEffects& effects) {
  const RoomGeometryLayout layout = SampleLayout();
  return ErrorOf(content::ValidateRoomEffects(effects, &layout));
}

std::string EncodeError(const RoomEffects& effects,
                        const RoomEffectsImport* import = nullptr) {
  MpdFile file = SampleFile();
  return ErrorOf(
      content::EncodeRoomEffects(effects, import, SampleLayout(), file));
}

// The room fixture `name` in Native/Tests/data/rooms.
content::JsonDocument Fixture(std::string_view name) {
  return JsonFixture(std::format("rooms/{}", name));
}

const content::RoomReferences& NoReferences() {
  static const content::RoomReferences references;
  return references;
}

content::JsonDocument SampleJson() {
  return Reparsed(
      Required(content::RoomEffectsJson(SampleEffects(), NoReferences())));
}

template <class Edit>
std::string JsonError(const Edit& edit) {
  content::JsonDocument json = SampleJson();
  edit(json);
  return ErrorOf(content::RoomEffectsOf(json, NoReferences(), "effects"));
}

template <class Edit>
std::string ImportJsonError(const Edit& edit) {
  content::JsonDocument json =
      Reparsed(content::RoomEffectsImportJson(SampleImport()));
  edit(json);
  return ErrorOf(content::RoomEffectsImportOf(json, "import"));
}

// ------------------------------------------------------- synthetic round trip

TEST_CASE("Room effects encode canonically and decode to the same records",
          "[content-tables][mpd][room-fx]") {
  const auto decoded =
      Required(content::DecodeRoomEffects(Encoded(SampleEffects())));
  CHECK(decoded.records == SampleEffects());
  CHECK(decoded.import == RoomEffectsImport{});
}

TEST_CASE("Room effects rebuild the bytes their import keeps",
          "[content-tables][mpd][room-fx]") {
  const RoomEffectsImport import = SampleImport();
  const MpdFile file = Encoded(SampleEffects(), &import);
  const auto decoded = Required(content::DecodeRoomEffects(file));
  CHECK(decoded.records == SampleEffects());
  CHECK(decoded.import == import);
  CHECK(Encoded(decoded.records, &decoded.import) == file);
}

TEST_CASE("Room effects lay out the legacy sections",
          "[content-tables][mpd][room-fx]") {
  MpdFile file = Encoded(SampleEffects());
  CHECK(SectionOf(file, MpdRoomSection::kLighting).size() == 76);
  CHECK(SectionOf(file, MpdRoomSection::kTextureEffects).size() == 132);
  CHECK(SectionOf(file, MpdRoomSection::kEffectScripts).size() == 176);
  const Bytes& scripts = SectionOf(file, MpdRoomSection::kEffectScripts);
  CHECK(content::mpd::S16(scripts, 96) == -68);     // the jump back to 28
  CHECK(content::mpd::U16(scripts, 62) == 0xFFFF);  // rotation sign
}

TEST_CASE("Room effects leave a placeholder room without effects alone",
          "[content-tables][mpd][room-fx]") {
  MpdFile file;
  REQUIRE(content::EncodeRoomEffects({}, nullptr, {}, file).has_value());
  CHECK(!file.room.has_value());
  CHECK(Required(content::DecodeRoomEffects(file)) ==
        content::RoomEffectsDecoded{});
  RoomEffects lit;
  lit.lighting = content::RoomLighting{};
  REQUIRE(content::EncodeRoomEffects(lit, nullptr, {}, file).has_value());
  REQUIRE(file.room.has_value());
  CHECK(SectionOf(file, MpdRoomSection::kLighting).size() == 12);
}

// -------------------------------------------------------------------- JSON

TEST_CASE("Room effects write and read the fixture",
          "[content-tables][mpd][room-fx]") {
  const content::JsonDocument json = SampleJson();
  INFO(content::FormatJsonText(json));
  CHECK(json == Fixture("room-effects.json"));
  CHECK(Required(content::RoomEffectsOf(json, NoReferences(), "effects")) ==
        SampleEffects());
}

TEST_CASE("Room effect imports write and read the fixture",
          "[content-tables][mpd][room-fx]") {
  const content::JsonDocument json =
      Reparsed(content::RoomEffectsImportJson(SampleImport()));
  INFO(content::FormatJsonText(json));
  CHECK(json == Fixture("room-effects-import.json"));
  CHECK(Required(content::RoomEffectsImportOf(json, "import")) ==
        SampleImport());
}

TEST_CASE("Room effects author past the legacy sections' limits",
          "[content-tables][mpd][room-fx]") {
  RoomEffects effects = SampleEffects();
  effects.texture_effects.resize(65, Images(false));
  std::get<content::RoomScriptAdvanceMotion>(
      effects.effect_scripts[1].commands[6])
      .duration = 70'000;
  CHECK(ValidateError(effects).empty());
  const auto json =
      Reparsed(Required(content::RoomEffectsJson(effects, NoReferences())));
  CHECK(Required(content::RoomEffectsOf(json, NoReferences(), "effects")) ==
        effects);
  CHECK(EncodeError(effects) ==
        "texture_effects: 65 effects pass the 64 texture effect slots");
  effects.texture_effects.resize(5);
  CHECK(EncodeError(effects) ==
        "effect_scripts script 1 command 6: a duration of 70000 ticks is "
        "0x8000 or passes a halfword");
}

// ---------------------------------------------------------------- refusals

TEST_CASE("Room effects refuse malformed lighting",
          "[content-tables][mpd][room-fx]") {
  const auto lighting = MpdRoomSection::kLighting;
  CHECK(EditedError(lighting, [](Bytes& b) { b.resize(5); }) ==
        "lighting: 5 bytes are shorter than the 12-byte header");
  CHECK(EditedError(lighting, [](Bytes& b) { Put32(b, 4, 2); }) ==
        "lighting: 2 floor and 1 ceiling triangles take 108 bytes, not 76");
  CHECK(EditedError(lighting, [](Bytes& b) { Put16(b, 12, -257); }) ==
        "lighting: floor triangle 0: its bounds are not its corners' "
        "bounding box");
  CHECK(EditedError(lighting, [](Bytes& b) { Put16(b, 50, 0); }) ==
        "lighting: ceiling triangle 0: its bounds are not its corners' "
        "bounding box");
}

TEST_CASE("Room effects refuse malformed texture effect records",
          "[content-tables][mpd][room-fx]") {
  const auto textures = MpdRoomSection::kTextureEffects;
  CHECK(EditedError(textures, [](Bytes& b) { Put8(b, 30, 3); }) ==
        "texture_effects record 1: kind 3 stops the walk (the kinds are 0, "
        "1, 2 and 6)");
  CHECK(EditedError(textures, [](Bytes& b) { Put8(b, 5, 2); }) ==
        "texture_effects record 0: starts-inactive byte 2 is not 0 or 1");
  CHECK(EditedError(textures, [](Bytes& b) { Put8(b, 103, 4); }) ==
        "texture_effects record 4: swing axis 4 is not 1 (y), 2 (x) or 3 (z)");
  CHECK(EditedError(textures, [](Bytes& b) { b.pop_back(); }) ==
        "texture_effects record 4: its 36-byte kind 6 record passes the "
        "section end");
  CHECK(EditedError(textures, [](Bytes& b) { b.resize(138); }) ==
        "texture_effects record 5: its kind byte passes the section end");
  CHECK(EditedError(textures, [](Bytes& b) { Put32(b, 0, -4); }) ==
        "texture_effects record 0: polygon offset -4 is negative");
}

TEST_CASE("Room effects refuse texture effect targets off the geometry",
          "[content-tables][mpd][room-fx]") {
  const RoomGeometryLayout layout = SampleLayout();
  const std::size_t triangle = Required(content::RoomPolygonOffset(
      layout, {.group = 0, .kind = RoomPolygonKind::kTriangle, .index = 1}));
  CHECK(EditedError(MpdRoomSection::kTextureEffects,
                    [&](Bytes& b) { Put32(b, 0, triangle + 1); }) ==
        "texture_effects record 0: " +
            ErrorOf(content::RoomPolygonAt(layout, triangle + 1)));
  CHECK(EditedError(MpdRoomSection::kTextureEffects,
                    [](Bytes& b) { Put32(b, 96, 0x45); }) ==
        "texture_effects record 4: " +
            ErrorOf(content::RoomGeometryGroupAt(layout, 0x45)));
  MpdFile file = Encoded(SampleEffects());
  Put8(SectionOf(file, MpdRoomSection::kGeometry), triangle + kPolygonTypeAt,
       0);
  CHECK(DecodeError(file) ==
        std::format("texture_effects record 0: the polygon at {:#x} has type "
                    "byte 0x00, which the effects read as a quad",
                    triangle));
}

TEST_CASE("Room effects refuse more texture effects than the slots",
          "[content-tables][mpd][room-fx]") {
  RoomEffects effects;
  effects.texture_effects.resize(64, Images(false));
  MpdFile file = Encoded(effects);
  Bytes& section = SectionOf(file, MpdRoomSection::kTextureEffects);
  const Bytes record(section.begin(), section.begin() + 20);
  section.insert(section.end(), record.begin(), record.end());
  CHECK(DecodeError(file) ==
        "texture_effects record 64: past the 64 texture effect slots");
}

TEST_CASE("Room effects refuse malformed effect script headers",
          "[content-tables][mpd][room-fx]") {
  const auto scripts = MpdRoomSection::kEffectScripts;
  CHECK(EditedError(scripts, [](Bytes& b) { Put8(b, 1, 1); }) ==
        "effect_scripts script 0: header bytes 1 and 3 are not 0");
  CHECK(EditedError(scripts, [](Bytes& b) { Put8(b, 2, 2); }) ==
        "effect_scripts script 0: starts-active byte 2 is not 0 or 1");
  CHECK(EditedError(scripts, [](Bytes& b) { Put8(b, 5, -2); }) ==
        "effect_scripts script 0: object 1 has group id -2");
  CHECK(EditedError(scripts, [](Bytes& b) { Put8(b, 6, 1); }) ==
        "effect_scripts script 0: its group id padding is not 0");
  CHECK(EditedError(scripts, [](Bytes& b) { b.resize(102); }) ==
        "effect_scripts script 0 command 8: passes the section end");
  CHECK(EditedError(scripts, [](Bytes& b) { b.resize(106); }) ==
        "effect_scripts script 1: its header passes the section end");
}

TEST_CASE("Room effects refuse malformed effect script commands",
          "[content-tables][mpd][room-fx]") {
  const auto scripts = MpdRoomSection::kEffectScripts;
  CHECK(EditedError(scripts, [](Bytes& b) { Put16(b, 28, 12); }) ==
        "effect_scripts script 0 command 1: opcode 5 has size 12, not 8");
  CHECK(EditedError(scripts, [](Bytes& b) { Put16(b, 30, 13); }) ==
        "effect_scripts script 0 command 1: opcode 13 is not 0 to 12 (it "
        "ends the script)");
  CHECK(EditedError(scripts, [](Bytes& b) { Put16(b, 102, 1); }) ==
        "effect_scripts script 0 command 8: the terminator's opcode is 1, "
        "not 0");
  CHECK(EditedError(scripts, [](Bytes& b) { Put16(b, 96, 0); }) ==
        "effect_scripts script 0 command 7: a jump of 0 bytes");
  CHECK(EditedError(scripts, [](Bytes& b) { Put16(b, 96, -66); }) ==
        "effect_scripts script 0 command 7: the jump of -66 bytes lands on "
        "no command of its script");
  CHECK(EditedError(scripts, [](Bytes& b) { Put16(b, 96, 8); }) ==
        "effect_scripts script 0 command 7: the jump of 8 bytes lands on no "
        "command of its script");
}

TEST_CASE("Room effects refuse unknown effect script operands",
          "[content-tables][mpd][room-fx]") {
  const auto scripts = MpdRoomSection::kEffectScripts;
  CHECK(EditedError(scripts, [](Bytes& b) { Put16(b, 34, 3); }) ==
        "effect_scripts script 0 command 1: motion 3 is not 0 (none), 1 "
        "(gravity) or 2 (damped)");
  CHECK(EditedError(scripts, [](Bytes& b) { Put16(b, 40, 2); }) ==
        "effect_scripts script 0 command 2: sound mode 2 is not 0 (centred) "
        "or 1 (silent)");
  CHECK(EditedError(scripts, [](Bytes& b) { Put16(b, 140, 1); }) ==
        "effect_scripts script 1 command 3: stop-sound's unread halfword is "
        "0x0001, not 0");
  CHECK(EditedError(scripts, [](Bytes& b) { Put16(b, 126, 1); }) ==
        "effect_scripts script 1 command 0: radial-velocity's tail is "
        "0x0001, not 0");
  CHECK(EditedError(scripts, [](Bytes& b) { Put32(b, 84, -1); }) ==
        "effect_scripts script 0 command 5: group -1 is negative");
  CHECK(EditedError(scripts, [](Bytes& b) { Put32(b, 76, 100); }) ==
        "effect_scripts script 0 command 4: effect slot 100 is not a slot "
        "from 0 to 99");
  CHECK(EditedError(scripts, [](Bytes& b) { Put32(b, 156, 36); }) ==
        "effect_scripts script 1 command 5: script 36 is not a script from 0 "
        "to 35");
}

TEST_CASE("Room effects refuse references out of the room",
          "[content-tables][mpd][room-fx]") {
  const auto scripts = MpdRoomSection::kEffectScripts;
  CHECK(EditedError(scripts, [](Bytes& b) { Put32(b, 76, 9); }) ==
        "effect_scripts script 0 command 4: starts texture effect 9 of 5");
  CHECK(EditedError(scripts, [](Bytes& b) { Put32(b, 76, 66); }) ==
        "effect_scripts script 0 command 4: starts script 2 of 2");
  CHECK(EditedError(scripts, [](Bytes& b) { Put32(b, 84, 2); }) ==
        "effect_scripts script 0 command 5: geometry group 2 is past the 2 "
        "groups");
  CHECK(EditedError(scripts, [](Bytes& b) { Put8(b, 4, 5); }) ==
        "effect_scripts script 0 object 0: geometry group 5 is past the 2 "
        "groups");
}

TEST_CASE("Room effect validation checks records against the room",
          "[content-tables][mpd][room-fx]") {
  RoomEffects effects = SampleEffects();
  auto& frames =
      std::get<content::RoomTextureFrames>(effects.texture_effects[0].effect);
  frames.corners.emplace_back();
  CHECK(ValidateError(effects) ==
        "texture_effects record 0: a triangle takes 3 corners, not 4");
  frames.corners.pop_back();
  frames.columns = 0;
  CHECK(ValidateError(effects) ==
        "texture_effects record 0: frames with no "
        "columns");
  frames.columns = 2;
  frames.polygon.index = 2;
  CHECK(ValidateError(effects) ==
        "texture_effects record 0: " + ErrorOf(content::RoomPolygonOffset(
                                           SampleLayout(), frames.polygon)));
  frames.polygon.index = 1;
  std::get<content::RoomTextureImages>(effects.texture_effects[1].effect)
      .band_step = 4;
  CHECK(ValidateError(effects) ==
        "texture_effects record 1: images with both cells and a band step");
}

TEST_CASE("Room effect validation checks jumps and script stops",
          "[content-tables][mpd][room-fx]") {
  RoomEffects effects = SampleEffects();
  auto& jump =
      std::get<content::RoomScriptJump>(effects.effect_scripts[0].commands[7]);
  jump.command = 7;
  CHECK(ValidateError(effects) ==
        "effect_scripts script 0 command 7: jumps to itself");
  jump.command = 9;
  CHECK(ValidateError(effects) ==
        "effect_scripts script 0 command 7: jumps to command 9 of 8");
  jump.command = 1;
  std::get<content::RoomScriptStopScript>(effects.effect_scripts[1].commands[5])
      .script = 2;
  CHECK(ValidateError(effects) ==
        "effect_scripts script 1 command 5: stops script 2 of 2");
}

TEST_CASE("Room effects refuse what the legacy sections cannot hold",
          "[content-tables][mpd][room-fx]") {
  RoomEffects effects = SampleEffects();
  auto& motion = std::get<content::RoomScriptAdvanceMotion>(
      effects.effect_scripts[0].commands[1]);
  motion.duration = 0x8000;
  CHECK(EncodeError(effects) ==
        "effect_scripts script 0 command 1: a duration of 32768 ticks is "
        "0x8000 or passes a halfword");
  motion.duration = std::nullopt;
  std::get<content::RoomScriptPlaySound>(effects.effect_scripts[0].commands[2])
      .sound = 70'000;
  CHECK(EncodeError(effects) ==
        "effect_scripts script 0 command 2: sound 70000 passes a halfword");
  effects = SampleEffects();
  effects.effect_scripts[1].objects.resize(256);
  CHECK(EncodeError(effects) ==
        "effect_scripts script 1 header: 256 objects pass the 255 a script "
        "holds");
  effects = SampleEffects();
  effects.effect_scripts.resize(37);
  CHECK(EncodeError(effects) ==
        "effect_scripts: 37 scripts pass the 36 script slots");
}

TEST_CASE("Room effects refuse an import that does not fit the records",
          "[content-tables][mpd][room-fx]") {
  RoomEffectsImport import = SampleImport();
  import.texture_effects[2].hidden_corner = content::RoomEffectUv{1, 1};
  CHECK(EncodeError(SampleEffects(), &import) ==
        "texture_effects: the import gives texture effect 3 a hidden corner "
        "it does not have");
  import = SampleImport();
  import.texture_effects[0].slot = 9;
  CHECK(EncodeError(SampleEffects(), &import) ==
        "texture_effects: the import names texture effect 9 of 5");
  import = SampleImport();
  import.script_commands[0].command = 0;
  CHECK(EncodeError(SampleEffects(), &import) ==
        "effect_scripts: the import's rotation halves name script 0 command "
        "0, which is not a set-transform");
  import = SampleImport();
  import.lighting_corner_tags[0].triangle = 3;
  CHECK(EncodeError(SampleEffects(), &import) ==
        "lighting: the import's corner tags name triangle 3 of 1");
}

TEST_CASE("Room effects JSON refuses unknown kinds and shapes",
          "[content-tables][mpd][room-fx]") {
  using content::JsonDocument;
  CHECK(JsonError([](JsonDocument& j) { j["extra"] = 1; }) ==
        "effects has an unknown member 'extra'");
  CHECK(JsonError([](JsonDocument& j) {
          j["texture_effects"][0]["kind"] = "spin";
        }) ==
        "effects.texture_effects[0].kind 'spin' is not one of "
        "'frames', 'images', 'scroll', 'swing'");
  CHECK(JsonError([](JsonDocument& j) {
          j["texture_effects"][0]["polygon"]["quad"] = 0;
        }) ==
        "effects.texture_effects[0].polygon must have exactly one of "
        "'triangle' and 'quad'");
  CHECK(JsonError([](JsonDocument& j) {
          j["texture_effects"][1]["band_step"] = 2;
        }) ==
        "effects.texture_effects[1] must have exactly one of 'cells' "
        "and 'band_step'");
  CHECK(JsonError([](JsonDocument& j) {
          j["texture_effects"][3]["step"][0] = 200;
        }) ==
        "effects.texture_effects[3].step[0] must be a whole number "
        "from -128 to 127");
  CHECK(JsonError(
            [](JsonDocument& j) { j["texture_effects"][4]["axis"] = "w"; }) ==
        "effects.texture_effects[4].axis 'w' is not one of 'y', 'x', "
        "'z'");
  CHECK(JsonError([](JsonDocument& j) {
          j["lighting"]["floor"][0]["corners"].erase(0);
        }) ==
        "effects.lighting.floor[0] must have three corners and three "
        "colors");
}

TEST_CASE("Room effects JSON refuses malformed scripts",
          "[content-tables][mpd][room-fx]") {
  using content::JsonDocument;
  CHECK(JsonError([](JsonDocument& j) {
          j["effect_scripts"][0]["commands"][7]["to"] = "c9";
        }) == "effects.effect_scripts[0].commands[7].to names no label 'c9'");
  CHECK(JsonError([](JsonDocument& j) {
          j["effect_scripts"][0]["commands"][7]["to"] = "";
        }) == "effects.effect_scripts[0].commands[7].to names no label ''");
  CHECK(JsonError([](JsonDocument& j) {
          j["effect_scripts"][0]["commands"][2]["label"] = "c1";
        }) ==
        "effects.effect_scripts[0].commands[2].label 'c1' is empty, "
        "'end' or another command's label");
  CHECK(JsonError([](JsonDocument& j) {
          j["effect_scripts"][0]["commands"][1]["group"] = 1;
        }) ==
        "effects.effect_scripts[0].commands[1] has an unknown member "
        "'group'");
  CHECK(JsonError([](JsonDocument& j) {
          j["effect_scripts"][0]["commands"][1]["duration"] = "forever";
        }) ==
        "effects.effect_scripts[0].commands[1].duration must be a "
        "whole number from 0 to 4294967295 or 'until-still'");
  CHECK(JsonError([](JsonDocument& j) {
          j["effect_scripts"][0]["objects"][1] = -1;
        }) ==
        "effects.effect_scripts[0].objects[1] must be a whole number "
        "from 0 to 4294967295 or null");
  CHECK(JsonError([](JsonDocument& j) {
          j["effect_scripts"][0]["commands"][4]["texture_effect"] = 9;
        }) ==
        "effects: effect_scripts script 0 command 4: starts texture "
        "effect 9 of 5");
}

TEST_CASE("Room effect import JSON refuses malformed parts",
          "[content-tables][mpd][room-fx]") {
  using content::JsonDocument;
  CHECK(ImportJsonError([](JsonDocument& j) {
          j["texture_effects"][2]["padding"].erase(0);
        }) ==
        "import.texture_effects[2].padding must be an array of 4 whole "
        "numbers");
  CHECK(ImportJsonError([](JsonDocument& j) {
          j["texture_effects"][0]["x"] = 1;
        }) == "import.texture_effects[0] has an unknown member 'x'");
  CHECK(ImportJsonError([](JsonDocument& j) {
          j["lighting_corner_tags"][0]["layer"] = "wall";
        }) ==
        "import.lighting_corner_tags[0].layer 'wall' is not one of "
        "'floor', 'ceiling'");
  CHECK(ImportJsonError([](JsonDocument& j) {
          j["script_commands"][0]["rotation_high"][0] = 70'000;
        }) ==
        "import.script_commands[0].rotation_high[0] must be a whole "
        "number from 0 to 65535");
}

// ------------------------------------------------------------------- corpus

// Measured on the configured disc (spec-geometry §3-§5, #198).
constexpr std::size_t kExtractedRooms = 512;
constexpr std::size_t kExtractedLit = 412;
constexpr std::size_t kExtractedFloorTriangles = 10'990;
constexpr std::size_t kExtractedCeilingTriangles = 0;
constexpr std::size_t kExtractedFallbackCode30 = 314;
constexpr std::size_t kExtractedFallbackCode00 = 97;
constexpr std::size_t kExtractedFallbackCode32 = 1;
constexpr std::size_t kExtractedTextureSections = 400;
constexpr std::size_t kExtractedImageCells = 517;
constexpr std::size_t kExtractedImageBands = 27;
constexpr std::size_t kExtractedScrollTriangles = 966;
constexpr std::size_t kExtractedScrollQuads = 624;
constexpr std::size_t kExtractedSwings = 720;
constexpr std::size_t kExtractedHiddenCorners = 26;
constexpr std::size_t kExtractedSwingAngles = 256;
constexpr std::size_t kExtractedSwingVelocities = 241;
constexpr std::size_t kExtractedScriptSections = 131;
constexpr std::size_t kExtractedScripts = 367;
constexpr std::size_t kExtractedObjects = 554;
constexpr std::size_t kExtractedEmptyObjects = 188;
constexpr std::array<std::size_t, 13> kExtractedOpcodes{
    14, 319, 305, 22, 68, 409, 77, 1, 138, 60, 178, 39, 0,
};
constexpr std::size_t kExtractedUntilStill = 8;

struct DecodedRoom {
  const VS::test_support::ExtractedRoom* room = nullptr;
  content::RoomEffectsDecoded decoded;
  RoomGeometryLayout layout;
};

// Every extracted room's effects; empty without extracted data.
const std::vector<DecodedRoom>& DecodedRooms() {
  static const std::vector<DecodedRoom> rooms = [] {
    std::vector<DecodedRoom> decoded;
    for (const auto& room : ExtractedRooms()) {
      CAPTURE(room.name);
      decoded.push_back(
          {.room = &room,
           .decoded = Required(content::DecodeRoomEffects(room.file)),
           .layout = Required(content::MeasureRoomGeometry(
               content::MpdSection(room.file, MpdRoomSection::kGeometry)))});
    }
    return decoded;
  }();
  return rooms;
}

// `file` with this family's sections emptied.
MpdFile WithoutEffects(MpdFile file) {
  if (file.room) {
    for (const auto section :
         {MpdRoomSection::kLighting, MpdRoomSection::kTextureEffects,
          MpdRoomSection::kEffectScripts}) {
      file.room->at(static_cast<std::size_t>(section)).clear();
    }
  }
  return file;
}

TEST_CASE("Room effects rebuild every extracted room byte for byte",
          "[content-tables][mpd][room-fx][extract]") {
  const auto& rooms = DecodedRooms();
  if (rooms.empty()) SKIP("Extracted Native/data is unavailable");
  CHECK(rooms.size() == kExtractedRooms);
  for (const DecodedRoom& room : rooms) {
    CAPTURE(room.room->name);
    MpdFile rebuilt = WithoutEffects(room.room->file);
    const auto encoded = content::EncodeRoomEffects(
        room.decoded.records, &room.decoded.import, room.layout, rebuilt);
    INFO(ErrorOf(encoded));
    REQUIRE(encoded.has_value());
    CHECK(rebuilt == room.room->file);
    MpdFile canonical = WithoutEffects(room.room->file);
    REQUIRE(content::EncodeRoomEffects(room.decoded.records, nullptr,
                                       room.layout, canonical)
                .has_value());
    CHECK(Required(content::DecodeRoomEffects(canonical)).records ==
          room.decoded.records);
  }
}

TEST_CASE("Room effects read every extracted room back from JSON",
          "[content-tables][mpd][room-fx][extract]") {
  const auto& rooms = DecodedRooms();
  if (rooms.empty()) SKIP("Extracted Native/data is unavailable");
  for (const DecodedRoom& room : rooms) {
    CAPTURE(room.room->name);
    const auto json = Reparsed(Required(
        content::RoomEffectsJson(room.decoded.records, NoReferences())));
    CHECK(Required(content::RoomEffectsOf(json, NoReferences(), "effects")) ==
          room.decoded.records);
    const auto import =
        Reparsed(content::RoomEffectsImportJson(room.decoded.import));
    CHECK(Required(content::RoomEffectsImportOf(import, "import")) ==
          room.decoded.import);
  }
}

struct LightingCounts {
  std::size_t lit = 0;
  std::size_t floor = 0;
  std::size_t ceiling = 0;
  std::array<std::size_t, 256> codes{};
};

TEST_CASE("Room effects count the extracted lighting",
          "[content-tables][mpd][room-fx][extract]") {
  const auto& rooms = DecodedRooms();
  if (rooms.empty()) SKIP("Extracted Native/data is unavailable");
  LightingCounts counts;
  for (const DecodedRoom& room : rooms) {
    const auto& lighting = room.decoded.records.lighting;
    if (!lighting) continue;
    ++counts.lit;
    counts.floor += lighting->floor.size();
    counts.ceiling += lighting->ceiling.size();
    ++counts.codes.at(lighting->fallback.code);
  }
  CHECK(counts.lit == kExtractedLit);
  CHECK(counts.floor == kExtractedFloorTriangles);
  CHECK(counts.ceiling == kExtractedCeilingTriangles);
  CHECK(counts.codes[0x30] == kExtractedFallbackCode30);
  CHECK(counts.codes[0x00] == kExtractedFallbackCode00);
  CHECK(counts.codes[0x32] == kExtractedFallbackCode32);
}

struct TextureCounts {
  std::size_t sections = 0;
  std::size_t frames = 0;
  std::size_t cells = 0;
  std::size_t bands = 0;
  std::size_t scroll_triangles = 0;
  std::size_t scroll_quads = 0;
  std::size_t swings = 0;
  std::size_t hidden = 0;
  std::size_t angles = 0;
  std::size_t velocities = 0;
};

void CountTextures(const content::RoomEffectsDecoded& decoded,
                   TextureCounts& counts) {
  counts.sections += decoded.records.texture_effects.empty() ? 0 : 1;
  for (const auto& effect : decoded.records.texture_effects) {
    if (const auto* scroll =
            std::get_if<content::RoomTextureScroll>(&effect.effect)) {
      ++(scroll->polygon.kind == RoomPolygonKind::kTriangle
             ? counts.scroll_triangles
             : counts.scroll_quads);
    } else if (const auto* images =
                   std::get_if<content::RoomTextureImages>(&effect.effect)) {
      ++(images->cells ? counts.cells : counts.bands);
    } else if (std::holds_alternative<content::RoomSwing>(effect.effect)) {
      ++counts.swings;
    } else {
      ++counts.frames;
    }
  }
  for (const auto& part : decoded.import.texture_effects) {
    counts.hidden += part.hidden_corner ? 1 : 0;
    counts.angles += part.swing_angle ? 1 : 0;
    counts.velocities += part.swing_velocity ? 1 : 0;
  }
}

TEST_CASE("Room effects count the extracted texture effects",
          "[content-tables][mpd][room-fx][extract]") {
  const auto& rooms = DecodedRooms();
  if (rooms.empty()) SKIP("Extracted Native/data is unavailable");
  TextureCounts counts;
  for (const DecodedRoom& room : rooms) {
    CountTextures(room.decoded, counts);
  }
  CHECK(counts.sections == kExtractedTextureSections);
  CHECK(counts.frames == 0);  // kind 0 never occurs on the disc
  CHECK(counts.cells == kExtractedImageCells);
  CHECK(counts.bands == kExtractedImageBands);
  CHECK(counts.scroll_triangles == kExtractedScrollTriangles);
  CHECK(counts.scroll_quads == kExtractedScrollQuads);
  CHECK(counts.swings == kExtractedSwings);
  CHECK(counts.hidden == kExtractedHiddenCorners);
  CHECK(counts.angles == kExtractedSwingAngles);
  CHECK(counts.velocities == kExtractedSwingVelocities);
}

struct ScriptCounts {
  std::size_t sections = 0;
  std::size_t scripts = 0;
  std::size_t objects = 0;
  std::size_t empty_objects = 0;
  std::array<std::size_t, 13> opcodes{};
  std::size_t until_still = 0;
};

TEST_CASE("Room effects count the extracted effect scripts",
          "[content-tables][mpd][room-fx][extract]") {
  const auto& rooms = DecodedRooms();
  if (rooms.empty()) SKIP("Extracted Native/data is unavailable");
  ScriptCounts counts;
  for (const DecodedRoom& room : rooms) {
    const auto& scripts = room.decoded.records.effect_scripts;
    counts.sections += scripts.empty() ? 0 : 1;
    counts.scripts += scripts.size();
    for (const auto& script : scripts) {
      counts.objects += script.objects.size();
      counts.empty_objects += static_cast<std::size_t>(std::ranges::count_if(
          script.objects,
          [](const auto& object) { return !object.has_value(); }));
      for (const auto& command : script.commands) {
        ++counts.opcodes.at(command.index());
        const auto* motion =
            std::get_if<content::RoomScriptAdvanceMotion>(&command);
        counts.until_still += motion != nullptr && !motion->duration ? 1 : 0;
      }
    }
    CHECK(room.decoded.import.script_commands.empty());
  }
  CHECK(counts.sections == kExtractedScriptSections);
  CHECK(counts.scripts == kExtractedScripts);
  CHECK(counts.objects == kExtractedObjects);
  CHECK(counts.empty_objects == kExtractedEmptyObjects);
  CHECK(counts.opcodes == kExtractedOpcodes);
  CHECK(counts.until_still == kExtractedUntilStill);
}

// ------------------------------------------- cross-check with the section

// The section's records hold the layer's corners and colours, and the bounds
// the original tested before interpolating are the corners' bounding box,
// which the typed sampler (Field/RoomLighting.cpp) derives.
std::size_t LightLayerMismatches(
    std::span<const std::byte> section, std::size_t first,
    const std::vector<content::RoomLightingTriangle>& layer) {
  constexpr std::size_t kHeaderBytes = 12;
  constexpr std::size_t kRecordBytes = 32;
  constexpr std::size_t kCornersAt = 8;
  constexpr std::size_t kColorsAt = 20;
  constexpr std::size_t kStride = 4;
  constexpr std::size_t kHalf = 2;
  std::size_t mismatches = 0;
  for (std::size_t index = 0; index < layer.size(); ++index) {
    const std::size_t at = kHeaderBytes + ((first + index) * kRecordBytes);
    const content::RoomLightingTriangle& triangle = layer[index];
    content::RoomLightingPoint low = triangle.corners.front();
    content::RoomLightingPoint high = low;
    bool same = true;
    for (std::size_t corner = 0; corner < content::kRoomLightingCorners;
         ++corner) {
      const content::RoomLightingPoint point = triangle.corners.at(corner);
      const content::RoomLightingRgb rgb = triangle.colors.at(corner);
      const std::size_t corner_at = at + kCornersAt + (corner * kStride);
      const std::size_t color_at = at + kColorsAt + (corner * kStride);
      same = same && content::mpd::S16(section, corner_at) == point.x &&
             content::mpd::S16(section, corner_at + kHalf) == point.z &&
             content::mpd::U8(section, color_at) == rgb.red &&
             content::mpd::U8(section, color_at + 1) == rgb.green &&
             content::mpd::U8(section, color_at + 2) == rgb.blue;
      low = {std::min(low.x, point.x), std::min(low.z, point.z)};
      high = {std::max(high.x, point.x), std::max(high.z, point.z)};
    }
    same = same && content::mpd::S16(section, at) == low.x &&
           content::mpd::S16(section, at + kHalf) == low.z &&
           content::mpd::S16(section, at + (2 * kHalf)) == high.x &&
           content::mpd::S16(section, at + (3 * kHalf)) == high.z;
    mismatches += same ? 0 : 1;
  }
  return mismatches;
}

TEST_CASE("Room lighting records hold the section's triangles",
          "[content-tables][mpd][room-fx][extract]") {
  const auto& rooms = DecodedRooms();
  if (rooms.empty()) SKIP("Extracted Native/data is unavailable");
  for (const DecodedRoom& room : rooms) {
    CAPTURE(room.room->name);
    const auto& lighting = room.decoded.records.lighting;
    const auto section =
        content::MpdSection(room.room->file, MpdRoomSection::kLighting);
    REQUIRE(lighting.has_value() == !section.empty());
    if (!lighting) continue;
    CHECK(LightLayerMismatches(section, 0, lighting->floor) == 0);
    CHECK(LightLayerMismatches(section, lighting->floor.size(),
                               lighting->ceiling) == 0);
    CHECK(content::mpd::U8(section, 0) == lighting->fallback.rgb.red);
    CHECK(content::mpd::U8(section, 1) == lighting->fallback.rgb.green);
    CHECK(content::mpd::U8(section, 2) == lighting->fallback.rgb.blue);
    CHECK(content::mpd::U8(section, 3) == lighting->fallback.code);
  }
}

const content::RoomTextureEffectImport* ImportOf(
    const content::RoomEffectsDecoded& decoded, std::size_t slot) {
  for (const auto& part : decoded.import.texture_effects) {
    if (part.slot == slot) return &part;
  }
  return nullptr;
}

void CheckCorners(const std::vector<content::RoomEffectUv>& corners,
                  const std::array<std::uint8_t, 4>& u,
                  const std::array<std::uint8_t, 4>& v) {
  for (std::size_t corner = 0; corner < corners.size(); ++corner) {
    CHECK(corners[corner].u == u.at(corner));
    CHECK(corners[corner].v == v.at(corner));
  }
}

void CheckFrames(std::span<const std::byte> record,
                 const content::RoomTextureFrames& frames,
                 const RoomGeometryLayout& layout) {
  const VS::Field::TextureFrameEffect game = fx::DecodeTextureFrameEffect(
      record.first<fx::kTextureFrameEffectBytes>());
  CHECK(static_cast<std::size_t>(game.geometry_offset) ==
        Required(content::RoomPolygonOffset(layout, frames.polygon)));
  CHECK(game.base_u == frames.base.u);
  CHECK(game.base_v == frames.base.v);
  CHECK(game.frame_count == frames.frames);
  CHECK(game.columns == frames.columns);
  CHECK(game.frame_width == frames.frame_size.u);
  CHECK(game.frame_height == frames.frame_size.v);
  CHECK(game.delay == frames.delay);
  CHECK(game.tick == frames.tick);
  CHECK(game.frame == frames.frame);
  CheckCorners(frames.corners, game.u, game.v);
}

void CheckScroll(std::span<const std::byte> record,
                 const content::RoomTextureScroll& scroll,
                 const RoomGeometryLayout& layout) {
  const VS::Field::TextureScrollEffect game = fx::DecodeTextureScrollEffect(
      record.first<fx::kTextureScrollEffectBytes>());
  CHECK(static_cast<std::size_t>(game.geometry_offset) ==
        Required(content::RoomPolygonOffset(layout, scroll.polygon)));
  CHECK(game.base_u == scroll.base.u);
  CHECK(game.base_v == scroll.base.v);
  CHECK(game.width == scroll.extent.u);
  CHECK(game.height == scroll.extent.v);
  CHECK(game.current_u == scroll.position.u);
  CHECK(game.current_v == scroll.position.v);
  CHECK(game.window_width == scroll.window.u);
  CHECK(game.window_height == scroll.window.v);
  CHECK(game.step_u == scroll.step_u);
  CHECK(game.step_v == scroll.step_v);
  CHECK(game.delay == scroll.delay);
  CHECK(game.tick == scroll.tick);
  CheckCorners(scroll.corners, game.u, game.v);
}

void CheckImages(std::span<const std::byte> record,
                 const content::RoomTextureImages& images,
                 const content::RoomTextureEffectImport* part) {
  const VS::Field::TextureImageEffect game = fx::DecodeTextureImageEffect(
      record.first<fx::kTextureImageEffectBytes>());
  const content::RoomImageCells cells = images.cells.value_or(
      part != nullptr ? part->band_cells.value_or(content::RoomImageCells{})
                      : content::RoomImageCells{});
  CHECK(game.frame_count == cells.frames);
  CHECK(game.columns == cells.columns);
  CHECK(game.scroll_step == images.band_step);
  CHECK(game.tick == images.tick);
  CHECK(game.frame == images.frame);
  CHECK(game.delay == images.delay);
  CHECK(game.rect.x == images.sheet.x);
  CHECK(game.rect.y == images.sheet.y);
  CHECK(game.rect.w == images.sheet.w);
  CHECK(game.rect.h == images.sheet.h);
}

void CheckSwing(std::span<const std::byte> record,
                const content::RoomSwing& swing,
                const content::RoomTextureEffectImport* part) {
  const VS::Field::SwingEffect game =
      fx::DecodeSwingEffect(record.first<fx::kSwingEffectBytes>());
  CHECK(static_cast<std::size_t>(game.geometry_offset) ==
        content::RoomGeometryGroupOffset(swing.group));
  CHECK(game.axis == std::to_underlying(swing.axis));
  CHECK(game.start_angle == swing.start_angle);
  CHECK(game.rest_angle == swing.rest_angle);
  CHECK(game.initial_velocity == swing.initial_velocity);
  CHECK(game.acceleration == swing.acceleration);
  CHECK(game.damping_shift == swing.damping_shift);
  const content::RoomTextureEffectImport none;
  const auto& extra = part != nullptr ? *part : none;
  CHECK(game.needs_reset == extra.needs_reset.value_or(0));
  CHECK(game.angle == extra.swing_angle.value_or(swing.start_angle));
  CHECK(game.angular_velocity ==
        extra.swing_velocity.value_or(swing.initial_velocity));
}

TEST_CASE("Room effects read texture effects as the field does",
          "[content-tables][mpd][room-fx][extract]") {
  const auto& rooms = DecodedRooms();
  if (rooms.empty()) SKIP("Extracted Native/data is unavailable");
  for (const DecodedRoom& room : rooms) {
    CAPTURE(room.room->name);
    const auto section =
        content::MpdSection(room.room->file, MpdRoomSection::kTextureEffects);
    std::size_t at = 0;
    const auto& effects = room.decoded.records.texture_effects;
    for (std::size_t slot = 0; slot < effects.size(); ++slot) {
      CAPTURE(slot);
      const std::uint8_t kind = content::mpd::U8(section, at + 6);
      const auto record = section.subspan(at);
      const auto* part = ImportOf(room.decoded, slot);
      const auto& effect = effects[slot].effect;
      CHECK(content::mpd::U8(section, at + 5) ==
            (effects[slot].starts_active ? 0 : 1));
      if (const auto* scroll =
              std::get_if<content::RoomTextureScroll>(&effect)) {
        CheckScroll(record, *scroll, room.layout);
      } else if (const auto* images =
                     std::get_if<content::RoomTextureImages>(&effect)) {
        CheckImages(record, *images, part);
      } else if (const auto* swing = std::get_if<content::RoomSwing>(&effect)) {
        CheckSwing(record, *swing, part);
      } else {
        CheckFrames(record, std::get<content::RoomTextureFrames>(effect),
                    room.layout);
      }
      at += fx::kTextureEffectStrides.at(kind);
    }
    CHECK(at == section.size());
  }
}

// The operand words the Game's command decoder reads, as this family
// records them.
std::vector<std::int32_t> Operands(const content::RoomScriptCommand& command) {
  return std::visit(
      [](const auto& value) -> std::vector<std::int32_t> {
        using T = std::decay_t<decltype(value)>;
        using Motion = content::RoomScriptAdvanceMotion;
        using Transform = content::RoomScriptSetTransform;
        using Start = content::RoomScriptStartEffect;
        constexpr bool kGroup =
            std::is_same_v<T, content::RoomScriptShowGroup> ||
            std::is_same_v<T, content::RoomScriptHideGroup>;
        if constexpr (std::is_same_v<T, content::RoomScriptRadialVelocity>) {
          return {value.centre[0], value.centre[1], value.centre[2],
                  value.speed, value.damping};
        } else if constexpr (std::is_same_v<T, content::RoomScriptVelocity>) {
          return {value.velocity[0], value.velocity[1], value.velocity[2],
                  value.damping,     value.spin[0],     value.spin[1],
                  value.spin[2],     value.spin_damping};
        } else if constexpr (kGroup) {
          return {static_cast<std::int32_t>(value.group)};
        } else if constexpr (std::is_same_v<T, Motion>) {
          return {static_cast<std::int32_t>(value.duration.value_or(0x8000)),
                  std::to_underlying(value.motion)};
        } else if constexpr (std::is_same_v<T, content::RoomScriptPlaySound>) {
          return {std::to_underlying(value.mode),
                  static_cast<std::int32_t>(value.sound)};
        } else if constexpr (std::is_same_v<T, content::RoomScriptStopSound>) {
          return {0, static_cast<std::int32_t>(value.sound)};
        } else if constexpr (std::is_same_v<T, Transform>) {
          return {value.position[0], value.position[1], value.position[2],
                  value.rotation[0], value.rotation[1], value.rotation[2]};
        } else if constexpr (std::is_same_v<T, Start>) {
          return {static_cast<std::int32_t>(
              value.effect.index +
              (value.effect.kind == content::RoomEffectSlotKind::kScript ? 64
                                                                         : 0))};
        } else if constexpr (std::is_same_v<T, content::RoomScriptStopScript>) {
          return {static_cast<std::int32_t>(value.script)};
        } else {
          return {};
        }
      },
      command);
}

// The same operands read through the Game's decoded command.
std::vector<std::int32_t> GameOperands(
    const VS::Field::RoomEffectCommand& command) {
  using Op = VS::Field::RoomEffectOpcode;
  switch (command.opcode) {
    case Op::kRadialVelocity:
      return {command.SignedHalf(4), command.SignedHalf(6),
              command.SignedHalf(8), command.Half(0xA), command.Half(0xC)};
    case Op::kVelocity:
      return {command.SignedHalf(4),    command.SignedHalf(6),
              command.SignedHalf(8),    command.SignedHalf(0xA),
              command.SignedHalf(0xC),  command.SignedHalf(0xE),
              command.SignedHalf(0x10), command.SignedHalf(0x12)};
    case Op::kShowGroup:
    case Op::kHideGroup:
    case Op::kStartEffect:
    case Op::kStopScript:
      return {command.Word(4)};
    case Op::kAdvanceMotion:
    case Op::kPlaySound:
    case Op::kStopSound:
      return {command.Half(4), command.Half(6)};
    case Op::kSetTransform:
      return {command.Word(4),          command.Word(8),
              command.Word(0xC),        command.SignedHalf(0x10),
              command.SignedHalf(0x14), command.SignedHalf(0x18)};
    default:
      return {};
  }
}

void CheckScripts(std::span<const std::byte> section,
                  const std::vector<content::RoomEffectScript>& scripts) {
  std::size_t cursor = 0;
  for (const auto& script : scripts) {
    cursor += fx::ScriptPreambleBytes(content::mpd::U8(section, cursor));
    for (const auto& command : script.commands) {
      const fx::DecodedCommand game = fx::DecodeCommand(section, cursor);
      REQUIRE(game.status == fx::CommandStatus::kDecoded);
      CHECK(static_cast<std::size_t>(game.command.opcode) == command.index());
      CHECK(GameOperands(game.command) == Operands(command));
      const bool jump =
          std::holds_alternative<content::RoomScriptJump>(command);
      cursor += jump ? 4 : static_cast<std::size_t>(game.command.size);
    }
    CHECK(fx::DecodeCommand(section, cursor).status == fx::CommandStatus::kEnd);
    cursor += 4;
  }
  CHECK(cursor == section.size());
}

TEST_CASE("Room effects read effect scripts as the field does",
          "[content-tables][mpd][room-fx][extract]") {
  const auto& rooms = DecodedRooms();
  if (rooms.empty()) SKIP("Extracted Native/data is unavailable");
  for (const DecodedRoom& room : rooms) {
    CAPTURE(room.room->name);
    CheckScripts(
        content::MpdSection(room.room->file, MpdRoomSection::kEffectScripts),
        room.decoded.records.effect_scripts);
  }
}

}  // namespace
