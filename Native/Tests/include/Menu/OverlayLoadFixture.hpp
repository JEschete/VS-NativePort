#pragma once

#include <cstdint>
#include <stdexcept>

#include "Content/CdDriveLive.hpp"
#include "Content/DiscQueue.hpp"
#include "Menu/EquipmentDetailControllersLiveFixture.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/MenuSessionRestore.hpp"

namespace menu_overlay_tests {

struct Load {
  menu_session_tests::SavedMenuControl saved_control;
  equipment_detail_tests::ValueRestore<
      decltype(VS::Menu::Framework::SessionState().loaded_sub_menu)>
      saved_loaded{VS::Menu::Framework::SessionState().loaded_sub_menu};
  equipment_detail_tests::ValueRestore<
      decltype(VS::Menu::Framework::SessionState().opened_without_main_menu)>
      saved_without_main{
          VS::Menu::Framework::SessionState().opened_without_main_menu};
  equipment_detail_tests::ValueRestore<
      decltype(VS::Menu::Framework::SessionState().shortcut_invoked)>
      saved_shortcut{VS::Menu::Framework::SessionState().shortcut_invoked};
  equipment_detail_tests::ValueRestore<
      decltype(VS::Menu::Framework::SessionWorkspace().background)>
      saved_background{VS::Menu::Framework::SessionWorkspace().background};
  equipment_detail_tests::ValueRestore<
      decltype(VS::Menu::Framework::SessionWorkspace().backdrop)>
      saved_backdrop{VS::Menu::Framework::SessionWorkspace().backdrop};
  VS::Content::DiscQueueSlot* request;
  std::uint64_t generation = 0;
  int submenu;

  Load(int menu, VS::Content::DiscFile file)
      : request(VS::Menu::Framework::BeginLiveMenuImageRead(
            menu == 0 ? VS::Menu::Framework::MenuImageKind::kMainMenu
                      : VS::Menu::Framework::MenuImageKind::kSubmenu,
            {.sector = file.lba, .bytes = file.size})),
        submenu(menu) {
    if (request == nullptr) {
      throw std::runtime_error("overlay fixture could not own a disc request");
    }
    generation = VS::Content::LiveDiscRequestGeneration(request);
    VS::Menu::Framework::SessionState().loaded_sub_menu =
        static_cast<signed char>(menu);
    VS::Menu::Framework::SessionState().shortcut_invoked = 0;
    VS::Menu::Framework::SessionState().opened_without_main_menu = 1;
    VS::Menu::Framework::SessionWorkspace().background = {};
    VS::Menu::Framework::SessionState().control.loading = 1;
  }
  ~Load() {
    if (VS::Menu::Framework::MenuOverlayRequest() == request &&
        VS::Content::LiveDiscRequestGeneration(request) == generation) {
      VS::Menu::Framework::WithLiveContext(
          [](VS::Menu::Framework::Context& ctx) {
            ctx.host.ForgetOverlayLoad();
          });
    }
  }
  int Poll() const { return VS::Menu::Framework::LoadLiveMenuOverlay(submenu); }
  int Complete() {
    if (VS::Content::LiveDiscRequestGeneration(request) != generation) {
      throw std::runtime_error("overlay fixture lost its owned read");
    }
    VS::Content::CancelLiveDiscRequest(request);
    request->state = VS::Content::DiscRequestState::kLoaded;
    return Poll();
  }
};

}  // namespace menu_overlay_tests
