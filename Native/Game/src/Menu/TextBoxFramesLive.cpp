#include "Menu/TextBoxFramesLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <new>
#include <span>
#include <utility>
#include <vector>

#include "Content/ModuleData.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Event/ScriptProgram.hpp"
#include "Event/ScriptVmLive.hpp"
#include "Event/ScriptVmLiveState.hpp"
#include "Menu/Framework/TextBoxes.hpp"
#include "Menu/TextBox.hpp"
#include "Menu/TextBoxFrames.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldText.hpp"
#include "Render/InterfaceArt.hpp"

namespace VS::Menu {
namespace {

using FrameBytes = std::span<const std::uint8_t>;
std::uint64_t refusedFrames = 0;

void RefuseFrame(int index, int reason) {
  ++refusedFrames;
  if (std::has_single_bit(refusedFrames)) {
    VS::Core::Warnf("menu",
                    "Text-box frame refused: box=%d reason=%d count=%" PRIu64,
                    index, reason, refusedFrames);
  }
}

class LiveInformationBoxWorld final : public InformationBoxWorld {
 public:
  explicit LiveInformationBoxWorld(std::size_t index) : index_(index) {}

  TextBox ReadBox() const override { return ReadLiveTextBox(index_); }

  bool DrawHeader(std::size_t kind, std::int32_t x, std::int32_t y) override {
    const auto* field = Render::LiveFieldText();
    constexpr auto kHeaderColors = 0x37F5U;
    constexpr auto kHalfBits = 16;
    const auto texture = std::span(kInformationHeaderSpriteWords)[kind];
    if (!field || (texture >> kHalfBits) != kHeaderColors) return false;
    const auto position = static_cast<std::uint16_t>(x) |
                          (static_cast<std::uint32_t>(y) << kHalfBits);
    const auto draw = field->Art().Sprite(
        {.palette = Render::InterfacePalette::kInformationHeader,
         .uv = static_cast<std::uint16_t>(texture)},
        {.packed_position = static_cast<std::int32_t>(position),
         .packed_size = std::span(informationHeaderPositions)[kind]});
    return Render::SubmitFieldOverlay(Render::OverlayLayer::kMenuFront,
                                      std::span(&draw, 1));
  }

  bool DrawFramebufferRow(std::int32_t x, std::int32_t y, std::int32_t width,
                          std::uint8_t brightness) override {
    constexpr unsigned kGray = 0x010101;
    auto draw = Render::SolidRectangle(
        {static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
         static_cast<std::int16_t>(width), 1},
        brightness * kGray);
    draw.material = {
        .gouraud = true,
        .textured = true,
        .dither = false,
        .picture = Render::PictureSample{Render::Picture::kShadeRow}};
    backdrop_.push_back(std::move(draw));
    return true;
  }

  bool DrawBlackFill(std::int32_t x, std::int32_t y, std::int32_t width,
                     std::int32_t height) override {
    backdrop_.push_back(Render::SolidRectangle(
        {static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
         static_cast<std::int16_t>(width), static_cast<std::int16_t>(height)},
        0));
    return true;
  }
  void Publish() {
    auto& destination = SessionTextBoxOrdering().Box(index_).backdrop;
    destination.append_range(std::move(backdrop_));
  }

 private:
  std::size_t index_;
  std::vector<Render::DrawPolygon> backdrop_;
};

Render::DrawPolygon Edge(Render::DrawCorner start, Render::DrawCorner end) {
  return {
      .material = {.solid_blend = Render::BlendMode::kAverage, .dither = false},
      .corner_count = Render::kFieldLineEndpoints,
      .corners = {start, end}};
}

class LiveFrameTarget final : public FrameTarget {
 public:
  LiveFrameTarget(TextBoxDraws& box, const Render::InterfaceArt& art)
      : box_(box), art_(art) {}
  bool DrawEdge(Render::ScreenVertex start, Render::ScreenVertex end) override {
    constexpr std::uint8_t kGray = 48;
    box_.frame.push_back(Edge({start.x, start.y, kGray, kGray, kGray},
                              {end.x, end.y, kGray, kGray, kGray}));
    return true;
  }
  bool DrawFace(std::span<const Render::DrawCorner> corners) override {
    Render::DrawPolygon face{
        .material = {.textured = true,
                     .native_texture =
                         art_.Material(Render::InterfaceSheet::kDialogFrame,
                                       Render::InterfacePalette::kDialogFrame),
                     .dither = false},
        .corner_count = static_cast<std::uint8_t>(corners.size())};
    std::ranges::copy(corners, face.corners.begin());
    box_.frame.push_back(face);
    Render::DrawPolygon shadow{
        .material = {.solid_blend = Render::BlendMode::kAverage,
                     .dither = false},
        .corner_count = face.corner_count};
    for (std::size_t i = 0; i < corners.size(); ++i) {
      shadow.corners.at(i) = {static_cast<std::int16_t>(corners[i].x + 2),
                              static_cast<std::int16_t>(corners[i].y + 2)};
    }
    const auto& v = shadow.corners;
    const auto& tip =
        corners.size() == Render::kDrawQuadCorners ? v.back() : v[1];
    box_.backdrop.push_back(Edge(v[2], v[0]));
    box_.backdrop.push_back(Edge(tip, v[2]));
    box_.backdrop.push_back(Edge(v[1], tip));
    box_.backdrop.push_back(Edge(v[0], v[1]));
    box_.backdrop.push_back(shadow);
    return true;
  }

 private:
  TextBoxDraws& box_;
  const Render::InterfaceArt& art_;
};

FrameBytes SourceTail(FrameBytes source, const void* pointer) {
  const auto base = reinterpret_cast<std::uintptr_t>(source.data());
  const auto address = reinterpret_cast<std::uintptr_t>(pointer);
  if (base == 0 || address < base || address - base >= source.size()) {
    return {};
  }
  return source.subspan(address - base);
}

FrameBytes CompatibilityStyleBytes(const void* pointer) {
  const auto allocation = VS::Core::Memory::LivePayloadContaining(pointer);
  if (allocation) {
    return SourceTail(
        {reinterpret_cast<const std::uint8_t*>(allocation->data()),
         allocation->size()},
        pointer);
  }
  FrameBytes result;
  for (const auto& symbol : VS::Content::ModuleSymbols()) {
    if (symbol.nativeSize == 0 ||
        symbol.sourceElementSize != symbol.nativeElementSize) {
      continue;
    }
    const auto candidate = SourceTail(
        {static_cast<const std::uint8_t*>(symbol.target), symbol.nativeSize},
        pointer);
    if (!candidate.empty() &&
        (result.empty() || candidate.size() < result.size())) {
      result = candidate;
    }
  }
  return result;
}

void DrawFrame(int index) {
  const auto* field = Render::LiveFieldText();
  if (index < 0 || static_cast<std::size_t>(index) >= std::size(textBoxes) ||
      !SessionTextBoxOrdering().Bound() || !field) {
    RefuseFrame(index, -1);
    return;
  }
  const auto& box = textBoxes[index];
  // The running event's own styles come first; the rest are the built-in
  // styles of the module image. The lease keeps the event's frame alive.
  const auto data = VS::Event::LeaseLiveScriptData();
  const FrameDefinition* frame =
      data ? VS::Event::ProgramFrameStyle(
                 **data, static_cast<int>(box.flags.frame_shape))
           : nullptr;
  FrameBytes bytes;
  if (frame == nullptr) {
    const void* pointer = VS::Event::textBoxFrameStyles[box.flags.frame_shape];
    if (pointer == nullptr) {
      return;
    }
    bytes = CompatibilityStyleBytes(pointer);
  }
  const VS::Menu::FrameRequest request{
      box.frame_x,
      box.frame_y,
      box.frame_width,
      box.frame_height,
      static_cast<std::uint8_t>(box.flags.alignment),
      box.brightness,
      box.flags.frame_part};
  const auto box_index = static_cast<std::size_t>(index);
  LiveFrameTarget target(SessionTextBoxOrdering().Box(box_index), field->Art());
  const auto result =
      frame != nullptr
          ? VS::Menu::DrawTextBoxFrameDefinition(target, *frame, request)
          : VS::Menu::DrawTextBoxFrame(target, bytes, request);
  if (!result) {
    RefuseFrame(index, static_cast<int>(result.error()));
  }
}

}  // namespace

void DrawLiveInformationBoxHeader(std::int32_t y, std::uint32_t kind) {
  LiveInformationBoxWorld world(0);
  if (!DrawInformationBoxHeader(world, y, kind)) {
    RefuseFrame(-1, static_cast<int>(FrameDecodeError::kCapacity));
  }
}

void DrawLiveInformationBoxBackdrop(std::int32_t index) {
  if (index < 0 || static_cast<std::size_t>(index) >= std::size(textBoxes) ||
      !SessionTextBoxOrdering().Bound()) {
    RefuseFrame(index, -1);
    return;
  }
  LiveInformationBoxWorld world(static_cast<std::size_t>(index));
  if (!DrawInformationBoxBackdrop(world)) {
    RefuseFrame(index, static_cast<int>(FrameDecodeError::kCapacity));
    return;
  }
  world.Publish();
}

std::int32_t FlipLiveTextBoxShapePoint(std::int32_t packed_shape_point,
                                       std::int32_t flip_axes) {
  return std::bit_cast<std::int32_t>(
      FlipTextBoxShapePoint(static_cast<std::uint32_t>(packed_shape_point),
                            static_cast<std::uint32_t>(flip_axes)));
}

// decomp: BATTLE.PRG func_800CD3E4 (src/BATTLE/BATTLE.PRG/5BF94.c:4280).
void DrawLiveTextBoxFrame(std::int32_t index) {
  try {
    DrawFrame(index);
  } catch (const std::bad_alloc&) {
    RefuseFrame(index, -2);
  }
}

}  // namespace VS::Menu
