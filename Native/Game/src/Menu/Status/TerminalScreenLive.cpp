#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "Field/RoomRenderingLive.hpp"
#include "Menu/Framework/ActorPreviewLive.hpp"
#include "Menu/Framework/ItemRowsLive.hpp"
#include "Menu/Framework/ItemRowsLiveState.hpp"
#include "Menu/Status/LimbControllersLive.hpp"
#include "Menu/Status/TerminalControllersLiveInternal.hpp"
#include "Render/Camera.hpp"
#include "Render/CameraViewLive.hpp"
#include "Render/GameFontLive.hpp"

// NOLINTNEXTLINE(readability-identifier-naming): the catalog's component.
namespace VS::Menu::Status::terminal_live {
namespace {
class ScreenHost final : public HostBase<StatusTerminalHost> {
 public:
  ScreenHost() = default;
  ScreenHost(TerminalFrame& frame, TerminalView& view, bool& view_initialized)
      : HostBase(frame, view, view_initialized) {}
  ScreenHost(Framework::Context& context, TerminalFrame& frame,
             TerminalView& view, bool& view_initialized,
             EquipmentDetailState& equipment_detail,
             EquipmentListState& equipment_list)
      : HostBase(frame, view, view_initialized, &context),
        equipment_detail_(&equipment_detail),
        equipment_list_(&equipment_list) {}

  bool HasItemText() override {
    return VS::Menu::Framework::ItemNames() != nullptr;
  }
  std::optional<int> LoadItemText(bool start) override {
    return Invoke([start] {
      return Framework::LoadLiveItemText(static_cast<int>(start));
    });
  }
  std::optional<int> UnloadItemText() override {
    return Invoke([] { return Framework::UnloadLiveItemTextWhenReady(); });
  }
  bool FieldRendering(bool enabled) override {
    Invoke([enabled] {
      Field::LiveSetFieldRenderingEnabled(static_cast<int>(enabled));
    });
    return true;
  }
  bool BackgroundPriority(int offset, int brightness) override {
    if (framework_context != nullptr) {
      OnContext([=](Framework::Context& context) {
        Framework::SetBackgroundPriority(context, offset, brightness);
      });
      return true;
    }
    Invoke([=] { Framework::SetLiveBackgroundPriority(offset, brightness); });
    return true;
  }
  std::int32_t ProjectionDistance() override {
    return VS::Render::projectionDistance;
  }
  bool SetProjection(std::int32_t distance) override {
    Invoke([distance] { Render::SetLiveCameraProjectionDistance(distance); });
    return true;
  }
  TerminalView& View() override { return view; }
  bool InitializeInformation() override {
    if (!Workspace()) {
      return false;
    }
    if (framework_context != nullptr) {
      OnContext([](Framework::Context& context) {
        Framework::InitializeInformationBox(context);
      });
      return true;
    }
    Invoke([] { Framework::InitializeLiveInformationBox(); });
    return true;
  }
  bool DismissInformation() override {
    if (!Workspace()) {
      return false;
    }
    if (framework_context != nullptr) {
      OnContext([](Framework::Context& context) {
        Framework::DismissInformationBox(context);
      });
      return true;
    }
    Invoke([] { Framework::DismissLiveInformationBox(); });
    return true;
  }
  bool Condition() override {
    if (!Workspace()) {
      return false;
    }
    const auto refused = RefusedLiveLimbControllerCount();
    if (framework_context != nullptr) {
      OnContext([](Framework::Context& context) {
        ShowOwnedSelectedLimbCondition(context);
      });
    } else {
      Invoke([] { LiveShowSelectedLimbCondition(); });
    }
    return RefusedLiveLimbControllerCount() == refused;
  }
  bool Defense() override {
    const auto refused = RefusedLiveLimbControllerCount();
    Invoke([] { LivePopulateSelectedLimbDefense(); });
    return RefusedLiveLimbControllerCount() == refused;
  }
  std::optional<int> LimbPanel(int command) override {
    const auto refused = RefusedLiveLimbControllerCount();
    const int result =
        Invoke([command] { return LiveUpdateLimbPanel(command); });
    return RefusedLiveLimbControllerCount() == refused
               ? std::optional<int>{result}
               : std::nullopt;
  }
  std::optional<int> StatusEffects(std::optional<int> actor,
                                   bool selection) override {
    VS::Battle::ActorStats* target = nullptr;
    if (actor) {
      target = Stats(*actor);
      if (target == nullptr) {
        return std::nullopt;
      }
    }
    if (selection && !RenderSpace()) {
      return std::nullopt;
    }
    const auto refused = RefusedLiveLimbControllerCount();
    const int result =
        framework_context != nullptr
            ? OnContext([=](Framework::Context& context) {
                return NavigateOwnedStatusEffects(context, target,
                                                  static_cast<int>(selection));
              })
            : Invoke([=] {
                return LiveNavigateStatusEffects(target,
                                                 static_cast<int>(selection));
              });
    return RefusedLiveLimbControllerCount() == refused
               ? std::optional<int>{result}
               : std::nullopt;
  }
  std::optional<int> EquipmentList(int request) override {
    const auto refused = RefusedLiveTerminalControllerCount();
    const int result =
        framework_context != nullptr && equipment_detail_ != nullptr &&
                equipment_list_ != nullptr
            ? Nest([this, request] {
                return LiveUpdateOwnedEquipmentList(
                    *framework_context, *equipment_list_, *equipment_detail_,
                    frame, view, request);
              })
            : Invoke([request] { return LiveUpdateEquipmentList(request); });
    return RefusedLiveTerminalControllerCount() == refused
               ? std::optional<int>{result}
               : std::nullopt;
  }
  bool Vitals() override {
    return Invoke([] { return VitalsChecked(); });
  }
  bool ReleasePreview() override {
    if (framework_context != nullptr) {
      framework_context->host.ReleaseActorPreview();
      return true;
    }
    Invoke([] { Framework::ReleaseLiveActorPreview(); });
    return true;
  }
  bool BackgroundFade() override {
    if (framework_context != nullptr) {
      OnContext([](Framework::Context& context) {
        Framework::SetBackgroundFade(context, 0);
      });
      return true;
    }
    Invoke([] { Framework::SetLiveBackgroundFade(0); });
    return true;
  }
  bool DrawFrame() override {
    return Invoke([] { return DrawFrameChecked(); });
  }
  bool Prompt(int offset, bool available) override {
    constexpr int kPromptX = 16;
    constexpr int kPromptY = 38;
    constexpr int kPromptWidth = 88;
    constexpr int kPromptHeight = 10;
    constexpr int kButtonX = 8;
    constexpr int kButtonY = 36;
    constexpr int kTextX = 28;
    constexpr int kTextColor = 0x404040;
    if (!RenderSpace()) {
      return false;
    }
    const Framework::Box box{.x = kPromptX - offset,
                             .y = kPromptY,
                             .w = kPromptWidth,
                             .h = kPromptHeight};
    const auto dropped = Render::DroppedLiveUiPacketCount();
    Nest([this, box, offset, available] {
      if (framework_context != nullptr) {
        Framework::DrawButtonPromptBackground(*framework_context, box);
        // The Live entry's null `before` is the overlay table's head, which
        // is the default Layer.
        Framework::DrawButtonIcon(
            *framework_context, Framework::ButtonIcon::kSquare,
            kButtonX - offset, kButtonY, Framework::Layer{});
      } else {
        Framework::DrawLiveButtonPromptBackground(box.x, box.y, box.w, box.h);
        Framework::DrawLiveButtonIcon(Framework::ButtonIcon::kSquare,
                                      kButtonX - offset, kButtonY, nullptr);
      }
      Render::DrawLiveCompactTextColor(
          "STATUS", Render::PackScreenWord(kTextX - offset, kPromptY),
          kTextColor << static_cast<int>(available), nullptr);
    });
    return Render::DroppedLiveUiPacketCount() == dropped;
  }

 private:
  EquipmentDetailState* equipment_detail_ = nullptr;
  EquipmentListState* equipment_list_ = nullptr;
};
}  // namespace
}  // namespace VS::Menu::Status::terminal_live

// NOLINTNEXTLINE(readability-identifier-naming): the catalog's component.
namespace VS::Menu::Status {
namespace {
int UpdateStatusTerminalLive(StatusTerminalState& screen,
                             EquipmentDetailState* equipment_detail,
                             EquipmentListState* equipment_list,
                             TerminalFrame* frame, TerminalView* view,
                             bool* view_initialized, std::uint8_t& state,
                             Framework::Context* context) {
  if (!terminal_live::Workspace()) {
    return 0;
  }
  if (VS::Menu::Framework::ItemNames() != nullptr &&
      !terminal_live::ItemText()) {
    return 0;
  }
  if (frame == nullptr || view == nullptr || view_initialized == nullptr) {
    terminal_live::ScreenHost host;
    return terminal_live::Report("update",
                                 UpdateStatusTerminal(screen, host, state));
  }
  if (context != nullptr) {
    if (equipment_detail == nullptr || equipment_list == nullptr) {
      terminal_live::Refuse("owned Status screen has no equipment state");
      return 0;
    }
    terminal_live::ScreenHost host(*context, *frame, *view, *view_initialized,
                                   *equipment_detail, *equipment_list);
    return terminal_live::Report("update",
                                 UpdateStatusTerminal(screen, host, state));
  }
  terminal_live::ScreenHost host(*frame, *view, *view_initialized);
  return terminal_live::Report("update",
                               UpdateStatusTerminal(screen, host, state));
}
}  // namespace

// decomp: vs_menu4_exec (src/MENU/MENU4.PRG/120.c:2272)
int LiveUpdateStatusTerminal(std::uint8_t* state) {
  const auto& steps = VS::Menu::Framework::SessionState().submenu_states;
  const auto address = reinterpret_cast<std::uintptr_t>(state);
  const auto start = reinterpret_cast<std::uintptr_t>(steps.data());
  if (state == nullptr || address < start || address - start >= steps.size()) {
    terminal_live::Refuse("entry state is not a framework submenu-state byte");
    return 0;
  }
  return UpdateStatusTerminalLive(terminal_live::TerminalState().screen,
                                  nullptr, nullptr, nullptr, nullptr, nullptr,
                                  *state, nullptr);
}

int LiveUpdateOwnedStatusTerminal(Framework::Context& context,
                                  StatusTerminalState& screen,
                                  EquipmentDetailState& equipment_detail,
                                  EquipmentListState& equipment_list,
                                  TerminalFrame& frame, TerminalView& view,
                                  bool& view_initialized, std::uint8_t& state) {
  return UpdateStatusTerminalLive(screen, &equipment_detail, &equipment_list,
                                  &frame, &view, &view_initialized, state,
                                  &context);
}
}  // namespace VS::Menu::Status
