#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Actors/ActorGeometry.hpp"
#include "Actors/ActorRecord.hpp"
#include "Actors/TextureAnimation.hpp"
#include "Content/ActorAssets.hpp"
#include "Content/AnimationSet.hpp"
#include "Content/AnimationSetRequests.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedModels.hpp"
#include "Content/DataStore.hpp"
#include "Content/EsqFile.hpp"
#include "Content/EtmFile.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/NativeImage.hpp"
#include "Content/ShpFile.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Core/Sha256.hpp"
#include "Extract/ImageFilesWriter.hpp"
#include "TestSupport/ModelFixtures.hpp"

// The seeded ETM cold read (#207, Docs/pipeline/ETM_COLD_READ.md): each
// sampled record of the extracted actor texture regions and their set
// bindings takes the authoring edit its reading names. An edited region
// writes back through its image files; the original regions rebuild their ETM
// file byte for byte, and the edited ones rebuild a sheet that decodes to them
// or are refused at the region they would overlap; and the set's actor draws
// the frame from the edited pixels through production binding. An edited
// binding reads back, undoes, leaves its ESQ file unchanged and moves what the
// actor draws.
namespace {

namespace content = VS::Content;
namespace actors = VS::Actors;
using SetPtr = std::shared_ptr<const content::AnimationSetDocument>;
using TexturePtr = std::shared_ptr<const content::ActorTextureDefinition>;
using Indices = std::vector<std::uint8_t>;
using VS::test_support::ColdReadEdited;
using VS::test_support::ErrorOf;
using VS::test_support::Required;

struct Rect {
  std::size_t x = 0;
  std::size_t y = 0;
  std::size_t width = 0;
  std::size_t height = 0;
};

Rect RectOf(const content::JsonDocument& at,
            const content::JsonDocument& size) {
  return {.x = at.at(0).get<std::size_t>(),
          .y = at.at(1).get<std::size_t>(),
          .width = size.at(0).get<std::size_t>(),
          .height = size.at(1).get<std::size_t>()};
}

std::string IndicesSha256(const content::NativeImage& image) {
  return VS::Core::Sha256Hex(std::as_bytes(std::span(image.indices)));
}

// The indices of `rect` in `image`, or nothing when it leaves the image.
std::optional<Indices> Pixels(const content::NativeImage& image,
                              const Rect& rect) {
  if (rect.x + rect.width > image.width ||
      rect.y + rect.height > image.height) {
    return std::nullopt;
  }
  Indices pixels;
  for (std::size_t row = rect.y; row < rect.y + rect.height; ++row) {
    const auto line = image.indices.begin() +
                      static_cast<std::ptrdiff_t>(row * image.width + rect.x);
    pixels.insert(pixels.end(), line,
                  line + static_cast<std::ptrdiff_t>(rect.width));
  }
  return pixels;
}

void PutPixels(content::NativeImage& image, std::size_t x, std::size_t y,
               std::size_t width, const Indices& pixels) {
  REQUIRE(pixels.size() % width == 0);
  for (std::size_t row = 0; row < pixels.size() / width; ++row) {
    REQUIRE(x + width <= image.width);
    REQUIRE(y + row < image.height);
    std::ranges::copy(
        std::span(pixels).subspan(row * width, width),
        image.indices.begin() +
            static_cast<std::ptrdiff_t>(((y + row) * image.width) + x));
  }
}

// `original` after the record's pixel edits (test_content_schemas.py
// etm_edited_pixels).
content::ImageDocument Edited(const content::ImageDocument& original,
                              const content::JsonDocument& edits) {
  content::ImageDocument edited = original;
  content::NativeImage& image = edited.image;
  for (const content::JsonDocument& edit : edits) {
    const auto op = edit.at("op").get<std::string>();
    if (op == "resize") {
      image.height = edit.at("height").get<std::uint32_t>();
      image.indices.resize(std::size_t{image.width} * image.height, 0);
      continue;
    }
    if (op == "copy") {
      const Rect from = RectOf(edit.at("from"), edit.at("size"));
      const Rect to = RectOf(edit.at("to"), edit.at("size"));
      const auto pixels = Pixels(image, from);
      REQUIRE(pixels.has_value());
      if (pixels) PutPixels(image, to.x, to.y, to.width, *pixels);
      continue;
    }
    const Rect at = RectOf(edit.at("at"), edit.at("size"));
    auto pixels = Pixels(image, at);
    REQUIRE(pixels.has_value());
    if (!pixels) continue;
    if (op == "mirror") {
      for (std::size_t row = 0; row < at.height; ++row) {
        std::ranges::reverse(
            std::span(*pixels).subspan(row * at.width, at.width));
      }
    } else {
      REQUIRE(op == "recolor");
      std::ranges::replace(*pixels, edit.at("from").get<std::uint8_t>(),
                           edit.at("to").get<std::uint8_t>());
    }
    PutPixels(image, at.x, at.y, at.width, *pixels);
  }
  return edited;
}

// The effect texture production publishes with set `id`.
TexturePtr SheetOf(const content::DataStore& store, const std::string& id) {
  const auto requests = Required(content::LoadAnimationSetRequests(store));
  for (const content::AnimationSetRequest& request : requests->requests) {
    if (request.animation_set == id && !request.effect_texture.empty()) {
      return Required(
          content::LoadActorTextureDefinition(store, request.effect_texture));
    }
  }
  FAIL("set " << id << " has no effect texture");
  return nullptr;
}

// The actor record production builds for the set's actor model, bound to the
// set's entry with `sheet` (AnimationSetColdReadTests.cpp ActorFor).
content::ActorAssetRecord BoundActor(const content::DataStore& store,
                                     const SetPtr& set, TexturePtr sheet,
                                     const content::JsonDocument& record) {
  const auto& model =
      set->entries.at(record.at("entry").get<std::size_t>())
          .actor_models.at(record.at("actor_model").get<std::size_t>());
  content::ActorAssetRecord actor;
  actor.native_model =
      Required(content::LoadCharacterModelDefinition(store, model.model_id));
  const auto lender = Required(
      content::LoadCharacterTextureDefinition(store, *actor.native_model));
  const auto& texture = (lender ? lender : actor.native_model)->shp.texture;
  REQUIRE(texture.has_value());
  actor.is_8bit_texture = texture.has_value() && texture->Is8Bit();
  actor.bone_count =
      static_cast<std::uint8_t>(actor.native_model->shp.bones.size());
  actor.model_id = model.legacy_model_id;
  const content::SharedSequenceBank bank{
      .native_definition = set,
      .native_textures = Required(
          content::ResolveAnimationSetTextures(set, std::move(sheet)))};
  REQUIRE(content::BindSharedActorSequence(bank, 0, actor));
  REQUIRE(actor.native_shared_textures[0] != nullptr);
  return actor;
}

// What the record's channel and frame draw: the rectangle of the bound region
// (TextureAnimationLive.cpp UploadLiveActorTextureFrame and QueueNativeMove)
// and its indices, nothing when the rectangle leaves the region.
struct Drawn {
  Rect rect;
  std::optional<Indices> pixels;
};

Drawn Draw(const content::ActorAssetRecord& actor,
           const content::JsonDocument& record) {
  const int channel = record.at("channel").get<int>();
  actors::ActorRecord layout{};
  REQUIRE(
      actors::ApplyActorModelLayout(layout, actor.native_model->shp.layout));
  const auto& origin = layout.texture_cell_origins[channel];
  const auto sheet = actors::ChannelCellSheet(
      {}, {.x = origin.x, .y = origin.y, .columns = origin.columns}, channel);
  REQUIRE(sheet.has_value());
  if (!sheet) return {};
  const auto& overlay = layout.texture_overlays[sheet->overlay - 1];
  const auto move = actors::TextureFramePixels(
      *sheet,
      {.x = overlay.x,
       .y = overlay.y,
       .width = overlay.width,
       .height = overlay.height},
      actor.is_8bit_texture != 0 ? actors::TextureDepth::k8Bit
                                 : actors::TextureDepth::k4Bit,
      record.at("frame").get<int>());
  const content::AnimationSetTextureSource& source =
      *actor.native_shared_textures[0];
  const Rect rect{
      .x = static_cast<std::size_t>(move.source_x),
      .y = static_cast<std::size_t>(move.source_y) + source.origin_y,
      .width = static_cast<std::size_t>(move.width),
      .height = static_cast<std::size_t>(move.height)};
  return {.rect = rect, .pixels = Pixels(source.image->image, rect)};
}

// The original regions rebuild the ETM file byte for byte; the edited sheet
// rebuilds a file that decodes to its regions, or is refused as the record
// says.
void CheckRebuilds(const content::DataStore& store,
                   const content::ActorTextureDefinition& sheet,
                   std::size_t region, const content::ImageDocument& edited,
                   const content::JsonDocument& record) {
  std::vector<content::ImageDocument> regions;
  for (const auto& each : sheet.regions) regions.push_back(*each.image);
  const content::DataStore::Entry* const source = store.Find(sheet.source);
  REQUIRE(source != nullptr);
  const auto bytes = Required(store.ReadAll(*source));
  CHECK(std::ranges::equal(
      Required(content::EncodeEtmFile(
          Required(content::EtmSheetOfImages(regions, sheet.source)))),
      std::as_bytes(std::span(bytes))));
  regions[region] = edited;
  const auto rebuilt = content::EtmSheetOfImages(regions, sheet.source);
  if (record.contains("refused")) {
    REQUIRE_FALSE(rebuilt.has_value());
    CHECK(rebuilt.error() == record.at("refused").get<std::string>());
    return;
  }
  INFO(ErrorOf(rebuilt));
  REQUIRE(rebuilt.has_value());
  const auto encoded = Required(content::EncodeEtmFile(*rebuilt));
  CHECK(Required(content::DecodeEtmFile(encoded)) == *rebuilt);
  const std::size_t first =
      (edited.provenance.offset - content::kEtmHeaderBytes) / 2;
  const auto words = content::PackedWords(edited.image);
  REQUIRE(first + words.size() <= rebuilt->words.size());
  CHECK(std::ranges::equal(
      std::span(rebuilt->words).subspan(first, words.size()), words));
}

// Both regions pass validation and read back unchanged through their files.
void CheckImageFiles(const content::ImageDocument& original,
                     const content::ImageDocument& edited) {
  const auto valid = content::ValidateImage(edited.image);
  INFO(ErrorOf(valid));
  CHECK(valid.has_value());
  for (const content::ImageDocument* document : {&edited, &original}) {
    const auto files =
        Required(VS::Extract::EncodeImageFiles(*document, "region"));
    CHECK(Required(content::DecodeImageFiles(
              "region", content::FileListReader(files))) == *document);
  }
}

// The set's actor draws the recorded cell from the edited pixels.
void CheckDrawsEdit(const content::DataStore& store, const SetPtr& set,
                    const TexturePtr& sheet, std::size_t region,
                    const content::ImageDocument& edited,
                    const content::JsonDocument& record) {
  auto edited_sheet = std::make_shared<content::ActorTextureDefinition>(*sheet);
  edited_sheet->regions[region].image =
      std::make_shared<const content::ImageDocument>(edited);
  const Drawn before = Draw(BoundActor(store, set, sheet, record), record);
  const Drawn after =
      Draw(BoundActor(store, set, edited_sheet, record), record);
  const auto& cell = record.at("cell");
  CHECK(after.rect.x == cell.at(0).get<std::size_t>());
  CHECK(after.rect.y == cell.at(1).get<std::size_t>());
  CHECK(after.rect.width == cell.at(2).get<std::size_t>());
  CHECK(after.rect.height == cell.at(3).get<std::size_t>());
  REQUIRE(after.pixels.has_value());
  CHECK(after.pixels == Pixels(edited.image, after.rect));
  CHECK(before.pixels != after.pixels);
}

void CheckRegionRecord(const content::DataStore& store,
                       const content::JsonDocument& record) {
  const auto id = record.at("image").get<std::string>();
  const auto set_id = record.at("set").get<std::string>();
  CAPTURE(id, record.at("record").get<std::string>());
  const SetPtr set =
      Required(content::LoadAnimationSetDefinition(store, set_id));
  const TexturePtr sheet = SheetOf(store, set_id);
  const auto found = std::ranges::find_if(
      sheet->regions,
      [&](const auto& region) { return region.image->id == id; });
  REQUIRE(found != sheet->regions.end());
  const auto region = static_cast<std::size_t>(found - sheet->regions.begin());
  const content::ImageDocument& original = *found->image;
  CHECK(IndicesSha256(original.image) ==
        record.at("from_sha256").get<std::string>());

  const content::ImageDocument edited = Edited(original, record.at("pixels"));
  CHECK(IndicesSha256(edited.image) ==
        record.at("to_sha256").get<std::string>());
  CheckImageFiles(original, edited);
  CheckRebuilds(store, *sheet, region, edited, record);
  CheckDrawsEdit(store, set, sheet, region, edited, record);
}

// The set's file as its author sees it.
content::JsonDocument SetJson(const content::DataStore& store,
                              const std::string& id) {
  const content::ConversionOutput* const output =
      store.Conversions() != nullptr ? store.Conversions()->Find(id) : nullptr;
  REQUIRE(output != nullptr);
  REQUIRE(output->files.size() == 1);
  return Required(content::ParseJsonText(
      VS::test_support::ReadModel(store.Root() / output->files.front()), id));
}

SetPtr ReadSet(const content::JsonDocument& json, const std::string& id) {
  auto set = std::make_shared<const content::AnimationSetDocument>(
      Required(content::AnimationSetOf(json, id)));
  const auto valid = content::ValidateAnimationSetDefinition(*set);
  INFO(ErrorOf(valid));
  CHECK(valid.has_value());
  return set;
}

void CheckBindingRecord(const content::DataStore& store,
                        const content::JsonDocument& record,
                        std::span<const std::uint8_t> events) {
  const auto id = record.at("set").get<std::string>();
  CAPTURE(id, record.at("record").get<std::string>());
  const content::JsonDocument json = SetJson(store, id);
  const SetPtr original = ReadSet(json, id);
  const content::JsonDocument edited_json = ColdReadEdited(json, record, false);
  const SetPtr edited = ReadSet(edited_json, id);
  CHECK(*edited != *original);
  CHECK(ColdReadEdited(edited_json, record, true) == json);

  // The binding is native data: the set's ESQ file stays the same bytes.
  const content::DataStore::Entry* const source = store.Find(original->source);
  REQUIRE(source != nullptr);
  const auto bytes = Required(store.ReadAll(*source));
  CHECK(std::ranges::equal(
      Required(content::EncodeEsqFile(
          Required(content::AnimationSetSourceFileOf(*edited)), events)),
      std::as_bytes(std::span(bytes))));

  const TexturePtr sheet = SheetOf(store, id);
  const Drawn before = Draw(BoundActor(store, original, sheet, record), record);
  const Drawn after = Draw(BoundActor(store, edited, sheet, record), record);
  REQUIRE(before.pixels.has_value());
  REQUIRE(after.pixels.has_value());
  CHECK(before.pixels != after.pixels);
}

}  // namespace

TEST_CASE("Each seeded ETM cold-read edit rebuilds and draws",
          "[content-models][etm][etm-cold-read][extract]") {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  content::DataStore::ScopedOverride restore;
  const content::DataStore* const store =
      &VS::test_support::ExtractedSharedStore(*models);
  const auto events = VS::test_support::ExtractedEventLengths(*models);
  const content::JsonDocument fixture =
      VS::test_support::JsonFixture("models/etm-cold-read-edits.json");
  const content::JsonDocument& records = fixture.at("records");
  // Five records from each family.
  CHECK(records.size() == 10);
  for (const content::JsonDocument& record : records) {
    if (record.at("family") == "region") {
      CheckRegionRecord(*store, record);
    } else {
      CheckBindingRecord(*store, record, events);
    }
  }
}
