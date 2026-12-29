#pragma once

#include <expected>
#include <memory>
#include <optional>
#include <string>

#include "Content/NativeImage.hpp"
#include "Render/InterfaceArt.hpp"
#include "Render/TextureInstance.hpp"

namespace VS::Menu::Files {
struct FileDisplayArt {
  std::shared_ptr<const Render::TextureInstance> locations;
  std::shared_ptr<const Render::TextureInstance> background;
  std::optional<Render::InterfaceArt> title;
};

using MenuPanel = std::shared_ptr<Render::TextureInstance>;
[[nodiscard]] std::expected<MenuPanel, std::string> BindMenuPanel(
    const Content::NativeImage& image);
}  // namespace VS::Menu::Files
