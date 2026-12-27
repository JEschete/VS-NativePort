#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/AudioSequenceImport.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedModels.hpp"
#include "Content/DataStore.hpp"
#include "Content/JsonText.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/SeqFile.hpp"
#include "Content/ShpFile.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/WepModelFiles.hpp"
#include "Extract/ActionCategoryConversion.hpp"
#include "Extract/AreaMapConversion.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/EffectPackageConversion.hpp"
#include "Extract/EsqConversion.hpp"
#include "Extract/EtmConversion.hpp"
#include "Extract/EventScriptConversion.hpp"
#include "Extract/ImageConversion.hpp"
#include "Extract/ModelAuthoring.hpp"
#include "Extract/PuzzleChallengeConversion.hpp"
#include "Extract/RoomConversion.hpp"
#include "Extract/RoomNaming.hpp"
#include "Extract/ShpModelConversion.hpp"
#include "Extract/WepModelConversion.hpp"
#include "Extract/WorkshopRecipeConversion.hpp"
#include "Extract/ZndConversion.hpp"
#include "Extract/ZudConversion.hpp"
#include "TestSupport/AudioConversionFixture.hpp"

// Shared fixtures for the converted character, weapon, animation, actor
// texture and archetype tests (ShpFileTests.cpp, WepFileTests.cpp,
// SeqFileTests.cpp, ZudFileTests.cpp).
namespace VS::test_support {

struct PolygonSpec {
  std::uint8_t corners = 3;
  std::uint8_t flags = 0;
  std::uint8_t extra = 0;
  std::uint16_t first = 0;  // the first corner's vertex
};

// A polygon over consecutive vertices from spec.first, with distinct UVs.
[[nodiscard]] inline Content::ShpPolygon Polygon(const PolygonSpec& spec) {
  Content::ShpPolygon polygon;
  polygon.corners = spec.corners;
  polygon.flags = spec.flags;
  polygon.extra = spec.extra;
  for (std::uint16_t corner = 0; corner < spec.corners; ++corner) {
    polygon.vertices.at(corner) =
        static_cast<std::uint16_t>(spec.first + corner);
    polygon.uvs.at(corner) = static_cast<std::uint16_t>(0x0101U * (corner + 1));
  }
  return polygon;
}

[[nodiscard]] std::string ErrorOf(const auto& result) {
  return result ? std::string{} : result.error();
}

// The value of a result that must succeed; the error fails the test.
[[nodiscard]] auto Required(auto result) {
  INFO(ErrorOf(result));
  REQUIRE(result.has_value());
  return *std::move(result);
}

inline void CheckTypedShpDocument(const Content::ShpModelDocument& document,
                                  Content::ShpFile original,
                                  std::span<const std::uint8_t> event_lengths) {
  std::optional<Content::SeqBank> bank;
  if (!original.sequence.empty()) {
    bank = Required(Content::DecodeSeqBank(
        original.sequence, original.bones.size(), event_lengths));
  }
  original.sequence.clear();
  REQUIRE(document.sound_sequence.has_value() == !original.sound.empty());
  if (document.sound_sequence) {
    const auto id = Content::ShpSoundId(document.id);
    const auto expected = Required(Content::ImportAudioSequence(
        original.sound, Content::SequenceSource::kBank, id));
    CHECK(document.sound_sequence->id == id);
    REQUIRE(document.sound_sequence->sequence);
    CHECK(*document.sound_sequence->sequence == expected.sequence);
  }
  original.sound.clear();
  CHECK(document.shp == original);
  CHECK(document.embedded_sequence == bank);
}

// `payload` (vs.shp-model or vs.wep-model) as the byte form wrote it
// (Extract::kByteLayoutShpVersion): the layout's every byte, the bank IDs by
// slot number, bones by byte, palette_words, a lender by number and each
// weapon rotation's pad beside its angles.
// Weapon `rotations` with each pad beside its angles, as vs.wep-model
// Extract::kStoredPadWepSchemaVersion and earlier wrote them.
[[nodiscard]] inline Content::JsonDocument StoredPadRotations(
    const Content::JsonDocument& rotations) {
  Content::JsonDocument stored = Content::JsonDocument::array();
  for (const Content::JsonDocument& rotation : rotations) {
    std::int64_t pad = Content::kWepUsualRotationPad;
    if (const auto unread = rotation.find("unread"); unread != rotation.end()) {
      pad = unread->at("reserved6").get<std::int64_t>();
    }
    stored.push_back(Content::JsonDocument{{"x", rotation.at("x")},
                                           {"y", rotation.at("y")},
                                           {"z", rotation.at("z")},
                                           {"reserved6", pad}});
  }
  return stored;
}

[[nodiscard]] inline Content::JsonDocument ByteFormPayload(
    const Content::JsonDocument& payload) {
  using Json = Content::JsonDocument;
  const bool shp =
      payload.at("schema").get<std::string>() == Content::kShpModelSchema;
  Content::ShpModel model;
  static_cast<void>(Required(
      Content::ReadShpModelHeader(Content::JsonMembers(payload, "vs"), model)));
  Json bones = Json::array();
  for (const Content::ShpBone& bone : model.bones) {
    bones.push_back(Json{{"length", bone.length},
                         {"parent", bone.parent},
                         {"reserved5", bone.reserved5},
                         {"tag", bone.tag},
                         {"limb_ids", bone.limb_ids},
                         {"auxiliary_tag", bone.auxiliary_tag},
                         {"reserved9", bone.reserved9},
                         {"joint_init", bone.joint_init},
                         {"pose_lock_slot", bone.pose_lock_slot},
                         {"reserved13", bone.reserved13}});
  }
  const Json& texture = payload.at("texture");
  const Json byte_texture =
      texture.contains("image")
          ? Json{{"image", texture.at("image")},
                 {"palette_words", texture.at("palette_row_colors")}}
          : Json{{"lender", texture.at("legacy_lender")},
                 {"uv_scale", texture.at("uv_scale")}};
  Json layout = Json::object();
  Json ids = Json::object();
  std::uint32_t sequence_word = Content::ShpFile{}.sequence_word;
  if (shp) {
    const auto slots = Required(Content::ShpLayoutSlotsOf(
        payload.at("layout"), payload.at("sequence_slots"), "vs"));
    for (const auto& [key, value] :
         Content::ShpLayoutJson(slots.layout).items()) {
      const std::string name =
          key == "shadow_scale_z"   ? "shadow_radius_expand_rate"
          : key == "shadow_scale_x" ? "shadow_radius_shrink_rate"
                                    : key;
      layout[name] = value;
    }
    const auto list = [](const auto& slot_ids) {
      Json list = Json::array();
      for (const auto& id : slot_ids) {
        list.push_back(id ? Json(*id) : Json(nullptr));
      }
      return list;
    };
    ids = Json{{"battle", list(slots.banks.battle)},
               {"special", list(slots.banks.special)}};
    if (payload.contains("unread")) {
      sequence_word =
          payload.at("unread").at("sequence_word").get<std::uint32_t>();
    }
  }
  Json bytes = Json::object();
  for (const auto& [key, value] : payload.items()) {
    if (key == "schema_version") {
      bytes[key] =
          shp ? Extract::kByteLayoutShpVersion : Extract::kByteLayoutWepVersion;
    } else if (key == "layout") {
      bytes[key] = layout;
    } else if (key == "bones") {
      bytes[key] = bones;
    } else if (key == "texture") {
      bytes[key] = byte_texture;
    } else if (key == "bone_rotations") {
      bytes[key] = StoredPadRotations(value);
    } else if (key != "sequence_slots" && key != "unread") {
      bytes[key] = value;
    }
    if (shp && key == "sound") bytes["sequence_word"] = sequence_word;
  }
  if (shp) bytes["sequence_bank_ids"] = std::move(ids);
  return bytes;
}

// Records converter `name` at `version` in `root`'s manifest.
inline void RecordConverterVersion(const std::filesystem::path& root,
                                   std::string_view name,
                                   std::uint32_t version) {
  auto manifest = Required(Content::LoadConversionManifest(root));
  REQUIRE(manifest.has_value());
  if (!manifest) return;
  manifest->converters[std::string(name)] = version;
  REQUIRE(Extract::WriteConversionManifest(root, *manifest).has_value());
}

// A manifest registering each SHP and SEQ file of `files` under the id its
// disc path suggests (model.obj.d0, animation.obj.00_bt1), for the imports
// that look a file's converted model up.
[[nodiscard]] inline Content::ConversionManifest DiscPathModelManifest(
    std::span<const Content::DataStore::Entry> files) {
  Content::ConversionManifest manifest;
  for (const Content::DataStore::Entry& file : files) {
    Content::ConversionOutput output;
    if (file.path.ends_with(Content::kShpExtension)) {
      output.id = Required(Extract::ShpModelIdForDiscPath(file.path));
      output.converter = Content::kShpModelConverterName;
    } else if (file.path.ends_with(Content::kSeqExtension)) {
      output.id = Required(Extract::SeqAnimationIdForDiscPath(file.path));
      output.converter = Content::kSeqAnimationConverterName;
    } else {
      continue;
    }
    output.source = file.path;
    manifest.outputs.push_back(std::move(output));
  }
  return manifest;
}

// The semantic id room naming gives room file `source` (MAP/MAP009.MPD) from
// the extracted files under `root`.
[[nodiscard]] inline std::string NamedRoomId(const std::filesystem::path& root,
                                             std::string_view source) {
  const auto entries = Required(Content::DataStore::LoadManifest(root));
  const auto rooms = Required(Extract::ReadRoomIdentities(root, entries));
  const auto found = rooms.find(source);
  if (found == rooms.end()) {
    FAIL(std::format("no room is named for {}", source));
    return {};
  }
  return found->second.id;
}

// The id zone naming gives zone `zone` from the raw files under `root`.
[[nodiscard]] inline std::string NamedZoneId(const std::filesystem::path& root,
                                             std::uint32_t zone) {
  const auto entries = Required(Content::DataStore::LoadManifest(root));
  const auto zones = Required(Extract::ReadZoneIdentities(root, entries));
  const auto found = zones.find(zone);
  if (found == zones.end()) {
    FAIL(std::format("no zone is named for zone {}", zone));
    return {};
  }
  return found->second.id;
}

// The room.json room file `source` converts to under `root`, relative to it.
[[nodiscard]] inline std::string NamedRoomJson(
    const std::filesystem::path& root, std::string_view source) {
  return std::format(
      "{}/{}", Required(Content::RoomDirectoryOf(NamedRoomId(root, source))),
      Content::kRoomFile);
}

// The little-endian 32-bit word at `at`.
[[nodiscard]] inline std::uint32_t LittleWord(std::span<const std::byte> bytes,
                                              std::size_t at) {
  std::uint32_t word = 0;
  for (std::size_t index = 0; index < 4; ++index) {
    word |= std::to_integer<std::uint32_t>(bytes[at + index]) << (8U * index);
  }
  return word;
}

// Native/data/disc/OBJ, found from the working directory up.
[[nodiscard]] inline std::optional<std::filesystem::path> ExtractedModels() {
  for (auto directory = std::filesystem::current_path();
       directory.has_parent_path() && directory != directory.parent_path();
       directory = directory.parent_path()) {
    const std::filesystem::path models =
        directory / "Native" / "data" / "disc" / "OBJ";
    if (std::filesystem::exists(models)) return models;
  }
  return std::nullopt;
}

// The process's shared store over the extracted data beside `models`; the
// caller's ScopedOverride restores the previous store.
[[nodiscard]] inline const Content::DataStore& ExtractedSharedStore(
    const std::filesystem::path& models) {
  const auto opened =
      Content::DataStore::OpenShared(models.parent_path().parent_path());
  INFO(ErrorOf(opened));
  REQUIRE(opened.has_value());
  const Content::DataStore* const store = Content::DataStore::Get();
  REQUIRE(store != nullptr);
  if (store == nullptr) throw std::logic_error("REQUIRE did not stop the test");
  return *store;
}

[[nodiscard]] inline std::vector<std::byte> ReadModel(
    const std::filesystem::path& path) {
  auto bytes = Extract::ReadFileBytes(path);
  INFO(ErrorOf(bytes));
  REQUIRE(bytes.has_value());
  return *std::move(bytes);
}

// Native/Tests/data/<relative>, found from the working directory up.
[[nodiscard]] inline std::filesystem::path TestDataPath(
    std::string_view relative) {
  const std::string fixture = std::format("Native/Tests/data/{}", relative);
  auto directory = std::filesystem::current_path();
  while (!std::filesystem::exists(directory / fixture) &&
         directory != directory.parent_path()) {
    directory = directory.parent_path();
  }
  return directory / fixture;
}

// The JSON test data file Native/Tests/data/<relative>.
[[nodiscard]] inline Content::JsonDocument JsonFixture(
    std::string_view relative) {
  const std::filesystem::path path = TestDataPath(relative);
  return Required(Content::ParseJsonText(ReadModel(path), relative));
}

// A seeded cold read record's edits applied to `document`, each from the
// value the cold read recorded; `undo` applies them back from their new
// values.
[[nodiscard]] inline Content::JsonDocument ColdReadEdited(
    Content::JsonDocument document, const Content::JsonDocument& record,
    bool undo) {
  using JsonPointer = Content::JsonDocument::json_pointer;
  const auto owner = record.at("record").get<std::string>();
  REQUIRE(!record.at("edits").empty());
  for (const Content::JsonDocument& edit : record.at("edits")) {
    const auto pointer = edit.at("pointer").get<std::string>();
    CAPTURE(pointer);
    CHECK(pointer.starts_with(owner));
    REQUIRE(document.contains(JsonPointer(pointer)));
    Content::JsonDocument& value = document.at(JsonPointer(pointer));
    const Content::JsonDocument& from = edit.at(undo ? "to" : "from");
    REQUIRE(edit.at("to") != edit.at("from"));
    REQUIRE(value == from);
    value = edit.at(undo ? "from" : "to");
  }
  return document;
}

// `json` formatted as text and parsed back.
[[nodiscard]] inline Content::JsonDocument Reparsed(
    const Content::JsonDocument& json) {
  const std::string text = Content::FormatJsonText(json);
  return Required(
      Content::ParseJsonText(std::as_bytes(std::span(text)), "text"));
}

using EventLengths = std::array<std::uint8_t, Content::kSeqEventLengthCount>;

// The game's event stride table, from the extracted BATTLE.PRG beside
// `models`.
[[nodiscard]] inline EventLengths ExtractedEventLengths(
    const std::filesystem::path& models) {
  const std::vector<std::byte> program =
      ReadModel(models.parent_path() / "BATTLE" / "BATTLE.PRG");
  REQUIRE(program.size() >=
          Content::kSeqEventLengthsAt + Content::kSeqEventLengthCount);
  EventLengths lengths{};
  for (std::size_t op = 0; op < lengths.size(); ++op) {
    lengths.at(op) = std::to_integer<std::uint8_t>(
        program.at(Content::kSeqEventLengthsAt + op));
  }
  return lengths;
}

// Whether the extracted model `lender` in `models` is coloured, which a model
// that borrows its texture needs to decode.
[[nodiscard]] inline bool LenderColored(const std::filesystem::path& models,
                                        std::int32_t lender) {
  const std::vector<std::byte> bytes =
      ReadModel(models / std::format("{:02X}.SHP", lender));
  const auto lent = Content::PeekShpTexture(bytes);
  INFO(ErrorOf(lent));
  REQUIRE(lent.has_value());
  REQUIRE(lent->flags.has_value());
  return lent->flags == Content::kShp4BitTexture;
}

[[nodiscard]] inline Content::JsonDocument ParseGltf(
    std::span<const std::byte> bytes) {
  auto gltf = Content::ParseJsonText(bytes, "model.gltf");
  INFO(ErrorOf(gltf));
  REQUIRE(gltf.has_value());
  return *std::move(gltf);
}

// What each model converter reported.
struct ModelReports {
  Extract::ModelConversionReport characters;
  Extract::ModelConversionReport weapons;
  Extract::ModelConversionReport animation_sets;
  Extract::ModelConversionReport actor_textures;
  Extract::TableConversionReport animation_set_requests;
  Extract::ModelConversionReport archetypes;
  Extract::ZoneConversionReport zones;
};

// A temporary data root whose files.tsv lists `sources` as raw files from
// sector `first_lba` (kFirstLba unless given) on.
class ModelRoot {
 public:
  static constexpr std::uint32_t kFirstLba = 100;
  // Wide enough for a file's sector-rounded size.
  static constexpr std::uint64_t kSectorBytes =
      Content::DataStore::kDataSectorBytes;

  explicit ModelRoot(const std::vector<Extract::SourceFile>& sources,
                     std::uint32_t first_lba = kFirstLba)
      : root_(std::filesystem::temp_directory_path() /
              std::format(
                  "vs-models-{}-{}",
                  std::chrono::steady_clock::now().time_since_epoch().count(),
                  sequence++)) {
    std::filesystem::create_directories(root_ / "disc");
    std::ofstream manifest(root_ / Content::DataStore::ManifestName);
    manifest << "lba\tsize\tform\tpath\n";
    std::uint32_t lba = first_lba;
    for (const Extract::SourceFile& source : sources) {
      const std::filesystem::path file =
          root_ / "disc" / std::filesystem::path(source.path);
      std::filesystem::create_directories(file.parent_path());
      std::ofstream output(file, std::ios::binary | std::ios::trunc);
      output.write(reinterpret_cast<const char*>(source.bytes.data()),
                   static_cast<std::streamsize>(source.bytes.size()));
      REQUIRE(output.good());
      manifest << lba << '\t' << source.bytes.size() << "\traw\t" << source.path
               << '\n';
      const std::uint64_t sectors =
          (source.bytes.size() + kSectorBytes - 1) / kSectorBytes;
      reads_.push_back({.lba = lba,
                        .rounded_size = sectors * kSectorBytes,
                        .event_lengths = {}});
      lba += static_cast<std::uint32_t>(sectors);
    }
    REQUIRE(manifest.good());
  }
  // NOLINTNEXTLINE(bugprone-exception-escape): errors use the error_code API.
  ~ModelRoot() {
    std::error_code error;
    std::filesystem::remove_all(root_, error);
    if (error) {
      std::fprintf(stderr, "model fixture left files: %s\n",
                   error.message().c_str());
    }
  }
  ModelRoot(const ModelRoot&) = delete;
  ModelRoot& operator=(const ModelRoot&) = delete;
  ModelRoot(ModelRoot&&) = delete;
  ModelRoot& operator=(ModelRoot&&) = delete;

  [[nodiscard]] const std::filesystem::path& Root() const { return root_; }
  // The read of the `index`th source.
  [[nodiscard]] const Content::ConvertedModelRead& Read(
      std::size_t index) const {
    return reads_.at(index);
  }

  // Runs every required converter; the models' reports.
  [[nodiscard]] ModelReports Convert() const {
    static_cast<void>(Required(Extract::ConvertDiscImages(root_, false)));
    static_cast<void>(Required(Extract::ConvertDiscTables(root_, false)));
    static_cast<void>(
        Required(Extract::ConvertDiscActionCategories(root_, false)));
    auto characters = Required(Extract::ConvertDiscModels(root_, false));
    auto weapons = Required(Extract::ConvertDiscWeapons(root_, false));
    auto sets = Required(Extract::ConvertDiscAnimationSets(root_, false));
    auto textures = Required(Extract::ConvertDiscActorTextures(root_, false));
    auto requests =
        Required(Extract::ConvertDiscAnimationSetRequests(root_, false));
    auto archetypes = Required(Extract::ConvertDiscArchetypes(root_, false));
    // The zones name the archetypes, so they convert after them.
    auto zones = Required(Extract::ConvertDiscZones(root_, false));
    // The rooms name the zones.
    static_cast<void>(Required(Extract::ConvertDiscRooms(root_, false)));
    static_cast<void>(
        Required(Extract::ConvertDiscPuzzleChallenges(root_, false)));
    // The events name the zones, rooms and catalogs.
    static_cast<void>(Required(Extract::ConvertDiscEvents(root_, false)));
    static_cast<void>(Required(Extract::ConvertDiscAreaMaps(root_, false)));
    static_cast<void>(Required(Extract::ConvertDiscEffects(root_, false)));
    RecordAudioConversions(root_);
    return {.characters = std::move(characters),
            .weapons = std::move(weapons),
            .animation_sets = std::move(sets),
            .actor_textures = std::move(textures),
            .animation_set_requests = requests,
            .archetypes = std::move(archetypes),
            .zones = zones};
  }

  // Applies `edit` to the converted glTF file `stem` in `directory`
  // (kShpModelDirectory or kWepModelDirectory).
  void EditGltf(std::string_view directory, std::string_view stem,
                const std::function<void(Content::JsonDocument&)>& edit) const {
    const std::filesystem::path path =
        root_ / std::filesystem::path(directory) /
        std::format("{}{}", stem, Content::kGltfSuffix);
    Content::JsonDocument gltf = ParseGltf(ReadModel(path));
    edit(gltf);
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output << Content::FormatJsonText(gltf) << '\n';
    REQUIRE(output.good());
  }

 private:
  static inline unsigned sequence = 0;
  std::filesystem::path root_;
  std::vector<Content::ConvertedModelRead> reads_;
};

using ModelLoader = std::expected<std::vector<std::byte>, std::string> (*)(
    const Content::DataStore&, const Content::ConvertedModelRead&);

// What `load` gives for `read` from a store opened over `root`.
[[nodiscard]] inline std::expected<std::vector<std::byte>, std::string>
LoadModel(const std::filesystem::path& root,
          const Content::ConvertedModelRead& read, ModelLoader load) {
  Content::DataStore::ScopedOverride restore;
  if (auto opened = Content::DataStore::Open(root); !opened) {
    return std::unexpected(opened.error());
  }
  const Content::DataStore* store = Content::DataStore::Get();
  if (store == nullptr) return std::unexpected("no store is open");
  if (auto required = store->RequireConversions(); !required) {
    return std::unexpected(required.error());
  }
  return load(*store, read);
}

// Every raw file in the extracted data ending with `extension`, loaded from
// its conversion with `load` and the event stride table `event_lengths`, is
// the file's exact bytes; the count of them.
[[nodiscard]] inline std::size_t CheckExtractedModelsLoad(
    const std::filesystem::path& models, std::string_view extension,
    ModelLoader load, std::span<const std::uint8_t> event_lengths = {}) {
  Content::DataStore::ScopedOverride restore;
  const auto opened =
      Content::DataStore::OpenShared(models.parent_path().parent_path());
  INFO(ErrorOf(opened));
  REQUIRE(opened.has_value());
  const Content::DataStore* store = Content::DataStore::Get();
  REQUIRE(store != nullptr);
  if (store == nullptr) return 0;
  std::size_t loaded = 0;
  for (const Content::DataStore::Entry& entry : store->Entries()) {
    if (entry.form != "raw" || !entry.path.ends_with(extension)) continue;
    CAPTURE(entry.path);
    const auto bytes = load(
        *store, {.lba = entry.lba,
                 .rounded_size = entry.SectorCount() * ModelRoot::kSectorBytes,
                 .event_lengths = event_lengths});
    INFO(ErrorOf(bytes));
    REQUIRE(bytes.has_value());
    CHECK(*bytes == ReadModel(store->FileOf(entry)));
    ++loaded;
  }
  return loaded;
}

}  // namespace VS::test_support
