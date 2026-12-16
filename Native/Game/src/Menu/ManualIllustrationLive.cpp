// Hand-maintained (tools/port/owned.csv).
// Live binding for the manual illustrations (ManualIllustration.cpp): VRAM and
// the current frame's primitive buffer.
#include "Menu/ManualIllustrationLive.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "Content/HelpPage.hpp"
#include "Core/Log.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/ManualIllustration.hpp"
#include "Render/UiPackets.hpp"
#include "Render/UiPacketsLive.hpp"

using VS::Legacy::LoadImage;
using VS::Legacy::RECT;
using VS::Legacy::setRECT;

namespace VS::Menu::manual {
namespace {
constexpr std::uint32_t kRefusalLogLimit = 16;
constexpr std::uint32_t kRefusalLogInterval = 1024;
// SPRT: a raw-texture sprite of free size (setSprt, setShadeTex).
constexpr std::uint32_t kSpriteCode = 0x65;
constexpr std::size_t kSpriteWords = 5;
// LINE_F2: a flat line (setLineF2).
constexpr std::uint32_t kLineCode = 0x40;
constexpr std::size_t kLineWords = 4;
// The texture page's draw-mode packet (AppendLiveTexturePage).
constexpr std::size_t kTexturePageWords = 2;
constexpr int kUvRowShift = 8;
constexpr int kUvClutShift = 16;
std::uint64_t refusals = 0;

void Refuse(std::string_view reason) {
  ++refusals;
  if (refusals <= kRefusalLogLimit || refusals % kRefusalLogInterval == 0) {
    VS::Core::LogWarn("menu.manual", "{} (refusal {})", reason, refusals);
  }
}

class LiveUploader final : public ImageUploader {
 public:
  void Upload(const Render::ScreenRect& area,
              std::span<const std::uint32_t> pixels) override {
    RECT rect{};
    setRECT(&rect, area.x, area.y, area.width, area.height);
    // LoadImage only reads the pixels.
    LoadImage(&rect, reinterpret_cast<std::uint32_t*>(
                         const_cast<std::uint32_t*>(pixels.data())));
  }
};

// The frame's first scene ordering-table entry, the original's scratch[1].
std::optional<Render::LivePacketQueue> SceneQueue(std::size_t words) {
  std::uint32_t* const entry =
      Render::LiveFrameOrderingEntry(Render::LiveOrderingBase::kScene, 0);
  if (entry == nullptr) {
    Refuse("Manual illustration has no frame ordering table");
    return std::nullopt;
  }
  Render::LivePacketQueue queue(entry);
  if (!queue.CanEmit(words)) {
    return std::nullopt;
  }
  return queue;
}

class LiveIllustrationTarget final : public IllustrationTarget {
 public:
  void DrawTile(const IllustrationTile& tile) override {
    auto queue = SceneQueue(kSpriteWords + kTexturePageWords);
    if (!queue) {
      return;
    }
    const std::array<std::uint32_t, kSpriteWords> sprite{
        Render::PackTagWord(kSpriteWords - 1, queue->ChainLink()),
        Render::PackColorCommand(kSpriteCode, 0, 0, 0),
        static_cast<std::uint32_t>(Render::PackScreenWord(tile.x, tile.y)),
        static_cast<std::uint32_t>(tile.u) |
            (static_cast<std::uint32_t>(tile.v) << kUvRowShift) |
            (static_cast<std::uint32_t>(tile.clut) << kUvClutShift),
        static_cast<std::uint32_t>(
            Render::PackScreenWord(tile.width, tile.height))};
    if (queue->Emit(sprite)) {
      Render::AppendLiveTexturePage(tile.texture_page, 0);
    }
  }
};

class LiveDiagramLineTarget final : public DiagramLineTarget {
 public:
  void DrawLine(const DiagramLine& line) override {
    auto queue = SceneQueue(kLineWords);
    if (!queue) {
      return;
    }
    const std::array<std::uint32_t, kLineWords> packet{
        Render::PackTagWord(kLineWords - 1, queue->ChainLink()),
        Render::PackColorCommand(kLineCode, line.red, line.green, line.blue),
        static_cast<std::uint32_t>(Render::PackScreenWord(line.x0, line.y0)),
        static_cast<std::uint32_t>(Render::PackScreenWord(line.x1, line.y1))};
    queue->Emit(packet);
  }
};
}  // namespace

bool LiveUploadHelpArt(const Content::HelpArt& art) {
  LiveUploader uploader;
  if (!UploadHelpArt(art, uploader)) {
    Refuse("Manual help art lies past its VRAM grids");
    return false;
  }
  return true;
}

// decomp: MENUE.PRG drawSprite (src/MENU/MENUE.PRG/494.c:633; was _drawSprite).
void LiveDrawIllustration(const Content::HelpPageSprite& sprite,
                          BlinkState& blink, std::int32_t scroll_position) {
  LiveIllustrationTarget target;
  if (DrawIllustration(sprite, blink, scroll_position, target) ==
      DrawResult::kRefused) {
    Refuse("Manual illustration tiles miss cells or lie past the art grids");
  }
}

// decomp: MENUE.PRG drawContentLines (src/MENU/MENUE.PRG/494.c:887; was
// _drawContentLines).
void LiveDrawDiagramLines(std::span<const Content::HelpPageLine> lines,
                          std::span<BlinkState> blinks,
                          std::int32_t scroll_position) {
  LiveDiagramLineTarget target;
  if (DrawDiagramLines(lines, blinks, scroll_position, target) ==
      DrawResult::kRefused) {
    Refuse("Manual diagram lines and their blinks differ in number");
  }
}

std::uint64_t LiveIllustrationRefusalCount() { return refusals; }
}  // namespace VS::Menu::manual
