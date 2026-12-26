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

[[nodiscard]] std::expected<void, std::string> ValidateBattleNotices(
    const NativeTextCatalog& catalog);
[[nodiscard]] std::expected<void, std::string> CheckBattleNoticeRegistration(
    const ConversionManifest& manifest);
[[nodiscard]] std::expected<BattleNoticeText, std::string> BindBattleNotice(
    const NativeTextCatalog& catalog, BattleNotice role,
    std::span<const TextToken> item = {});
}  // namespace VS::Content
