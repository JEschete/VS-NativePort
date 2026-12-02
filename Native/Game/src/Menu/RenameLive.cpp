// Hand-maintained (tools/port/owned.csv).
#include "Menu/RenameLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>

#include "Audio/SfxLive.hpp"
#include "Battle/StringContextLive.hpp"
#include "Battle/TargetingState.hpp"
#include "Content/DiscLayout.hpp"
#include "Core/Log.hpp"
#include "Items/EquipmentLive.hpp"
#include "Items/InventoryLive.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/ItemRowsLiveState.hpp"
#include "Menu/Framework/Menus.hpp"
#include "Menu/Framework/TextBoxes.hpp"
#include "Menu/Rename.hpp"
#include "Menu/RenameLiveState.hpp"
#include "Menu/Sounds.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Render/EncodedText.hpp"
#include "Render/EncodedTextLive.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/UiPacketsLive.hpp"

using VS::Content::disc::Locate;

// decomp: renderRenameMenuStrings (src/MENU/MENU8.PRG/21A0.c:129; was
// _renderRenameMenuStrings)
std::uint16_t VS::Menu::Rename::renderRenameMenuStrings
    [VS::Menu::Rename::kMenuStringCount];

namespace VS::Menu::Rename {
namespace {
static_assert(sizeof(renderRenameMenuStrings) ==
              kMenuStringHalfwords * sizeof(std::uint16_t));
// vs_main_inventoryWeapon and vs_main_inventoryBlade (func_8006B57C_t.h).
constexpr std::size_t kEquippedOffset = 3;
constexpr std::size_t kWeaponNameOffset = 8;
static_assert(offsetof(VS::Items::InventoryWeapon, blade) == 1);
static_assert(offsetof(VS::Items::InventoryWeapon, is_equipped) ==
              kEquippedOffset);
static_assert(offsetof(VS::Items::InventoryWeapon, name) == kWeaponNameOffset);
static_assert(sizeof(VS::Items::InventoryWeapon::name) == kNameBytes);
static_assert(offsetof(VS::Items::InventoryBlade, id) == 0);

using Weapons = decltype(VS::Items::InventoryContents::weapons);
using Blades = decltype(VS::Items::InventoryContents::blades);
constexpr int kWeaponSlots = static_cast<int>(std::extent_v<Weapons>);
constexpr int kBladeSlots = static_cast<int>(std::extent_v<Blades>);
// ITEMNAME.BIN: one 24-byte name an item.
constexpr std::size_t kItemNameFileBytes = Locate("MENU/ITEMNAME.BIN").size;
constexpr std::size_t kItemNames = kItemNameFileBytes / kNameBytes;
constexpr int kItemNameCount = static_cast<int>(kItemNames);
// The information text box and vs_battle_menuState.currentMenu's weapon menu.
constexpr int kInformationTextBox = 7;
constexpr char kWeaponMenu = 13;

class LiveHost final : public Host {
 public:
  explicit LiveHost(State& state) : state_(state) {}
  LiveHost(Framework::Context& ctx, State& state) : ctx_(&ctx), state_(state) {}

  void Refuse(std::string_view what) override {
    VS::Core::LogWarn("menu.rename", "{}", what);
  }
  std::span<const std::uint8_t> MenuStrings() override {
    return {reinterpret_cast<const std::uint8_t*>(renderRenameMenuStrings),
            sizeof renderRenameMenuStrings};
  }
  Framework::Buttons Input() override {
    return ctx_ != nullptr ? ctx_->host.Input() : Framework::LiveButtons();
  }
  void PlaySound(MenuSound sound) override { PlayMenuSound(sound); }
  void PlaySoundEffect(int effect) override {
    Audio::LivePlaySfxCentered(kMenuSoundChannelGroup, effect);
  }

  Render::PacketQueue& Queue(Framework::Layer layer) override {
    if (ctx_ != nullptr) {
      return ctx_->host.Queue(layer);
    }
    return queue_.emplace(Chain(layer));
  }
  void DrawGlyph(std::uint8_t glyph, int x, int y,
                 Framework::Layer layers) override {
    std::uint32_t* const chain = Chain(layers);
    if (chain == nullptr) {
      Refuse("rename glyph outside the frame's ordering table");
      return;
    }
    Render::DrawLiveVariableWidthGlyph(glyph, x, y, chain);
  }
  void SetFontStyle(int style) override { Render::SetLiveMenuFontStyle(style); }
  void DrawCompactText(std::string_view text, std::uint32_t position,
                       std::uint32_t color) override {
    if (ctx_ != nullptr) {
      ctx_->host.DrawCompactText(
          {.base = Framework::LayerBase::kOverlay, .slot = 0}, text, position,
          color);
      return;
    }
    const std::string terminated(text);
    Render::DrawLiveCompactTextColor(terminated.c_str(),
                                     static_cast<int>(position),
                                     static_cast<int>(color), nullptr);
  }
  void DrawButtonIcon(Framework::ButtonIcon button, int x, int y) override {
    if (ctx_ != nullptr) {
      Framework::DrawButtonIcon(
          *ctx_, button, x, y,
          {.base = Framework::LayerBase::kOverlay, .slot = 0});
      return;
    }
    Framework::DrawLiveButtonIcon(button, x, y, nullptr);
  }
  std::uint32_t GradientStopColor(std::uint32_t gradient,
                                  std::uint32_t color_index,
                                  int brightness) override {
    if (ctx_ != nullptr) {
      return Framework::GradientStopColor(*ctx_, gradient, color_index,
                                          brightness);
    }
    return static_cast<std::uint32_t>(
        Framework::LiveGradientStopColor(gradient, color_index, brightness));
  }
  int DrawCursor(int step, std::uint32_t position) override {
    if (ctx_ != nullptr) {
      return Framework::DrawCursor(*ctx_, static_cast<std::uint32_t>(step),
                                   position);
    }
    return Framework::DrawLiveCursor(static_cast<std::uint32_t>(step),
                                     static_cast<int>(position));
  }
  int DrawMainMenuCursor(int step, int position) override {
    if (ctx_ != nullptr) {
      return Framework::DrawMainMenuCursor(*ctx_, step, position);
    }
    return Framework::DrawLiveMainMenuCursor(step, position);
  }

  bool RowsIdle() override {
    return ctx_ != nullptr ? Framework::AreMenuRowsIdle(*ctx_)
                           : Framework::AreLiveMenuRowsIdle() != 0;
  }
  Framework::MenuRow& SetMenuItem(const Framework::RowPlacement& placement,
                                  std::span<const std::uint8_t> text) override {
    if (ctx_ != nullptr) {
      return Framework::SetMenuItem(*ctx_, placement, text);
    }
    return Framework::SetLiveMenuItemText(placement, text);
  }
  Framework::MenuRow& MenuItem(int row) override {
    if (ctx_ != nullptr) {
      return Framework::MenuItem(*ctx_, row);
    }
    return Framework::LiveMenuRow(row);
  }
  void FlyOutRowRight(int row) override {
    if (ctx_ != nullptr) {
      Framework::FlyOutRowRight(*ctx_, row);
    } else {
      Framework::FlyOutLiveRowRight(row);
    }
  }
  void FlyOutRowLeft(int row) override {
    if (ctx_ != nullptr) {
      Framework::FlyOutRowLeft(*ctx_, row);
    } else {
      Framework::FlyOutLiveRowLeft(row);
    }
  }
  std::span<const std::uint8_t> RowAnimationSteps() override {
    if (ctx_ != nullptr) {
      return ctx_->tables.row_animation_steps;
    }
    return VS::Menu::Framework::rowAnimationSteps;
  }

  void DismissInformationBox() override {
    if (ctx_ != nullptr) {
      Framework::DismissInformationBox(*ctx_);
      return;
    }
    Framework::DismissLiveInformationBox();
  }
  void InitializeInformationBox() override {
    if (ctx_ != nullptr) {
      Framework::InitializeInformationBox(*ctx_);
      return;
    }
    Framework::InitializeLiveInformationBox();
  }
  void ShowConfirmPrompt(std::span<const std::uint8_t> name,
                         std::span<const std::uint8_t> prompt) override {
    if (ctx_ != nullptr) {
      ctx_->host.InitInformationBox(InformationHeader::kCaution);
      state_.prompt_name.fill(Render::kTextTerminator);
      std::memcpy(state_.prompt_name.data(), name.data(),
                  std::min(name.size(), kNameBytes));
      ctx_->host.SetStringArgument(state_.prompt_name);
      std::array<std::uint8_t, Framework::kStringBufferBytes> message{};
      if (!Render::FormatEncodedText(message, prompt,
                                     VS::Battle::LiveEncodedTextArguments())) {
        Refuse("rename prompt does not fit the menu's information message");
        message[0] = Render::kTextTerminator;
      }
      Framework::SetInformationMessage(*ctx_, message);
      return;
    }
    VS::Menu::InitLiveInformationTextBox(InformationHeader::kCaution);
    state_.prompt_name.fill(Render::kTextTerminator);
    std::memcpy(state_.prompt_name.data(), name.data(),
                std::min(name.size(), kNameBytes));
    VS::Battle::stringContext.strings[0] =
        reinterpret_cast<char*>(state_.prompt_name.data());
    const std::span<char> strings =
        VS::Menu::Framework::SessionWorkspace().strings;
    if (strings.empty()) {
      Refuse("rename prompt without the menu's string buffer");
      return;
    }
    const std::span<std::uint8_t> message(
        reinterpret_cast<std::uint8_t*>(strings.data()), strings.size());
    if (!Render::FormatEncodedText(message, prompt,
                                   VS::Battle::LiveEncodedTextArguments())) {
      Refuse("rename prompt does not fit the menu's string buffer");
      message[0] = Render::kTextTerminator;
    }
    Framework::SetLiveInformationMessage(strings.data());
  }
  void DismissConfirmPrompt() override {
    if (ctx_ != nullptr) {
      Framework::DismissInformationBox(*ctx_);
      return;
    }
    VS::Menu::DismissLiveTextBox(kInformationTextBox);
  }
  void ReturnToMenu() override {
    if (ctx_ != nullptr) {
      ctx_->state.control.current_menu = kWeaponMenu;
      return;
    }
    VS::Menu::Framework::SessionState().control.current_menu = kWeaponMenu;
  }

  std::optional<Request> RenameRequest() override {
    if (ctx_ != nullptr) {
      const std::span<const std::uint8_t> strings = ctx_->host.Strings();
      if (strings.size() < 2) {
        return std::nullopt;
      }
      return Request{.edit_existing = strings[0] == 1, .weapon = strings[1]};
    }
    const std::span<const char> strings =
        VS::Menu::Framework::SessionWorkspace().strings;
    if (strings.size() < 2) {
      return std::nullopt;
    }
    return Request{.edit_existing = strings[0] == 1,
                   .weapon = static_cast<std::uint8_t>(strings[1])};
  }
  std::optional<Weapon> LoadWeapon(int weapon) override {
    if (weapon < 0 || weapon >= kWeaponSlots) {
      return std::nullopt;
    }
    const VS::Items::InventoryWeapon& source =
        VS::Items::inventory.weapons[weapon];
    Weapon loaded{.blade = source.blade, .equipped = source.is_equipped != 0};
    std::memcpy(loaded.name.data(), source.name.data(), kNameBytes);
    return loaded;
  }
  std::optional<std::uint16_t> BladeItem(int blade) override {
    if (blade < 0 || blade >= kBladeSlots) {
      return std::nullopt;
    }
    return VS::Items::inventory.blades[blade].id;
  }
  std::span<const std::uint8_t> ItemName(int item) override {
    if (VS::Menu::Framework::ItemNames() == nullptr || item < 0 ||
        item >= kItemNameCount) {
      return {};
    }
    return {reinterpret_cast<const std::uint8_t*>(
                VS::Menu::Framework::ItemNames()[item]),
            kNameBytes};
  }
  void StoreWeaponName(int weapon,
                       std::span<const std::uint8_t> name) override {
    if (weapon < 0 || weapon >= kWeaponSlots) {
      Refuse("renamed weapon lies outside the inventory");
      return;
    }
    std::memcpy(VS::Items::inventory.weapons[weapon].name.data(), name.data(),
                std::min(name.size(), kNameBytes));
  }
  void EquipWeapon(int weapon) override {
    if (weapon < 0 || weapon >= kWeaponSlots) {
      Refuse("equipped weapon lies outside the inventory");
      return;
    }
    Items::EquipLiveAshleyWeapon(&VS::Items::inventory.weapons[weapon]);
  }

 private:
  // The ordering table entry a layer links into; null when it lies outside
  // the frame's table.
  [[nodiscard]] static std::uint32_t* Chain(Framework::Layer layer) {
    switch (layer.base) {
      case Framework::LayerBase::kScene:
        return Render::LiveFrameOrderingEntry(Render::LiveOrderingBase::kScene,
                                              layer.slot);
      case Framework::LayerBase::kOverlay:
        return Render::LiveFrameOrderingEntry(
            Render::LiveOrderingBase::kOverlay, layer.slot);
      case Framework::LayerBase::kCaller:
        break;
    }
    return nullptr;
  }

  Framework::Context* ctx_ = nullptr;
  std::optional<Render::LivePacketQueue> queue_;
  State& state_;
};
}  // namespace

int RunLiveScreen(Framework::Context& ctx,
                  Framework::OwnedScreen<Screen>& screen, int state_index) {
  if (state_index < 0 || static_cast<std::size_t>(state_index) >=
                             ctx.state.submenu_states.size()) {
    ctx.host.Refuse("rename state index outside the menu");
    return 0;
  }
  Screen* current = screen.Get();
  if (current == nullptr) {
    current = &screen.Enter(
        ctx.state.submenu_states[static_cast<std::size_t>(state_index)]);
  }
  ScreenFrame frame = ScreenFrame::kRunning;
  {
    LiveHost host(ctx, current->Model());
    frame = current->Update(host);
  }
  if (frame == ScreenFrame::kReturnedToWeaponMenu) {
    screen.Destroy();
    return Framework::ApplyScreenExit(
        ctx, state_index,
        {.outcome = Framework::ScreenOutcome::kReturn,
         .screen = Framework::Submenu::kRename});
  }
  return 0;
}

void DrawLiveFrame(State& state, int x_offset) {
  LiveHost host(state);
  Context ctx{.state = state, .host = host};
  DrawFrame(ctx, x_offset);
}

void DrawLiveSelectionBox(State& state, const Box& box) {
  LiveHost host(state);
  Context ctx{.state = state, .host = host};
  DrawSelectionBox(ctx, box);
}
}  // namespace VS::Menu::Rename
