// Hand-maintained (tools/port/owned.csv).
// Live binding for the manual's screen and help pages (ManualScreen.cpp):
// MENUE.PRG's statics, the menu framework, the HUD, the game heap, the disc
// queue, the display state, the buttons and the frame's ordering table.
#include "Menu/ManualScreenLive.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "Audio/SfxLive.hpp"
#include "Battle/Hud.hpp"
#include "Battle/HudStateLive.hpp"
#include "Content/CdDriveLive.hpp"
#include "Content/DiscQueue.hpp"
#include "Core/Log.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Field/Manual.hpp"
#include "Field/RoomRenderingLive.hpp"
#include "Input/ControllerLiveState.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Manual.hpp"
#include "Menu/ManualIllustrationLive.hpp"
#include "Menu/ManualPageLive.hpp"
#include "Menu/ManualScreen.hpp"
#include "Menu/ManualTopics.hpp"
#include "Menu/ManualTopicsLive.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/TexturePagesLive.hpp"
#include "Render/UiPacketsLive.hpp"

namespace VS::Menu::manual {
namespace {
static_assert(kHelpFileLoaded ==
              std::to_underlying(VS::Content::DiscRequestState::kLoaded));
static_assert(kHelpFileFailed ==
              std::to_underlying(VS::Content::DiscRequestState::kError));
static_assert(kNoMenuItem == Framework::kNoRow);
static_assert(VS::Field::kManualScrollPositionCount ==
              std::size_t{kTopicCount});

constexpr std::uint32_t kRefusalLogLimit = 16;
constexpr std::uint32_t kRefusalLogInterval = 1024;
// D_800F4EE8.cursorMemories: the manual's list cursor row and first row.
constexpr std::size_t kCursorRowMemory = 4;
constexpr std::size_t kCursorScrollMemory = 5;
std::uint64_t refusals = 0;

void RefuseLive(std::string_view reason) {
  ++refusals;
  if (refusals <= kRefusalLogLimit || refusals % kRefusalLogInterval == 0) {
    VS::Core::LogWarn("menu.manual", "{} (refusal {})", reason, refusals);
  }
}

// With a framework context the host acts on the context's State. Without one
// it uses the Live entries.
class LiveScreenHost final : public ScreenHost {
 public:
  LiveScreenHost(Screen& screen, LiveResources& resources,
                 Framework::Context* framework = nullptr)
      : screen_(screen), resources_(resources), framework_(framework) {}

  void ClearMenuExcept(std::int32_t row) override {
    if (framework_ != nullptr) {
      Framework::ClearMenuExcept(*framework_, row);
      return;
    }
    Framework::ClearLiveMenuExcept(row);
  }
  [[nodiscard]] std::int32_t MenuRowsIdle() override {
    if (framework_ != nullptr) {
      return Framework::AreMenuRowsIdle(*framework_) ? 1 : 0;
    }
    return Framework::AreLiveMenuRowsIdle();
  }
  void SetBackgroundFade(std::int32_t fade) override {
    if (framework_ != nullptr) {
      Framework::SetBackgroundFade(*framework_, fade);
      return;
    }
    Framework::SetLiveBackgroundFade(fade);
  }
  [[nodiscard]] std::int32_t InitializeHelp() override {
    if (framework_ != nullptr) {
      return LiveInitOwnedHelpState(*framework_, screen_, resources_);
    }
    return LiveInitOwnedHelpState(screen_, resources_);
  }
  [[nodiscard]] std::int32_t UpdateHelpPages() override {
    if (framework_ != nullptr) {
      return LiveUpdateOwnedHelpPages(*framework_, screen_, resources_);
    }
    return LiveUpdateOwnedHelpPages(screen_, resources_);
  }
  void SetFieldRenderingEnabled(std::int32_t enabled) override {
    VS::Field::LiveSetFieldRenderingEnabled(enabled);
  }
  void SetHudHidden(std::int32_t hidden) override {
    VS::Battle::SetLiveHudHidden(hidden);
  }
  void SetHudSlideOffset(std::int32_t offset) override {
    VS::Battle::hudSlideOffset = offset;
  }
  void SetBackgroundPriority(std::int32_t layer,
                             std::int32_t brightness) override {
    if (framework_ != nullptr) {
      Framework::SetBackgroundPriority(*framework_, layer, brightness);
      return;
    }
    Framework::SetLiveBackgroundPriority(layer, brightness);
  }
  void SetMenuCommand(Framework::MenuCommand command) override {
    if (framework_ != nullptr) {
      Framework::SetCommandLabel(*framework_, command);
      return;
    }
    Framework::SetLiveCommandLabel(command);
  }
  [[nodiscard]] std::int32_t BackgroundFadeStep() const override {
    if (framework_ != nullptr) {
      return framework_->state.main_menu.background_fade_step;
    }
    return VS::Menu::Framework::SessionState().main_menu.background_fade_step;
  }
  void SetCurrentMenu(std::int32_t menu) override {
    Control().current_menu = static_cast<std::uint8_t>(menu);
  }
  void RevealMenu() override {
    if (framework_ != nullptr) {
      framework_->state.main_menu.hide_menu = 0;
      return;
    }
    VS::Menu::Framework::SessionState().main_menu.hide_menu = 0;
  }

 private:
  [[nodiscard]] Framework::MenuControl& Control() const {
    if (framework_ != nullptr) {
      return framework_->state.control;
    }
    return VS::Menu::Framework::SessionState().control;
  }

  Screen& screen_;
  LiveResources& resources_;
  Framework::Context* framework_;
};

[[nodiscard]] HelpPagesState LoadHelpState() {
  return {.step = showMenuState,
          .scroll = scrollPosition,
          .line_count = totalLineCount,
          .arrow_frame = pageArrowAnimState,
          .load_counter = helpPageLoadCounter};
}

void StoreHelpState(const HelpPagesState& state) {
  showMenuState = state.step;
  scrollPosition = state.scroll;
  totalLineCount = state.line_count;
  pageArrowAnimState = state.arrow_frame;
  helpPageLoadCounter = state.load_counter;
}

void LoadCompatibilityResources(LiveResources& resources) {
  resources.help_text = helpText;
  resources.help_assets = helpAssets;
  resources.help_text_request = helpTextCdQueue;
  resources.help_assets_request = helpAssetsCdQueue;
}

void StoreCompatibilityResources(const LiveResources& resources) {
  helpText = resources.help_text;
  helpAssets = resources.help_assets;
  helpTextCdQueue = resources.help_text_request;
  helpAssetsCdQueue = resources.help_assets_request;
}

// The registered MENUE entries' screen and resources, which last while
// MENUE.PRG stays loaded; its reload releases the resources.
struct CompatibilityState {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMenuE};
  Screen screen;
  LiveResources resources;

  void Release() {
    if (!LiveCleanupOwnedResources(screen, resources)) {
      VS::Core::LogError("menu.manual",
                         "compatibility resource cleanup refused on reload");
      std::abort();
    }
    StoreCompatibilityResources(resources);
  }
};

[[nodiscard]] CompatibilityState& Compatibility() {
  return Framework::ProgramState<CompatibilityState>();
}

[[nodiscard]] void* HelpBuffer(const LiveResources& resources, HelpFile file) {
  return file == HelpFile::kText ? static_cast<void*>(resources.help_text)
                                 : static_cast<void*>(resources.help_assets);
}

void SetHelpBuffer(LiveResources& resources, HelpFile file, void* buffer) {
  if (file == HelpFile::kText) {
    resources.help_text = static_cast<std::int32_t*>(buffer);
  } else {
    resources.help_assets = static_cast<std::uint32_t*>(buffer);
  }
}

[[nodiscard]] VS::Content::DiscQueueSlot*& HelpRequest(LiveResources& resources,
                                                       HelpFile file) {
  return file == HelpFile::kText ? resources.help_text_request
                                 : resources.help_assets_request;
}

// _helpFileCdFiles[topic * 2 + file]; the core checks the topic.
[[nodiscard]] const VS::Content::DiscFile& HelpFileOf(HelpFile file,
                                                      std::int32_t topic) {
  const auto index = (static_cast<std::size_t>(topic) * kHelpFilesPerTopic) +
                     static_cast<std::size_t>(file);
  return kHelpFileCdFiles[index];
}

// The asset buffer's bytes, or nothing when it is missing or not a live
// game heap payload.
[[nodiscard]] std::optional<std::size_t> HelpAssetBytes(
    const LiveResources& resources) {
  if (resources.help_assets == nullptr) {
    return std::nullopt;
  }
  const auto capacity =
      Core::Memory::LivePayloadCapacity(resources.help_assets);
  if (!capacity) {
    return std::nullopt;
  }
  return *capacity;
}

class LiveHelpPagesHost final : public HelpPagesHost {
 public:
  LiveHelpPagesHost(Framework::Context& framework, const HelpPagesState& state,
                    LiveResources& resources,
                    TopicMenuState* topic_menu = nullptr)
      : framework_(framework),
        state_(state),
        resources_(resources),
        topic_menu_(topic_menu) {}

  // The other manual bindings read the help page statics.
  void Publish() const { StoreHelpState(state_); }

  [[nodiscard]] std::uint8_t CursorMemorySetting() const override {
    return static_cast<std::uint8_t>(VS::Input::settings.cursor_memory);
  }
  void ClearDisplayState() override { VS::Field::manualDisplayState = {}; }
  void ReserveTexturePages(std::uint32_t first, std::uint32_t count,
                           std::int32_t owner) override {
    static_cast<void>(Render::ReserveLiveTexturePageRange(first, count, owner));
  }
  void RetireTexturePages(std::uint32_t first, std::uint32_t count,
                          std::int32_t owner) override {
    static_cast<void>(Render::RetireLiveTexturePageRange(first, count, owner));
  }
  void SetBackgroundPriority(std::int32_t layer,
                             std::int32_t brightness) override {
    Framework::SetBackgroundPriority(framework_, layer, brightness);
  }
  void InitializeInformationBox() override {
    Framework::InitializeInformationBox(framework_);
  }
  void DismissInformationBox() override {
    Framework::DismissInformationBox(framework_);
  }
  [[nodiscard]] std::int32_t UpdateTopicMenu(std::int32_t init) override {
    Publish();
    if (topic_menu_ != nullptr) {
      return LiveUpdateOwnedTopicMenu(framework_, *topic_menu_, init);
    }
    return LiveUpdateCompatibilityTopicMenu(framework_, init);
  }
  [[nodiscard]] TopicCursor TopicMenuCursor() const override {
    return {.row = VS::Menu::Framework::SessionMenuMemory()
                       .cursor_memories[kCursorRowMemory],
            .scroll = VS::Menu::Framework::SessionMenuMemory()
                          .cursor_memories[kCursorScrollMemory]};
  }
  [[nodiscard]] std::uint16_t CurrentManual() const override {
    return VS::Field::manualDisplayState.current_manual;
  }
  void SetCurrentManual(std::uint16_t manual) override {
    VS::Field::manualDisplayState.current_manual = manual;
  }
  [[nodiscard]] std::uint16_t ScrollMemory(std::size_t topic) const override {
    return VS::Field::manualDisplayState.scroll_positions[topic];
  }
  void SetScrollMemory(std::size_t topic, std::uint16_t scroll) override {
    VS::Field::manualDisplayState.scroll_positions[topic] = scroll;
  }
  [[nodiscard]] bool HelpBufferHeld(HelpFile file) const override {
    return HelpBuffer(resources_, file) != nullptr;
  }
  void FreeHelpBuffer(HelpFile file) override {
    Core::Memory::FreeLiveFromHighEnd(HelpBuffer(resources_, file));
  }
  void ForgetHelpBuffer(HelpFile file) override {
    SetHelpBuffer(resources_, file, nullptr);
  }
  void AllocateHelpBuffer(HelpFile file, std::int32_t topic) override {
    const auto bytes = static_cast<std::uint32_t>(HelpFileOf(file, topic).size);
    SetHelpBuffer(resources_, file,
                  Core::Memory::AllocateLiveFromHighEnd(bytes));
  }
  // A full queue reads the file at once (#282), as the other copied callers
  // do.
  void RequestHelpFile(HelpFile file, std::int32_t topic) override {
    const VS::Content::DiscFile& disc_file = HelpFileOf(file, topic);
    VS::Content::DiscQueueSlot*& request = HelpRequest(resources_, file);
    request = Content::AllocateLiveDiscRequest(&disc_file);
    if (request != nullptr) {
      Content::EnqueueLiveDiscRequest(request, HelpBuffer(resources_, file));
    } else {
      request = Content::CompleteLiveRefusedDiscRequest(
          &disc_file, HelpBuffer(resources_, file));
    }
  }
  // A missing request can never load, so it reads as failed and the core
  // returns to the topic list.
  [[nodiscard]] std::int16_t HelpFileState(HelpFile file) const override {
    const VS::Content::DiscQueueSlot* const request =
        HelpRequest(resources_, file);
    if (request == nullptr) {
      RefuseLive("Manual help file has no disc request");
      return std::to_underlying(VS::Content::DiscRequestState::kError);
    }
    return std::to_underlying(request->state);
  }
  // The original keeps the released request's pointer; nothing reads it
  // before the next request replaces it, so the binding drops it.
  void ReleaseHelpFile(HelpFile file) override {
    VS::Content::DiscQueueSlot*& request = HelpRequest(resources_, file);
    Content::ReleaseLiveDiscRequest(request);
    request = nullptr;
  }
  void CancelHelpFile(HelpFile file) override {
    void* const buffer = HelpBuffer(resources_, file);
    if (buffer == nullptr) {
      return;
    }
    const auto bytes = Core::Memory::LivePayloadCapacity(buffer);
    if (!bytes || *bytes == 0 ||
        !Content::CancelLiveDiscWrites(
            {static_cast<std::byte*>(buffer), *bytes})) {
      RefuseLive("Manual help read could not be cancelled");
    }
  }
  [[nodiscard]] std::optional<HelpAssetHeader> HelpAssets() const override {
    const std::optional<std::size_t> bytes = HelpAssetBytes(resources_);
    if (!bytes || *bytes < kHelpAssetHeaderBytes) {
      return std::nullopt;
    }
    HelpAssetHeader header;
    std::memcpy(&header.sprite_tiles, resources_.help_assets,
                sizeof header.sprite_tiles);
    std::memcpy(&header.cluts,
                reinterpret_cast<const std::byte*>(resources_.help_assets) +
                    sizeof header.sprite_tiles,
                sizeof header.cluts);
    return header;
  }
  void UploadSpriteTiles(std::uint32_t byte_offset,
                         std::uint32_t count) override {
    if (std::uint32_t* const first = AssetsAt(byte_offset); first != nullptr) {
      LiveUploadSpriteTiles(first, static_cast<int>(count));
    }
  }
  void UploadCluts(std::uint32_t byte_offset, std::uint32_t count) override {
    if (std::uint32_t* const first = AssetsAt(byte_offset); first != nullptr) {
      LiveUploadCluts(first, static_cast<int>(count));
    }
  }
  void InitTextBox(const TextBoxPlacement& placement) override {
    Menu::InitLiveTextBox(placement.id, placement.flags, placement.x,
                          placement.y, placement.chars_per_line,
                          placement.line_count, placement.center_x,
                          placement.center_y);
  }
  void HideTextBox(std::int32_t id) override {
    TextBoxState* const box = Menu::LiveTextBox(id);
    if (box == nullptr) {
      RefuseLive("Manual page text box is missing");
      return;
    }
    box->state = 0;
  }
  [[nodiscard]] std::int32_t LastPageLineOffset() override {
    return LiveLastOwnedPageLineOffset(resources_);
  }
  [[nodiscard]] std::uint32_t PressedButtons() const override {
    return VS::Input::buttonsPressed;
  }
  [[nodiscard]] std::uint32_t PreviousButtons() const override {
    return static_cast<std::uint32_t>(VS::Input::previousButtons);
  }
  [[nodiscard]] std::uint32_t RepeatedButtons() const override {
    return static_cast<std::uint32_t>(VS::Input::buttonRepeat);
  }
  void PlaySfx(std::int32_t group, std::int32_t effect) override {
    Audio::LivePlaySfxCentered(group, effect);
  }
  void DrawButtonIcon(Framework::ButtonIcon button, std::int32_t x,
                      std::int32_t y, std::int32_t layer) override {
    if (OrderingEntry(layer) != nullptr) {
      Framework::DrawButtonIcon(
          framework_, button, x, y,
          {.base = Framework::LayerBase::kScene, .slot = layer});
    }
  }
  void DrawText(std::string_view text, std::int32_t xy, std::int32_t color,
                std::int32_t layer) override {
    if (std::uint32_t* const entry = OrderingEntry(layer); entry != nullptr) {
      const std::string terminated(text);
      Render::DrawLiveCompactTextColor(terminated.c_str(), xy, color, entry);
    }
  }
  void DrawControlsBackground(const ScreenRect& rect) override {
    Publish();
    LiveDrawControlsBackground(rect.x, rect.y, rect.w, rect.h);
  }
  void DrawPageBackground(const ScreenRect& rect, std::int32_t color) override {
    Publish();
    LiveDrawPageBackground(rect.x, rect.y, rect.w, rect.h, color);
  }
  void DrawUpperScrollFade() override {
    Publish();
    LiveDrawUpperScrollFade();
  }
  void DrawLowerScrollFade() override {
    Publish();
    LiveDrawLowerScrollFade();
  }
  void DrawPageContent() override {
    Publish();
    LiveDrawOwnedPageContent(resources_.help_text);
  }
  void CopyPageText() override {
    LiveCopyOwnedPageText(resources_, state_.scroll);
  }
  void Refuse(std::string_view reason) override { RefuseLive(reason); }

 private:
  // The original's scratch[1] + layer: the frame's scene ordering table.
  [[nodiscard]] static std::uint32_t* OrderingEntry(std::int32_t layer) {
    std::uint32_t* const entry =
        Render::LiveFrameOrderingEntry(Render::LiveOrderingBase::kScene, layer);
    if (entry == nullptr) {
      RefuseLive("Manual controls have no frame ordering table");
    }
    return entry;
  }

  // The asset buffer at `byte_offset`, which must lie inside it; the
  // uploads check their counts against the rest of it.
  [[nodiscard]] std::uint32_t* AssetsAt(std::uint32_t byte_offset) const {
    const std::optional<std::size_t> bytes = HelpAssetBytes(resources_);
    if (!bytes || byte_offset >= *bytes) {
      RefuseLive("Manual help upload starts past its asset buffer");
      return nullptr;
    }
    return reinterpret_cast<std::uint32_t*>(
        reinterpret_cast<std::byte*>(resources_.help_assets) + byte_offset);
  }

  Framework::Context& framework_;
  const HelpPagesState& state_;
  LiveResources& resources_;
  TopicMenuState* topic_menu_;
};
}  // namespace

// decomp: MENUE.PRG func_80102E9C (src/MENU/MENUE.PRG/494.c:138), 0x80102E9C
void LiveClearMenuExceptRow8() {
  Screen screen;
  LiveResources resources;
  LiveScreenHost host(screen, resources);
  ClearMenuExceptRow8(host);
}

// decomp: MENUE.PRG menuReady (src/MENU/MENUE.PRG/494.c:140; was _menuReady),
// 0x80102EBC
void LivePollMenuReady() {
  Screen screen;
  LiveResources resources;
  LiveScreenHost host(screen, resources);
  PollMenuReady(host);
}

// decomp: MENUE.PRG vs_menuE_exec (src/MENU/MENUE.PRG/494.c:148), 0x80102EDC
int LiveUpdateScreen(std::uint8_t* state) {
  if (state == nullptr) {
    RefuseLive("Manual screen step is null");
    return 0;
  }
  Screen& screen = Compatibility().screen;
  screen.step = *state;
  const int result = LiveUpdateOwnedScreen(screen);
  *state = screen.step;
  return result;
}

int LiveUpdateOwnedScreen(Screen& screen) {
  LoadCompatibilityResources(Compatibility().resources);
  const int result = LiveUpdateOwnedScreen(screen, Compatibility().resources);
  StoreCompatibilityResources(Compatibility().resources);
  return result;
}

int LiveUpdateOwnedScreen(Screen& screen, LiveResources& resources) {
  LiveScreenHost host(screen, resources);
  return UpdateScreen(host, screen.step, screen.state);
}

int LiveUpdateOwnedScreen(Framework::Context& framework, Screen& screen,
                          LiveResources& resources) {
  LiveScreenHost host(screen, resources, &framework);
  return UpdateScreen(host, screen.step, screen.state);
}

// decomp: MENUE.PRG initMenuState (src/MENU/MENUE.PRG/494.c:225; was
// _initMenuState), 0x801030A4
int LiveInitOwnedHelpState(HelpPagesState& state) {
  return Framework::WithLiveContext([&state](Framework::Context& framework) {
    LoadCompatibilityResources(Compatibility().resources);
    LiveHelpPagesHost host(framework, state, Compatibility().resources);
    const std::int32_t result = InitHelpState(host, state);
    StoreHelpState(state);
    StoreCompatibilityResources(Compatibility().resources);
    return result;
  });
}

int LiveInitOwnedHelpState(Screen& screen) {
  LoadCompatibilityResources(Compatibility().resources);
  const int result = LiveInitOwnedHelpState(screen, Compatibility().resources);
  StoreCompatibilityResources(Compatibility().resources);
  return result;
}

int LiveInitOwnedHelpState(Screen& screen, LiveResources& resources) {
  return Framework::WithLiveContext([&](Framework::Context& framework) {
    return LiveInitOwnedHelpState(framework, screen, resources);
  });
}

int LiveInitOwnedHelpState(Framework::Context& framework, Screen& screen,
                           LiveResources& resources) {
  LiveHelpPagesHost host(framework, screen.help_pages, resources,
                         &screen.topic_menu);
  const std::int32_t result = InitHelpState(host, screen.help_pages);
  StoreHelpState(screen.help_pages);
  return result;
}

int LiveInitHelpState() {
  HelpPagesState state = LoadHelpState();
  return LiveInitOwnedHelpState(state);
}

// decomp: MENUE.PRG showMenu (src/MENU/MENUE.PRG/494.c:251; was _showMenu),
// 0x80103110
int LiveUpdateOwnedHelpPages(HelpPagesState& state) {
  return Framework::WithLiveContext([&state](Framework::Context& framework) {
    LoadCompatibilityResources(Compatibility().resources);
    LiveHelpPagesHost host(framework, state, Compatibility().resources);
    const std::int32_t result = UpdateHelpPages(host, state);
    StoreHelpState(state);
    StoreCompatibilityResources(Compatibility().resources);
    return result;
  });
}

int LiveUpdateOwnedHelpPages(Screen& screen) {
  LoadCompatibilityResources(Compatibility().resources);
  const int result =
      LiveUpdateOwnedHelpPages(screen, Compatibility().resources);
  StoreCompatibilityResources(Compatibility().resources);
  return result;
}

int LiveUpdateOwnedHelpPages(Screen& screen, LiveResources& resources) {
  return Framework::WithLiveContext([&](Framework::Context& framework) {
    return LiveUpdateOwnedHelpPages(framework, screen, resources);
  });
}

int LiveUpdateOwnedHelpPages(Framework::Context& framework, Screen& screen,
                             LiveResources& resources) {
  LiveHelpPagesHost host(framework, screen.help_pages, resources,
                         &screen.topic_menu);
  const std::int32_t result = UpdateHelpPages(host, screen.help_pages);
  StoreHelpState(screen.help_pages);
  return result;
}

int LiveUpdateHelpPages() {
  HelpPagesState state = LoadHelpState();
  return LiveUpdateOwnedHelpPages(state);
}

bool LiveCleanupOwnedResources(Screen& screen, LiveResources& resources) {
  auto& pages = Render::LiveTexturePages();
  bool owns_texture_pages = true;
  for (std::size_t offset = 0; offset < kHelpTexturePageCount; ++offset) {
    const auto& page = pages[kHelpTexturePage + offset];
    if (page.state != Render::TexturePageState::kOwned ||
        page.owner != kHelpTexturePageOwner) {
      owns_texture_pages = false;
      break;
    }
  }

  const bool has_resources =
      resources.help_text != nullptr || resources.help_assets != nullptr ||
      resources.help_text_request != nullptr ||
      resources.help_assets_request != nullptr || owns_texture_pages;
  if (!has_resources) {
    return true;
  }
  const bool touch_ui = screen.step != kScreenClosed || owns_texture_pages;

  for (const HelpFile file : {HelpFile::kText, HelpFile::kAssets}) {
    void* const buffer = HelpBuffer(resources, file);
    VS::Content::DiscQueueSlot* const request = HelpRequest(resources, file);
    bool live_buffer = false;
    if (buffer != nullptr) {
      const auto capacity = Core::Memory::LivePayloadCapacity(buffer);
      live_buffer = capacity.has_value() && *capacity > 0;
    }
    if (request != nullptr &&
        (!live_buffer || Content::LiveDiscRequestGeneration(request) == 0)) {
      RefuseLive("Manual cleanup found a request without a live help buffer");
      return false;
    }
  }

  if (touch_ui && Menu::LiveTextBox(kPageTextBox) == nullptr) {
    RefuseLive("Manual cleanup cannot hide a missing page text box");
    return false;
  }

  Framework::WithLiveContext([&](Framework::Context& framework) {
    LiveHelpPagesHost host(framework, screen.help_pages, resources,
                           &screen.topic_menu);
    if (touch_ui) {
      host.HideTextBox(kPageTextBox);
      host.DismissInformationBox();
    }
    for (const HelpFile file : {HelpFile::kText, HelpFile::kAssets}) {
      void* const buffer = HelpBuffer(resources, file);
      bool live_buffer = false;
      if (buffer != nullptr) {
        const auto capacity = Core::Memory::LivePayloadCapacity(buffer);
        live_buffer = capacity.has_value();
      }
      if (HelpRequest(resources, file) != nullptr) {
        host.CancelHelpFile(file);
      }
      host.ReleaseHelpFile(file);
      if (live_buffer) {
        host.FreeHelpBuffer(file);
      }
      host.ForgetHelpBuffer(file);
    }
  });
  if (owns_texture_pages) {
    if (Render::RetireLiveTexturePageRange(kHelpTexturePage,
                                           kHelpTexturePageCount,
                                           kHelpTexturePageOwner) == 0) {
      RefuseLive("Manual cleanup could not retire help texture pages");
      return false;
    }
  }
  resources.page_text.fill(0);
  return true;
}

std::uint64_t LiveManualScreenRefusalCount() noexcept { return refusals; }
}  // namespace VS::Menu::manual
