#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include "Content/NativeImage.hpp"
#include "Legacy/Render/LibGpu.hpp"
#include "Render/ComparisonList.hpp"
#include "Render/DisplayControl.hpp"
#include "Render/DrawList.hpp"
#include "Render/DrawPolygon.hpp"
#include "Render/FrameWarp.hpp"
#include "Render/FrameWarpLive.hpp"
#include "Render/PageSpace.hpp"
#include "Render/PolygonPackets.hpp"
#include "Render/TextureInstance.hpp"
#include "Render/UiPackets.hpp"

namespace {
using VS::u16;
using VS::u32;
using VS::Render::DrawCorner;
using VS::Render::DrawPolygon;
using VS::Render::GamePages;
using VS::Render::PageSpace;
using VS::Render::comparison::DrawTarget;
using VS::Render::comparison::FrameDrawList;
using VS::Render::comparison::GameFrameDrawList;

struct CornerSpec {
  std::int16_t x, y;
  std::uint8_t red, green, blue, u, v;
};

constexpr std::array<CornerSpec, 4> kCorners{{
    {12, 8, 0x40, 0x80, 0xC0, 0, 0},
    {70, 14, 0xFF, 0x20, 0x10, 31, 2},
    {16, 60, 0x10, 0xFF, 0x80, 1, 14},
    {66, 58, 0x80, 0x80, 0x80, 30, 15},
}};

constexpr u16 kClut = static_cast<u16>(VS::Legacy::getClut(768, 0));
constexpr u16 kPage = static_cast<u16>(VS::Legacy::getTPage(0, 2, 640, 256));

u32 Rgb(const CornerSpec& c) {
  return c.red | (static_cast<u32>(c.green) << 8) |
         (static_cast<u32>(c.blue) << 16);
}

u32 Xy(const CornerSpec& c, std::int16_t dx, std::int16_t dy) {
  return static_cast<u16>(c.x + dx) |
         (static_cast<u32>(static_cast<u16>(c.y + dy)) << 16);
}

// The GP0 polygon packet for `command` (0x20-0x3F) over kCorners, moved by
// (dx, dy).
std::vector<u32> Packet(u32 command, std::int16_t dx = 0, std::int16_t dy = 0) {
  const bool gouraud = (command & 0x10) != 0;
  const bool textured = (command & 0x04) != 0;
  const std::size_t n = (command & 0x08) != 0 ? 4 : 3;
  std::vector<u32> words{(command << 24) | Rgb(kCorners[0])};
  for (std::size_t k = 0; k < n; ++k) {
    if (gouraud && k > 0) {
      words.push_back(Rgb(kCorners[k]));
    }
    words.push_back(Xy(kCorners[k], dx, dy));
    if (textured) {
      u32 uv = kCorners[k].u | (static_cast<u32>(kCorners[k].v) << 8);
      uv |= k == 0 ? static_cast<u32>(kClut) << 16 : 0;
      uv |= k == 1 ? static_cast<u32>(kPage) << 16 : 0;
      words.push_back(uv);
    }
  }
  return words;
}

// The same polygon as a typed draw, built from the specification rather than
// from the packet.
DrawPolygon Typed(u32 command, std::int16_t dx = 0, std::int16_t dy = 0) {
  DrawPolygon polygon;
  polygon.material.gouraud = (command & 0x10) != 0;
  polygon.material.textured = (command & 0x04) != 0;
  polygon.material.semi_transparent = (command & 0x02) != 0;
  polygon.material.raw_texture = (command & 0x01) != 0;
  polygon.material.page.word = kPage;
  polygon.material.palette.word = kClut;
  polygon.corner_count = (command & 0x08) != 0 ? 4 : 3;
  for (std::size_t k = 0; k < kCorners.size(); ++k) {
    const CornerSpec& c = kCorners[k];
    polygon.corners[k] = DrawCorner{static_cast<std::int16_t>(c.x + dx),
                                    static_cast<std::int16_t>(c.y + dy),
                                    c.red,
                                    c.green,
                                    c.blue,
                                    c.u,
                                    c.v};
  }
  return polygon;
}

// A shaded background (so semi-transparency is visible) and a 4-bit texture
// with a palette.
void Prepare(PageSpace& pages, bool offset) {
  pages.Fill({0, 0, 160, 120}, 0x30, 0x60, 0x90);
  const std::array<u16, 4> palette{0, 0x03E0, 0x7C00, 0x801F};
  pages.Upload({768, 0, 4, 1}, palette.data());
  std::array<u16, std::size_t{8} * 16> texels{};
  for (std::size_t i = 0; i < texels.size(); ++i) {
    texels[i] = static_cast<u16>(0x1230 + (i % 3));
  }
  pages.Upload({640, 256, 8, 16}, texels.data());
  if (offset) {
    pages.SetDrawOffset(5, 3);
  }
}

// Every packet queued, tag word included, in queueing order. The chain head
// stays at kLink so each tag's link is known.
class CapturedPackets final : public VS::Render::PacketQueue {
 public:
  static constexpr u32 kLink = 0xABCDEF;

  [[nodiscard]] u32 ChainLink() const override { return kLink; }
  bool Emit(std::span<const u32> packet) override {
    packets.emplace_back(packet.begin(), packet.end());
    return true;
  }

  std::vector<std::vector<u32>> packets;
};

// Moves every point by a fixed offset.
class ShiftWarp final : public VS::Render::ScreenPointWarp {
 public:
  static constexpr std::int16_t kDx = 7;
  static constexpr std::int16_t kDy = -3;

  [[nodiscard]] VS::Render::ScreenVertex Warp(
      VS::Render::ScreenVertex point) const override {
    return {.x = static_cast<std::int16_t>(point.x + kDx),
            .y = static_cast<std::int16_t>(point.y + kDy)};
  }
};

// A frame holding a single packet's payload.
class OnePacket final : public VS::Render::PrimitivePacketCursor {
 public:
  explicit OnePacket(std::vector<u32> payload) : words(std::move(payload)) {}

  [[nodiscard]] bool Advance() override { return !std::exchange(seen_, true); }
  [[nodiscard]] std::size_t WordCount() const override { return words.size(); }
  [[nodiscard]] u32 Word(std::size_t index) const override {
    return words.at(index);
  }
  void SetWord(std::size_t index, u32 value) override {
    words.at(index) = value;
  }

  std::vector<u32> words;

 private:
  bool seen_ = false;
};

// An untextured semi-transparent quad: it blends in whichever mode the last
// textured polygon made current.
constexpr std::array<u32, 5> SemiFollower() {
  return {0x2A604020u, 0x00140008u, 0x00140050u, 0x00460008u, 0x00460050u};
}

bool SamePixels(const PageSpace& a, const PageSpace& b) {
  return std::ranges::equal(a.Pixels(), b.Pixels());
}

// ---- frame draw list

// One scene addition: a polygon packet or, when typed, the same polygon as a
// draw-list item. kDrawArea adds a packet that narrows the draw area instead.
struct SceneOp {
  std::size_t slot;
  u32 command;
  std::int16_t dx, dy;
};
constexpr u32 kDrawArea = 0;

// Overlapping polygons, some semi-transparent (so order changes pixels), in
// a slot that receives several additions, a slot with one and an empty one.
constexpr std::array<SceneOp, 7> kSceneOps{{
    {3, 0x3C, 0, 0},
    {0, 0x30, 10, 5},
    {3, 0x2E, 6, 4},
    {1, 0x38, 3, 8},
    {2, kDrawArea, 0, 0},
    {3, 0x34, 12, 2},
    {0, 0x3A, 4, 4},
}};

// The packets for `op`, area limits included.
std::vector<u32> OpPacket(const SceneOp& op) {
  if (op.command == kDrawArea) {
    return {0xE3000000u | (4u << 10) | 6u, 0xE4000000u | (50u << 10) | 60u};
  }
  return Packet(op.command, op.dx, op.dy);
}

// A reverse ordering table of `entries` with packets, walked from its last
// entry like the gameplay frame's.
class SceneTable {
 public:
  explicit SceneTable(std::size_t entries) : table_(entries) {
    VS::Legacy::ClearOTagR(table_.data(), static_cast<int>(entries));
    packets_.reserve(kSceneOps.size() + 1);
  }
  std::span<u32> Entries(std::size_t first) {
    return std::span(table_).subspan(first);
  }
  const void* AddPacket(std::size_t entry, std::vector<u32> words) {
    words.insert(words.begin(), 0);
    std::vector<u32>& packet = packets_.emplace_back(std::move(words));
    VS::Legacy::setlen(packet.data(), packet.size() - 1);
    VS::Legacy::addPrim(&table_[entry], packet.data());
    return packet.data();
  }
  void Clear() {
    VS::Legacy::ClearOTagR(table_.data(), static_cast<int>(table_.size()));
  }
  int Walk(std::size_t from_entry) {
    return VS::Legacy::GpuWalkList(&table_[from_entry]);
  }
  int Walk() { return Walk(table_.size() - 1); }

 private:
  std::vector<u32> table_;
  std::vector<std::vector<u32>> packets_;
};

// Leaves the game's list closed whatever a test does.
struct DrawListGuard {
  DrawListGuard() = default;
  DrawListGuard(const DrawListGuard&) = delete;
  DrawListGuard& operator=(const DrawListGuard&) = delete;
  ~DrawListGuard() { static_cast<void>(GameFrameDrawList().Abandon()); }
};

void ResetGamePages() {
  PageSpace& pages = GamePages();
  pages.SetDrawArea(0, 0, PageSpace::kWidth - 1, PageSpace::kHeight - 1);
  pages.SetDrawOffset(0, 0);
  pages.SetTextureWindow(0);
  pages.SetTexturePage(0);
  pages.SetDither(false);
  pages.SetMask(false, false);
  Prepare(pages, false);
}

std::vector<u16> GamePixels() {
  const std::span<const u16> pixels = GamePages().Pixels();
  return {pixels.begin(), pixels.end()};
}

// The index of the first game page pixel that differs from `expected`, or
// its size when none does: a failed check reports one position rather than
// printing both page images.
std::size_t FirstChangedPixel(const std::vector<u16>& expected) {
  const std::span<const u16> pixels = GamePages().Pixels();
  if (pixels.size() != expected.size()) return 0;
  return static_cast<std::size_t>(std::ranges::mismatch(pixels, expected).in1 -
                                  pixels.begin());
}

// The pixels the ops draw as packets alone.
std::vector<u16> PacketScene(std::size_t first_entry) {
  SceneTable scene(first_entry + 4);
  for (const SceneOp& op : kSceneOps) {
    static_cast<void>(scene.AddPacket(first_entry + op.slot, OpPacket(op)));
  }
  ResetGamePages();
  static_cast<void>(scene.Walk());
  return GamePixels();
}
}  // namespace

TEST_CASE("Typed polygons rasterize exactly like their GP0 packets",
          "[render][gpu][typed-draw]") {
  const u32 command = GENERATE(range(0x20u, 0x40u));
  const bool offset = GENERATE(false, true);
  CAPTURE(command, offset);
  PageSpace packet;
  PageSpace typed;
  Prepare(packet, offset);
  Prepare(typed, offset);
  const std::vector<u32> words = Packet(command);
  CHECK(packet.Execute(words) == words.size());
  CHECK(typed.Draw(Typed(command)));
  CHECK(SamePixels(packet, typed));
  CHECK(packet.Execute(SemiFollower()) == SemiFollower().size());
  CHECK(typed.Execute(SemiFollower()) == SemiFollower().size());
  CHECK(SamePixels(packet, typed));
}

TEST_CASE("Typed polygons queue the GP0 packets they rasterize like",
          "[render][gpu][typed-draw][polygon-packets]") {
  const u32 command = GENERATE(range(0x20u, 0x40u));
  CAPTURE(command);
  CapturedPackets queue;
  REQUIRE(VS::Render::QueuePolygon(queue, Typed(command), std::nullopt));
  REQUIRE(VS::Render::QueuePolygon(
      queue, Typed(command),
      VS::Render::DrawModeSetting{.page = {.word = kPage}, .dither = true}));
  std::vector<u32> plain{VS::Render::PackTagWord(
      static_cast<u32>(Packet(command).size()), CapturedPackets::kLink)};
  std::ranges::copy(Packet(command), std::back_inserter(plain));
  std::vector<u32> moded{
      VS::Render::PackTagWord(static_cast<u32>(Packet(command).size() + 1),
                              CapturedPackets::kLink),
      0xE1000200u | (kPage & 0x1FFu)};
  std::ranges::copy(Packet(command), std::back_inserter(moded));
  REQUIRE(queue.packets.size() == 2);
  CHECK(queue.packets[0] == plain);
  CHECK(queue.packets[1] == moded);

  DrawPolygon invalid = Typed(command);
  invalid.corner_count = 2;
  CHECK_FALSE(VS::Render::QueuePolygon(queue, invalid, std::nullopt));
  CHECK(queue.packets.size() == 2);
}

TEST_CASE("A frame warp moves typed corners as it moves packet positions",
          "[render][gpu][typed-draw][frame-warp]") {
  const u32 command = GENERATE(range(0x20u, 0x40u));
  CAPTURE(command);
  const ShiftWarp warp;
  OnePacket packet({0xE1000000u | kPage, 0xE2000000u});
  std::ranges::copy(Packet(command), std::back_inserter(packet.words));
  REQUIRE(packet.Advance());
  VS::Render::WarpPacketPolygon(warp, packet);
  std::vector<u32> expected{0xE1000000u | kPage, 0xE2000000u};
  std::ranges::copy(Packet(command, ShiftWarp::kDx, ShiftWarp::kDy),
                    std::back_inserter(expected));
  CHECK(packet.words == expected);

  DrawPolygon typed = Typed(command);
  VS::Render::WarpPolygon(warp, typed);
  DrawPolygon moved = Typed(command, ShiftWarp::kDx, ShiftWarp::kDy);
  // A triangle's unused fourth corner is left alone.
  if (moved.corner_count == VS::Render::kDrawTriangleCorners) {
    moved.corners[3] = Typed(command).corners[3];
  }
  CHECK(typed == moved);
}

TEST_CASE("A frame warp leaves other draw commands untouched",
          "[render][gpu][frame-warp]") {
  const ShiftWarp warp;
  const std::vector<u32> line{0x40010203u, 0x00100010u, 0x00200020u};
  OnePacket packet(line);
  REQUIRE(packet.Advance());
  VS::Render::WarpPacketPolygon(warp, packet);
  CHECK(packet.words == line);
}

TEST_CASE("A typed draw into a target writes only inside it",
          "[render][gpu][typed-draw][bounds]") {
  PageSpace pages;
  Prepare(pages, false);
  pages.SetDrawArea(0, 0, 50, 40);
  const DrawPolygon polygon = Typed(0x28);
  CHECK(pages.Draw(polygon, PageSpace::Rect{30, 20, 40, 30}));
  bool outside_untouched = true;
  bool inside_drawn = true;
  for (int y = 0; y < 70; ++y) {
    for (int x = 0; x < 80; ++x) {
      const bool inside = x >= 30 && x <= 50 && y >= 20 && y <= 40;
      const bool background = pages.At(x, y) == pages.At(0, 0);
      outside_untouched = outside_untouched && (inside || background);
      inside_drawn = inside_drawn && (!inside || !background);
    }
  }
  CHECK(outside_untouched);
  CHECK(inside_drawn);
  // The draw area is restored afterwards.
  CHECK(pages.Draw(polygon));
  CHECK(pages.At(20, 15) != pages.At(0, 0));
  CHECK(pages.At(60, 30) == pages.At(0, 0));
}

TEST_CASE("A typed draw outside its target still selects its texture page",
          "[render][gpu][typed-draw][bounds]") {
  PageSpace typed;
  PageSpace packet;
  Prepare(typed, false);
  Prepare(packet, false);
  CHECK(typed.Draw(Typed(0x3C), PageSpace::Rect{200, 200, 0, 0}));
  packet.SetTexturePage(kPage);
  CHECK(SamePixels(packet, typed));
  CHECK(typed.Execute(SemiFollower()) == SemiFollower().size());
  CHECK(packet.Execute(SemiFollower()) == SemiFollower().size());
  CHECK(SamePixels(packet, typed));
}

TEST_CASE("A typed polygon with an invalid corner count is refused",
          "[render][gpu][typed-draw]") {
  const std::uint8_t corners =
      GENERATE(std::uint8_t{0}, std::uint8_t{2}, std::uint8_t{5});
  CAPTURE(corners);
  PageSpace typed;
  PageSpace untouched;
  Prepare(typed, false);
  Prepare(untouched, false);
  DrawPolygon polygon = Typed(0x3C);
  polygon.corner_count = corners;
  CHECK_FALSE(typed.Draw(polygon));
  CHECK(typed.Execute(SemiFollower()) == SemiFollower().size());
  CHECK(untouched.Execute(SemiFollower()) == SemiFollower().size());
  CHECK(SamePixels(untouched, typed));
}

TEST_CASE("Draw-list items draw where their packets would",
          "[render][gpu][typed-draw][draw-list]") {
  // Bit k makes op k a typed item; the draw-area op stays a packet.
  const unsigned typed_ops = GENERATE(range(0u, 1u << kSceneOps.size()));
  // From entry 0 the table's slot 0 ends the list; from 1 it links on.
  const std::size_t first_entry = GENERATE(std::size_t{0}, std::size_t{1});
  CAPTURE(typed_ops, first_entry);
  const std::vector<u16> expected = PacketScene(first_entry);
  const DrawListGuard guard;
  FrameDrawList& list = GameFrameDrawList();
  SceneTable scene(first_entry + 4);
  REQUIRE(list.Open(scene.Entries(first_entry),
                    DrawTarget{.surface = &GamePages()}));
  for (std::size_t k = 0; k < kSceneOps.size(); ++k) {
    const SceneOp& op = kSceneOps[k];
    if (((typed_ops >> k) & 1u) == 0 || op.command == kDrawArea) {
      static_cast<void>(scene.AddPacket(first_entry + op.slot, OpPacket(op)));
    } else {
      CHECK(list.Submit(Typed(op.command, op.dx, op.dy), op.slot).has_value());
    }
  }
  ResetGamePages();
  static_cast<void>(scene.Walk());
  CHECK(FirstChangedPixel(expected) == expected.size());
  // A second walk of the same frame draws the items again.
  ResetGamePages();
  static_cast<void>(scene.Walk());
  CHECK(FirstChangedPixel(expected) == expected.size());
  CHECK(list.Close() == 0);
}

TEST_CASE("Clearing a scene table discards its draw-list items",
          "[render][gpu][typed-draw][draw-list]") {
  const DrawListGuard guard;
  FrameDrawList& list = GameFrameDrawList();
  SceneTable scene(4);
  REQUIRE(list.Open(scene.Entries(0), DrawTarget{.surface = &GamePages()}));
  CHECK(list.Submit(Typed(0x3C), 2).has_value());
  CHECK(list.Submit(Typed(0x30, 10, 5), 0).has_value());
  scene.Clear();
  CHECK(list.LiveCount() == 0);
  ResetGamePages();
  const std::vector<u16> before = GamePixels();
  CHECK(scene.Walk() == 4);
  CHECK(FirstChangedPixel(before) == before.size());
  CHECK(list.Close() == 0);
}

TEST_CASE("A walk that skips an item's slot entry does not draw it",
          "[render][gpu][typed-draw][draw-list]") {
  const DrawListGuard guard;
  FrameDrawList& list = GameFrameDrawList();
  SceneTable scene(4);
  REQUIRE(list.Open(scene.Entries(0), DrawTarget{.surface = &GamePages()}));
  static_cast<void>(scene.AddPacket(3, Packet(0x38, 3, 8)));
  CHECK(list.Submit(Typed(0x3C), 3).has_value());
  const void* later = scene.AddPacket(3, Packet(0x30, 10, 5));
  CHECK(list.Submit(Typed(0x34, 12, 2), 1).has_value());
  ResetGamePages();
  // Starting at the later packet follows the link to the earlier one, the
  // slot 3 item's anchor, without passing slot 3's entry; the slot 1 item is
  // reached through its entry. Packets: later, earlier and entries 2-0.
  CHECK(VS::Legacy::GpuWalkList(later) == 5);
  CHECK(list.Close() == 1);
  CHECK_FALSE(list.IsOpen());
}

TEST_CASE("The frame draw list refuses submissions it cannot place",
          "[render][gpu][typed-draw][draw-list][bounds]") {
  const DrawListGuard guard;
  FrameDrawList& list = GameFrameDrawList();
  static_cast<void>(list.Abandon());
  SceneTable scene(4);
  CHECK_FALSE(list.Submit(Typed(0x3C), 0).has_value());
  CHECK_FALSE(list.Open(scene.Entries(4), DrawTarget{.surface = &GamePages()}));
  CHECK_FALSE(list.Open(scene.Entries(0), DrawTarget{}));
  CHECK_FALSE(list.IsOpen());
  REQUIRE(list.Open(scene.Entries(0), DrawTarget{.surface = &GamePages()}));
  CHECK_FALSE(list.Submit(Typed(0x3C), 4).has_value());
  DrawPolygon invalid = Typed(0x3C);
  invalid.corner_count = 2;
  CHECK_FALSE(list.Submit(invalid, 0).has_value());
  CHECK(list.RefusedCount() == 2);
  CHECK(list.ItemCount() == 0);
}

TEST_CASE("The frame draw list holds a bounded number of items",
          "[render][gpu][typed-draw][draw-list][bounds]") {
  const DrawListGuard guard;
  FrameDrawList& list = GameFrameDrawList();
  SceneTable scene(4);
  REQUIRE(list.Open(scene.Entries(0), DrawTarget{.surface = &GamePages()}));
  const DrawPolygon polygon = Typed(0x30);
  std::size_t accepted = 0;
  while (list.Submit(polygon, accepted % 4).has_value()) {
    ++accepted;
  }
  CHECK(accepted == FrameDrawList::kCapacity);
  CHECK(list.RefusedCount() == 1);
  // Reopening for the next frame discards the unclosed frame's items.
  REQUIRE(list.Open(scene.Entries(0), DrawTarget{.surface = &GamePages()}));
  CHECK(list.ItemCount() == 0);
  CHECK(list.RefusedCount() == 0);
  CHECK(list.Submit(polygon, 0).has_value());
  CHECK(list.Abandon() == 1);
  CHECK_FALSE(list.IsOpen());
}

namespace {
using VS::Content::ImageDepth;
using VS::Content::NativeImage;
using VS::Render::BlendMode;
using VS::Render::NativeTextureMaterial;
using VS::Render::TextureInstance;

std::shared_ptr<NativeImage> NativeDrawImage(ImageDepth depth) {
  constexpr std::array<u16, 5> kColors{0, 0x8000, 0x001F, 0x83E0, 0x7C00};
  constexpr std::array<u16, 5> kAlternate{0, 0x8000, 0x7C00, 0xFC00, 0x03E0};
  auto image = std::make_shared<NativeImage>();
  image->depth = depth;
  image->width = 32;
  image->height = 16;
  const std::size_t size = std::size_t{image->width} * image->height;
  if (depth == ImageDepth::kDirect16) {
    image->texels.resize(size);
    for (std::size_t i = 0; i < size; ++i) {
      image->texels[i] = kColors[i % kColors.size()];
    }
    return image;
  }
  const std::array<std::uint8_t, 5> indices =
      depth == ImageDepth::kIndexed8
          ? std::array<std::uint8_t, 5>{0, 1, 2, 128, 255}
          : std::array<std::uint8_t, 5>{0, 1, 2, 3, 4};
  image->palettes.resize(2,
                         std::vector<u16>(VS::Content::PaletteCapacity(depth)));
  for (std::size_t i = 0; i < indices.size(); ++i) {
    image->palettes[0][indices[i]] = kColors[i];
    image->palettes[1][indices[i]] = kAlternate[i];
  }
  image->indices.resize(size);
  for (std::size_t i = 0; i < size; ++i) {
    image->indices[i] = indices[i % indices.size()];
  }
  return image;
}

std::shared_ptr<TextureInstance> OwnedTexture(
    std::shared_ptr<const NativeImage> image) {
  auto instance = TextureInstance::Create(std::move(image));
  REQUIRE(instance.has_value());
  if (!instance) return nullptr;
  return std::make_shared<TextureInstance>(std::move(*instance));
}

u16 UploadReferenceTexture(PageSpace& pages, const NativeImage& image,
                           std::uint32_t palette, BlendMode blend) {
  const auto words = VS::Content::PackedWords(image);
  pages.Upload({640, 256,
                static_cast<int>(image.width /
                                 VS::Content::PixelsPerHalfword(image.depth)),
                static_cast<int>(image.height)},
               words.data());
  if (VS::Content::IsIndexed(image.depth)) {
    pages.Upload({768, 0, static_cast<int>(image.PaletteEntries()), 1},
                 image.palettes[palette].data());
  }
  const int depth = image.depth == ImageDepth::kIndexed4
                        ? 0
                        : (image.depth == ImageDepth::kIndexed8 ? 1 : 2);
  return static_cast<u16>(
      VS::Legacy::getTPage(depth, static_cast<int>(blend), 640, 256));
}

std::vector<u16> DrawAreaPixels(const PageSpace& pages) {
  std::vector<u16> pixels(std::size_t{160} * 120);
  pages.Download({0, 0, 160, 120}, pixels.data());
  return pixels;
}

PageSpace DrawTexturePair(const std::shared_ptr<TextureInstance>& first,
                          const std::shared_ptr<TextureInstance>& second) {
  PageSpace pages;
  pages.Fill({0, 0, 160, 120}, 0x30, 0x60, 0x90);
  auto polygon = Typed(0x2D);
  polygon.material.native_texture = NativeTextureMaterial{.texture = first};
  REQUIRE(pages.Draw(polygon));
  polygon = Typed(0x2D, 80);
  polygon.material.native_texture = NativeTextureMaterial{.texture = second};
  REQUIRE(pages.Draw(polygon));
  return pages;
}

std::vector<u16> SecondTexturePixels(const PageSpace& pages) {
  std::vector<u16> pixels(std::size_t{80} * 120);
  pages.Download({80, 0, 80, 120}, pixels.data());
  return pixels;
}
}  // namespace

TEST_CASE("Owned native textures match indexed and direct page-space drawing",
          "[render][typed-draw][native-texture-draw]") {
  const auto depth = GENERATE(ImageDepth::kIndexed4, ImageDepth::kIndexed8,
                              ImageDepth::kDirect16);
  const auto blend = GENERATE(BlendMode::kAverage, BlendMode::kAdd,
                              BlendMode::kSubtract, BlendMode::kAddQuarter);
  const auto command =
      GENERATE(0x24u, 0x25u, 0x26u, 0x27u, 0x2Cu, 0x2Du, 0x2Eu, 0x2Fu, 0x34u,
               0x35u, 0x36u, 0x37u, 0x3Cu, 0x3Du, 0x3Eu, 0x3Fu);
  const bool dither = GENERATE(false, true);
  CAPTURE(depth, blend, command, dither);
  const auto image = NativeDrawImage(depth);
  const std::uint32_t row = depth == ImageDepth::kIndexed8 ? 1 : 0;
  PageSpace reference;
  PageSpace native;
  for (auto* surface : {&reference, &native}) {
    surface->Fill({0, 0, 160, 120}, 0x30, 0x60, 0x90);
    surface->SetDrawOffset(5, 3);
    surface->SetDither(dither);
  }
  auto polygon = Typed(command);
  polygon.material.page.word =
      UploadReferenceTexture(reference, *image, row, blend);
  REQUIRE(reference.Draw(polygon));
  native.SetTexturePage(0x123);
  native.SetTextureWindow(0xFFFFF);
  polygon.material.native_texture = NativeTextureMaterial{
      .texture = OwnedTexture(image), .palette_row = row, .blend = blend};
  REQUIRE(native.Draw(polygon));
  CHECK(std::ranges::equal(DrawAreaPixels(native), DrawAreaPixels(reference)));
  CHECK(native.At(640, 256) == 0);
  CHECK(native.At(768, 0) == 0);
}

TEST_CASE("Owned native texture coordinates outside the image are transparent",
          "[render][typed-draw][native-texture-draw]") {
  PageSpace pages;
  pages.Fill({0, 0, 160, 120}, 0x30, 0x60, 0x90);
  const auto before = DrawAreaPixels(pages);
  auto polygon = Typed(0x2D);
  polygon.material.native_texture = NativeTextureMaterial{
      .texture = OwnedTexture(NativeDrawImage(ImageDepth::kIndexed4))};
  for (auto& corner : polygon.corners) {
    corner.u = 255;
    corner.v = 255;
  }
  REQUIRE(pages.Draw(polygon));
  CHECK(std::ranges::equal(DrawAreaPixels(pages), before));
}

TEST_CASE("Owned palette animation changes only its actor and survives restore",
          "[render][typed-draw][native-texture-draw][native-palette-state]") {
  const auto base = NativeDrawImage(ImageDepth::kIndexed8);
  const auto first = OwnedTexture(base);
  const auto second = OwnedTexture(base);
  const auto before = DrawTexturePair(first, second);
  auto palettes = base->palettes;
  std::swap(palettes[0], palettes[1]);
  REQUIRE(first->ReplacePalettes(palettes));
  const auto changed = DrawTexturePair(first, second);
  CHECK_FALSE(
      std::ranges::equal(DrawAreaPixels(changed), DrawAreaPixels(before)));
  CHECK(std::ranges::equal(SecondTexturePixels(changed),
                           SecondTexturePixels(before)));
  first->Restore();
  CHECK(std::ranges::equal(DrawAreaPixels(DrawTexturePair(first, second)),
                           DrawAreaPixels(changed)));
}

TEST_CASE("Drawing rechecks palette bindings after material submission",
          "[render][typed-draw][native-texture-draw][actor-texture-binding]") {
  const bool complete = GENERATE(false, true);
  const DrawListGuard guard;
  FrameDrawList& list = GameFrameDrawList();
  SceneTable scene(2);
  ResetGamePages();
  auto& pages = GamePages();
  const auto image = NativeDrawImage(ImageDepth::kIndexed4);
  const auto owner = OwnedTexture(image);
  auto polygon = Typed(0x2D);
  polygon.material.native_texture = NativeTextureMaterial{.texture = owner};
  pages.Fill({0, 0, 160, 120}, 0x30, 0x60, 0x90);
  const auto before = DrawAreaPixels(pages);
  REQUIRE(list.Open(scene.Entries(0), {.surface = &pages}));
  REQUIRE(list.Submit(polygon, 0).has_value());
  REQUIRE(owner->ResetPalettes(1));
  REQUIRE(owner->UpdatePalette(0, 0, std::span(image->palettes[0]).first(4)));
  if (complete) {
    REQUIRE(owner->UpdatePalette(0, 4,
                                 std::span(image->palettes[0]).subspan(4, 1)));
  }
  static_cast<void>(scene.Walk());
  CHECK(std::ranges::equal(DrawAreaPixels(pages), before) == !complete);
  CHECK(list.Close() == 0);
}

TEST_CASE("A typed frame retains native texture owners until it closes",
          "[render][typed-draw][native-texture-draw]") {
  const DrawListGuard guard;
  FrameDrawList& list = GameFrameDrawList();
  SceneTable scene(2);
  PageSpace reference;
  ResetGamePages();
  Prepare(reference, false);
  auto owner = OwnedTexture(NativeDrawImage(ImageDepth::kIndexed4));
  const std::weak_ptr<TextureInstance> retained = owner;
  auto polygon = Typed(0x2D);
  polygon.material.native_texture = NativeTextureMaterial{.texture = owner};
  REQUIRE(reference.Draw(polygon));
  REQUIRE(list.Open(scene.Entries(0), {.surface = &GamePages()}));
  REQUIRE(list.Submit(polygon, 0).has_value());
  polygon.material.native_texture.reset();
  owner.reset();
  CHECK_FALSE(retained.expired());
  static_cast<void>(scene.Walk());
  CHECK(std::ranges::equal(DrawAreaPixels(GamePages()),
                           DrawAreaPixels(reference)));
  CHECK(list.Close() == 0);
  CHECK(retained.expired());
}

TEST_CASE("Invalid native texture materials publish and draw nothing",
          "[render][typed-draw][native-texture-draw]") {
  auto polygon = Typed(0x2D);
  NativeTextureMaterial material{
      .texture = OwnedTexture(NativeDrawImage(ImageDepth::kIndexed4))};
  SECTION("missing owner") { material.texture.reset(); }
  SECTION("missing palette row") { material.palette_row = 2; }
  SECTION("a direct image has no selectable palettes") {
    material.texture = OwnedTexture(NativeDrawImage(ImageDepth::kDirect16));
    material.palette_row = 1;
  }
  SECTION("unknown blending") {
    material.blend = std::bit_cast<BlendMode>(std::uint8_t{0xFF});
  }
  SECTION("raw opaque artwork cannot crossfade") {
    material.blend = BlendMode::kCrossfade;
  }
  polygon.material.native_texture = material;
  PageSpace pages;
  pages.Fill({0, 0, 160, 120}, 0x30, 0x60, 0x90);
  const auto before = DrawAreaPixels(pages);
  CHECK_FALSE(pages.Draw(polygon));
  CHECK(std::ranges::equal(DrawAreaPixels(pages), before));
  FrameDrawList list;
  SceneTable scene(2);
  REQUIRE(list.Open(scene.Entries(0), {.surface = &pages}));
  CHECK_FALSE(list.Submit(polygon, 0));
  CHECK(list.ItemCount() == 0);
  CHECK(list.Close() == 0);
}

namespace {
void SubmitInterleavedLayers(VS::Render::FrameDrawList& list) {
  DrawPolygon draw;
  for (auto layer : {2, 0, 2, 7, 1}) {
    draw.corners[0].x = static_cast<std::int16_t>(list.ItemCount());
    REQUIRE(list.SubmitField(draw, layer));
  }
}
}  // namespace

TEST_CASE("Native field layers draw back to front with newest first on ties",
          "[render][native-field-frame]") {
  VS::Render::FrameDrawList list;
  REQUIRE(list.OpenField(2, 8));
  SubmitInterleavedLayers(list);
  std::vector<int> sequence;
  const auto observe = [&](const DrawPolygon& item) {
    sequence.push_back(item.corners[0].x);
  };
  list.Draw(observe);
  CHECK(sequence == std::vector<int>{3, 2, 0, 4, 1});
  CHECK_FALSE(list.SubmitField({}, 2));
  CHECK_THROWS_AS(list.Draw(observe), std::logic_error);
  CHECK(list.Close() == 0);
  REQUIRE(list.OpenField());
  CHECK(list.ItemCount() == 0);
  CHECK(list.RefusedCount() == 0);
}

TEST_CASE("Field crossfades reject incompatible runs before the first draw",
          "[render][typed-draw][native-texture-draw]") {
  auto& list = VS::Render::GameFrameDrawList();
  REQUIRE(list.OpenField());
  struct Guard {
    ~Guard() { static_cast<void>(VS::Render::GameFrameDrawList().Abandon()); }
  } guard;
  auto valid = Typed(0x2E);
  valid.material.native_texture = NativeTextureMaterial{
      .texture = OwnedTexture(NativeDrawImage(ImageDepth::kIndexed4)),
      .blend = BlendMode::kCrossfade};
  valid.material.dither = false;
  auto invalid = valid;
  SECTION("raw") { invalid.material.raw_texture = true; }
  SECTION("opaque") { invalid.material.semi_transparent = false; }
  SECTION("dithered") {
    invalid.material.gouraud = true;
    invalid.material.dither = true;
  }
  using VS::Render::OverlayLayer;
  using VS::Render::SubmitFieldOverlay;
  CHECK_FALSE(
      SubmitFieldOverlay(OverlayLayer::kMenuRow, std::array{valid, invalid}));
  CHECK(list.ItemCount() == 0);
  REQUIRE(SubmitFieldOverlay(OverlayLayer::kMenuRow, std::array{valid}));
  CHECK(list.ItemCount() == 1);
}

TEST_CASE("Native texture materials cannot silently become legacy packets",
          "[render][typed-draw][native-texture-draw]") {
  auto polygon = Typed(0x2D);
  polygon.material.native_texture = NativeTextureMaterial{
      .texture = OwnedTexture(NativeDrawImage(ImageDepth::kIndexed4))};
  CapturedPackets packets;
  CHECK_FALSE(VS::Render::QueuePolygon(packets, polygon, std::nullopt));
  CHECK(packets.packets.empty());
}

TEST_CASE("Owned texture patches change only their bound draw",
          "[render][typed-draw][native-texture-draw]") {
  const auto base = NativeDrawImage(ImageDepth::kIndexed8);
  const auto first = OwnedTexture(base);
  const auto second = OwnedTexture(base);
  const auto before = DrawTexturePair(first, second);
  auto source = NativeDrawImage(ImageDepth::kIndexed8);
  std::ranges::fill(source->indices, 128);
  const VS::Render::TexturePatch patch{
      .source = source, .width = 32, .height = 16};
  REQUIRE(first->ReplacePatches(std::span(&patch, 1)));
  const auto during = DrawTexturePair(first, second);
  CHECK_FALSE(
      std::ranges::equal(DrawAreaPixels(before), DrawAreaPixels(during)));
  CHECK(std::ranges::equal(SecondTexturePixels(before),
                           SecondTexturePixels(during)));
  first->Restore();
  const auto after = DrawTexturePair(first, second);
  CHECK(std::ranges::equal(DrawAreaPixels(before), DrawAreaPixels(after)));
}

namespace {
using VS::Render::TextureCopy;
using VS::Render::comparison::GameFrameTextureCopies;

struct TextureCopyFrame {
  DrawListGuard draw_guard;
  SceneTable scene{3};

  TextureCopyFrame() {
    const auto bucket = scene.Entries(2);
    REQUIRE(GameFrameTextureCopies().Open(bucket.data(), bucket[0]));
  }
  ~TextureCopyFrame() { static_cast<void>(GameFrameTextureCopies().Abandon()); }
  TextureCopyFrame(const TextureCopyFrame&) = delete;
  TextureCopyFrame& operator=(const TextureCopyFrame&) = delete;
};

std::shared_ptr<NativeImage> CopyRow(ImageDepth depth) {
  auto image = NativeDrawImage(depth);
  image->width = 4;
  image->height = 1;
  if (depth == ImageDepth::kDirect16) {
    image->texels = {1, 2, 3, 4};
  } else {
    image->indices = {1, 2, 3, 4};
  }
  return image;
}

std::vector<u16> PixelValues(const NativeImage& image) {
  if (image.depth == ImageDepth::kDirect16) return image.texels;
  return {image.indices.begin(), image.indices.end()};
}
}  // namespace

TEST_CASE("Deferred texture copies observe FIFO writes and snapshot self-copy",
          "[render][native-texture-copy]") {
  const auto depth = GENERATE(ImageDepth::kIndexed4, ImageDepth::kIndexed8,
                              ImageDepth::kDirect16);
  TextureCopyFrame frame;
  const auto base = CopyRow(depth);
  const auto target = OwnedTexture(base);
  const auto independent = OwnedTexture(base);
  auto& copies = GameFrameTextureCopies();
  REQUIRE(copies.Submit(
      {.target = target,
       .patch = {.source = base, .source_x = 3, .width = 1, .height = 1}}));
  REQUIRE(copies.Submit({.target = target,
                         .patch = {.width = 3, .height = 1, .target_x = 1},
                         .source_instance = target}));
  CHECK(PixelValues(target->Image()) == std::vector<u16>{1, 2, 3, 4});
  static_cast<void>(frame.scene.Walk());
  CHECK(PixelValues(target->Image()) == std::vector<u16>{4, 4, 2, 3});
  CHECK(independent->Image() == *base);
  static_cast<void>(frame.scene.Walk());
  CHECK(PixelValues(target->Image()) == std::vector<u16>{4, 4, 4, 2});
  CHECK(copies.Close() == 0);
}

TEST_CASE("Texture copies require their bucket and its exit in the actual walk",
          "[render][native-texture-copy]") {
  TextureCopyFrame frame;
  const auto target = OwnedTexture(CopyRow(ImageDepth::kDirect16));
  REQUIRE(GameFrameTextureCopies().Submit(
      {.target = target,
       .patch = {.source_x = 3, .width = 1, .height = 1},
       .source_instance = target}));
  SceneTable unrelated(3);
  unrelated.Entries(2)[0] = frame.scene.Entries(2)[0];
  static_cast<void>(unrelated.Walk());
  static_cast<void>(frame.scene.Walk(1));
  CHECK(PixelValues(target->Image()) == std::vector<u16>{1, 2, 3, 4});
  static_cast<void>(frame.scene.AddPacket(2, {0xE1000000}));
  static_cast<void>(frame.scene.Walk());
  CHECK(PixelValues(target->Image()) == std::vector<u16>{4, 2, 3, 4});
}

TEST_CASE("Deferred texture copies execute before native scene drawing",
          "[render][native-texture-copy][native-texture-draw]") {
  TextureCopyFrame frame;
  const auto base = NativeDrawImage(ImageDepth::kIndexed4);
  const auto target = OwnedTexture(base);
  const auto other = OwnedTexture(base);
  const auto source = NativeDrawImage(ImageDepth::kIndexed4);
  std::ranges::fill(source->indices, 2);
  const auto expected = DrawTexturePair(OwnedTexture(source), other);
  ResetGamePages();
  auto& draws = GameFrameDrawList();
  REQUIRE(draws.Open(frame.scene.Entries(0), {.surface = &GamePages()}));
  auto polygon = Typed(0x2D);
  polygon.material.native_texture = NativeTextureMaterial{.texture = target};
  REQUIRE(draws.Submit(polygon, 0));
  polygon = Typed(0x2D, 80);
  polygon.material.native_texture = NativeTextureMaterial{.texture = other};
  REQUIRE(draws.Submit(polygon, 0));
  REQUIRE(GameFrameTextureCopies().Submit(
      {.target = target,
       .patch = {.source = source, .width = 32, .height = 16}}));
  static_cast<void>(frame.scene.Walk());
  CHECK(std::ranges::equal(DrawAreaPixels(GamePages()),
                           DrawAreaPixels(expected)));
  CHECK(other->Image() == *base);
  CHECK(draws.Close() == 0);
}

TEST_CASE("Discarded texture frames release both owners without copying",
          "[render][native-texture-copy]") {
  TextureCopyFrame frame;
  auto target = OwnedTexture(CopyRow(ImageDepth::kDirect16));
  auto source = CopyRow(ImageDepth::kDirect16);
  const std::weak_ptr<TextureInstance> held_target = target;
  const std::weak_ptr<NativeImage> held_source = source;
  auto& copies = GameFrameTextureCopies();
  REQUIRE(copies.Submit(
      {.target = target,
       .patch = {.source = source, .source_x = 3, .width = 1, .height = 1}}));
  target.reset();
  source.reset();
  CHECK_FALSE(held_target.expired());
  CHECK_FALSE(held_source.expired());
  SECTION("close without presentation") { static_cast<void>(copies.Close()); }
  SECTION("explicit abandonment") { static_cast<void>(copies.Abandon()); }
  SECTION("table reinitialization") { frame.scene.Clear(); }
  SECTION("another open") {
    const auto bucket = frame.scene.Entries(2);
    REQUIRE(copies.Open(bucket.data(), bucket[0]));
  }
  CHECK(held_target.expired());
  CHECK(held_source.expired());
}

TEST_CASE("Invalid deferred copies refuse atomically before publication",
          "[render][native-texture-copy]") {
  TextureCopyFrame frame;
  const auto target = OwnedTexture(CopyRow(ImageDepth::kIndexed4));
  const auto original = target->Image();
  TextureCopy copy{
      .target = target,
      .patch = {
          .source = CopyRow(ImageDepth::kIndexed4), .width = 1, .height = 1}};
  SECTION("missing target") { copy.target.reset(); }
  SECTION("missing source") { copy.patch.source.reset(); }
  SECTION("two sources") { copy.source_instance = target; }
  SECTION("wrong depth") { copy.patch.source = CopyRow(ImageDepth::kDirect16); }
  SECTION("outside source") { copy.patch.source_x = 4; }
  SECTION("outside target") { copy.patch.target_x = 4; }
  SECTION("empty rectangle") { copy.patch.width = 0; }
  auto& copies = GameFrameTextureCopies();
  CHECK_FALSE(copies.Submit(copy));
  CHECK(copies.Count() == 0);
  CHECK(copies.RefusedCount() == 1);
  CHECK(target->Image() == original);
}

TEST_CASE("Deferred copies recheck sources at execution without partial writes",
          "[render][native-texture-copy]") {
  TextureCopyFrame frame;
  const auto target = OwnedTexture(CopyRow(ImageDepth::kIndexed4));
  const auto original = target->Image();
  auto source = CopyRow(ImageDepth::kIndexed4);
  auto& copies = GameFrameTextureCopies();
  REQUIRE(
      copies.Submit({.target = target,
                     .patch = {.source = source, .width = 4, .height = 1}}));
  source->indices.pop_back();
  static_cast<void>(frame.scene.Walk());
  CHECK(target->Image() == original);
  CHECK(copies.RefusedCount() == 1);
  CHECK(copies.Close() == 1);
}

TEST_CASE("Deferred pixel copies do not supply missing palette entries",
          "[render][native-texture-copy]") {
  TextureCopyFrame frame;
  auto base = CopyRow(ImageDepth::kIndexed4);
  std::ranges::fill(base->indices, 0);
  const auto target = OwnedTexture(base);
  REQUIRE(target->ResetPalettes(1));
  REQUIRE(target->UpdatePalette(0, 0, std::array<u16, 1>{0x1234}));
  REQUIRE(target->ValidatePalette(0));
  REQUIRE(GameFrameTextureCopies().Submit(
      {.target = target,
       .patch = {.source = CopyRow(ImageDepth::kIndexed4),
                 .width = 4,
                 .height = 1}}));
  static_cast<void>(frame.scene.Walk());
  CHECK_FALSE(target->ValidatePalette(0));
  CHECK(target->Image().palettes[0][0] == 0x1234);
  target->Restore();
  CHECK(target->ValidatePalette(0));
  CHECK(target->Image().palettes[0][0] == 0x1234);
}

TEST_CASE(
    "Texture copy capacity refuses overflow without evicting accepted work",
    "[render][native-texture-copy]") {
  TextureCopyFrame frame;
  auto& copies = GameFrameTextureCopies();
  const auto target = OwnedTexture(CopyRow(ImageDepth::kDirect16));
  const TextureCopy copy{.target = target,
                         .patch = {.source_x = 3, .width = 1, .height = 1},
                         .source_instance = target};
  for (std::size_t index = 0;
       index < VS::Render::comparison::FrameTextureCopies::kCapacity; ++index) {
    REQUIRE(copies.Submit(copy));
  }
  CHECK_FALSE(copies.Submit(copy));
  CHECK(copies.RefusedCount() == 1);
  static_cast<void>(frame.scene.Walk());
  CHECK(PixelValues(target->Image()) == std::vector<u16>{4, 2, 3, 4});
  CHECK(copies.Close() == 0);
}
