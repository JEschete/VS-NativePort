#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include "Content/BattleNotices.hpp"
#include "Content/JsonText.hpp"
#include "Content/TargetText.hpp"
#include "Extract/IndexedText.hpp"

namespace VS::Extract {
inline constexpr std::size_t kNoticeOffset = 0x835DC;
inline constexpr std::size_t kNoticeBytes = 0x83758 - kNoticeOffset;
inline constexpr std::size_t kBattleMenuOffset = 0x831DC;
inline constexpr std::size_t kBattleMenuBytes = 0x833B6 - kBattleMenuOffset;
inline constexpr IndexedText kTargetTable{
    0x82068,
    0x823AA - 0x82068,
    Content::kTargetTextIds,
    Content::kTargetRoles,
    Content::kTargetNumbers,
};

[[nodiscard]] std::expected<Content::JsonDocument, std::string>
DecodeBattleMenu(std::span<const std::byte> table);
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
EncodeBattleMenu(const Content::JsonDocument& strings);

struct BattleNoticeImport {
  Content::JsonDocument strings = Content::JsonDocument::object();
  Content::JsonDocument entries = Content::JsonDocument::array();
};

[[nodiscard]] std::expected<BattleNoticeImport, std::string>
DecodeBattleNotices(std::span<const std::byte> table);
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
RebuildBattleNotices(const BattleNoticeImport& imported);
[[nodiscard]] std::expected<void, std::string> ConvertBattleNotices(
    const std::filesystem::path& root, bool force);
}  // namespace VS::Extract
