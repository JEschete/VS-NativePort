#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "Menu/Framework/EquipmentDetails.hpp"
#include "Menu/Framework/EquipmentDetailsLive.hpp"
#include "Menu/Framework/EquipmentDetailsLiveState.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldText.hpp"
#include "Render/GameFont.hpp"

namespace VS::Menu::Framework {
using LiveDetailController = int (*)(int);

inline std::optional<int> RunLiveDetailController(
    std::uint8_t category, int command,
    std::span<const LiveDetailController> controllers) {
  if (category >= controllers.size()) return std::nullopt;
  return controllers[category](command);
}

// A detail controller on its screen's framework context.
using OwnedDetailController = int (*)(Context&, int);

inline std::optional<int> RunOwnedDetailController(
    Context& framework, std::uint8_t category, int command,
    std::span<const OwnedDetailController> controllers) {
  if (category >= controllers.size()) return std::nullopt;
  return controllers[category](framework, command);
}

inline void SetLiveDetailCommand(bool menu) {
  SetLiveCommandLabel(menu ? MenuCommand::kMenu : MenuCommand::kNone);
}

inline void SetOwnedDetailCommand(Context& framework, bool menu) {
  SetCommandLabel(framework, menu ? MenuCommand::kMenu : MenuCommand::kNone);
}

inline bool DetailFrameReady(bool overlay) {
  return Render::LiveFieldText() && Render::RemainingFieldDraws() &&
         (overlay || Render::SceneOverlayLayer(0).has_value());
}

inline void DrawGripSlotCount(Context& ctx, std::uint8_t slots) {
  constexpr int kGemIcon = 22 | (1 << 8);
  constexpr int kIconX = 256, kIconY = 32;
  constexpr auto kText = PackXy(280, 36);
  char count[] = "X     0";
  count[sizeof(count) - 2] = static_cast<char>('0' + slots);
  DrawRowIcon(ctx, kGemIcon, kIconX, kIconY);
  ctx.host.DrawCompactText({}, count, kText, Render::kCompactTextGray);
}

// A detail dispatcher's world on its screen's framework context.
template <typename World, void (*CheckRows)(), void (*CheckFrame)(bool)>
class LiveDetailDispatcherWorld : public World {
 public:
  LiveDetailDispatcherWorld(Context& framework, std::string_view cursor_error)
      : framework_(framework), cursor_error_(cursor_error) {}

  void ResetDetailCursor() override { ResetLiveItemDetailCursor(); }
  std::int32_t RowsReady() override {
    CheckRows();
    return AreMenuRowsIdle(framework_) ? 1 : 0;
  }
  std::uint8_t SelectedDetailElement() override {
    return SessionEquipmentDetails().selected;
  }
  void SetCursorBright(bool bright) override {
    SessionState().main_menu.cursor_color = bright ? 1 : 0;
  }
  void DrawDetailTabNavigation() override {
    CheckFrame(true);
    DrawTabNavigation(framework_, 1);
  }
  void DrawItemDetails() override {
    CheckRows();
    if (SessionEquipmentDetails().selected >= kStatusViewElementCount) {
      this->Refuse(cursor_error_);
    }
    UpdateOwnedItemDetails(framework_);
  }

 protected:
  [[nodiscard]] Context& FrameworkContext() { return framework_; }

 private:
  Context& framework_;
  const std::string_view cursor_error_;
};
}  // namespace VS::Menu::Framework
