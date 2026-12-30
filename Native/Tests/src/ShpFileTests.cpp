#include <Windows.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <ios>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include "Content/ActorArchetype.hpp"
#include "Content/ActorAssetsLive.hpp"
#include "Content/AnimationSet.hpp"
#include "Content/AnimationSetRequests.hpp"
#include "Content/AudioSequence.hpp"
#include "Content/BodyPlanCatalog.hpp"
#include "Content/CdDrive.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedModels.hpp"
#include "Content/DataStore.hpp"
#include "Content/EmbeddedAudio.hpp"
#include "Content/EnemyCatalog.hpp"
#include "Content/EnemyCatalogLoading.hpp"
#include "Content/EsqFile.hpp"
#include "Content/EtmFile.hpp"
#include "Content/EventScript.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/JsonText.hpp"
#include "Content/MaterialCatalog.hpp"
#include "Content/NativeImage.hpp"
#include "Content/NativeText.hpp"
#include "Content/SeqFile.hpp"
#include "Content/ShpFile.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/SpeciesCatalog.hpp"
#include "Content/WepModelFiles.hpp"
#include "Content/ZndFile.hpp"
#include "Content/ZudFile.hpp"
#include "Extract/AnimationSetNaming.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/EnemyDefinitionSource.hpp"
#include "Extract/EnemyGraphSource.hpp"
#include "Extract/EsqConversion.hpp"
#include "Extract/EtmConversion.hpp"
#include "Extract/ImageFilesWriter.hpp"
#include "Extract/ModelAuthoring.hpp"
#include "Extract/ModelNaming.hpp"
#include "Extract/ShpModelConversion.hpp"
#include "Extract/WepModelConversion.hpp"
#include "Extract/ZudConversion.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/WeaponFixture.hpp"

namespace {

namespace fs = std::filesystem;
namespace content = VS::Content;
namespace extract = VS::Extract;
using Bytes = std::vector<std::byte>;
using VS::test_support::ErrorOf;
using VS::test_support::ExtractedModels;
using VS::test_support::LoadModel;
using VS::test_support::ModelRoot;
using VS::test_support::ParseGltf;
using VS::test_support::Polygon;
using VS::test_support::ReadModel;

constexpr std::uint8_t kRootParent = 0x2F;
constexpr std::int32_t kSampleLender = 0x4F;
constexpr std::uint16_t kSampleBones = 2;
constexpr std::size_t kGroupsWordAt = content::kShpModelOffset + 0x34;
constexpr std::size_t kVerticesWordAt = content::kShpModelOffset + 0x38;
constexpr std::size_t kPolygonsWordAt = content::kShpModelOffset + 0x3C;
constexpr std::size_t kVertexPadAt = 6;
constexpr std::size_t kFlatIndicesAt = 4;
constexpr std::size_t kColoredCommandAt = 11;
constexpr std::byte kBadByte{0x7F};
// The file stems and ids the fixture discs give OBJ\4F.SHP, OBJ\50.SHP and
// OBJ\51.SHP: no template names them, so each is untitled by its number.
constexpr std::string_view kLenderStem = "untitled-079";
constexpr std::string_view kBorrowerStem = "untitled-080";
constexpr std::string_view kFourBitStem = "untitled-081";
constexpr std::string_view kLenderId = "model.character.untitled-079";
constexpr std::string_view kBorrowerId = "model.character.untitled-080";
constexpr std::string_view kLenderImageUri = "untitled-079.png";

std::uint32_t Read32(std::span<const std::byte> bytes, std::size_t at) {
  std::uint32_t value = 0;
  std::memcpy(&value, &bytes[at], sizeof value);
  return value;
}

// A file offset from a model section offset word.
std::size_t SectionAt(std::span<const std::byte> bytes, std::size_t word_at) {
  return content::kShpModelOffset + Read32(bytes, word_at);
}

// An eventless bank for the sample model's two bones: one clip whose root and
// rotations read tracks of their own.
content::SeqBank SampleBank() {
  const auto track = [](std::int16_t key) {
    return content::SeqTrack{
        .start = content::SeqStart::kVector,
        .initial = {key, 0, 0},
        .commands = {{.frames = 2, .axes = {key, std::nullopt, std::nullopt}}},
        .terminated = true};
  };
  return {.clips = {{.length = 2,
                     .base = std::nullopt,
                     .flags = 0,
                     .events = std::nullopt,
                     .root = content::SeqOwn{.element = 0},
                     .travel = std::nullopt,
                     .rotations = {content::SeqOwn{.element = 1},
                                   content::SeqOwn{.element = 2}},
                     .scales = std::nullopt}},
          .map = {0},
          .motion = {track(0), track(2), track(4)}};
}

Bytes SampleBankBytes() {
  auto bytes = content::EncodeSeqBank(SampleBank(), kSampleBones, {});
  INFO(ErrorOf(bytes));
  REQUIRE(bytes.has_value());
  return *std::move(bytes);
}

// A SEQ file of the sample bank, whose clip lasts `length` frames.
Bytes SampleSeq(std::uint16_t length = 2) {
  content::SeqFile file{.bones = kSampleBones, .bank = SampleBank()};
  file.bank.clips.front().length = length;
  auto bytes = content::EncodeSeqFile(file, {});
  INFO(ErrorOf(bytes));
  REQUIRE(bytes.has_value());
  return *std::move(bytes);
}

// Points the model's first battle sequence at `sectors` sectors from `lba`
// and its other sequence fields at none.
void NameBattleSequence(content::ShpFile& shp, std::uint32_t lba,
                        std::uint32_t sectors) {
  constexpr std::size_t kFirst = 0;
  content::JsonDocument layout = content::ShpLayoutJson(shp.layout);
  for (const std::string_view sizes :
       {"battle_sequence_sizes", "special_sequence_sizes"}) {
    for (content::JsonDocument& size : layout.at(std::string(sizes))) size = 0;
  }
  layout.at("battle_sequence_lbas").at(kFirst) = lba;
  layout.at("battle_sequence_sizes").at(kFirst) =
      sectors * ModelRoot::kSectorBytes;
  auto edited = content::ShpLayoutOf(layout);
  INFO(ErrorOf(edited));
  REQUIRE(edited.has_value());
  shp.layout = *edited;
}

// Slots 0 and 2 alias one effect. Its pair shares a one-command program.
Bytes SampleSound() {
  Bytes bytes(0x35);
  bytes[0] = std::byte{3};
  bytes[4] = bytes[12] = std::byte{0x10};
  std::memcpy(bytes.data() + 0x10, "AKAO", 4);
  bytes[0x14] = std::byte{1};
  bytes[0x18] = std::byte{7};
  bytes[0x34] = std::byte{0xA0};
  return bytes;
}

// A model of every part with fields set to values the encoder must keep. No
// sequence field names a bank.
content::ShpFile SampleShp(bool colored) {
  content::ShpFile shp;
  content::ShpLayoutBlock layout_bytes{};
  for (std::size_t i = 0; i < layout_bytes.size(); ++i) {
    layout_bytes.at(i) = static_cast<std::byte>(i);
  }
  const auto layout = content::DecodeShpLayout(layout_bytes);
  REQUIRE(layout.has_value());
  if (!layout) throw std::runtime_error(layout.error());
  shp.layout = *layout;
  NameBattleSequence(shp, 0, 0);
  // Body part 0 holds the triangle and body part 7 both styled polygons.
  shp.limb_ranges.front() = 1;
  shp.limb_ranges.back() = 2;
  shp.bones = {{.length = 0,
                .parent = kRootParent,
                .reserved5 = 0,
                .tag = 0,
                .limb_ids = 0,
                .auxiliary_tag = 0,
                .reserved9 = 0,
                .joint_init = 0,
                .pose_lock_slot = 0,
                .reserved13 = {}},
               {.length = -50,
                .parent = 0,
                .reserved5 = 1,
                .tag = 2,
                .limb_ids = 3,
                .auxiliary_tag = 4,
                .reserved9 = 5,
                .joint_init = 0x1234,
                .pose_lock_slot = 6,
                .reserved13 = {7, 8, 9}}};
  shp.groups = {{.bone = 1, .end = 3}, {.bone = 0, .end = 6}};
  shp.vertices = {{.x = 1, .y = -2, .z = 3},   {.x = -4, .y = 5, .z = -6},
                  {.x = 7, .y = 8, .z = 9},    {.x = -10, .y = 11, .z = 12},
                  {.x = 13, .y = 14, .z = 15}, {.x = 16, .y = 17, .z = -18}};
  constexpr std::uint8_t kFlags = 0x75;
  // A split quad uncoloured; a coloured quad cannot split, so it draws both
  // sides at depth offset 7, adding.
  const std::uint8_t styled_quad_flags = colored ? 0x3D : 3;
  const std::uint8_t triangle_extra = colored ? 0 : 9;
  shp.parts.at(0) = {Polygon(
      {.corners = 3, .flags = kFlags, .extra = triangle_extra, .first = 0})};
  shp.parts.at(1) = {
      Polygon({.corners = 4, .flags = 1, .extra = 2, .first = 1})};
  shp.parts.at(2) = {
      Polygon(
          {.corners = 4, .flags = styled_quad_flags, .extra = 4, .first = 2}),
      Polygon({.corners = 3, .flags = 0, .extra = triangle_extra, .first = 3})};
  if (colored) {
    std::uint32_t color = 0x102030;
    for (auto& part : shp.parts) {
      for (content::ShpPolygon& polygon : part) {
        for (std::size_t corner = 0; corner < polygon.corners; ++corner) {
          polygon.colors.at(corner) = color++;
        }
      }
    }
  }
  shp.sound = SampleSound();
  shp.sequence = SampleBankBytes();
  shp.colored = colored;
  content::ShpTexture texture{
      .flags = colored ? content::kShp4BitTexture : content::kShp8BitTexture,
      .width_byte = 2,
      .height_byte = 1,
      .palette_words = 4,
      .palettes = {},
      .pixels = {}};
  for (std::uint16_t word = 0; word < 2U * texture.palette_words; ++word) {
    texture.palettes.push_back(static_cast<std::uint16_t>(0x8000U | word));
  }
  const std::size_t pixels = std::size_t{texture.RowBytes()} * texture.Height();
  for (std::size_t pixel = 0; pixel < pixels; ++pixel) {
    texture.pixels.push_back(static_cast<std::uint8_t>(pixel));
  }
  shp.texture = std::move(texture);
  return shp;
}

content::ShpFile BorrowingShp() {
  content::ShpFile shp = SampleShp(false);
  shp.texture.reset();
  shp.lender = kSampleLender;
  return shp;
}

Bytes Encoded(const content::ShpFile& shp) {
  auto bytes = content::EncodeShp(shp);
  INFO((bytes ? std::string{} : bytes.error()));
  REQUIRE(bytes.has_value());
  return *std::move(bytes);
}

void CheckDecodeFails(std::span<const std::byte> bytes,
                      std::string_view message) {
  const auto decoded = content::DecodeShp(bytes);
  REQUIRE_FALSE(decoded.has_value());
  INFO(decoded.error());
  CHECK(decoded.error().find(message) != std::string::npos);
}

void CheckEncodeFails(const content::ShpFile& shp, std::string_view message) {
  const auto encoded = content::EncodeShp(shp);
  REQUIRE_FALSE(encoded.has_value());
  INFO(encoded.error());
  CHECK(encoded.error().find(message) != std::string::npos);
}

TEST_CASE("Native SHP layouts read named values without source packing",
          "[content-models][shp][native-shp-layout]") {
  auto json = content::ShpLayoutJson({});
  json["anchor_height"] = -32768;
  json["collision_radius"] = 65535;
  json["floor_lit"] = true;
  json["texture_scroll_bounds"][3]["initial_step_x"] = 255;
  json["texture_scroll_bounds"][3]["bounces"] = true;
  const auto layout = content::ShpLayoutOf(json);
  if (!layout) {
    FAIL(layout.error());
    return;
  }
  CHECK(layout->anchor_height == -32768);
  CHECK(layout->collision_radius == 65535);
  CHECK(layout->floor_lit);
  CHECK(layout->texture_scroll_bounds[3].initial_step_x == 255);
  CHECK(layout->texture_scroll_bounds[3].bounces);
  CHECK(content::ShpLayoutJson(*layout) == json);
}

TEST_CASE("Native SHP layouts reject malformed named fields",
          "[content-models][shp][native-shp-layout]") {
  auto json = content::ShpLayoutJson({});
  SECTION("reserved bits") { json["reserved648_bits17"] = 32768; }
  SECTION("boolean") { json["floor_lit"] = 1; }
  SECTION("nested field") { json["texture_overlays"][1].erase("width"); }
  SECTION("unknown field") { json["unknown_field"] = 0; }
  CHECK_FALSE(content::ShpLayoutOf(json).has_value());
}

TEST_CASE("Offline SHP layout reconstruction preserves every source bit",
          "[content-models][shp][native-shp-layout]") {
  content::ShpLayoutBlock bytes{};
  for (std::size_t bit = 0; bit < bytes.size() * 8; ++bit) {
    CAPTURE(bit);
    const std::size_t index = bit / 8;
    bytes[index] = static_cast<std::byte>(1U << (bit % 8));
    const auto encoded = content::DecodeShpLayout(bytes).and_then(
        [](const content::ShpLayout& layout) {
          return content::EncodeShpLayout(layout);
        });
    if (!encoded) {
      FAIL(encoded.error());
      return;
    }
    CHECK(*encoded == bytes);
    bytes[index] = std::byte{};
  }
}

TEST_CASE("SHP files round-trip every field", "[content-models][shp]") {
  for (const bool colored : {false, true}) {
    CAPTURE(colored);
    const content::ShpFile shp = SampleShp(colored);
    const Bytes bytes = Encoded(shp);
    const auto decoded = content::DecodeShp(bytes);
    INFO((decoded ? std::string{} : decoded.error()));
    REQUIRE(decoded.has_value());
    CHECK(*decoded == shp);
    const auto source = content::PeekShpTexture(bytes);
    REQUIRE(source.has_value());
    CHECK(source->flags ==
          (colored ? content::kShp4BitTexture : content::kShp8BitTexture));
    CHECK_FALSE(source->lender.has_value());
  }
}

TEST_CASE("A borrowed SHP texture needs its lender's layout",
          "[content-models][shp]") {
  const content::ShpFile shp = BorrowingShp();
  const Bytes bytes = Encoded(shp);
  const auto source = content::PeekShpTexture(bytes);
  REQUIRE(source.has_value());
  CHECK(source->lender == kSampleLender);
  CHECK_FALSE(source->flags.has_value());
  CheckDecodeFails(bytes, "model 79's texture");
  const auto decoded = content::DecodeShp(bytes, false);
  REQUIRE(decoded.has_value());
  CHECK(*decoded == shp);
}

TEST_CASE("Skeleton-only SHP reads preserve bones and check their extent",
          "[content-models][shp][shared-skeleton]") {
  const auto model = SampleShp(false);
  auto bytes = Encoded(model);
  CHECK(content::DecodeShpBones(bytes) == model.bones);
  constexpr std::size_t kModelHeaderBytes = 0x40;
  constexpr std::size_t kBoneBytes = 16;
  bytes.resize(content::kShpModelOffset + kModelHeaderBytes +
               model.bones.size() * kBoneBytes);
  CHECK(content::DecodeShpBones(bytes) == model.bones);
  auto short_model = bytes;
  constexpr auto kSizeBytes = sizeof(std::int32_t);
  std::fill_n(short_model.begin() + content::kShpModelOffset - kSizeBytes,
              kSizeBytes, std::byte{0});
  CHECK(ErrorOf(content::DecodeShpBones(short_model))
            .contains("the skeleton extends beyond the model section"));
  bytes.pop_back();
  CHECK(ErrorOf(content::DecodeShpBones(bytes))
            .contains("the skeleton extends beyond the file"));
}

TEST_CASE("SHP decoding names the bytes it rejects", "[content-models][shp]") {
  const Bytes flat = Encoded(SampleShp(false));
  SECTION("magic") {
    Bytes bytes = flat;
    bytes.at(1) = kBadByte;
    CheckDecodeFails(bytes, "magic");
  }
  SECTION("truncated") {
    CheckDecodeFails(std::span(flat).first(flat.size() - 1), "remain");
    CheckDecodeFails(std::span(flat).first(content::kShpModelOffset - 1),
                     "SHP header");
  }
  SECTION("trailing byte") {
    Bytes bytes = flat;
    bytes.push_back(std::byte{0});
    CheckDecodeFails(bytes, "remain");
  }
  SECTION("section offsets") {
    Bytes bytes = flat;
    bytes.at(kGroupsWordAt) = kBadByte;
    CheckDecodeFails(bytes, "the groups start");
  }
  SECTION("vertex pad") {
    Bytes bytes = flat;
    bytes.at(SectionAt(flat, kVerticesWordAt) + kVertexPadAt) = std::byte{1};
    CheckDecodeFails(bytes, "pad halfword");
  }
  SECTION("polygon command") {
    Bytes bytes = flat;
    bytes.at(SectionAt(flat, kPolygonsWordAt)) = kBadByte;
    CheckDecodeFails(bytes, "flat polygon command");
  }
  SECTION("polygon index") {
    Bytes bytes = flat;
    bytes.at(SectionAt(flat, kPolygonsWordAt) + kFlatIndicesAt) = std::byte{1};
    CheckDecodeFails(bytes, "names no vertex");
  }
  SECTION("coloured command") {
    Bytes bytes = Encoded(SampleShp(true));
    bytes.at(SectionAt(bytes, kPolygonsWordAt) + kColoredCommandAt) = kBadByte;
    CheckDecodeFails(bytes, "coloured polygon command");
  }
  SECTION("group order") {
    content::ShpFile shp = SampleShp(false);
    Bytes bytes = Encoded(shp);
    const std::size_t groups = SectionAt(bytes, kGroupsWordAt);
    bytes.at(groups + 2 + 4) = std::byte{3};  // the second group's end
    CheckDecodeFails(bytes, "not after vertex 3");
  }
}

TEST_CASE("SHP encoding refuses what the file cannot hold",
          "[content-models][shp]") {
  SECTION("coloured triangle extra") {
    content::ShpFile shp = SampleShp(true);
    shp.parts.at(0).front().extra = 1;
    CheckEncodeFails(shp, "no extra byte");
  }
  SECTION("flat colour") {
    content::ShpFile shp = SampleShp(false);
    shp.parts.at(1).front().colors.front() = 1;
    CheckEncodeFails(shp, "cannot hold");
  }
  SECTION("unused corner") {
    content::ShpFile shp = SampleShp(false);
    shp.parts.at(0).front().vertices.back() = 1;
    CheckEncodeFails(shp, "cannot hold");
  }
  SECTION("wrong part") {
    content::ShpFile shp = SampleShp(false);
    shp.parts.at(0).push_back(shp.parts.at(1).front());
    CheckEncodeFails(shp, "wrong part");
  }
  SECTION("texture and lender") {
    content::ShpFile shp = SampleShp(false);
    shp.lender = kSampleLender;
    CheckEncodeFails(shp, "either its own texture or a lender");
  }
  SECTION("layout and texture flags") {
    content::ShpFile shp = SampleShp(false);
    shp.colored = true;
    CheckEncodeFails(shp, "disagrees");
  }
  SECTION("uncovered vertices") {
    content::ShpFile shp = SampleShp(false);
    shp.vertices.emplace_back();
    CheckEncodeFails(shp, "cover 6 of 7");
  }
  SECTION("pixel count") {
    content::ShpFile shp = SampleShp(false);
    if (shp.texture) shp.texture->pixels.pop_back();
    CheckEncodeFails(shp, "do not match its header");
  }
}

using Tallies = std::map<std::string, std::size_t, std::less<>>;

// The layout a borrowed texture's lender sets, tallying the texture's kind.
std::optional<bool> LenderColored(const fs::path& models,
                                  const content::ShpTextureSource& source,
                                  Tallies& tallies) {
  if (!source.lender) {
    ++tallies[std::format("flags {:02X}", source.flags.value_or(0))];
    return std::nullopt;
  }
  ++tallies["borrowed"];
  return VS::test_support::LenderColored(models, *source.lender);
}

void CheckRebuilds(const fs::path& path, const fs::path& models,
                   Tallies& tallies) {
  CAPTURE(path.filename().string());
  const Bytes bytes = ReadModel(path);
  const auto source = content::PeekShpTexture(bytes);
  INFO((source ? std::string{} : source.error()));
  REQUIRE(source.has_value());
  const auto decoded =
      content::DecodeShp(bytes, LenderColored(models, *source, tallies));
  INFO((decoded ? std::string{} : decoded.error()));
  REQUIRE(decoded.has_value());
  const auto rebuilt = content::EncodeShp(*decoded);
  INFO((rebuilt ? std::string{} : rebuilt.error()));
  REQUIRE(rebuilt.has_value());
  CHECK(*rebuilt == bytes);
}

TEST_CASE("Extracted SHP files decode and rebuild their exact bytes",
          "[content-models][shp][extract]") {
  const auto models = ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  Tallies tallies;
  for (const auto& entry : fs::directory_iterator(*models)) {
    if (entry.path().extension() == ".SHP") {
      CheckRebuilds(entry.path(), *models, tallies);
    }
  }
  const Tallies expected{{"borrowed", 10}, {"flags 01", 166}, {"flags 10", 26}};
  CHECK(tallies == expected);
}

constexpr std::size_t kExtractedModelCount = 202;
constexpr std::uint64_t kEditedRadius = 333;
constexpr std::uint64_t kPastHalfword = 0x10000;

extract::ConvertedModel Converted(const extract::ShpConversion& conversion) {
  auto converted = extract::ConvertShpModel(conversion);
  INFO(ErrorOf(converted));
  REQUIRE(converted.has_value());
  return *std::move(converted);
}

// The manifest entry of OBJ\4F.SHP converted with its own texture.
void CheckOwnTextureOutput(const content::ConversionOutput& output) {
  CHECK(output.id == kLenderId);
  CHECK(output.source == "OBJ/4F.SHP");
  CHECK(output.converter == content::kShpModelConverterName);
  CHECK(output.dependencies.empty());
  const std::vector<std::string> files{
      "models/characters/untitled-079.gltf",
      "models/characters/untitled-079.bin",
      "models/characters/untitled-079.png",
      "models/characters/untitled-079.image.json",
      "models/characters/untitled-079.palettes.png",
      "audio/sfx/sequence.sfx.model.character.untitled-079.seq.json",
      "audio/import/sequence.sfx.model.character.untitled-079.json"};
  CHECK(output.files == files);
}

// `model`'s files read back to `shp` and rebuild `bytes`.
void CheckOwnTextureFiles(const extract::ConvertedModel& model,
                          const content::ShpFile& shp, const Bytes& bytes) {
  const auto document = content::DecodeShpModelFiles(
      kLenderStem, content::FileListReader(model.files));
  INFO(ErrorOf(document));
  REQUIRE(document.has_value());
  VS::test_support::CheckTypedShpDocument(*document, shp, {});
  CHECK(document->image_id == "image.character.untitled-079");
  CHECK_FALSE(document->lender_texture.has_value());
  REQUIRE(document->sound_sequence);
  const auto& program = document->sound_sequence->sequence->program;
  REQUIRE(program.sounds.size() == 3);
  REQUIRE(program.sounds[0]);
  CHECK_FALSE(program.sounds[1]);
  CHECK(program.sounds[2] == program.sounds[0]);
  REQUIRE(program.sounds[0]->pairs.size() == 1);
  const auto& pair = program.sounds[0]->pairs.front();
  CHECK(pair.first == pair.second);
  CHECK(program.events.size() == 1);
  const auto rebuilt = content::EncodeShpModelDocument(
      *document, {}, content::FileListReader(model.files));
  REQUIRE(rebuilt.has_value());
  CHECK(*rebuilt == bytes);
}

TEST_CASE("An SHP model converts to glTF files that rebuild its bytes",
          "[content-models][shp]") {
  for (const bool colored : {false, true}) {
    CAPTURE(colored);
    const content::ShpFile shp = SampleShp(colored);
    const Bytes bytes = Encoded(shp);
    const extract::ShpConversion conversion{
        .model = {.path = "OBJ/4F.SHP", .bytes = bytes},
        .id = std::string(kLenderId),
        .lender = {},
        .lender_id = {},
        .sequences = {},
        .sequence_ids = {},
        .events = {},
        .sequence_bank_ids = {}};
    const auto model = Converted(conversion);
    CheckOwnTextureOutput(model.output);
    CheckOwnTextureFiles(model, shp, bytes);
    CHECK(Converted(conversion).files == model.files);
  }
}

// Two triangles, a quad and three styled polygons.
constexpr content::ShpPolygonCounts kEntryCounts{2, 1, 3};

struct EntryForm {
  content::ShpPolygonEntry entry;
  bool colored = false;
  std::string_view json;
};

TEST_CASE("Polygon entries name the style the game draws each with",
          "[content-models][shp]") {
  const std::array forms{
      EntryForm{.entry = {.order = 0, .corners = 3, .flags = 4, .extra = 0},
                .colored = false,
                .json = R"({"order":0,"corners":3})"},
      EntryForm{
          .entry = {.order = 2, .corners = 4, .flags = 0x75, .extra = 9},
          .colored = false,
          .json =
              R"({"order":2,"corners":4,"unread":{"flags":117,"extra":9}})"},
      EntryForm{.entry = {.order = 3, .corners = 3, .flags = 0, .extra = 0},
                .colored = false,
                .json = R"({"order":3,"corners":3,"style":{"sides":"one",
                  "depth_offset":-5,"semi_transparent":false,
                  "blend":"average"}})"},
      EntryForm{.entry = {.order = 4, .corners = 4, .flags = 0x3D, .extra = 4},
                .colored = true,
                .json = R"({"order":4,"corners":4,"style":{"sides":"both",
                  "depth_offset":7,"semi_transparent":true,"blend":"add"},
                  "unread":{"extra":4}})"},
      EntryForm{.entry = {.order = 5, .corners = 4, .flags = 0x5B, .extra = 0},
                .colored = false,
                .json = R"({"order":5,"corners":4,"style":{"sides":"split",
                  "semi_transparent":true,"blend":"subtract"},
                  "unread":{"depth_bits":2}})"},
  };
  for (const EntryForm& form : forms) {
    CAPTURE(form.json);
    const content::JsonDocument expected =
        content::JsonDocument::parse(form.json);
    const auto json =
        content::ShpPolygonEntryJson(form.entry, kEntryCounts, form.colored);
    INFO(ErrorOf(json));
    REQUIRE(json.has_value());
    CHECK(*json == expected);
    const auto read =
        content::ShpPolygonEntryOf(expected, "e", kEntryCounts, form.colored);
    INFO(ErrorOf(read));
    REQUIRE(read.has_value());
    CHECK(*read == form.entry);
  }
  CHECK(content::ShpMaterialName(0x00) == "one_sided_opaque");
  CHECK(content::ShpMaterialName(0x20) == "one_sided_opaque_add");
  CHECK(content::ShpMaterialName(0x31) == "double_sided_add");
}

struct RefusedEntry {
  content::ShpPolygonEntry entry;
  bool colored = false;
  std::string_view message;
};

TEST_CASE("Polygon entries refuse flags no style holds",
          "[content-models][shp]") {
  constexpr std::string_view kNoStyle = "which no style holds";
  const std::array refused{
      RefusedEntry{.entry = {.order = 3, .corners = 3, .flags = 0x80},
                   .colored = false,
                   .message = kNoStyle},
      RefusedEntry{.entry = {.order = 3, .corners = 3, .flags = 0x02},
                   .colored = false,
                   .message = kNoStyle},
      RefusedEntry{.entry = {.order = 3, .corners = 3, .flags = 0x03},
                   .colored = false,
                   .message = kNoStyle},
      RefusedEntry{.entry = {.order = 4, .corners = 4, .flags = 0x03},
                   .colored = true,
                   .message = kNoStyle},
      RefusedEntry{.entry = {.order = 6, .corners = 3},
                   .colored = false,
                   .message = "past the 6 polygons"},
      RefusedEntry{.entry = {.order = 0, .corners = 4},
                   .colored = false,
                   .message = "has 4 corners"},
  };
  for (const RefusedEntry& entry : refused) {
    CAPTURE(entry.entry.order, entry.entry.flags);
    const auto json =
        content::ShpPolygonEntryJson(entry.entry, kEntryCounts, entry.colored);
    REQUIRE_FALSE(json.has_value());
    CHECK(json.error().contains(entry.message));
  }
}

struct RefusedForm {
  std::string_view json;
  bool colored = false;
  std::string_view message;
};

TEST_CASE("Named polygon entries refuse a style their polygon cannot have",
          "[content-models][shp]") {
  const std::array refused{
      RefusedForm{.json = R"({"order":0,"corners":3,"style":{"sides":"one",
                    "depth_offset":-5,"semi_transparent":false,
                    "blend":"average"}})",
                  .colored = false,
                  .message = "e.style must be left out"},
      RefusedForm{.json = R"({"order":3,"corners":3})",
                  .colored = false,
                  .message = "e.style is missing"},
      RefusedForm{.json = R"({"order":5,"corners":4,"style":{"sides":"split",
                    "depth_offset":-1,"semi_transparent":false,
                    "blend":"average"}})",
                  .colored = false,
                  .message = "depth_offset must be left out"},
      RefusedForm{.json = R"({"order":5,"corners":4,"style":{"sides":"split",
                    "semi_transparent":false,"blend":"average"}})",
                  .colored = true,
                  .message = "only a quad of an uncoloured model"},
      RefusedForm{.json = R"({"order":3,"corners":3,"style":{"sides":"one",
                    "depth_offset":0,"semi_transparent":false,
                    "blend":"average"}})",
                  .colored = false,
                  .message = "must be -5, -1, 3 or 7"},
      RefusedForm{.json = R"({"order":3,"corners":3,"style":{"sides":"one",
                    "depth_offset":-5,"semi_transparent":false,
                    "blend":"mix"}})",
                  .colored = false,
                  .message = R"(must be "average")"},
      RefusedForm{.json = R"({"order":3,"corners":3,"style":{"sides":"one",
                    "depth_offset":-5,"semi_transparent":false,
                    "blend":"average"},"unread":{"flags":4}})",
                  .colored = false,
                  .message = "unknown member 'flags'"},
      RefusedForm{.json = R"({"order":0,"corners":3,
                    "unread":{"depth_bits":1}})",
                  .colored = false,
                  .message = "unknown member 'depth_bits'"},
  };
  for (const RefusedForm& form : refused) {
    CAPTURE(form.json);
    const auto read =
        content::ShpPolygonEntryOf(content::JsonDocument::parse(form.json), "e",
                                   kEntryCounts, form.colored);
    REQUIRE_FALSE(read.has_value());
    CHECK(read.error().contains(form.message));
  }
}

// A model header of kEntryCounts, the body parts `body_parts` and the
// sample's bones.
content::JsonDocument HeaderPayload(std::string_view body_parts) {
  content::JsonDocument payload = content::JsonDocument::object();
  payload["polygon_counts"] = content::ShpPolygonCountsJson(kEntryCounts);
  payload["body_part_polygons"] = content::JsonDocument::parse(body_parts);
  payload["bones"] = content::ShpBonesJson(SampleShp(false));
  return payload;
}

TEST_CASE("Body parts list their polygons once each, within the counts",
          "[content-models][shp]") {
  content::ShpLimbRanges ranges{};
  ranges.at(0) = 2;  // both triangles in body part 0
  ranges.at((2 * content::kShpBodyPartCount) + 7) = 1;  // a styled one in 7
  const content::JsonDocument listed = content::ShpBodyPartPolygonsJson(ranges);
  CHECK(listed == content::JsonDocument::parse(
                      R"([{"body_part":0,"triangles":2,"quads":0,"styled":0},
                          {"body_part":7,"triangles":0,"quads":0,
                           "styled":1}])"));
  content::ShpModel model;
  const auto counts = content::ReadShpModelHeader(
      content::JsonMembers(HeaderPayload(listed.dump()), "vs"), model);
  INFO(ErrorOf(counts));
  REQUIRE(counts.has_value());
  CHECK(*counts == kEntryCounts);
  CHECK(model.limb_ranges == ranges);

  const std::array<std::pair<std::string_view, std::string_view>, 3> refused{{
      {R"([{"body_part":0,"triangles":2,"quads":0,"styled":0},
           {"body_part":1,"triangles":1,"quads":0,"styled":0}])",
       "gives the body parts 3 triangles; polygon_counts.triangles is 2"},
      {R"([{"body_part":1,"triangles":0,"quads":1,"styled":0},
           {"body_part":1,"triangles":0,"quads":0,"styled":1}])",
       "must be past the body part before it"},
      {R"([{"body_part":8,"triangles":0,"quads":0,"styled":0}])", "body_part"},
  }};
  for (const auto& [body_parts, message] : refused) {
    CAPTURE(body_parts);
    const auto read = content::ReadShpModelHeader(
        content::JsonMembers(HeaderPayload(body_parts), "vs"), model);
    REQUIRE_FALSE(read.has_value());
    CHECK(read.error().contains(message));
  }
}

// `entries`, a primitive's polygons, as shp-gltf 3 numbered them:
// [order, corners, flags, extra].
content::JsonDocument NumberedEntries(const content::JsonDocument& entries,
                                      const content::ShpPolygonCounts& counts,
                                      bool colored) {
  content::JsonDocument numbered = content::JsonDocument::array();
  for (const content::JsonDocument& json : entries) {
    const auto entry = VS::test_support::Required(
        content::ShpPolygonEntryOf(json, "e", counts, colored));
    numbered.push_back(content::JsonDocument::array(
        {entry.order, entry.corners, entry.flags, entry.extra}));
  }
  return numbered;
}

// `gltf` as shp-gltf 3 wrote it: numbered polygon entries, polygon counts and
// limb ranges, and materials named flags_<hex> by their primitive flags.
content::JsonDocument NumberedModel(content::JsonDocument gltf) {
  content::JsonDocument& payload = gltf["asset"]["extras"]["vs"];
  content::ShpModel model;
  const auto counts = VS::test_support::Required(
      content::ReadShpModelHeader(content::JsonMembers(payload, "vs"), model));
  const bool colored = payload["colored"].get<bool>();
  payload = VS::test_support::ByteFormPayload(payload);
  content::JsonDocument numbered = content::JsonDocument::object();
  for (const auto& [key, value] : payload.items()) {
    numbered[key == "body_part_polygons" ? "limb_ranges" : key] = value;
  }
  numbered["schema_version"] = extract::kNumberedPolygonShpVersion;
  numbered.erase("sequence_bank_ids");
  if (numbered.contains("sequences") && numbered["sequences"].is_array()) {
    for (content::JsonDocument& bank : numbered["sequences"]) {
      if (bank.is_object() && bank.contains("animation")) {
        bank = std::move(bank["animation"]);
      }
    }
  }
  numbered["polygon_counts"] = counts;
  numbered["limb_ranges"] = model.limb_ranges;
  payload = std::move(numbered);
  for (content::JsonDocument& mesh : gltf["meshes"]) {
    for (content::JsonDocument& primitive : mesh["primitives"]) {
      content::JsonDocument& polygons = primitive["extras"]["vs"]["polygons"];
      polygons = NumberedEntries(polygons, counts, colored);
    }
  }
  std::map<std::string, std::string, std::less<>> legacy;
  for (unsigned flags = 0; flags <= content::kShpPrimitiveFlags; ++flags) {
    if ((flags & ~unsigned{content::kShpPrimitiveFlags}) != 0) continue;
    legacy[content::ShpMaterialName(static_cast<std::uint8_t>(flags))] =
        std::format("flags_{:02x}", flags);
  }
  for (content::JsonDocument& material : gltf["materials"]) {
    material["name"] = legacy.at(material["name"].get<std::string>());
  }
  return gltf;
}

fs::path SampleGltf(const ModelRoot& root) {
  return root.Root() / fs::path(content::kShpModelDirectory) /
         std::format("{}.gltf", kLenderStem);
}

// Records shp-gltf at `version` in `root`'s manifest.
void RecordShpVersion(const fs::path& root, std::uint32_t version) {
  VS::test_support::RecordConverterVersion(
      root, content::kShpModelConverterName, version);
}

std::optional<std::uint32_t> RecordedShpVersion(const fs::path& root) {
  const auto manifest =
      VS::test_support::Required(content::LoadConversionManifest(root));
  if (!manifest) return std::nullopt;
  const auto found = manifest->converters.find(content::kShpModelConverterName);
  if (found == manifest->converters.end()) return std::nullopt;
  return found->second;
}

// Upgrades `root`'s numbered sample model, which reads as `named` once named.
void CheckUpgradedModel(const ModelRoot& root,
                        const content::JsonDocument& named) {
  const auto report =
      VS::test_support::Required(extract::UpgradeModelAuthoring(root.Root()));
  CHECK(report.models == 1);
  CHECK(report.polygons == 4);
  CHECK(report.motion_documents == 1);
  CHECK(report.readable == 1);
  CHECK(report.written == 6);
  CHECK(ParseGltf(ReadModel(SampleGltf(root))) == named);
  CHECK(RecordedShpVersion(root.Root()) == content::kShpModelConverterVersion);
}

TEST_CASE("Authoring names existing polygon entries in place",
          "[content-models][shp]") {
  for (const bool colored : {false, true}) {
    CAPTURE(colored);
    const Bytes bytes = Encoded(SampleShp(colored));
    const ModelRoot root({{.path = "OBJ/4F.SHP", .bytes = bytes}});
    CHECK(root.Convert().characters.converted == 1);
    const content::JsonDocument named = ParseGltf(ReadModel(SampleGltf(root)));
    root.EditGltf(content::kShpModelDirectory, kLenderStem,
                  [](content::JsonDocument& gltf) {
                    gltf = NumberedModel(std::move(gltf));
                  });
    RecordShpVersion(root.Root(), extract::kNumberedPolygonShpVersion);

    CheckUpgradedModel(root, named);
    CHECK(
        VS::test_support::Required(extract::UpgradeModelAuthoring(root.Root()))
            .written == 0);
    CHECK(root.Convert().characters.unchanged == 1);
    CHECK(VS::test_support::Required(LoadModel(root.Root(), root.Read(0),
                                               content::LoadConvertedModel)) ==
          bytes);
  }
}

TEST_CASE("Authoring leaves a model whose polygons no style holds",
          "[content-models][shp]") {
  const ModelRoot root(
      {{.path = "OBJ/4F.SHP", .bytes = Encoded(SampleShp(false))}});
  static_cast<void>(root.Convert());
  constexpr std::size_t kStyledTriangle = 3;
  constexpr std::size_t kFlagsAt = 2;
  root.EditGltf(content::kShpModelDirectory, kLenderStem,
                [](content::JsonDocument& gltf) {
                  gltf = NumberedModel(std::move(gltf));
                  for (auto& primitive : gltf["meshes"][0]["primitives"]) {
                    for (auto& entry : primitive["extras"]["vs"]["polygons"]) {
                      if (entry[0] == kStyledTriangle) entry[kFlagsAt] = 0x80;
                    }
                  }
                });
  RecordShpVersion(root.Root(), extract::kNumberedPolygonShpVersion);
  const content::JsonDocument before = ParseGltf(ReadModel(SampleGltf(root)));

  const auto refused = extract::UpgradeModelAuthoring(root.Root());
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().contains("polygon 3 has flags 0x80"));
  CHECK(ParseGltf(ReadModel(SampleGltf(root))) == before);
  CHECK(RecordedShpVersion(root.Root()) == extract::kNumberedPolygonShpVersion);
}

// The borrower's files: its glTF and buffer, showing the lender's image, and
// its manifest dependency on the lender.
void CheckBorrowerOutput(const extract::ConvertedModel& model,
                         const extract::SourceFile& lender) {
  const std::vector<std::string> files{
      "models/characters/untitled-080.gltf",
      "models/characters/untitled-080.bin",
      "audio/sfx/sequence.sfx.model.character.untitled-080.seq.json",
      "audio/import/sequence.sfx.model.character.untitled-080.json"};
  CHECK(model.output.id == kBorrowerId);
  CHECK(model.output.files == files);
  REQUIRE(model.output.dependencies.size() == 1);
  CHECK(model.output.dependencies.front().source == lender.path);
  CHECK(model.output.dependencies.front().source_sha256 ==
        Converted({.model = lender,
                   .id = std::string(kLenderId),
                   .lender = {},
                   .lender_id = {},
                   .sequences = {},
                   .sequence_ids = {},
                   .events = {},
                   .sequence_bank_ids = {}})
            .output.source_sha256);
  REQUIRE_FALSE(model.files.empty());
  const auto gltf = ParseGltf(model.files.front().bytes);
  CHECK(gltf["images"] ==
        content::JsonDocument::parse(R"([{"uri":"untitled-079.png"}])"));
}

// The borrower reads back with the lender's texture size and no image.
void CheckBorrowerDocument(const extract::ConvertedModel& model,
                           const content::ShpFile& lender) {
  const auto document = content::DecodeShpModelFiles(
      "untitled-080", content::FileListReader(model.files));
  INFO(ErrorOf(document));
  REQUIRE(document.has_value());
  VS::test_support::CheckTypedShpDocument(*document, BorrowingShp(), {});
  CHECK(document->image_id.empty());
  CHECK(document->lender_model == kLenderId);
  REQUIRE(lender.texture.has_value());
  if (!lender.texture) return;
  const content::ShpTextureSize lent{.width = lender.texture->Width(),
                                     .height = lender.texture->Height()};
  CHECK(document->lender_texture == lent);
}

TEST_CASE("A converted model that borrows a texture depends on its lender",
          "[content-models][shp]") {
  const content::ShpFile lender_shp = SampleShp(false);
  const extract::SourceFile lender{.path = "OBJ/4F.SHP",
                                   .bytes = Encoded(lender_shp)};
  const extract::SourceFile borrower{.path = "OBJ/50.SHP",
                                     .bytes = Encoded(BorrowingShp())};
  const auto model = Converted({.model = borrower,
                                .id = std::string(kBorrowerId),
                                .lender = lender,
                                .lender_id = std::string(kLenderId),
                                .sequences = {},
                                .sequence_ids = {},
                                .events = {},
                                .sequence_bank_ids = {}});
  CheckBorrowerOutput(model, lender);
  CheckBorrowerDocument(model, lender_shp);
  const auto missing = extract::ConvertShpModel({.model = borrower,
                                                 .id = std::string(kBorrowerId),
                                                 .lender = {},
                                                 .lender_id = {},
                                                 .sequences = {},
                                                 .sequence_ids = {},
                                                 .events = {},
                                                 .sequence_bank_ids = {}});
  REQUIRE_FALSE(missing.has_value());
  CHECK(missing.error().find("OBJ/4F.SHP, which was not given") !=
        std::string::npos);
}

auto LoadShp(const fs::path& root, const content::ConvertedModelRead& read) {
  return LoadModel(root, read, content::LoadConvertedModel);
}

void SetCollisionRadius(content::JsonDocument& gltf, std::uint64_t radius) {
  gltf["asset"]["extras"]["vs"]["layout"]["collision_radius"] = radius;
}

// An edit to the model's glTF survives a rerun and changes the bytes loaded.
void CheckEditedModelLoads(const ModelRoot& root, const Bytes& original) {
  root.EditGltf(content::kShpModelDirectory, kLenderStem,
                [](content::JsonDocument& gltf) {
                  SetCollisionRadius(gltf, kEditedRadius);
                });
  CHECK(root.Convert().characters.unchanged == 2);
  const auto edited = LoadShp(root.Root(), root.Read(0));
  INFO(ErrorOf(edited));
  REQUIRE(edited.has_value());
  CHECK(*edited != original);
  const auto shp = content::DecodeShp(*edited);
  INFO(ErrorOf(shp));
  REQUIRE(shp.has_value());
  CHECK(content::ShpLayoutJson(shp->layout)["collision_radius"] ==
        kEditedRadius);
}

// A value the file cannot hold, and a read no file matches, are refused.
void CheckRefusedLoads(const ModelRoot& root) {
  root.EditGltf(content::kShpModelDirectory, kLenderStem,
                [](content::JsonDocument& gltf) {
                  SetCollisionRadius(gltf, kPastHalfword);
                });
  const auto refused = LoadShp(root.Root(), root.Read(0));
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().find("collision_radius") != std::string::npos);
  const auto unknown =
      LoadShp(root.Root(), {.lba = 1, .rounded_size = 0, .event_lengths = {}});
  REQUIRE_FALSE(unknown.has_value());
  CHECK(unknown.error().find("no extracted .SHP file matches LBA 1") !=
        std::string::npos);
}

TEST_CASE("Converted models load in place of their SHP files, edits included",
          "[content-models][shp]") {
  const Bytes lender = Encoded(SampleShp(false));
  const Bytes borrower = Encoded(BorrowingShp());
  const ModelRoot root({{.path = "OBJ/4F.SHP", .bytes = lender},
                        {.path = "OBJ/50.SHP", .bytes = borrower}});
  CHECK(root.Convert().characters.converted == 2);
  CHECK(LoadShp(root.Root(), root.Read(0)) == lender);
  CHECK(LoadShp(root.Root(), root.Read(1)) == borrower);
  CheckEditedModelLoads(root, lender);
  CheckRefusedLoads(root);
}

// Converts the root's models, then rewrites each payload in the byte form and
// returns the readable files the upgrade must restore.
std::vector<std::pair<fs::path, content::JsonDocument>> ByteFormModels(
    const ModelRoot& root) {
  std::vector<std::pair<fs::path, content::JsonDocument>> readable;
  for (const std::string_view stem : {kLenderStem, kBorrowerStem}) {
    const fs::path path = root.Root() / fs::path(content::kShpModelDirectory) /
                          std::format("{}{}", stem, content::kGltfSuffix);
    readable.emplace_back(path, ParseGltf(ReadModel(path)));
    root.EditGltf(content::kShpModelDirectory, stem,
                  [](content::JsonDocument& gltf) {
                    auto& payload = gltf["asset"]["extras"]["vs"];
                    payload = VS::test_support::ByteFormPayload(payload);
                  });
  }
  return readable;
}

TEST_CASE("Authoring moves byte-form character payloads to the readable form",
          "[content-models][shp]") {
  const Bytes lender = Encoded(SampleShp(false));
  const Bytes borrower = Encoded(BorrowingShp());
  const ModelRoot root({{.path = "OBJ/4F.SHP", .bytes = lender},
                        {.path = "OBJ/50.SHP", .bytes = borrower}});
  REQUIRE(root.Convert().characters.converted == 2);
  const auto readable = ByteFormModels(root);
  CHECK(readable.back().second["asset"]["extras"]["vs"]["texture"]["lender"] ==
        "model.character.untitled-079");
  RecordShpVersion(root.Root(), extract::kByteLayoutShpVersion);
  const auto report =
      VS::test_support::Required(extract::UpgradeModelAuthoring(root.Root()));
  CHECK(report.readable == 2);
  // The id step rewrites the borrower, whose upgrade named its lender by the
  // disc path.
  CHECK(report.written == 4);
  for (const auto& [path, expected] : readable) {
    CAPTURE(path.string());
    CHECK(ParseGltf(ReadModel(path)) == expected);
  }
  CHECK(RecordedShpVersion(root.Root()) == content::kShpModelConverterVersion);
  CHECK(LoadShp(root.Root(), root.Read(0)) == lender);
  CHECK(LoadShp(root.Root(), root.Read(1)) == borrower);
}

void CheckReloadedRadius(const ModelRoot& root, int radius) {
  const auto loaded = LoadShp(root.Root(), root.Read(0));
  if (radius < 0) {
    CHECK_FALSE(loaded.has_value());
    if (!loaded) CHECK(loaded.error().contains("collision_radius"));
  } else {
    if (!loaded) FAIL(loaded.error());
    const auto shp = VS::test_support::Required(content::DecodeShp(*loaded));
    CHECK(content::ShpLayoutJson(shp.layout)["collision_radius"] == radius);
  }
}

TEST_CASE("Model cache validates edits that preserve file metadata",
          "[content-models][shp][model-cache]") {
  const int radius = GENERATE(112, -11);
  const ModelRoot root(
      {{.path = "OBJ/4F.SHP", .bytes = Encoded(SampleShp(false))}});
  REQUIRE(root.Convert().characters.converted == 1);
  root.EditGltf(
      content::kShpModelDirectory, kLenderStem,
      [](content::JsonDocument& gltf) { SetCollisionRadius(gltf, 111); });
  const auto original =
      VS::test_support::Required(LoadShp(root.Root(), root.Read(0)));
  const auto path = SampleGltf(root);
  const auto size = fs::file_size(path);
  const auto stamp = fs::last_write_time(path);
  root.EditGltf(content::kShpModelDirectory, kLenderStem,
                [radius](content::JsonDocument& gltf) {
                  gltf["asset"]["extras"]["vs"]["layout"]["collision_radius"] =
                      radius;
                });
  REQUIRE(fs::file_size(path) == size);
  fs::last_write_time(path, stamp);
  REQUIRE(fs::last_write_time(path) == stamp);

  CheckReloadedRadius(root, radius);
  root.EditGltf(
      content::kShpModelDirectory, kLenderStem,
      [](content::JsonDocument& gltf) { SetCollisionRadius(gltf, 111); });
  fs::last_write_time(path, stamp);
  CHECK(LoadShp(root.Root(), root.Read(0)) == original);
}

TEST_CASE("Live model snapshots remain reusable beyond the recent-model window",
          "[content-models][shp][model-cache]") {
  std::vector<extract::SourceFile> sources;
  for (int id = 0x4F; id <= 0x54; ++id) {
    auto model = SampleShp(false);
    model.vertices.front().x = static_cast<std::int16_t>(id);
    sources.push_back({std::format("OBJ/{:02X}.SHP", id), Encoded(model)});
  }
  const ModelRoot root(sources);
  REQUIRE(root.Convert().characters.converted == sources.size());
  const auto store = VS::test_support::Required(
      content::DataStore::LoadResources(root.Root()));
  const auto load = [&store](int id) {
    return VS::test_support::Required(content::LoadCharacterModelDefinition(
        *store, std::format("model.obj.{:02x}", id)));
  };
  auto original = load(0x4F);
  const auto other_models = [&load] {
    for (int id = 0x50; id <= 0x54; ++id) {
      static_cast<void>(load(id));
    }
  };
  other_models();
  auto repeated = load(0x4F);
  CHECK(repeated.get() == original.get());
  CHECK(*repeated == *original);
  const std::weak_ptr retained(original);
  original.reset();
  repeated.reset();
  other_models();
  CHECK(retained.expired());
}

constexpr std::string_view kBankPath = "OBJ/4F_BT1.SEQ";
constexpr std::string_view kBankId = "animation.untitled-079.common";

// The sample model, whose first battle sequence names the one-sector bank at
// `lba`.
Bytes OwningShp(std::uint32_t lba) {
  content::ShpFile shp = SampleShp(false);
  NameBattleSequence(shp, lba, 1);
  return Encoded(shp);
}

// The output that registers `model`'s one SEQ bank, kBankPath: its owner's
// glTF and buffer, at the hash the model output records.
void CheckBankOutput(const extract::ConvertedModel& model) {
  REQUIRE(model.companions.size() == 1);
  const content::ConversionOutput& companion = model.companions.front();
  CHECK(companion.id == kBankId);
  CHECK(companion.source == kBankPath);
  CHECK(companion.converter == content::kSeqAnimationConverterName);
  const std::vector<std::string> files{"models/characters/untitled-079.gltf",
                                       "models/characters/untitled-079.bin"};
  CHECK(companion.files == files);
  const std::vector<content::SourceDependency> owner{
      {.source = "OBJ/4F.SHP", .source_sha256 = model.output.source_sha256}};
  CHECK(companion.dependencies == owner);
}

TEST_CASE("A model's glTF holds the SEQ banks it owns",
          "[content-models][shp][seq]") {
  const extract::SourceFile bank{.path = std::string(kBankPath),
                                 .bytes = SampleSeq()};
  const auto model = Converted(
      {.model = {.path = "OBJ/4F.SHP", .bytes = Encoded(SampleShp(false))},
       .id = std::string(kLenderId),
       .lender = {},
       .lender_id = {},
       .sequences = {bank},
       .sequence_ids = {std::string(kBankId)},
       .events = {},
       .sequence_bank_ids = {}});
  REQUIRE(model.output.dependencies.size() == 1);
  CHECK(model.output.dependencies.front().source == kBankPath);
  CheckBankOutput(model);
  const auto document = content::DecodeShpModelFiles(
      kLenderStem, content::FileListReader(model.files));
  INFO(ErrorOf(document));
  REQUIRE(document.has_value());
  REQUIRE(document->sequences.size() == 1);
  CHECK(document->sequences.front().id == kBankId);
  CHECK(document->sequences.front().animation.source == kBankPath);
  const content::SeqFile sample{.bones = kSampleBones, .bank = SampleBank()};
  CHECK(document->sequences.front().animation.file == sample);
}

// The schema tests (tools/test/test_content_schemas.py) validate this
// fixture against shp-model.schema.json.
TEST_CASE("The vs.shp-model payload writes the sample model's fixture",
          "[content-models][shp]") {
  constexpr std::uint32_t kBankLba = 300;
  content::ShpSequenceBankReferences ids;
  ids.battle.front() = std::string(kBankId);
  const auto model = Converted(
      {.model = {.path = "OBJ/4F.SHP", .bytes = OwningShp(kBankLba)},
       .id = std::string(kLenderId),
       .lender = {},
       .lender_id = {},
       .sequences = {{.path = std::string(kBankPath), .bytes = SampleSeq()}},
       .sequence_ids = {std::string(kBankId)},
       .events = {},
       .sequence_bank_ids = ids});
  REQUIRE_FALSE(model.files.empty());
  const content::JsonDocument payload =
      ParseGltf(model.files.front().bytes).at("asset").at("extras").at("vs");
  INFO(content::FormatJsonText(payload));
  CHECK(payload ==
        VS::test_support::JsonFixture("models/sample-shp-payload.json"));
  const auto document = content::DecodeShpModelFiles(
      kLenderStem, content::FileListReader(model.files));
  INFO(ErrorOf(document));
  REQUIRE(document.has_value());
  CHECK(document->sequence_bank_ids == ids);
  CHECK(content::ShpModelPayload(*document) == payload);
}

auto LoadSeq(const fs::path& root, const content::ConvertedModelRead& read) {
  return LoadModel(root, read, content::LoadConvertedSequence);
}

// An edit to the bank in its owner's glTF survives a rerun and changes the
// bytes it loads as.
void CheckEditedBankLoads(const ModelRoot& root) {
  static constexpr std::size_t kFirst = 0;
  static constexpr std::uint16_t kEditedLength = 1000;
  root.EditGltf(content::kShpModelDirectory, kLenderStem,
                [](content::JsonDocument& gltf) {
                  gltf.at("asset")
                      .at("extras")
                      .at("vs")
                      .at("sequences")
                      .at(kFirst)
                      .at("animation")
                      .at("bank")
                      .at("clips")
                      .at(kFirst)
                      .at("length") = kEditedLength;
                });
  CHECK(root.Convert().characters.unchanged == 1);
  CHECK(LoadSeq(root.Root(), root.Read(0)) == SampleSeq(kEditedLength));
}

void WriteFile(const fs::path& path, std::span<const std::byte> bytes) {
  std::ofstream output(path, std::ios::binary | std::ios::trunc);
  output.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
  REQUIRE(output.good());
}

TEST_CASE("SHP scores invalidate snapshots independently of offline layouts",
          "[content-models][shp][model-cache][audio-sequence]") {
  const auto original = SampleShp(false);
  const ModelRoot root({{.path = "OBJ/4F.SHP", .bytes = Encoded(original)}});
  REQUIRE(root.Convert().characters.converted == 1);
  const auto id = content::ShpSoundId(kLenderId);
  const auto score = root.Root() / content::EmbeddedAudioPath(id);
  const auto layout = root.Root() / content::EmbeddedAudioImportPath(id);
  const auto store = VS::test_support::Required(
      content::DataStore::LoadResources(root.Root()));
  const auto load = [&] {
    return content::LoadCharacterModelDefinition(*store, kLenderId);
  };
  auto model = VS::test_support::Required(load());
  REQUIRE(model->sound_sequence);
  CHECK(model->shp.sound.empty());
  const auto snapshot = model->sound_sequence->sequence;
  REQUIRE(snapshot);
  SECTION("Import layout is not a playback input") {
    WriteFile(layout, Bytes{std::byte{'!'}});
    CHECK(VS::test_support::Required(load()) == model);
    CHECK_FALSE(LoadShp(root.Root(), root.Read(0)));
  }
  SECTION("Same-size edits reload without mutating the previous score") {
    auto edited = *snapshot;
    edited.program.sounds.at(0)->sample_bank = 8;
    edited.program.sounds.at(2)->sample_bank = 8;
    const auto text =
        VS::test_support::Required(content::FormatAudioSequence(edited));
    const auto stamp = fs::last_write_time(score);
    const auto size = fs::file_size(score);
    WriteFile(score, std::as_bytes(std::span(text)));
    REQUIRE(fs::file_size(score) == size);
    fs::last_write_time(score, stamp);
    CHECK(root.Convert().characters.unchanged == 1);
    const auto current = VS::test_support::Required(load());
    REQUIRE(current->sound_sequence);
    CHECK(*current->sound_sequence->sequence == edited);
    CHECK(snapshot->program.sounds.at(0)->sample_bank == 7);
    auto changed = original;
    changed.sound[0x18] = std::byte{8};
    CHECK(LoadShp(root.Root(), root.Read(0)) == Encoded(changed));
  }
  SECTION("Malformed score cannot fall back to the prior snapshot") {
    WriteFile(score, Bytes{std::byte{'{'}});
    CHECK_FALSE(load());
    CHECK(snapshot->program.sounds.at(0)->sample_bank == 7);
  }
  SECTION("The score must be registered, never supplied by a sibling") {
    root.EditGltf(content::kShpModelDirectory, kLenderStem, [](auto& gltf) {
      gltf["asset"]["extras"]["vs"]["sound"] = content::ShpSoundId(kBorrowerId);
    });
    CHECK(ErrorOf(load()).contains(".sound must be"));
  }
  SECTION("A numeric buffer view is no longer a sound") {
    root.EditGltf(content::kShpModelDirectory, kLenderStem, [](auto& gltf) {
      gltf["asset"]["extras"]["vs"]["sound"] = 0;
    });
    CHECK(ErrorOf(load()).contains(".sound must be"));
  }
}

TEST_CASE("SHP without a sound section needs neither score nor layout",
          "[content-models][shp][audio-sequence]") {
  auto silent = SampleShp(false);
  silent.sound.clear();
  const auto bytes = Encoded(silent);
  const ModelRoot root({{.path = "OBJ/4F.SHP", .bytes = bytes}});
  REQUIRE(root.Convert().characters.converted == 1);
  const auto gltf = ParseGltf(ReadModel(SampleGltf(root)));
  CHECK(gltf.at("asset").at("extras").at("vs").at("sound").is_null());
  CHECK_FALSE(fs::exists(root.Root() / content::EmbeddedAudioPath(
                                           content::ShpSoundId(kLenderId))));
  CHECK(LoadShp(root.Root(), root.Read(0)) == bytes);
}

// Takes the bank off the disc: files.tsv stops listing it and its owner's
// field stops naming it.
void DropBank(const ModelRoot& root) {
  const fs::path manifest = root.Root() / content::DataStore::ManifestName;
  std::string kept;
  std::ifstream input(manifest);
  for (std::string line; std::getline(input, line);) {
    if (!line.contains(kBankPath)) kept += line + '\n';
  }
  input.close();
  WriteFile(manifest, std::as_bytes(std::span(kept)));
  REQUIRE(fs::remove(root.Root() / "disc" / fs::path(kBankPath)));
  WriteFile(root.Root() / "disc" / "OBJ" / "4F.SHP", Encoded(SampleShp(false)));
}

// Where an accessor's elements start in the model's buffer, and their stride.
struct FloatColumn {
  std::size_t start = 0;
  std::size_t stride = 0;
};

FloatColumn ColumnOf(const content::JsonDocument& gltf,
                     const content::JsonDocument& accessor_index,
                     std::size_t element) {
  const auto& accessor =
      gltf.at("accessors").at(accessor_index.get<std::size_t>());
  const auto& view =
      gltf.at("bufferViews").at(accessor.at("bufferView").get<std::size_t>());
  return {.start = view.value("byteOffset", std::size_t{0}) +
                   accessor.value("byteOffset", std::size_t{0}),
          .stride = view.value("byteStride", element)};
}

float FloatAt(std::span<const std::byte> bytes, std::size_t at) {
  float value = 0;
  std::memcpy(&value, &bytes[at], sizeof value);
  return value;
}

// Moves the first `limit` glTF corners of SHP vertex `vertex`, across every
// primitive of the sample model, one unit along X; how many corners it has.
std::size_t MoveCorners(const ModelRoot& root, std::uint32_t vertex,
                        std::size_t limit) {
  const content::JsonDocument gltf = ParseGltf(ReadModel(SampleGltf(root)));
  const fs::path bin = fs::path(SampleGltf(root)).replace_extension(".bin");
  Bytes bytes = ReadModel(bin);
  constexpr std::size_t kPositionBytes = 3 * sizeof(float);
  std::size_t corners = 0;
  for (const auto& primitive : gltf.at("meshes").at(0).at("primitives")) {
    const auto& attributes = primitive.at("attributes");
    const std::size_t count =
        gltf.at("accessors")
            .at(attributes.at("POSITION").get<std::size_t>())
            .at("count")
            .get<std::size_t>();
    const FloatColumn positions =
        ColumnOf(gltf, attributes.at("POSITION"), kPositionBytes);
    const FloatColumn numbers =
        ColumnOf(gltf, attributes.at(std::string(content::kShpVertexAttribute)),
                 sizeof(float));
    for (std::size_t corner = 0; corner < count; ++corner) {
      const float number =
          FloatAt(bytes, numbers.start + (corner * numbers.stride));
      if (static_cast<std::uint32_t>(number) != vertex) continue;
      if (corners++ >= limit) continue;
      const std::size_t x = positions.start + (corner * positions.stride);
      const float moved = FloatAt(bytes, x) + 1.0F;
      std::memcpy(&bytes[x], &moved, sizeof moved);
    }
  }
  WriteFile(bin, bytes);
  return corners;
}

// Moves the first bone node with a translation `by` along X.
void NudgeBoneNode(const ModelRoot& root, double by) {
  root.EditGltf(content::kShpModelDirectory, kLenderStem,
                [by](content::JsonDocument& gltf) {
                  for (auto& node : gltf.at("nodes")) {
                    if (node.contains("translation")) {
                      node["translation"][0] =
                          node["translation"][0].get<double>() + by;
                      return;
                    }
                  }
                  FAIL("no bone node has a translation");
                });
}

void CheckMovedVertex(const ModelRoot& root, const content::ShpFile& original) {
  const auto moved = LoadShp(root.Root(), root.Read(0));
  INFO(ErrorOf(moved));
  REQUIRE(moved.has_value());
  const auto shp = content::DecodeShp(*moved);
  INFO(ErrorOf(shp));
  REQUIRE(shp.has_value());
  CHECK(shp->vertices.at(2).x == original.vertices.at(2).x + 1);
  CHECK(shp->vertices.at(1) == original.vertices.at(1));
}

TEST_CASE("Model cache captures binary edits and refuses missing inputs",
          "[content-models][shp][model-cache]") {
  const auto source = SampleShp(false);
  const auto original = Encoded(source);
  const ModelRoot root({{.path = "OBJ/4F.SHP", .bytes = original}});
  REQUIRE(root.Convert().characters.converted == 1);
  REQUIRE(LoadShp(root.Root(), root.Read(0)) == original);
  const auto path = SampleGltf(root).replace_extension(".bin");
  const auto stamp = fs::last_write_time(path);
  const auto bytes = ReadModel(path);
  REQUIRE(MoveCorners(root, 2, std::numeric_limits<std::size_t>::max()) >= 3);
  CHECK(fs::file_size(path) == bytes.size());
  fs::last_write_time(path, stamp);
  CheckMovedVertex(root, source);

  REQUIRE(fs::remove(path));
  CHECK_FALSE(LoadShp(root.Root(), root.Read(0)).has_value());
  WriteFile(path, bytes);
  fs::last_write_time(path, stamp);
  CHECK(LoadShp(root.Root(), root.Read(0)) == original);
}

TEST_CASE("Model geometry edits load when every corner of a vertex agrees",
          "[content-models][shp]") {
  // Vertex 2 is a corner of polygons in every part, so of several primitives.
  constexpr std::uint32_t kShared = 2;
  const content::ShpFile original = SampleShp(false);
  const ModelRoot root({{.path = "OBJ/4F.SHP", .bytes = Encoded(original)}});
  CHECK(root.Convert().characters.converted == 1);
  const std::size_t corners =
      MoveCorners(root, kShared, std::numeric_limits<std::size_t>::max());
  REQUIRE(corners >= 3);
  CheckMovedVertex(root, original);
  // The joints are derived from the payload's bones; a node edit is refused.
  NudgeBoneNode(root, 1.0);
  const auto node = LoadShp(root.Root(), root.Read(0));
  REQUIRE_FALSE(node.has_value());
  CHECK(node.error().find("edit the bones there") != std::string::npos);
  NudgeBoneNode(root, -1.0);
  REQUIRE(LoadShp(root.Root(), root.Read(0)).has_value());
  // One corner moved alone splits the SHP vertex.
  MoveCorners(root, kShared, 1);
  const auto split = LoadShp(root.Root(), root.Read(0));
  REQUIRE_FALSE(split.has_value());
  CHECK(split.error().find("at another corner") != std::string::npos);
}

TEST_CASE("SEQ banks load from their owner's converted glTF",
          "[content-models][shp][seq]") {
  const Bytes bank = SampleSeq();
  // The bank is the first source, so it starts at kFirstLba.
  const Bytes owner = OwningShp(ModelRoot::kFirstLba);
  const ModelRoot root({{.path = std::string(kBankPath), .bytes = bank},
                        {.path = "OBJ/4F.SHP", .bytes = owner}});
  CHECK(root.Convert().characters.converted == 1);
  const auto gltf = ParseGltf(ReadModel(SampleGltf(root)));
  CHECK(gltf["asset"]["extras"]["vs"]["sequence_slots"]["battle"]["common"]
            ["bank"] == "animation.untitled-079.common");
  CHECK(LoadSeq(root.Root(), root.Read(0)) == bank);
  CHECK(LoadShp(root.Root(), root.Read(1)) == owner);
  const extract::ModelConversionReport rerun = root.Convert().characters;
  CHECK(rerun.unchanged == 1);
  CHECK(rerun.removed == 0);
  CHECK(LoadSeq(root.Root(), root.Read(0)) == bank);
  CheckEditedBankLoads(root);
}

void CheckStaleBankRefused(const ModelRoot& root, std::string_view expected) {
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const auto stale = content::LoadCharacterAnimationDefinition(
      *content::DataStore::Get(), "animation.untitled-079.common");
  INFO(ErrorOf(stale));
  REQUIRE_FALSE(stale.has_value());
  CHECK(stale.error().contains(expected));
}

TEST_CASE(
    "Changed SEQ sources and owners invalidate the bank until reconverted",
    "[content-models][shp][seq]") {
  const bool owner_changed = GENERATE(false, true);
  CAPTURE(owner_changed);
  const Bytes owner = OwningShp(ModelRoot::kFirstLba);
  const ModelRoot root({{.path = std::string(kBankPath), .bytes = SampleSeq()},
                        {.path = "OBJ/4F.SHP", .bytes = owner}});
  REQUIRE(root.Convert().characters.converted == 1);
  const Bytes edited = SampleSeq(1001);
  REQUIRE(edited.size() == SampleSeq().size());
  if (owner_changed) {
    Bytes changed = owner;
    changed.front() ^= std::byte{1};
    WriteFile(root.Root() / "disc" / "OBJ" / "4F.SHP", changed);
    CheckStaleBankRefused(
        root, "stale seq-gltf dependency OBJ/4F.SHP for OBJ/4F_BT1.SEQ");
    return;
  }
  WriteFile(root.Root() / "disc" / std::string(kBankPath), edited);
  CheckStaleBankRefused(root, "stale seq-gltf source hash for OBJ/4F_BT1.SEQ");
  const extract::ModelConversionReport rerun = root.Convert().characters;
  CHECK(rerun.converted == 1);
  CHECK(rerun.removed == 0);
  CHECK(LoadSeq(root.Root(), root.Read(0)) == edited);
  CHECK(root.Convert().characters.unchanged == 1);
}

TEST_CASE("Shared model banks reload metadata-preserving animation edits",
          "[content-models][shp][seq][model-cache]") {
  const ModelRoot root(
      {{.path = std::string(kBankPath), .bytes = SampleSeq()},
       {.path = "OBJ/4F.SHP", .bytes = OwningShp(ModelRoot::kFirstLba)}});
  REQUIRE(root.Convert().characters.converted == 1);
  CheckEditedBankLoads(root);
  const auto path = SampleGltf(root);
  const auto size = fs::file_size(path);
  const auto stamp = fs::last_write_time(path);
  root.EditGltf(content::kShpModelDirectory, kLenderStem,
                [](content::JsonDocument& gltf) {
                  gltf["asset"]["extras"]["vs"]["sequences"][0]["animation"]
                      ["bank"]["clips"][0]["length"] = 1001;
                });
  REQUIRE(fs::file_size(path) == size);
  fs::last_write_time(path, stamp);
  CHECK(LoadSeq(root.Root(), root.Read(0)) == SampleSeq(1001));
}

TEST_CASE("Stable-ID model and animation readers share immutable definitions",
          "[content-models][model-definitions]") {
  const Bytes owner = OwningShp(ModelRoot::kFirstLba);
  const ModelRoot root({{.path = std::string(kBankPath), .bytes = SampleSeq()},
                        {.path = "OBJ/4F.SHP", .bytes = owner}});
  REQUIRE(root.Convert().characters.converted == 1);
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const auto& store = *content::DataStore::Get();
  const auto model =
      VS::test_support::Required(content::LoadCharacterModelDefinition(
          store, "model.character.untitled-079"));
  const auto animation =
      VS::test_support::Required(content::LoadCharacterAnimationDefinition(
          store, "animation.untitled-079.common"));
  VS::test_support::CheckTypedShpDocument(
      *model, VS::test_support::Required(content::DecodeShp(owner)), {});
  REQUIRE(model->sequences.size() == 1);
  CHECK(animation.get() == &model->sequences.front());
  const content::SeqFile expected{.bones = kSampleBones, .bank = SampleBank()};
  CHECK(animation->animation.file == expected);
}

void WriteCharacterGeometry(const ModelRoot& root,
                            const content::ShpModelDocument& document,
                            std::string_view stem = kLenderStem) {
  const extract::ModelGltfSpec spec{
      .stem = stem,
      .image_uri = kLenderImageUri,
      .generator = "native model fixture",
      .uv_scale =
          content::ShpUvScale(document).value_or(content::ShpTextureSize{}),
      .skeleton = content::ShpSkeletonGltf(document.shp, 0),
      .payload =
          [&document](const extract::ModelViewAdder&) {
            return content::ShpModelPayload(document);
          },
      .variants = {}};
  const auto files =
      VS::test_support::Required(extract::EncodeModelGltf(document.shp, spec));
  REQUIRE(
      extract::WriteImageFiles(root.Root() / content::kShpModelDirectory, files)
          .has_value());
}

void ExpandCharacterGroups(content::ShpModel& model) {
  model.limb_ranges.fill(0);
  model.groups.clear();
  model.vertices.clear();
  for (auto& part : model.parts) part.clear();
  for (std::uint16_t group = 0; group < 256; ++group) {
    const auto first = static_cast<std::uint16_t>(group * 3);
    model.groups.push_back({.bone = static_cast<std::uint16_t>(group % 2),
                            .end = static_cast<std::uint16_t>(first + 3)});
    model.vertices.insert(model.vertices.end(), {{.x = 0, .y = 0, .z = 0},
                                                 {.x = 1, .y = 0, .z = 0},
                                                 {.x = 0, .y = 1, .z = 0}});
    model.parts.front().push_back(Polygon(
        {.corners = 3, .flags = content::kShpPlainPartFlags, .first = first}));
  }
}

TEST_CASE("Typed character geometry exceeds the serialized group count",
          "[content-models][model-definitions][native-model-geometry]") {
  const ModelRoot root(
      {{.path = "OBJ/4F.SHP", .bytes = Encoded(SampleShp(false))}});
  REQUIRE(root.Convert().characters.converted == 1);
  const auto store = VS::test_support::Required(
      content::DataStore::LoadResources(root.Root()));
  const auto original =
      VS::test_support::Required(content::LoadCharacterModelDefinition(
          *store, "model.character.untitled-079"));
  auto authored = *original;
  ExpandCharacterGroups(authored.shp);
  WriteCharacterGeometry(root, authored);
  const auto loaded =
      VS::test_support::Required(content::LoadCharacterModelDefinition(
          *store, "model.character.untitled-079"));
  CHECK(loaded->shp.groups.size() == 256);
  CHECK(*loaded == authored);
  CHECK(original->shp.groups.size() == 2);
  CheckEncodeFails(loaded->shp, "a count does not fit the SHP header");
  root.EditGltf(content::kShpModelDirectory, kLenderStem,
                [](content::JsonDocument& gltf) {
                  gltf["asset"]["extras"]["vs"]["polygon_counts"]["triangles"] =
                      257;
                });
  const auto refused = content::LoadCharacterModelDefinition(
      *store, "model.character.untitled-079");
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().contains("polygon 256 is in no primitive"));
  CHECK(*loaded == authored);
  WriteCharacterGeometry(root, authored);
  CHECK(*VS::test_support::Required(content::LoadCharacterModelDefinition(
            *store, "model.character.untitled-079")) == authored);
}

TEST_CASE("Typed geometry validation retains structural refusals",
          "[content-models][native-model-geometry]") {
  auto model = SampleShp(false);
  std::string expected;
  SECTION("group coverage") {
    model.groups.back().end = 5;
    expected = "groups cover 5 of 6";
  }
  SECTION("polygon reference") {
    model.parts.front().front().vertices.front() = 6;
    expected = "polygon names vertex 6 of 6";
  }
  SECTION("part topology") {
    model.parts.front().front().corners = 4;
    expected = "4-corner polygon is in the wrong part";
  }
  SECTION("texture layout") {
    model.colored = true;
    expected = "polygon layout disagrees with the texture flags";
  }
  const auto refused = content::ValidateShp(model);
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().contains(expected));
}

TEST_CASE("Typed animation snapshots outlive edited inputs and the store",
          "[content-models][model-definitions]") {
  const auto original = [] {
    const ModelRoot root(
        {{.path = std::string(kBankPath), .bytes = SampleSeq()},
         {.path = "OBJ/4F.SHP", .bytes = OwningShp(ModelRoot::kFirstLba)}});
    REQUIRE(root.Convert().characters.converted == 1);
    content::DataStore::ScopedOverride restore;
    REQUIRE(content::DataStore::Open(root.Root()).has_value());
    const auto& store = *content::DataStore::Get();
    auto bank =
        VS::test_support::Required(content::LoadCharacterAnimationDefinition(
            store, "animation.untitled-079.common"));
    root.EditGltf(content::kShpModelDirectory, kLenderStem,
                  [](content::JsonDocument& gltf) {
                    gltf["asset"]["extras"]["vs"]["sequences"][0]["animation"]
                        ["bank"]["clips"][0]["length"] = 1001;
                  });
    const auto changed =
        VS::test_support::Required(content::LoadCharacterAnimationDefinition(
            store, "animation.untitled-079.common"));
    CHECK(changed != bank);
    CHECK(changed->animation.file ==
          VS::test_support::Required(
              content::DecodeSeqFile(SampleSeq(1001), {})));
    return bank;
  }();
  const content::SeqFile expected{.bones = kSampleBones, .bank = SampleBank()};
  CHECK(original->animation.file == expected);
}

TEST_CASE("Typed model readers refuse missing identities and wrong producers",
          "[content-models][model-definitions]") {
  const ModelRoot root(
      {{.path = "OBJ/4F.SHP", .bytes = Encoded(SampleShp(false))}});
  REQUIRE(root.Convert().characters.converted == 1);
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const auto& store = *content::DataStore::Get();
  const auto missing =
      content::LoadCharacterModelDefinition(store, "model.missing");
  REQUIRE_FALSE(missing.has_value());
  CHECK(missing.error().contains("not a registered shp-gltf output"));
  const auto wrong = content::LoadCharacterAnimationDefinition(
      store, "model.character.untitled-079");
  REQUIRE_FALSE(wrong.has_value());
  CHECK(wrong.error().contains("not a registered seq-gltf output"));
}

TEST_CASE("Typed models reject stale sources and authored provenance",
          "[content-models][model-definitions]") {
  const Bytes source = Encoded(SampleShp(false));
  const ModelRoot root({{.path = "OBJ/4F.SHP", .bytes = source}});
  REQUIRE(root.Convert().characters.converted == 1);
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const auto& store = *content::DataStore::Get();
  REQUIRE(content::LoadCharacterModelDefinition(store,
                                                "model.character.untitled-079")
              .has_value());
  std::string error;
  SECTION("Changed source behind a cached model") {
    Bytes edited = source;
    edited.front() ^= std::byte{1};
    WriteFile(root.Root() / "disc" / "OBJ" / "4F.SHP", edited);
    error = "stale shp-gltf source hash";
  }
  SECTION("Changed authored provenance") {
    root.EditGltf(content::kShpModelDirectory, kLenderStem,
                  [](content::JsonDocument& gltf) {
                    gltf["asset"]["extras"]["vs"]["source_sha256"] =
                        std::string(64, '0');
                  });
    error = "untitled-079.image.json comes from";
  }
  SECTION("Changed authored model identity") {
    root.EditGltf(content::kShpModelDirectory, kLenderStem,
                  [](content::JsonDocument& gltf) {
                    auto& payload = gltf["asset"]["extras"]["vs"];
                    payload["id"] = "model.changed";
                    payload["sound"] = nullptr;
                  });
    error = "does not match its conversion manifest";
  }
  SECTION("Changed authored sound owner") {
    root.EditGltf(content::kShpModelDirectory, kLenderStem,
                  [](content::JsonDocument& gltf) {
                    gltf["asset"]["extras"]["vs"]["sound"] =
                        "sequence.sfx.model.changed";
                  });
    error = "sound must be 'sequence.sfx.model.character.untitled-079'";
  }
  SECTION("Editor re-export drops the required VS payload") {
    root.EditGltf(
        content::kShpModelDirectory, kLenderStem,
        [](content::JsonDocument& gltf) { gltf["asset"].erase("extras"); });
    error = "untitled-079.gltf.asset.extras is missing";
  }
  const auto refused = content::LoadCharacterModelDefinition(
      store, "model.character.untitled-079");
  INFO(ErrorOf(refused));
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().contains(error));
}

TEST_CASE("Typed banks validate registered identity and actual owner bones",
          "[content-models][model-definitions]") {
  const bool wrong_bones = GENERATE(false, true);
  const ModelRoot root(
      {{.path = std::string(kBankPath), .bytes = SampleSeq()},
       {.path = "OBJ/4F.SHP", .bytes = OwningShp(ModelRoot::kFirstLba)}});
  REQUIRE(root.Convert().characters.converted == 1);
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  root.EditGltf(content::kShpModelDirectory, kLenderStem,
                [wrong_bones](content::JsonDocument& gltf) {
                  auto& payload = gltf["asset"]["extras"]["vs"];
                  if (wrong_bones) {
                    payload["sequences"][0]["animation"]["bones"] = 1;
                  } else {
                    payload["sequences"][0]["id"] = "animation.changed";
                    payload["sequence_slots"]["battle"]["common"]["bank"] =
                        "animation.changed";
                  }
                });
  const auto refused = content::LoadCharacterAnimationDefinition(
      *content::DataStore::Get(), "animation.untitled-079.common");
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().contains(wrong_bones ? "the model has 2 bones"
                                             : "registered bank id"));
}

TEST_CASE("Removing a SEQ bank retains its owner's model files",
          "[content-models][shp][seq]") {
  const ModelRoot root(
      {{.path = std::string(kBankPath), .bytes = SampleSeq()},
       {.path = "OBJ/4F.SHP", .bytes = OwningShp(ModelRoot::kFirstLba)}});
  CHECK(root.Convert().characters.converted == 1);
  CheckEditedBankLoads(root);
  // The model's files outlive the bank output that also listed them.
  DropBank(root);
  const extract::ModelConversionReport dropped = root.Convert().characters;
  CHECK(dropped.converted == 1);
  CHECK(dropped.removed == 0);
  CHECK(LoadShp(root.Root(), root.Read(1)) == Encoded(SampleShp(false)));
}

TEST_CASE("SHP layout references must resolve to owned sequence banks",
          "[content-models][shp][seq]") {
  const ModelRoot root(
      {{.path = std::string(kBankPath), .bytes = SampleSeq()},
       {.path = "OBJ/4F.SHP", .bytes = OwningShp(ModelRoot::kFirstLba)}});
  CHECK(root.Convert().characters.converted == 1);
  root.EditGltf(content::kShpModelDirectory, kLenderStem,
                [](content::JsonDocument& gltf) {
                  gltf["asset"]["extras"]["vs"]["sequence_slots"]["battle"]
                      ["common"]["bank"] = "animation.obj.missing";
                });

  const auto loaded = LoadShp(root.Root(), root.Read(1));
  REQUIRE_FALSE(loaded.has_value());
  CHECK(loaded.error().contains("references missing sequence bank"));
}

void WriteLegacySequenceBanks(const ModelRoot& root) {
  root.EditGltf(
      content::kShpModelDirectory, kLenderStem,
      [](content::JsonDocument& gltf) {
        auto& legacy = gltf["asset"]["extras"]["vs"];
        legacy = VS::test_support::ByteFormPayload(legacy);
        legacy["sequences"][0]["animation"]["bank"]["clips"][0]["length"] =
            1000;
        legacy["schema_version"] = 4;
        content::JsonDocument sequences = content::JsonDocument::array();
        for (auto& bank : legacy["sequences"]) {
          sequences.push_back(std::move(bank["animation"]));
        }
        legacy["sequences"] = std::move(sequences);
        legacy.erase("sequence_bank_ids");
      });
  RecordShpVersion(root.Root(), 4);
}

void CheckModelAuthoringRerun(const ModelRoot& root) {
  const auto rerun = extract::UpgradeModelAuthoring(root.Root());
  INFO(ErrorOf(rerun));
  REQUIRE(rerun.has_value());
  CHECK(rerun->models == 0);
  CHECK(rerun->written == 0);
  CheckEditedBankLoads(root);
}

TEST_CASE("Authoring adds stable sequence-bank IDs to existing model files",
          "[content-models][shp][seq]") {
  const Bytes bank = SampleSeq();
  const ModelRoot root(
      {{.path = std::string(kBankPath), .bytes = bank},
       {.path = "OBJ/4F.SHP", .bytes = OwningShp(ModelRoot::kFirstLba)}});
  CHECK(root.Convert().characters.converted == 1);
  content::JsonDocument expected = ParseGltf(ReadModel(SampleGltf(root)));
  auto& payload = expected["asset"]["extras"]["vs"];
  payload["sequences"][0]["animation"]["bank"]["clips"][0]["length"] = 1000;
  WriteLegacySequenceBanks(root);
  const auto upgraded = extract::UpgradeModelAuthoring(root.Root());
  INFO(ErrorOf(upgraded));
  REQUIRE(upgraded.has_value());
  CHECK(upgraded->models == 1);
  CHECK(upgraded->polygons == 0);
  CHECK(upgraded->readable == 1);
  // The id step rewrites the model, whose banks the upgrade named by their
  // disc paths.
  CHECK(upgraded->written == 7);
  CHECK(ParseGltf(ReadModel(SampleGltf(root))) == expected);
  CHECK(RecordedShpVersion(root.Root()) == content::kShpModelConverterVersion);
  CheckModelAuthoringRerun(root);
}

using ModelFiles = std::map<std::string, Bytes, std::less<>>;

// Every file under `root` but the disc files, by path.
ModelFiles ConvertedFiles(const fs::path& root) {
  ModelFiles files;
  for (const auto& entry : fs::recursive_directory_iterator(root)) {
    const std::string path = fs::relative(entry.path(), root).generic_string();
    if (!entry.is_regular_file() || path.starts_with("disc/")) continue;
    files.emplace(path, ReadModel(entry.path()));
  }
  return files;
}

std::vector<std::string> AliasedModelFiles(const ModelRoot& root,
                                           std::string_view id) {
  const auto manifest =
      VS::test_support::Required(content::LoadConversionManifest(root.Root()));
  if (!manifest) FAIL("missing model manifest");
  const auto* owner = manifest->Find(id);
  if (!owner) FAIL("missing model owner " << id);
  REQUIRE_FALSE(owner->files.empty());
  const auto alias = std::ranges::find(manifest->outputs, id,
                                       &content::ConversionOutput::alias_of);
  REQUIRE(alias != manifest->outputs.end());
  REQUIRE(alias->files.empty());
  REQUIRE(manifest->FilesOf(*alias) == owner);
  return owner->files;
}

void CheckRepairFiles(const ModelRoot& root, const ModelFiles& expected) {
  const auto actual = ConvertedFiles(root.Root());
  CHECK(actual.size() == expected.size());
  for (const auto& [path, bytes] : expected) {
    CAPTURE(path);
    CHECK((actual.contains(path) && actual.at(path) == bytes));
  }
}

// A generated sibling may be repaired, but no surviving file (including
// manifest.json and other converters' outputs) may change without consent.
void CheckModelRepair(const ModelRoot& root, const ModelFiles& original,
                      const std::string& missing, const auto& convert,
                      bool expect_repair = false) {
  using VS::test_support::Required;
  CAPTURE(missing);
  auto edited = ConvertedFiles(root.Root());
  REQUIRE((edited != original));
  REQUIRE((edited.at(missing) == original.at(missing)));
  REQUIRE(fs::remove(root.Root() / missing));
  const auto result = convert(root.Root(), false);
  INFO(ErrorOf(result));
  if (result) {
    CheckRepairFiles(root, edited);
    CHECK(Required(convert(root.Root(), false)).converted == 0);
    CheckRepairFiles(root, edited);
    REQUIRE(fs::remove(root.Root() / missing));
  } else {
    CHECK_FALSE(expect_repair);
    CHECK(result.error().contains("--force"));
    edited.erase(missing);
    CheckRepairFiles(root, edited);
  }
  CHECK(Required(convert(root.Root(), true)).converted > 0);
  CheckRepairFiles(root, original);
  CHECK(Required(convert(root.Root(), false)).converted == 0);
  CheckRepairFiles(root, original);
}

TEST_CASE("SHP and SEQ repair preserves edits to their shared model files",
          "[content-models][shp][seq][model-repair]") {
  using VS::test_support::Required;
  const ModelRoot root(
      {{.path = std::string(kBankPath), .bytes = SampleSeq()},
       {.path = "OBJ/4F.SHP", .bytes = OwningShp(ModelRoot::kFirstLba)},
       {.path = "OBJ/50.SHP", .bytes = Encoded(BorrowingShp())}});
  REQUIRE(root.Convert().characters.converted == 2);
  const auto files = AliasedModelFiles(root, kLenderId);
  REQUIRE(AliasedModelFiles(root, kBankId) ==
          std::vector<std::string>{files.at(0), files.at(1)});
  const auto missing = GENERATE_COPY(Catch::Generators::from_range(files));
  const auto original = ConvertedFiles(root.Root());
  const auto store = Required(content::DataStore::LoadResources(root.Root()));
  if (missing.ends_with(".gltf")) {
    REQUIRE(MoveCorners(root, 2, std::numeric_limits<std::size_t>::max()) >= 3);
    const auto moved =
        Required(content::LoadConvertedModel(*store, root.Read(1)));
    REQUIRE(Required(content::DecodeShp(moved)).vertices.at(2).x ==
            SampleShp(false).vertices.at(2).x + 1);
  } else {
    root.EditGltf(content::kShpModelDirectory, kLenderStem, [](auto& gltf) {
      SetCollisionRadius(gltf, kEditedRadius);
      gltf["asset"]["extras"]["vs"]["sequences"][0]["animation"]["bank"]
          ["clips"][0]["length"] = 1000;
    });
    REQUIRE(content::LoadConvertedSequence(*store, root.Read(0)) ==
            SampleSeq(1000));
    const auto edited =
        Required(content::LoadConvertedModel(*store, root.Read(1)));
    REQUIRE(content::ShpLayoutJson(Required(content::DecodeShp(edited)).layout)
                .at("collision_radius") == kEditedRadius);
  }
  CheckModelRepair(root, original, missing, extract::ConvertDiscModels);
}

TEST_CASE("An edited SHP score survives repair of a shared animation buffer",
          "[content-models][shp][seq][audio-sequence][model-repair]") {
  using VS::test_support::Required;
  auto shp = SampleShp(false);
  NameBattleSequence(shp, ModelRoot::kFirstLba, 1);
  const ModelRoot root({{.path = std::string(kBankPath), .bytes = SampleSeq()},
                        {.path = "OBJ/4F.SHP", .bytes = Encoded(shp)}});
  REQUIRE(root.Convert().characters.converted == 1);
  const auto original = ConvertedFiles(root.Root());
  const auto id = content::ShpSoundId(kLenderId);
  const auto score = root.Root() / content::EmbeddedAudioPath(id);
  auto audio = Required(content::ParseAudioSequence(ReadModel(score), id));
  REQUIRE(audio.program.sounds.at(0));
  REQUIRE(audio.program.sounds.at(2));
  audio.program.sounds.at(0)->sample_bank = 8;
  audio.program.sounds.at(2)->sample_bank = 8;
  const auto text = Required(content::FormatAudioSequence(audio));
  WriteFile(score, std::as_bytes(std::span(text)));
  shp.sound.at(0x18) = std::byte{8};
  const auto store = Required(content::DataStore::LoadResources(root.Root()));
  REQUIRE(content::LoadConvertedModel(*store, root.Read(1)) == Encoded(shp));
  const auto shared = AliasedModelFiles(root, kBankId);
  CheckModelRepair(root, original, shared.at(1), extract::ConvertDiscModels,
                   true);
}

TEST_CASE("Only the registered SHP and SEQ may share a repaired glTF",
          "[content-models][shp][seq][model-repair]") {
  using VS::test_support::Required;
  const bool force = GENERATE(false, true);
  CAPTURE(force);
  const ModelRoot root(
      {{.path = std::string(kBankPath), .bytes = SampleSeq()},
       {.path = "OBJ/4F.SHP", .bytes = OwningShp(ModelRoot::kFirstLba)},
       {.path = "OBJ/01.WEP",
        .bytes = Required(
            content::EncodeWep(VS::test_support::weapon::SampleWep()))}});
  REQUIRE(root.Convert().weapons.converted == 1);
  const auto shared = AliasedModelFiles(root, kBankId);
  auto manifest = Required(content::LoadConversionManifest(root.Root()));
  if (!manifest) FAIL("missing model manifest");
  const auto weapon =
      std::ranges::find(manifest->outputs, "model.weapon.untitled-001",
                        &content::ConversionOutput::id);
  REQUIRE(weapon != manifest->outputs.end());
  weapon->files.push_back(shared.front());
  REQUIRE(extract::WriteConversionManifest(root.Root(), *manifest));
  REQUIRE(fs::remove(root.Root() / shared.at(1)));
  const auto before = ConvertedFiles(root.Root());
  const auto result = extract::ConvertDiscModels(root.Root(), force);
  CHECK_FALSE(result);
  CHECK(ErrorOf(result).contains(shared.front()));
  CheckRepairFiles(root, before);
}

TEST_CASE(
    "Weapon repair protects edits across model, texture and preview files",
    "[content-models][wep][model-repair]") {
  using VS::test_support::Required;
  auto weapon = VS::test_support::weapon::SampleWep();
  const ModelRoot root(
      {{.path = "OBJ/4F.SHP", .bytes = Encoded(SampleShp(false))},
       {.path = "OBJ/01.WEP", .bytes = Required(content::EncodeWep(weapon))}});
  REQUIRE(root.Convert().weapons.converted == 1);
  root.EditGltf(content::kShpModelDirectory, kLenderStem,
                [](auto& gltf) { SetCollisionRadius(gltf, kEditedRadius); });
  CheckReloadedRadius(root, kEditedRadius);
  const auto files = AliasedModelFiles(root, "model.weapon.untitled-001");
  const auto missing = GENERATE_COPY(Catch::Generators::from_range(files));
  const auto original = ConvertedFiles(root.Root());
  constexpr std::string_view kStem = "untitled-001";
  if (missing.ends_with(".gltf")) {
    const auto directory = root.Root() / content::kWepModelDirectory;
    auto image = Required(content::LoadImageFiles(directory, kStem));
    image.image.indices.front() = weapon.texture.pixels.front() = 1;
    for (const auto& file : Required(extract::EncodeImageFiles(image, kStem))) {
      WriteFile(directory / file.name, file.bytes);
    }
  } else {
    weapon.rotations.at(1).reserved6 = 9;
    root.EditGltf(content::kWepModelDirectory, kStem, [](auto& gltf) {
      gltf["asset"]["extras"]["vs"]["bone_rotations"][1]["unread"]
          ["reserved6"] = 9;
    });
  }
  const auto store = Required(content::DataStore::LoadResources(root.Root()));
  REQUIRE(content::LoadConvertedWeapon(*store, root.Read(1)) ==
          Required(content::EncodeWep(weapon)));
  CheckModelRepair(root, original, missing, extract::ConvertDiscWeapons);
}

using TextRenames = std::vector<std::pair<std::string, std::string>>;

// Each `renames` literal replaced, in order, in every JSON, glTF and CSV file
// under `root` but the disc files and the manifest.
void RewriteConvertedTexts(const fs::path& root, const TextRenames& renames) {
  for (const auto& entry : fs::recursive_directory_iterator(root)) {
    const std::string path = fs::relative(entry.path(), root).generic_string();
    const fs::path extension = entry.path().extension();
    if (!entry.is_regular_file() || path.starts_with("disc/") ||
        path == "manifest.json" ||
        (extension != ".json" && extension != ".gltf" && extension != ".csv")) {
      continue;
    }
    const Bytes bytes = ReadModel(entry.path());
    std::string text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    for (const auto& [from, to] : renames) {
      for (std::size_t at = text.find(from); at != std::string::npos;
           at = text.find(from, at + to.size())) {
        text.replace(at, from.size(), to);
      }
    }
    std::ofstream output(entry.path(), std::ios::binary | std::ios::trunc);
    output << text;
    REQUIRE(output.good());
  }
}

// Reverse just the sound separation on the sample models so the legacy
// upgrade exercises the actual final buffer view, not a future reference.
void RestoreSoundViews(const ModelRoot& root) {
  auto manifest =
      VS::test_support::Required(content::LoadConversionManifest(root.Root()));
  REQUIRE(manifest);
  for (auto& output : manifest->outputs) {
    if (!output.alias_of.empty()) continue;
    const bool own = output.converter == content::kZudArchetypeConverterName;
    if (!own && output.converter != content::kShpModelConverterName) continue;
    const auto found = std::ranges::find_if(
        output.files, [](const auto& path) { return path.ends_with(".gltf"); });
    if (found == output.files.end()) continue;
    const auto directory =
        own ? content::kArchetypeDirectory : content::kShpModelDirectory;
    const auto stem = extract::ModelFileStem(output.id);
    const auto bin = root.Root() / directory / (stem + ".bin");
    auto bytes = ReadModel(bin);
    bytes.resize((bytes.size() + 3) / 4 * 4);
    const auto start = bytes.size();
    const auto sound = SampleSound();
    bytes.insert(bytes.end(), sound.begin(), sound.end());
    WriteFile(bin, bytes);
    root.EditGltf(directory, stem, [&](content::JsonDocument& gltf) {
      auto& payload = gltf["asset"]["extras"]["vs"];
      auto& views = gltf["bufferViews"];
      payload["schema_version"] = 7;
      payload["sound"] = views.size();
      views.push_back(
          {{"buffer", 0}, {"byteOffset", start}, {"byteLength", sound.size()}});
      gltf["buffers"][0]["byteLength"] = bytes.size();
    });
    std::erase_if(output.files, [&](const auto& file) {
      if (!file.starts_with("audio/")) return false;
      REQUIRE(fs::remove(root.Root() / file));
      return true;
    });
    manifest->converters[output.converter] =
        own ? extract::kSoundViewZudVersion : extract::kSoundViewShpVersion;
  }
  REQUIRE(extract::WriteConversionManifest(root.Root(), *manifest));
}

// Gives `root`'s SHP and SEQ outputs back the ids and files their disc paths
// suggest (model.obj.4f, animation.obj.4f_bt1, models/characters/4F.gltf),
// as the converter versions before naming wrote them.
void WriteDiscPathModelIds(const ModelRoot& root) {
  auto manifest =
      VS::test_support::Required(content::LoadConversionManifest(root.Root()));
  REQUIRE(manifest.has_value());
  if (!manifest) return;
  TextRenames renames{{"image.character.untitled-079", "image.obj.4f"}};
  std::erase_if(manifest->outputs, [&](const content::ConversionOutput& alias) {
    if (alias.alias_of.empty() ||
        (alias.converter != content::kShpModelConverterName &&
         alias.converter != content::kSeqAnimationConverterName)) {
      return false;
    }
    renames.emplace_back(alias.alias_of, alias.id);
    return true;
  });
  // After the ids, so the stem renames none of them.
  renames.emplace_back("untitled-079.", "4F.");
  RewriteConvertedTexts(root.Root(), renames);
  for (content::ConversionOutput& output : manifest->outputs) {
    for (const auto& [from, to] : renames) {
      if (output.id == from) output.id = to;
      for (std::string& file : output.files) {
        if (const std::size_t at = file.find(from); at != std::string::npos) {
          file.replace(at, from.size(), to);
        }
      }
    }
  }
  std::ranges::sort(manifest->outputs, {}, &content::ConversionOutput::id);
  manifest->converters[std::string(content::kShpModelConverterName)] =
      extract::kLegacyShpModelVersion;
  manifest->converters[std::string(content::kSeqAnimationConverterName)] =
      extract::kLegacySeqAnimationVersion;
  REQUIRE(extract::WriteConversionManifest(root.Root(), *manifest).has_value());
  const fs::path models = root.Root() / fs::path(content::kShpModelDirectory);
  std::vector<fs::path> moved;
  for (const auto& entry : fs::directory_iterator(models)) {
    if (entry.path().filename().generic_string().starts_with("untitled-079.")) {
      moved.push_back(entry.path());
    }
  }
  for (const fs::path& path : moved) {
    fs::rename(path, models / ("4F" + path.filename().generic_string().substr(
                                          kLenderStem.size())));
  }
}

TEST_CASE("Authoring gives disc-numbered models and banks their semantic ids",
          "[content-models][shp][seq][model-naming]") {
  const ModelRoot root(
      {{.path = std::string(kBankPath), .bytes = SampleSeq()},
       {.path = "OBJ/4F.SHP", .bytes = OwningShp(ModelRoot::kFirstLba)}});
  CHECK(root.Convert().characters.converted == 1);
  const auto converted = ConvertedFiles(root.Root());
  RestoreSoundViews(root);
  WriteDiscPathModelIds(root);
  REQUIRE(fs::exists(root.Root() / "models/characters/4F.gltf"));
  REQUIRE(ConvertedFiles(root.Root()) != converted);

  const auto upgraded =
      VS::test_support::Required(extract::UpgradeModelAuthoring(root.Root()));
  CHECK(upgraded.named == 2);
  // The upgraded files are the files a conversion writes, the old ids kept as
  // aliases.
  CHECK(ConvertedFiles(root.Root()) == converted);
  CHECK(VS::test_support::Required(extract::UpgradeModelAuthoring(root.Root()))
            .written == 0);
  CHECK(root.Convert().characters.unchanged == 1);
}

void CheckLockedRename(const ModelRoot& root, const fs::path& path,
                       const auto& upgrade) {
  const auto before = ConvertedFiles(root.Root());
  const HANDLE lock =
      CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  REQUIRE(lock != INVALID_HANDLE_VALUE);
  const auto refused = upgrade(root.Root());
  CloseHandle(lock);
  REQUIRE_FALSE(refused);
  CHECK(refused.error().contains(path.filename().string()));
  CheckRepairFiles(root, before);
}

TEST_CASE("Model renames roll back shared files and external references",
          "[content-models][model-naming][shp][seq][rename-transaction]") {
  using VS::test_support::Required;
  const ModelRoot root(
      {{.path = std::string(kBankPath), .bytes = SampleSeq()},
       {.path = "OBJ/4F.SHP", .bytes = OwningShp(ModelRoot::kFirstLba)}});
  REQUIRE(root.Convert().characters.converted == 1);
  const auto references = root.Root() / "textures" / "actor.csv";
  fs::create_directories(references.parent_path());
  const auto text = std::format("id\n{}\n", kLenderId);
  WriteFile(references, std::as_bytes(std::span(text)));
  const auto converted = ConvertedFiles(root.Root());
  RestoreSoundViews(root);
  WriteDiscPathModelIds(root);
  const bool manifest = GENERATE(false, true);
  CheckLockedRename(root, manifest ? root.Root() / "manifest.json" : references,
                    extract::UpgradeModelIds);
  CHECK(Required(extract::UpgradeModelAuthoring(root.Root())).named == 2);
  CheckRepairFiles(root, converted);
  CHECK(Required(extract::UpgradeModelAuthoring(root.Root())).written == 0);
}

TEST_CASE("Every SEQ bank needs the one model that loads it",
          "[content-models][shp][seq]") {
  const auto refusal = [](const std::vector<extract::SourceFile>& sources) {
    const ModelRoot root(sources);
    const auto converted = extract::ConvertDiscModels(root.Root(), false);
    REQUIRE_FALSE(converted.has_value());
    return converted.error();
  };
  const extract::SourceFile bank{.path = std::string(kBankPath),
                                 .bytes = SampleSeq()};
  const Bytes owner = OwningShp(ModelRoot::kFirstLba);
  CHECK(refusal({bank,
                 {.path = "OBJ/4F.SHP", .bytes = Encoded(SampleShp(false))}}) ==
        "OBJ/4F_BT1.SEQ is loaded by no model");
  CHECK(refusal({bank,
                 {.path = "OBJ/4F.SHP", .bytes = owner},
                 {.path = "OBJ/50.SHP", .bytes = owner}}) ==
        "OBJ/4F_BT1.SEQ is loaded by both OBJ/4F.SHP and OBJ/50.SHP");
  CHECK(refusal({{.path = "OBJ/4F.SHP", .bytes = owner}}) ==
        "OBJ/4F.SHP: battle_sequence_lbas[0] names 1 sectors at LBA 100, "
        "which is no SEQ files.tsv lists");
}

// --- ESQ shared animation sets.

constexpr std::string_view kSetPath = "OBJ/E001.ESQ";
// No room loads the sample set, so it is untitled after its number.
constexpr std::string_view kSetId = "animation-set.untitled-001";
constexpr std::string_view kLegacySetId = "animation-set.obj.e001";
constexpr std::string_view kSetFile = "untitled-001.json";
// BATTLE.PRG's set tables (EsqConversion.cpp): the kind of each model number,
// then each set's first sector (from kSetFirstSector) and sector count.
constexpr std::size_t kKindTableAt = 0x80160;
constexpr std::size_t kSetSectorsAt = 0x80340;
constexpr std::uint32_t kSetFirstSector = 0x19797;
constexpr std::size_t kSampleSet = 1;
constexpr std::int32_t kSampleBorrower = 0x50;
constexpr std::uint8_t kBorrowerKind = 0x30;
constexpr std::uint8_t kLenderRow = 5;
constexpr std::uint8_t kEditedRow = 6;

content::SeqFile SetAnimation() {
  return {.bones = kSampleBones, .bank = SampleBank()};
}

// The sample bank for the borrower's kind, then for the lender's model number
// with a texture row.
content::EsqFile SampleSet() {
  return {.entries = {{.selector = kBorrowerKind,
                       .texture_row = std::nullopt,
                       .animation = SetAnimation()},
                      {.selector = static_cast<std::uint16_t>(kSampleLender),
                       .texture_row = kLenderRow,
                       .animation = SetAnimation()}}};
}

Bytes EncodedSet(const content::EsqFile& set) {
  auto bytes = content::EncodeEsqFile(set, {});
  INFO(ErrorOf(bytes));
  REQUIRE(bytes.has_value());
  return *std::move(bytes);
}

// A zeroed BATTLE.PRG that reaches the event subroutine, which the event
// converter requires, and holds a one-instruction subroutine there.
Bytes TablesProgram() {
  Bytes program(content::kEventSubroutineOffset +
                content::kEventSubroutineBytes);
  program.at(content::kEventSubroutineOffset) = std::byte{0xFF};
  return program;
}

// A BATTLE.PRG of the tables alone: set kSampleSet is `sectors` sectors from
// the first set sector, and the borrower is of kBorrowerKind.
Bytes SetProgram(std::uint8_t sectors = 1) {
  Bytes program = TablesProgram();
  program.at(kKindTableAt + kSampleBorrower) = std::byte{kBorrowerKind};
  program.at(kSetSectorsAt + kSampleSet) = std::byte{sectors};
  return program;
}

// The set, first so that it starts at the first set sector, the lender, the
// borrower and `program`.
std::vector<extract::SourceFile> SetSources(const Bytes& set,
                                            Bytes program = SetProgram()) {
  return {{.path = std::string(kSetPath), .bytes = set},
          {.path = "OBJ/4F.SHP", .bytes = Encoded(SampleShp(false))},
          {.path = "OBJ/50.SHP", .bytes = Encoded(BorrowingShp())},
          {.path = std::string(extract::kBattleProgramPath),
           .bytes = std::move(program)}};
}

auto LoadSet(const fs::path& root, const content::ConvertedModelRead& read) {
  return LoadModel(root, read, content::LoadConvertedAnimationSet);
}

// The id the disc file suggests stays an alias without files.
void CheckSetAlias(const std::vector<content::ConversionOutput>& outputs) {
  const auto alias =
      std::ranges::find(outputs, kLegacySetId, &content::ConversionOutput::id);
  REQUIRE(alias != outputs.end());
  CHECK(alias->alias_of == kSetId);
  CHECK(alias->source == kSetPath);
  CHECK(alias->files.empty());
}

// The set's output: its JSON file, depending on BATTLE.PRG and both models.
void CheckSetOutput(const ModelRoot& root) {
  const auto manifest = content::LoadConversionManifest(root.Root());
  INFO(ErrorOf(manifest));
  if (!manifest || !*manifest) {
    FAIL("no manifest.json");
    return;
  }
  const std::vector<content::ConversionOutput>& outputs = (*manifest)->outputs;
  const auto output =
      std::ranges::find(outputs, kSetId, &content::ConversionOutput::id);
  REQUIRE(output != outputs.end());
  CHECK(output->source == kSetPath);
  CHECK(output->files ==
        std::vector<std::string>{"models/animation-sets/untitled-001.json"});
  CheckSetAlias(outputs);
  std::vector<std::string> dependencies;
  for (const content::SourceDependency& dependency : output->dependencies) {
    dependencies.push_back(dependency.source);
  }
  CHECK(dependencies == std::vector<std::string>{"BATTLE/BATTLE.PRG",
                                                 "OBJ/4F.SHP", "OBJ/50.SHP"});
}

// The converter records the kind table's binding as explicit actor models.
void CheckSetActorModels(const ModelRoot& root) {
  const auto json = VS::test_support::Required(content::ParseJsonText(
      ReadModel(root.Root() / content::kAnimationSetDirectory / kSetFile),
      kSetFile));
  using content::JsonDocument;
  CHECK(json["entries"][0]["actor_models"] ==
        JsonDocument::array({{{"model", std::string(kBorrowerId)},
                              {"legacy_model_id", kSampleBorrower},
                              {"texture_region", nullptr}}}));
  CHECK(json["entries"][1]["actor_models"] ==
        JsonDocument::array(
            {{{"model", std::string(kLenderId)},
              {"legacy_model_id", kSampleLender},
              {"texture_region",
               {{"model", std::string(kLenderId)}, {"origin_y", 0}}}}}));
}

// Applies `edit` to the set's converted JSON file.
void EditSet(const ModelRoot& root,
             const std::function<void(content::JsonDocument&)>& edit) {
  const fs::path path =
      root.Root() / fs::path(content::kAnimationSetDirectory) / kSetFile;
  auto json = content::ParseJsonText(ReadModel(path), kSetFile);
  INFO(ErrorOf(json));
  REQUIRE(json.has_value());
  edit(*json);
  const std::string text = content::FormatJsonText(*json) + "\n";
  WriteFile(path, std::as_bytes(std::span(text)));
}

// An edit to the set's JSON survives a rerun and changes the bytes it loads
// as.
void CheckEditedSetLoads(const ModelRoot& root) {
  EditSet(root, [](content::JsonDocument& json) {
    json.at("entries").back().at("source_texture_row") = kEditedRow;
  });
  CHECK(root.Convert().animation_sets.unchanged == 1);
  content::EsqFile edited = SampleSet();
  edited.entries.back().texture_row = kEditedRow;
  CHECK(LoadSet(root.Root(), root.Read(0)) == EncodedSet(edited));
}

// A set the game would misread, one from another source and a read no set
// matches are refused.
void CheckRefusedSetLoads(const ModelRoot& root) {
  EditSet(root, [](content::JsonDocument& json) {
    json.at("entries").front().at("source_selector") = kSampleLender;
  });
  CHECK(ErrorOf(LoadSet(root.Root(), root.Read(0))).contains("repeats"));
  EditSet(root, [](content::JsonDocument& json) {
    json.at("entries").front().at("source_selector") = kBorrowerKind;
    json.at("source_sha256") = std::string(64, 'a');
  });
  CHECK(ErrorOf(LoadSet(root.Root(), root.Read(0))) ==
        "OBJ/E001.ESQ does not match its conversion manifest");
  CHECK(ErrorOf(LoadSet(root.Root(),
                        {.lba = 1, .rounded_size = 0, .event_lengths = {}}))
            .contains("no extracted .ESQ file matches LBA 1"));
}

TEST_CASE("ESQ sets convert to JSON that loads as their bytes, edits included",
          "[content-models][esq]") {
  const Bytes set = EncodedSet(SampleSet());
  const ModelRoot root(SetSources(set), kSetFirstSector);
  CHECK(root.Convert().animation_sets.converted == 1);
  CheckSetOutput(root);
  CheckSetActorModels(root);
  CHECK(LoadSet(root.Root(), root.Read(0)) == set);
  CHECK(root.Convert().animation_sets.unchanged == 1);
  CheckEditedSetLoads(root);
  CheckRefusedSetLoads(root);
}

TEST_CASE("Set renames roll back the authored set and its request table",
          "[content-models][esq][animation-set-naming][rename-transaction]") {
  using VS::test_support::Required;
  constexpr std::uint32_t kLegacyVersion = 7;
  const ModelRoot root(SetSources(EncodedSet(SampleSet())), kSetFirstSector);
  REQUIRE(root.Convert().animation_set_requests.converted == 1);
  EditSet(root, [](auto& json) { json["display_name"] = "Edited set"; });
  const auto converted = ConvertedFiles(root.Root());
  auto manifest = Required(content::LoadConversionManifest(root.Root()));
  REQUIRE(manifest);
  std::erase_if(manifest->outputs, [](const auto& output) {
    return output.converter == content::kEsqAnimationSetConverterName &&
           !output.alias_of.empty();
  });
  auto set = std::ranges::find(manifest->outputs, kSetId,
                               &content::ConversionOutput::id);
  REQUIRE(set != manifest->outputs.end());
  const std::string legacy = "models/animation-sets/E001.json";
  fs::rename(root.Root() / set->files.at(0), root.Root() / legacy);
  set->id = kLegacySetId;
  set->files = {legacy};
  manifest->converters[set->converter] = kLegacyVersion;
  REQUIRE(extract::WriteConversionManifest(root.Root(), *manifest));
  RewriteConvertedTexts(root.Root(),
                        {{std::string(kSetId), std::string(kLegacySetId)}});
  CheckLockedRename(root, root.Root() / "manifest.json",
                    extract::UpgradeAnimationSetIds);
  CHECK(Required(extract::UpgradeAnimationSetIds(root.Root())).written == 3);
  CheckRepairFiles(root, converted);
  CHECK(Required(extract::UpgradeAnimationSetIds(root.Root())).written == 0);
}

// The manifest and set file of `first` and `second` are the same bytes.
bool SameSetOutputs(const ModelRoot& first, const ModelRoot& second) {
  const fs::path set = fs::path(content::kAnimationSetDirectory) / kSetFile;
  return ReadModel(first.Root() / "manifest.json") ==
             ReadModel(second.Root() / "manifest.json") &&
         ReadModel(first.Root() / set) == ReadModel(second.Root() / set);
}

// Writes `bytes` as the root's set program: the set's load is refused until
// the ESQ converter alone reconverts it.
void ReconvertWithProgram(const ModelRoot& root,
                          const extract::SourceFile& program,
                          const Bytes& bytes) {
  WriteFile(root.Root() / "disc" / fs::path(program.path), bytes);
  CHECK_FALSE(LoadSet(root.Root(), root.Read(0)).has_value());
  const auto report = extract::ConvertDiscAnimationSets(root.Root(), false);
  INFO(ErrorOf(report));
  REQUIRE(report.has_value());
  CHECK(report->converted == 1);
}

TEST_CASE("ESQ conversion writes identical bytes and follows its dependencies",
          "[content-models][esq]") {
  const auto sources = SetSources(EncodedSet(SampleSet()));
  const ModelRoot first(sources, kSetFirstSector);
  const ModelRoot second(sources, kSetFirstSector);
  REQUIRE(first.Convert().animation_sets.converted == 1);
  REQUIRE(second.Convert().animation_sets.converted == 1);
  CHECK(SameSetOutputs(first, second));
  CHECK(first.Convert().animation_sets.unchanged == 1);
  CHECK(SameSetOutputs(first, second));
  // A byte no table reads still changes the program the set depends on, and
  // the set reconverts each time it changes.
  const extract::SourceFile& program = sources.back();
  Bytes changed = program.bytes;
  changed.front() ^= std::byte{1};
  ReconvertWithProgram(first, program, changed);
  CHECK_FALSE(SameSetOutputs(first, second));
  ReconvertWithProgram(first, program, program.bytes);
  CHECK(SameSetOutputs(first, second));
  CHECK(LoadSet(first.Root(), first.Read(0)) == EncodedSet(SampleSet()));
}

TEST_CASE("Shared conversion requires matching parent layouts, not lengths",
          "[content-models][esq][shared-skeleton]") {
  const content::EsqFile set{
      .entries = {{.selector = kBorrowerKind,
                   .texture_row = std::nullopt,
                   .animation = {.bones = 3, .bank = {}}}}};
  auto program = SetProgram();
  program[kKindTableAt + kSampleLender] = std::byte{kBorrowerKind};
  auto sources = SetSources(EncodedSet(set), std::move(program));
  auto first = SampleShp(false);
  first.bones.resize(3);
  auto second = first;
  const bool compatible = GENERATE(false, true);
  second.bones[0].parent = 99;
  second.bones[1].length = 27;
  second.bones[2].parent = compatible ? 0 : 1;
  sources[1].bytes = Encoded(first);
  sources[2].bytes = Encoded(second);
  const ModelRoot root(sources, kSetFirstSector);
  const auto result = extract::ConvertDiscAnimationSets(root.Root(), false);
  if (compatible) {
    REQUIRE(result.has_value());
    const auto json = VS::test_support::Required(content::ParseJsonText(
        ReadModel(root.Root() / content::kAnimationSetDirectory / kSetFile),
        kSetFile));
    CHECK(json["entries"][0]["skeleton"]["parent_joints"] ==
          content::JsonDocument{nullptr, 0, 0});
  } else {
    CHECK(ErrorOf(result).contains("binds incompatible joint hierarchies"));
    CHECK_FALSE(fs::exists(root.Root() / "manifest.json"));
  }
}

TEST_CASE("Typed shared-set snapshots retain their inputs after editing",
          "[content-models][esq][model-definitions]") {
  const auto original = [] {
    const ModelRoot root(SetSources(EncodedSet(SampleSet())), kSetFirstSector);
    REQUIRE(root.Convert().animation_sets.converted == 1);
    content::DataStore::ScopedOverride restore;
    REQUIRE(content::DataStore::Open(root.Root()).has_value());
    const auto& store = *content::DataStore::Get();
    auto first = VS::test_support::Required(
        content::LoadAnimationSetDefinition(store, kSetId));
    EditSet(root, [](content::JsonDocument& json) {
      json["entries"].back()["source_texture_row"] = kEditedRow;
    });
    const auto changed = VS::test_support::Required(
        content::LoadAnimationSetDefinition(store, kSetId));
    CHECK(changed != first);
    CHECK(changed->entries.back().source_texture_row == kEditedRow);
    return first;
  }();
  const auto expected = VS::test_support::Required(
      content::DecodeEsqFile(EncodedSet(SampleSet()), {}));
  CHECK(VS::test_support::Required(
            content::AnimationSetSourceFileOf(*original)) == expected);
}

TEST_CASE("Typed shared sets do not need a legacy-sized entry table",
          "[content-models][esq][model-definitions]") {
  constexpr std::size_t kNativeEntries = 20;
  const ModelRoot root(SetSources(EncodedSet(SampleSet())), kSetFirstSector);
  REQUIRE(root.Convert().animation_sets.converted == 1);
  EditSet(root, [](content::JsonDocument& json) {
    const auto entry = json["entries"].front();
    for (std::size_t index = json["entries"].size(); index < kNativeEntries;
         ++index) {
      auto added = entry;
      added["source_selector"] = 0x100 + index;
      added["actor_models"] = {{{"model", std::format("model.test.{}", index)},
                                {"legacy_model_id", 0x100 + index},
                                {"texture_region", nullptr}}};
      json["entries"].push_back(std::move(added));
    }
  });
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const auto loaded = VS::test_support::Required(
      content::LoadAnimationSetDefinition(*content::DataStore::Get(), kSetId));
  CHECK(loaded->entries.size() == kNativeEntries);
  CHECK(loaded->entries.back().source_selector ==
        std::uint16_t{0x100 + kNativeEntries - 1});
  CHECK_FALSE(
      content::EncodeEsqFile(VS::test_support::Required(
                                 content::AnimationSetSourceFileOf(*loaded)),
                             {})
          .has_value());
}

TEST_CASE("Typed shared-set loads refuse bad identities and authored banks",
          "[content-models][esq][model-definitions]") {
  const ModelRoot root(SetSources(EncodedSet(SampleSet())), kSetFirstSector);
  REQUIRE(root.Convert().animation_sets.converted == 1);
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const auto& store = *content::DataStore::Get();
  std::string_view id = kSetId;
  std::string_view error;
  SECTION("missing identity") {
    id = "animation-set.missing";
    error = "not a registered esq-json output";
  }
  SECTION("compatibility alias") {
    id = kLegacySetId;
    error =
        "animation-set.obj.e001 is a compatibility alias of "
        "animation-set.untitled-001";
  }
  SECTION("wrong producer") {
    id = "model.character.untitled-079";
    error = "not a registered esq-json output";
  }
  SECTION("missing clip is not unavailable provenance") {
    EditSet(root, [](content::JsonDocument& json) {
      json["entries"][0]["bank"]["map"][0] = 10;
    });
    error = "entries[0].bank: map entry 0 names missing clip 10";
  }
  SECTION("ambiguous selector") {
    EditSet(root, [](content::JsonDocument& json) {
      json["entries"].back()["source_selector"] = kBorrowerKind;
    });
    error = "repeats";
  }
  SECTION("authored source identity mismatch") {
    EditSet(root, [](content::JsonDocument& json) {
      json["source_sha256"] = std::string(64, 'b');
    });
    error = "does not match its conversion manifest";
  }
  const auto loaded = content::LoadAnimationSetDefinition(store, id);
  REQUIRE_FALSE(loaded.has_value());
  CHECK(loaded.error().contains(error));
}

TEST_CASE(
    "Shared-set dependencies invalidate new loads without changing owners",
    "[content-models][esq][model-definitions]") {
  const auto sources = SetSources(EncodedSet(SampleSet()));
  const ModelRoot root(sources, kSetFirstSector);
  REQUIRE(root.Convert().animation_sets.converted == 1);
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const auto& store = *content::DataStore::Get();
  const auto original = VS::test_support::Required(
      content::LoadAnimationSetDefinition(store, kSetId));
  const auto& dependency = sources.at(1);
  const auto path = root.Root() / "disc" / dependency.path;
  const bool removed = GENERATE(false, true);
  if (removed) {
    REQUIRE(std::filesystem::remove(path));
  } else {
    auto changed = dependency.bytes;
    changed.front() ^= std::byte{1};
    WriteFile(path, changed);
  }
  CHECK_FALSE(content::LoadAnimationSetDefinition(store, kSetId));
  WriteFile(path, dependency.bytes);
  const auto restored = VS::test_support::Required(
      content::LoadAnimationSetDefinition(store, kSetId));
  CHECK(restored->entries == original->entries);
}

// Why the animation set converter refuses `sources`.
std::string SetRefusal(const std::vector<extract::SourceFile>& sources) {
  const ModelRoot root(sources, kSetFirstSector);
  return ErrorOf(extract::ConvertDiscAnimationSets(root.Root(), false));
}

// The sources with the sample set changed by `change`.
std::vector<extract::SourceFile> ChangedSet(
    const std::function<void(content::EsqFile&)>& change) {
  content::EsqFile set = SampleSet();
  change(set);
  return SetSources(EncodedSet(set));
}

TEST_CASE("Every ESQ set needs its table entry and the models it binds",
          "[content-models][esq]") {
  struct Refused {
    std::vector<extract::SourceFile> sources;
    std::string_view error;
  };
  const Bytes set = EncodedSet(SampleSet());
  std::vector<extract::SourceFile> unlisted = SetSources(set);
  unlisted.pop_back();
  Bytes trailing = set;
  trailing.resize(trailing.size() + sizeof(std::uint32_t));
  const std::vector<Refused> refusals{
      {unlisted,
       "OBJ/E001.ESQ needs BATTLE/BATTLE.PRG, which files.tsv does not list"},
      {SetSources(set, Bytes(kSetSectorsAt)),
       "BATTLE/BATTLE.PRG is too short for its file tables"},
      {SetSources(set, SetProgram(2)),
       "BATTLE/BATTLE.PRG: set 1 names 2 sectors at LBA 104343, which is no "
       "ESQ files.tsv lists"},
      {SetSources(set, SetProgram(0)),
       "OBJ/E001.ESQ is named by no entry of BATTLE/BATTLE.PRG's set tables"},
      {SetSources(trailing), "OBJ/E001.ESQ: byte 0x"},
      {ChangedSet([](content::EsqFile& changed) {
         changed.entries.front().selector =
             static_cast<std::uint16_t>(kSampleLender);
       }),
       "OBJ/E001.ESQ: entry 1 repeats entry 0's selector 79"},
      {ChangedSet([](content::EsqFile& changed) {
         changed.entries.front().selector = kBorrowerKind + 1;
       }),
       "OBJ/E001.ESQ: entry 0 (selector 49) binds no model files.tsv lists"},
      {ChangedSet([](content::EsqFile& changed) {
         content::SeqFile& animation = changed.entries.front().animation;
         animation.bones = 1;
         animation.bank.clips.front().rotations.pop_back();
         animation.bank.motion.pop_back();
       }),
       "OBJ/E001.ESQ: entry 0 (selector 48) animates 1 bones, but OBJ/50.SHP "
       "has 2"},
      {ChangedSet([](content::EsqFile& changed) {
         changed.entries.front().texture_row = kLenderRow;
       }),
       "OBJ/E001.ESQ: entry 0 gives texture row 5 to selector 48, which is no "
       "model number files.tsv lists"},
  };
  for (const Refused& refused : refusals) {
    const std::string error = SetRefusal(refused.sources);
    INFO(error);
    CHECK(error.contains(refused.error));
  }
}

TEST_CASE("Extracted SHP models load from their conversions as exact bytes",
          "[content-models][shp][extract]") {
  const auto models = ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  CHECK(VS::test_support::CheckExtractedModelsLoad(
            *models, content::kShpExtension, content::LoadConvertedModel,
            VS::test_support::ExtractedEventLengths(*models)) ==
        kExtractedModelCount);
}

void CheckTypedModelOutput(const content::DataStore& store,
                           const content::ConversionOutput& output,
                           std::span<const std::uint8_t> event_lengths) {
  CAPTURE(output.id);
  const auto* entry = store.Find(output.source);
  if (entry == nullptr) FAIL("missing source entry");
  const auto bytes = VS::test_support::Required(store.ReadAll(*entry));
  if (output.converter == content::kShpModelConverterName) {
    const auto model = VS::test_support::Required(
        content::LoadCharacterModelDefinition(store, output.id));
    const auto source = VS::test_support::Required(
        content::PeekShpTexture(std::as_bytes(std::span(bytes))));
    std::optional<bool> colored;
    if (source.lender) {
      colored = VS::test_support::LenderColored(
          store.FileOf(*entry).parent_path(), *source.lender);
    }
    const auto original = VS::test_support::Required(
        content::DecodeShp(std::as_bytes(std::span(bytes)), colored));
    VS::test_support::CheckTypedShpDocument(*model, original, event_lengths);
  } else {
    const auto animation = VS::test_support::Required(
        content::LoadCharacterAnimationDefinition(store, output.id));
    CHECK(animation->animation.file ==
          VS::test_support::Required(content::DecodeSeqFile(
              std::as_bytes(std::span(bytes)), event_lengths)));
    const auto& file = animation->animation.file;
    const auto valid = content::ValidateSeqBank(file.bank, file.bones);
    INFO(ErrorOf(valid));
    CHECK(valid.has_value());
  }
}

TEST_CASE("Stable-ID model producers preserve the complete extracted corpus",
          "[content-models][model-definitions][extract]") {
  const auto models = ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::OpenShared(models->parent_path().parent_path())
              .has_value());
  const auto* store = content::DataStore::Get();
  if (store == nullptr || store->Conversions() == nullptr) {
    FAIL("missing model conversion manifest");
  }
  const auto events = VS::test_support::ExtractedEventLengths(*models);
  std::size_t bodies = 0;
  std::size_t banks = 0;
  for (const auto& output : store->Conversions()->outputs) {
    if (!output.alias_of.empty()) continue;
    if (output.converter == content::kShpModelConverterName) {
      ++bodies;
    } else if (output.converter == content::kSeqAnimationConverterName) {
      ++banks;
    } else {
      continue;
    }
    CheckTypedModelOutput(*store, output, events);
  }
  CHECK(bodies == kExtractedModelCount);
  CHECK(banks ==
        std::ranges::count_if(
            store->Entries(), [](const content::DataStore::Entry& entry) {
              return entry.form == "raw" &&
                     entry.path.ends_with(content::kSeqExtension);
            }));
}

// Checks that each set entry the production reader returns has its skeleton
// contract and the registered actor models it animates; returns how many it
// binds.
std::size_t CheckTypedSetBindings(const content::ConversionManifest& manifest,
                                  const content::AnimationSetDocument& set) {
  std::size_t bound = 0;
  for (const content::AnimationSetEntry& entry : set.entries) {
    CAPTURE(entry.source_selector.value_or(0xFFFF));
    CHECK(entry.skeleton.size() == entry.animation.bones);
    if (entry.actor_models.empty()) {
      FAIL_CHECK("entry animates no actor model");
      continue;
    }
    for (const content::AnimationSetActorModel& model : entry.actor_models) {
      CAPTURE(model.model_id);
      CHECK(manifest.Find(model.model_id) != nullptr);
      CHECK(content::FindAnimationSetEntry(set, model.legacy_model_id) ==
            &entry);
      ++bound;
    }
  }
  return bound;
}

// Checks one converted set against its source file; returns how many actor
// models it binds.
std::size_t CheckTypedSetOutput(const content::DataStore& store,
                                const content::ConversionOutput& output,
                                std::span<const std::uint8_t> events) {
  CAPTURE(output.id);
  const auto* entry = store.Find(output.source);
  if (entry == nullptr) FAIL("missing source entry");
  const auto bytes = VS::test_support::Required(store.ReadAll(*entry));
  const auto set = VS::test_support::Required(
      content::LoadAnimationSetDefinition(store, output.id));
  CHECK(set->source == output.source);
  CHECK(VS::test_support::Required(content::AnimationSetSourceFileOf(*set)) ==
        VS::test_support::Required(
            content::DecodeEsqFile(std::as_bytes(std::span(bytes)), events)));
  return CheckTypedSetBindings(*store.Conversions(), *set);
}

TEST_CASE("Typed shared sets preserve every extracted ESQ association",
          "[content-models][esq][model-definitions][extract]") {
  constexpr std::size_t kExtractedSets = 97;
  const auto models = ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::OpenShared(models->parent_path().parent_path())
              .has_value());
  const auto* store = content::DataStore::Get();
  if (store == nullptr || store->Conversions() == nullptr) {
    FAIL("missing set conversion manifest");
  }
  const auto events = VS::test_support::ExtractedEventLengths(*models);
  std::size_t sets = 0;
  std::size_t bound = 0;
  for (const auto& output : store->Conversions()->outputs) {
    if (output.converter != content::kEsqAnimationSetConverterName ||
        !output.alias_of.empty()) {
      continue;
    }
    bound += CheckTypedSetOutput(*store, output, events);
    ++sets;
  }
  CHECK(sets == kExtractedSets);
  CHECK(bound >= sets);
}

// --- ETM actor effect texture sheets.

constexpr std::string_view kSheetPath = "OBJ/E001.ETM";
constexpr std::string_view kSheetDirectory = "untitled-001";
// The id the sheet's disc path suggests, kept as an alias.
constexpr std::string_view kLegacySheetId = "actor-texture.obj.e001";
// BATTLE.PRG's sheet tables and the set offsets beside the set sector counts
// (EtmConversion.cpp): each entry's first sector, from the first sector of
// its kind, and its sector count.
constexpr std::size_t kSheetOffsetsAt = 0x803B0;
constexpr std::size_t kSheetSectorsAt = 0x80490;
constexpr std::size_t kSetOffsetsAt = 0x80260;
constexpr std::uint32_t kSheetFirstSector = 104351;
// The sheet is one sector, so the set follows it.
constexpr std::uint32_t kSetOffset = kSheetFirstSector + 1 - kSetFirstSector;
constexpr std::int32_t kFourBitModel = 0x51;
// The lender's two lines, then the 4-bit model's, then the borrower's.
constexpr std::size_t kSheetLines = 4;
constexpr std::uint8_t kFourBitRow = 2;
constexpr std::uint8_t kBorrowerRow = 3;
// SampleShp's palette rows hold 4 entries; the borrower's line uses index 9.
constexpr std::size_t kSamplePaletteEntries = 4;
constexpr std::uint16_t kPastPaletteIndex = 9;
constexpr unsigned kNibbleBits = 4;
constexpr unsigned kByteBits = 8;
constexpr std::size_t kExtractedSheetCount = 80;
// Each of the sample's three regions is a PNG and its sidecar.
constexpr std::size_t kSheetRegionFiles = 6;

// Indices within SampleShp's palette, at each line's model's depth.
content::EtmSheet SampleSheet() {
  content::EtmSheet sheet;
  for (std::size_t line = 0; line < kSheetLines; ++line) {
    const unsigned bits = line == kFourBitRow ? kNibbleBits : kByteBits;
    for (std::size_t word = 0; word < content::kEtmLineWords; ++word) {
      std::size_t value = 0;
      for (unsigned pixel = 0; pixel * bits < content::kHalfwordBits; ++pixel) {
        value |= ((word + line + pixel) % kSamplePaletteEntries)
                 << (pixel * bits);
      }
      sheet.words.push_back(static_cast<std::uint16_t>(value));
    }
  }
  sheet.words.at(kBorrowerRow * content::kEtmLineWords) =
      static_cast<std::uint16_t>(kPastPaletteIndex << kByteBits);
  return sheet;
}

Bytes EncodedSheet(const content::EtmSheet& sheet) {
  auto bytes = content::EncodeEtmFile(sheet);
  INFO(ErrorOf(bytes));
  REQUIRE(bytes.has_value());
  return *std::move(bytes);
}

// The borrower's, lender's and 4-bit model's texture rows, out of row order.
content::EsqFile SheetSet() {
  const auto entry = [](std::int32_t model, std::uint8_t row) {
    return content::EsqEntry{.selector = static_cast<std::uint16_t>(model),
                             .texture_row = row,
                             .animation = SetAnimation()};
  };
  return {.entries = {entry(kSampleBorrower, kBorrowerRow),
                      entry(kSampleLender, 0),
                      entry(kFourBitModel, kFourBitRow)}};
}

struct SheetSectors {
  std::uint8_t sheet = 1;
  std::uint8_t set = 1;
};

// A BATTLE.PRG of the tables alone: entry kSampleSet names the sheet at the
// first sheet sector and the set after it.
Bytes SheetProgram(SheetSectors sectors = {}) {
  Bytes program = TablesProgram();
  program.at(kSheetSectorsAt + kSampleSet) = std::byte{sectors.sheet};
  program.at(kSetSectorsAt + kSampleSet) = std::byte{sectors.set};
  const std::size_t set_offset_at = kSetOffsetsAt + (kSampleSet * 2);
  program.at(set_offset_at) = static_cast<std::byte>(kSetOffset);
  program.at(set_offset_at + 1) =
      static_cast<std::byte>(kSetOffset >> kByteBits);
  CHECK(program.at(kSheetOffsetsAt + (kSampleSet * 2)) == std::byte{0});
  return program;
}

// The sheet, first so that it starts at the first sheet sector, the set, the
// three models and `program`.
std::vector<extract::SourceFile> SheetSources(
    const Bytes& sheet, const content::EsqFile& set = SheetSet(),
    Bytes program = SheetProgram()) {
  const Bytes set_bytes = EncodedSet(set);
  REQUIRE(sheet.size() <= ModelRoot::kSectorBytes);
  REQUIRE(set_bytes.size() <= ModelRoot::kSectorBytes);
  return {{.path = std::string(kSheetPath), .bytes = sheet},
          {.path = std::string(kSetPath), .bytes = set_bytes},
          {.path = "OBJ/4F.SHP", .bytes = Encoded(SampleShp(false))},
          {.path = "OBJ/50.SHP", .bytes = Encoded(BorrowingShp())},
          {.path = "OBJ/51.SHP", .bytes = Encoded(SampleShp(true))},
          {.path = std::string(extract::kBattleProgramPath),
           .bytes = std::move(program)}};
}

auto LoadSheet(const fs::path& root, const content::ConvertedModelRead& read) {
  return LoadModel(root, read, content::LoadConvertedActorTexture);
}

fs::path SheetDirectory(const ModelRoot& root) {
  return root.Root() / fs::path(content::kActorTextureDirectory) /
         kSheetDirectory;
}

content::ImageDocument LoadRegion(const ModelRoot& root,
                                  std::string_view model) {
  auto document = content::LoadImageFiles(SheetDirectory(root), model);
  INFO(ErrorOf(document));
  REQUIRE(document.has_value());
  return *std::move(document);
}

// Applies `edit` to the region image of `model` and writes its files again.
void EditRegion(const ModelRoot& root, std::string_view model,
                const std::function<void(content::ImageDocument&)>& edit) {
  content::ImageDocument document = LoadRegion(root, model);
  edit(document);
  const auto files = extract::EncodeImageFiles(document, model);
  INFO(ErrorOf(files));
  REQUIRE(files.has_value());
  for (const content::ImageFile& file : *files) {
    WriteFile(SheetDirectory(root) / file.name, file.bytes);
  }
}

std::vector<std::string> RolesOf(const content::ImageDocument& document) {
  std::vector<std::string> roles;
  for (const content::ImageDependency& dependency :
       document.provenance.dependencies) {
    roles.push_back(std::format("{} {}", dependency.source, dependency.role));
  }
  return roles;
}

// The sheet's output: a folder of region images, depending on BATTLE.PRG, the
// set and the models.
void CheckSheetOutput(const ModelRoot& root) {
  const auto manifest = content::LoadConversionManifest(root.Root());
  INFO(ErrorOf(manifest));
  if (!manifest || !*manifest) {
    FAIL("no manifest.json");
    return;
  }
  const std::vector<content::ConversionOutput>& outputs = (*manifest)->outputs;
  const auto output =
      std::ranges::find_if(outputs, [](const content::ConversionOutput& entry) {
        return entry.source == kSheetPath && entry.alias_of.empty();
      });
  REQUIRE(output != outputs.end());
  CHECK(output->id == "actor-texture.untitled-001");
  const auto alias = std::ranges::find(outputs, kLegacySheetId,
                                       &content::ConversionOutput::id);
  REQUIRE(alias != outputs.end());
  CHECK(alias->alias_of == output->id);
  std::vector<std::string> files = output->files;
  std::ranges::sort(files);
  CHECK(files == std::vector<std::string>{
                     "textures/actors/untitled-001/untitled-079.image.json",
                     "textures/actors/untitled-001/untitled-079.png",
                     "textures/actors/untitled-001/untitled-080.image.json",
                     "textures/actors/untitled-001/untitled-080.png",
                     "textures/actors/untitled-001/untitled-081.image.json",
                     "textures/actors/untitled-001/untitled-081.png"});
  std::vector<std::string> dependencies;
  for (const content::SourceDependency& dependency : output->dependencies) {
    dependencies.push_back(dependency.source);
  }
  CHECK(dependencies == std::vector<std::string>{"BATTLE/BATTLE.PRG",
                                                 "OBJ/4F.SHP", "OBJ/50.SHP",
                                                 "OBJ/51.SHP", "OBJ/E001.ESQ"});
}

// Each region is its model's lines at its depth, previewed with its model's
// own palette.
void CheckOwnedRegionImages(const ModelRoot& root) {
  const content::ImageDocument lender = LoadRegion(root, "untitled-079");
  CHECK(lender.id == "image.actor-texture.untitled-001.untitled-079");
  CHECK(lender.image.depth == content::ImageDepth::kIndexed8);
  CHECK(lender.image.height == kFourBitRow);
  CHECK(lender.provenance.offset == content::kEtmHeaderBytes);
  CHECK(lender.provenance.note.empty());
  CHECK(RolesOf(lender) == std::vector<std::string>{"BATTLE/BATTLE.PRG table",
                                                    "OBJ/4F.SHP texture",
                                                    "OBJ/E001.ESQ binding"});
  const content::ImageDocument four_bit = LoadRegion(root, "untitled-081");
  CHECK(four_bit.image.depth == content::ImageDepth::kIndexed4);
  CHECK(four_bit.image.width ==
        content::kEtmLineWords *
            content::PixelsPerHalfword(content::ImageDepth::kIndexed4));
  CHECK(four_bit.provenance.preview_palette ==
        content::PreviewPalette{
            .image = "image.character.untitled-081", .row = 0, .entry = 0});
}

// A model borrowing another's texture is previewed with the lender's palette,
// padded past its end with a note.
void CheckBorrowedRegionImage(const ModelRoot& root) {
  const content::ImageDocument borrower = LoadRegion(root, "untitled-080");
  CHECK(borrower.image.depth == content::ImageDepth::kIndexed8);
  CHECK(borrower.provenance.offset ==
        content::kEtmHeaderBytes + (kBorrowerRow * content::kEtmLineBytes));
  CHECK(borrower.provenance.preview_palette ==
        content::PreviewPalette{
            .image = "image.character.untitled-079", .row = 0, .entry = 0});
  CHECK(borrower.image.PaletteEntries() == kPastPaletteIndex + 1U);
  CHECK(borrower.provenance.note.contains(
      "past the 4 entries of OBJ/4F.SHP's palette"));
  CHECK(RolesOf(borrower) ==
        std::vector<std::string>{"BATTLE/BATTLE.PRG table",
                                 "OBJ/4F.SHP preview palette",
                                 "OBJ/50.SHP texture", "OBJ/E001.ESQ binding"});
}

// An edit to a region's PNG survives a rerun and changes the bytes the sheet
// loads as.
void CheckEditedSheetLoads(const ModelRoot& root) {
  EditRegion(root, "untitled-079", [](content::ImageDocument& document) {
    document.image.indices.front() = 1;
  });
  CHECK(root.Convert().actor_textures.unchanged == 1);
  content::EtmSheet edited = SampleSheet();
  edited.words.front() = static_cast<std::uint16_t>(edited.words.front() | 1U);
  CHECK(LoadSheet(root.Root(), root.Read(0)) == EncodedSheet(edited));
}

// Regions that no longer follow one another, one from another source, one at
// a depth its model does not draw and a read no sheet matches are refused.
void CheckRefusedSheetLoads(const ModelRoot& root) {
  const content::ImageDocument four_bit = LoadRegion(root, "untitled-081");
  EditRegion(root, "untitled-081", [](content::ImageDocument& document) {
    document.image.depth = content::ImageDepth::kIndexed8;
    document.image.width /= 2;
    document.image.indices.resize(document.image.width);
  });
  CHECK(ErrorOf(LoadSheet(root.Root(), root.Read(0))) ==
        "image.actor-texture.untitled-001.untitled-081 is 8 bits deep, but its "
        "model draws its texture at "
        "4 bits");
  EditRegion(root, "untitled-081",
             [&](content::ImageDocument& document) { document = four_bit; });
  EditRegion(root, "untitled-079", [](content::ImageDocument& document) {
    document.image.height = 1;
    document.image.indices.resize(document.image.width);
  });
  CHECK(ErrorOf(LoadSheet(root.Root(), root.Read(0))) ==
        "image.actor-texture.untitled-001.untitled-081 starts at byte 0x104; "
        "the regions before it end at "
        "0x84");
  EditRegion(root, "untitled-081", [](content::ImageDocument& document) {
    document.provenance.source_sha256 = std::string(64, 'a');
  });
  CHECK(ErrorOf(LoadSheet(root.Root(), root.Read(0))) ==
        "OBJ/E001.ETM does not match its conversion manifest");
  CHECK(ErrorOf(LoadSheet(root.Root(),
                          {.lba = 1, .rounded_size = 0, .event_lengths = {}}))
            .contains("no extracted .ETM file matches LBA 1"));
}

TEST_CASE("ETM sheets decode and encode strictly", "[content-models][etm]") {
  const content::EtmSheet sheet = SampleSheet();
  const Bytes bytes = EncodedSheet(sheet);
  CHECK(bytes.size() ==
        content::kEtmHeaderBytes + (kSheetLines * content::kEtmLineBytes));
  CHECK(content::DecodeEtmFile(bytes) == sheet);
  Bytes marker = bytes;
  marker.front() = std::byte{0};
  CHECK(ErrorOf(content::DecodeEtmFile(marker)) ==
        "the marker is 0x3000, not 0x3045");
  Bytes tall = bytes;
  tall.at(2) = std::byte{1};
  tall.at(3) = std::byte{1};
  CHECK(ErrorOf(content::DecodeEtmFile(tall)) ==
        "the sheet is 257 lines high; it must be 1 to 256");
  CHECK(ErrorOf(content::DecodeEtmFile(std::span(bytes).first(3))) ==
        "the file is 3 bytes; the header is 4");
  CHECK(ErrorOf(
            content::DecodeEtmFile(std::span(bytes).first(bytes.size() - 1))) ==
        "the file is 515 bytes; a sheet 4 lines high is 516");
  content::EtmSheet ragged = sheet;
  ragged.words.pop_back();
  CHECK(ErrorOf(content::EncodeEtmFile(ragged)) ==
        "the sheet holds 255 halfwords, which is not whole lines of 64");
  CHECK(ErrorOf(content::EncodeEtmFile({})) ==
        "the sheet is 0 lines high; it must be 1 to 256");
}

// Every file under `directory`, by its path relative to it.
std::map<std::string, Bytes> FilesUnder(const fs::path& directory) {
  std::map<std::string, Bytes> files;
  for (const auto& entry : fs::recursive_directory_iterator(directory)) {
    if (!entry.is_regular_file()) continue;
    files.emplace(fs::relative(entry.path(), directory).generic_string(),
                  ReadModel(entry.path()));
  }
  return files;
}

TEST_CASE(
    "ETM sheets convert to region PNGs that load as their bytes, edits "
    "included",
    "[content-models][etm]") {
  const Bytes sheet = EncodedSheet(SampleSheet());
  const ModelRoot root(SheetSources(sheet), kSheetFirstSector);
  CHECK(root.Convert().actor_textures.converted == 1);
  CheckSheetOutput(root);
  CheckOwnedRegionImages(root);
  CheckBorrowedRegionImage(root);
  CHECK(LoadSheet(root.Root(), root.Read(0)) == sheet);
  const ModelRoot again(SheetSources(sheet), kSheetFirstSector);
  CHECK(again.Convert().actor_textures.converted == 1);
  const std::map<std::string, Bytes> files = FilesUnder(SheetDirectory(root));
  CHECK(files.size() == kSheetRegionFiles);
  CHECK(FilesUnder(SheetDirectory(again)) == files);
  CHECK(root.Convert().actor_textures.unchanged == 1);
  CheckEditedSheetLoads(root);
  CheckRefusedSheetLoads(root);
}

TEST_CASE("ESQ repair rebuilds one missing set without changing its neighbour",
          "[content-models][esq][model-repair]") {
  using VS::test_support::Required;
  constexpr std::size_t kNextSet = kSampleSet + 1;
  auto program = SetProgram();
  program.at(kSetOffsetsAt + kNextSet * sizeof(std::uint16_t)) = std::byte{1};
  program.at(kSetSectorsAt + kNextSet) = std::byte{1};
  auto set = SampleSet();
  const auto bytes = EncodedSet(set);
  REQUIRE(bytes.size() <= ModelRoot::kSectorBytes);
  auto sources = SetSources(bytes, std::move(program));
  sources.insert(sources.begin() + 1,
                 extract::SourceFile{.path = "OBJ/E002.ESQ", .bytes = bytes});
  const ModelRoot root(sources, kSetFirstSector);
  REQUIRE(root.Convert().animation_sets.converted == 2);
  CheckSetOutput(root);
  const auto other = AliasedModelFiles(root, "animation-set.untitled-002");
  REQUIRE(other.size() == 1);
  const auto original = ConvertedFiles(root.Root());
  EditSet(root, [](auto& json) {
    json.at("entries").back().at("source_texture_row") = kEditedRow;
  });
  set.entries.back().texture_row = kEditedRow;
  const auto store = Required(content::DataStore::LoadResources(root.Root()));
  REQUIRE(content::LoadConvertedAnimationSet(*store, root.Read(0)) ==
          EncodedSet(set));
  CheckModelRepair(root, original, other.front(),
                   extract::ConvertDiscAnimationSets, true);
}

TEST_CASE("ETM repair preserves edited pixels across all three actor regions",
          "[content-models][etm][model-repair]") {
  using VS::test_support::Required;
  auto sheet = SampleSheet();
  const ModelRoot root(SheetSources(EncodedSheet(sheet)), kSheetFirstSector);
  REQUIRE(root.Convert().actor_textures.converted == 1);
  const auto files = AliasedModelFiles(root, "actor-texture.untitled-001");
  REQUIRE(files.size() == kSheetRegionFiles);
  const auto missing = GENERATE_COPY(Catch::Generators::from_range(files));
  const auto original = ConvertedFiles(root.Root());
  const bool borrower = missing.ends_with(kLenderImageUri);
  EditRegion(root, borrower ? kBorrowerStem : kLenderStem,
             [](auto& document) { document.image.indices.front() = 1; });
  auto& word =
      sheet.words.at(borrower ? kBorrowerRow * content::kEtmLineWords : 0);
  word = static_cast<std::uint16_t>(word | 1U);
  const auto store = Required(content::DataStore::LoadResources(root.Root()));
  REQUIRE(content::LoadConvertedActorTexture(*store, root.Read(0)) ==
          EncodedSheet(sheet));
  CheckModelRepair(root, original, missing, extract::ConvertDiscActorTextures);
}

constexpr std::string_view kSceneEvent = "EVENT/0004.EVT";

std::vector<extract::SourceFile> SceneSources(std::size_t event_bytes) {
  auto program = SheetProgram();
  program.resize(extract::kScriptLengthsAt + extract::kScriptOpcodeCount);
  program.at(extract::kScriptLengthsAt + 0x3A) = std::byte{4};
  program.at(extract::kScriptLengthsAt + 0xFF) = std::byte{1};
  auto sources =
      SheetSources(EncodedSheet(SampleSheet()), SheetSet(), std::move(program));
  sources.push_back(
      {.path = std::string(kSceneEvent), .bytes = Bytes(event_bytes)});
  return sources;
}

void CheckOccupiedSet(const ModelRoot& root, const fs::path& target) {
  WriteFile(target, Bytes{std::byte{1}});
  const auto before = ConvertedFiles(root.Root());
  CHECK(ErrorOf(extract::UpgradeSceneSetIds(root.Root()))
            .contains("refusing to replace"));
  CHECK(ConvertedFiles(root.Root()) == before);
  REQUIRE(fs::remove(target));
}

TEST_CASE("A direct scene load moves the edited sheet and set together",
          "[content-models][animation-set-naming][etm][esq]") {
  using VS::test_support::Required;
  constexpr std::array kCode{std::byte{0x3A}, std::byte{kSampleSet},
                             std::byte{0}, std::byte{0}, std::byte{0xFF}};
  content::EventScript script;
  script.instructions =
      Required(content::DecodeEventCode(kCode, kSceneEvent)).instructions;
  const auto bytes =
      Required(content::EncodeEventScriptBytes(script, nullptr, kSceneEvent));
  const auto sources = SceneSources(bytes.size());
  const ModelRoot root(sources, kSheetFirstSector);
  REQUIRE(root.Convert().animation_sets.converted == 1);
  EditRegion(root, kLenderStem, [](content::ImageDocument& document) {
    document.image.indices.front() = 1;
  });
  WriteFile(root.Root() / "disc" / kSceneEvent, bytes);
  const auto target = root.Root() / content::kAnimationSetDirectory /
                      "scene-manor-standoff.json";
  CheckOccupiedSet(root, target);
  const auto before = ReadModel(target.parent_path() / kSetFile);
  REQUIRE(Required(extract::UpgradeSceneSetIds(root.Root())) > 0);
  CHECK(ReadModel(target) == before);
  const auto region = Required(content::LoadImageFiles(
      SheetDirectory(root).parent_path() / "scene-manor-standoff",
      kLenderStem));
  CHECK(region.id == "image.actor-texture.scene-manor-standoff.untitled-079");
  CHECK(region.image.indices.front() == 1);
  CHECK(Required(extract::UpgradeSceneSetIds(root.Root())) == 0);
}

// A sample region as etm-png 1 named it: its file stem in the sheet's
// directory (E001/4F.png) and its image id's last part.
struct LegacyRegion {
  std::string_view model;
  std::string_view file;
  std::string_view id;
};
constexpr std::uint32_t kLegacyEtmTextureVersion = 1;

// Gives `root`'s sheet output back the id and region files its disc path
// suggests (actor-texture.obj.e001, textures/actors/E001/4F.png), as etm-png
// 1 wrote them, and names it so in the request table.
void WriteDiscPathSheetIds(const ModelRoot& root) {
  const std::array regions{
      LegacyRegion{.model = kLenderStem, .file = "4F", .id = "4f"},
      LegacyRegion{.model = kBorrowerStem, .file = "50", .id = "50"},
      LegacyRegion{.model = kFourBitStem, .file = "51", .id = "51"}};
  auto manifest =
      VS::test_support::Required(content::LoadConversionManifest(root.Root()));
  REQUIRE(manifest.has_value());
  if (!manifest) return;
  std::erase_if(manifest->outputs, [](const content::ConversionOutput& alias) {
    return alias.converter == content::kEtmTextureConverterName &&
           !alias.alias_of.empty();
  });
  TextRenames renames;
  TextRenames files;
  for (const LegacyRegion& region : regions) {
    renames.emplace_back(
        std::format("image.actor-texture.{}.{}", kSheetDirectory, region.model),
        std::format("image.obj.e001.{}", region.id));
    files.emplace_back(std::format("{}/{}.", kSheetDirectory, region.model),
                       std::format("E001/{}.", region.file));
  }
  // After the regions, whose ids hold the sheet's.
  renames.emplace_back("actor-texture.untitled-001", kLegacySheetId);
  RewriteConvertedTexts(root.Root(), renames);
  for (content::ConversionOutput& output : manifest->outputs) {
    if (output.converter != content::kEtmTextureConverterName) continue;
    output.id = kLegacySheetId;
    for (std::string& file : output.files) {
      for (const auto& [from, to] : files) {
        if (const std::size_t at = file.find(from); at != std::string::npos) {
          file.replace(at, from.size(), to);
        }
      }
    }
  }
  manifest->converters[std::string(content::kEtmTextureConverterName)] =
      kLegacyEtmTextureVersion;
  REQUIRE(extract::WriteConversionManifest(root.Root(), *manifest).has_value());
  const fs::path textures =
      root.Root() / fs::path(content::kActorTextureDirectory);
  fs::create_directories(textures / "E001");
  for (const auto& [from, to] : files) {
    for (const std::string_view suffix : {"png", "image.json"}) {
      fs::rename(textures / std::format("{}{}", from, suffix),
                 textures / std::format("{}{}", to, suffix));
    }
  }
  fs::remove(SheetDirectory(root));
}

// The sample root, its lender's region edited, converted then written back as
// etm-png 1 wrote it; the files the conversion wrote.
std::map<std::string, Bytes, std::less<>> WriteEditedLegacySheet(
    const ModelRoot& root) {
  REQUIRE(root.Convert().actor_textures.converted == 1);
  EditRegion(root, kLenderStem, [](content::ImageDocument& document) {
    document.image.indices.front() = 1;
  });
  auto converted = ConvertedFiles(root.Root());
  WriteDiscPathSheetIds(root);
  REQUIRE(fs::exists(root.Root() / "textures/actors/E001/4F.png"));
  REQUIRE(ConvertedFiles(root.Root()) != converted);
  return converted;
}

TEST_CASE(
    "Authoring gives disc-numbered sheets and regions their set and model "
    "names, edits included",
    "[content-models][etm][texture-naming]") {
  const ModelRoot root(SheetSources(EncodedSheet(SampleSheet())),
                       kSheetFirstSector);
  const auto converted = WriteEditedLegacySheet(root);
  const fs::path legacy = root.Root() / "textures/actors/E001";
  const bool interrupted = GENERATE(false, true);
  if (interrupted) {
    // A run that moved one file but published nothing else.
    fs::create_directories(SheetDirectory(root));
    fs::rename(legacy / "4F.png", SheetDirectory(root) / "untitled-079.png");
  }

  const auto upgraded =
      VS::test_support::Required(extract::UpgradeActorTextureIds(root.Root()));
  // Six region files (three sidecars renamed), the requests and the manifest.
  CHECK(upgraded.written == (interrupted ? 7U : 8U));
  // The upgraded files are the files a conversion writes, the edit included
  // and the old id kept as an alias.
  CHECK(ConvertedFiles(root.Root()) == converted);
  CHECK_FALSE(fs::exists(legacy));
  CHECK(VS::test_support::Required(extract::UpgradeActorTextureIds(root.Root()))
            .written == 0);
  const auto reports = root.Convert();
  CHECK(reports.actor_textures.unchanged == 1);
  CHECK(reports.animation_set_requests.unchanged == 1);
  CHECK(ConvertedFiles(root.Root()) == converted);
}

TEST_CASE("Sheet renames roll back pixels, sidecars and the request table",
          "[content-models][etm][texture-naming][rename-transaction]") {
  using VS::test_support::Required;
  const ModelRoot root(SheetSources(EncodedSheet(SampleSheet())),
                       kSheetFirstSector);
  const auto converted = WriteEditedLegacySheet(root);
  const auto legacy = root.Root() / "textures/actors/E001";
  auto locked = root.Root() / "manifest.json";
  const bool interrupted = GENERATE(false, true);
  if (interrupted) {
    // The old upgrader moved the file but never edited its image ID.
    fs::create_directories(SheetDirectory(root));
    locked = SheetDirectory(root) / "untitled-081.image.json";
    fs::rename(legacy / "51.image.json", locked);
  }
  CheckLockedRename(root, locked, extract::UpgradeActorTextureIds);
  CHECK(Required(extract::UpgradeActorTextureIds(root.Root())).written == 8);
  CheckRepairFiles(root, converted);
  CHECK_FALSE(fs::exists(legacy));
  CHECK(Required(extract::UpgradeActorTextureIds(root.Root())).written == 0);
}

const content::DataStore& OpenTextureStore(const ModelRoot& root) {
  REQUIRE(root.Convert().actor_textures.converted == 1);
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const auto* store = content::DataStore::Get();
  if (store == nullptr) throw std::logic_error("no texture test store");
  return *store;
}

const content::ActorTextureRegionDefinition& TextureRegion(
    const content::ActorTextureDefinition& definition, std::string_view id) {
  const auto found = std::ranges::find_if(
      definition.regions,
      [&](const auto& region) { return region.image->id == id; });
  if (found == definition.regions.end()) {
    throw std::logic_error("missing texture test region");
  }
  return *found;
}

void AuthorFourBitLender(const ModelRoot& root,
                         const content::DataStore& store) {
  auto lender =
      *VS::test_support::Required(content::LoadCharacterModelDefinition(
          store, "model.character.untitled-079"));
  lender.shp = SampleShp(true);
  lender.shp.sequence.clear();
  lender.shp.sound.clear();
  WriteCharacterGeometry(root, lender);
  auto borrower =
      *VS::test_support::Required(content::LoadCharacterModelDefinition(
          store, "model.character.untitled-080"));
  borrower.shp = lender.shp;
  borrower.shp.texture.reset();
  borrower.shp.lender = kSampleLender;
  borrower.lender_texture = content::ShpUvScale(lender);
  WriteCharacterGeometry(root, borrower, kBorrowerStem);
  const auto directory = root.Root() / content::kShpModelDirectory;
  auto image = VS::test_support::Required(
      content::LoadImageFiles(directory, kLenderStem));
  image.image.depth = content::ImageDepth::kIndexed4;
  if (!borrower.lender_texture) {
    throw std::logic_error("no test lender dimensions");
  }
  image.image.width = borrower.lender_texture->width;
  image.image.height = borrower.lender_texture->height;
  image.image.indices.assign(
      std::size_t{image.image.width} * image.image.height, 1);
  const auto files =
      VS::test_support::Required(extract::EncodeImageFiles(image, kLenderStem));
  REQUIRE(extract::WriteImageFiles(directory, files).has_value());
  for (const auto* model : {"untitled-079", "untitled-080"}) {
    EditRegion(root, model, [](content::ImageDocument& region) {
      region.image.depth = content::ImageDepth::kIndexed4;
      region.image.width *= 2;
      region.image.indices.assign(
          std::size_t{region.image.width} * region.image.height, 1);
    });
  }
}

TEST_CASE("Native actor regions use their current borrowed texture depth",
          "[content-models][etm][native-actor-textures]") {
  const ModelRoot root(SheetSources(EncodedSheet(SampleSheet())),
                       kSheetFirstSector);
  content::DataStore::ScopedOverride restore;
  const auto& store = OpenTextureStore(root);
  AuthorFourBitLender(root, store);
  const auto loaded = VS::test_support::Required(
      content::LoadActorTextureDefinition(store, "actor-texture.untitled-001"));
  const auto& borrower =
      TextureRegion(*loaded, "image.actor-texture.untitled-001.untitled-080");
  CHECK(borrower.model->id == "model.character.untitled-080");
  CHECK(borrower.texture->id == "model.character.untitled-079");
  CHECK(borrower.image->image.depth == content::ImageDepth::kIndexed4);
  if (!borrower.texture->shp.texture) {
    FAIL("no resolved test texture");
    return;
  }
  CHECK_FALSE(borrower.texture->shp.texture->Is8Bit());
}

TEST_CASE("Native actor texture snapshots accept independent region edits",
          "[content-models][etm][native-actor-textures]") {
  const ModelRoot root(SheetSources(EncodedSheet(SampleSheet())),
                       kSheetFirstSector);
  std::shared_ptr<const content::ActorTextureDefinition> original;
  {
    content::DataStore::ScopedOverride restore;
    const auto& store = OpenTextureStore(root);
    original = VS::test_support::Required(content::LoadActorTextureDefinition(
        store, "actor-texture.untitled-001"));
    CHECK(TextureRegion(*original,
                        "image.actor-texture.untitled-001.untitled-079")
              .model->id == kLenderId);
    EditRegion(root, "untitled-079", [](content::ImageDocument& document) {
      document.image.height = content::kEtmMaxHeight + 1;
      document.image.indices.assign(
          std::size_t{document.image.width} * document.image.height, 1);
    });
    const auto edited =
        VS::test_support::Required(content::LoadActorTextureDefinition(
            store, "actor-texture.untitled-001"));
    const auto& image =
        TextureRegion(*edited, "image.actor-texture.untitled-001.untitled-079")
            .image;
    CHECK(image->image.height == content::kEtmMaxHeight + 1);
    CHECK(image->image.indices.back() == 1);
    CHECK_FALSE(LoadSheet(root.Root(), root.Read(0)).has_value());
  }
  REQUIRE(original);
  const auto& image =
      TextureRegion(*original, "image.actor-texture.untitled-001.untitled-079")
          .image;
  CHECK(image->image.height == kFourBitRow);
  CHECK(image->image.indices.front() == 0);
}

TEST_CASE("Native actor textures refuse invalid region identities and depth",
          "[content-models][etm][native-actor-textures]") {
  const ModelRoot root(SheetSources(EncodedSheet(SampleSheet())),
                       kSheetFirstSector);
  content::DataStore::ScopedOverride restore;
  const auto& store = OpenTextureStore(root);
  std::string_view id = "actor-texture.untitled-001";
  std::string_view error;
  SECTION("missing registration") {
    id = "actor-texture.missing";
    error = "not a registered etm-png output";
  }
  SECTION("source mismatch") {
    EditRegion(root, "untitled-079", [](content::ImageDocument& image) {
      image.provenance.source_sha256 = std::string(64, 'b');
    });
    error = "does not match its conversion manifest";
  }
  SECTION("duplicate region identity") {
    EditRegion(root, "untitled-081", [](content::ImageDocument& image) {
      image.id = "image.actor-texture.untitled-001.untitled-079";
    });
    error = "repeats region image.actor-texture.untitled-001.untitled-079";
  }
  SECTION("incompatible model depth") {
    EditRegion(root, "untitled-081", [](content::ImageDocument& image) {
      image.image.depth = content::ImageDepth::kIndexed8;
      image.image.width /= 2;
      image.image.indices.resize(image.image.width);
    });
    error = "its model draws its texture at 4 bits";
  }
  const auto loaded = content::LoadActorTextureDefinition(store, id);
  REQUIRE_FALSE(loaded.has_value());
  CHECK(loaded.error().contains(error));
}

TEST_CASE("Native actor textures refuse unresolved or ambiguous models",
          "[content-models][etm][native-actor-textures]") {
  const ModelRoot root(SheetSources(EncodedSheet(SampleSheet())),
                       kSheetFirstSector);
  content::DataStore::ScopedOverride restore;
  const auto& store = OpenTextureStore(root);
  const auto lender = LoadRegion(root, "untitled-079");
  const auto dependency = std::ranges::find(lender.provenance.dependencies,
                                            content::kEtmRegionModelRole,
                                            &content::ImageDependency::role);
  if (dependency == lender.provenance.dependencies.end()) {
    FAIL("no test model dependency");
    return;
  }
  std::string_view error;
  SECTION("missing model") {
    EditRegion(root, "untitled-080", [](content::ImageDocument& image) {
      std::erase_if(image.provenance.dependencies, [](const auto& item) {
        return item.role == content::kEtmRegionModelRole;
      });
    });
    error = "names no model";
  }
  SECTION("unregistered dependency hash") {
    EditRegion(root, "untitled-080", [](content::ImageDocument& image) {
      for (auto& item : image.provenance.dependencies) {
        if (item.role == content::kEtmRegionModelRole) {
          item.source_sha256 = std::string(64, 'b');
        }
      }
    });
    error = "not registered at its source hash";
  }
  SECTION("two regions bind the same model") {
    EditRegion(root, "untitled-080", [&](content::ImageDocument& image) {
      for (auto& item : image.provenance.dependencies) {
        if (item.role == content::kEtmRegionModelRole) item = *dependency;
      }
    });
    error = "ambiguous regions for model model.character.untitled-079";
  }
  const auto loaded =
      content::LoadActorTextureDefinition(store, "actor-texture.untitled-001");
  REQUIRE_FALSE(loaded.has_value());
  CHECK(loaded.error().contains(error));
}

TEST_CASE("Native actor texture dependencies invalidate only future reads",
          "[content-models][etm][native-actor-textures]") {
  const auto sources = SheetSources(EncodedSheet(SampleSheet()));
  const ModelRoot root(sources, kSheetFirstSector);
  content::DataStore::ScopedOverride restore;
  const auto& store = OpenTextureStore(root);
  const auto original = VS::test_support::Required(
      content::LoadActorTextureDefinition(store, "actor-texture.untitled-001"));
  const auto& dependency = sources.at(1);
  const auto path = root.Root() / "disc" / dependency.path;
  if (GENERATE(false, true)) {
    REQUIRE(fs::remove(path));
  } else {
    auto changed = dependency.bytes;
    changed.front() ^= std::byte{1};
    WriteFile(path, changed);
  }
  CHECK_FALSE(
      content::LoadActorTextureDefinition(store, "actor-texture.untitled-001"));
  WriteFile(path, dependency.bytes);
  const auto restored = VS::test_support::Required(
      content::LoadActorTextureDefinition(store, "actor-texture.untitled-001"));
  CHECK(
      *TextureRegion(*original, "image.actor-texture.untitled-001.untitled-080")
           .image ==
      *TextureRegion(*restored, "image.actor-texture.untitled-001.untitled-080")
           .image);
}

// Why the actor texture converter refuses `sources`.
std::string SheetRefusal(const std::vector<extract::SourceFile>& sources) {
  const ModelRoot root(sources, kSheetFirstSector);
  return ErrorOf(extract::ConvertDiscActorTextures(root.Root(), false));
}

// The sources with the sample set changed by `change`.
std::vector<extract::SourceFile> ChangedSheetSet(
    const std::function<void(content::EsqFile&)>& change) {
  content::EsqFile set = SheetSet();
  change(set);
  return SheetSources(EncodedSheet(SampleSheet()), set);
}

TEST_CASE("Every ETM sheet needs its table entry, its set and its models",
          "[content-models][etm]") {
  struct Refused {
    std::vector<extract::SourceFile> sources;
    std::string_view error;
  };
  const Bytes sheet = EncodedSheet(SampleSheet());
  std::vector<extract::SourceFile> unlisted = SheetSources(sheet);
  unlisted.pop_back();
  std::vector<extract::SourceFile> no_model = SheetSources(sheet);
  std::erase_if(no_model, [](const extract::SourceFile& source) {
    return source.path == "OBJ/51.SHP";
  });
  Bytes marker = sheet;
  marker.front() = std::byte{0};
  const std::vector<Refused> refusals{
      {unlisted,
       "OBJ/E001.ETM needs BATTLE/BATTLE.PRG, which files.tsv does not list"},
      {SheetSources(sheet, SheetSet(), Bytes(kSheetSectorsAt)),
       "BATTLE/BATTLE.PRG is too short for its file tables"},
      {SheetSources(sheet, SheetSet(), SheetProgram({.sheet = 2, .set = 1})),
       "BATTLE/BATTLE.PRG: entry 1 names 2 sectors at LBA 104351, which is no "
       ".ETM files.tsv lists"},
      {SheetSources(sheet, SheetSet(), SheetProgram({.sheet = 0, .set = 1})),
       "OBJ/E001.ETM is named by no entry of BATTLE/BATTLE.PRG's sheet table"},
      {SheetSources(sheet, SheetSet(), SheetProgram({.sheet = 1, .set = 0})),
       "BATTLE/BATTLE.PRG: entry 1 names the sheet OBJ/E001.ETM but no set"},
      {SheetSources(marker), "OBJ/E001.ETM: the marker is 0x3000, not 0x3045"},
      {SheetSources(Bytes(sheet.begin(), sheet.end() - 1)),
       "OBJ/E001.ETM: the file is 515 bytes; a sheet 4 lines high is 516"},
      {no_model,
       "OBJ/E001.ESQ needs OBJ/51.SHP, which files.tsv does not list"},
      {ChangedSheetSet([](content::EsqFile& set) {
         set.entries.front().texture_row = kSheetLines;
       }),
       "OBJ/E001.ETM: OBJ/E001.ESQ gives model 80 line 4, past the sheet's 4 "
       "lines"},
      {ChangedSheetSet(
           [](content::EsqFile& set) { set.entries.at(1).texture_row = 1; }),
       "OBJ/E001.ETM: OBJ/E001.ESQ gives no model line 0"},
      {ChangedSheetSet(
           [](content::EsqFile& set) { set.entries.back().texture_row = 0; }),
       "the same line 0"},
  };
  for (const Refused& refused : refusals) {
    const std::string error = SheetRefusal(refused.sources);
    INFO(error);
    CHECK(error.contains(refused.error));
  }
}

using RequestsPtr = std::shared_ptr<const content::AnimationSetRequests>;
using RequestsResult = std::expected<RequestsPtr, std::string>;

// The request table of the store at `root`, opened afresh.
RequestsResult OpenRequests(const ModelRoot& root) {
  if (auto opened = content::DataStore::Open(root.Root()); !opened) {
    return std::unexpected(opened.error());
  }
  const auto* store = content::DataStore::Get();
  if (store == nullptr) return std::unexpected("no request test store");
  return content::LoadAnimationSetRequests(*store);
}

void WriteRequests(const ModelRoot& root,
                   const content::AnimationSetRequests& table) {
  const std::string text = content::FormatAnimationSetRequests(table);
  WriteFile(root.Root() / fs::path(content::kAnimationSetRequestsPath),
            std::as_bytes(std::span(text)));
}

// Why the request table refuses `table`.
std::string RequestRefusal(const ModelRoot& root,
                           const content::AnimationSetRequests& table) {
  WriteRequests(root, table);
  return ErrorOf(OpenRequests(root));
}

// The request the sample sources convert to.
content::AnimationSetRequests SampleRequests() {
  return {.requests = {{.legacy_request = kSampleSet,
                        .animation_set = std::string(kSetId),
                        .effect_texture = "actor-texture.untitled-001"}}};
}

TEST_CASE("Animation request repair writes only the missing table or schema",
          "[content-models][etm][animation-set-requests][model-repair]") {
  using VS::test_support::Required;
  const ModelRoot root(SheetSources(EncodedSheet(SampleSheet())),
                       kSheetFirstSector);
  REQUIRE(root.Convert().animation_set_requests.converted == 1);
  const auto original = ConvertedFiles(root.Root());
  const std::string missing(GENERATE(content::kAnimationSetRequestsPath,
                                     content::kAnimationSetRequestsSchemaPath));
  auto table = SampleRequests();
  if (missing == content::kAnimationSetRequestsSchemaPath) {
    table.requests.front().effect_texture.clear();
    WriteRequests(root, table);
  } else {
    const auto schema = root.Root() / content::kAnimationSetRequestsSchemaPath;
    auto bytes = ReadModel(schema);
    bytes.push_back(std::byte{'\n'});
    REQUIRE(content::ParseJsonText(bytes, "requests schema"));
    WriteFile(schema, bytes);
  }
  const auto store = Required(content::DataStore::LoadResources(root.Root()));
  REQUIRE(*Required(content::LoadAnimationSetRequests(*store)) == table);
  CheckModelRepair(root, original, missing,
                   extract::ConvertDiscAnimationSetRequests, true);
}

TEST_CASE(
    "Shared set requests name their set and effect texture by stable id, "
    "edits included",
    "[content-models][etm][animation-set-requests]") {
  content::DataStore::ScopedOverride restore;
  const ModelRoot root(SheetSources(EncodedSheet(SampleSheet())),
                       kSheetFirstSector);
  CHECK(ErrorOf(extract::ConvertDiscAnimationSetRequests(root.Root(), false))
            .contains("needs the esq-json output animation-set.untitled-001; "
                      "convert the models first"));
  CHECK(root.Convert().animation_set_requests.converted == 1);
  const content::AnimationSetRequests converted = SampleRequests();
  const auto requests = VS::test_support::Required(OpenRequests(root));
  CHECK(*requests == converted);
  CHECK(requests->Find(static_cast<std::int32_t>(kSampleSet)) ==
        requests->requests.data());
  CHECK(requests->Find(0) == nullptr);
  CHECK(requests->Find(-1) == nullptr);
  CHECK(root.Convert().animation_set_requests.unchanged == 1);
  content::AnimationSetRequests edited = converted;
  edited.requests.front().effect_texture.clear();
  WriteRequests(root, edited);
  CHECK(root.Convert().animation_set_requests.unchanged == 1);
  CHECK(*VS::test_support::Required(OpenRequests(root)) == edited);
}

TEST_CASE(
    "Shared set requests refuse unregistered outputs and a stale battle "
    "program",
    "[content-models][etm][animation-set-requests]") {
  content::DataStore::ScopedOverride restore;
  const ModelRoot root(SheetSources(EncodedSheet(SampleSheet())),
                       kSheetFirstSector);
  CHECK(root.Convert().animation_set_requests.converted == 1);
  const content::AnimationSetRequests converted = SampleRequests();
  struct Refused {
    std::string_view set;
    std::string_view texture;
    std::string_view error;
  };
  const std::array refusals{
      Refused{"animation-set.obj.e0ff", "",
              "animation-set.obj.e0ff is not a registered esq-json output"},
      Refused{"actor-texture.untitled-001", "",
              "actor-texture.untitled-001 is not a registered esq-json output"},
      Refused{kSetId, kSetId,
              "'effect_texture': animation-set.untitled-001 is not a "
              "registered etm-png output"},
      Refused{kSetId, "actor-texture.obj.e001",
              "actor-texture.obj.e001 is a compatibility alias of "
              "actor-texture.untitled-001"},
      Refused{kLegacySetId, "",
              "animation-set.obj.e001 is a compatibility alias of "
              "animation-set.untitled-001"},
  };
  for (const Refused& refused : refusals) {
    content::AnimationSetRequests table = converted;
    table.requests.front().animation_set = refused.set;
    table.requests.front().effect_texture = refused.texture;
    const std::string error = RequestRefusal(root, table);
    INFO(error);
    CHECK(error.contains(refused.error));
  }
  WriteRequests(root, converted);
  const fs::path program =
      root.Root() / "disc" / fs::path(extract::kBattleProgramPath);
  Bytes changed = ReadModel(program);
  changed.back() ^= std::byte{1};
  WriteFile(program, changed);
  const std::string stale = ErrorOf(OpenRequests(root));
  INFO(stale);
  CHECK(stale.contains(extract::kBattleProgramPath));
}

TEST_CASE("Extracted ETM files decode and rebuild their exact bytes",
          "[content-models][etm][extract]") {
  const auto models = ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  std::size_t sheets = 0;
  for (const auto& entry : fs::directory_iterator(*models)) {
    if (entry.path().extension() != fs::path(content::kEtmExtension)) continue;
    CAPTURE(entry.path().filename().string());
    const Bytes bytes = ReadModel(entry.path());
    const auto sheet = content::DecodeEtmFile(bytes);
    INFO(ErrorOf(sheet));
    REQUIRE(sheet.has_value());
    CHECK(content::EncodeEtmFile(*sheet) == bytes);
    ++sheets;
  }
  CHECK(sheets == kExtractedSheetCount);
}

TEST_CASE("Extracted ETM sheets load from their region images as exact bytes",
          "[content-models][etm][extract]") {
  const auto models = ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  CHECK(VS::test_support::CheckExtractedModelsLoad(
            *models, content::kEtmExtension, content::LoadConvertedActorTexture,
            VS::test_support::ExtractedEventLengths(*models)) ==
        kExtractedSheetCount);
}

void CheckPairedNativeTextures(const content::DataStore& store,
                               const content::ConversionManifest& manifest,
                               const content::ConversionOutput& output) {
  CAPTURE(output.id);
  const auto dependency =
      std::ranges::find_if(output.dependencies, [](const auto& source) {
        return source.source.ends_with(content::kEsqExtension);
      });
  if (dependency == output.dependencies.end()) FAIL("missing set dependency");
  const auto registered =
      std::ranges::find_if(manifest.outputs, [&](const auto& entry) {
        return entry.converter == content::kEsqAnimationSetConverterName &&
               entry.alias_of.empty() && entry.source == dependency->source;
      });
  if (registered == manifest.outputs.end()) FAIL("missing registered set");
  const auto set = VS::test_support::Required(
      content::LoadAnimationSetDefinition(store, registered->id));
  const auto texture = VS::test_support::Required(
      content::LoadActorTextureDefinition(store, output.id));
  const auto bound = VS::test_support::Required(
      content::ResolveAnimationSetTextures(set, texture));
  for (const auto& entry : set->entries) {
    if (!entry.source_selector) {
      FAIL_CHECK("imported entry has no source selector");
      continue;
    }
    const std::uint16_t selector = *entry.source_selector;
    if (!entry.source_texture_row) {
      CHECK_FALSE(bound->bindings.contains(selector));
      continue;
    }
    const auto& source = bound->bindings.at(selector);
    CHECK(source.origin_y == 0);
    CHECK(source.image->provenance.offset ==
          content::kEtmHeaderBytes +
              std::size_t{*entry.source_texture_row} * content::kEtmLineBytes);
  }
}

TEST_CASE("All paired native shared textures preserve imported source regions",
          "[content-models][native-set-textures-data][extract]") {
  const auto models = ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::OpenShared(models->parent_path().parent_path())
              .has_value());
  const auto* store = content::DataStore::Get();
  if (store == nullptr || store->Conversions() == nullptr) {
    FAIL("missing texture conversion manifest");
  }
  const auto& manifest = *store->Conversions();
  std::size_t sheets = 0;
  for (const auto& output : manifest.outputs) {
    if (output.converter != content::kEtmTextureConverterName ||
        !output.alias_of.empty()) {
      continue;
    }
    CheckPairedNativeTextures(*store, manifest, output);
    ++sheets;
  }
  CHECK(sheets == kExtractedSheetCount);
}

// Checks that each request names its set's semantic id, not the alias its
// file suggests, and its effect texture by the set's name; how many name a
// texture.
std::size_t CheckExtractedRequestIds(
    const content::ConversionManifest& manifest,
    const content::AnimationSetRequests& requests) {
  std::size_t textures = 0;
  for (const content::AnimationSetRequest& request : requests.requests) {
    CAPTURE(request.legacy_request);
    const content::ConversionOutput* const set =
        manifest.Find(request.animation_set);
    if (set == nullptr) FAIL("unregistered set " << request.animation_set);
    CHECK(set->alias_of.empty());
    CHECK(set->source ==
          std::format("OBJ/E0{:02X}.ESQ", request.legacy_request));
    if (request.effect_texture.empty()) continue;
    CHECK(request.effect_texture ==
          VS::test_support::Required(
              extract::ActorTextureId(request.animation_set)));
    const content::ConversionOutput* const texture =
        manifest.Find(request.effect_texture);
    if (texture == nullptr) FAIL("unregistered texture");
    CHECK(texture->alias_of.empty());
    CHECK(texture->source ==
          std::format("OBJ/E0{:02X}.ETM", request.legacy_request));
    ++textures;
  }
  return textures;
}

TEST_CASE(
    "Extracted shared set requests name each set and effect texture by id",
    "[content-models][animation-set-requests][extract]") {
  constexpr std::size_t kExtractedRequests = 97;
  const auto models = ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::OpenShared(models->parent_path().parent_path())
              .has_value());
  const auto* store = content::DataStore::Get();
  if (store == nullptr || store->Conversions() == nullptr) {
    FAIL("no extracted store");
  }
  const content::ConversionManifest& manifest = *store->Conversions();
  const auto requests =
      VS::test_support::Required(content::LoadAnimationSetRequests(*store));
  CHECK(requests->requests.size() == kExtractedRequests);
  CHECK(CheckExtractedRequestIds(manifest, *requests) == kExtractedSheetCount);
  // The first room that loads E010 is the Entrance to Darkness.
  constexpr std::int32_t kEntranceSet = 0x10;
  const content::AnimationSetRequest* const entrance =
      requests->Find(kEntranceSet);
  if (entrance == nullptr) FAIL("no request for set 0x10");
  CHECK(entrance->animation_set == "animation-set.entrance-to-darkness");
  CHECK(entrance->effect_texture == "actor-texture.entrance-to-darkness");
}

// --- ZUD enemy bundles.

constexpr std::string_view kZudPath = "MAP/Z001U00.ZUD";
constexpr std::string_view kBorrowingZudPath = "MAP/Z001U01.ZUD";
constexpr std::string_view kTexturedZudPath = "MAP/Z001U02.ZUD";
constexpr std::string_view kZudFile = "untitled-z001u00.json";
// The reads of ZudSources' sources: the bank, its owner, then the ZUDs.
constexpr std::size_t kOwnerRead = 1;
constexpr std::size_t kZudRead = 2;
constexpr std::size_t kBorrowingZudRead = 3;
constexpr std::size_t kTexturedZudRead = 4;
constexpr std::size_t kZudCount = 3;
constexpr std::uint16_t kOwnBankLength = 3;
constexpr std::int16_t kMovedVertex = 99;
constexpr std::size_t kShieldMaterialByte = 5;
constexpr std::uint8_t kEditedMaterial = 6;  // silver
constexpr std::size_t kWeaponCategoryByte = 2;

constexpr std::size_t SectionIndex(content::ZudSection section) {
  return static_cast<std::size_t>(section);
}

// A body no OBJ file holds: the sample model moved, borrowing 4F's texture or
// with its own.
Bytes ZudBody(bool borrowing) {
  content::ShpFile shp = borrowing ? BorrowingShp() : SampleShp(false);
  shp.vertices.front().x = kMovedVertex;
  return Encoded(shp);
}

// An unarmed ZUD of 4F's numbers and `body` alone.
content::ZudFile ZudOf(Bytes body) {
  content::ZudFile zud;
  zud.identity.front() = static_cast<std::uint8_t>(kSampleLender);
  zud.identity.at(kWeaponCategoryByte) = content::kBareHandsWeaponCategory;
  zud.sections.at(SectionIndex(content::ZudSection::kBody)) = std::move(body);
  return zud;
}

// OBJ/4F.SHP as its body, a common bank no OBJ file holds and the bank
// OBJ/4F_BT1.SEQ as its battle bank.
content::ZudFile SampleZud() {
  content::ZudFile zud = ZudOf(OwningShp(ModelRoot::kFirstLba));
  zud.sections.at(SectionIndex(content::ZudSection::kCommonAnimation)) =
      SampleSeq(kOwnBankLength);
  zud.sections.at(SectionIndex(content::ZudSection::kBattleAnimation)) =
      SampleSeq();
  return zud;
}

Bytes EncodedZud(const content::ZudFile& zud) {
  auto bytes = content::EncodeZudFile(zud);
  INFO(ErrorOf(bytes));
  REQUIRE(bytes.has_value());
  return *std::move(bytes);
}

// The bank, first so that it starts at kFirstLba where its owner names it,
// the owner, `zuds` and, if `program`, BATTLE.PRG.
std::vector<extract::SourceFile> ZudSources(
    const std::vector<extract::SourceFile>& zuds, bool program = true) {
  std::vector<extract::SourceFile> sources{
      {.path = std::string(kBankPath), .bytes = SampleSeq()},
      {.path = "OBJ/4F.SHP", .bytes = OwningShp(ModelRoot::kFirstLba)}};
  sources.insert(sources.end(), zuds.begin(), zuds.end());
  if (program) {
    sources.push_back({.path = std::string(extract::kBattleProgramPath),
                       .bytes = TablesProgram()});
  }
  return sources;
}

auto LoadArchetype(const fs::path& root,
                   const content::ConvertedModelRead& read) {
  return LoadModel(root, read, content::LoadConvertedArchetype);
}

struct ArchetypeOutput {
  std::string_view source;
  std::string_view id;
  std::vector<std::string> files;
  std::vector<std::string> dependencies;
};

// The disc-path id stays as a fileless alias of the named archetype.
void CheckArchetypeAlias(const std::vector<content::ConversionOutput>& outputs,
                         const ArchetypeOutput& expected) {
  const auto alias = std::ranges::find_if(
      outputs, [&](const content::ConversionOutput& entry) {
        return entry.source == expected.source && !entry.alias_of.empty();
      });
  REQUIRE(alias != outputs.end());
  CHECK(alias->alias_of == expected.id);
  CHECK(alias->files.empty());
}

std::vector<std::string> DependencySources(
    const content::ConversionOutput& output) {
  std::vector<std::string> sources;
  for (const content::SourceDependency& dependency : output.dependencies) {
    sources.push_back(dependency.source);
  }
  return sources;
}

void CheckArchetypeOutput(const ModelRoot& root,
                          const ArchetypeOutput& expected) {
  CAPTURE(expected.source);
  const auto manifest = content::LoadConversionManifest(root.Root());
  INFO(ErrorOf(manifest));
  if (!manifest || !*manifest) {
    FAIL("no manifest.json");
    return;
  }
  const std::vector<content::ConversionOutput>& outputs = (*manifest)->outputs;
  const auto output = std::ranges::find_if(
      outputs, [&](const content::ConversionOutput& entry) {
        return entry.source == expected.source && entry.alias_of.empty();
      });
  REQUIRE(output != outputs.end());
  CHECK(output->id == expected.id);
  CHECK(output->converter == content::kZudArchetypeConverterName);
  CHECK(output->files == expected.files);
  CheckArchetypeAlias(outputs, expected);
  CHECK(DependencySources(*output) == expected.dependencies);
}

// Each ZUD's JSON, beside the files of a body of its own; what each depends
// on.
void CheckArchetypeOutputs(const ModelRoot& root) {
  CheckArchetypeOutput(
      root,
      {.source = kZudPath,
       .id = "archetype.untitled-z001u00",
       .files = {"models/archetypes/untitled-z001u00.json"},
       .dependencies = {"BATTLE/BATTLE.PRG", "OBJ/4F.SHP", "OBJ/4F_BT1.SEQ"}});
  CheckArchetypeOutput(root,
                       {.source = kBorrowingZudPath,
                        .id = "archetype.untitled-z001u01",
                        .files = {"models/archetypes/untitled-z001u01.json",
                                  "models/archetypes/untitled-z001u01.gltf",
                                  "models/archetypes/untitled-z001u01.bin",
                                  "audio/sfx/sequence.sfx.model.archetype."
                                  "untitled-z001u01.seq.json",
                                  "audio/import/sequence.sfx.model.archetype."
                                  "untitled-z001u01.json"},
                        .dependencies = {"BATTLE/BATTLE.PRG", "OBJ/4F.SHP"}});
  CheckArchetypeOutput(
      root, {.source = kTexturedZudPath,
             .id = "archetype.untitled-z001u02",
             .files = {"models/archetypes/untitled-z001u02.json",
                       "models/archetypes/untitled-z001u02.gltf",
                       "models/archetypes/untitled-z001u02.bin",
                       "models/archetypes/untitled-z001u02.png",
                       "models/archetypes/untitled-z001u02.image.json",
                       "models/archetypes/untitled-z001u02.palettes.png",
                       "audio/sfx/sequence.sfx.model.archetype."
                       "untitled-z001u02.seq.json",
                       "audio/import/sequence.sfx.model.archetype."
                       "untitled-z001u02.json"},
             .dependencies = {"BATTLE/BATTLE.PRG"}});
}

// The archetype's JSON names its body and battle bank and keeps its common
// bank; the bodies of its own show the lender's image or their own.
void CheckArchetypeFiles(const ModelRoot& root) {
  const fs::path directory =
      root.Root() / fs::path(content::kArchetypeDirectory);
  const auto json =
      content::ParseJsonText(ReadModel(directory / kZudFile), kZudFile);
  INFO(ErrorOf(json));
  REQUIRE(json.has_value());
  CHECK(json->at("body") ==
        content::JsonDocument::parse(
            R"({"model": "model.character.untitled-079"})"));
  CHECK(json->at("battle_animation") ==
        content::JsonDocument::parse(
            R"({"animation": "animation.untitled-079.common"})"));
  CHECK(json->at("common_animation").at("bones") == kSampleBones);
  CHECK(ParseGltf(ReadModel(directory / "untitled-z001u01.gltf"))["images"] ==
        content::JsonDocument::parse(
            R"([{"uri": "../characters/untitled-079.png"}])"));
  CHECK(ParseGltf(ReadModel(directory / "untitled-z001u02.gltf"))["images"] ==
        content::JsonDocument::parse(R"([{"uri": "untitled-z001u02.png"}])"));
}

// An edit to the model an archetype names survives a rerun and reaches the
// archetype's bytes.
void CheckEditedPartLoads(const ModelRoot& root, const Bytes& original) {
  root.EditGltf(content::kShpModelDirectory, kLenderStem,
                [](content::JsonDocument& gltf) {
                  SetCollisionRadius(gltf, kEditedRadius);
                });
  const auto rerun = root.Convert();
  CHECK(rerun.characters.unchanged == 1);
  CHECK(rerun.archetypes.unchanged == kZudCount);
  const auto body = LoadShp(root.Root(), root.Read(kOwnerRead));
  INFO(ErrorOf(body));
  REQUIRE(body.has_value());
  CHECK(*body != SampleZud().Section(content::ZudSection::kBody));
  auto edited = content::DecodeZudFile(original);
  REQUIRE(edited.has_value());
  edited->sections.at(SectionIndex(content::ZudSection::kBody)) = *body;
  CHECK(LoadArchetype(root.Root(), root.Read(kZudRead)) == EncodedZud(*edited));
}

// An edit to a body of the archetype's own survives a rerun and changes the
// bytes it loads as.
void CheckEditedOwnBodyLoads(const ModelRoot& root, const Bytes& original) {
  root.EditGltf(content::kArchetypeDirectory, "untitled-z001u01",
                [](content::JsonDocument& gltf) {
                  SetCollisionRadius(gltf, kEditedRadius);
                });
  CHECK(root.Convert().archetypes.unchanged == kZudCount);
  const auto edited = LoadArchetype(root.Root(), root.Read(kBorrowingZudRead));
  INFO(ErrorOf(edited));
  REQUIRE(edited.has_value());
  CHECK(*edited != original);
  const auto zud = content::DecodeZudFile(*edited);
  INFO(ErrorOf(zud));
  REQUIRE(zud.has_value());
  const auto shp =
      content::DecodeShp(zud->Section(content::ZudSection::kBody), false);
  INFO(ErrorOf(shp));
  REQUIRE(shp.has_value());
  CHECK(content::ShpLayoutJson(shp->layout)["collision_radius"] ==
        kEditedRadius);
}

fs::path ArchetypePath(const ModelRoot& root) {
  return root.Root() / fs::path(content::kArchetypeDirectory) / kZudFile;
}

// Applies `edit` to the sample ZUD's converted JSON file.
void EditArchetype(const ModelRoot& root,
                   const std::function<void(content::JsonDocument&)>& edit) {
  auto json = content::ParseJsonText(ReadModel(ArchetypePath(root)), kZudFile);
  INFO(ErrorOf(json));
  REQUIRE(json.has_value());
  edit(*json);
  const std::string text = content::FormatJsonText(*json) + "\n";
  WriteFile(ArchetypePath(root), std::as_bytes(std::span(text)));
}

// An edit to the archetype's header and its own bank survives a rerun and
// changes the bytes it loads as.
void CheckEditedArchetypeLoads(const ModelRoot& root) {
  static constexpr std::uint16_t kEditedLength = 1000;
  const auto loaded = LoadArchetype(root.Root(), root.Read(kZudRead));
  INFO(ErrorOf(loaded));
  REQUIRE(loaded.has_value());
  auto edited = content::DecodeZudFile(*loaded);
  REQUIRE(edited.has_value());
  EditArchetype(root, [](content::JsonDocument& json) {
    json.at("header").at("shield_material") = "silver";
    json.at("common_animation").at("bank").at("clips").front().at("length") =
        kEditedLength;
  });
  CHECK(root.Convert().archetypes.unchanged == kZudCount);
  edited->identity.at(kShieldMaterialByte) = kEditedMaterial;
  edited->sections.at(SectionIndex(content::ZudSection::kCommonAnimation)) =
      SampleSeq(kEditedLength);
  CHECK(LoadArchetype(root.Root(), root.Read(kZudRead)) == EncodedZud(*edited));
}

// A part of the wrong kind or of another source, a stale archetype and a read
// no ZUD matches are refused.
void CheckRefusedArchetypeLoads(const ModelRoot& root) {
  struct Refused {
    std::string_view member;
    content::JsonDocument value;
    std::string_view error;
  };
  using content::JsonDocument;
  const std::vector<Refused> refusals{
      {"/body", JsonDocument::parse(R"({"model": "model.obj.99"})"),
       "untitled-z001u00.json's body names model.obj.99, which is not a"},
      {"/body",
       JsonDocument::parse(R"({"model": "animation.untitled-079.common"})"),
       "untitled-z001u00.json's body names animation.untitled-079.common, "
       "which is not "
       "a"},
      {"/battle_animation",
       JsonDocument::parse(R"({"animation": "model.character.untitled-079"})"),
       "untitled-z001u00.json's battle animation names "
       "model.character.untitled-079, "
       "which is not a"},
      {"/body", JsonDocument::parse(R"({"file": "untitled-z001u01.gltf"})"),
       "its body untitled-z001u01.gltf is from MAP/Z001U01.ZUD, not "
       "MAP/Z001U00.ZUD"},
      {"/source_sha256", std::string(64, 'a'),
       "MAP/Z001U00.ZUD does not match its conversion manifest"},
  };
  const Bytes original = ReadModel(ArchetypePath(root));
  for (const Refused& refused : refusals) {
    CAPTURE(refused.member);
    EditArchetype(root, [&refused](JsonDocument& json) {
      json[JsonDocument::json_pointer(std::string(refused.member))] =
          refused.value;
    });
    const std::string error =
        ErrorOf(LoadArchetype(root.Root(), root.Read(kZudRead)));
    INFO(error);
    CHECK(error.contains(refused.error));
    WriteFile(ArchetypePath(root), original);
  }
  CHECK(
      ErrorOf(LoadArchetype(root.Root(),
                            {.lba = 1, .rounded_size = 0, .event_lengths = {}}))
          .contains("no extracted .ZUD file matches LBA 1"));
}

TEST_CASE("ZUD bundles convert to archetypes that load as their bytes",
          "[content-models][zud]") {
  const Bytes zud = EncodedZud(SampleZud());
  const Bytes borrowing = EncodedZud(ZudOf(ZudBody(true)));
  const Bytes textured = EncodedZud(ZudOf(ZudBody(false)));
  const ModelRoot root(
      ZudSources({{.path = std::string(kZudPath), .bytes = zud},
                  {.path = std::string(kBorrowingZudPath), .bytes = borrowing},
                  {.path = std::string(kTexturedZudPath), .bytes = textured}}));
  CHECK(root.Convert().archetypes.converted == kZudCount);
  CheckArchetypeOutputs(root);
  CheckArchetypeFiles(root);
  CHECK(LoadArchetype(root.Root(), root.Read(kZudRead)) == zud);
  CHECK(LoadArchetype(root.Root(), root.Read(kBorrowingZudRead)) == borrowing);
  CHECK(LoadArchetype(root.Root(), root.Read(kTexturedZudRead)) == textured);
  const auto rerun = root.Convert().archetypes;
  CHECK(rerun.unchanged == kZudCount);
  CHECK(rerun.removed == 0);
  CheckEditedPartLoads(root, zud);
  CheckEditedOwnBodyLoads(root, borrowing);
  CheckEditedArchetypeLoads(root);
  CheckRefusedArchetypeLoads(root);
}

TEST_CASE("ZUD repair preserves authored headers and owned or borrowing bodies",
          "[content-models][zud][model-repair]") {
  using VS::test_support::Required;
  const bool borrowing = GENERATE(false, true);
  auto zud = ZudOf(ZudBody(borrowing));
  const auto path = borrowing ? kBorrowingZudPath : kTexturedZudPath;
  const std::string stem = borrowing ? "untitled-z001u01" : "untitled-z001u02";
  const ModelRoot root(ZudSources(
      {{.path = std::string(kZudPath), .bytes = EncodedZud(SampleZud())},
       {.path = std::string(path), .bytes = EncodedZud(zud)}}));
  REQUIRE(root.Convert().archetypes.converted == 2);
  const auto files = AliasedModelFiles(root, "archetype." + stem);
  const auto missing = GENERATE_COPY(Catch::Generators::from_range(files));
  const auto original = ConvertedFiles(root.Root());
  const auto store = Required(content::DataStore::LoadResources(root.Root()));
  const auto& read = root.Read(kZudRead + 1);
  if (missing == files.front()) {
    root.EditGltf(content::kArchetypeDirectory, stem,
                  [](auto& gltf) { SetCollisionRadius(gltf, kEditedRadius); });
    const auto edited = Required(content::DecodeZudFile(
        Required(content::LoadConvertedArchetype(*store, read))));
    const auto body = Required(
        content::DecodeShp(edited.Section(content::ZudSection::kBody), false));
    REQUIRE(content::ShpLayoutJson(body.layout).at("collision_radius") ==
            kEditedRadius);
  } else {
    const auto file = root.Root() / files.front();
    auto header = Required(content::ParseJsonText(ReadModel(file), stem));
    header.at("header").at("shield_material") = "silver";
    const auto text = content::FormatJsonText(header) + "\n";
    WriteFile(file, std::as_bytes(std::span(text)));
    zud.identity.at(kShieldMaterialByte) = kEditedMaterial;
    REQUIRE(content::LoadConvertedArchetype(*store, read) == EncodedZud(zud));
  }
  CheckModelRepair(root, original, missing, extract::ConvertDiscArchetypes);
}

TEST_CASE("Model sound upgrades protect authored SHP and ZUD bodies together",
          "[content-models][shp][zud][audio-sequence]") {
  const auto body = EncodedZud(ZudOf(ZudBody(true)));
  const ModelRoot root(
      ZudSources({{.path = std::string(kBorrowingZudPath), .bytes = body}}));
  REQUIRE(root.Convert().archetypes.converted == 1);
  const auto edit = [](content::JsonDocument& gltf) {
    SetCollisionRadius(gltf, kEditedRadius);
    gltf["asset"]["extras"]["vs"]["display_name"] = "Kept";
  };
  root.EditGltf(content::kShpModelDirectory, kLenderStem, edit);
  root.EditGltf(content::kArchetypeDirectory, "untitled-z001u01", edit);
  const auto expected = ConvertedFiles(root.Root());
  RestoreSoundViews(root);
  const auto path = root.Root() / content::EmbeddedAudioPath(
                                      "sequence.sfx.model.archetype."
                                      "untitled-z001u01");
  WriteFile(path, Bytes{std::byte{'!'}});
  const auto conflict = ConvertedFiles(root.Root());
  CHECK(ErrorOf(extract::UpgradeModelAuthoring(root.Root()))
            .contains("foreign authoring file"));
  CHECK(ConvertedFiles(root.Root()) == conflict);
  REQUIRE(fs::remove(path));
  CHECK(root.Convert().characters.unchanged == 1);
  CHECK(ConvertedFiles(root.Root()) == expected);
  CHECK(VS::test_support::Required(extract::UpgradeModelAuthoring(root.Root()))
            .written == 0);
  CHECK(ConvertedFiles(root.Root()) == expected);
}

// The manifest and every archetype file of `first` and `second` are the same
// bytes.
bool SameArchetypeOutputs(const ModelRoot& first, const ModelRoot& second) {
  const auto files = [](const ModelRoot& root) {
    std::map<std::string, Bytes> contents;
    for (const auto& entry : fs::directory_iterator(
             root.Root() / fs::path(content::kArchetypeDirectory))) {
      contents.emplace(entry.path().filename().string(),
                       ReadModel(entry.path()));
    }
    return contents;
  };
  return ReadModel(first.Root() / "manifest.json") ==
             ReadModel(second.Root() / "manifest.json") &&
         files(first) == files(second);
}

// Writes `bytes` as the root's battle program, which every archetype here
// depends on: each of them reconverts. Only the archetypes convert, since the
// action categories refuse a changed program without --force.
void ReconvertWithArchetypeProgram(const ModelRoot& root,
                                   const extract::SourceFile& program,
                                   const Bytes& bytes) {
  WriteFile(root.Root() / "disc" / fs::path(program.path), bytes);
  CHECK(VS::test_support::Required(
            extract::ConvertDiscArchetypes(root.Root(), false))
            .converted == 2);
}

// A change to the program both archetypes of `first` depend on reconverts
// them, and restoring it restores `second`'s bytes; a deleted output
// reconverts alone.
void CheckArchetypeDependencies(const ModelRoot& first, const ModelRoot& second,
                                const extract::SourceFile& program) {
  Bytes changed = program.bytes;
  // A byte before the event lengths still changes the program's hash.
  changed.at(content::kSeqEventLengthsAt - 1) ^= std::byte{1};
  ReconvertWithArchetypeProgram(first, program, changed);
  CHECK_FALSE(SameArchetypeOutputs(first, second));
  ReconvertWithArchetypeProgram(first, program, program.bytes);
  CHECK(SameArchetypeOutputs(first, second));
  fs::remove(ArchetypePath(first));
  const auto rebuilt = first.Convert().archetypes;
  CHECK(rebuilt.converted == 1);
  CHECK(rebuilt.unchanged == 1);
  CHECK(SameArchetypeOutputs(first, second));
}

TEST_CASE("ZUD conversion writes identical bytes and follows its dependencies",
          "[content-models][zud]") {
  const auto sources = ZudSources(
      {{.path = std::string(kZudPath), .bytes = EncodedZud(SampleZud())},
       {.path = std::string(kBorrowingZudPath),
        .bytes = EncodedZud(ZudOf(ZudBody(true)))}});
  const ModelRoot first(sources);
  const ModelRoot second(sources);
  REQUIRE(first.Convert().archetypes.converted == 2);
  REQUIRE(second.Convert().archetypes.converted == 2);
  CHECK(SameArchetypeOutputs(first, second));
  CHECK(first.Convert().archetypes.unchanged == 2);
  CHECK(SameArchetypeOutputs(first, second));
  CheckArchetypeDependencies(first, second, sources.back());
}

void CheckTypedArchetypeBanks(
    const content::ActorArchetypeDefinition& definition) {
  if (!definition.common_animation || !definition.battle_animation) {
    FAIL("missing sample animation banks");
  }
  CHECK(*definition.common_animation ==
        VS::test_support::Required(
            content::DecodeSeqFile(SampleSeq(kOwnBankLength), {})));
  CHECK(*definition.battle_animation ==
        VS::test_support::Required(content::DecodeSeqFile(SampleSeq(), {})));
}

void CheckTypedArchetypeBody(
    const content::ActorArchetypeDefinition& definition,
    const content::ZudFile& original) {
  CHECK(VS::test_support::Required(
            content::ResolveArchetypeHeader(definition.header, nullptr)) ==
        content::ArchetypeHeaderOf(original.identity));
  if (!definition.body) FAIL("missing sample body");
  VS::test_support::CheckTypedShpDocument(
      *definition.body,
      VS::test_support::Required(content::DecodeShp(
          original.sections[SectionIndex(content::ZudSection::kBody)], false)),
      {});
}

TEST_CASE("Typed archetypes assemble named and owned component definitions",
          "[content-models][archetype-definitions]") {
  const bool own = GENERATE(false, true);
  const auto original = own ? ZudOf(ZudBody(false)) : SampleZud();
  const ModelRoot root(ZudSources(
      {{.path = std::string(kZudPath), .bytes = EncodedZud(original)}}));
  REQUIRE(root.Convert().archetypes.converted == 1);
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const auto definition =
      VS::test_support::Required(content::LoadActorArchetypeDefinition(
          *content::DataStore::Get(), "archetype.untitled-z001u00"));
  CheckTypedArchetypeBody(*definition, original);
  CHECK(
      ErrorOf(content::LoadActorArchetypeDefinition(*content::DataStore::Get(),
                                                    "archetype.map.z001u00"))
          .contains("is a compatibility alias of archetype.untitled-z001u00"));
  CHECK_FALSE(definition->weapon);
  CHECK_FALSE(definition->shield);
  if (own) {
    CHECK_FALSE(definition->common_animation);
    CHECK_FALSE(definition->battle_animation);
  } else {
    CheckTypedArchetypeBanks(*definition);
  }
}

TEST_CASE("Archetype sharing distinguishes owned banks from equal named banks",
          "[archetype-definitions][enemy-archetype-sharing]") {
  const std::string member = GENERATE("common_animation", "battle_animation");
  const auto bytes = EncodedZud(SampleZud());
  const ModelRoot root(
      ZudSources({{.path = std::string(kZudPath), .bytes = bytes},
                  {.path = std::string(kBorrowingZudPath), .bytes = bytes}}));
  REQUIRE(root.Convert().archetypes.converted == 2);
  for (const auto file : {"untitled-z001u00.json", "untitled-z001u01.json"}) {
    const auto path = root.Root() / content::kArchetypeDirectory / file;
    auto json = VS::test_support::Required(
        content::ParseJsonText(ReadModel(path), file));
    json["common_animation"] = json["battle_animation"];
    if (file == std::string_view("untitled-z001u00.json")) {
      auto document =
          VS::test_support::Required(content::ActorArchetypeOf(json, file));
      auto& bank = member == "common_animation" ? document.common_animation
                                                : document.battle_animation;
      bank =
          VS::test_support::Required(content::DecodeSeqFile(SampleSeq(), {}));
      json = content::ActorArchetypeJson(document);
    }
    const auto text = content::FormatJsonText(json);
    WriteFile(path, std::as_bytes(std::span(text)));
  }
  const auto store = VS::test_support::Required(
      content::DataStore::LoadResources(root.Root()));
  const auto first =
      VS::test_support::Required(content::LoadActorArchetypeDefinition(
          *store, "archetype.untitled-z001u00"));
  const auto second =
      VS::test_support::Required(content::LoadActorArchetypeDefinition(
          *store, "archetype.untitled-z001u01"));
  if (!first->common_animation || !second->common_animation ||
      !first->battle_animation || !second->battle_animation) {
    FAIL("Missing animation binding fixtures");
  }
  CHECK(*first->common_animation == *second->common_animation);
  CHECK(*first->battle_animation == *second->battle_animation);
  const std::array inputs{first, second};
  const auto aliases =
      VS::test_support::Required(extract::CanonicalEnemyArchetypes(inputs));
  CHECK(aliases.at(first->id) != aliases.at(second->id));
}

TEST_CASE("Archetype sharing retains the declared model alias identity",
          "[archetype-definitions][enemy-archetype-sharing]") {
  const auto bytes = EncodedZud(SampleZud());
  const ModelRoot root(
      ZudSources({{.path = std::string(kZudPath), .bytes = bytes},
                  {.path = std::string(kBorrowingZudPath), .bytes = bytes}}));
  REQUIRE(root.Convert().archetypes.converted == 2);
  auto manifest =
      VS::test_support::Required(content::LoadConversionManifest(root.Root()));
  if (!manifest) FAIL("Missing model fixture manifest");
  const auto* model =
      manifest->FindSource(content::kShpModelConverterName, "OBJ/4F.SHP");
  if (model == nullptr) FAIL("Missing model fixture output");
  auto alias = *model;
  alias.id = "model.fixture-alias";
  alias.files.clear();
  alias.alias_of = model->id;
  manifest->outputs.push_back(std::move(alias));
  REQUIRE(extract::WriteConversionManifest(root.Root(), *manifest));
  const auto path =
      root.Root() / content::kArchetypeDirectory / "untitled-z001u01.json";
  auto json = VS::test_support::Required(
      content::ParseJsonText(ReadModel(path), "second archetype"));
  json["body"] = {{"model", "model.fixture-alias"}};
  const auto text = content::FormatJsonText(json);
  WriteFile(path, std::as_bytes(std::span(text)));
  const auto store = VS::test_support::Required(
      content::DataStore::LoadResources(root.Root()));
  const auto first =
      VS::test_support::Required(content::LoadActorArchetypeDefinition(
          *store, "archetype.untitled-z001u00"));
  const auto second =
      VS::test_support::Required(content::LoadActorArchetypeDefinition(
          *store, "archetype.untitled-z001u01"));
  CHECK(first->body == second->body);
  const std::array inputs{first, second};
  const auto aliases =
      VS::test_support::Required(extract::CanonicalEnemyArchetypes(inputs));
  CHECK(aliases.at(first->id) != aliases.at(second->id));
}

std::vector<extract::SourceFile> GraphDependencySources() {
  const auto zud = EncodedZud(SampleZud());
  auto sources = ZudSources(
      {{std::string(kZudPath), zud}, {std::string(kBorrowingZudPath), zud}});
  auto lba = ModelRoot::kFirstLba;
  for (const auto& source : sources) {
    lba += static_cast<std::uint32_t>(
        (source.bytes.size() + ModelRoot::kSectorBytes - 1) /
        ModelRoot::kSectorBytes);
  }
  auto secondary = BorrowingShp();
  NameBattleSequence(secondary, lba, 1);
  sources.push_back({"OBJ/50_BT1.SEQ", SampleSeq(kOwnBankLength + 1)});
  sources.push_back({"OBJ/50.SHP", Encoded(secondary)});
  sources.push_back({"MAP/ZONE001.ZND",
                     VS::test_support::Required(content::EncodeZndFile({}))});
  for (const auto path : {"SLUS_010.40", "MENU/ITEMNAME.BIN", "owner-extra.bin",
                          "alias-extra.bin"}) {
    sources.push_back({path, {std::byte{0}}});
  }
  return sources;
}

struct GraphDependencyFixture {
  ModelRoot root{GraphDependencySources()};
  extract::SourceFile battle = VS::test_support::Required(
      extract::ReadSource(root.Root(), extract::kBattleProgramPath));
  extract::SourceFile executable = VS::test_support::Required(
      extract::ReadSource(root.Root(), content::kActionSource));
  content::ItemCatalog items;
  content::ActionCatalog actions;
  extract::EnemySourceCollection sources;
  extract::ImportedEnemyGraph graph;
  std::unique_ptr<content::DataStore> store;

  GraphDependencyFixture() {
    static_cast<void>(VS::test_support::Required(
        extract::ConvertDiscModels(root.Root(), false)));
    static_cast<void>(VS::test_support::Required(
        extract::ConvertDiscWeapons(root.Root(), false)));
    static_cast<void>(VS::test_support::Required(
        extract::ConvertDiscArchetypes(root.Root(), false)));
    auto manifest = Manifest();
    Register(manifest, content::kItemOutputId,
             {content::kItemConverterName, content::kItemConverterVersion},
             content::kItemSource);
    Register(manifest, content::kActionOutputId,
             content::kActionCatalogConverter, content::kActionSource);
    Register(
        manifest, content::kMaterialOutputId,
        {content::kMaterialConverterName, content::kMaterialConverterVersion},
        content::kActionSource);
    Register(manifest, "zone.stale", {"znd-tables", 17}, "MAP/ZONE001.ZND");
    manifest.outputs.back().source_sha256.assign(64, '0');
    REQUIRE(extract::WriteConversionManifest(root.Root(), manifest));
    sources.zones.push_back(Stamp("MAP/ZONE001.ZND"));
    Reload();
  }

  content::SourceDependency Stamp(std::string_view path) const {
    const auto source =
        VS::test_support::Required(extract::ReadSource(root.Root(), path));
    return {source.path, extract::HashOf(source)};
  }

  content::ConversionManifest Manifest() const {
    auto manifest = VS::test_support::Required(
        content::LoadConversionManifest(root.Root()));
    if (!manifest) FAIL("Missing dependency fixture manifest");
    return std::move(*manifest);
  }

  void Register(content::ConversionManifest& manifest, std::string_view id,
                content::ConverterVersion converter, std::string_view path) {
    const auto source = Stamp(path);
    const auto file = std::string(id) + ".fixture";
    const std::string text = "not a native catalog";
    WriteFile(root.Root() / file, std::as_bytes(std::span(text)));
    manifest.converters[std::string(converter.name)] = converter.version;
    manifest.outputs.push_back({.id = std::string(id),
                                .source = source.source,
                                .source_sha256 = source.source_sha256,
                                .converter = std::string(converter.name),
                                .files = {file},
                                .dependencies = {},
                                .note = {},
                                .alias_of = {}});
  }

  void Reload() {
    store = VS::test_support::Required(
        content::DataStore::LoadResources(root.Root()));
    sources.archetypes.clear();
    for (const auto id :
         {"archetype.untitled-z001u00", "archetype.untitled-z001u01"}) {
      sources.archetypes.emplace(
          id, VS::test_support::Required(
                  content::LoadActorArchetypeDefinition(*store, id)));
    }
  }

  auto Collect() const {
    if (!store) FAIL("Missing dependency fixture store");
    const auto* manifest = store->Conversions();
    if (manifest == nullptr) FAIL("Missing dependency fixture manifest");
    return extract::CollectEnemyGraphDependencies(
        *store, sources,
        {battle, executable, store->Entries(), *manifest, items, actions, {}},
        graph);
  }
};

TEST_CASE("Enemy graph source closure retains originals without old catalogs",
          "[enemy-graph-dependencies]") {
  GraphDependencyFixture fixture;
  const auto first = VS::test_support::Required(fixture.Collect());
  std::vector<content::SourceDependency> expected;
  for (const auto path :
       {"BATTLE/BATTLE.PRG", "MAP/Z001U00.ZUD", "MAP/Z001U01.ZUD",
        "MAP/ZONE001.ZND", "MENU/ITEMNAME.BIN", "OBJ/4F.SHP", "OBJ/4F_BT1.SEQ",
        "SLUS_010.40"}) {
    expected.push_back(fixture.Stamp(path));
  }
  CHECK(first == expected);
  CHECK(VS::test_support::Required(fixture.Collect()) == first);
  CHECK_FALSE(fs::exists(fixture.root.Root() / ".cache" / "catalog.sqlite"));
}

void SelectGraphDependency(GraphDependencyFixture& fixture, bool animation) {
  if (animation) {
    fixture.graph.tables.push_back(
        {{content::EnemyActionTableSpec(), "unused.csv"},
         {{"actions.fixture.0", "actions.fixture", "0", "none",
           "animation.untitled-080.common", "disabled"}}});
  } else {
    fixture.graph.tables.push_back(
        {{content::EnemyActorBindingTableSpec(), "unused.csv"},
         {{"enemy.fixture", "79", "model.character.untitled-080",
           "disabled"}}});
  }
}

TEST_CASE(
    "Enemy graph source closure follows selected secondary models and banks",
    "[enemy-graph-dependencies]") {
  const bool animation = GENERATE(false, true);
  GraphDependencyFixture fixture;
  SelectGraphDependency(fixture, animation);
  fixture.graph.dependencies.push_back("OBJ/50.SHP");
  const auto dependencies = VS::test_support::Required(fixture.Collect());
  CHECK(std::ranges::find(dependencies, fixture.Stamp("OBJ/50.SHP")) !=
        dependencies.end());
  CHECK(std::ranges::find(dependencies, fixture.Stamp("OBJ/50_BT1.SEQ")) !=
        dependencies.end());
  CHECK(std::ranges::find(dependencies, fixture.Stamp("OBJ/4F.SHP")) !=
        dependencies.end());
}

TEST_CASE("Enemy graph dependency changes refuse collection until restored",
          "[enemy-graph-dependencies]") {
  const bool missing = GENERATE(false, true);
  GraphDependencyFixture fixture;
  SelectGraphDependency(fixture, true);
  const auto original = VS::test_support::Required(fixture.Collect());
  const auto bank = VS::test_support::Required(
      extract::ReadSource(fixture.root.Root(), "OBJ/50_BT1.SEQ"));
  const auto path = fixture.root.Root() / "disc" / "OBJ" / "50_BT1.SEQ";
  if (missing) {
    REQUIRE(fs::remove(path));
  } else {
    auto changed = bank.bytes;
    changed.back() ^= std::byte{1};
    WriteFile(path, changed);
  }
  const auto refused = fixture.Collect();
  if (refused) FAIL("Changed bank dependency accepted");
  CHECK(refused.error().contains("50_BT1.SEQ"));
  WriteFile(path, bank.bytes);
  CHECK(VS::test_support::Required(fixture.Collect()) == original);
}

TEST_CASE("Enemy graph source closure authenticates snapshots before reuse",
          "[enemy-graph-dependencies]") {
  const std::string failure =
      GENERATE("changed", "missing", "module-snapshot", "zone-conflict",
               "unclaimed", "archetype-snapshot");
  CAPTURE(failure);
  GraphDependencyFixture fixture;
  if (failure == "changed") {
    auto source = VS::test_support::Required(
        extract::ReadSource(fixture.root.Root(), "MAP/ZONE001.ZND"));
    source.bytes.back() ^= std::byte{1};
    WriteFile(fixture.root.Root() / "disc" / "MAP" / "ZONE001.ZND",
              source.bytes);
  }
  if (failure == "missing") {
    fs::remove(fixture.root.Root() / "disc" / "MAP" / "ZONE001.ZND");
  }
  if (failure == "module-snapshot") fixture.battle.bytes.back() ^= std::byte{1};
  if (failure == "zone-conflict") {
    fixture.sources.zones.push_back({"MAP/ZONE001.ZND", std::string(64, '1')});
  }
  if (failure == "unclaimed") {
    fixture.graph.dependencies.push_back("owner-extra.bin");
  }
  if (failure == "archetype-snapshot") {
    auto& snapshot = fixture.sources.archetypes.begin()->second;
    auto changed =
        std::make_shared<content::ActorArchetypeDefinition>(*snapshot);
    changed->header.model_id = 0;
    snapshot = std::move(changed);
  }
  const auto refused = fixture.Collect();
  if (refused) FAIL("Inconsistent source collection accepted");
  CHECK_FALSE(refused.error().empty());
}

TEST_CASE(
    "Enemy graph source closure retains logical and physical alias claims",
    "[enemy-graph-dependencies]") {
  GraphDependencyFixture fixture;
  auto manifest = fixture.Manifest();
  auto owner = std::ranges::find(manifest.outputs, kLenderId,
                                 &content::ConversionOutput::id);
  if (owner == manifest.outputs.end()) FAIL("Missing model owner");
  owner->dependencies.push_back(fixture.Stamp("owner-extra.bin"));
  auto alias = *owner;
  alias.id = "model.fixture-alias";
  alias.alias_of = owner->id;
  alias.files.clear();
  alias.dependencies.push_back(fixture.Stamp("alias-extra.bin"));
  std::ranges::sort(alias.dependencies, {}, &content::SourceDependency::source);
  manifest.outputs.push_back(std::move(alias));
  REQUIRE(extract::WriteConversionManifest(fixture.root.Root(), manifest));
  const auto path = fixture.root.Root() / content::kArchetypeDirectory /
                    "untitled-z001u01.json";
  auto json = VS::test_support::Required(
      content::ParseJsonText(ReadModel(path), "second archetype"));
  json["body"] = {{"model", "model.fixture-alias"}};
  const auto text = content::FormatJsonText(json);
  WriteFile(path, std::as_bytes(std::span(text)));
  fixture.Reload();
  const auto dependencies = VS::test_support::Required(fixture.Collect());
  for (const auto extra : {"owner-extra.bin", "alias-extra.bin"}) {
    CHECK(std::ranges::find(dependencies, fixture.Stamp(extra)) !=
          dependencies.end());
  }
}

struct ArchetypeTemplateFixture {
  explicit ArchetypeTemplateFixture(int count = 1) : root(Sources(count)) {
    REQUIRE(root.Convert().archetypes.converted == count);
    store = VS::test_support::Required(
        content::DataStore::LoadResources(root.Root()));
  }

  std::shared_ptr<const content::ActorArchetypeDefinition> Load(
      int index = 0) const {
    auto definition =
        VS::test_support::Required(content::LoadActorArchetypeDefinition(
            *store, std::format("archetype.untitled-z001u{:02}", index)));
    if (!definition->common_animation || !definition->battle_animation) {
      FAIL("Missing sample animation banks");
    }
    return definition;
  }

  void Refuse(std::string_view expected) const {
    const auto refused = content::LoadActorArchetypeDefinition(
        *store, "archetype.untitled-z001u00");
    REQUIRE_FALSE(refused.has_value());
    INFO(refused.error());
    CHECK(refused.error().contains(expected));
  }

  static std::vector<extract::SourceFile> Sources(int count) {
    std::vector<extract::SourceFile> sources;
    for (int index = 0; index < count; ++index) {
      sources.push_back({.path = std::format("MAP/Z001U{:02}.ZUD", index),
                         .bytes = EncodedZud(SampleZud())});
    }
    return ZudSources(sources);
  }

  const ModelRoot root;
  std::unique_ptr<content::DataStore> store;
};

TEST_CASE(
    "Archetype loads keep native item identities without original header bytes",
    "[content-models][archetype-definitions][native-item-appearance]") {
  const ArchetypeTemplateFixture fixture;
  const auto items = VS::test_support::Required(content::ItemCatalog::Create({
      {.id = "blade.practice", .kind = content::ItemKind::kBlade},
      {.id = "shield.practice", .kind = content::ItemKind::kShield},
  }));
  const bool blade = GENERATE(false, true);
  EditArchetype(fixture.root, [blade](content::JsonDocument& json) {
    if (blade) {
      json["header"]["blade"] = "blade.practice";
      json["header"]["weapon_category"] = "dagger";
    } else {
      json["header"]["shield"] = "shield.practice";
    }
  });
  content::ActorModelResourceScope scope(*fixture.store, &items);
  const auto definition =
      VS::test_support::Required(scope.Archetype("archetype.untitled-z001u00"));
  const auto& header = definition->header;
  CHECK(header.blade.has_value() == blade);
  CHECK(header.shield.has_value() != blade);
  CHECK((blade ? header.blade : header.shield) ==
        (blade ? "blade.practice" : "shield.practice"));
  const auto exported = content::ResolveArchetypeHeader(header, &items);
  CHECK(ErrorOf(exported).contains("no legacy item representation"));
  auto wrong = header;
  wrong.blade = "shield.practice";
  CHECK_FALSE(content::CheckArchetypeItems(wrong, &items));
  CHECK_FALSE(content::CheckArchetypeItems(header, nullptr));
}

TEST_CASE("Typed archetype failures leave earlier snapshots intact",
          "[content-models][archetype-definitions]") {
  const ArchetypeTemplateFixture fixture;
  const auto& root = fixture.root;
  const auto original = fixture.Load();
  const auto saved = ReadModel(ArchetypePath(root));
  std::string_view expected;
  SECTION("The cached root becomes malformed") {
    WriteFile(ArchetypePath(root), Bytes{std::byte{'{'}});
    expected = "is not valid JSON";
  }
  SECTION("The cached root is deleted") {
    REQUIRE(fs::remove(ArchetypePath(root)));
    expected = kZudFile;
  }
  SECTION("An inline bank has an invalid graph") {
    EditArchetype(root, [](content::JsonDocument& json) {
      json["common_animation"]["bank"]["map"][0] = 200;
    });
    expected = "common_animation: map entry 0 names missing clip 200";
  }
  SECTION("An inline common bank has another skeleton") {
    EditArchetype(root, [](content::JsonDocument& json) {
      auto document =
          VS::test_support::Required(content::ActorArchetypeOf(json, "sample"));
      auto bank = SampleBank();
      bank.clips.front().rotations.resize(1);
      document.common_animation =
          content::SeqFile{.bones = 1, .bank = std::move(bank)};
      json = content::ActorArchetypeJson(document);
    });
    expected = "common_animation has 1 bones; the body has";
  }
  SECTION("A body reference is missing") {
    EditArchetype(root, [](content::JsonDocument& json) {
      json["body"] = {{"model", "model.absent"}};
    });
    expected = "model.absent";
  }
  SECTION("A weapon reference names the wrong output kind") {
    EditArchetype(root, [](content::JsonDocument& json) {
      json["weapon"] = {{"model", "model.character.untitled-079"}};
    });
    expected = "model.character.untitled-079";
  }
  SECTION("An animation reference is missing") {
    EditArchetype(root, [](content::JsonDocument& json) {
      json["battle_animation"] = {{"animation", "animation.absent"}};
    });
    expected = "animation.absent";
  }
  fixture.Refuse(expected);
  CheckTypedArchetypeBanks(*original);
  WriteFile(ArchetypePath(root), saved);
  const auto restored = fixture.Load();
  CHECK(restored->body == original->body);
  CHECK(restored->common_animation == original->common_animation);
  CheckTypedArchetypeBanks(*restored);
}

TEST_CASE("Archetype templates share inline banks but reload same-size edits",
          "[content-models][archetype-definitions]") {
  const ArchetypeTemplateFixture fixture;
  const auto& root = fixture.root;
  const auto first = fixture.Load();
  const auto second = fixture.Load();
  CHECK(first->common_animation == second->common_animation);
  const auto path = ArchetypePath(root);
  const auto size = fs::file_size(path);
  const auto modified = fs::last_write_time(path);
  EditArchetype(root, [](content::JsonDocument& json) {
    json["common_animation"]["bank"]["clips"][0]["length"] = kOwnBankLength + 1;
  });
  REQUIRE(fs::file_size(path) == size);
  fs::last_write_time(path, modified);
  const auto edited = fixture.Load();
  CHECK(edited->common_animation != first->common_animation);
  CHECK(edited->common_animation->bank.clips.front().length ==
        kOwnBankLength + 1);
  CHECK(first->common_animation->bank.clips.front().length == kOwnBankLength);
}

TEST_CASE("Cached archetype templates independently reload named components",
          "[content-models][archetype-definitions]") {
  const ArchetypeTemplateFixture fixture;
  const auto& root = fixture.root;
  const auto first = fixture.Load();
  const auto old_length = first->battle_animation->bank.clips.front().length;
  root.EditGltf(content::kShpModelDirectory, kLenderStem,
                [&](content::JsonDocument& gltf) {
                  gltf["asset"]["extras"]["vs"]["sequences"][0]["animation"]
                      ["bank"]["clips"][0]["length"] = old_length + 1;
                });
  const auto edited = fixture.Load();
  CHECK(edited->common_animation == first->common_animation);
  CHECK(edited->battle_animation->bank.clips.front().length == old_length + 1);
  CHECK(first->battle_animation->bank.clips.front().length == old_length);
  const auto path = SampleGltf(root);
  const auto saved = ReadModel(path);
  REQUIRE(fs::remove(path));
  fixture.Refuse("untitled-079.gltf");
  WriteFile(path, saved);
  const auto restored = fixture.Load();
  CHECK(restored->common_animation == first->common_animation);
  CHECK(restored->battle_animation == edited->battle_animation);
}

TEST_CASE("Archetype template retention is bounded without expiring owners",
          "[content-models][archetype-definitions]") {
  const ArchetypeTemplateFixture fixture(6);
  const auto held = fixture.Load()->common_animation;
  std::weak_ptr<const content::SeqFile> evicted;
  std::weak_ptr<const content::SeqFile> recent;
  for (int index = 1; index < 6; ++index) {
    const auto definition = fixture.Load(index);
    if (index == 1) evicted = definition->common_animation;
    recent = definition->common_animation;
  }
  CHECK(evicted.expired());
  CHECK_FALSE(recent.expired());
  CHECK(held->bank.clips.front().length == kOwnBankLength);
  CHECK(fixture.Load()->common_animation == held);
}

TEST_CASE("Typed archetypes retain declared banks without binding them",
          "[content-models][archetype-definitions]") {
  const ModelRoot root(ZudSources(
      {{.path = std::string(kZudPath), .bytes = EncodedZud(SampleZud())}}));
  REQUIRE(root.Convert().archetypes.converted == 1);
  EditArchetype(root, [](content::JsonDocument& json) {
    auto document =
        VS::test_support::Required(content::ActorArchetypeOf(json, "sample"));
    auto bank = SampleBank();
    bank.clips.front().rotations.resize(1);
    document.battle_animation =
        content::SeqFile{.bones = 1, .bank = std::move(bank)};
    json = content::ActorArchetypeJson(document);
  });
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const auto definition =
      VS::test_support::Required(content::LoadActorArchetypeDefinition(
          *content::DataStore::Get(), "archetype.untitled-z001u00"));
  if (!definition->body || !definition->battle_animation) {
    FAIL("missing declared components");
  }
  CHECK(definition->body->shp.bones.size() == 2);
  CHECK(definition->battle_animation->bones == 1);
  const auto refused = content::ValidateActorAnimationBinding(
      *definition, *definition->battle_animation);
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().contains("animation has 1 bones; the body has 2"));
}

TEST_CASE("Typed archetypes retain their components after store teardown",
          "[content-models][archetype-definitions]") {
  std::shared_ptr<const content::ActorArchetypeDefinition> definition;
  {
    const ModelRoot root(ZudSources(
        {{.path = std::string(kZudPath), .bytes = EncodedZud(SampleZud())}}));
    REQUIRE(root.Convert().archetypes.converted == 1);
    content::DataStore::ScopedOverride restore;
    REQUIRE(content::DataStore::Open(root.Root()).has_value());
    definition =
        VS::test_support::Required(content::LoadActorArchetypeDefinition(
            *content::DataStore::Get(), "archetype.untitled-z001u00"));
  }
  CheckTypedArchetypeBanks(*definition);
  if (!definition->body) FAIL("missing retained body");
  CHECK(definition->body->shp.bones.size() == kSampleBones);
}

void EnlargeBankMotion(content::SeqBank& bank) {
  bank.motion.push_back(
      content::SeqUnread{.bytes = Bytes(70000, std::byte{1})});
  bank.motion.push_back(content::SeqTrack{.start = content::SeqStart::kVector,
                                          .initial = {},
                                          .commands = {},
                                          .terminated = true});
  bank.clips.front().root = content::SeqOwn{.element = bank.motion.size() - 1};
}

void EnlargeOwnAnimation(content::JsonDocument& json) {
  auto document =
      VS::test_support::Required(content::ActorArchetypeOf(json, "sample"));
  auto* file = std::get_if<content::SeqFile>(&document.common_animation);
  if (file == nullptr) FAIL("sample needs an own common bank");
  EnlargeBankMotion(file->bank);
  json = content::ActorArchetypeJson(document);
}

void EditNamedBank(const ModelRoot& root, const content::SeqBank& bank) {
  root.EditGltf(
      content::kShpModelDirectory, kLenderStem,
      [&bank](content::JsonDocument& gltf) {
        gltf["asset"]["extras"]["vs"]["sequences"][0]["animation"]["bank"] =
            content::SeqBankJson(bank);
      });
}

void CheckNamedBankRejectsMissingClip(const ModelRoot& root,
                                      const content::DataStore& store,
                                      content::SeqBank bank) {
  bank.map.front() = static_cast<std::uint8_t>(bank.clips.size());
  EditNamedBank(root, bank);
  const auto invalid = content::LoadCharacterAnimationDefinition(
      store, "animation.untitled-079.common");
  REQUIRE_FALSE(invalid.has_value());
  CHECK(invalid.error().contains("missing clip"));
}

TEST_CASE("Typed model banks validate events without a game stride table",
          "[content-models][model-definitions][native-event-banks]") {
  const ModelRoot root(
      {{.path = std::string(kBankPath), .bytes = SampleSeq()},
       {.path = "OBJ/4F.SHP", .bytes = OwningShp(ModelRoot::kFirstLba)}});
  REQUIRE(root.Convert().characters.converted == 1);
  auto bank = SampleBank();
  bank.clips.front().events = bank.motion.size();
  bank.motion.push_back(
      content::SeqEvents{.events = {{.frame = 0, .op = 5, .arguments = {9, 50}},
                                    {.frame = 1, .op = 41, .arguments = {1, 2}},
                                    {.frame = 2, .op = 0, .arguments = {}}}});
  EditNamedBank(root, bank);
  root.EditGltf(content::kShpModelDirectory, kLenderStem,
                [&bank](content::JsonDocument& gltf) {
                  gltf["asset"]["extras"]["vs"]["sequence"] =
                      content::SeqBankJson(bank);
                });
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const auto& store = *content::DataStore::Get();
  const auto model =
      VS::test_support::Required(content::LoadCharacterModelDefinition(
          store, "model.character.untitled-079"));
  const auto animation =
      VS::test_support::Required(content::LoadCharacterAnimationDefinition(
          store, "animation.untitled-079.common"));
  CHECK(model->embedded_sequence == bank);
  CHECK(animation->animation.file.bank == bank);
  const auto legacy = content::LoadConvertedSequence(store, root.Read(0));
  REQUIRE_FALSE(legacy.has_value());
  CHECK(legacy.error().contains("stride table"));
}

TEST_CASE("Typed named banks exceed legacy map and motion-offset capacities",
          "[content-models][model-definitions][native-owned-banks]") {
  const bool large_map = GENERATE(true, false);
  const ModelRoot root(
      {{.path = std::string(kBankPath), .bytes = SampleSeq()},
       {.path = "OBJ/4F.SHP", .bytes = OwningShp(ModelRoot::kFirstLba)}});
  REQUIRE(root.Convert().characters.converted == 1);
  auto expected = SampleBank();
  if (large_map) {
    expected.map.resize(300, std::uint8_t{0});
  } else {
    EnlargeBankMotion(expected);
  }
  EditNamedBank(root, expected);
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const auto& store = *content::DataStore::Get();
  const auto animation =
      VS::test_support::Required(content::LoadCharacterAnimationDefinition(
          store, "animation.untitled-079.common"));
  CHECK(animation->animation.file.bank == expected);
  const auto legacy = content::LoadConvertedSequence(store, root.Read(0));
  REQUIRE_FALSE(legacy.has_value());
  CHECK(legacy.error().contains(large_map ? "300 entries" : "motion offset"));
  CheckNamedBankRejectsMissingClip(root, store, expected);
  CHECK(VS::test_support::Required(
            content::ResolveSeqMapping(animation->animation.file.bank, 0)) ==
        std::optional<std::uint8_t>{0});
}

TEST_CASE("Typed archetypes read native banks beyond legacy motion offsets",
          "[content-models][archetype-definitions]") {
  const ModelRoot root(ZudSources(
      {{.path = std::string(kZudPath), .bytes = EncodedZud(SampleZud())}}));
  REQUIRE(root.Convert().archetypes.converted == 1);
  EditArchetype(root, EnlargeOwnAnimation);
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const auto& store = *content::DataStore::Get();
  const auto definition =
      VS::test_support::Required(content::LoadActorArchetypeDefinition(
          store, "archetype.untitled-z001u00"));
  if (!definition->common_animation) FAIL("missing expanded common bank");
  const auto& bank = definition->common_animation->bank;
  CHECK(std::get<content::SeqOwn>(bank.clips.front().root).element ==
        bank.motion.size() - 1);
  const auto refused =
      content::LoadConvertedArchetype(store, root.Read(kZudRead));
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().contains("motion offset"));
}

TEST_CASE("Typed model bodies own embedded banks beyond legacy motion offsets",
          "[content-models][model-definitions][native-embedded-banks]") {
  const ModelRoot root(
      {{.path = "OBJ/4F.SHP", .bytes = Encoded(SampleShp(false))}});
  REQUIRE(root.Convert().characters.converted == 1);
  auto bank = SampleBank();
  EnlargeBankMotion(bank);
  root.EditGltf(content::kShpModelDirectory, kLenderStem,
                [&bank](content::JsonDocument& gltf) {
                  gltf["asset"]["extras"]["vs"]["sequence"] =
                      content::SeqBankJson(bank);
                });
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const auto& store = *content::DataStore::Get();
  const auto model =
      VS::test_support::Required(content::LoadCharacterModelDefinition(
          store, "model.character.untitled-079"));
  CHECK(model->shp.sequence.empty());
  CHECK(model->embedded_sequence == bank);
  const auto legacy = content::LoadConvertedModel(store, root.Read(0));
  REQUIRE_FALSE(legacy.has_value());
  CHECK(legacy.error().contains("motion offset"));
}

TEST_CASE("Typed embedded-bank reloads distinguish removal from invalid data",
          "[content-models][model-definitions][native-embedded-banks]") {
  const ModelRoot root(
      {{.path = "OBJ/4F.SHP", .bytes = Encoded(SampleShp(false))}});
  REQUIRE(root.Convert().characters.converted == 1);
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const auto& store = *content::DataStore::Get();
  const auto original =
      VS::test_support::Required(content::LoadCharacterModelDefinition(
          store, "model.character.untitled-079"));
  root.EditGltf(content::kShpModelDirectory, kLenderStem,
                [](content::JsonDocument& gltf) {
                  gltf["asset"]["extras"]["vs"]["sequence"] = nullptr;
                });
  const auto cleared =
      VS::test_support::Required(content::LoadCharacterModelDefinition(
          store, "model.character.untitled-079"));
  CHECK_FALSE(cleared->embedded_sequence.has_value());
  CHECK(original->embedded_sequence == SampleBank());
  root.EditGltf(
      content::kShpModelDirectory, kLenderStem,
      [](content::JsonDocument& gltf) {
        auto bank = SampleBank();
        bank.map.front() = static_cast<std::uint8_t>(bank.clips.size());
        gltf["asset"]["extras"]["vs"]["sequence"] = content::SeqBankJson(bank);
      });
  const auto refused = content::LoadCharacterModelDefinition(
      store, "model.character.untitled-079");
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().contains("missing clip"));
}

void WriteSpeciesTable(const ModelRoot& root,
                       const content::CatalogTableSource& source,
                       std::string_view csv) {
  auto path = root.Root() / source.file;
  fs::create_directories(path.parent_path());
  WriteFile(path, std::as_bytes(std::span(csv)));
  path.replace_extension(".schema.json");
  const auto schema = content::FormatTableSchema(source.spec);
  WriteFile(path, std::as_bytes(std::span(schema)));
}

std::vector<content::CatalogTableSource> WriteArchetypeSpecies(
    const ModelRoot& root) {
  const auto plans = content::BodyPlanCatalogSources();
  WriteSpeciesTable(root, plans[0], "id\nbody.fixture\n");
  WriteSpeciesTable(root, plans[1],
                    "id,body_plan,part,order,bone,name\n"
                    "part.fixture.target,body.fixture,target,0,1,Target\n");
  const auto species = content::SpeciesCatalogSource();
  WriteSpeciesTable(root, species,
                    "id,name,class,body_plan,archetype,legacy_kind\n"
                    "species.fixture,text.species.fixture,beast,body.fixture,"
                    "archetype.untitled-z001u00,\n");
  return {plans[0], plans[1], species};
}

content::NativeTextCatalog ArchetypeSpeciesNames() {
  content::NativeTextCatalog names;
  names.strings.emplace("text.species.fixture",
                        VS::test_support::Required(content::ParseNativeText(
                            "Fixture", "text.species.fixture")));
  return names;
}

content::SpeciesBodyResolver ArchetypeBodyResolver(
    const content::DataStore& store) {
  return
      [&store](std::string_view id) -> std::expected<std::size_t, std::string> {
        auto definition = content::LoadActorArchetypeDefinition(store, id);
        if (!definition) return std::unexpected(definition.error());
        return (*definition)->body->shp.bones.size();
      };
}

std::expected<content::SpeciesCatalog, std::string> LoadArchetypeSpecies(
    const content::CatalogDatabase& database, const content::DataStore& store) {
  auto plans = content::LoadBodyPlans(database);
  if (!plans) return std::unexpected(plans.error());
  return content::SpeciesCatalog::Load(database, std::move(*plans),
                                       ArchetypeBodyResolver(store),
                                       ArchetypeSpeciesNames());
}

std::vector<extract::SourceFile> ArchetypeSpeciesSources() {
  auto one_bone = SampleShp(false);
  one_bone.bones.resize(1);
  one_bone.sequence.clear();
  one_bone.groups = {{.bone = 0, .end = one_bone.groups.back().end}};
  auto sources = ZudSources(
      {{.path = std::string(kZudPath), .bytes = EncodedZud(SampleZud())}});
  sources.push_back({.path = "OBJ/51.SHP", .bytes = Encoded(one_bone)});
  return sources;
}

TEST_CASE(
    "Cached species revalidate the resolved archetype body",
    "[content-models][archetype-definitions][species-catalog][catalog-cache]") {
  const ModelRoot root(ArchetypeSpeciesSources());
  REQUIRE(root.Convert().archetypes.converted == 1);
  const auto tables = WriteArchetypeSpecies(root);
  const std::array identities{content::CatalogIdentitySource{
      .table = "archetypes", .ids = {"archetype.untitled-z001u00"}}};
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const auto& store = *content::DataStore::Get();
  const auto database = VS::test_support::Required(
      content::CatalogDatabase::Load(root.Root(), tables, true, identities));
  REQUIRE(LoadArchetypeSpecies(database, store).has_value());
  REQUIRE(database.PublishCache().has_value());
  const auto cached = VS::test_support::Required(
      content::CatalogDatabase::Load(root.Root(), tables, true, identities));
  REQUIRE(cached.CacheHit());
  EditArchetype(root, [](content::JsonDocument& json) {
    json["body"] = {{"model", "model.character.untitled-081"}};
    json["common_animation"] = nullptr;
    json["battle_animation"] = nullptr;
  });
  const auto changed = LoadArchetypeSpecies(cached, store);
  REQUIRE_FALSE(changed.has_value());
  CHECK(changed.error().contains("column 'body_plan'"));
  CHECK(changed.error().contains("bone 1"));
}

std::string EnemyBindingTable(
    const content::TableSpec& spec,
    const std::map<std::string_view, std::string_view>& values) {
  std::vector<std::string> row;
  for (const auto& column : spec.columns) {
    const auto found = values.find(column.name);
    row.emplace_back(found == values.end() ? "0" : found->second);
  }
  const std::array rows{row};
  return content::FormatTable(spec, rows);
}

std::vector<content::CatalogTableSource> WriteArchetypeEnemies(
    const ModelRoot& root) {
  auto tables = WriteArchetypeSpecies(root);
  WriteSpeciesTable(root, tables[1],
                    "id,body_plan,part,order,bone,name\n"
                    "part.fixture.target,body.fixture,target,0,0,Target\n");
  const auto enemies = content::EnemyCatalogSources();
  const std::array texts{
      EnemyBindingTable(enemies[0].spec, {{"id", "enemy.fixture"},
                                          {"extends", ""},
                                          {"species", "species.fixture"},
                                          {"name", ""},
                                          {"archetype", ""},
                                          {"loadout", "loadout.empty"},
                                          {"loot", "loot.empty"},
                                          {"movement_class", "walk"},
                                          {"gait_class", "none"},
                                          {"status_immunities", "none"},
                                          {"mobility", "none"},
                                          {"default_target_part", "target"},
                                          {"tile_step_limit", "1"},
                                          {"relation_category", "passive"},
                                          {"flee_rule", "below-quarter-hp"},
                                          {"avoided_trap_marks", "none"}}),
      EnemyBindingTable(enemies[1].spec, {{"id", "part.enemy.fixture"},
                                          {"enemy", "enemy.fixture"},
                                          {"part", "target"},
                                          {"actions", "actions.fixture"}}),
      content::FormatTable(enemies[2].spec, {}),
      content::FormatTable(enemies[3].spec, {}),
      content::FormatTable(enemies[4].spec, {}),
      std::string("id\nactions.fixture\n"),
      std::string("id,set,order,action,animation,refuse_animation\n"
                  "binding.fixture,actions.fixture,0,none,animation.untitled-"
                  "079.common,"
                  "disabled\n"),
      content::FormatTable(enemies[7].spec, {}),
      std::string("id,legacy_model_id,secondary_body,model_less\n"
                  "enemy.fixture,196,,disabled\n")};
  for (std::size_t index = 0; index < enemies.size(); ++index) {
    WriteSpeciesTable(root, enemies[index], texts[index]);
    tables.push_back(enemies[index]);
  }
  return tables;
}

std::expected<content::EnemyCatalog, std::string> LoadArchetypeEnemies(
    const content::CatalogDatabase& database, const content::DataStore& store) {
  auto species = LoadArchetypeSpecies(database, store);
  if (!species) return std::unexpected(species.error());
  content::EquipmentTemplateCatalog equipment;
  auto loadouts = VS::test_support::Required(content::LoadoutCatalog::Parse(
      "id,extends,weapon,shield,accessory,unarmed_name\nloadout.empty,,,,,\n",
      "id,loadout,part,armor\n",
      [&equipment](content::LoadoutEquipmentKind kind, std::string_view id) {
        return equipment.Validate(kind, id);
      },
      {}));
  auto loot = VS::test_support::Required(
      content::EnemyLootCatalog::Create({{.id = "loot.empty", .rolls = {}}}));
  return content::EnemyCatalog::Load(
      database,
      {.species = std::move(*species),
       .equipment = std::move(equipment),
       .loadouts = std::move(loadouts),
       .loot = std::move(loot),
       .actions = {}},
      ArchetypeSpeciesNames(), ArchetypeBodyResolver(store),
      [&store](std::string_view archetype,
               std::string_view animation) -> std::expected<void, std::string> {
        auto body = content::LoadActorArchetypeDefinition(store, archetype);
        if (!body) return std::unexpected(body.error());
        auto bank = content::LoadCharacterAnimationDefinition(store, animation);
        if (!bank) return std::unexpected(bank.error());
        return content::ValidateActorAnimationBinding(**body,
                                                      (*bank)->animation.file);
      });
}

content::CatalogDatabase ArchetypeEnemyDatabase(
    const ModelRoot& root,
    std::span<const content::CatalogTableSource> tables) {
  const std::array identities{
      content::CatalogIdentitySource{.table = "archetypes",
                                     .ids = {"archetype.untitled-z001u00"}},
      content::CatalogIdentitySource{.table = "animations",
                                     .ids = {"animation.untitled-079.common"}},
      content::CatalogIdentitySource{.table = "character-models", .ids = {}},
      content::CatalogIdentitySource{.table = "actions", .ids = {}},
      content::CatalogIdentitySource{.table = "loadouts",
                                     .ids = {"loadout.empty"}},
      content::CatalogIdentitySource{.table = "loot", .ids = {"loot.empty"}}};
  return VS::test_support::Required(
      content::CatalogDatabase::Load(root.Root(), tables, true, identities));
}

TEST_CASE(
    "Cached enemies revalidate actual special animation compatibility",
    "[content-models][enemy-catalog][actor-animation-binding][catalog-cache]") {
  const ModelRoot root(ArchetypeSpeciesSources());
  REQUIRE(root.Convert().archetypes.converted == 1);
  const auto tables = WriteArchetypeEnemies(root);
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const auto& store = *content::DataStore::Get();
  const auto database = ArchetypeEnemyDatabase(root, tables);
  const auto original = LoadArchetypeEnemies(database, store);
  if (!original) FAIL(original.error());
  REQUIRE(database.PublishCache().has_value());
  const auto cached = ArchetypeEnemyDatabase(root, tables);
  REQUIRE(cached.CacheHit());
  EditArchetype(root, [](content::JsonDocument& json) {
    json["body"] = {{"model", "model.character.untitled-081"}};
    json["common_animation"] = nullptr;
    json["battle_animation"] = nullptr;
  });
  const auto changed = LoadArchetypeEnemies(cached, store);
  REQUIRE_FALSE(changed.has_value());
  CHECK(changed.error().contains("animation has 2 bones; the body has 1"));
  CHECK(
      original->Definitions().front().parts.front().actions.front().animation ==
      "animation.untitled-079.common");
}

void WriteEnemyGraph(const ModelRoot& root) {
  static_cast<void>(WriteArchetypeEnemies(root));
  WriteSpeciesTable(
      root, content::EnemyCatalogSources().back(),
      "id,legacy_model_id,secondary_body,model_less\n"
      "enemy.fixture,196,model.character.untitled-081,disabled\n");
  for (const auto& table : content::EnemyCatalogGraphSources()) {
    if (!fs::exists(root.Root() / table.file)) {
      WriteSpeciesTable(root, table, content::FormatTable(table.spec, {}));
    }
  }
  const auto loadouts = content::LoadoutCatalogSources();
  WriteSpeciesTable(
      root, loadouts[0],
      "id,extends,weapon,shield,accessory,unarmed_name\nloadout.empty,,,,,\n");
  WriteSpeciesTable(root, loadouts[1],
                    "id,loadout,part,armor\n"
                    "armor.fixture,loadout.empty,target,armor.fixture\n");
  const auto loot = content::EnemyLootCatalogSources();
  WriteSpeciesTable(root, loot[0], "id\nloot.empty\n");
  WriteSpeciesTable(root, loot[1],
                    "id,loot,order,source,limb,chance_num,chance_den\n"
                    "roll.fixture,loot.empty,0,equipped-armor,target,42,255\n");
  const auto armor = content::ArmorTemplateCatalogSource();
  WriteSpeciesTable(
      root, armor,
      EnemyBindingTable(armor.spec, {{"id", "armor.fixture"},
                                     {"extends", ""},
                                     {"item", "helm.fixture"},
                                     {"material", "material.iron"},
                                     {"model", "none"},
                                     {"current_dp", "500"},
                                     {"max_dp", "700"}}));
}

content::MaterialCatalog EnemyGraphMaterials() {
  auto materials = content::OriginalMaterialDefinitions();
  for (std::size_t index = 0; index < materials.size(); ++index) {
    materials[index].id = content::kMaterialIds[index];
    materials[index].legacy_id = static_cast<std::uint32_t>(index);
  }
  return materials;
}

content::ItemCatalog EnemyGraphItems(bool accessory = false) {
  return VS::test_support::Required(
      content::ItemCatalog::Create({{"helm.fixture", accessory ? 207U : 143U,
                                     accessory ? content::ItemKind::kAccessory
                                               : content::ItemKind::kHelm}}));
}

content::CatalogDatabase EnemyGraphDatabase(const content::DataStore& store) {
  const auto resources = VS::test_support::Required(
      content::EnemyCatalogResourceIdentities(store));
  std::vector<content::CatalogIdentitySource> identities(resources.begin(),
                                                         resources.end());
  identities.push_back({.table = "items", .ids = {"helm.fixture"}});
  identities.push_back({.table = "materials", .ids = {"material.iron"}});
  identities.push_back({.table = "actions", .ids = {}});
  return VS::test_support::Required(content::CatalogDatabase::Load(
      store.Root(), content::EnemyCatalogGraphSources(), true, identities));
}

const content::DataStore& OpenEnemyGraph(const ModelRoot& root) {
  REQUIRE(root.Convert().archetypes.converted == 1);
  WriteEnemyGraph(root);
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  return *content::DataStore::Get();
}

content::EnemyCatalog OwnedEnemyGraph() {
  const ModelRoot root(ArchetypeSpeciesSources());
  content::DataStore::ScopedOverride restore;
  const auto& store = OpenEnemyGraph(root);
  const auto database = EnemyGraphDatabase(store);
  return VS::test_support::Required(content::LoadEnemyCatalogGraph(
      database, store, ArchetypeSpeciesNames(), EnemyGraphItems(),
      EnemyGraphMaterials(), {}));
}

TEST_CASE("Complete enemy graphs own SQL-resolved equipment and loot",
          "[content-models][enemy-catalog-graph]") {
  const auto graph = OwnedEnemyGraph();
  const auto& dependencies = graph.Dependencies();
  const auto& definition = graph.Definitions().front();
  const auto* loadout = dependencies.loadouts.Get(definition.loadout);
  if (loadout == nullptr) FAIL("missing owned loadout");
  CHECK(loadout->armor.front().part == "target");
  const auto& armor =
      dependencies.equipment.ArmorTemplates().Definitions().front();
  CHECK(armor.durability.dp == 500);
  CHECK(dependencies.equipment.ArmorTemplates().Items().Get(armor.item) !=
        nullptr);
  const auto* loot = dependencies.loot.Get(definition.loot);
  if (loot == nullptr) FAIL("missing owned loot");
  CHECK(loot->rolls.front().chance.numerator == 42);
  CHECK(loot->rolls.front().chance.denominator == 255);
}

TEST_CASE(
    "Owned enemy graphs retain explicit actor and secondary model bindings",
    "[content-models][enemy-catalog-graph][enemy-actor-bindings]") {
  const auto graph = OwnedEnemyGraph();
  const auto& definition = graph.Definitions().front();
  CHECK(definition.actor.legacy_model_id == 196);
  CHECK(definition.actor.secondary_body == "model.character.untitled-081");
}

TEST_CASE("Cached complete enemy graphs revalidate concrete dependencies",
          "[content-models][enemy-catalog-graph][catalog-cache]") {
  const ModelRoot root(ArchetypeSpeciesSources());
  content::DataStore::ScopedOverride restore;
  const auto& store = OpenEnemyGraph(root);
  const auto database = EnemyGraphDatabase(store);
  auto names = ArchetypeSpeciesNames();
  const auto original = VS::test_support::Required(
      content::LoadEnemyCatalogGraph(database, store, names, EnemyGraphItems(),
                                     EnemyGraphMaterials(), {}));
  REQUIRE(database.PublishCache().has_value());
  const auto cached = EnemyGraphDatabase(store);
  REQUIRE(cached.CacheHit());
  bool accessory = false;
  SECTION("changed body invalidates the special animation binding") {
    EditArchetype(root, [](content::JsonDocument& json) {
      json["body"] = {{"model", "model.character.untitled-081"}};
      json["common_animation"] = nullptr;
      json["battle_animation"] = nullptr;
    });
  }
  SECTION("removed native text") { names.strings.clear(); }
  SECTION("changed item kind") { accessory = true; }
  SECTION("invalid secondary body payload") {
    root.EditGltf(content::kShpModelDirectory, kFourBitStem,
                  [](content::JsonDocument& gltf) {
                    gltf["asset"]["extras"]["vs"]["schema_version"] = 999;
                  });
  }
  const auto refused = content::LoadEnemyCatalogGraph(
      cached, store, names, EnemyGraphItems(accessory), EnemyGraphMaterials(),
      {});
  REQUIRE_FALSE(refused.has_value());
  CHECK_FALSE(refused.error().empty());
  CHECK(original.Definitions().front().name == "text.species.fixture");
}

TEST_CASE("Enemy graph identities reject absent registration and stale sources",
          "[content-models][enemy-catalog-graph]") {
  const bool converted = GENERATE(false, true);
  const ModelRoot root(ArchetypeSpeciesSources());
  if (converted) REQUIRE(root.Convert().archetypes.converted == 1);
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const auto& store = *content::DataStore::Get();
  if (converted) {
    REQUIRE(content::EnemyCatalogResourceIdentities(store).has_value());
    auto bytes = EncodedZud(SampleZud());
    bytes.front() ^= std::byte{1};
    WriteFile(root.Root() / "disc" / kZudPath, bytes);
  }
  const auto refused = content::EnemyCatalogResourceIdentities(store);
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().contains(converted ? kZudPath
                                           : "missing conversion manifest"));
}

TEST_CASE("Enemy catalog resource snapshots expire between graph reads",
          "[content-models][enemy-catalog-graph][enemy-resource-scope]") {
  const ModelRoot root(ArchetypeSpeciesSources());
  REQUIRE(root.Convert().archetypes.converted == 1);
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const auto& store = *content::DataStore::Get();
  content::EnemyCatalogResourceScope original(store);
  constexpr auto kArchetype = "archetype.untitled-z001u00";
  constexpr auto kAnimation = "animation.untitled-079.common";
  REQUIRE(original.ValidateAnimation(kArchetype, kAnimation).has_value());
  EditArchetype(root, [](content::JsonDocument& json) {
    json["body"] = {{"model", "model.character.untitled-081"}};
    json["common_animation"] = nullptr;
    json["battle_animation"] = nullptr;
  });
  content::EnemyCatalogResourceScope changed(store);
  CHECK(original.ValidateAnimation(kArchetype, kAnimation).has_value());
  CHECK_FALSE(changed.ValidateAnimation(kArchetype, kAnimation).has_value());
  CHECK(VS::test_support::Required(original.BodyBoneCount(kArchetype)) == 2);
  CHECK(VS::test_support::Required(changed.BodyBoneCount(kArchetype)) == 1);
}

TEST_CASE("Enemy archetypes share child snapshots only within their graph read",
          "[content-models][enemy-catalog-graph][enemy-resource-scope]") {
  const ArchetypeTemplateFixture fixture(2);
  content::EnemyCatalogResourceScope scope(*fixture.store);
  const auto first =
      VS::test_support::Required(scope.Archetype("archetype.untitled-z001u00"));
  fixture.root.EditGltf(content::kShpModelDirectory, kLenderStem,
                        [](content::JsonDocument& gltf) {
                          gltf["asset"]["extras"]["vs"]["schema_version"] = 999;
                        });
  const auto second =
      VS::test_support::Required(scope.Archetype("archetype.untitled-z001u01"));
  CHECK(first->id != second->id);
  CHECK(first->body == second->body);
  CHECK(first->battle_animation == second->battle_animation);
  content::EnemyCatalogResourceScope changed(*fixture.store);
  CHECK_FALSE(changed.Archetype("archetype.untitled-z001u01").has_value());
}

TEST_CASE("Enemy catalog scopes retry failures without aliasing identities",
          "[content-models][enemy-catalog-graph][enemy-resource-scope]") {
  const ModelRoot root(ArchetypeSpeciesSources());
  REQUIRE(root.Convert().archetypes.converted == 1);
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  content::EnemyCatalogResourceScope scope(*content::DataStore::Get());
  content::JsonDocument original_body;
  EditArchetype(root, [&original_body](content::JsonDocument& json) {
    original_body = json["body"];
    json["body"] = {{"model", "model.missing"}};
  });
  CHECK_FALSE(scope.BodyBoneCount("archetype.untitled-z001u00").has_value());
  EditArchetype(root, [&original_body](content::JsonDocument& json) {
    json["body"] = original_body;
  });
  CHECK(VS::test_support::Required(
            scope.BodyBoneCount("archetype.untitled-z001u00")) == 2);
  REQUIRE(scope
              .ValidateAnimation("archetype.untitled-z001u00",
                                 "animation.untitled-079.common")
              .has_value());
  CHECK_FALSE(
      scope.ValidateAnimation("archetype.untitled-z001u00", "animation.missing")
          .has_value());
  CHECK_FALSE(scope
                  .ValidateAnimation("archetype.missing",
                                     "animation.untitled-079.common")
                  .has_value());
}

// Why the archetype converter refuses `sources`, run after the models when
// `models` is set.
std::string ZudRefusal(const std::vector<extract::SourceFile>& sources,
                       bool models) {
  const ModelRoot root(sources);
  if (models) {
    const auto converted = extract::ConvertDiscModels(root.Root(), false);
    INFO(ErrorOf(converted));
    REQUIRE(converted.has_value());
  }
  return ErrorOf(extract::ConvertDiscArchetypes(root.Root(), false));
}

TEST_CASE("Every ZUD bundle needs whole sections and its models converted",
          "[content-models][zud]") {
  struct Refused {
    std::vector<extract::SourceFile> sources;
    std::string_view error;
    bool models = true;
  };
  const auto sources = [](const content::ZudFile& zud, bool program = true) {
    return ZudSources(
        {{.path = std::string(kZudPath), .bytes = EncodedZud(zud)}}, program);
  };
  content::ZudFile padded = SampleZud();
  padded.identity.back() = 1;
  content::ZudFile armed = SampleZud();
  armed.sections.at(SectionIndex(content::ZudSection::kWeapon)) = {
      std::byte{1}};
  content::ZudFile bodiless = SampleZud();
  bodiless.sections.at(SectionIndex(content::ZudSection::kBody)).clear();
  Bytes cut = EncodedZud(SampleZud());
  cut.pop_back();
  const std::vector<Refused> refusals{
      {sources(SampleZud(), false),
       "MAP/Z001U00.ZUD needs BATTLE/BATTLE.PRG, which files.tsv does not "
       "list"},
      {sources(SampleZud()),
       "MAP/Z001U00.ZUD: its body is OBJ/4F.SHP, which has no current", false},
      {sources(padded), "MAP/Z001U00.ZUD: identity byte 7 is 1, not 0"},
      {sources(armed), "MAP/Z001U00.ZUD: its weapon is no WEP files.tsv lists"},
      {sources(bodiless), "MAP/Z001U00.ZUD has no body"},
      {ZudSources({{.path = std::string(kZudPath), .bytes = cut}}),
       "MAP/Z001U00.ZUD: the battle animation section's"},
  };
  for (const Refused& refused : refusals) {
    const std::string error = ZudRefusal(refused.sources, refused.models);
    INFO(error);
    CHECK(error.contains(refused.error));
  }
}

}  // namespace
