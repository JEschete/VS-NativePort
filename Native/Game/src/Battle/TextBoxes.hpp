#pragma once
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>

#include "Content/BattleNotices.hpp"
#include "Render/NativeTextLayout.hpp"

namespace VS::Battle {
// decomp: D_800EBDDC (src/BATTLE/BATTLE.PRG/5BF94.c:389): a halfword offset
// per message, then the encoded messages; entry 0 is the no-target message.
struct NoticePages {
  Render::TextLayout current;
  std::optional<Render::TextLayout> next;
  int lines = 0;
};

[[nodiscard]] std::expected<NoticePages, std::string> LayoutBattleNotice(
    const Content::NativeTextCatalog& catalog, Content::BattleNotice role,
    std::span<const Content::TextToken> item,
    std::span<const std::uint16_t> advances);
[[nodiscard]] std::expected<NoticePages, std::string> LiveBattleNotice(
    Content::BattleNotice role, std::int32_t original_item);
[[nodiscard]] std::expected<NoticePages, std::string> LiveActionNotice(
    std::int32_t action, bool mastered);
}  // namespace VS::Battle
