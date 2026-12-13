#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Actors/ActorGeometry.hpp"
#include "Actors/ActorRecord.hpp"
#include "Actors/Skeleton.hpp"
#include "Actors/TextureAnimation.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedModels.hpp"
#include "Content/DataStore.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/ShpFile.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Render/ModelGeometry.hpp"
#include "TestSupport/ModelFixtures.hpp"

// The seeded character model cold read (#203, Docs/pipeline/SHP_COLD_READ.md):
// each sampled record of the extracted models takes the authoring edit its
// reading names. The edited glTF reads as production reads it, writes back to
// the edited payload, undoes to the original and still encodes to an SHP file
// that decodes to it; and the consumer the reading names (the actor record,
// its texture animation, slot lookup, bone search, mesh, body parts or
// texture lender) receives the edit.
namespace {

namespace content = VS::Content;
namespace actors = VS::Actors;
using JsonPointer = content::JsonDocument::json_pointer;
using ModelPtr = std::shared_ptr<const content::ShpModelDocument>;
using VS::test_support::ErrorOf;
using VS::test_support::Required;

constexpr std::string_view kPayload = "/asset/extras/vs";
constexpr std::string_view kLayout = "/asset/extras/vs/layout";
// Enough scroll steps for every sampled window to reach its bounds.
constexpr int kScrollTicks = 512;
constexpr int kScrollTickSpeed = 2;
constexpr int kSheetFrames = 16;

// The record's edits applied to `document`, each from the value the cold read
// recorded; `undo` applies them back from their new values.
content::JsonDocument Edited(content::JsonDocument document,
                             const content::JsonDocument& record, bool undo) {
  const auto owner = record.at("record").get<std::string>();
  REQUIRE(!record.at("edits").empty());
  for (const content::JsonDocument& edit : record.at("edits")) {
    const auto pointer = edit.at("pointer").get<std::string>();
    CAPTURE(pointer);
    CHECK(pointer.starts_with(owner));
    REQUIRE(document.contains(JsonPointer(pointer)));
    content::JsonDocument& value = document.at(JsonPointer(pointer));
    const content::JsonDocument& from = edit.at(undo ? "to" : "from");
    REQUIRE(edit.at("to") != edit.at("from"));
    REQUIRE(value == from);
    value = edit.at(undo ? "from" : "to");
  }
  return document;
}

// `json` without the values no native code reads, its members in any order.
nlohmann::json ReadValues(const content::JsonDocument& json) {
  nlohmann::json values(json);
  const auto strip = [](auto& self, nlohmann::json& node) -> void {
    if (node.is_object()) node.erase("unread");
    if (node.is_structured()) {
      for (nlohmann::json& child : node) self(self, child);
    }
  };
  strip(strip, values);
  return values;
}

// A model's glTF as its author sees it, and where its files are.
struct ModelFiles {
  std::filesystem::path directory;
  std::string stem;
  content::JsonDocument gltf;
};

ModelFiles FilesOf(const content::DataStore& store, const std::string& id) {
  const content::ConversionOutput* const output =
      store.Conversions() != nullptr ? store.Conversions()->Find(id) : nullptr;
  REQUIRE(output != nullptr);
  const auto gltf = std::ranges::find_if(
      output->files,
      [](const std::string& file) { return file.ends_with(".gltf"); });
  REQUIRE(gltf != output->files.end());
  const std::filesystem::path path = store.Root() / *gltf;
  return {.directory = path.parent_path(),
          .stem = path.stem().string(),
          .gltf = Required(
              content::ParseJsonText(VS::test_support::ReadModel(path), id))};
}

// The model the files hold with `gltf` in place of the glTF, as production
// reads it; it writes back to `gltf`'s payload without its asset label.
ModelPtr Decoded(const ModelFiles& files, const content::JsonDocument& gltf) {
  const std::string text = content::FormatJsonText(gltf);
  const auto bytes = std::as_bytes(std::span(text));
  const content::ImageFileReader directory =
      content::DirectoryFileReader(files.directory);
  const std::string name = files.stem + ".gltf";
  const content::ImageFileReader read =
      [&](const std::string& file) -> content::ImageFileBytes {
    if (file == name) return std::vector<std::byte>(bytes.begin(), bytes.end());
    return directory(file);
  };
  auto model = std::make_shared<const content::ShpModelDocument>(
      Required(content::DecodeShpModelFiles(files.stem, read)));
  content::JsonDocument payload = gltf.at(JsonPointer(std::string(kPayload)));
  payload.erase("display_name");
  std::optional<std::size_t> sound;
  if (!payload.at("sound").is_null()) {
    sound = payload.at("sound").get<std::size_t>();
  }
  CHECK(content::ShpModelPayload(*model, sound) == payload);
  return model;
}

// The lender of `model`'s texture, null for its own.
ModelPtr LenderOf(const content::DataStore& store,
                  const content::ShpModelDocument& model) {
  return Required(content::LoadCharacterTextureDefinition(store, model));
}

// The original model encodes to its disc file byte for byte; the edited one
// still encodes to an SHP file that decodes to it, the same file exactly when
// `same_file`.
void CheckEncodes(const content::DataStore& store,
                  const content::ShpModelDocument& original,
                  const content::ShpModelDocument& edited,
                  std::span<const std::uint8_t> events, bool same_file) {
  const content::DataStore::Entry* const source = store.Find(original.source);
  REQUIRE(source != nullptr);
  const auto disc = Required(store.ReadAll(*source));
  const auto disc_bytes = std::as_bytes(std::span(disc));
  CHECK(std::ranges::equal(
      Required(content::EncodeShpModelDocument(original, events)), disc_bytes));
  const auto encoded =
      Required(content::EncodeShpModelDocument(edited, events));
  CHECK(std::ranges::equal(encoded, disc_bytes) == same_file);
  std::optional<bool> lender_colored;
  if (const ModelPtr lender = LenderOf(store, edited)) {
    lender_colored = lender->shp.colored;
  }
  auto decoded = Required(content::DecodeShp(encoded, lender_colored));
  decoded.sequence.clear();
  CHECK(decoded == edited.shp);
}

// --- The layout family: what the actor record holds and plays.

// The actor record's layout in the payload's terms.
nlohmann::json ActorLayout(const actors::ActorRecord& actor) {
  nlohmann::json json;
  json["texture_overlays"] = nlohmann::json::array();
  for (const auto& row : actor.texture_overlays) {
    json["texture_overlays"].push_back({{"x", row.x},
                                        {"y", row.y},
                                        {"width", row.width},
                                        {"height", row.height}});
  }
  json["texture_cell_origins"] = nlohmann::json::array();
  for (const auto& row : actor.texture_cell_origins) {
    json["texture_cell_origins"].push_back(
        {{"x", row.x}, {"y", row.y}, {"columns", row.columns}});
  }
  json["texture_scroll_bounds"] = nlohmann::json::array();
  for (const auto& row : actor.texture_scroll_bounds) {
    json["texture_scroll_bounds"].push_back(
        {{"x", row.x},
         {"y", row.y},
         {"width", row.width},
         {"height", row.height},
         {"initial_step_x", row.initial_step_x},
         {"initial_step_y", row.initial_step_y},
         {"bounces", row.bounces != 0},
         {"interval", row.interval}});
  }
  json["collision_radius"] = actor.collision_radius;
  json["collision_height"] = actor.collision_height;
  json["occupancy_radius"] = actor.occupancy_radius;
  json["occupancy_height"] = actor.occupancy_height;
  json["target_point_height"] = actor.target_point_height;
  json["floor_lit"] = actor.floor_lit != 0;
  json["shadow_radius"] = actor.shadow_radius;
  json["shadow_scale_z"] = actor.shadow_radius_expand_rate;
  json["shadow_scale_x"] = actor.shadow_radius_shrink_rate;
  json["menu_camera_distance"] = actor.menu_camera_distance;
  json["anchor_height"] = actor.anchor_height;
  return json;
}

actors::TextureOverlay OverlayOf(const actors::TextureOverlayRect& row) {
  return {.x = row.x, .y = row.y, .width = row.width, .height = row.height};
}

// The texture copies the actor's layout makes: each channel's fallback sheet
// frames (TextureAnimationLive.cpp UploadLiveActorTextureFrame), a scripted
// copy of the first cell over each overlay, and the scroll layers from their
// spawn state (ActorAssets.cpp) over kScrollTicks ticks.
struct TexturePlay {
  std::vector<actors::TexturePixelMove> frames;
  std::vector<actors::TexturePixelMove> copies;
  std::vector<actors::TexturePixelMove> scrolls;
  bool operator==(const TexturePlay&) const = default;
};

TexturePlay Play(const actors::ActorRecord& actor, actors::TextureDepth depth) {
  TexturePlay play;
  for (int channel = 0; channel < actors::kTextureAnimationChannels;
       ++channel) {
    const auto& origin = actor.texture_cell_origins[channel];
    const auto sheet = actors::ChannelCellSheet(
        {}, {.x = origin.x, .y = origin.y, .columns = origin.columns}, channel);
    if (!sheet || sheet->overlay == 0 ||
        sheet->overlay > actors::kTextureOverlayCount) {
      continue;
    }
    const auto overlay = OverlayOf(actor.texture_overlays[sheet->overlay - 1]);
    for (int frame = 0; frame < kSheetFrames; ++frame) {
      play.frames.push_back(
          actors::TextureFramePixels(*sheet, overlay, depth, frame));
    }
  }
  for (const auto& row : actor.texture_overlays) {
    play.copies.push_back(
        actors::TextureOverlayPixels(0, 0, OverlayOf(row), depth));
  }
  actors::TextureScrolling scrolling;
  for (std::size_t layer = 0; layer < scrolling.bounds.size(); ++layer) {
    const auto& bounds = actor.texture_scroll_bounds[layer];
    scrolling.bounds.at(layer) = {.x = bounds.x,
                                  .y = bounds.y,
                                  .width = bounds.width,
                                  .height = bounds.height,
                                  .bounces = bounds.bounces != 0};
    scrolling.states.at(layer) = {
        .x = bounds.x,
        .y = bounds.y,
        .step_x = static_cast<std::int8_t>(bounds.initial_step_x),
        .step_y = static_cast<std::int8_t>(bounds.initial_step_y),
        .interval = bounds.interval,
        .timer = 0};
    scrolling.overlays.at(layer) = OverlayOf(actor.texture_overlays[layer]);
  }
  for (int tick = 0; tick < kScrollTicks; ++tick) {
    for (const auto& move :
         actors::StepTextureScrollingPixels(scrolling, depth, kScrollTickSpeed,
                                            actors::kNoCarriedScrollHeight)) {
      if (move) play.scrolls.push_back(*move);
    }
  }
  return play;
}

void CheckLayoutRecord(const content::DataStore& store,
                       const content::JsonDocument& record,
                       const content::JsonDocument& original_json,
                       const content::JsonDocument& edited_json,
                       const ModelPtr& original, const ModelPtr& edited) {
  const auto pointer = record.at("record").get<std::string>();
  REQUIRE(pointer.starts_with(kLayout));
  const nlohmann::json::json_pointer at(pointer.substr(kLayout.size()));
  actors::ActorRecord before{};
  actors::ActorRecord after{};
  REQUIRE(actors::ApplyActorModelLayout(before, original->shp.layout));
  REQUIRE(actors::ApplyActorModelLayout(after, edited->shp.layout));
  const auto read = ReadValues(edited_json.at(JsonPointer(pointer)));
  CHECK(ActorLayout(after).at(at) == read);
  CHECK(ActorLayout(before).at(at) ==
        ReadValues(original_json.at(JsonPointer(pointer))));
  CHECK(ActorLayout(before) != ActorLayout(after));
  if (record.at("kind") == "values") return;
  const ModelPtr lender = LenderOf(store, *original);
  const auto& texture = (lender ? lender : original)->shp.texture;
  REQUIRE(texture.has_value());
  const auto depth = texture.has_value() && texture->Is8Bit()
                         ? actors::TextureDepth::k8Bit
                         : actors::TextureDepth::k4Bit;
  CHECK(Play(before, depth) != Play(after, depth));
}

// The bank a battle slot loads (ActorAssetsLive.cpp
// ResolveNativeBodySequenceRequest), or null.
const content::SeqFile* SlotBank(const content::ShpModelDocument& model,
                                 std::string_view key) {
  const auto slot = std::ranges::find(content::kShpBattleSlotKeys, key);
  REQUIRE(slot != content::kShpBattleSlotKeys.end());
  const auto& id = model.sequence_bank_ids.battle.at(
      static_cast<std::size_t>(slot - content::kShpBattleSlotKeys.begin()));
  if (!id) return nullptr;
  const auto bank = std::ranges::find(model.sequences, *id,
                                      &content::ShpSequenceBankDocument::id);
  return bank == model.sequences.end() ? nullptr : &bank->animation.file;
}

// The edited crossbow slot loads the bank the polearm slot loads.
void CheckSlotRecord(const content::ShpModelDocument& original,
                     const content::ShpModelDocument& edited) {
  const content::SeqFile* const before = SlotBank(original, "crossbow");
  const content::SeqFile* const after = SlotBank(edited, "crossbow");
  REQUIRE(before != nullptr);
  REQUIRE(after != nullptr);
  CHECK(*after != *before);
  CHECK(after == SlotBank(edited, "polearm"));
  CHECK(edited.shp.layout == original.shp.layout);
}

// --- The model family: what the game's mesh, skeleton and texture hold.

std::shared_ptr<const actors::ActorGeometryResource> Geometry(
    const ModelPtr& model) {
  return Required(actors::BuildActorGeometry(model, 0));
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
content::JsonDocument MeshPolygon(const content::ShpModelDocument& model,
                                  const VS::Render::ModelMesh& mesh,
                                  std::size_t order) {
  const auto counts = content::ShpPolygonCountsOf(model.shp);
  const PolygonPlace place = PlaceOf(order, counts);
  const auto& face = mesh.parts.at(place.part).at(place.index);
  const content::ShpPolygonEntry entry{
      .order = order,
      .corners = face.corners,
      .flags = static_cast<std::uint8_t>(face.flags),
      .extra = model.shp.parts.at(place.part).at(place.index).extra};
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
      PlaceOf(order, content::ShpPolygonCountsOf(edited->shp));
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

// The body part polygon `face` of `part` pulses with, or none
// (ModelGeometry.cpp MeshLimbPalette).
std::optional<std::size_t> BodyPartOf(const VS::Render::ModelMesh& mesh,
                                      std::size_t part, std::size_t face) {
  std::uint64_t end = 0;
  for (std::size_t limb = 0; limb < VS::Render::kModelLimbGroups; ++limb) {
    end += mesh.limb_ranges.at(part).at(limb);
    if (face < end) return limb;
  }
  return std::nullopt;
}

content::JsonDocument MeshBodyParts(const VS::Render::ModelMesh& mesh) {
  content::ShpLimbRanges ranges{};
  for (std::size_t part = 0; part < mesh.limb_ranges.size(); ++part) {
    for (std::size_t limb = 0; limb < VS::Render::kModelLimbGroups; ++limb) {
      ranges.at((part * VS::Render::kModelLimbGroups) + limb) =
          static_cast<std::uint16_t>(mesh.limb_ranges.at(part).at(limb));
    }
  }
  return content::ShpBodyPartPolygonsJson(ranges);
}

void CheckBodyPartRecord(const content::JsonDocument& record,
                         const content::JsonDocument& edited_json,
                         const ModelPtr& original, const ModelPtr& edited) {
  const auto pointer = record.at("record").get<std::string>();
  const auto before = Geometry(original);
  const auto after = Geometry(edited);
  CHECK(MeshBodyParts(after->mesh) ==
        edited_json.at(JsonPointer(pointer).parent_pointer()));
  CHECK(MeshBodyParts(before->mesh) != MeshBodyParts(after->mesh));
  REQUIRE(record.contains("moves"));
  for (const content::JsonDocument& move : record.at("moves")) {
    const auto triangle = move.at("triangle").get<std::size_t>();
    CAPTURE(triangle);
    const auto part_of = [](const content::JsonDocument& value) {
      return value.is_null() ? std::nullopt
                             : std::optional(value.get<std::size_t>());
    };
    CHECK(BodyPartOf(before->mesh, 0, triangle) == part_of(move.at("before")));
    CHECK(BodyPartOf(after->mesh, 0, triangle) == part_of(move.at("after")));
  }
}

void CheckBoneRecord(const content::JsonDocument& record,
                     const ModelPtr& original, const ModelPtr& edited) {
  const auto labels = [](const content::ShpModelDocument& model) {
    std::vector<actors::BoneLabels> bones;
    for (const content::ShpBone& bone : model.shp.bones) {
      bones.push_back({.tag = bone.tag,
                       .limb_ids = bone.limb_ids,
                       .auxiliary_tag = bone.auxiliary_tag});
    }
    return bones;
  };
  REQUIRE(record.contains("finds"));
  const content::JsonDocument& finds = record.at("finds");
  const auto tag = finds.at("tag").get<std::int32_t>();
  CHECK(
      actors::FindBoneTag(labels(*original), tag, actors::BoneTagKind::kTag) ==
      finds.at("before").get<std::size_t>());
  CHECK(actors::FindBoneTag(labels(*edited), tag, actors::BoneTagKind::kTag) ==
        finds.at("after").get<std::size_t>());
  CHECK(Geometry(edited)->definition == edited);
}

// The edited model wears its lender's texture, at the size its UVs were
// scaled for.
void CheckTextureRecord(const content::DataStore& store,
                        const content::JsonDocument& record,
                        const content::JsonDocument& edited_json,
                        const ModelPtr& original, const ModelPtr& edited) {
  CHECK(LenderOf(store, *original) == nullptr);
  const ModelPtr lender = LenderOf(store, *edited);
  REQUIRE(lender != nullptr);
  REQUIRE(lender->shp.texture.has_value());
  REQUIRE(edited->shp.lender.has_value());
  const auto& texture = *lender->shp.texture;
  CHECK(
      edited_json.at(JsonPointer(record.at("record").get<std::string>())) ==
      content::JsonDocument{{"lender", lender->id},
                            {"legacy_lender", *edited->shp.lender},
                            {"uv_scale", {texture.Width(), texture.Height()}}});
  CHECK(lender->shp.colored == edited->shp.colored);
  CHECK(content::ShpUvScale(*edited) == content::ShpUvScale(*original));
  CHECK_FALSE(edited->shp.texture.has_value());
}

void CheckColdReadEdit(const content::DataStore& store,
                       const content::JsonDocument& record,
                       std::span<const std::uint8_t> events) {
  const auto id = record.at("model").get<std::string>();
  const auto kind = record.at("kind").get<std::string>();
  CAPTURE(id, kind, record.at("record").get<std::string>());
  const ModelFiles files = FilesOf(store, id);
  const ModelPtr original = Decoded(files, files.gltf);
  CHECK(*original ==
        *Required(content::LoadCharacterModelDefinition(store, id)));

  const content::JsonDocument edited_json = Edited(files.gltf, record, false);
  const ModelPtr edited = Decoded(files, edited_json);
  CHECK(*edited != *original);
  CHECK(Edited(edited_json, record, true) == files.gltf);
  CheckEncodes(store, *original, *edited, events, kind == "slot");

  if (kind == "slot") {
    CheckSlotRecord(*original, *edited);
  } else if (record.at("family") == "layout") {
    CheckLayoutRecord(store, record, files.gltf, edited_json, original, edited);
  } else if (kind == "polygon") {
    CheckPolygonRecord(record, edited_json, original, edited);
  } else if (kind == "body_part") {
    CheckBodyPartRecord(record, edited_json, original, edited);
  } else if (kind == "bone") {
    CheckBoneRecord(record, original, edited);
  } else if (kind == "texture") {
    CheckTextureRecord(store, record, edited_json, original, edited);
  } else {
    FAIL("Unknown cold-read kind " << kind);
  }
}

}  // namespace

TEST_CASE("Each seeded character model cold-read edit reads back and plays",
          "[content-models][shp][shp-cold-read][extract]") {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  content::DataStore::ScopedOverride restore;
  const content::DataStore* const store =
      &VS::test_support::ExtractedSharedStore(*models);
  const auto events = VS::test_support::ExtractedEventLengths(*models);
  const content::JsonDocument fixture =
      VS::test_support::JsonFixture("models/shp-cold-read-edits.json");
  const content::JsonDocument& records = fixture.at("records");
  // Five records from each family.
  CHECK(records.size() == 10);
  for (const content::JsonDocument& record : records) {
    CheckColdReadEdit(*store, record, events);
  }
}
