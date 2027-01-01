// Hand-maintained (tools/port/owned.csv).
// Live binding for the equipment details (EquipmentDetails.hpp): owns the
// session's details (EquipmentDetailsLiveState.hpp) and the screen's display
// state, and implements the host over the item rows' host, Ashley's
// equipment, the battle actors, the controller, the menu rows and field layers.
#include "Menu/Framework/EquipmentDetailsLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <span>
#include <string_view>

#include "Audio/SfxLive.hpp"
#include "Battle/AbilityState.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Damage.hpp"
#include "Battle/HudRenderingLive.hpp"
#include "Core/Log.hpp"
#include "Items/EquipmentStats.hpp"
#include "Items/InventoryModel.hpp"
#include "Items/ItemRecords.hpp"
#include "Menu/Framework/EquipmentDetails.hpp"
#include "Menu/Framework/EquipmentDetailsLiveState.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/ItemRowsLiveHost.hpp"
#include "Menu/Framework/Menus.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Sounds.hpp"
#include "Menu/Status/EquipmentStats.hpp"
#include "Menu/TextBoxTextLive.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldText.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/InterfaceArt.hpp"
#include "Render/UiLayout.hpp"

namespace VS::Menu::Framework {
namespace {
constexpr std::size_t kArmorStatsLimbCount = 5;

// vs_mainMenu_drawClassAffinityType's page turn (C48.c:950): sound effect
// 0x7E of group 14.
constexpr int kPageSoundGroup = 14;
constexpr int kPageSoundEffect = 0x7E;

// The details the menus fill and read, kept for the session like the
// MAINMENU.PRG variables they replace.
EquipmentDetailsState sessionDetails;
// The item tables the menus show, kept for the session like the six
// MAINMENU.PRG pointers it replaces.
ShownItems sessionShownItems;

// The screen's cursor, panels and bars with the status view tables, which
// were module statics: MAINMENU.PRG program state, which its reload restores
// (Program.hpp).
struct DetailsProgramState {
  static constexpr ProgramSet kPrograms{MenuProgram::kMainMenu};
  EquipmentDetailsDisplay display;
};

[[nodiscard]] EquipmentDetailsDisplay& LiveDetailsDisplay() {
  return ProgramState<DetailsProgramState>().display;
}

void Warn(std::string_view what) {
  VS::Core::LogWarn("menu.framework", "equipment details: {}", what);
}

// Ashley's statistics; null before they are loaded.
[[nodiscard]] VS::Battle::ActorStats* AshleyStats() {
  return VS::Battle::characterState == nullptr
             ? nullptr
             : VS::Battle::characterState->stats;
}

// With a screen's framework context the rows and the framework's draws go
// through that context; without one, through the Live entries.
class LiveEquipmentDetailsHost final : public EquipmentDetailsHost {
 public:
  explicit LiveEquipmentDetailsHost(Context* framework = nullptr)
      : framework_(framework), rows_(framework) {}

  void Refuse(std::string_view what) override { Warn(what); }

  ItemRowsHost& Rows() override { return rows_; }

  std::optional<Items::WeaponLoadout> EquippedWeapon(
      Items::ItemHandle weapon) override {
    const VS::Battle::ActorStats* stats = AshleyStats();
    const auto* inventory = rows_.Inventory();
    const auto* item =
        inventory == nullptr ? nullptr : inventory->Weapon(weapon);
    if (stats == nullptr || item == nullptr || !item->equipped ||
        stats->weapon.inventory_item != weapon) {
      return std::nullopt;
    }
    return stats->weapon;
  }

  std::optional<Items::ShieldLoadout> EquippedShield(
      Items::ItemHandle shield) override {
    const VS::Battle::ActorStats* stats = AshleyStats();
    const auto* inventory = rows_.Inventory();
    const auto* item =
        inventory == nullptr ? nullptr : inventory->Shield(shield);
    if (stats == nullptr || item == nullptr || !item->equipped ||
        stats->shield.inventory_item != shield) {
      return std::nullopt;
    }
    return stats->shield;
  }

  std::optional<Items::ArmorLoadout> EquippedArmor(
      Items::ItemHandle armor) override {
    const VS::Battle::ActorStats* stats = AshleyStats();
    const auto* inventory = rows_.Inventory();
    const auto* item = inventory == nullptr ? nullptr : inventory->Armor(armor);
    if (stats == nullptr || item == nullptr || item->worn_limb == 0) {
      return std::nullopt;
    }
    const auto limb = static_cast<std::size_t>(item->worn_limb - 1);
    if (limb >= std::size(stats->limbs) ||
        stats->limbs[limb].armor.inventory_item != armor) {
      return std::nullopt;
    }
    return stats->limbs[limb].armor;
  }

  std::optional<Items::ArmorLoadout> InventoryArmorLoadout(
      Items::ItemHandle armor) override {
    const auto* inventory = rows_.Inventory();
    if (inventory == nullptr) return std::nullopt;
    Items::ArmorLoadout loadout{};
    const auto result =
        Items::LoadInventoryArmorStats(loadout, armor, *inventory);
    if (!result) {
      Refuse(result.error());
      return std::nullopt;
    }
    return loadout;
  }

  std::optional<ActorComparisonStats> ActorStats(int actor) override {
    if (actor < 0 ||
        static_cast<std::size_t>(actor) >= std::size(VS::Battle::actors)) {
      return std::nullopt;
    }
    const VS::Battle::Actor* record =
        VS::Battle::actors[static_cast<std::size_t>(actor)];
    if (record == nullptr || record->stats == nullptr) {
      return std::nullopt;
    }
    const VS::Battle::ActorStats& stats = *record->stats;
    return ActorComparisonStats{
        .accessory = {stats.accessory.current_strength,
                      stats.accessory.current_intelligence,
                      stats.accessory.current_agility},
        .base = {stats.strength, stats.intelligence, stats.agility},
        .totals = {stats.total_strength, stats.total_intelligence,
                   stats.total_agility},
        .analyzed = stats.is_analyzed != 0,
        .current_range = static_cast<std::uint8_t>(stats.current_range),
        .weapon_range = static_cast<std::uint8_t>(stats.weapon.range.range)};
  }

  Buttons Input() override { return LiveButtons(); }

  std::span<const std::uint8_t> RowAnimationSteps() override {
    return VS::Menu::Framework::rowAnimationSteps;
  }

  void PlaySound(MenuSound sound) override {
    switch (sound) {
      case MenuSound::kChange:
        VS::Menu::PlayChangeSound();
        break;
      case MenuSound::kSelect:
        VS::Menu::PlaySelectSound();
        break;
      case MenuSound::kLeave:
        VS::Menu::PlayLeaveSound();
        break;
      case MenuSound::kInvalid:
        VS::Menu::PlayInvalidSound();
        break;
      case MenuSound::kOpen:
        VS::Menu::PlayOpenSound();
        break;
    }
  }

  void PlayPageSound() override {
    Audio::LivePlaySfxCentered(kPageSoundEffect, kPageSoundGroup);
  }

  void SetRowSelected(int row, bool selected) override {
    MenuRow& target =
        framework_ != nullptr ? MenuItem(*framework_, row) : LiveMenuRow(row);
    target.selected = selected ? 1 : 0;
  }

  void SetInformationMessage(TextRef text) override {
    if (text.help_id) {
      if (framework_) {
        framework_->host.ShowItemHelp(*text.help_id, text.detail);
      } else if (auto shown =
                     ShowLiveInformationHelp(*text.help_id, text.detail);
                 !shown) {
        Warn(shown.error());
      }
      return;
    }
    const auto bytes = rows_.TextBytes(text);
    if (bytes.empty()) {
      Warn("an information message outside its text");
      return;
    }
    if (framework_ != nullptr) {
      Framework::SetInformationMessage(*framework_, bytes);
      return;
    }
    SetLiveInformationMessage(
        reinterpret_cast<char*>(const_cast<std::uint8_t*>(bytes.data())));
  }

  int DrawCursor(std::uint32_t step, std::uint32_t position) override {
    if (framework_ != nullptr) {
      return Framework::DrawCursor(*framework_, step, position);
    }
    return DrawLiveCursor(step, static_cast<int>(position));
  }

  bool DrawLines(int slot,
                 std::span<const Render::DrawPolygon> lines) override {
    return Render::SubmitSceneOverlay(slot, lines);
  }

  bool DrawDigit(int slot, const Render::NumericSprite& digit,
                 std::uint32_t color) override {
    const auto* field = Render::LiveFieldText();
    if (!field) return false;
    auto draw = field->Art().Sprite({.uv = digit.uv}, digit.geometry);
    Render::TintRectangle(draw, color);
    return Render::SubmitSceneOverlay(slot, std::span(&draw, 1));
  }

  std::uint32_t DrawComparedInteger(int value, std::uint32_t xy, int threshold,
                                    int slot) override {
    if (framework_ != nullptr) {
      return Framework::DrawComparedInteger(*framework_, value, xy, threshold,
                                            SceneLayer(slot));
    }
    return static_cast<std::uint32_t>(DrawLiveComparedInteger(
        value, static_cast<int>(xy), threshold, SceneLayer(slot)));
  }

  void DrawColoredInteger(int value, std::uint32_t xy, std::uint32_t color,
                          int slot) override {
    if (framework_ != nullptr) {
      (void)Framework::DrawColoredInteger(
          *framework_, {.value = value, .position = xy, .color = color},
          SceneLayer(slot));
      return;
    }
    DrawLiveColoredInteger(value, static_cast<int>(xy), static_cast<int>(color),
                           SceneLayer(slot));
  }

  void DrawNeutralInteger(int value, std::uint32_t xy, int slot) override {
    if (framework_ != nullptr) {
      Framework::DrawNeutralInteger(*framework_, value, xy, SceneLayer(slot));
      return;
    }
    DrawLiveNeutralInteger(value, static_cast<int>(xy), SceneLayer(slot));
  }

  void DrawCompactText(const char* text, std::uint32_t xy, std::uint32_t color,
                       int slot) override {
    const auto layer = Render::SceneOverlayLayer(slot);
    const auto* field = Render::LiveFieldText();
    const auto* font = Render::LiveCompactFont();
    if (!layer || !field || !font ||
        !Render::SubmitCompactText(field->Art(), *layer, *font, text,
                                   static_cast<int>(xy), color)) {
      Warn("field refused equipment label");
    }
  }

  std::uint32_t DrawRightAlignedInteger(int font, std::uint32_t xy, int value,
                                        int slot) override {
    const auto layer = Render::SceneOverlayLayer(slot);
    const auto number =
        Render::LayoutNumber({font, static_cast<int>(xy), value});
    if (!layer || !Battle::SubmitHudNumber(*layer, number)) {
      Warn("field refused equipment value");
      return xy;
    }
    return static_cast<std::uint32_t>(number.result.next_position);
  }

  void DrawStatGauge(int color, int fill_width, std::uint32_t xy,
                     int slot) override {
    const auto layer = Render::SceneOverlayLayer(slot);
    if (!layer ||
        !Battle::SubmitHudGauge(*layer, {static_cast<std::uint32_t>(color),
                                         fill_width, static_cast<int>(xy)})) {
      Warn("field refused equipment gauge");
    }
  }

  void DrawButtonPromptBackground(int x, int y, int w, int h) override {
    if (framework_ != nullptr) {
      Framework::DrawButtonPromptBackground(*framework_,
                                            {.x = x, .y = y, .w = w, .h = h});
      return;
    }
    DrawLiveButtonPromptBackground(x, y, w, h);
  }

  void DrawButtonIcon(ButtonIcon button, int x, int y, int slot) override {
    if (framework_ != nullptr) {
      Framework::DrawButtonIcon(*framework_, button, x, y, SceneLayer(slot));
      return;
    }
    DrawLiveButtonIcon(button, x, y, SceneLayer(slot));
  }

  void SetFontStyle(int palette_offset) override {
    Render::SetLiveMenuFontStyle(palette_offset);
  }

  int DrawGlyph(std::uint8_t glyph, int x, int y, int slot) override {
    if (const auto layer = Render::SceneOverlayLayer(slot)) {
      if (const auto next = Render::DrawLiveGlyphAt(*layer, glyph, x, y)) {
        return *next;
      }
    }
    Warn("field refused equipment tab glyph");
    return x;
  }

 private:
  [[nodiscard]] static Layer SceneLayer(int slot) {
    return {.base = LayerBase::kScene, .slot = slot};
  }

  Context* framework_;
  LiveItemRowsHost rows_;
};

// Runs `body` over the session's details, the screen's display and the Live
// host.
template <typename Body>
void LiveCall(Body body) {
  LiveEquipmentDetailsHost host;
  EquipmentDetailsContext ctx{.state = sessionDetails,
                              .display = LiveDetailsDisplay(),
                              .host = host,
                              .side = InventorySide(SessionState())};
  body(ctx);
}

// LiveCall on a screen's framework context.
template <typename Body>
void OwnedCall(Context& framework, Body body) {
  LiveEquipmentDetailsHost host(&framework);
  EquipmentDetailsContext ctx{.state = sessionDetails,
                              .display = LiveDetailsDisplay(),
                              .host = host,
                              .side = InventorySide(framework.state)};
  body(ctx);
}
}  // namespace

EquipmentDetailsState& SessionEquipmentDetails() { return sessionDetails; }

ShownItems& SessionShownItems() { return sessionShownItems; }

void ResetLiveEquipmentStats() {
  LiveCall([](EquipmentDetailsContext& ctx) {
    ResetEquipmentStats(ctx.state, ctx.display);
  });
}

void SetLiveWeaponStats(int weapon_index) {
  LiveCall([weapon_index](EquipmentDetailsContext& ctx) {
    SetWeaponStats(ctx, weapon_index);
  });
}

void SetLiveBladeStats(int blade_index) {
  LiveCall([blade_index](EquipmentDetailsContext& ctx) {
    SetBladeStats(ctx, blade_index);
  });
}

void SetLiveGripStats(int grip_index) {
  LiveCall([grip_index](EquipmentDetailsContext& ctx) {
    SetGripStats(ctx, grip_index);
  });
}

void SetLiveShieldStats(int shield_index) {
  LiveCall([shield_index](EquipmentDetailsContext& ctx) {
    SetShieldStats(ctx, shield_index);
  });
}

void SetLiveArmorStats(int armor_index) {
  LiveCall([armor_index](EquipmentDetailsContext& ctx) {
    SetArmorStats(ctx, armor_index);
  });
}

void SetLiveGemStats(int gem_index) {
  LiveCall([gem_index](EquipmentDetailsContext& ctx) {
    SetGemStats(ctx, gem_index);
  });
}

void ResetLiveItemDetailCursor() {
  LiveCall(
      [](EquipmentDetailsContext& ctx) { ResetItemDetailCursor(ctx.state); });
}

void UpdateLiveItemDetails() {
  LiveCall([](EquipmentDetailsContext& ctx) { UpdateItemDetails(ctx); });
}

void UpdateOwnedItemDetails(Context& framework) {
  OwnedCall(framework,
            [](EquipmentDetailsContext& ctx) { UpdateItemDetails(ctx); });
}

void DrawLiveEquipmentStatPage(int x_offset) {
  LiveCall([x_offset](EquipmentDetailsContext& ctx) {
    DrawEquipmentStatPage(ctx, x_offset);
  });
}

void DrawOwnedEquipmentStatPage(Context& framework, int x_offset) {
  OwnedCall(framework, [x_offset](EquipmentDetailsContext& ctx) {
    DrawEquipmentStatPage(ctx, x_offset);
  });
}

void SetLiveEnabledStatPages(int enabled) {
  LiveCall([enabled](EquipmentDetailsContext& ctx) {
    SetEnabledStatPages(ctx, enabled);
  });
}

void UpdateLiveEquipmentStatPages(int command) {
  LiveCall([command](EquipmentDetailsContext& ctx) {
    UpdateEquipmentStatPages(ctx, command);
  });
}

void UpdateOwnedEquipmentStatPages(Context& framework, int command) {
  OwnedCall(framework, [command](EquipmentDetailsContext& ctx) {
    UpdateEquipmentStatPages(ctx, command);
  });
}

void SetLiveRangeAndRisk(int range, int risk, int unused, int shown) {
  LiveCall([&](EquipmentDetailsContext& ctx) {
    SetRangeAndRisk(ctx.state, {range, risk, unused, shown});
  });
}

void SetLivePrimaryStats(int strength, int intelligence, int agility,
                         int known) {
  LiveCall([&](EquipmentDetailsContext& ctx) {
    SetPrimaryStats(ctx.state, {strength, intelligence, agility, known});
  });
}

void SetLiveActorComparisonStats(int actor) {
  LiveCall([actor](EquipmentDetailsContext& ctx) {
    SetActorComparisonStats(ctx, actor);
  });
}

void UpdateLivePrimaryStatPanel(int animate) {
  LiveCall([animate](EquipmentDetailsContext& ctx) {
    UpdatePrimaryStatPanel(ctx, animate);
  });
}

void UpdateOwnedPrimaryStatPanel(Context& framework, int animate) {
  OwnedCall(framework, [animate](EquipmentDetailsContext& ctx) {
    UpdatePrimaryStatPanel(ctx, animate);
  });
}

void SetLiveDpPp(int current_dp, int max_dp, int current_pp, int max_pp) {
  LiveCall([&](EquipmentDetailsContext& ctx) {
    SetDpPp(ctx.display, {current_dp, max_dp, current_pp, max_pp});
  });
}

void UpdateLiveDpPpBars(int flags) {
  LiveCall(
      [flags](EquipmentDetailsContext& ctx) { UpdateDpPpBars(ctx, flags); });
}

void PopulateLiveWeaponStats(const VS::Items::WeaponLoadout* weapon) {
  if (weapon == nullptr) {
    Warn("missing weapon loadout for status details");
    return;
  }
  const VS::Battle::ActorStats* const ashley = AshleyStats();
  const bool equipped = ashley != nullptr && weapon == &ashley->weapon;
  LiveCall([&](EquipmentDetailsContext& ctx) {
    const auto effects = VS::Menu::Status::PopulateWeaponStats(
        ctx.state, ctx.display, *weapon, equipped);
    SetEnabledStatPages(ctx, effects.enabled_pages);
  });
}

void PopulateLiveShieldStats(const VS::Items::ShieldLoadout* shield) {
  if (shield == nullptr) {
    Warn("missing shield loadout for status details");
    return;
  }
  const VS::Battle::ActorStats* const ashley = AshleyStats();
  const bool equipped = ashley != nullptr && shield == &ashley->shield;
  LiveCall([&](EquipmentDetailsContext& ctx) {
    const auto effects = VS::Menu::Status::PopulateShieldStats(
        ctx.state, ctx.display, *shield, equipped);
    SetEnabledStatPages(ctx, effects.enabled_pages);
  });
}

void PopulateLiveArmorStats(const VS::Items::ArmorLoadout* armor) {
  if (armor == nullptr) {
    Warn("missing armor loadout for status details");
    return;
  }
  const VS::Battle::ActorStats* const ashley = AshleyStats();
  bool equipped = false;
  if (ashley != nullptr) {
    for (std::size_t limb = 0; limb < kArmorStatsLimbCount; ++limb) {
      equipped |= armor == &ashley->limbs[limb].armor;
    }
  }
  LiveCall([&](EquipmentDetailsContext& ctx) {
    const auto effects = VS::Menu::Status::PopulateArmorStats(
        ctx.state, ctx.display, *armor, equipped);
    SetEnabledStatPages(ctx, effects.enabled_pages);
  });
}

void PopulateLiveAccessoryStats(
    const VS::Items::AccessorySpawnLoadout* accessory) {
  if (accessory == nullptr) {
    Warn("missing accessory loadout for status details");
    return;
  }
  LiveCall([&](EquipmentDetailsContext& ctx) {
    const auto effects = VS::Menu::Status::PopulateAccessoryStats(
        ctx.state, ctx.display, *accessory);
    SetEnabledStatPages(ctx, effects.enabled_pages);
  });
}

void PopulateLiveBladeStats(const VS::Items::WeaponLoadout* weapon) {
  if (weapon == nullptr) {
    Warn("missing weapon loadout for blade details");
    return;
  }
  LiveCall([&](EquipmentDetailsContext& ctx) {
    const auto effects = VS::Menu::Status::PopulateBladeStats(
        ctx.state, ctx.display, weapon->blade, weapon->current_pp,
        weapon->max_pp);
    SetEnabledStatPages(ctx, effects.enabled_pages);
    UpdateDpPpBars(ctx, effects.dp_pp_bars);
  });
}

void PopulateLiveGripStats(const VS::Items::EquipmentPart* grip) {
  if (grip == nullptr) {
    Warn("missing grip stats for status details");
    return;
  }
  LiveCall([&](EquipmentDetailsContext& ctx) {
    const auto effects = VS::Menu::Status::PopulateGripStats(ctx.state, *grip);
    SetEnabledStatPages(ctx, effects.enabled_pages);
    UpdateDpPpBars(ctx, effects.dp_pp_bars);
  });
}

void PopulateLiveGemStats(const VS::Items::EquipmentPart* gem) {
  if (gem == nullptr) {
    Warn("missing gem stats for status details");
    return;
  }
  LiveCall([&](EquipmentDetailsContext& ctx) {
    const auto effects = VS::Menu::Status::PopulateGemStats(ctx.state, *gem);
    SetEnabledStatPages(ctx, effects.enabled_pages);
    UpdateDpPpBars(ctx, effects.dp_pp_bars);
  });
}

// decomp: vs_mainMenu_statusViewCursorPositions (MENU/MAINMENU.PRG
// src/MENU/MAINMENU.PRG/2D10.c:832): the module image values.
StatusViewCursorPositions& StatusViewCursorTable() {
  return LiveDetailsDisplay().cursor_positions;
}

// decomp: vs_mainMenu_statusViewNavigationMap (MENU/MAINMENU.PRG
// src/MENU/MAINMENU.PRG/2D10.c:825): the module image values.
StatusViewNavigation& StatusViewNavigationTable() {
  return LiveDetailsDisplay().navigation;
}
}  // namespace VS::Menu::Framework
