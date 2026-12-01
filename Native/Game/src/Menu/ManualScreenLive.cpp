// Hand-maintained (tools/port/owned.csv).
// Live binding for the manual's screen and help pages (ManualScreen.cpp):
// MENUE.PRG's statics, the menu framework, the HUD, the game heap, the disc
// queue, the display state, the buttons and the frame's ordering table.
#include "Menu/ManualScreenLive.hpp"

#include <cstddef>
#include <cstdint>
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
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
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
Screen compatibilityScreen;

void RefuseLive(std::string_view reason) {
  ++refusals;
  if (refusals <= kRefusalLogLimit || refusals % kRefusalLogInterval == 0) {
    VS::Core::LogWarn("menu.manual", "{} (refusal {})", reason, refusals);
  }
}

class LiveScreenHost final : public ScreenHost {
 public:
  explicit LiveScreenHost(Screen& screen) : screen_(screen) {}

  void ClearMenuExcept(std::int32_t row) override {
    Framework::ClearLiveMenuExcept(row);
  }
  [[nodiscard]] std::int32_t MenuRowsIdle() override {
    return Framework::AreLiveMenuRowsIdle();
  }
  void SetBackgroundFade(std::int32_t fade) override {
    Framework::SetLiveBackgroundFade(fade);
  }
  [[nodiscard]] std::int32_t InitializeHelp() override {
    return LiveInitOwnedHelpState(screen_);
  }
  [[nodiscard]] std::int32_t UpdateHelpPages() override {
    return LiveUpdateOwnedHelpPages(screen_);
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
    Framework::SetLiveBackgroundPriority(layer, brightness);
  }
  void SetMenuCommand(Framework::MenuCommand command) override {
    Framework::SetLiveCommandLabel(command);
  }
  [[nodiscard]] std::int32_t BackgroundFadeStep() const override {
    return VS::Menu::Framework::backgroundFadeStep;
  }
  void SetCurrentMenu(std::int32_t menu) override {
    VS::Menu::Framework::menuState.control.current_menu =
        static_cast<std::uint8_t>(menu);
  }
  void RevealMenu() override { VS::Menu::Framework::hideMenu = 0; }

 private:
  Screen& screen_;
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

[[nodiscard]] void* HelpBuffer(HelpFile file) {
  return file == HelpFile::kText ? static_cast<void*>(helpText)
                                 : static_cast<void*>(helpAssets);
}

void SetHelpBuffer(HelpFile file, void* buffer) {
  if (file == HelpFile::kText) {
    helpText = static_cast<int*>(buffer);
  } else {
    helpAssets = static_cast<std::uint32_t*>(buffer);
  }
}

[[nodiscard]] VS::Content::DiscQueueSlot*& HelpRequest(HelpFile file) {
  return file == HelpFile::kText ? helpTextCdQueue : helpAssetsCdQueue;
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
[[nodiscard]] std::optional<std::size_t> HelpAssetBytes() {
  if (helpAssets == nullptr) {
    return std::nullopt;
  }
  const auto capacity = Core::Memory::LivePayloadCapacity(helpAssets);
  if (!capacity) {
    return std::nullopt;
  }
  return *capacity;
}

class LiveHelpPagesHost final : public HelpPagesHost {
 public:
  explicit LiveHelpPagesHost(const HelpPagesState& state,
                             TopicMenuState* topic_menu = nullptr)
      : state_(state), topic_menu_(topic_menu) {}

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
    Framework::SetLiveBackgroundPriority(layer, brightness);
  }
  void InitializeInformationBox() override {
    Framework::InitializeLiveInformationBox();
  }
  void DismissInformationBox() override {
    Framework::DismissLiveInformationBox();
  }
  [[nodiscard]] std::int32_t UpdateTopicMenu(std::int32_t init) override {
    Publish();
    if (topic_menu_ != nullptr) {
      return LiveUpdateOwnedTopicMenu(*topic_menu_, init);
    }
    return LiveUpdateTopicMenu(init);
  }
  [[nodiscard]] TopicCursor TopicMenuCursor() const override {
    return {
        .row =
            VS::Menu::Framework::menuMemory.cursor_memories[kCursorRowMemory],
        .scroll = VS::Menu::Framework::menuMemory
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
    return HelpBuffer(file) != nullptr;
  }
  void FreeHelpBuffer(HelpFile file) override {
    Core::Memory::FreeLiveFromHighEnd(HelpBuffer(file));
  }
  void ForgetHelpBuffer(HelpFile file) override {
    SetHelpBuffer(file, nullptr);
  }
  void AllocateHelpBuffer(HelpFile file, std::int32_t topic) override {
    const auto bytes = static_cast<std::uint32_t>(HelpFileOf(file, topic).size);
    SetHelpBuffer(file, Core::Memory::AllocateLiveFromHighEnd(bytes));
  }
  // A full queue reads the file at once (#282), as the other copied callers
  // do.
  void RequestHelpFile(HelpFile file, std::int32_t topic) override {
    const VS::Content::DiscFile& disc_file = HelpFileOf(file, topic);
    VS::Content::DiscQueueSlot*& request = HelpRequest(file);
    request = Content::AllocateLiveDiscRequest(&disc_file);
    if (request != nullptr) {
      Content::EnqueueLiveDiscRequest(request, HelpBuffer(file));
    } else {
      request =
          Content::CompleteLiveRefusedDiscRequest(&disc_file, HelpBuffer(file));
    }
  }
  // A missing request can never load, so it reads as failed and the core
  // returns to the topic list.
  [[nodiscard]] std::int16_t HelpFileState(HelpFile file) const override {
    const VS::Content::DiscQueueSlot* const request = HelpRequest(file);
    if (request == nullptr) {
      RefuseLive("Manual help file has no disc request");
      return std::to_underlying(VS::Content::DiscRequestState::kError);
    }
    return std::to_underlying(request->state);
  }
  // The original keeps the released request's pointer; nothing reads it
  // before the next request replaces it, so the binding drops it.
  void ReleaseHelpFile(HelpFile file) override {
    VS::Content::DiscQueueSlot*& request = HelpRequest(file);
    Content::ReleaseLiveDiscRequest(request);
    request = nullptr;
  }
  void CancelHelpFile(HelpFile file) override {
    void* const buffer = HelpBuffer(file);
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
    const std::optional<std::size_t> bytes = HelpAssetBytes();
    if (!bytes || *bytes < kHelpAssetHeaderBytes) {
      return std::nullopt;
    }
    HelpAssetHeader header;
    std::memcpy(&header.sprite_tiles, helpAssets, sizeof header.sprite_tiles);
    std::memcpy(&header.cluts,
                reinterpret_cast<const std::byte*>(helpAssets) +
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
    Publish();
    return LiveLastPageLineOffset();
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
    if (std::uint32_t* const entry = OrderingEntry(layer); entry != nullptr) {
      Framework::DrawLiveButtonIcon(button, x, y, entry);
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
    LiveDrawPageContent();
  }
  void CopyPageText() override {
    Publish();
    LiveCopyPageText();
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
  [[nodiscard]] static std::uint32_t* AssetsAt(std::uint32_t byte_offset) {
    const std::optional<std::size_t> bytes = HelpAssetBytes();
    if (!bytes || byte_offset >= *bytes) {
      RefuseLive("Manual help upload starts past its asset buffer");
      return nullptr;
    }
    return reinterpret_cast<std::uint32_t*>(
        reinterpret_cast<std::byte*>(helpAssets) + byte_offset);
  }

  const HelpPagesState& state_;
  TopicMenuState* topic_menu_;
};
}  // namespace

// decomp: MENUE.PRG func_80102E9C (src/MENU/MENUE.PRG/494.c:138), 0x80102E9C
void LiveClearMenuExceptRow8() {
  Screen screen;
  LiveScreenHost host(screen);
  ClearMenuExceptRow8(host);
}

// decomp: MENUE.PRG menuReady (src/MENU/MENUE.PRG/494.c:140; was _menuReady),
// 0x80102EBC
void LivePollMenuReady() {
  Screen screen;
  LiveScreenHost host(screen);
  PollMenuReady(host);
}

// decomp: MENUE.PRG vs_menuE_exec (src/MENU/MENUE.PRG/494.c:148), 0x80102EDC
int LiveUpdateScreen(std::uint8_t* state) {
  if (state == nullptr) {
    RefuseLive("Manual screen step is null");
    return 0;
  }
  compatibilityScreen.step = *state;
  const int result = LiveUpdateOwnedScreen(compatibilityScreen);
  *state = compatibilityScreen.step;
  return result;
}

int LiveUpdateOwnedScreen(Screen& screen) {
  LiveScreenHost host(screen);
  return UpdateScreen(host, screen.step, screen.state);
}

// decomp: MENUE.PRG initMenuState (src/MENU/MENUE.PRG/494.c:225; was
// _initMenuState), 0x801030A4
int LiveInitOwnedHelpState(HelpPagesState& state) {
  LiveHelpPagesHost host(state);
  const std::int32_t result = InitHelpState(host, state);
  StoreHelpState(state);
  return result;
}

int LiveInitOwnedHelpState(Screen& screen) {
  LiveHelpPagesHost host(screen.help_pages, &screen.topic_menu);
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
  LiveHelpPagesHost host(state);
  const std::int32_t result = UpdateHelpPages(host, state);
  StoreHelpState(state);
  return result;
}

int LiveUpdateOwnedHelpPages(Screen& screen) {
  LiveHelpPagesHost host(screen.help_pages, &screen.topic_menu);
  const std::int32_t result = UpdateHelpPages(host, screen.help_pages);
  StoreHelpState(screen.help_pages);
  return result;
}

int LiveUpdateHelpPages() {
  HelpPagesState state = LoadHelpState();
  return LiveUpdateOwnedHelpPages(state);
}

void ResetLiveManualScreenStatics() { compatibilityScreen = {}; }

std::uint64_t LiveManualScreenRefusalCount() noexcept { return refusals; }
}  // namespace VS::Menu::manual
