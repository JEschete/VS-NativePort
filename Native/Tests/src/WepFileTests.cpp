#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <numbers>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/ActorRecord.hpp"
#include "Actors/ActorTexture.hpp"
#include "Actors/AppearanceTransition.hpp"
#include "Actors/ModelRenderingLive.hpp"
#include "Actors/SkeletonLive.hpp"
#include "Actors/SkeletonLiveState.hpp"
#include "Actors/WeaponGeometry.hpp"
#include "Actors/WeaponModel.hpp"
#include "Content/ActorAssetsLive.hpp"
#include "Content/ArmorTemplateCatalog.hpp"
#include "Content/ConvertedModels.hpp"
#include "Content/EnemyCatalogLoading.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/MaterialCatalog.hpp"
#include "Content/NativeImage.hpp"
#include "Content/ShpFile.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/WepFile.hpp"
#include "Content/WepModelFiles.hpp"
#include "Extract/AssetLabels.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/ImageFilesWriter.hpp"
#include "Extract/ModelAuthoring.hpp"
#include "Extract/ModelNaming.hpp"
#include "Extract/ShpModelConversion.hpp"
#include "Extract/WepModelConversion.hpp"
#include "Legacy/Psx.hpp"
#include "Render/Display.hpp"
#include "Render/DrawList.hpp"
#include "Render/Frame.hpp"
#include "Render/FrameDrawListProbe.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/ModelDraw.hpp"
#include "Render/ModelGeometryLive.hpp"
#include "Render/ModelWorkspace.hpp"
#include "Render/PageSpace.hpp"
#include "Render/PaletteAnimationLive.hpp"
#include "Render/Render.hpp"
#include "Render/Textures.hpp"
#include "TestSupport/LiveProjection.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/WeaponFixture.hpp"

namespace {

namespace fs = std::filesystem;
namespace content = VS::Content;
namespace extract = VS::Extract;
using Bytes = std::vector<std::byte>;
using Quaternion = std::array<double, 4>;
using VS::test_support::ErrorOf;
using VS::test_support::ExtractedModels;
using VS::test_support::LoadModel;
using VS::test_support::ModelRoot;
using VS::test_support::ParseGltf;
using VS::test_support::Polygon;
using VS::test_support::ReadModel;

using VS::test_support::weapon::Bone;
using VS::test_support::weapon::kQuarterTurn;
using VS::test_support::weapon::kRootParent;
using VS::test_support::weapon::kSampleWidthByte;
using VS::test_support::weapon::SampleTexture;
using VS::test_support::weapon::SampleWep;

constexpr std::size_t kModelSizeAt = 0x0C;
constexpr std::size_t kModelAt = 0x10;
constexpr std::size_t kBoneCountAt = 4;
constexpr std::size_t kFlagsAt = 4;  // from the texture's size field
constexpr std::size_t kWidthAt = 5;
constexpr std::size_t kHeightAt = 6;
constexpr std::size_t kPaletteWordsAt = 7;
constexpr std::size_t kPastPaletteEntry = 50;
constexpr std::uint16_t kStrayColor = 0x1234;
constexpr std::uint8_t kFarIndex = 60;
constexpr std::size_t kExtractedWeaponCount = 127;
constexpr std::size_t kWeaponBones = 3;
constexpr double kTolerance = 1e-12;
constexpr double kHalfRoot2 = std::numbers::sqrt2 / 2.0;
// The file stem and id a fixture disc gives OBJ\01.WEP: no workshop names it,
// so it is untitled by its number.
constexpr std::string_view kDiscStem = "untitled-001";
constexpr std::string_view kDiscId = "model.weapon.untitled-001";

std::int32_t ReadI32(std::span<const std::byte> bytes, std::size_t at) {
  std::int32_t value = 0;
  std::memcpy(&value, &bytes[at], sizeof value);
  return value;
}

void WriteI32(Bytes& bytes, std::size_t at, std::int32_t value) {
  std::memcpy(&bytes[at], &value, sizeof value);
}

// Where the texture's size field is: after the model section.
std::size_t TextureAt(std::span<const std::byte> bytes) {
  return kModelAt + static_cast<std::size_t>(ReadI32(bytes, kModelSizeAt));
}

Bytes Encoded(const content::WepFile& wep) {
  auto bytes = content::EncodeWep(wep);
  INFO(ErrorOf(bytes));
  REQUIRE(bytes.has_value());
  return *std::move(bytes);
}

void CheckDecodeFails(std::span<const std::byte> bytes,
                      std::string_view message) {
  const auto decoded = content::DecodeWep(bytes);
  REQUIRE_FALSE(decoded.has_value());
  INFO(decoded.error());
  CHECK(decoded.error().find(message) != std::string::npos);
}

void CheckEncodeFails(const content::WepFile& wep, std::string_view message) {
  const auto encoded = content::EncodeWep(wep);
  REQUIRE_FALSE(encoded.has_value());
  INFO(encoded.error());
  CHECK(encoded.error().find(message) != std::string::npos);
}

TEST_CASE("WEP files round-trip every field", "[content-models][wep]") {
  const content::WepFile wep = SampleWep();
  const Bytes bytes = Encoded(wep);
  const auto decoded = content::DecodeWep(bytes);
  INFO(ErrorOf(decoded));
  REQUIRE(decoded.has_value());
  CHECK(*decoded == wep);
  const std::size_t texture = TextureAt(bytes);
  // The size field: 4 + the pixel bytes + the palette words.
  CHECK(ReadI32(bytes, texture) ==
        4 + (kSampleWidthByte * 2 * 32) + content::kWepSinglePaletteWords);
}

TEST_CASE("WEP decoding names the bytes it rejects", "[content-models][wep]") {
  const Bytes valid = Encoded(SampleWep());
  const std::size_t texture = TextureAt(valid);
  const auto with = [&valid](std::size_t at, int value) {
    Bytes bytes = valid;
    bytes.at(at) = static_cast<std::byte>(value);
    return bytes;
  };
  SECTION("bone count") {
    CheckDecodeFails(with(kBoneCountAt, 5), "5 bones exceed the game's 4");
  }
  SECTION("model size") {
    Bytes bytes = valid;
    bytes.resize(kModelAt + content::kWepMaxModelBytes + 0x100);
    WriteI32(bytes, kModelSizeAt,
             static_cast<std::int32_t>(content::kWepMaxModelBytes + 1));
    CheckDecodeFails(bytes, "exceeds the game's 2048-byte");
  }
  SECTION("texture header") {
    CheckDecodeFails(with(texture + kFlagsAt, 0x10), "texture flags 0x10");
    CheckDecodeFails(with(texture + kWidthAt, 0), "the width byte 0");
    CheckDecodeFails(with(texture + kWidthAt, content::kWepMaxWidthByte + 1),
                     "the width byte 65");
    CheckDecodeFails(with(texture + kHeightAt, 15), "the height byte 15");
    CheckDecodeFails(with(texture + kPaletteWordsAt, 50),
                     "50 palette words are neither 48 nor 96");
    CheckDecodeFails(
        with(texture, std::to_integer<std::uint8_t>(valid.at(texture)) + 1),
        "the texture size field");
  }
  SECTION("file end") {
    Bytes longer = valid;
    longer.push_back(std::byte{0});
    CheckDecodeFails(longer, "3 bone rotations need");
    CheckDecodeFails(std::span(valid).first(valid.size() - 1), "remain");
  }
}

TEST_CASE("WEP encoding refuses what the game cannot load",
          "[content-models][wep]") {
  content::WepFile wep = SampleWep();
  SECTION("coloured polygons") {
    wep.colored = true;
    CheckEncodeFails(wep, "weapon polygons are flat");
  }
  SECTION("sound") {
    wep.sound = {std::byte{1}};
    CheckEncodeFails(wep, "no sound section");
  }
  SECTION("bones") {
    wep.bones.push_back(Bone(-1, 2));
    wep.bones.push_back(Bone(-1, 3));
    CheckEncodeFails(wep, "5 bones exceed the game's 4");
  }
  SECTION("rotations") {
    wep.rotations.pop_back();
    CheckEncodeFails(wep, "2 bone rotations for 3 bones");
  }
  SECTION("palettes") {
    wep.texture.handle.pop_back();
    CheckEncodeFails(wep, "the handle palette has 15 colours, not 16");
    wep = SampleWep();
    wep.texture.materials.back().push_back(0);
    CheckEncodeFails(wep, "material palette 6 has 33 colours, not 32");
    wep = SampleWep();
    wep.texture.palette_words = 50;
    CheckEncodeFails(wep, "50 palette words are neither");
  }
  SECTION("texture size") {
    wep.texture.pixels.pop_back();
    CheckEncodeFails(wep, "the texture has 255 pixels, not 8 x 32");
    wep = SampleWep();
    wep.texture.width_byte = 0;
    CheckEncodeFails(wep, "the texture width 0 is not 2 to 128");
  }
  SECTION("model size") {
    wep.vertices.resize(wep.vertices.size() + 256);
    wep.groups.back().end = static_cast<std::uint16_t>(wep.vertices.size());
    CheckEncodeFails(wep, "weapon geometry buffer");
  }
}

void CheckRotation(const content::JsonDocument& node,
                   const Quaternion& expected) {
  REQUIRE(node.contains("rotation"));
  const content::JsonDocument& rotation = node.at("rotation");
  REQUIRE(rotation.size() == expected.size());
  for (std::size_t i = 0; i < expected.size(); ++i) {
    INFO(std::format("component {} of {}", i, rotation.dump()));
    CHECK(std::abs(rotation.at(i).get<double>() - expected.at(i)) < kTolerance);
  }
}

TEST_CASE("A weapon's glTF skeleton turns each bone by its rest rotation",
          "[content-models][wep]") {
  content::WepFile wep = SampleWep();
  // The game ignores bone 0's rotation.
  wep.rotations.front().x = kQuarterTurn;
  const auto node = [&wep](std::size_t bone) {
    return content::WepSkeletonGltf(wep, 0)["nodes"].at(
        content::kShpFirstBoneNode + bone);
  };
  CHECK_FALSE(node(0).contains("rotation"));
  CheckRotation(node(1), {0.0, 0.0, kHalfRoot2, kHalfRoot2});
  // Rz x Ry x Rx: about X, then about Z. The other order gives y = -0.5.
  CheckRotation(node(2), {0.5, 0.5, 0.5, 0.5});
  SECTION("only the angles' low 12 bits turn") {
    wep.rotations.at(1).z = static_cast<std::int16_t>(kQuarterTurn + 4096);
    CheckRotation(node(1), {0.0, 0.0, kHalfRoot2, kHalfRoot2});
    wep.rotations.at(1).z = 4096;
    CHECK_FALSE(node(1).contains("rotation"));
  }
  SECTION("w is not negative") {
    wep.rotations.at(1).z = static_cast<std::int16_t>(3 * kQuarterTurn);
    CheckRotation(node(1), {0.0, 0.0, -kHalfRoot2, kHalfRoot2});
  }
}

// A first pixel past the palette pads each row with transparent words, which
// must stay transparent.
void CheckPaddedPalette(content::WepTexture texture) {
  texture.pixels.front() = kFarIndex;
  content::NativeImage image = content::WepTextureImage(texture);
  CHECK(image.PaletteEntries() == kFarIndex + 1U);
  CHECK(image.palettes.front().back() == 0);
  CHECK(content::WepTextureOf(image, texture.palette_words) == texture);
  image.palettes.at(2).at(kPastPaletteEntry) = kStrayColor;
  const auto stray = content::WepTextureOf(image, texture.palette_words);
  REQUIRE_FALSE(stray.has_value());
  CHECK(stray.error().find("palette row 2 entry 50 is 0x1234") !=
        std::string::npos);
}

void CheckHandleColors(content::NativeImage image, std::uint8_t palette_words) {
  std::uint16_t& color = image.palettes.at(3).front();
  color = static_cast<std::uint16_t>(color ^ 1U);
  const auto handle = content::WepTextureOf(image, palette_words);
  REQUIRE_FALSE(handle.has_value());
  CHECK(handle.error().find("palette row 3 starts with other colours") !=
        std::string::npos);
}

void CheckImageShape(content::NativeImage image, std::uint8_t palette_words) {
  const auto words = content::WepTextureOf(image, 50);
  REQUIRE_FALSE(words.has_value());
  CHECK(words.error().contains("texture.palette_row_colors is 50"));
  image.palettes.pop_back();
  const auto rows = content::WepTextureOf(image, palette_words);
  REQUIRE_FALSE(rows.has_value());
  CHECK(rows.error().find("7 palette rows") != std::string::npos);
}

TEST_CASE("A weapon texture is one palette row per material",
          "[content-models][wep]") {
  const content::WepTexture texture = SampleTexture();
  const content::NativeImage image = content::WepTextureImage(texture);
  REQUIRE(image.palettes.size() == content::kWepMaterialCount);
  CHECK(image.width == 8);
  CHECK(image.height == content::kWepTextureRows);
  std::vector<std::uint16_t> last = texture.handle;
  last.insert(last.end(), texture.materials.back().begin(),
              texture.materials.back().end());
  CHECK(image.palettes.back() == last);
  CHECK(content::WepTextureOf(image, texture.palette_words) == texture);
  SECTION("indices past the palette are padded with transparent words") {
    CheckPaddedPalette(texture);
  }
  SECTION("every row starts with the handle's colours") {
    CheckHandleColors(image, texture.palette_words);
  }
  SECTION("the image's shape") {
    CheckImageShape(image, texture.palette_words);
  }
}

// The semantic id the conversion fixture gives OBJ\01.WEP.
constexpr std::string_view kWeaponId = "model.weapon.fixture-blade";

extract::ConvertedModel Converted(const extract::SourceFile& source) {
  auto converted = extract::ConvertWepModel(source, std::string(kWeaponId));
  INFO(ErrorOf(converted));
  REQUIRE(converted.has_value());
  return *std::move(converted);
}

void CheckWeaponOutput(const extract::ConvertedModel& model) {
  CHECK(model.output.id == kWeaponId);
  CHECK(model.output.source == "OBJ/01.WEP");
  CHECK(model.output.converter == content::kWepModelConverterName);
  CHECK(model.output.dependencies.empty());
  std::vector<std::string> files;
  for (const std::string_view suffix :
       {".gltf", ".bin", ".png", ".image.json", ".palettes.png",
        ".bronze.preview.png", ".hagane.preview.png", ".silver.preview.png",
        ".damascus.preview.png", ".wood.preview.png", ".leather.preview.png"}) {
    files.push_back(std::format("models/weapons/fixture-blade{}", suffix));
  }
  CHECK(model.output.files == files);
}

TEST_CASE("A WEP model converts to glTF files that rebuild its bytes",
          "[content-models][wep]") {
  const content::WepFile wep = SampleWep();
  const Bytes bytes = Encoded(wep);
  const auto model = Converted({.path = "OBJ/01.WEP", .bytes = bytes});
  CheckWeaponOutput(model);
  const auto document = content::DecodeWepModelFiles(
      "fixture-blade", content::FileListReader(model.files));
  INFO(ErrorOf(document));
  REQUIRE(document.has_value());
  CHECK(document->wep == wep);
  CHECK(document->image_id == "image.weapon.fixture-blade");
  CHECK(content::EncodeWep(document->wep) == bytes);
  REQUIRE_FALSE(model.files.empty());
  const auto gltf = ParseGltf(model.files.front().bytes);
  CheckRotation(gltf["nodes"].at(content::kShpFirstBoneNode + 1),
                {0.0, 0.0, kHalfRoot2, kHalfRoot2});
  const auto broken = extract::ConvertWepModel(
      {.path = "OBJ/02.WEP", .bytes = Bytes(bytes.begin(), bytes.end() - 1)},
      std::string(kWeaponId));
  REQUIRE_FALSE(broken.has_value());
  CHECK(broken.error().starts_with("OBJ/02.WEP: "));
}

// The schema tests (tools/test/test_content_schemas.py) validate this
// fixture against wep-model.schema.json.
TEST_CASE("The vs.wep-model payload writes the sample weapon's fixture",
          "[content-models][wep]") {
  const auto model =
      Converted({.path = "OBJ/01.WEP", .bytes = Encoded(SampleWep())});
  REQUIRE_FALSE(model.files.empty());
  const content::JsonDocument payload =
      ParseGltf(model.files.front().bytes).at("asset").at("extras").at("vs");
  INFO(content::FormatJsonText(payload));
  CHECK(payload ==
        VS::test_support::JsonFixture("models/sample-wep-payload.json"));
}

// The colours of a PNG's PLTE chunk, opaque.
std::vector<content::ImageColor> PngPalette(std::span<const std::byte> png) {
  constexpr std::size_t kSignatureBytes = 8;
  constexpr std::size_t kLengthBytes = 4;
  constexpr std::size_t kTypeBytes = 4;
  constexpr std::size_t kCrcBytes = 4;
  constexpr std::size_t kRgbBytes = 3;
  constexpr std::uint8_t kOpaque = 255;
  std::size_t at = kSignatureBytes;
  while (at + kLengthBytes + kTypeBytes <= png.size()) {
    std::size_t length = 0;
    for (std::size_t index = 0; index < kLengthBytes; ++index) {
      length = (length << 8U) | std::to_integer<std::size_t>(png[at + index]);
    }
    std::string type;
    for (std::size_t index = 0; index < kTypeBytes; ++index) {
      type.push_back(static_cast<char>(
          std::to_integer<unsigned char>(png[at + kLengthBytes + index])));
    }
    const std::size_t data = at + kLengthBytes + kTypeBytes;
    if (type == "PLTE" && data + length <= png.size()) {
      std::vector<content::ImageColor> colors;
      for (std::size_t color = data; color + kRgbBytes <= data + length;
           color += kRgbBytes) {
        colors.push_back(
            {.red = std::to_integer<std::uint8_t>(png[color]),
             .green = std::to_integer<std::uint8_t>(png[color + 1]),
             .blue = std::to_integer<std::uint8_t>(png[color + 2]),
             .alpha = kOpaque});
      }
      return colors;
    }
    at = data + length + kCrcBytes;
  }
  return {};
}

constexpr std::string_view kVariantsKey = "KHR_materials_variants";

// The colours preview row `row` shows: the handle's, then the material's.
std::vector<content::ImageColor> RowColors(const content::WepTexture& texture,
                                           std::size_t row) {
  std::vector<content::ImageColor> colors;
  for (const std::uint16_t word : texture.handle) {
    colors.push_back(content::ColorOfWord(word));
  }
  for (const std::uint16_t word : texture.materials.at(row)) {
    colors.push_back(content::ColorOfWord(word));
  }
  return colors;
}

// Each variant is named for its material and shows an image of that row.
void CheckVariantImages(const content::JsonDocument& gltf,
                        const extract::ConvertedModel& model,
                        const content::WepTexture& texture) {
  const std::string key(kVariantsKey);
  const auto& names = gltf.at("extensions").at(key).at("variants");
  const auto& images = gltf.at("images");
  const auto& textures = gltf.at("textures");
  REQUIRE(names.size() == content::kWepMaterialCount);
  REQUIRE(images.size() == content::kWepMaterialCount);
  REQUIRE(textures.size() == content::kWepMaterialCount);
  for (std::size_t row = 0; row < content::kWepMaterialCount; ++row) {
    const std::string material(content::kWepMaterialNames.at(row));
    INFO(material);
    CHECK(names.at(row).at("name") == material);
    const std::string uri =
        row == 0 ? std::string("fixture-blade.png")
                 : std::format("fixture-blade.{}.preview.png", material);
    CHECK(images.at(row).at("uri") == uri);
    CHECK(textures.at(row).at("source") == row);
    const auto file =
        std::ranges::find(model.files, uri, &content::ImageFile::name);
    REQUIRE(file != model.files.end());
    CHECK(PngPalette(file->bytes) == RowColors(texture, row));
  }
}

// Every primitive shows variant v with a material of texture v, variant 0
// with its own material.
void CheckVariantMappings(const content::JsonDocument& gltf) {
  const std::string key(kVariantsKey);
  const auto& materials = gltf.at("materials");
  const auto& primitives = gltf.at("meshes").at(0).at("primitives");
  REQUIRE_FALSE(primitives.empty());
  for (const auto& primitive : primitives) {
    const auto& mappings = primitive.at("extensions").at(key).at("mappings");
    REQUIRE(mappings.size() == content::kWepMaterialCount);
    CHECK(mappings.at(0).at("material") == primitive.at("material"));
    for (std::size_t variant = 0; variant < mappings.size(); ++variant) {
      CHECK(mappings.at(variant).at("variants") ==
            content::JsonDocument::array({variant}));
      const auto& shown =
          materials.at(mappings.at(variant).at("material").get<std::size_t>());
      CHECK(
          shown.at("pbrMetallicRoughness").at("baseColorTexture").at("index") ==
          variant);
    }
  }
}

TEST_CASE("A converted weapon shows each blade material as a glTF variant",
          "[content-models][wep]") {
  const content::WepFile wep = SampleWep();
  const auto model = Converted({.path = "OBJ/01.WEP", .bytes = Encoded(wep)});
  REQUIRE_FALSE(model.files.empty());
  const auto gltf = ParseGltf(model.files.front().bytes);
  const auto& used = gltf.at("extensionsUsed");
  CHECK(std::count(used.begin(), used.end(), std::string(kVariantsKey)) == 1);
  CheckVariantImages(gltf, model, wep.texture);
  CheckVariantMappings(gltf);
}

auto LoadWep(const fs::path& root, const content::ConvertedModelRead& read) {
  return LoadModel(root, read, content::LoadConvertedWeapon);
}

void SetReserved6(content::JsonDocument& gltf, std::int64_t value) {
  gltf["asset"]["extras"]["vs"]["bone_rotations"][1]["unread"]["reserved6"] =
      value;
}

// An edited bone rotation pad loads; one past a halfword is refused by name.
void CheckReservedEdits(const ModelRoot& root) {
  constexpr std::int64_t kEdited = 9;
  root.EditGltf(
      content::kWepModelDirectory, kDiscStem,
      [](content::JsonDocument& gltf) { SetReserved6(gltf, kEdited); });
  CHECK(root.Convert().weapons.unchanged == 1);
  const auto edited = LoadWep(root.Root(), root.Read(0));
  INFO(ErrorOf(edited));
  REQUIRE(edited.has_value());
  const auto wep = content::DecodeWep(*edited);
  INFO(ErrorOf(wep));
  REQUIRE(wep.has_value());
  CHECK(wep->rotations.at(1).reserved6 == kEdited);
  constexpr std::int64_t kPastHalfword = 0x8000;
  root.EditGltf(
      content::kWepModelDirectory, kDiscStem,
      [](content::JsonDocument& gltf) { SetReserved6(gltf, kPastHalfword); });
  const auto refused = LoadWep(root.Root(), root.Read(0));
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().find("reserved6") != std::string::npos);
}

TEST_CASE("Converted weapons load in place of their WEP files, edits included",
          "[content-models][wep]") {
  const Bytes original = Encoded(SampleWep());
  const ModelRoot root({{.path = "OBJ/01.WEP", .bytes = original}});
  CHECK(root.Convert().weapons.converted == 1);
  CHECK(LoadWep(root.Root(), root.Read(0)) == original);
  CheckReservedEdits(root);
  const auto unknown =
      LoadWep(root.Root(), {.lba = 1, .rounded_size = 0, .event_lengths = {}});
  REQUIRE_FALSE(unknown.has_value());
  CHECK(unknown.error().find("no extracted .WEP file matches LBA 1") !=
        std::string::npos);
}

// The vs.wep-model 3 payload: each rotation's pad beside its angles.
void StoredPadForm(content::JsonDocument& gltf) {
  auto& payload = gltf["asset"]["extras"]["vs"];
  payload["schema_version"] = extract::kStoredPadWepSchemaVersion;
  payload["bone_rotations"] =
      VS::test_support::StoredPadRotations(payload["bone_rotations"]);
}

void ByteForm(content::JsonDocument& gltf) {
  auto& payload = gltf["asset"]["extras"]["vs"];
  payload = VS::test_support::ByteFormPayload(payload);
}

// How many payloads authoring upgrades when converter `version` wrote them.
std::size_t UpgradedFrom(const ModelRoot& root, std::uint32_t version) {
  VS::test_support::RecordConverterVersion(
      root.Root(), content::kWepModelConverterName, version);
  return VS::test_support::Required(extract::UpgradeModelAuthoring(root.Root()))
      .readable;
}

fs::path WeaponGltf(const ModelRoot& root) {
  return root.Root() / fs::path(content::kWepModelDirectory) /
         std::format("{}.gltf", kDiscStem);
}

TEST_CASE("Authoring moves older weapon payloads to the readable form",
          "[content-models][wep]") {
  constexpr std::int16_t kOtherPad = 9;
  content::WepFile wep = SampleWep();
  wep.rotations.at(2).reserved6 = kOtherPad;
  const Bytes original = Encoded(wep);
  const ModelRoot root({{.path = "OBJ/01.WEP", .bytes = original}});
  REQUIRE(root.Convert().weapons.converted == 1);
  const fs::path path = WeaponGltf(root);
  const content::JsonDocument readable = ParseGltf(ReadModel(path));
  const auto& rotations =
      readable.at("asset").at("extras").at("vs").at("bone_rotations");
  CHECK_FALSE(rotations.at(0).contains("unread"));
  CHECK(rotations.at(2).at("unread").at("reserved6") == kOtherPad);
  std::uint32_t version = 0;
  SECTION("byte form") {
    root.EditGltf(content::kWepModelDirectory, kDiscStem, ByteForm);
    version = extract::kByteLayoutWepVersion;
  }
  SECTION("rotation pads beside the angles") {
    root.EditGltf(content::kWepModelDirectory, kDiscStem, StoredPadForm);
    version = extract::kNamedWepModelVersion;
  }
  CHECK(UpgradedFrom(root, version) == 1);
  CHECK(ParseGltf(ReadModel(path)) == readable);
  CHECK(LoadWep(root.Root(), root.Read(0)) == original);
  CHECK(VS::test_support::Required(extract::UpgradeModelAuthoring(root.Root()))
            .written == 0);
}

// Metadata an editor or the owner adds: glTF asset fields, extras on the
// scene and a material, and a display name of the owner's choosing, first as
// the labeller writes it.
void Annotate(content::JsonDocument& gltf) {
  gltf["asset"]["copyright"] = "Owner";
  gltf["asset"]["generator"] = "Owner's editor";
  auto& payload = gltf["asset"]["extras"]["vs"];
  content::JsonDocument named{{"display_name", "Owner's blade"}};
  for (const auto& [key, value] : payload.items()) named[key] = value;
  payload = std::move(named);
  gltf["scenes"][0]["extras"]["note"] = "hand pose";
  gltf["materials"][0]["extras"]["note"] = "worn edge";
}

void CheckLoads(const ModelRoot& root, const Bytes& original) {
  const auto loaded = LoadWep(root.Root(), root.Read(0));
  INFO(ErrorOf(loaded));
  CHECK(loaded == original);
}

// Extras on a joint are the editor's too; its transform stays derived.
void CheckJointEdits(const ModelRoot& root, const Bytes& original) {
  root.EditGltf(content::kWepModelDirectory, kDiscStem,
                [](content::JsonDocument& gltf) {
                  gltf["nodes"][2]["extras"]["note"] = "grip";
                });
  CheckLoads(root, original);
  root.EditGltf(content::kWepModelDirectory, kDiscStem,
                [](content::JsonDocument& gltf) {
                  gltf["nodes"][2]["translation"] = {1.0, 0.0, 0.0};
                });
  const auto refused = LoadWep(root.Root(), root.Read(0));
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().contains("edit the bones there"));
}

TEST_CASE("Weapon editor metadata survives reruns, upgrades, labels and loads",
          "[content-models][wep]") {
  const Bytes original = Encoded(SampleWep());
  const ModelRoot root({{.path = "OBJ/01.WEP", .bytes = original}});
  REQUIRE(root.Convert().weapons.converted == 1);
  const fs::path path = WeaponGltf(root);
  root.EditGltf(content::kWepModelDirectory, kDiscStem, Annotate);
  const content::JsonDocument annotated = ParseGltf(ReadModel(path));
  CHECK(root.Convert().weapons.unchanged == 1);
  CHECK(ParseGltf(ReadModel(path)) == annotated);
  CheckLoads(root, original);
  root.EditGltf(content::kWepModelDirectory, kDiscStem, StoredPadForm);
  CHECK(UpgradedFrom(root, extract::kNamedWepModelVersion) == 1);
  CHECK(ParseGltf(ReadModel(path)) == annotated);
  REQUIRE(extract::LabelNativeAssets(root.Root()));
  CHECK(ParseGltf(ReadModel(path)) == annotated);
  CheckLoads(root, original);
  CheckJointEdits(root, original);
}

TEST_CASE("Imported weapon numbers resolve a single registered model owner",
          "[content-models][wep][imported-models]") {
  const ModelRoot root({{.path = "OBJ/01.WEP", .bytes = Encoded(SampleWep())}});
  REQUIRE(root.Convert().weapons.converted == 1);
  auto manifest =
      VS::test_support::Required(content::LoadConversionManifest(root.Root()));
  if (!manifest) FAIL("missing weapon manifest");
  CHECK(VS::test_support::Required(
            content::ImportedWeaponModelId(*manifest, 1)) == kDiscId);
  CHECK_FALSE(content::ImportedWeaponModelId(*manifest, 2));
  CHECK_FALSE(content::ImportedWeaponModelId(*manifest, 257));
  const auto* owner = manifest->Find(kDiscId);
  if (!owner) FAIL("missing named weapon output");
  auto other = *owner;
  other.id = "model.weapon.unrelated";
  manifest->outputs.push_back(std::move(other));
  const auto ambiguous = content::ImportedWeaponModelId(*manifest, 1);
  REQUIRE_FALSE(ambiguous);
  CHECK(ambiguous.error().find("ambiguous") != std::string::npos);
}

TEST_CASE("Typed weapon definitions retain snapshots across edits and teardown",
          "[content-models][wep][weapon-definitions]") {
  const auto original = [] {
    const ModelRoot root(
        {{.path = "OBJ/01.WEP", .bytes = Encoded(SampleWep())}});
    REQUIRE(root.Convert().weapons.converted == 1);
    content::DataStore::ScopedOverride restore;
    REQUIRE(content::DataStore::Open(root.Root()).has_value());
    const auto& store = *content::DataStore::Get();
    const auto model = VS::test_support::Required(
        content::LoadWeaponModelDefinition(store, kDiscId));
    root.EditGltf(content::kWepModelDirectory, kDiscStem,
                  [](content::JsonDocument& gltf) { SetReserved6(gltf, 9); });
    const auto edited = VS::test_support::Required(
        content::LoadWeaponModelDefinition(store, kDiscId));
    CHECK(edited->wep.rotations.at(1).reserved6 == 9);
    CHECK(model->wep == SampleWep());
    return model;
  }();
  CHECK(original->wep == SampleWep());
  CHECK(content::ResolveWeaponMaterialPalette(*original, "material.none") == 0);
  CHECK(content::ResolveWeaponMaterialPalette(*original, "material.leather") ==
        6);
}

void WriteWeaponGeometry(const ModelRoot& root,
                         const content::WepModelDocument& document) {
  const extract::ModelGltfSpec spec{
      .stem = kDiscStem,
      .image_uri = "untitled-001.png",
      .generator = "native model fixture",
      .uv_scale = {.width = document.wep.texture.Width(),
                   .height = content::kWepTextureRows},
      .skeleton = content::WepSkeletonGltf(document.wep, 0),
      .payload =
          [&document](const extract::ModelViewAdder&) {
            return content::WepModelPayload(document);
          },
      .variants = {}};
  const auto files =
      VS::test_support::Required(extract::EncodeModelGltf(document.wep, spec));
  REQUIRE(
      extract::WriteImageFiles(root.Root() / content::kWepModelDirectory, files)
          .has_value());
}

namespace {
struct LiveWeaponFixture {
  static inline LiveWeaponFixture* active = nullptr;
  static constexpr content::ActorAssetOwner kOwner{.value = 199};
  std::array<VS::Actors::WeaponModel, 2> records{};
  VS::Actors::ActorRecord owner{};
  std::array<VS::Actors::WeaponModel*, VS::Actors::kWeaponModelCount>
      saved_weapons = std::to_array(VS::Actors::weaponModels);
  VS::Actors::ActorRecord* saved_owner = VS::Actors::actorRecords[0];
  std::array<VS::Render::TextureSlot, content::kWeaponTextureSlots>
      saved_textures = std::to_array(VS::Render::legacyWeaponTextureSlots);
  VS::Render::FrameScratch saved_frame = VS::Render::FrameScratchpad();
  int saved_frame_index = VS::Render::frameBuf;
  void* saved_buffer = VS::Render::legacyPrimitiveBuffers[0];
  VS::Render::ModelScratchpad saved_workspace = *VS::Render::ModelWorkspace();
  VS::Actors::SkeletonPose saved_pose = VS::Actors::skeletonPose;
  VS::Core::Math::MATRIX saved_camera = VS::Actors::boneMatrixScratch;
  VS::Core::Math::PerspectiveProjection saved_projection =
      VS::Render::LiveFrameProjection();
  std::vector<std::uint32_t> primitives =
      std::vector<std::uint32_t>(0x20000 / sizeof(std::uint32_t));
  std::array<std::uint32_t, 2048> ordering{};
  std::vector<content::ActorAssetTicket> tickets;

  LiveWeaponFixture() {
    content::ClearLiveActorAssetQueue();
    content::ResetLiveActorAssetResources();
    active = this;
    std::ranges::fill(VS::Actors::weaponModels, nullptr);
    VS::Actors::actorRecords[0] = &owner;
    std::ranges::fill(VS::Render::legacyWeaponTextureSlots,
                      VS::Render::TextureSlot{});
    VS::Render::FrameScratchpad() = {};
    VS::Render::packetScratch.primitive_cursor = primitives.data();
    VS::Render::packetScratch.ordering_table = ordering.data();
    VS::Legacy::ClearOTagR(ordering.data(), static_cast<int>(ordering.size()));
    REQUIRE(VS::Render::GameFrameDrawList().OpenField(0, ordering.size()));
    VS::Render::frameBuf = 0;
    VS::Render::legacyPrimitiveBuffers[0] = primitives.data();
    VS::test_support::SetProjectionDistance(256);
    VS::test_support::SetScreenOffset(160, 120);
    auto& camera = VS::Actors::boneMatrixScratch;
    camera = {};
    camera.m[0][0] = camera.m[1][1] = camera.m[2][2] = 4096;
  }
  ~LiveWeaponFixture() {
    static_cast<void>(VS::Render::GameFrameDrawList().Abandon());
    content::ClearLiveActorAssetQueue();
    for (const auto ticket : tickets) content::ForgetLiveActorAsset(ticket);
    for (int slot = 0; slot < 2; ++slot) {
      content::DiscardLiveWeaponModel(slot, &records[slot]);
    }
    content::ResetLiveActorAssetResources();
    std::ranges::copy(saved_weapons, VS::Actors::weaponModels);
    VS::Actors::actorRecords[0] = saved_owner;
    std::ranges::copy(saved_textures, VS::Render::legacyWeaponTextureSlots);
    VS::Render::FrameScratchpad() = saved_frame;
    VS::Render::frameBuf = saved_frame_index;
    VS::Render::legacyPrimitiveBuffers[0] = saved_buffer;
    *VS::Render::ModelWorkspace() = saved_workspace;
    VS::Actors::skeletonPose = saved_pose;
    VS::Actors::boneMatrixScratch = saved_camera;
    VS::test_support::SetProjection(saved_projection);
    active = nullptr;
  }
  LiveWeaponFixture(const LiveWeaponFixture&) = delete;
  LiveWeaponFixture& operator=(const LiveWeaponFixture&) = delete;
  LiveWeaponFixture(LiveWeaponFixture&&) = delete;
  LiveWeaponFixture& operator=(LiveWeaponFixture&&) = delete;

  static content::AssetAddress Memory(content::ActorAssetOwner actor,
                                      content::ActorRecordTable table,
                                      int slot) {
    if (active == nullptr || actor != kOwner ||
        table != content::ActorRecordTable::kWeapon || slot < 0 || slot >= 2) {
      return content::AssetAddress::kNone;
    }
    // The record resolver returns a host address.
    // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
    return static_cast<content::AssetAddress>(
        reinterpret_cast<std::uintptr_t>(&active->records[slot]));
  }
  content::ActorAssetTicket Submit(content::ActorAssetRequest request) {
    if (request.kind == 0) {
      request.kind =
          static_cast<std::uint8_t>(content::ActorAssetKind::kWeaponModelParse);
    }
    request.model_id = 1;
    auto ticket = content::SubmitLiveActorAsset(request, kOwner, &Memory);
    REQUIRE(ticket.has_value());
    if (!ticket) throw std::logic_error("weapon request refused");
    tickets.push_back(*ticket);
    return *ticket;
  }
  void Complete(content::ActorAssetTicket ticket) {
    for (int tick = 0; tick < 4; ++tick) {
      content::UpdateLiveActorAssetQueue();
    }
    REQUIRE(content::LiveActorAssetCompletion(ticket).outcome ==
            content::ActorAssetOutcome::kLoaded);
  }
  void Release(int slot) {
    const auto texture = records[slot].texture_slot;
    REQUIRE(content::ReleaseLiveWeaponModel(slot) == 0);
    CHECK(VS::Render::legacyWeaponTextureSlots[texture].reference_count == 0);
  }
  VS::Actors::WeaponGeometryInstance& Native(int slot) {
    auto* native = VS::Actors::LiveWeaponGeometry(records[slot]);
    REQUIRE(native != nullptr);
    if (native == nullptr) {
      throw std::logic_error("missing native weapon geometry");
    }
    return *native;
  }
};

content::WepFile LargeNativeWeapon() {
  auto wep = SampleWep();
  wep.bones = {Bone(0, kRootParent), Bone(-10, 0), Bone(-10, 1), Bone(-10, 2),
               Bone(-10, 3)};
  wep.rotations.assign(5, {});
  wep.groups.clear();
  wep.vertices.clear();
  wep.parts = {};
  constexpr std::uint16_t kGroups = 257;
  for (std::uint16_t group = 0; group < kGroups; ++group) {
    wep.groups.push_back({.bone = static_cast<std::uint8_t>(4 - group % 2),
                          .end = static_cast<std::uint16_t>((group + 1) * 3)});
    wep.vertices.insert(wep.vertices.end(), {{.x = -40, .y = -40, .z = 0},
                                             {.x = 40, .y = -40, .z = 0},
                                             {.x = -40, .y = 40, .z = 0}});
    wep.parts.front().push_back(
        Polygon({.corners = 3,
                 .flags = 0,
                 .first = static_cast<std::uint16_t>(group * 3)}));
  }
  wep.limb_ranges = {};
  wep.limb_ranges.front() = kGroups;
  return wep;
}

void CheckLiveWeaponProjection(LiveWeaponFixture& fixture,
                               VS::Actors::WeaponGeometryInstance& native) {
  auto& weapon = fixture.records[0];
  VS::Core::Math::MATRIX root_matrix{};
  root_matrix.m[0][0] = root_matrix.m[1][1] = root_matrix.m[2][2] = 4096;
  root_matrix.t[2] = 1024;
  VS::Actors::DrawLiveActorWeaponModel(&weapon, &root_matrix);
  CHECK(native.matrices[4].t[0] == 30);
  REQUIRE(VS::Render::ProjectLiveWeaponModel(weapon));
  CHECK(native.depths.back() == 1024);
  const auto queried = VS::Actors::LiveActorBoneViewTransform(0, 0x43);
  REQUIRE(queried.has_value());
  if (queried) {
    CHECK(queried->translation == VS::Core::Math::Vec3{30, 0, 1024});
  }
}

void CheckLiveWeaponDraw(LiveWeaponFixture& fixture,
                         const VS::Actors::WeaponGeometryInstance& native) {
  VS::Render::CommitLiveClutRows();
  VS::Render::DrawLiveWeaponFlatPolygons(fixture.records[0],
                                         {128, 128, 128, 0});
  REQUIRE(VS::Render::GameFrameDrawList().ItemCount() == 257);
  const auto draw = render_tests::ListedItemAt(0).polygon;
  if (!draw.material.native_texture) FAIL("Missing native weapon material");
  CHECK(draw.material.native_texture->texture == native.texture);
  CHECK(draw.corners[0].v == 2);
  CHECK(std::ranges::all_of(fixture.primitives,
                            [](auto word) { return word == 0; }));
}

void CheckLiveWeaponSharing(LiveWeaponFixture& fixture,
                            const VS::Actors::WeaponGeometryInstance& native,
                            const content::WeaponModelResourceRef& resource) {
  content::ActorAssetRequest request{.target_slot = 1};
  const int source = GENERATE(0, 1, 2);
  if (source == 0) {
    request.shared_weapon = resource;
  } else if (source == 1) {
    request.native_weapon = resource->NativeDefinition();
  } else {
    request.kind =
        static_cast<std::uint8_t>(content::ActorAssetKind::kWeaponModelLoad);
  }
  const auto ticket = fixture.Submit(request);
  content::UpdateLiveActorAssetQueue();
  REQUIRE(content::LiveActorAssetCompletion(ticket).outcome ==
          content::ActorAssetOutcome::kLoaded);
  auto* other = VS::Actors::LiveWeaponGeometry(fixture.records[1]);
  REQUIRE(other != nullptr);
  CHECK(other->resource == native.resource);
  CHECK(other->matrices.data() != native.matrices.data());
  CHECK(other->screens.data() != native.screens.data());
  CHECK(other->matrices[4].t[2] == 0);
  CHECK(VS::Render::legacyWeaponTextureSlots[fixture.records[0].texture_slot]
            .reference_count == 3);
}

void CheckLiveWeaponRelease(LiveWeaponFixture& fixture,
                            content::WeaponModelResourceRef& resource) {
  auto& weapon = fixture.records[0];
  const auto texture = weapon.texture_slot;
  REQUIRE(content::ReleaseLiveWeaponModel(0) == 0);
  CHECK(VS::Actors::LiveWeaponGeometry(weapon) == nullptr);
  REQUIRE(content::ReleaseLiveWeaponModel(1) == 0);
  CHECK(VS::Render::legacyWeaponTextureSlots[texture].reference_count == 1);
  resource.reset();
  CHECK(VS::Render::legacyWeaponTextureSlots[texture].reference_count == 0);
}

void CheckLargeNativeWeapon(LiveWeaponFixture& fixture) {
  const auto& weapon = fixture.records[0];
  const auto& native = fixture.Native(0);
  CHECK(weapon.section_offsets == nullptr);
  CHECK(weapon.bone_count == 5);
  CHECK(weapon.vertex_group_count == 257);
  REQUIRE(native.matrices.size() == 5);
  REQUIRE(native.screens.size() == 771);
  CHECK(native.resource->mesh.parts.front().front().uvs.front() == 0x0202);
}

void CheckNativeWeaponCancellation(
    LiveWeaponFixture& fixture,
    const std::shared_ptr<const content::WepModelDocument>& definition) {
  const auto ticket = fixture.Submit({.native_weapon = definition});
  content::UpdateLiveActorAssetQueue();
  REQUIRE(VS::Actors::LiveWeaponGeometry(fixture.records[0]) != nullptr);
  REQUIRE(content::CancelLiveActorAssetRequests(fixture.kOwner));
  CHECK(content::LiveActorAssetCompletion(ticket).outcome ==
        content::ActorAssetOutcome::kCancelled);
  CHECK(VS::Actors::LiveWeaponGeometry(fixture.records[0]) == nullptr);
  CHECK(VS::Render::legacyWeaponTextureSlots[0].reference_count == 0);
}

void LoadStandaloneNativeWeapon(LiveWeaponFixture& fixture) {
  const auto ticket =
      fixture.Submit({.kind = static_cast<std::uint8_t>(
                          content::ActorAssetKind::kWeaponModelLoad)});
  content::UpdateLiveActorAssetQueue();
  CHECK(VS::Actors::weaponModels[0] == nullptr);
  CHECK(content::LiveActorAssetCompletion(ticket).outcome ==
        content::ActorAssetOutcome::kPending);
  content::UpdateLiveActorAssetQueue();
  REQUIRE(VS::Actors::LiveWeaponGeometry(fixture.records[0]) != nullptr);
  CHECK(content::LiveActorAssetCompletion(ticket).outcome ==
        content::ActorAssetOutcome::kPending);
  CHECK(VS::Render::legacyWeaponTextureSlots[0].reference_count == 1);
  content::UpdateLiveActorAssetQueue();
  REQUIRE(content::LiveActorAssetCompletion(ticket).outcome ==
          content::ActorAssetOutcome::kLoaded);
  CHECK(VS::Render::legacyWeaponTextureSlots[0].reference_count == 2);
}
}  // namespace

TEST_CASE("Native weapons reach live poses projection and shared leases",
          "[content-models][native-weapon-live]") {
  const ModelRoot root({{.path = "OBJ/01.WEP", .bytes = Encoded(SampleWep())}});
  REQUIRE(root.Convert().weapons.converted == 1);
  const auto store = VS::test_support::Required(
      content::DataStore::LoadResources(root.Root()));
  auto authored = *VS::test_support::Required(
      content::LoadWeaponModelDefinition(*store, kDiscId));
  authored.wep = LargeNativeWeapon();
  WriteWeaponGeometry(root, authored);
  const auto definition = VS::test_support::Required(
      content::LoadWeaponModelDefinition(*store, authored.id));
  REQUIRE_FALSE(content::EncodeWep(definition->wep).has_value());

  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  LiveWeaponFixture fixture;
  LoadStandaloneNativeWeapon(fixture);
  CheckLargeNativeWeapon(fixture);
  auto& native = fixture.Native(0);
  CheckLiveWeaponProjection(fixture, native);
  CheckLiveWeaponDraw(fixture, native);
  auto resource = content::LiveWeaponModelResource(0);
  REQUIRE(resource != nullptr);
  REQUIRE(resource->NativeDefinition() != nullptr);
  CHECK(*resource->NativeDefinition() == *definition);
  CheckLiveWeaponSharing(fixture, native, resource);
  CheckLiveWeaponRelease(fixture, resource);
}

// A request whose geometry the builder refuses fails before publication and
// releases the texture it reserved.
void CheckRequestRefused(
    LiveWeaponFixture& fixture,
    const std::shared_ptr<content::WepModelDocument>& definition) {
  const auto ticket = fixture.Submit({.native_weapon = definition});
  content::UpdateLiveActorAssetQueue();
  CHECK(content::LiveActorAssetCompletion(ticket).outcome ==
        content::ActorAssetOutcome::kFailed);
  CHECK(VS::Actors::weaponModels[0] == nullptr);
  CHECK(VS::Render::legacyWeaponTextureSlots[0].reference_count == 0);
  definition->wep = SampleWep();
}

TEST_CASE("Weapon overrides only require pulse colors for owned limb faces",
          "[native-weapon-live][preview-binding]") {
  auto definition = std::make_shared<content::WepModelDocument>();
  definition->wep = LargeNativeWeapon();
  const bool has_limbs = GENERATE(false, true);
  if (!has_limbs) definition->wep.limb_ranges = {};
  LiveWeaponFixture fixture;
  fixture.Complete(
      fixture.Submit({.native_weapon = definition, .texture_slot = 0xF0}));
  auto& native = fixture.Native(0);
  CheckLiveWeaponProjection(fixture, native);
  CheckLiveWeaponDraw(fixture, native);
  REQUIRE_FALSE(native.texture->ValidatePalette(1));
  const auto before = VS::Render::GameFrameDrawList().ItemCount();
  VS::Render::DrawLiveWeaponFlatPolygons(fixture.records[0], {128, 128, 128, 0},
                                         {.pulse_mask = 0x80});
  CHECK(VS::Render::GameFrameDrawList().ItemCount() ==
        (has_limbs ? before : 2 * before));
}

void CheckPreviewColors(LiveWeaponFixture& fixture,
                        const content::WepModelDocument& definition) {
  const auto left = fixture.Native(0).texture;
  const auto right = fixture.Native(1).texture;
  CHECK(left->ValidatePalette(0).has_value());
  CHECK(right->ValidatePalette(0).has_value());
  CHECK(left->Image().palettes.at(0) != right->Image().palettes.at(0));
  VS::Render::CommitLiveClutRows();
  CHECK(left != right);
  constexpr std::size_t kMaterialStart = 16;
  const auto& materials = definition.wep.texture.materials;
  CHECK(left->Image().palettes.at(0).at(kMaterialStart) ==
        materials.at(3).front());
  CHECK(right->Image().palettes.at(0).at(kMaterialStart) ==
        materials.at(1).front());
  CHECK(content::ReleaseLiveWeaponModel(1) == 0);
  CHECK(right->Image().palettes.at(0).at(kMaterialStart) ==
        materials.at(1).front());
}

TEST_CASE("Shared live weapon instances retain independent named appearances",
          "[content-models][native-weapon-live][preview-binding]") {
  auto definition = std::make_shared<content::WepModelDocument>();
  definition->id = "model.weapon.practice";
  definition->wep = SampleWep();
  LiveWeaponFixture fixture;
  const content::EquipmentAppearance first{definition->id, "material.silver"};
  const content::EquipmentAppearance second{definition->id, "material.bronze"};
  fixture.Complete(fixture.Submit({.native_weapon = definition,
                                   .appearance = first,
                                   .texture_slot = 0xF0}));
  auto shared = content::LiveWeaponModelResource(0);
  REQUIRE(shared != nullptr);
  fixture.Complete(fixture.Submit({.target_slot = 1,
                                   .shared_weapon = shared,
                                   .native_weapon = definition,
                                   .appearance = second,
                                   .texture_slot = 0xF1}));
  CHECK(fixture.Native(0).resource == fixture.Native(1).resource);
  CHECK(fixture.Native(0).appearance == first);
  CHECK(fixture.Native(1).appearance == second);
  CheckPreviewColors(fixture, *definition);
  fixture.Complete(fixture.Submit({.target_slot = 1, .shared_weapon = shared}));
  CHECK_FALSE(fixture.Native(1).appearance);
  CHECK(fixture.Native(0).appearance == first);
}

TEST_CASE("Weapon colors follow committed owner updates and pulsed hand slices",
          "[native-weapon-live][preview-binding]") {
  auto definition = std::make_shared<content::WepModelDocument>();
  definition->wep = SampleWep();
  LiveWeaponFixture fixture;
  fixture.Complete(
      fixture.Submit({.native_weapon = definition, .texture_slot = 0xF1}));
  auto& native = fixture.Native(0);
  VS::Render::CommitLiveClutRows();
  const auto& palettes = native.texture->Image().palettes;
  constexpr auto kFirst =
      VS::Actors::kActorPaletteColors + content::kWepSinglePaletteWords;
  using enum VS::Actors::ActorTexturePalette;
  const std::array<std::uint16_t, 1> fade{0x0222};
  auto pulse = fixture.records[0].upload_palette;
  std::array<std::uint16_t, content::kWepSinglePaletteWords> colors{};
  std::copy_n(pulse, colors.size(), colors.begin());
  colors[0] = 0x83E0;
  REQUIRE(VS::Actors::LoadLiveActorPalette({0, kNormal}, kFirst, fade));
  REQUIRE(VS::Actors::LoadLiveActorPalette({0, kPulsed}, kFirst, colors));
  CHECK(palettes.at(0).front() != fade.front());
  VS::Render::CommitLiveClutRows();
  CHECK(palettes.at(0).front() == fade.front());
  CHECK(palettes.at(1).front() == colors.front());
  CHECK(native.texture->ValidatePalette(1).has_value());
  CHECK_FALSE(
      VS::Actors::RefreshWeaponPalettes(native, content::kWeaponTextureSlots));
}

TEST_CASE("A short weapon palette requires explicit owner colors past its end",
          "[native-weapon-live][preview-binding]") {
  auto definition = std::make_shared<content::WepModelDocument>();
  definition->wep = SampleWep();
  constexpr auto kIndex = content::kWepSinglePaletteWords;
  std::ranges::fill(definition->wep.texture.pixels, kIndex);
  LiveWeaponFixture fixture;
  fixture.Complete(
      fixture.Submit({.native_weapon = definition, .texture_slot = 0xF0}));
  VS::Render::CommitLiveClutRows();
  auto& native = fixture.Native(0);
  CHECK_FALSE(native.texture->ValidatePalette(0));
  constexpr auto kFirst = VS::Actors::kActorPaletteColors + kIndex;
  for (const auto color : std::array<std::uint16_t, 2>{0x801F, 0x83E0}) {
    REQUIRE(VS::Actors::LoadLiveActorPalette(
        {0, VS::Actors::ActorTexturePalette::kNormal}, kFirst,
        std::span(&color, 1)));
    VS::Render::CommitLiveClutRows();
    CHECK(native.texture->ValidatePalette(0).has_value());
    CHECK(native.texture->Image().palettes.at(0).at(kIndex) == color);
  }
  CHECK_FALSE(native.texture->ValidatePalette(1));
  CHECK_FALSE(VS::Actors::RefreshWeaponPalettes(native, 1));
}

TEST_CASE("Native weapon cancellation refusal and empty model release",
          "[content-models][native-weapon-live]") {
  auto definition = std::make_shared<content::WepModelDocument>();
  definition->wep = SampleWep();
  LiveWeaponFixture fixture;
  SECTION("cancel after texture reservation") {
    CheckNativeWeaponCancellation(fixture, definition);
  }
  SECTION("invalid hierarchy releases a reserved texture") {
    definition->wep.bones[1].parent = 2;
    CheckRequestRefused(fixture, definition);
  }
  SECTION("invalid groups release a reserved texture") {
    auto& groups = definition->wep.groups;
    std::string expected = "groups cover";
    SECTION("a group names no bone") {
      groups.back().bone =
          static_cast<std::uint16_t>(definition->wep.bones.size());
      expected = "names no bone";
    }
    SECTION("the groups leave a vertex out") { --groups.back().end; }
    const auto built = VS::Actors::BuildWeaponGeometry(definition);
    REQUIRE_FALSE(built.has_value());
    CHECK(built.error().contains(expected));
    CheckRequestRefused(fixture, definition);
  }
  SECTION("a polygon cannot sample a neighboring image") {
    definition->wep.parts.front().front().uvs[0] = 0x2000;
    CheckRequestRefused(fixture, definition);
  }
  SECTION("empty geometry still owns its texture") {
    definition->wep.bones.clear();
    definition->wep.rotations.clear();
    definition->wep.groups.clear();
    definition->wep.vertices.clear();
    definition->wep.parts = {};
    definition->wep.limb_ranges = {};
  }
  fixture.Complete(fixture.Submit({.native_weapon = definition}));
  fixture.Release(0);
}

TEST_CASE("Native weapon reset retires leases without touching foreign records",
          "[content-models][native-weapon-live]") {
  auto definition = std::make_shared<content::WepModelDocument>();
  definition->wep = SampleWep();
  LiveWeaponFixture fixture;
  fixture.Complete(fixture.Submit({.native_weapon = definition}));
  auto retained = content::LiveWeaponModelResource(0);
  REQUIRE(retained != nullptr);
  VS::Actors::WeaponModel foreign{};
  VS::Actors::weaponModels[0] = &foreign;
  content::DiscardLiveWeaponModel(0, &fixture.records[0]);
  CHECK(VS::Actors::weaponModels[0] == &foreign);
  CHECK(VS::Render::legacyWeaponTextureSlots[0].reference_count == 1);
  content::ResetLiveActorAssetResources();
  CHECK(VS::Render::legacyWeaponTextureSlots[0].reference_count == 0);
  fixture.Complete(
      fixture.Submit({.target_slot = 1, .native_weapon = definition}));
  CHECK(VS::Render::legacyWeaponTextureSlots[0].reference_count == 2);
  retained.reset();
  CHECK(VS::Render::legacyWeaponTextureSlots[0].reference_count == 2);
  CHECK(VS::Actors::weaponModels[0] == &foreign);
  fixture.Release(1);
}

TEST_CASE("Edited native weapon snapshots do not reuse earlier geometry",
          "[content-models][native-weapon-live]") {
  auto original = std::make_shared<content::WepModelDocument>();
  original->id = "weapon.test-blade";
  original->wep = SampleWep();
  auto edited = std::make_shared<content::WepModelDocument>(*original);
  edited->wep.bones[1].length -= 20;
  LiveWeaponFixture fixture;
  fixture.Complete(fixture.Submit({.native_weapon = original}));
  fixture.Complete(fixture.Submit({.target_slot = 1, .native_weapon = edited}));
  const auto& first = fixture.Native(0);
  const auto& second = fixture.Native(1);
  CHECK(first.resource != second.resource);
  CHECK(first.resource->bones[1].length == -100);
  CHECK(second.resource->bones[1].length == -120);
  CHECK(first.resource->mesh.parts.front().front().uvs.front() == 0x0202);
  CHECK(second.resource->mesh.parts.front().front().uvs.front() == 0x0202);
  CHECK(fixture.records[0].working_palette[0] ==
        original->wep.texture.handle[0]);
  CHECK(fixture.records[1].working_palette[0] == edited->wep.texture.handle[0]);
}

TEST_CASE("Typed weapon geometry exceeds the legacy buffer and bone limits",
          "[content-models][weapon-definitions][native-model-geometry]") {
  const ModelRoot root({{.path = "OBJ/01.WEP", .bytes = Encoded(SampleWep())}});
  REQUIRE(root.Convert().weapons.converted == 1);
  const auto store = VS::test_support::Required(
      content::DataStore::LoadResources(root.Root()));
  const auto original = VS::test_support::Required(
      content::LoadWeaponModelDefinition(*store, kDiscId));
  auto authored = *original;
  std::string legacy_error;
  SECTION("geometry buffer") {
    auto& triangles = authored.wep.parts.front();
    triangles.resize(128, triangles.front());
    legacy_error = "weapon geometry buffer";
  }
  SECTION("bone count") {
    authored.wep.bones.resize(5);
    authored.wep.rotations.resize(5);
    legacy_error = "5 bones exceed the game's 4";
  }
  WriteWeaponGeometry(root, authored);
  const auto loaded = VS::test_support::Required(
      content::LoadWeaponModelDefinition(*store, kDiscId));
  CHECK(*loaded == authored);
  CHECK(original->wep == SampleWep());
  CheckEncodeFails(loaded->wep, legacy_error);
  root.EditGltf(content::kWepModelDirectory, kDiscStem,
                [](content::JsonDocument& gltf) {
                  gltf["asset"]["extras"]["vs"]["bone_rotations"].erase(0);
                });
  const auto refused = content::LoadWeaponModelDefinition(*store, kDiscId);
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().contains("must hold one rotation per bone"));
  CHECK(*loaded == authored);
  WriteWeaponGeometry(root, authored);
  CHECK(*VS::test_support::Required(
            content::LoadWeaponModelDefinition(*store, kDiscId)) == authored);
}

TEST_CASE("Typed weapon readers reject stale sources and malformed reloads",
          "[content-models][wep][weapon-definitions]") {
  const ModelRoot root({{.path = "OBJ/01.WEP", .bytes = Encoded(SampleWep())}});
  REQUIRE(root.Convert().weapons.converted == 1);
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const auto& store = *content::DataStore::Get();
  const auto original = VS::test_support::Required(
      content::LoadWeaponModelDefinition(store, kDiscId));
  std::string id(kDiscId);
  std::string expected;
  SECTION("unknown identity") {
    id = "model.missing";
    expected = "not a registered wep-gltf output";
  }
  SECTION("edited source") {
    auto bytes = Encoded(SampleWep());
    bytes.front() ^= std::byte{1};
    const std::array files{
        extract::OutputBytes{.name = "01.WEP", .bytes = bytes}};
    REQUIRE(extract::WriteOutputFiles(root.Root() / "disc" / "OBJ", files)
                .has_value());
    expected = "OBJ/01.WEP";
  }
  SECTION("invalid authored data") {
    root.EditGltf(
        content::kWepModelDirectory, kDiscStem,
        [](content::JsonDocument& gltf) { SetReserved6(gltf, 0x8000); });
    expected = "reserved6";
  }
  const auto refused = content::LoadWeaponModelDefinition(store, id);
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().contains(expected));
  CHECK(original->wep == SampleWep());
}

TEST_CASE("Weapon material binding rejects missing and incomplete palettes",
          "[content-models][wep][weapon-definitions]") {
  const auto converted =
      Converted({.path = "OBJ/01.WEP", .bytes = Encoded(SampleWep())});
  auto document = VS::test_support::Required(content::DecodeWepModelFiles(
      "fixture-blade", content::FileListReader(converted.files)));
  CHECK_FALSE(
      content::ResolveWeaponMaterialPalette(document, "iron").has_value());
  CHECK_FALSE(
      content::ResolveWeaponMaterialPalette(document, "material.unknown")
          .has_value());
  document.wep.texture.materials.front().clear();
  const auto refused =
      content::ResolveWeaponMaterialPalette(document, "material.iron");
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().contains("incomplete weapon palette"));
  CHECK(content::ResolveWeaponMaterialPalette(document, "material.wood") == 5);
}

void WriteShieldTemplate(const ModelRoot& root) {
  const auto& spec = content::ArmorTemplateTableSpec();
  const std::map<std::string_view, std::string_view> identity{
      {"id", "shield.fixture"},
      {"extends", ""},
      {"item", "shield.round"},
      {"material", "material.iron"},
      {"model", kDiscId}};
  std::vector<std::string> cells;
  for (const auto& column : spec.columns) {
    const auto found = identity.find(column.name);
    cells.emplace_back(found == identity.end() ? "0" : found->second);
  }
  const std::array rows{cells};
  const std::array files{
      std::pair{"armor-loadouts.csv", content::FormatTable(spec, rows)},
      std::pair{"armor-loadouts.schema.json",
                content::FormatTableSchema(spec)}};
  REQUIRE(extract::WriteTextFiles(root.Root() / "catalogs" / "items", files)
              .has_value());
}

void WriteEmptyShieldGraph(const ModelRoot& root) {
  for (const auto& source : content::EnemyCatalogGraphSources()) {
    if (source.spec.name == "armor-loadouts") continue;
    auto schema = source.file.filename();
    schema.replace_extension(".schema.json");
    const std::array files{
        std::pair{source.file.filename().string(),
                  content::FormatTable(source.spec, {})},
        std::pair{schema.string(), content::FormatTableSchema(source.spec)}};
    REQUIRE(
        extract::WriteTextFiles(root.Root() / source.file.parent_path(), files)
            .has_value());
  }
}

content::CatalogDatabase ShieldDatabase(const ModelRoot& root,
                                        const content::DataStore& store) {
  auto identities = VS::test_support::Required(
      content::EnemyCatalogResourceIdentities(store));
  identities.push_back({.table = "items", .ids = {"shield.round"}});
  identities.push_back({.table = "materials", .ids = {"material.iron"}});
  identities.push_back({.table = "actions", .ids = {}});
  return VS::test_support::Required(content::CatalogDatabase::Load(
      root.Root(), content::EnemyCatalogGraphSources(), true, identities));
}

std::expected<content::EnemyCatalog, std::string> LoadShieldGraph(
    const content::CatalogDatabase& database, const content::DataStore& store) {
  auto items = VS::test_support::Required(content::ItemCatalog::Create(
      {{"shield.round", 127, content::ItemKind::kShield}}));
  auto materials = content::OriginalMaterialDefinitions();
  for (std::size_t index = 0; index < materials.size(); ++index) {
    materials[index].id = content::kMaterialIds[index];
    materials[index].legacy_id = static_cast<std::uint32_t>(index);
  }
  return content::LoadEnemyCatalogGraph(database, store, {}, items, materials,
                                        {});
}

TEST_CASE("Cached shield templates revalidate their actual weapon appearance",
          "[content-models][wep][weapon-definitions][enemy-catalog-graph]["
          "catalog-cache]") {
  const ModelRoot root({{.path = "OBJ/01.WEP", .bytes = Encoded(SampleWep())}});
  REQUIRE(root.Convert().weapons.converted == 1);
  WriteShieldTemplate(root);
  WriteEmptyShieldGraph(root);
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const auto& store = *content::DataStore::Get();
  const auto database = ShieldDatabase(root, store);
  REQUIRE(LoadShieldGraph(database, store).has_value());
  REQUIRE(database.PublishCache().has_value());
  const auto cached = ShieldDatabase(root, store);
  REQUIRE(cached.CacheHit());
  root.EditGltf(
      content::kWepModelDirectory, kDiscStem, [](content::JsonDocument& gltf) {
        gltf["asset"]["extras"]["vs"]["texture"]["palette_row_colors"] = 0;
      });
  const auto refused = LoadShieldGraph(cached, store);
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().contains("palette_row_colors"));
}

TEST_CASE("Enemy catalog scopes validate each material on a retained model",
          "[content-models][wep][enemy-catalog-graph][enemy-resource-scope]") {
  const ModelRoot root({{.path = "OBJ/01.WEP", .bytes = Encoded(SampleWep())}});
  REQUIRE(root.Convert().weapons.converted == 1);
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  content::EnemyCatalogResourceScope scope(*content::DataStore::Get());
  CHECK(scope.ValidateAppearance(kDiscId, "material.iron").has_value());
  CHECK_FALSE(
      scope.ValidateAppearance(kDiscId, "material.missing").has_value());
  CHECK(scope.ValidateAppearance(kDiscId, "material.bronze").has_value());
}

using Tallies = std::map<std::string, std::size_t, std::less<>>;

TEST_CASE("Extracted WEP files decode and rebuild their exact bytes",
          "[content-models][wep][extract]") {
  const auto models = ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  Tallies tallies;
  for (const auto& entry : fs::directory_iterator(*models)) {
    if (entry.path().extension() != content::kWepExtension) continue;
    CAPTURE(entry.path().filename().string());
    const Bytes bytes = ReadModel(entry.path());
    const auto decoded = content::DecodeWep(bytes);
    INFO(ErrorOf(decoded));
    REQUIRE(decoded.has_value());
    CHECK(decoded->bones.size() == kWeaponBones);
    ++tallies[std::format("width {} words {}", decoded->texture.Width(),
                          decoded->texture.palette_words)];
    CHECK(content::EncodeWep(*decoded) == bytes);
  }
  const Tallies expected{{"width 128 words 48", 23},
                         {"width 128 words 96", 22},
                         {"width 64 words 48", 81},
                         {"width 64 words 96", 1}};
  CHECK(tallies == expected);
}

TEST_CASE("Extracted WEP models load from their conversions as exact bytes",
          "[content-models][wep][extract]") {
  const auto models = ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  CHECK(VS::test_support::CheckExtractedModelsLoad(
            *models, content::kWepExtension, content::LoadConvertedWeapon) ==
        kExtractedWeaponCount);
}

void CheckWeaponSurface(
    const std::shared_ptr<const content::WepModelDocument>& document) {
  const auto geometry =
      VS::test_support::Required(VS::Actors::BuildWeaponGeometry(document));
  VS::Actors::WeaponGeometryInstance instance(geometry);
  const auto& texture = document->wep.texture;
  CHECK(instance.texture->Image().indices == texture.pixels);
  REQUIRE(instance.texture->UpdatePalette(0, 0, texture.handle));
  REQUIRE(instance.texture->UpdatePalette(0, texture.handle.size(),
                                          texture.materials.front()));
  if (instance.texture->Image().PaletteEntries() > texture.palette_words) {
    const auto partial = instance.texture->ValidatePalette(0);
    REQUIRE_FALSE(partial);
    CHECK(ErrorOf(partial).contains("no binding for index 48"));
    const std::array<std::uint16_t, content::kWepSinglePaletteWords> extra{};
    const auto remaining =
        instance.texture->Image().PaletteEntries() - texture.palette_words;
    REQUIRE(remaining <= extra.size());
    REQUIRE(instance.texture->UpdatePalette(0, texture.palette_words,
                                            std::span(extra).first(remaining)));
  }
  CHECK(instance.texture->ValidatePalette(0).has_value());
}

void CheckTypedWeapon(const content::DataStore& store,
                      const content::ConversionOutput& output,
                      std::span<const std::byte> palettes) {
  const auto document = VS::test_support::Required(
      content::LoadWeaponModelDefinition(store, output.id));
  const auto source = ReadModel(store.Root() / "disc" / output.source);
  CHECK(document->wep ==
        VS::test_support::Required(content::DecodeWep(source)));
  CAPTURE(output.id);
  CheckWeaponSurface(document);
  for (std::size_t material = 0; material < content::kMaterialIds.size();
       ++material) {
    CAPTURE(output.id, content::kMaterialIds.at(material));
    CHECK(content::ResolveWeaponMaterialPalette(
              *document, content::kMaterialIds.at(material)) ==
          std::to_integer<std::size_t>(palettes[material]));
  }
}

void CheckImportedWeaponSelectors(
    const content::ConversionManifest& conversions) {
  for (int number = 1; number <= static_cast<int>(kExtractedWeaponCount);
       ++number) {
    const auto* owner = conversions.FindSource(
        content::kWepModelConverterName, std::format("OBJ/{:02X}.WEP", number));
    if (!owner) FAIL("missing original weapon " << number);
    CHECK(content::ImportedWeaponModelId(conversions, number) == owner->id);
  }
}

TEST_CASE(
    "Typed weapon materials match every original model and palette mapping",
    "[content-models][wep][weapon-definitions][extract]") {
  const auto models = ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  const auto root = models->parent_path().parent_path();
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::OpenShared(root).has_value());
  const auto& store = *content::DataStore::Get();
  const auto* conversions = store.Conversions();
  if (conversions == nullptr) FAIL("missing weapon conversion manifest");
  const auto program = ReadModel(root / "disc" / "BATTLE" / "BATTLE.PRG");
  constexpr std::size_t kMaterialMapAt = 0x807C8;
  REQUIRE(program.size() >= kMaterialMapAt + content::kMaterialIds.size());
  const auto palettes =
      std::span(program).subspan(kMaterialMapAt, content::kMaterialIds.size());
  std::size_t count = 0;
  for (const auto& output : conversions->outputs) {
    if (output.converter != content::kWepModelConverterName ||
        !output.alias_of.empty()) {
      continue;
    }
    CheckTypedWeapon(store, output, palettes);
    ++count;
  }
  CHECK(count == kExtractedWeaponCount);
  CheckImportedWeaponSelectors(*conversions);
}

}  // namespace
