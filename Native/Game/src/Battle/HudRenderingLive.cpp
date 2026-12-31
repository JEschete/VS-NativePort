// Hand-maintained (tools/port/owned.csv).
#include "Battle/HudRenderingLive.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <optional>
#include <span>

#include "Actors/ActorTableLive.hpp"
#include "Battle/AbilitiesLive.hpp"
#include "Battle/AbilityState.hpp"
#include "Battle/ActionCatalogLive.hpp"
#include "Battle/ActionMenu.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Hud.hpp"
#include "Battle/HudLayout.hpp"
#include "Battle/HudRendering.hpp"
#include "Core/Diagnostics.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Magic.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldText.hpp"
#include "Render/InterfaceArt.hpp"
#include "Render/UiLayout.hpp"
#include "Render/UiPrimitives.hpp"

namespace VS::Battle {
bool SubmitHudGauge(Render::OverlayLayer layer,
                    const Render::StatGaugeRequest& gauge) {
  std::array<std::uint32_t, kHudGaugeCount> palette{};
  if (gauge.color_index >= palette.size()) return false;
  palette.at(gauge.color_index) = static_cast<std::uint32_t>(
      std::span(VS::Render::kStatGaugeColors)[gauge.color_index]);
  const auto layout = Render::LayoutStatGauge(palette, gauge);
  return layout &&
         Render::SubmitFieldOverlay(layer, Render::GaugePolygons(*layout));
}

bool SubmitHudNumber(Render::OverlayLayer layer,
                     const Render::NumberLayout& layout) {
  const auto* field = Render::LiveFieldText();
  if (!field || layout.result.truncated ||
      layout.count > layout.glyphs.size()) {
    return false;
  }
  std::array<Render::DrawPolygon, Render::kMaxDecimalDigits> digits;
  for (std::size_t i = 0; i < layout.count; ++i) {
    const auto digit = Render::LayoutNumericGlyph(layout.glyphs.at(i));
    digits.at(i) = field->Art().Sprite({.uv = digit.uv}, digit.geometry);
  }
  return Render::SubmitFieldOverlay(layer,
                                    std::span(digits).first(layout.count));
}

namespace {
using Render::OverlayLayer;
constexpr int kSeparatorFont = 2;
// vs_battle_chainAbilitiesUnlocked reads fourteen of each sixteen-byte row.
constexpr std::size_t kQueriedBattleAbilities = 14;
constexpr int kFirstWeaponBreakArt = 0xB8;
constexpr int kWeaponBreakArtCount = 4;

[[noreturn]] void Refuse(const char* message) {
  VS::Core::Errorf("battle.hud", "%s", message);
  std::abort();
}

std::size_t GaugeIndex(HudGaugeKind kind) {
  const auto index = static_cast<std::size_t>(kind);
  if (index >= kHudGaugeCount) Refuse("Gauge kind is outside the HUD layout");
  return index;
}

bool DrawSpriteAt(OverlayLayer layer, Render::InterfaceSample texture,
                  const Render::InterfaceSprite& sprite) {
  const auto* field = Render::LiveFieldText();
  if (!field) Refuse("HUD sprite requires a field scene");
  return Render::SubmitFieldOverlay(
      layer, std::array{field->Art().Sprite(texture, sprite)});
}

class LiveHudGaugeWorld final : public HudGaugeWorld {
 public:
  std::optional<std::int32_t> GaugePosition(HudGaugeKind kind) override {
    return std::span(VS::Battle::hudGaugePositions)[GaugeIndex(kind)];
  }
  std::int32_t SlideOffset() override { return VS::Battle::hudSlideOffset; }

  bool DrawGauge(const Render::StatGaugeRequest& gauge) override {
    if (gauge.color_index >= kHudGaugeCount) {
      Refuse("Gauge colour is outside the HUD palette");
    }
    return SubmitHudGauge(OverlayLayer::kHudGauge, gauge);
  }

  std::optional<std::int32_t> DrawNumber(
      const Render::NumberRequest& number) override {
    const auto layout = Render::LayoutNumber(number);
    if (layout.result.truncated) {
      Refuse("HUD number does not terminate its decimal digit loop");
    }
    if (!Render::LiveFieldText()) Refuse("HUD number requires a field scene");
    if (!SubmitHudNumber(OverlayLayer::kHudNumber, layout)) {
      return std::nullopt;
    }
    return layout.result.next_position;
  }

  bool DrawSeparator(std::int32_t position) override {
    const auto separator = Render::LayoutNumericGlyph(
        {.font = kSeparatorFont, .position = position, .digit = 0});
    return DrawSpriteAt(OverlayLayer::kHudGauge, {.uv = separator.uv},
                        separator.geometry);
  }

  std::optional<HudGaugeLabelGeometry> LabelGeometry(
      HudGaugeKind kind) override {
    const auto index = GaugeIndex(kind);
    return HudGaugeLabelGeometry{
        .position = std::span(VS::Battle::hudGaugeLabelPositions)[index],
        .width = static_cast<std::uint8_t>(
            std::span(VS::Battle::hudGaugeLabelWidths)[index])};
  }

  bool DrawLabel(HudGaugeKind kind,
                 const Render::InterfaceSprite& sprite) override {
    if (!LiveHudEditor().ShowLabels()) return true;
    const auto u = static_cast<std::uint8_t>(
        std::span(VS::Battle::hudGaugeLabelTexU)[GaugeIndex(kind)]);
    return DrawSpriteAt(
        OverlayLayer::kHudGauge,
        {.palette = Render::InterfacePalette::kCompact, .uv = u}, sprite);
  }
};

class LiveHudIconWorld final : public HudStatusIconWorld {
 public:
  std::int32_t SlideOffset() override { return VS::Battle::hudSlideOffset; }
  std::optional<std::uint16_t> StatusIconTexture(std::size_t icon) override {
    if (icon >= kHudStatusIconCount) return std::nullopt;
    return std::span(VS::Battle::statusIconTexOffsets)[icon];
  }
  bool DrawSprite(HudSpriteLayer layer, const HudSprite& sprite) override {
    const bool status = layer == HudSpriteLayer::kStatus;
    return DrawSpriteAt(
        status ? OverlayLayer::kHudStatus : OverlayLayer::kShortcut,
        sprite.texture, sprite.geometry);
  }
};

bool ActionUnlocked(int action) {
  if (action < 0) Refuse("Shortcut unlock references a negative action");
  return VS::Battle::LiveActionUnlocked(action);
}

std::span<const std::uint8_t> SpellOwner(const std::uint8_t* ids) {
  const std::array<std::span<const std::uint8_t>, 4> owners{
      VS::Menu::Magic::warlockSpellIds, VS::Menu::Magic::shamanSpellIds,
      VS::Menu::Magic::sorcererSpellIds, VS::Menu::Magic::enchanterSpellIds};
  const auto address = reinterpret_cast<std::uintptr_t>(ids);
  for (const auto owner : owners) {
    const auto base = reinterpret_cast<std::uintptr_t>(owner.data());
    if (address >= base && address - base < owner.size()) {
      return owner.subspan(address - base);
    }
  }
  Refuse("Used shortcut spell row has no bounded spell-table owner");
}

void CheckSpellReadiness(int spell_class) {
  const auto index = static_cast<std::size_t>(spell_class);
  if (index >= std::size(VS::Battle::spellClassCounts)) {
    Refuse("Shortcut spell class is outside its table");
  }
  const auto count = std::span(VS::Battle::spellClassCounts)[index];
  if (count == 0) return;
  const auto owner =
      SpellOwner(std::span(VS::Battle::spellClassSpellIds)[index]);
  for (std::size_t spell = 0; spell < count; ++spell) {
    if (spell >= owner.size()) {
      Refuse("Used shortcut spell entry is outside its bounded owner");
    }
    if (ActionUnlocked(owner[spell])) return;
  }
}

class LiveHudShortcutWorld final : public HudShortcutWorld {
 public:
  std::optional<std::uint32_t> ActionRestrictions() override {
    const auto* actor = VS::Battle::characterState;
    if (actor == nullptr || actor->stats == nullptr ||
        actor->model == nullptr ||
        Actors::LiveActorRecord(0, "ShortcutIconBrightness") == nullptr) {
      Refuse(
          "Shortcut restrictions require the current actor, stats and model");
    }
    return static_cast<std::uint32_t>(
        Menu::Framework::LiveActionRestrictionFlags(0));
  }
  std::optional<bool> HasSpellClass(int spell_class) override {
    CheckSpellReadiness(spell_class);
    return LiveHasUnlockedSpellClass(spell_class) != 0;
  }
  std::optional<bool> HasBattleAbility(AbilityKind kind) override {
    const auto ids = kind == AbilityKind::kChain
                         ? std::span(VS::Battle::chainAbilityActionIds)
                         : std::span(VS::Battle::defenseAbilityActionIds);
    for (const char id : ids.first<kQueriedBattleAbilities>()) {
      if (ActionUnlocked(static_cast<std::uint8_t>(id))) break;
    }
    return LiveHasUnlockedBattleAbility(kind == AbilityKind::kDefense ? 1
                                                                      : 0) != 0;
  }
  std::optional<bool> HasWeaponBreakArt() override {
    const auto* actor = VS::Battle::characterState;
    if (actor == nullptr) Refuse("Break-art shortcut has no current actor");
    const int first =
        kFirstWeaponBreakArt +
        (actor->equipped_weapon_category - 1) * kWeaponBreakArtCount;
    for (int tier = 0; tier < kWeaponBreakArtCount; ++tier) {
      if (ActionUnlocked(first + tier)) break;
    }
    return LiveHasUnlockedWeaponBreakArt() != 0;
  }
};
}  // namespace

// decomp: F01354 renderStatBar (src/BATTLE/BATTLE.PRG/5BF94.c:2639; was
// _renderStatBar).
void DrawLiveHudStatGauge(int color_index, int current, int maximum) {
  if (color_index < 0 ||
      static_cast<std::size_t>(color_index) >= kHudGaugeCount) {
    Refuse("Gauge kind is outside the HUD layout");
  }
  LiveHudGaugeWorld world;
  if (!DrawHudStatGauge(world, {.kind = static_cast<HudGaugeKind>(color_index),
                                .current = current,
                                .maximum = maximum})) {
    Refuse("HUD gauge requires its used layout and rendering services");
  }
}

// decomp: F01355 func_800C9CB4 (src/BATTLE/BATTLE.PRG/5BF94.c:2663).
void DrawLiveSlidingStatusIcon(int icon, int slide, int slot) {
  LiveHudIconWorld world;
  if (!DrawSlidingStatusIcon(world,
                             {.icon = icon, .slide = slide, .slot = slot})) {
    Refuse("Status icon requires its used texture and rendering services");
  }
}

// decomp: F01358 func_800C9EB8 (src/BATTLE/BATTLE.PRG/5BF94.c:2748).
int LiveShortcutIconBrightness(int shortcut) {
  LiveHudShortcutWorld world;
  const auto tone = ShortcutIconBrightness(world, shortcut);
  if (!tone.has_value()) Refuse("Shortcut brightness service was unavailable");
  return static_cast<int>(tone.value());
}

// decomp: F01360 func_800C9F98 (src/BATTLE/BATTLE.PRG/5BF94.c:2792).
void DrawLiveShortcutButtonMarker(int position, int brightness_transparency) {
  LiveHudIconWorld world;
  if (!DrawShortcutButtonMarker(world, position, brightness_transparency)) {
    Refuse("Shortcut button marker requires its rendering services");
  }
}
}  // namespace VS::Battle
