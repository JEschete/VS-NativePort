// Hand-maintained (tools/port/owned.csv).
#include "Menu/RenameLive.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include "Audio/SfxLive.hpp"
#include "Battle/TextBoxes.hpp"
#include "Content/DataStore.hpp"
#include "Content/GameTextCodec.hpp"
#include "Content/ItemCatalog.hpp"
#include "Core/Log.hpp"
#include "Items/EquipmentLive.hpp"
#include "Items/GearShortcuts.hpp"
#include "Items/InventoryLive.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/ItemRowsLiveHost.hpp"
#include "Menu/Framework/Menus.hpp"
#include "Menu/Framework/TextBoxes.hpp"
#include "Menu/Rename.hpp"
#include "Menu/Sounds.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Menu/TextBoxTextLive.hpp"
#include "Render/EncodedText.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/InterfaceArt.hpp"

// decomp: renderRenameMenuStrings (src/MENU/MENU8.PRG/21A0.c:129; was
// _renderRenameMenuStrings)
// decomp: renderRenameMenuStrings (MENU/MENU8.PRG
// src/MENU/MENU8.PRG/21A0.c:129; was _renderRenameMenuStrings): halfword
// offsets, the strings, then the character grid; ModuleData.cpp fills it from
// the disc string table.
namespace VS::Menu::Rename {
namespace {
static_assert(sizeof(Items::WeaponItem::name) == kNameBytes);
std::optional<Request> pendingRequest;
// The information text box and vs_battle_menuState.currentMenu's weapon menu.
constexpr int kInformationTextBox = 7;
constexpr char kWeaponMenu = 13;

class LiveHost final : public Host {
 public:
  explicit LiveHost(Framework::Context* ctx = nullptr) : ctx_(ctx) {}

  void Refuse(std::string_view what) override {
    VS::Core::LogWarn("menu.rename", "{}", what);
  }
  const Content::NativeTextCatalog* TextCatalog() override {
    if (ctx_) return ctx_->host.TextCatalog();
    const auto* store = Content::DataStore::Get();
    return store && store->SaveText() ? &store->SaveText()->catalog : nullptr;
  }
  Framework::Buttons Input() override {
    return ctx_ != nullptr ? ctx_->host.Input() : Framework::LiveButtons();
  }
  void PlaySound(MenuSound sound) override { PlayMenuSound(sound); }
  void PlaySoundEffect(int effect) override {
    Audio::LivePlaySfxCentered(kMenuSoundChannelGroup, effect);
  }

  void DrawGeometry(Framework::Layer layer,
                    const Render::DrawPolygon& draw) override {
    WithMenu([&](Framework::Context& ctx) {
      ctx.host.DrawGeometry(layer, std::span(&draw, 1));
    });
  }
  void DrawSprite(Render::InterfaceSample sample,
                  const Render::InterfaceSprite& sprite) override {
    WithMenu([&](Framework::Context& ctx) {
      ctx.host.DrawSprite({}, sample, sprite);
    });
  }
  void DrawGlyph(std::uint8_t glyph, int x, int y,
                 Framework::Layer layer) override {
    if (glyph == Render::kTextSpaceGlyph) return;
    WithMenu([&](Framework::Context& ctx) {
      const auto& style = ctx.host.FontStyle();
      const auto sample = Render::VariableGlyphSample(style, glyph);
      if (!sample || glyph >= ctx.tables.glyph_widths.size()) {
        Refuse("rename glyph outside the font or palette");
        return;
      }
      constexpr auto kCell = Render::kVariableFontCellSize;
      ctx.host.DrawSprite(
          layer, *sample,
          {static_cast<int>(style.color), Render::PackScreenWord(x, y),
           Render::PackScreenWord(kCell, kCell)});
    });
  }
  void SetFontStyle(int style) override { Render::SetLiveMenuFontStyle(style); }
  void DrawCompactText(std::string_view text, std::uint32_t position,
                       std::uint32_t color) override {
    WithMenu([&](Framework::Context& ctx) {
      ctx.host.DrawCompactText({}, text, position, color);
    });
  }
  void DrawButtonIcon(Framework::ButtonIcon button, int x, int y) override {
    if (ctx_ != nullptr) {
      Framework::DrawButtonIcon(
          *ctx_, button, x, y,
          {.base = Framework::LayerBase::kOverlay, .slot = 0});
      return;
    }
    Framework::DrawLiveButtonIcon(button, x, y);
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
  Framework::MenuRow& SetNameRow(
      const Framework::RowPlacement& placement) override {
    constexpr std::array<std::uint8_t, 1> kEmpty{Render::kTextTerminator};
    if (ctx_ != nullptr) {
      return Framework::SetMenuItem(*ctx_, placement, kEmpty);
    }
    return Framework::SetLiveMenuItemText(placement, kEmpty);
  }
  Framework::MenuRow* SetChoice(const Framework::RowPlacement& placement,
                                std::string_view id) override {
    Framework::LiveItemRowsHost rows(ctx_);
    return rows.SetMenuItemLabel(placement, id);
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
  bool ShowConfirmPrompt(const WeaponName& name) override {
    const auto label = Battle::ActorLabel(
        {reinterpret_cast<const char*>(name.data()), name.size()});
    if (!label) {
      Refuse(label.error());
      return false;
    }
    if (ctx_ != nullptr) {
      ctx_->host.InitInformationBox(InformationHeader::kCaution);
    } else {
      VS::Menu::InitLiveInformationTextBox(InformationHeader::kCaution);
    }
    const auto shown =
        ShowLiveInformationItem(Content::kRenameConfirm, {}, *label);
    if (!shown) Refuse(shown.error());
    return shown.has_value();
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
    auto& gear = Items::LiveGear();
    if (ctx_ && ctx_->state.enhanced && gear.armor &&
        std::exchange(gear.rename_requested, false)) {
      return Request{.armor_set = gear.choice,
                     .initial_name = gear.book.Name(gear.choice)};
    }
    return std::exchange(pendingRequest, std::nullopt);
  }
  bool StoreArmorName(std::size_t index, const WeaponName& name) override {
    Content::NativeText text;
    for (auto code : name) {
      if (code == Render::kTextTerminator) break;
      auto glyph = Content::GameGlyphIdentity(code);
      if (!glyph) {
        Refuse("Invalid armor name glyph");
        return false;
      }
      text.push_back({.identity = *std::move(glyph)});
    }
    const auto formatted = Content::FormatNativeText(text, "armor set");
    if (!formatted) {
      Refuse(formatted.error());
      return false;
    }
    const auto saved = Items::LiveGear().book.Rename(index, *formatted);
    if (!saved) Refuse(saved.error());
    return saved.has_value();
  }
  std::optional<Weapon> LoadWeapon(Items::ItemHandle weapon) override {
    const auto& inventory = Items::LiveInventory();
    const auto* source = inventory.Weapon(weapon);
    if (source == nullptr) return std::nullopt;
    const auto blade =
        inventory.HandleAt(Items::InventoryTable::kBlade, source->blade);
    if (!blade) return std::nullopt;
    Weapon loaded{.blade = *blade, .equipped = source->equipped};
    std::memcpy(loaded.name.data(), source->name.data(), kNameBytes);
    return loaded;
  }
  std::expected<WeaponName, std::string> BladeName(
      Items::ItemHandle blade) override {
    const auto& inventory = Items::LiveInventory();
    const auto* part = inventory.Blade(blade);
    if (!part) return std::unexpected("rename references a missing blade");
    const auto ref = inventory.Items().Find(part->definition);
    const auto* definition = ref ? inventory.Items().Get(*ref) : nullptr;
    if (!definition || definition->name.empty()) {
      return std::unexpected("rename requires a named blade: " +
                             part->definition);
    }
    const auto* catalog = TextCatalog();
    if (!catalog) {
      return std::unexpected("rename requires the menu text catalog");
    }
    return DefaultWeaponName(*catalog, definition->name);
  }
  bool StoreWeaponName(Items::ItemHandle weapon,
                       std::span<const std::uint8_t> name) override {
    const auto* original = Items::LiveInventory().Weapon(weapon);
    if (original == nullptr || name.size() > kNameBytes) {
      Refuse("rename references a missing weapon or an oversized name");
      return false;
    }
    auto updated = original->name;
    std::memcpy(updated.data(), name.data(), name.size());
    const auto saved = Items::LiveInventory().Rename(weapon, updated);
    if (!saved) Refuse(saved.error());
    return saved.has_value();
  }
  void EquipWeapon(Items::ItemHandle weapon) override {
    Items::EquipLiveAshleyWeapon(weapon);
  }

 private:
  template <typename Draw>
  void WithMenu(Draw draw) {
    if (ctx_) {
      draw(*ctx_);
    } else {
      Framework::WithLiveContext(draw);
    }
  }

  Framework::Context* ctx_ = nullptr;
};
}  // namespace

void RequestLiveRename(Request request) {
  const auto valid = Items::LiveInventory().Check(request.weapon);
  if (!valid || request.weapon.table != Items::InventoryTable::kWeapon) {
    const std::string reason =
        valid ? "rename requires a weapon" : valid.error();
    Core::LogWarn("menu.rename", "{}", reason);
    throw std::invalid_argument(reason);
  }
  pendingRequest = request;
}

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
    LiveHost host(&ctx);
    frame = current->Update(host);
  }
  if (frame == ScreenFrame::kReturnedToWeaponMenu) {
    const bool armor = current->Model().armor_set.has_value();
    screen.Destroy();
    // ReturnToMenu already selected Setup. A top-level return would close it.
    ctx.state.submenu_states[static_cast<std::size_t>(state_index)] = 0;
    if (armor) return 1;
  }
  return 0;
}

void DrawLiveFrame(State& state, int x_offset) {
  LiveHost host;
  Context ctx{.state = state, .host = host};
  DrawFrame(ctx, x_offset);
}

void DrawLiveSelectionBox(State& state, const Box& box) {
  LiveHost host;
  Context ctx{.state = state, .host = host};
  DrawSelectionBox(ctx, box);
}
}  // namespace VS::Menu::Rename
