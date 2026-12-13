#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Actors/ModelRendering.hpp"
#include "Actors/WeaponGeometry.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedModels.hpp"
#include "Content/DataStore.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/NativeImage.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/WepFile.hpp"
#include "Content/WepModelFiles.hpp"
#include "Core/Math/Matrix.hpp"
#include "Extract/ImageFilesWriter.hpp"
#include "Render/ModelGeometry.hpp"
#include "TestSupport/ModelFixtures.hpp"

// The seeded weapon model cold read (#204, Docs/pipeline/WEP_COLD_READ.md):
// each sampled record of the extracted weapons takes the authoring edit its
// reading names, with the glTF node and buffer edits the payload's skeleton
// requires. The edited files read as production reads them, write back to
// the edited payload, undo to the original files byte for byte and still
// encode to a WEP file that decodes to them; and the consumer the reading
// names (the weapon pose, mesh or material palette) receives the edit.
namespace {

namespace content = VS::Content;
namespace actors = VS::Actors;
namespace math = VS::Core::Math;
using JsonPointer = content::JsonDocument::json_pointer;
using ModelPtr = std::shared_ptr<const content::WepModelDocument>;
using Bytes = std::vector<std::byte>;
using Pose = std::vector<math::Transform3>;
using VS::test_support::ColdReadEdited;
using VS::test_support::Required;

constexpr std::string_view kPayload = "/asset/extras/vs";
constexpr std::size_t kFloatBytes = 4;
constexpr std::size_t kMatrixBytes = 64;
// The translation X element of a column-major glTF matrix.
constexpr std::size_t kTranslationXByte = 48;
constexpr std::size_t kPositionBytes = 12;
constexpr std::size_t kJointsBytes = 4;

// The files a weapon's author edits.
struct WeaponFiles {
  content::JsonDocument gltf;
  Bytes bin;
  Bytes palettes;  // <stem>.palettes.png
};

// Where a weapon's files are, and what they hold.
struct WeaponSource {
  std::filesystem::path directory;
  std::string stem;
  WeaponFiles files;
};

WeaponSource SourceOf(const content::DataStore& store, const std::string& id) {
  const content::ConversionOutput* const output =
      store.Conversions() != nullptr ? store.Conversions()->Find(id) : nullptr;
  REQUIRE(output != nullptr);
  const auto gltf = std::ranges::find_if(
      output->files,
      [](const std::string& file) { return file.ends_with(".gltf"); });
  REQUIRE(gltf != output->files.end());
  const std::filesystem::path path = store.Root() / *gltf;
  const std::filesystem::path directory = path.parent_path();
  const std::string stem = path.stem().string();
  const std::string palettes =
      stem + std::string(content::kImagePalettesSuffix);
  return {
      .directory = directory,
      .stem = stem,
      .files = {.gltf = Required(content::ParseJsonText(
                    VS::test_support::ReadModel(path), id)),
                .bin = VS::test_support::ReadModel(directory / (stem + ".bin")),
                .palettes = VS::test_support::ReadModel(directory / palettes)}};
}

// A reader of `source`'s directory that holds `files` in place of the
// originals.
content::ImageFileReader ReaderOf(const WeaponSource& source,
                                  const WeaponFiles& files) {
  const std::string text = content::FormatJsonText(files.gltf);
  const auto gltf = std::as_bytes(std::span(text));
  std::vector<std::pair<std::string, Bytes>> edited{
      {source.stem + ".gltf", Bytes(gltf.begin(), gltf.end())},
      {source.stem + ".bin", files.bin},
      {source.stem + std::string(content::kImagePalettesSuffix),
       files.palettes}};
  return [edited = std::move(edited),
          directory = content::DirectoryFileReader(source.directory)](
             const std::string& file) -> content::ImageFileBytes {
    for (const auto& [name, bytes] : edited) {
      if (name == file) return bytes;
    }
    return directory(file);
  };
}

std::expected<content::WepModelDocument, std::string> Read(
    const WeaponSource& source, const WeaponFiles& files) {
  return content::DecodeWepModelFiles(source.stem, ReaderOf(source, files));
}

// The weapon `files` hold, as production reads it; it writes back to their
// payload without its display name.
ModelPtr Decoded(const WeaponSource& source, const WeaponFiles& files) {
  auto model = std::make_shared<const content::WepModelDocument>(
      Required(Read(source, files)));
  content::JsonDocument payload =
      files.gltf.at(JsonPointer(std::string(kPayload)));
  payload.erase("display_name");
  CHECK(content::WepModelPayload(*model) == payload);
  return model;
}

// --- The edits.

float FloatAt(std::span<const std::byte> bytes, std::size_t at) {
  std::array<std::byte, kFloatBytes> word{};
  std::ranges::copy(bytes.subspan(at, kFloatBytes), word.begin());
  return std::bit_cast<float>(word);
}

void SetFloat(std::span<std::byte> bytes, std::size_t at, float value) {
  std::ranges::copy(std::bit_cast<std::array<std::byte, kFloatBytes>>(value),
                    bytes.subspan(at, kFloatBytes).begin());
}

// The byte of the buffer where accessor `index`'s elements start.
std::size_t AccessorStart(const content::JsonDocument& gltf,
                          std::size_t index) {
  const content::JsonDocument& accessor = gltf.at("accessors").at(index);
  const content::JsonDocument& view =
      gltf.at("bufferViews").at(accessor.at("bufferView").get<std::size_t>());
  REQUIRE_FALSE(view.contains("byteStride"));
  return view.value("byteOffset", std::size_t{0}) +
         accessor.value("byteOffset", std::size_t{0});
}

// Moves each corner of `bone` in one primitive `shift` along X, and its
// POSITION bounds with it.
void MovePrimitive(WeaponFiles& files, const content::JsonDocument& attributes,
                   std::size_t bone, float shift) {
  const auto positions = attributes.at("POSITION").get<std::size_t>();
  const std::size_t joints =
      AccessorStart(files.gltf, attributes.at("JOINTS_0").get<std::size_t>());
  const std::size_t first = AccessorStart(files.gltf, positions);
  content::JsonDocument& accessor = files.gltf.at("accessors").at(positions);
  const auto count = accessor.at("count").get<std::size_t>();
  REQUIRE(count > 0);
  float low = FloatAt(files.bin, first);
  float high = low;
  for (std::size_t corner = 0; corner < count; ++corner) {
    const std::size_t at = first + (corner * kPositionBytes);
    float x = FloatAt(files.bin, at);
    if (std::to_integer<std::size_t>(
            files.bin.at(joints + (corner * kJointsBytes))) == bone) {
      x += shift;
      SetFloat(files.bin, at, x);
    }
    low = std::min(low, x);
    high = std::max(high, x);
  }
  accessor.at("min").at(0) = std::llround(low);
  accessor.at("max").at(0) = std::llround(high);
}

// Moves `bone`'s origin `x` along X with its vertices: its inverse bind
// matrix the other way, so each corner keeps its place on the bone.
void MoveBone(WeaponFiles& files, std::size_t bone, std::int64_t x) {
  const auto shift = static_cast<float>(x);
  const auto matrices =
      files.gltf.at("skins").at(0).at("inverseBindMatrices").get<std::size_t>();
  const std::size_t element = AccessorStart(files.gltf, matrices) +
                              (bone * kMatrixBytes) + kTranslationXByte;
  SetFloat(files.bin, element, FloatAt(files.bin, element) - shift);
  const content::JsonDocument meshes = files.gltf.at("meshes");
  for (const content::JsonDocument& mesh : meshes) {
    for (const content::JsonDocument& primitive : mesh.at("primitives")) {
      MovePrimitive(files, primitive.at("attributes"), bone, shift);
    }
  }
}

// The record's glTF edits outside the payload, each from its `from` to its
// `to`: an absent `from` adds the member and an absent `to` removes it.
// `undo` applies them back.
void ApplyWith(content::JsonDocument& gltf, const content::JsonDocument& record,
               bool undo) {
  if (!record.contains("with")) return;
  const std::string_view before = undo ? "to" : "from";
  const std::string_view after = undo ? "from" : "to";
  for (const content::JsonDocument& edit : record.at("with")) {
    const JsonPointer pointer(edit.at("pointer").get<std::string>());
    CAPTURE(pointer.to_string());
    if (edit.contains(before)) {
      REQUIRE(gltf.contains(pointer));
      CHECK(gltf.at(pointer) == edit.at(before));
    } else {
      REQUIRE_FALSE(gltf.contains(pointer));
    }
    if (edit.contains(after)) {
      gltf[pointer] = edit.at(after);
    } else {
      gltf.at(pointer.parent_pointer()).erase(pointer.back());
    }
  }
}

// The palette rows of an image as the cold read addresses them:
// /palettes/<row>/<entry> is [red, green, blue, alpha].
content::JsonDocument PaletteJson(const content::NativeImage& image) {
  content::JsonDocument rows = content::JsonDocument::array();
  for (const std::vector<std::uint16_t>& palette : image.palettes) {
    content::JsonDocument row = content::JsonDocument::array();
    for (const std::uint16_t word : palette) {
      const content::ImageColor color = content::ColorOfWord(word);
      row.push_back({color.red, color.green, color.blue, color.alpha});
    }
    rows.push_back(std::move(row));
  }
  return {{"palettes", std::move(rows)}};
}

// The palettes.png of `files` with the record's colour edits; the image's
// other files encode unchanged.
Bytes EditedPalettes(const WeaponSource& source, const WeaponFiles& files,
                     const content::JsonDocument& record, bool undo) {
  const content::ImageFileReader read = ReaderOf(source, files);
  auto document = Required(content::DecodeImageFiles(source.stem, read));
  const content::JsonDocument before = PaletteJson(document.image);
  const content::JsonDocument after = ColdReadEdited(before, record, undo);
  auto& rows = document.image.palettes;
  for (std::size_t row = 0; row < rows.size(); ++row) {
    for (std::size_t entry = 0; entry < rows[row].size(); ++entry) {
      const content::JsonDocument& color =
          after.at("palettes").at(row).at(entry);
      if (color == before.at("palettes").at(row).at(entry)) continue;
      const auto word =
          content::WordOfColor({.red = color.at(0).get<std::uint8_t>(),
                                .green = color.at(1).get<std::uint8_t>(),
                                .blue = color.at(2).get<std::uint8_t>(),
                                .alpha = color.at(3).get<std::uint8_t>()},
                               (rows[row][entry] & content::kStpBit) != 0);
      REQUIRE(word.has_value());
      rows[row][entry] = word.value_or(0);
    }
  }
  const std::string name =
      source.stem + std::string(content::kImagePalettesSuffix);
  Bytes palettes;
  for (content::ImageFile& file :
       Required(VS::Extract::EncodeImageFiles(document, source.stem))) {
    if (file.name == name) {
      palettes = std::move(file.bytes);
    } else if (file.name ==
               source.stem + std::string(content::kImagePngSuffix)) {
      CHECK(read(file.name) == file.bytes);
    }
  }
  REQUIRE_FALSE(palettes.empty());
  return palettes;
}

// `files` with the record's edits; `undo` applies them back.
WeaponFiles Edited(const WeaponSource& source, WeaponFiles files,
                   const content::JsonDocument& record, bool undo) {
  if (record.at("kind") == "material") {
    files.palettes = EditedPalettes(source, files, record, undo);
    return files;
  }
  files.gltf = ColdReadEdited(std::move(files.gltf), record, undo);
  ApplyWith(files.gltf, record, undo);
  if (record.contains("moves")) {
    for (const content::JsonDocument& move : record.at("moves")) {
      const auto x = move.at("x").get<std::int64_t>();
      MoveBone(files, move.at("bone").get<std::size_t>(), undo ? -x : x);
    }
  }
  return files;
}

// The original weapon encodes to its disc file byte for byte; the edited one
// still encodes to a WEP file that decodes to it.
void CheckEncodes(const content::DataStore& store,
                  const content::WepModelDocument& original,
                  const content::WepModelDocument& edited) {
  const content::DataStore::Entry* const source = store.Find(original.source);
  REQUIRE(source != nullptr);
  const auto disc = Required(store.ReadAll(*source));
  const auto disc_bytes = std::as_bytes(std::span(disc));
  CHECK(std::ranges::equal(Required(content::EncodeWep(original.wep)),
                           disc_bytes));
  const auto encoded = Required(content::EncodeWep(edited.wep));
  CHECK_FALSE(std::ranges::equal(encoded, disc_bytes));
  CHECK(Required(content::DecodeWep(encoded)) == edited.wep);
}

// --- The consumers.

std::shared_ptr<const actors::WeaponGeometryResource> Geometry(
    const ModelPtr& model) {
  return Required(actors::BuildWeaponGeometry(model, 0));
}

// Each bone's transform as the game poses the weapon at the origin
// (ModelRendering.cpp PoseWeaponBones).
Pose PoseOf(const actors::WeaponGeometryResource& resource) {
  Pose pose(resource.bones.size());
  const math::Transform3 root{.rotation = math::IdentityRotation()};
  CHECK(actors::PoseWeaponBones(root, resource.bones, pose) ==
        resource.bones.size());
  return pose;
}

// The payload's skeleton edit alone leaves the glTF skeleton behind it,
// which the reader refuses.
void CheckSkeletonAlone(const WeaponSource& source,
                        const content::JsonDocument& record) {
  WeaponFiles alone = source.files;
  alone.gltf = ColdReadEdited(std::move(alone.gltf), record, false);
  const auto read = Read(source, alone);
  REQUIRE_FALSE(read.has_value());
  CHECK(read.error().contains("is not the skeleton asset.extras.vs gives"));
}

// A rotation edit turns bone 1 in place.
void CheckRotationEdit(const content::JsonDocument& edit,
                       const actors::WeaponBone& bone, const Pose& posed_before,
                       const Pose& posed_after) {
  const std::string axis =
      JsonPointer(edit.at("pointer").get<std::string>()).back();
  const std::array angles{bone.rotation.x, bone.rotation.y, bone.rotation.z};
  CHECK(angles.at(static_cast<std::size_t>(axis.front() - 'x')) ==
        edit.at("to").get<std::int32_t>());
  CHECK(posed_after.at(1).translation == posed_before.at(1).translation);
  CHECK(posed_after.at(1).rotation != posed_before.at(1).rotation);
}

// A length edit moves the bones after bone 1, not bone 1 itself.
void CheckLengthEdit(const content::JsonDocument& edit,
                     const actors::WeaponBone& bone, const Pose& posed_before,
                     const Pose& posed_after) {
  CHECK(bone.length == edit.at("to").get<std::int32_t>());
  CHECK(posed_after.at(1) == posed_before.at(1));
  CHECK(posed_after.at(2).translation != posed_before.at(2).translation);
}

void CheckSkeletonRecord(const content::JsonDocument& record,
                         const ModelPtr& original, const ModelPtr& edited) {
  const auto before = Geometry(original);
  const auto after = Geometry(edited);
  const content::JsonDocument& edit = record.at("edits").at(0);
  const actors::WeaponBone& bone = after->bones.at(1);
  const Pose posed_before = PoseOf(*before);
  const Pose posed_after = PoseOf(*after);
  REQUIRE(posed_after.size() > 2);
  CHECK(posed_after.at(0) == posed_before.at(0));
  if (record.at("kind") == "rotation") {
    CheckRotationEdit(edit, bone, posed_before, posed_after);
  } else {
    CheckLengthEdit(edit, bone, posed_before, posed_after);
  }
  // Every vertex keeps its place on its bone.
  CHECK(edited->wep.vertices == original->wep.vertices);
  CHECK(edited->wep.groups == original->wep.groups);
}

struct PolygonPlace {
  std::size_t part = 0;
  std::size_t index = 0;
};

PolygonPlace PlaceOf(std::size_t order,
                     const content::ShpPolygonCounts& counts) {
  const auto part = content::ShpPartOf(order, counts);
  REQUIRE(part.has_value());
  PolygonPlace place{.part = static_cast<std::size_t>(*part), .index = order};
  for (std::size_t before = 0; before < place.part; ++before) {
    place.index -= counts.at(before);
  }
  return place;
}

// The polygon's entry from what the mesh draws.
content::JsonDocument MeshPolygon(const content::WepModelDocument& model,
                                  const VS::Render::ModelMesh& mesh,
                                  std::size_t order) {
  const auto counts = content::ShpPolygonCountsOf(model.wep);
  const PolygonPlace place = PlaceOf(order, counts);
  const auto& face = mesh.parts.at(place.part).at(place.index);
  const content::ShpPolygonEntry entry{
      .order = order,
      .corners = face.corners,
      .flags = static_cast<std::uint8_t>(face.flags),
      .extra = model.wep.parts.at(place.part).at(place.index).extra};
  return Required(content::ShpPolygonEntryJson(entry, counts, mesh.colored));
}

void CheckPolygonRecord(const content::JsonDocument& record,
                        const content::JsonDocument& edited_json,
                        const ModelPtr& original, const ModelPtr& edited) {
  const auto pointer = record.at("record").get<std::string>();
  const content::JsonDocument& entry = edited_json.at(JsonPointer(pointer));
  const auto order = entry.at("order").get<std::size_t>();
  const auto before = Geometry(original);
  const auto after = Geometry(edited);
  CHECK(MeshPolygon(*edited, after->mesh, order) == entry);
  CHECK(MeshPolygon(*original, before->mesh, order) != entry);
  const PolygonPlace place =
      PlaceOf(order, content::ShpPolygonCountsOf(edited->wep));
  const auto part = static_cast<content::ShpPart>(place.part);
  CHECK(content::ShpDrawnFlags(
            static_cast<std::uint8_t>(
                after->mesh.parts.at(place.part).at(place.index).flags),
            part) !=
        content::ShpDrawnFlags(
            static_cast<std::uint8_t>(
                before->mesh.parts.at(place.part).at(place.index).flags),
            part));
}

content::JsonDocument ColorJson(std::uint16_t word) {
  const content::ImageColor color = content::ColorOfWord(word);
  return {color.red, color.green, color.blue, color.alpha};
}

// The material row the game copies into the weapon's palette
// (ActorAssets.cpp ParseNativeWeapon) holds the new colour at the entry the
// texels use, and nothing else changes.
void CheckMaterialRecord(const content::JsonDocument& record,
                         const ModelPtr& original, const ModelPtr& edited) {
  const content::JsonDocument& edit = record.at("edits").at(0);
  const JsonPointer pointer(edit.at("pointer").get<std::string>());
  const auto entry = static_cast<std::size_t>(std::stoul(pointer.back()));
  const auto row =
      static_cast<std::size_t>(std::stoul(pointer.parent_pointer().back()));
  const content::WepTexture& texture = edited->wep.texture;
  const std::string material =
      std::format("material.{}", content::kWepMaterialNames.at(row));
  CHECK(content::ResolveWeaponMaterialPalette(*edited, material) == row);
  REQUIRE(entry >= texture.HandleWords());
  const std::size_t word = entry - texture.HandleWords();
  const auto& materials = original->wep.texture.materials;
  CHECK(ColorJson(texture.materials.at(row).at(word)) == edit.at("to"));
  CHECK(ColorJson(materials.at(row).at(word)) == edit.at("from"));
  auto restored = texture.materials;
  restored.at(row).at(word) = materials.at(row).at(word);
  CHECK(restored == materials);
  CHECK(texture.handle == original->wep.texture.handle);
  CHECK(std::ranges::count(texture.pixels, entry) > 0);
}

void CheckColdReadEdit(const content::DataStore& store,
                       const content::JsonDocument& record) {
  const auto id = record.at("model").get<std::string>();
  const auto kind = record.at("kind").get<std::string>();
  CAPTURE(id, kind, record.at("record").get<std::string>());
  const WeaponSource source = SourceOf(store, id);
  const ModelPtr original = Decoded(source, source.files);
  CHECK(*original == *Required(content::LoadWeaponModelDefinition(store, id)));

  const WeaponFiles edited_files = Edited(source, source.files, record, false);
  const ModelPtr edited = Decoded(source, edited_files);
  CHECK(*edited != *original);
  const WeaponFiles undone = Edited(source, edited_files, record, true);
  CHECK(undone.gltf == source.files.gltf);
  CHECK(undone.bin == source.files.bin);
  CHECK(undone.palettes == source.files.palettes);
  CheckEncodes(store, *original, *edited);

  if (record.at("family") == "skeleton") {
    CheckSkeletonAlone(source, record);
    CheckSkeletonRecord(record, original, edited);
  } else if (kind == "polygon") {
    CheckPolygonRecord(record, edited_files.gltf, original, edited);
  } else if (kind == "material") {
    CheckMaterialRecord(record, original, edited);
  } else {
    FAIL("Unknown cold-read kind " << kind);
  }
}

}  // namespace

TEST_CASE("Each seeded weapon model cold-read edit reads back and draws",
          "[content-models][wep][wep-cold-read][extract]") {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  content::DataStore::ScopedOverride restore;
  const content::DataStore& store =
      VS::test_support::ExtractedSharedStore(*models);
  const content::JsonDocument fixture =
      VS::test_support::JsonFixture("models/wep-cold-read-edits.json");
  const content::JsonDocument& records = fixture.at("records");
  // Five records from each family.
  CHECK(records.size() == 10);
  for (const content::JsonDocument& record : records) {
    CheckColdReadEdit(store, record);
  }
}
