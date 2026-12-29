#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

#include "Battle/Feedback.hpp"
#include "Battle/FloatingLabelRenderingLive.hpp"
#include "Battle/HudRenderingFixture.hpp"
#include "Battle/HudRenderingLiveFixture.hpp"
#include "Content/ModuleData.hpp"
#include "Render/Display.hpp"
#include "Render/Frame.hpp"
#include "Render/Render.hpp"
#include "Render/UiPackets.hpp"
#include "Render/UiPrimitives.hpp"
#include "Render/UiQuadReference.hpp"
#include "TestSupport/CompactFontFixture.hpp"

namespace VS::test_support::floating_label_rendering {
inline constexpr std::size_t kLabelCapacity = 32;
inline constexpr std::size_t kLabelWords = 6;
inline constexpr std::size_t kPrimitiveWords = 0x20000 / sizeof(std::uint32_t);
inline constexpr std::size_t kOrderingWords = 0x2088 / sizeof(std::uint32_t);
inline constexpr std::size_t kSceneHead = 18;
inline constexpr std::size_t kOverlayHead = 2;
inline constexpr std::size_t kQuadBucket = kSceneHead - 5;
inline constexpr std::size_t kTextBucket = kSceneHead - 4;
inline constexpr std::uint32_t kEnd = 0xFFFFFF;
inline constexpr std::uint32_t kStorageSeed = 0xA7B6C5D4;
inline constexpr std::size_t kTimerFields = 3;
using LabelWords = std::array<std::uint32_t, kLabelWords>;
using Packet = std::vector<std::uint32_t>;

inline LabelWords Words(const VS::Battle::FloatingLabel& label) {
  return std::bit_cast<LabelWords>(label);
}

class ProductionTables {
 public:
  ProductionTables() {
    const char* path = std::getenv("VS_FLOATING_LABEL_IMAGE");
    std::ifstream input(
        path != nullptr ? path : R"(Native\data\disc\BATTLE\BATTLE.PRG)",
        std::ios::binary);
    if (!input) {
      throw std::runtime_error(
          "Floating-label integration requires extracted BATTLE.PRG");
    }
    image_.assign(std::istreambuf_iterator<char>(input),
                  std::istreambuf_iterator<char>());
    CaptureOwners();
    Reload();
  }
  ~ProductionTables() {
    for (const auto& backup : backups_) {
      std::memcpy(backup.entry->target, backup.bytes.data(),
                  backup.bytes.size());
    }
  }
  ProductionTables(const ProductionTables&) = delete;
  ProductionTables& operator=(const ProductionTables&) = delete;

  void Reload() const {
    for (const auto& backup : backups_) {
      if (!Content::CopyModuleDataEntry(*backup.entry, image_)) {
        throw std::runtime_error("Production BATTLE data owner refused reload");
      }
    }
  }
  [[nodiscard]] std::size_t OwnerCount() const { return backups_.size(); }

 private:
  struct Owner {
    const VS::Content::ModuleDataEntry* entry = nullptr;
    std::vector<std::uint8_t> bytes;
  };
  struct ExpectedOwner {
    void* target = nullptr;
    std::size_t capacity = 0;
  };
  Render::ScopedLiveCompactFont font_{StockCompactFont()};
  std::vector<unsigned char> image_;
  std::vector<Owner> backups_;

  void CaptureOwners() {
    const std::array expected{
        ExpectedOwner{VS::Battle::valueCaptionRects.data(),
                      sizeof(VS::Battle::valueCaptionRects)},
        ExpectedOwner{VS::Battle::lockedLabelHalfHeights.data(),
                      sizeof(VS::Battle::lockedLabelHalfHeights)},
        ExpectedOwner{VS::Battle::lockedLabelPieces.data(),
                      sizeof(VS::Battle::lockedLabelPieces)}};
    for (const auto& owner : expected) {
      const auto entries = VS::Content::ModuleDataEntries();
      const auto found = std::ranges::find(
          entries, owner.target, &VS::Content::ModuleDataEntry::target);
      if (found == entries.end() || found->module == nullptr ||
          std::string_view(found->module) != "BATTLE/BATTLE.PRG" ||
          found->size > owner.capacity || found->capacity != owner.capacity) {
        throw std::runtime_error("Floating-label data registry owner mismatch");
      }
      Owner backup{&*found, std::vector<std::uint8_t>(owner.capacity)};
      std::memcpy(backup.bytes.data(), owner.target, owner.capacity);
      backups_.push_back(std::move(backup));
    }
  }
};

// Reconstruct the historical comparison words only from submitted native
// vertices and their retained image and palette. Never write the live frame.
inline Packet ReferenceQuad(const Render::DrawPolygon& draw) {
  const auto& material = draw.material.native_texture;
  if (!material || !material->texture) {
    throw std::runtime_error("missing label image");
  }
  const auto& first = draw.corners.front();
  const auto& last = draw.corners.back();
  const auto page = material->texture->Image().height == 224 ? 0x0CU : 0x17U;
  const auto palette = hud_rendering_fixture::TextureWord(
                           {.palette = static_cast<Render::InterfacePalette>(
                                material->palette_row)}) >>
                       16;
  Render::UiTexturedQuad reference{
      .top_left = {first.x, first.y},
      .bottom_right = {last.x, last.y},
      .texture = {.u = static_cast<std::uint8_t>(first.u),
                  .v = static_cast<std::uint8_t>(first.v),
                  .width = static_cast<std::uint8_t>(last.u - first.u),
                  .height = static_cast<std::uint8_t>(last.v - first.v),
                  .texture_page = static_cast<std::uint16_t>(
                      page | (std::to_underlying(material->blend) << 5)),
                  .clut = static_cast<std::uint16_t>(palette)},
      .raw_texture = draw.material.raw_texture,
      .translucent = draw.material.semi_transparent};
  if (!reference.raw_texture) {
    reference.tint = Render::QuadColor{first.red, first.green, first.blue};
  }
  Render::UiTexturedQuadPacket storage;
  storage.fill(kStorageSeed);
  const auto words = Render::BuildUiTexturedQuadPacket(reference, storage, 0);
  return {words.begin(), words.end()};
}

inline Packet ReferenceGlyph(const Render::DrawPolygon& draw) {
  const auto& first = draw.corners.front();
  const auto& last = draw.corners.back();
  return {0x04000000U,
          Render::PackColorCommand(0x64, first.red, first.green, first.blue),
          static_cast<std::uint32_t>(Render::PackScreenWord(first.x, first.y)),
          0x37F60000U | first.u | (std::uint32_t{first.v} << 8),
          static_cast<std::uint32_t>(
              Render::PackScreenWord(last.x - first.x, last.y - first.y))};
}

class LiveFrame {
 private:
  std::array<VS::Battle::FloatingLabelSlots, 1> storage_{};
  hud_rendering_fixture::InterfaceScene scene_;

 public:
  std::span<VS::Battle::FloatingLabel, kLabelCapacity> labels{storage_[0]};
  std::vector<std::uint32_t> primitives =
      std::vector<std::uint32_t>(kPrimitiveWords, kStorageSeed);
  std::array<std::uint32_t, kOrderingWords> ordering{};

  explicit LiveFrame(Render::NativeRenderer* gpu = nullptr) : scene_(gpu) {
    if (gpu) {
      auto images = hud_rendering_fixture::Artwork();
      auto& debug = images.images.at(
          static_cast<std::size_t>(Content::SystemImage::kDebugFont));
      debug.palettes.at(4).at(2) = 31;
      scene_.field.BindInterface(images);
    }
    ordering.fill(kEnd);
    scene_.Open(ordering);
    VS::Render::frameBuf = 0;
    VS::Render::legacyOrderingTables[0] = ordering.data();
    VS::Render::legacyPrimitiveBuffers[0] = primitives.data();
    VS::Render::FrameScratchpad().primitive_cursor = primitives.data();
    VS::Render::FrameScratchpad().ordering_table = ordering.data() + kSceneHead;
    VS::Render::FrameScratchpad().overlay_ordering_table =
        ordering.data() + kOverlayHead;
    static_assert(sizeof(storage_) == sizeof(*VS::Battle::floatingLabels));
    VS::Battle::floatingLabels = storage_.data();
    VS::Battle::floatingLabelCount = 1;
  }
  ~LiveFrame() {
    VS::Render::FrameScratchpad() = saved_scratch_;
    VS::Render::frameBuf = saved_frame_;
    VS::Render::legacyOrderingTables[0] = saved_ordering_;
    VS::Render::legacyPrimitiveBuffers[0] = saved_primitives_;
    VS::Battle::floatingLabels = saved_labels_;
    VS::Battle::floatingLabelCount = saved_count_;
    VS::Battle::abilityTimingCuePosition = saved_cue_;
    VS::Battle::abilityTimingCueFrames = saved_timers_[0];
    VS::Battle::statusLabelStepTimer = saved_timers_[1];
    VS::Battle::placedLabelCount = saved_timers_[2];
  }
  LiveFrame(const LiveFrame&) = delete;
  LiveFrame& operator=(const LiveFrame&) = delete;

  [[nodiscard]] std::size_t ReferenceWords() const {
    if (Render::FrameScratchpad().primitive_cursor != primitives.data()) {
      throw std::runtime_error("native label consumed primitive storage");
    }
    std::size_t count = 0;
    for (const auto& packet : Traversal(kOrderingWords - 1)) {
      count += packet.size();
    }
    return count;
  }
  Render::FieldText& Field() { return scene_.field; }
  void ClearDraws() {
    ordering.fill(kEnd);
    scene_.Open(ordering);
    VS::Render::FrameScratchpad().primitive_cursor = primitives.data();
  }
  [[nodiscard]] std::vector<Packet> Traversal(std::size_t bucket) const {
    if (bucket >= ordering.size()) {
      throw std::runtime_error("Requested bucket left its frame owner");
    }
    std::vector<Packet> packets;
    auto items = render_tests::ListedItems();
    std::ranges::reverse(items);
    std::ranges::stable_sort(items, std::greater{},
                             &render_tests::ListedItem::slot);
    std::uint32_t previous_command = 0;
    for (const auto& item : items) {
      if (bucket != kOrderingWords - 1 && bucket != item.slot) continue;
      if (item.slot == kTextBucket) {
        // The timing and chain captions each selected compact mode. They
        // share a layer, but have distinct tints in the stack fixture.
        auto glyph = ReferenceGlyph(item.polygon);
        if (previous_command != glyph.at(1)) {
          packets.push_back({0x01000000U, 0xE100000CU});
          previous_command = glyph.at(1);
        }
        packets.push_back(std::move(glyph));
      } else {
        packets.push_back(ReferenceQuad(item.polygon));
      }
    }
    return packets;
  }

 private:
  VS::Render::FrameScratch saved_scratch_ = VS::Render::FrameScratchpad();
  int saved_frame_ = VS::Render::frameBuf;
  void* saved_ordering_ = VS::Render::legacyOrderingTables[0];
  void* saved_primitives_ = VS::Render::legacyPrimitiveBuffers[0];
  decltype(VS::Battle::floatingLabels) saved_labels_ =
      VS::Battle::floatingLabels;
  std::int16_t saved_count_ = VS::Battle::floatingLabelCount;
  VS::Core::Math::SVECTOR saved_cue_ = VS::Battle::abilityTimingCuePosition;
  std::array<std::int16_t, kTimerFields> saved_timers_{
      VS::Battle::abilityTimingCueFrames, VS::Battle::statusLabelStepTimer,
      VS::Battle::placedLabelCount};
};
}  // namespace VS::test_support::floating_label_rendering
