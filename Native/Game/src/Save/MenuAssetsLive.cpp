// Hand-maintained (tools/port/owned.csv).
// Live binding for the save screens' asset load (MenuAssets.cpp): the save
// screen assets from the open data store, native sheets and the screens'
// text tables (#62: no disc read, no memory-card resource block).
#include "Save/MenuAssetsLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "Boot/SessionLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/FileFonts.hpp"
#include "Content/MenuImages.hpp"
#include "Content/NativeImage.hpp"
#include "Content/SaveScreenAssets.hpp"
#include "Content/SystemImages.hpp"
#include "Content/TitleImages.hpp"
#include "Core/Diagnostics.hpp"
#include "Menu/FileDisplayArt.hpp"
#include "Menu/FilesLiveState.hpp"
#include "Render/InterfaceArt.hpp"
#include "Render/TextureInstance.hpp"
#include "Save/MemoryCard/GameFilesLive.hpp"
#include "Title/SaveFiles.hpp"
#include "Title/TitleArt.hpp"

namespace VS::Menu::Files {
std::expected<std::shared_ptr<Render::TextureInstance>, std::string>
BindMenuPanel(const Content::NativeImage& image) {
  constexpr auto kWidth = Content::kAreaMapImage.width;
  constexpr auto kInset = (kWidth - Content::kMainMenuImage.width) / 2;
  if (!Content::IsMenuImage(image, Content::kMainMenuImage)) {
    return std::unexpected("invalid main menu image");
  }
  auto panel = std::make_shared<Content::NativeImage>();
  panel->depth = image.depth;
  panel->width = kWidth;
  panel->height = image.height;
  panel->palettes = image.palettes;
  // Both margins sample index zero of this palette, not a fixed color.
  panel->indices.resize(static_cast<std::size_t>(kWidth) * image.height);
  for (std::size_t y = 0; y < image.height; ++y) {
    std::ranges::copy(
        std::span(image.indices).subspan(y * image.width, image.width),
        std::span(panel->indices)
            .subspan(y * kWidth + kInset, image.width)
            .begin());
  }
  auto texture = Render::TextureInstance::Create(std::move(panel));
  if (!texture) return std::unexpected(texture.error());
  return std::make_shared<Render::TextureInstance>(*std::move(texture));
}
}  // namespace VS::Menu::Files

namespace VS::Save::MemoryCard {
namespace {
using Menu::Files::FileDisplayArt;

MenuAssetLoad liveLoad;
// The open screen's assets, and whether its image or text "request" is
// pending: the assets are loaded whole when the screen allocates them, so a
// request is complete as soon as it is made.
struct FileAssets {
  Content::SaveScreenAssets screen;
  Content::VariableFontAdvances advances;
  FileDisplayArt art;
};
std::optional<FileAssets> liveAssets;
bool liveRequestPending = false;
// The store (or no store) whose assets last failed to load; its refusal is
// logged once.
using AssetSource = std::pair<const Content::DataStore*, MenuAssetOwner>;
std::optional<AssetSource> liveRefusedSource;

const char* MisuseName(MenuAssetMisuse misuse) {
  switch (misuse) {
    case MenuAssetMisuse::kAlreadyActive:
      return "begin while a load is active";
    case MenuAssetMisuse::kNotStarted:
      return "step with no load";
    case MenuAssetMisuse::kReleaseWhileLoading:
      return "release while a load is pending";
    case MenuAssetMisuse::kNotLoaded:
      return "release with nothing loaded";
    case MenuAssetMisuse::kAllocationRefused:
      return "save-screen assets refused; retrying on each step";
  }
  return "unknown";
}

std::expected<Content::NativeImage, std::string> TitleImage(
    std::string_view id) {
  const auto* spec = Content::TitleImageById(id);
  if (!spec) return std::unexpected("unknown title file image");
  auto image = Title::StoreTitleImageLoader()(id);
  if (!image) return std::unexpected(image.error());
  if (auto valid = Content::CheckTitleImage(*spec, *image); !valid) {
    return std::unexpected(valid.error());
  }
  return image;
}

std::expected<Render::InterfaceArt, std::string> TitleInterface() {
  using enum Content::SystemImage;
  struct Source {
    Content::SystemImage role;
    std::string_view id;
  };
  constexpr std::array sources{
      Source{kHud, Content::kTitleSaveIcons},
      Source{kMenu, Content::kTitleSaveLabels},
      Source{kPrimaryFont, Content::kTitlePrimaryFont},
      Source{kSecondaryFont, Content::kTitleSecondaryFont},
      Source{kDebugFont, "image.title.debug-font"}};
  Content::BattleImages images;
  for (const auto& source : sources) {
    auto image = TitleImage(source.id);
    if (!image) return std::unexpected(image.error());
    images.images.at(static_cast<std::size_t>(source.role)) = *std::move(image);
  }
  return Render::InterfaceArt::Create(images);
}

std::expected<FileDisplayArt, std::string> BindArt(
    MenuAssetOwner owner, const Content::SaveScreenAssets& assets) {
  FileDisplayArt art;
  auto image = std::make_shared<Content::NativeImage>(assets.image);
  image->palettes.clear();
  for (const auto& row : assets.location_palettes) {
    image->palettes.emplace_back(row.begin(), row.end());
  }
  auto locations = Render::TextureInstance::Create(std::move(image));
  if (!locations) return std::unexpected(locations.error());
  art.locations =
      std::make_shared<Render::TextureInstance>(*std::move(locations));
  const bool title = owner == MenuAssetOwner::kTitle;
  auto background = title ? TitleImage("image.title.save-menu-background")
                          : Content::LoadLiveMenuImage(Content::kMainMenuImage);
  if (!background) return std::unexpected(background.error());
  auto panel = Menu::Files::BindMenuPanel(*background);
  if (!panel) return std::unexpected(panel.error());
  art.background = *std::move(panel);
  if (title) {
    auto icons = TitleInterface();
    if (!icons) return std::unexpected(icons.error());
    art.title = *std::move(icons);
  }
  return art;
}

// The save-screen assets of the open data store, or none (logged once per
// store and screen) when it has none or they are invalid.
std::optional<FileAssets> LoadAssets(MenuAssetOwner owner) {
  const Content::DataStore* const store = Content::DataStore::Get();
  const AssetSource source{store, owner};
  if (source == liveRefusedSource) return std::nullopt;
  if (store == nullptr || store->Conversions() == nullptr ||
      !store->SaveText()) {
    VS::Core::Errorf("save.assets",
                     "Save-screen assets: no open converted data store");
    liveRefusedSource = source;
    return std::nullopt;
  }
  auto assets = Content::LoadSaveScreenAssets(
      store->Root(), *store->Conversions(), &store->SaveText()->catalog);
  if (!assets) {
    VS::Core::Errorf("save.assets", "Save-screen assets: %s",
                     assets.error().c_str());
    liveRefusedSource = source;
    return std::nullopt;
  }
  const auto& font = owner == MenuAssetOwner::kTitle ? Content::kTitleFileFont
                                                     : Content::kDataFileFont;
  const auto advances =
      Content::LoadVariableFont(store->Root(), *store->Conversions(), font);
  if (!advances) {
    VS::Core::Errorf("save.assets", "File font: %s", advances.error().c_str());
    liveRefusedSource = source;
    return std::nullopt;
  }
  auto art = BindArt(owner, *assets);
  if (!art) {
    VS::Core::Errorf("save.assets", "File artwork: %s", art.error().c_str());
    liveRefusedSource = source;
    return std::nullopt;
  }
  return FileAssets{std::move(*assets), *advances, *std::move(art)};
}

class LiveMenuAssets final : public MenuAssetHost {
 public:
  bool AllocateAssets(MenuAssetOwner owner) override {
    auto assets = LoadAssets(owner);
    // #301: refused assets derive no views.
    if (!assets) return false;
    liveRefusedSource.reset();
    liveAssets = std::move(*assets);
    if (owner == MenuAssetOwner::kDataMenu) {
      VS::Menu::Files::dataMessages = &liveAssets->screen.messages;
    } else {
      VS::Title::fileMessages = &liveAssets->screen.messages;
    }
    // The PS1 card adapter's workspace starts empty with each screen.
    ResetLiveCardWorkspace();
    return true;
  }
  void FreeAssets() override {
    liveAssets.reset();
    liveRequestPending = false;
    CloseLiveCardWorkspace();
    // #300: no view may outlive the assets it points into.
    VS::Menu::Files::dataMessages = nullptr;
    VS::Title::fileMessages = nullptr;
    VS::Menu::Files::memoryCardMessage.reset();
    VS::Title::memoryCardMessage.reset();
  }
  void RequestImage() override { liveRequestPending = liveAssets.has_value(); }
  void RequestText() override { liveRequestPending = liveAssets.has_value(); }
  bool RequestLoaded() const override { return liveRequestPending; }
  void ReleaseRequest() override { liveRequestPending = false; }
  void SetSoftResetEnabled(bool enabled) override {
    VS::Boot::SetSoftResetEnabledLive(enabled ? 1 : 0);
  }
  void ReportMisuse(MenuAssetMisuse misuse) override {
    VS::Core::Errorf("save.assets", "Save-screen assets: %s (phase %d)",
                     MisuseName(misuse), static_cast<int>(liveLoad.phase));
  }
};
}  // namespace

int StepLiveMenuResources(int init) {
  LiveMenuAssets host;
  return InitializeMenuResourcesStep(liveLoad, host, init != 0) ? 1 : 0;
}

void ReleaseLiveMenuResources() {
  LiveMenuAssets host;
  ReleaseMenuResources(liveLoad, host);
}

int StepLiveTitleResources(int init) {
  LiveMenuAssets host;
  return InitializeResourcesStep(liveLoad, host, init != 0) ? 1 : 0;
}

void ReleaseLiveTitleResources() {
  LiveMenuAssets host;
  ReleaseResources(liveLoad, host);
}

MenuAssetPhase LiveMenuAssetPhase() { return liveLoad.phase; }

const Content::SaveScreenAssets* LiveSaveScreenAssets() {
  return liveAssets ? &liveAssets->screen : nullptr;
}

const FileDisplayArt* LiveFileArt() {
  return liveAssets ? &liveAssets->art : nullptr;
}

std::span<const std::uint16_t> LiveFileGlyphAdvances() {
  if (!liveAssets) return {};
  return std::span(liveAssets->advances).first(Content::kFileFontSlots);
}
}  // namespace VS::Save::MemoryCard
