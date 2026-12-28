#pragma once

#include <memory>
#include <stdexcept>
#include <utility>

#include "Content/DiscQueue.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Render/TextureInstance.hpp"

namespace menu_session_tests {

// Restores the session's menu control and borrowed request view.
class SavedMenuControl {
 public:
  SavedMenuControl() = default;
  SavedMenuControl(const SavedMenuControl&) = delete;
  SavedMenuControl& operator=(const SavedMenuControl&) = delete;
  ~SavedMenuControl() {
    VS::Menu::Framework::SessionState().control = control_;
    VS::Menu::Framework::MenuOverlayRequest() = request_;
  }

 private:
  VS::Menu::Framework::MenuControl control_ =
      VS::Menu::Framework::SessionState().control;
  VS::Content::DiscQueueSlot* request_ =
      VS::Menu::Framework::MenuOverlayRequest();
};

// Restores the session's State and borrowed request view.
class SavedMenuState {
 public:
  SavedMenuState() = default;
  SavedMenuState(const SavedMenuState&) = delete;
  SavedMenuState& operator=(const SavedMenuState&) = delete;
  ~SavedMenuState() {
    VS::Menu::Framework::SessionState() = std::move(state_);
    VS::Menu::Framework::MenuOverlayRequest() = request_;
  }

 private:
  VS::Menu::Framework::State state_ = VS::Menu::Framework::SessionState();
  VS::Content::DiscQueueSlot* request_ =
      VS::Menu::Framework::MenuOverlayRequest();
};

// Closes the session's menu control and forgets its menu overlay read.
inline void ClearMenuControl() {
  VS::Menu::Framework::SessionState().control = {};
  VS::Menu::Framework::WithLiveContext(
      [](VS::Menu::Framework::Context& ctx) { ctx.host.ForgetOverlayLoad(); });
}

inline void BindMenuBackdrop() {
  namespace fw = VS::Menu::Framework;
  fw::WithLiveContext([](fw::Context& ctx) {
    const auto* background = ctx.host.AcquireBackground();
    if (!background || !ctx.host.BindBackground(*background) ||
        !ctx.host.ReleaseBackgroundBuffer()) {
      throw std::runtime_error("menu fixture failed to bind its backdrop");
    }
  });
}

inline std::shared_ptr<const VS::Render::TextureInstance> TestBackdrop() {
  auto image = std::make_shared<VS::Content::NativeImage>();
  image->depth = VS::Content::ImageDepth::kIndexed8;
  image->width = 320;
  image->height = 240;
  image->indices.assign(std::size_t{320} * 240, 1);
  image->palettes.emplace_back(256, 0x801F);
  auto texture = VS::Render::TextureInstance::Create(std::move(image));
  if (!texture) throw std::runtime_error(texture.error());
  return std::make_shared<VS::Render::TextureInstance>(*std::move(texture));
}

// Restores the session's borrowed workspace views and owned background.
class SavedWorkspace {
 public:
  SavedWorkspace() = default;
  SavedWorkspace(const SavedWorkspace&) = delete;
  SavedWorkspace& operator=(const SavedWorkspace&) = delete;
  ~SavedWorkspace() {
    VS::Menu::Framework::SessionWorkspace() = std::move(workspace_);
  }

 private:
  VS::Menu::Framework::Workspace workspace_ =
      VS::Menu::Framework::SessionWorkspace();
};

}  // namespace menu_session_tests
