#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/BackgroundLayout.hpp"
#include "Content/JsonText.hpp"
#include "Content/RoomGameplay.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/FarConversion.hpp"
#include "Extract/ImageConversion.hpp"
#include "Field/Background.hpp"
#include "Field/BackgroundLive.hpp"
#include "Field/Environment.hpp"
#include "Platform/Paths.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

// The seeded FAR cold read (#210, Docs/pipeline/FAR_COLD_READ.md): each
// sampled layout and cell takes the authoring edit its reading names. The
// edited layout reads and writes back, encodes to a FAR or is refused as the
// reading says, survives a converter rerun, and loads and draws through the
// room background exactly as its document says. Undoing the edit restores
// the converted file and the draw.
namespace {
namespace content = VS::Content;
namespace extract = VS::Extract;
namespace fx = VS::Field;
namespace fs = std::filesystem;
using Bytes = std::vector<std::byte>;
using Frames = std::vector<std::vector<fx::TexturedQuad>>;
using LayoutPtr = std::shared_ptr<const fx::OwnedBackgroundLayout>;
using VS::test_support::ColdReadEdited;
using VS::test_support::Required;
using VS::test_support::ScratchDataRoot;

// The picture wraps every 1024 units; scrolling it in eighths, at the top
// and 192 units down, puts every cell of the edited grids on screen.
constexpr std::int32_t kPictureWidth = 1024;
constexpr std::int32_t kScrollStep = 128;
constexpr std::array<std::int32_t, 2> kVerticalScrolls{0, 192};
constexpr std::size_t kBackgroundSources = 8;  // 4 FAR + 4 TIM
constexpr std::size_t kLayouts = 4;

Bytes ReadBytes(const fs::path& path) {
  return Required(extract::ReadFileBytes(path));
}

Bytes BytesOf(std::string_view text) {
  const auto bytes = std::as_bytes(std::span(text));
  return {bytes.begin(), bytes.end()};
}

// Converts the configured data's background sources, its files.tsv rows and
// disc files under BG/, afresh in `data`.
void ConvertBackgroundSources(const fs::path& configured,
                              const ScratchDataRoot& data) {
  std::istringstream rows(
      VS::test_support::ReadTestFile(configured / "files.tsv"));
  std::string table;
  std::string row;
  REQUIRE(static_cast<bool>(std::getline(rows, row)));
  table += row + "\n";
  std::size_t sources = 0;
  while (std::getline(rows, row)) {
    const std::string path = row.substr(row.rfind('\t') + 1);
    if (!path.starts_with("BG/")) continue;
    table += row + "\n";
    const fs::path target = data.Root() / "disc" / VS::Platform::Utf8Path(path);
    fs::create_directories(target.parent_path());
    fs::copy_file(configured / "disc" / VS::Platform::Utf8Path(path), target);
    ++sources;
  }
  REQUIRE(sources == kBackgroundSources);
  data.Write("files.tsv", table);
  static_cast<void>(Required(extract::ConvertDiscImages(data.Root(), false)));
  CHECK(
      Required(extract::ConvertDiscBackgrounds(data.Root(), false)).converted ==
      kLayouts);
}

// Records the background quads a level camera draws.
class DrawRecorder final : public fx::BackgroundHost {
 public:
  [[nodiscard]] std::optional<fx::RoomEnvironment> Environment() override {
    return std::nullopt;
  }
  void StoreWeatherArea(const fx::WeatherArea& /*area*/) override {}
  [[nodiscard]] std::optional<fx::CollisionMapExtent> CollisionMapSize()
      override {
    return std::nullopt;
  }
  void StoreSkyDomeColors(const fx::SkyDomeColors& /*colors*/) override {}
  [[nodiscard]] fx::ViewCamera FrameCamera() override { return {}; }
  [[nodiscard]] fx::RoomTint ActiveRoomTint() override { return {}; }
  void AddFlatTexturedQuad(const fx::TexturedQuad& /*quad*/) override {}
  void AddShadedTexturedQuad(const fx::TexturedQuad& quad) override {
    quads.push_back(quad);
  }
  void AddFill(const fx::FillRect& /*fill*/) override {}
  void DrawSkyDome(const fx::CameraVector& /*position*/,
                   const fx::CameraVector& /*angles*/,
                   bool /*scale_compensated*/) override {}
  [[nodiscard]] fx::CameraVector ReferenceRotation() override { return {}; }
  [[nodiscard]] std::expected<LayoutPtr, std::string> LoadBackgroundLayout(
      const content::RoomTiledBackground& /*background*/) override {
    return std::unexpected("the recorder only draws");
  }
  [[nodiscard]] std::optional<content::RoomTiledBackground> TiledBackground()
      override {
    return std::nullopt;
  }
  [[nodiscard]] bool ReserveTexturePages(std::uint8_t& /*first_page*/,
                                         int /*page_count*/,
                                         int /*owner*/) override {
    return false;
  }
  void RetireTexturePages(int /*first_page*/, int /*page_count*/,
                          int /*owner*/) override {}
  void UploadBackgroundPixels(std::span<const std::uint16_t> /*words*/,
                              const fx::TextureRect& /*rect*/) override {}
  void UploadBackgroundPalette(std::span<const std::uint16_t> /*words*/,
                               int /*row*/) override {}

  std::vector<fx::TexturedQuad> quads;
};

// The layout `id` names, loaded the way a room's tiled background is.
LayoutPtr LoadedLayout(const std::string& id) {
  fx::LiveBackgroundHost host;
  auto layout = Required(host.LoadBackgroundLayout({.id = id}));
  REQUIRE(layout != nullptr);
  return layout;
}

// The quads drawn at each scroll, in kVerticalScrolls x eighths order.
Frames Draw(const fx::OwnedBackgroundLayout& loaded) {
  const fx::BackgroundLayout layout{.width = loaded.width,
                                    .height = loaded.height,
                                    .tiles = loaded.tiles,
                                    .cell_size_units = loaded.cell_size_units};
  Frames frames;
  for (const std::int32_t vertical : kVerticalScrolls) {
    for (std::int32_t horizontal = 0; horizontal < kPictureWidth;
         horizontal += kScrollStep) {
      DrawRecorder host;
      fx::DrawRoomBackgroundTiles(host, layout, horizontal, vertical, 0);
      frames.push_back(std::move(host.quads));
    }
  }
  return frames;
}

bool Disabled(const content::BackgroundCell& cell) {
  return cell.left == cell.right && cell.top == cell.bottom;
}

std::array<fx::ScreenPoint, fx::kQuadCorners> Square(std::int32_t x,
                                                     std::int32_t y,
                                                     std::int32_t size) {
  const auto at = [](std::int32_t px, std::int32_t py) {
    return fx::ScreenPoint{.x = static_cast<std::int16_t>(px),
                           .y = static_cast<std::int16_t>(py)};
  };
  return {at(x, y), at(x + size, y), at(x, y + size), at(x + size, y + size)};
}

std::array<fx::TexelPoint, fx::kQuadCorners> Texels(
    const content::BackgroundCell& cell) {
  const auto at = [](std::int32_t u, std::int32_t v) {
    return fx::TexelPoint{.u = static_cast<std::uint8_t>(u),
                          .v = static_cast<std::uint8_t>(v)};
  };
  return {at(cell.left, cell.top), at(cell.right, cell.top),
          at(cell.left, cell.bottom), at(cell.right, cell.bottom)};
}

std::array<fx::PrimitiveColor, fx::kQuadCorners> Colors(
    const content::BackgroundCell& cell) {
  std::array<fx::PrimitiveColor, fx::kQuadCorners> colors{};
  std::ranges::transform(cell.colors, colors.begin(), [](const auto& color) {
    return fx::PrimitiveColor{.red = static_cast<std::uint8_t>(color.red),
                              .green = static_cast<std::uint8_t>(color.green),
                              .blue = static_cast<std::uint8_t>(color.blue)};
  });
  return colors;
}

// The grid index of the cell a quad drawn at the given scroll shows, from
// the quad's place around the wrap.
std::size_t CellIndex(const content::BackgroundLayoutDocument& document,
                      const fx::TexturedQuad& quad, std::int32_t horizontal,
                      std::int32_t vertical) {
  const auto size = static_cast<std::int32_t>(document.cell_size_units);
  const auto columns = static_cast<std::int32_t>(document.columns);
  const std::int32_t column =
      (((quad.corners[0].x + (kPictureWidth / 2) - horizontal) %
        kPictureWidth) +
       kPictureWidth) %
      kPictureWidth;
  const std::int32_t row = quad.corners[0].y + vertical;
  REQUIRE(column % size == 0);
  REQUIRE(row % size == 0);
  const std::int32_t index =
      ((row / size) * columns) + ((column / size) % columns);
  REQUIRE(index >= 0);
  return static_cast<std::size_t>(index);
}

// A drawn quad is its document cell: a square of the layout's cell size
// sampling the cell's endpoints under its corner colours. Returns the cell.
std::size_t CheckQuad(const content::BackgroundLayoutDocument& document,
                      const fx::TexturedQuad& quad, std::int32_t horizontal,
                      std::int32_t vertical) {
  const std::size_t index = CellIndex(document, quad, horizontal, vertical);
  REQUIRE(index < document.cells.size());
  CAPTURE(index, horizontal, vertical);
  const content::BackgroundCell& cell = document.cells[index];
  CHECK(quad.corners ==
        Square(quad.corners[0].x, quad.corners[0].y,
               static_cast<std::int32_t>(document.cell_size_units)));
  CHECK(quad.texels == Texels(cell));
  CHECK(quad.colors == Colors(cell));
  return index;
}

// Each drawn quad is the document's cell at its grid place. Every enabled
// cell shows at some scroll; a disabled one never does.
void CheckDrawsDocument(const content::BackgroundLayoutDocument& document,
                        const Frames& frames) {
  std::vector<bool> drawn(document.cells.size(), false);
  auto frame = frames.begin();
  for (const std::int32_t vertical : kVerticalScrolls) {
    for (std::int32_t horizontal = 0; horizontal < kPictureWidth;
         horizontal += kScrollStep, ++frame) {
      REQUIRE(frame != frames.end());
      for (const fx::TexturedQuad& quad : *frame) {
        drawn[CheckQuad(document, quad, horizontal, vertical)] = true;
      }
    }
  }
  for (std::size_t i = 0; i < drawn.size(); ++i) {
    CAPTURE(i);
    CHECK(drawn[i] == !Disabled(document.cells[i]));
  }
}

// The edited layout encodes to an original FAR as the reading says: refused
// for a native-only cell size, the disc FAR itself when only the image
// binding moved, otherwise a different FAR that decodes back to the edit.
void CheckFar(const content::BackgroundLayoutDocument& edited, const Bytes& far,
              std::string_view expected) {
  const auto encoded = content::EncodeFar(edited);
  if (expected == "refused") {
    CHECK_FALSE(encoded.has_value());
    return;
  }
  if (!encoded) {
    FAIL(encoded.error());
    return;
  }
  if (expected == "unchanged") {
    CHECK(*encoded == far);
    return;
  }
  REQUIRE(expected == "encodes");
  CHECK(*encoded != far);
  CHECK(Required(content::DecodeFar(*encoded, edited)) == edited);
}

// A sampled layout as the cold read found it: the extracted file, its disc
// FAR, and how it loads and draws.
struct Unedited {
  Bytes original;
  content::BackgroundLayoutDocument document;
  Bytes far;
  LayoutPtr loaded;
  Frames frames;
};

// The fresh conversion reads as the extracted file the cold read sampled
// (whose display_name the label pass moved first), which then stands in the
// scratch data for editing.
Unedited Sampled(const fs::path& configured, const ScratchDataRoot& data,
                 const std::string& id, const std::string& file) {
  const std::string authored =
      VS::test_support::ReadTestFile(configured / VS::Platform::Utf8Path(file));
  Unedited unedited;
  unedited.original = BytesOf(authored);
  unedited.document =
      Required(content::ReadBackgroundLayout(unedited.original, file));
  CHECK(Required(content::ReadBackgroundLayout(
            ReadBytes(data.Root() / VS::Platform::Utf8Path(file)), file)) ==
        unedited.document);
  data.Write(file, authored);
  unedited.far = ReadBytes(configured / "disc" /
                           VS::Platform::Utf8Path(unedited.document.source));
  CHECK(Required(content::EncodeFar(unedited.document)) == unedited.far);
  unedited.loaded = LoadedLayout(id);
  unedited.frames = Draw(*unedited.loaded);
  CheckDrawsDocument(unedited.document, unedited.frames);
  return unedited;
}

// Writes the record's edit, which reads as a different layout, writes back,
// encodes to a FAR as the reading says and survives a converter rerun.
std::pair<content::JsonDocument, content::BackgroundLayoutDocument> Edit(
    const ScratchDataRoot& data, const content::JsonDocument& record,
    const std::string& file, const Unedited& unedited) {
  const auto json = Required(content::ParseJsonText(unedited.original, file));
  auto edited_json = ColdReadEdited(json, record, false);
  const std::string text = content::FormatJsonText(edited_json) + "\n";
  data.Write(file, text);
  auto edited = Required(content::ReadBackgroundLayout(BytesOf(text), file));
  CHECK(edited != unedited.document);
  const std::string written = Required(content::WriteBackgroundLayout(edited));
  CHECK(Required(content::ReadBackgroundLayout(BytesOf(written), file)) ==
        edited);
  CheckFar(edited, unedited.far, record.at("far").get<std::string>());
  CHECK(
      Required(extract::ConvertDiscBackgrounds(data.Root(), false)).unchanged ==
      kLayouts);
  CHECK(ReadBytes(data.Root() / VS::Platform::Utf8Path(file)) == BytesOf(text));
  return {std::move(edited_json), std::move(edited)};
}

// The edited layout loads and draws as its document says. Rebinding the
// image keeps the cells and swaps the picture; any other edit keeps the
// picture and changes the drawn cells.
void CheckEditedDraw(const std::string& id,
                     const content::BackgroundLayoutDocument& edited,
                     const Unedited& unedited) {
  const LayoutPtr after = LoadedLayout(id);
  CHECK(after->image_id == edited.image_id);
  const Frames frames = Draw(*after);
  CheckDrawsDocument(edited, frames);
  if (edited.image_id != unedited.document.image_id) {
    CHECK(frames == unedited.frames);
    CHECK(after->image.pixel_words != unedited.loaded->image.pixel_words);
  } else {
    CHECK(frames != unedited.frames);
    CHECK(after->image.pixel_words == unedited.loaded->image.pixel_words);
  }
}
}  // namespace

TEST_CASE("Seeded FAR cold-read edits load and draw as their documents say",
          "[far-layout][extract]") {
  const fs::path configured = fs::current_path() / "Native" / "data";
  if (!fs::exists(configured / "disc" / "BG")) {
    SKIP("configured disc data absent");
  }
  const auto fixture =
      VS::test_support::JsonFixture("backgrounds/far-cold-read-edits.json");
  const ScratchDataRoot data("far-cold-read");
  ConvertBackgroundSources(configured, data);
  data.Open();
  for (const content::JsonDocument& record : fixture.at("records")) {
    const auto id = record.at("layout").get<std::string>();
    const auto file = record.at("file").get<std::string>();
    const auto pointer = record.at("record").get<std::string>();
    CAPTURE(id, pointer);
    const Unedited unedited = Sampled(configured, data, id, file);
    const auto [edited_json, edited] = Edit(data, record, file, unedited);
    CheckEditedDraw(id, edited, unedited);
    // Undoing the edit restores the extracted bytes and the original draw.
    const std::string undone =
        content::FormatJsonText(ColdReadEdited(edited_json, record, true)) +
        "\n";
    CHECK(BytesOf(undone) == unedited.original);
    data.Write(file, undone);
    CHECK(Draw(*LoadedLayout(id)) == unedited.frames);
  }
}
