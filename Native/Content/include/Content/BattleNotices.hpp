#pragma once

#include <array>
#include <expected>
#include <span>
#include <string>
#include <string_view>

#include "Content/ConversionManifest.hpp"
#include "Content/NativeText.hpp"

namespace VS::Content {
inline constexpr std::string_view kNoticeSource = "BATTLE/BATTLE.PRG";
inline constexpr std::string_view kNoticeImportId = "text.battle.notices";
inline constexpr char kNoticeImportPath[] = "text/battle-notices.import.json";
inline constexpr ConverterVersion kNoticeConverter{
    .name = "battle-notices-json",
    .version = 1,
};

// Message selection follows ChestInteractions and the no-target branch of
// TargetingLive. Identical original wording does not merge distinct roles.
enum class BattleNotice {
  kNoTargets,
  kChestBound,
  kChestKeyRequired,
  kChestSigilLocked,
  kChestUnlocked,
  kDoorBound,
  kDoorKeyRequired,
  kDoorKeyUnlocked,
  kDoorSigilRequired,
  kDoorSigilUnlocked,
  kDoorSpecialLocked
};

struct NoticeDefinition {
  BattleNotice role;
  std::string_view text;
  bool uses_item = false;
  std::string_view after_confirm{};
  int down = 0;
};

inline constexpr std::array kBattleNotices{
    NoticeDefinition{BattleNotice::kNoTargets,
                     "text.battle.notice.no-targets",
                     false,
                     {},
                     7},
    NoticeDefinition{BattleNotice::kChestBound,
                     "text.battle.notice.chest.bound"},
    NoticeDefinition{BattleNotice::kChestKeyRequired,
                     "text.battle.notice.chest.key-required", true},
    NoticeDefinition{BattleNotice::kChestSigilLocked,
                     "text.battle.notice.chest.sigil-locked"},
    NoticeDefinition{BattleNotice::kChestUnlocked,
                     "text.battle.notice.chest.unlocked", true},
    NoticeDefinition{BattleNotice::kDoorBound, "text.battle.notice.door.bound"},
    NoticeDefinition{BattleNotice::kDoorKeyRequired,
                     "text.battle.notice.door.key-required", true},
    NoticeDefinition{BattleNotice::kDoorKeyUnlocked,
                     "text.battle.notice.door.key-unlocked", true},
    NoticeDefinition{BattleNotice::kDoorSigilRequired,
                     "text.battle.notice.door.sigil-required", true},
    NoticeDefinition{BattleNotice::kDoorSigilUnlocked,
                     "text.battle.notice.door.sigil-unlocked", true,
                     "text.battle.notice.door.sigil-consumed"},
    NoticeDefinition{BattleNotice::kDoorSpecialLocked,
                     "text.battle.notice.door.special-locked"},
};

struct BattleNoticeText {
  NativeText first;
  NativeText after_confirm;
  int down = 0;
};

// Main-menu command order, RestrictionFlagsOf bits, then ActionKinds order.
inline constexpr std::array<std::string_view, 11> kCommandTitles{
    "text.battle.menu.magic",
    "text.battle.menu.break-arts",
    "text.battle.menu.battle-abilities",
    "text.battle.menu.items",
    "text.battle.menu.status",
    "text.battle.menu.map",
    "text.battle.menu.data",
    "text.battle.menu.options",
    "text.battle.menu.score",
    "text.battle.menu.quick-manual",
    "text.battle.menu.debug",
};
inline constexpr std::string_view kDisabledCommand{"text.battle.menu.disabled"};
inline constexpr std::array<std::string_view, 10> kCommandReasons{
    "text.battle.menu.reason.reserved-first",
    "text.battle.menu.reason.cube",
    "text.battle.menu.reason.hanging",
    "text.battle.menu.reason.sheathed",
    "text.battle.menu.reason.reserved-middle",
    "text.battle.menu.reason.mp",
    "text.battle.menu.reason.hp",
    "text.battle.menu.reason.silence",
    "text.battle.menu.reason.paralysis",
    "text.battle.menu.reason.paling",
};
inline constexpr std::array<std::string_view, 8> kActionMessages{
    "text.battle.menu.action.none",        "text.battle.menu.action.spell",
    "text.battle.menu.action.ability",     "text.battle.menu.action.break-art",
    "text.battle.menu.action.weapon-pp",   "text.battle.menu.action.item",
    "text.battle.menu.action.base-attack", "text.battle.menu.action.trap",
};
inline constexpr std::string_view kMasteredMessage{
    "text.battle.menu.spell-mastered",
};
[[nodiscard]] std::expected<void, std::string> ValidateBattleMenu(
    const NativeTextCatalog& catalog);
[[nodiscard]] std::expected<NativeText, std::string> BindDisabledCommand(
    const NativeTextCatalog& catalog, std::size_t reason);
[[nodiscard]] std::expected<NativeText, std::string> BindActionNotice(
    const NativeTextCatalog& catalog, std::size_t kind, bool mastered,
    std::string_view action);

[[nodiscard]] std::expected<void, std::string> ValidateBattleNotices(
    const NativeTextCatalog& catalog);
[[nodiscard]] std::expected<void, std::string> CheckBattleNoticeRegistration(
    const ConversionManifest& manifest);
[[nodiscard]] std::expected<BattleNoticeText, std::string> BindBattleNotice(
    const NativeTextCatalog& catalog, BattleNotice role,
    std::span<const TextToken> item = {});
}  // namespace VS::Content
