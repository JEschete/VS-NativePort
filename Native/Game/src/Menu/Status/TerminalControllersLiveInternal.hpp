#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

#include "Actors/ActorStateLive.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Damage.hpp"
#include "Battle/HudStateLive.hpp"
#include "Content/DataStore.hpp"
#include "Menu/Framework/EquipmentDetailsLive.hpp"
#include "Menu/Framework/EquipmentDetailsLiveState.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/Menus.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Sounds.hpp"
#include "Menu/Status/ActorSwitchingLive.hpp"
#include "Menu/Status/TerminalControllersLive.hpp"
#include "Menu/TextBoxTextLive.hpp"
#include "Render/UiPacketsLive.hpp"

// NOLINTNEXTLINE(readability-identifier-naming): the catalog's component.
namespace VS::Menu::Status::terminal_live {
// The equipment detail, equipment list and terminal screen controllers'
// statics: MENU4 file-backed zeros at cursor 801080C7, controller bytes
// 80108180..85, wait/enabled/cursor 8010812C..37, projection 80108188,
// view/camera 80108198..81EB and prompt 801081EC (#422), so its reload restarts
// them. The reload never restores the saved camera, frees borrowed storage or
// resets the limb packet's state.
struct TerminalProgramState {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMenu4};
  EquipmentDetailState detail;
  EquipmentListState list;
  StatusTerminalState screen;
};
[[nodiscard]] TerminalProgramState& TerminalState();

void Refuse(std::string_view reason);
[[nodiscard]] int Report(std::string_view entry, const TerminalResult& result);
[[nodiscard]] TerminalFrame LoadFrame();
// An owned screen keeps only its own fields between frames. The menu,
// settings, HUD and pad fields are read from their owners on every frame.
[[nodiscard]] TerminalFrame BorrowFrame(const TerminalFrame& owned);
void StoreFrame(const TerminalFrame& frame);
[[nodiscard]] TerminalView LoadView();
void StoreView(const TerminalView& view);
[[nodiscard]] bool Workspace();
[[nodiscard]] bool ItemText();
[[nodiscard]] bool RenderSpace();
[[nodiscard]] VS::Battle::ActorStats* Stats(int slot);
[[nodiscard]] std::optional<TerminalActor> ActorView(int slot);
[[nodiscard]] std::span<const std::uint8_t> Encoded(
    std::span<const std::uint8_t> bytes);
[[nodiscard]] bool DrawBackgroundChecked();
[[nodiscard]] bool DrawFadeChecked();
[[nodiscard]] bool DrawFrameChecked();
[[nodiscard]] bool VitalsChecked();

class Roster final : public InspectableActorRoster {
 public:
  std::uint32_t StateFlags(std::int32_t slot) override {
    return Actors::LiveActorStateFlags(slot);
  }
  std::optional<std::uint16_t> Kind(std::int32_t slot) override {
    if (Stats(slot) == nullptr) {
      return std::nullopt;
    }
    return VS::Battle::actors[slot]->kind;
  }
};

// The scope is a synchronous borrow, not retained overlay ownership. Every
// callback sees pending writes; its changed fields are reborrowed afterwards.
template <typename Interface>
class HostBase : public Interface {
 public:
  HostBase() : frame(LoadFrame()), view(LoadView()) {}
  HostBase(TerminalFrame& frame_storage, TerminalView& view_storage,
           Framework::Context* context)
      : frame(BorrowFrame(frame_storage)),
        view(view_storage),
        owned_frame(&frame_storage),
        owned_view(&view_storage),
        framework_context(context) {
    AdoptContextFields();
  }
  HostBase(TerminalFrame& frame_storage, TerminalView& view_storage,
           bool& view_initialized, Framework::Context* context = nullptr)
      : frame(BorrowFrame(frame_storage)),
        view(view_initialized ? view_storage : LoadView()),
        owned_frame(&frame_storage),
        owned_view(&view_storage),
        framework_context(context) {
    view_initialized = true;
    AdoptContextFields();
  }
  ~HostBase() override { Publish(); }
  TerminalFrame& Frame() override { return frame; }
  TerminalTables Tables() override {
    return {VS::Menu::Framework::rowAnimationSteps,
            VS::Menu::Framework::animationIndices,
            VS::Menu::Framework::StatusViewCursorTable()};
  }
  std::optional<TerminalActor> Actor(int slot) override {
    return ActorView(slot);
  }
  std::optional<bool> MenuReady() override {
    if (!Workspace()) {
      return std::nullopt;
    }
    if (framework_context != nullptr) {
      return OnContext([](Framework::Context& context) {
        return Framework::AreMenuRowsIdle(context);
      });
    }
    return Invoke([] { return Framework::AreLiveMenuRowsIdle() != 0; });
  }
  bool Sound(TerminalSound sound) override {
    if (framework_context != nullptr) {
      switch (sound) {
        case TerminalSound::kChange:
          framework_context->host.PlaySound(Framework::MenuSound::kChange);
          break;
        case TerminalSound::kLeave:
          framework_context->host.PlaySound(Framework::MenuSound::kLeave);
          break;
        case TerminalSound::kSelect:
          framework_context->host.PlaySound(Framework::MenuSound::kSelect);
          break;
        case TerminalSound::kInvalid:
          framework_context->host.PlaySound(Framework::MenuSound::kInvalid);
          break;
      }
      return true;
    }
    Invoke([sound] {
      switch (sound) {
        case TerminalSound::kChange:
          Menu::PlayChangeSound();
          break;
        case TerminalSound::kLeave:
          Menu::PlayLeaveSound();
          break;
        case TerminalSound::kSelect:
          Menu::PlaySelectSound();
          break;
        case TerminalSound::kInvalid:
          Menu::PlayInvalidSound();
          break;
      }
    });
    return true;
  }
  std::optional<std::int32_t> Cursor(std::uint32_t animation,
                                     std::int32_t position) override {
    if (!RenderSpace()) {
      return std::nullopt;
    }
    const auto dropped = Render::DroppedLiveUiPacketCount();
    const auto result =
        framework_context != nullptr
            ? OnContext([&](Framework::Context& context) {
                return Framework::DrawCursor(
                    context, animation, static_cast<std::uint32_t>(position));
              })
            : Invoke([&] {
                return Framework::DrawLiveCursor(animation, position);
              });
    if (Render::DroppedLiveUiPacketCount() != dropped) {
      return std::nullopt;
    }
    return result;
  }
  std::optional<int> NextActor(int current, int step) override {
    if (current < 0 || current >= kInspectableActorSlots) {
      return std::nullopt;
    }
    Roster roster;
    return FindNextInspectableActor(roster, current, step);
  }
  std::optional<int> SwitchActor(int request) override {
    const int slot =
        request != 0 ? (request & 15) - 1 : frame.selected_actor - 1;
    if (Stats(slot) == nullptr || !Workspace()) {
      return std::nullopt;
    }
    if (framework_context != nullptr) {
      return OnContext([request](Framework::Context& context) {
        return AnimateOwnedActorSwitch(context, request);
      });
    }
    return Invoke([request] { return LiveAnimateActorSwitch(request); });
  }
  bool BeginVitals(int actor) override {
    if (actor < 0 || actor > kInspectableActorSlots) {
      return false;
    }
    Invoke([actor] { LiveBeginVitalsTransition(actor); });
    return true;
  }
  bool PrimaryStats(int command) override {
    if (framework_context != nullptr) {
      OnContext([command](Framework::Context& context) {
        Framework::UpdateOwnedPrimaryStatPanel(context, command);
      });
      return true;
    }
    Invoke([command] { Framework::UpdateLivePrimaryStatPanel(command); });
    return true;
  }
  bool StatPages(int command) override {
    if (framework_context != nullptr) {
      OnContext([command](Framework::Context& context) {
        Framework::UpdateOwnedEquipmentStatPages(context, command);
      });
      return true;
    }
    Invoke([command] { Framework::UpdateLiveEquipmentStatPages(command); });
    return true;
  }
  bool CommandLabel(Framework::MenuCommand command) override {
    if (framework_context != nullptr) {
      OnContext([command](Framework::Context& context) {
        Framework::SetCommandLabel(context, command);
      });
      return true;
    }
    Invoke([command] { Framework::SetLiveCommandLabel(command); });
    return true;
  }
  bool ClearRows(int except) override {
    if (!Workspace()) {
      return false;
    }
    if (framework_context != nullptr) {
      OnContext([except](Framework::Context& context) {
        Framework::ClearMenuExcept(context, except);
      });
      return true;
    }
    Invoke([except] { Framework::ClearLiveMenuExcept(except); });
    return true;
  }
  bool Information(std::span<const std::uint8_t> text) override {
    const auto bounded = Encoded(text);
    if (bounded.empty() || !Workspace()) {
      return false;
    }
    if (framework_context != nullptr) {
      OnContext([bounded](Framework::Context& context) {
        Framework::SetInformationMessage(context, bounded);
      });
      return true;
    }
    Invoke([bounded] { Framework::SetLiveInformationMessageText(bounded); });
    return true;
  }
  bool HasStatusText(std::string_view id) override {
    const auto* store = Content::DataStore::Get();
    return store && store->SaveText() &&
           store->SaveText()->catalog.Find(id).has_value();
  }
  bool ShowStatusHelp(std::string_view id) override {
    return Nest([&] {
      const auto shown = ShowLiveInformationHelp(id);
      if (!shown) Refuse(shown.error());
      return shown.has_value();
    });
  }

 protected:
  TerminalFrame frame;
  TerminalView view;

  void Publish() {
    StoreFrame(frame);
    StoreView(view);
    if (framework_context != nullptr) {
      framework_context->state.main_menu.cursor_color = frame.cursor_color;
      framework_context->state.control.current_menu = frame.current_menu;
    }
    if (owned_frame != nullptr) {
      *owned_frame = frame;
    }
    if (owned_view != nullptr) {
      *owned_view = view;
    }
  }
  // A call into copied code, between the frame and view's publication and
  // reload.
  template <typename Function>
  auto Invoke(Function&& function) {
    return Nest(std::forward<Function>(function));
  }
  // A call that takes this host's context when it has one; the frame and
  // view are published before it and reborrowed after it.
  template <typename Function>
  auto Nest(Function&& function) {
    Publish();
    if constexpr (std::is_void_v<std::invoke_result_t<Function>>) {
      std::forward<Function>(function)();
      Reload();
    } else {
      auto result = std::forward<Function>(function)();
      Reload();
      return result;
    }
  }
  // A typed framework operation on the screen's context.
  template <typename Function>
  auto OnContext(Function&& function) {
    return Nest([this, &function] {
      return std::forward<Function>(function)(*framework_context);
    });
  }
  TerminalFrame* owned_frame = nullptr;
  TerminalView* owned_view = nullptr;
  Framework::Context* framework_context = nullptr;

 private:
  // The State owns the menu fields the frame carries.
  void AdoptContextFields() {
    if (framework_context != nullptr) {
      frame.cursor_color = framework_context->state.main_menu.cursor_color;
      frame.current_menu = framework_context->state.control.current_menu;
    }
  }
  void Reload() {
    frame = LoadFrame();
    view = LoadView();
    AdoptContextFields();
  }
};
}  // namespace VS::Menu::Status::terminal_live
