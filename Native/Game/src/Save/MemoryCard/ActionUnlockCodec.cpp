#include "Save/MemoryCard/ActionUnlockCodec.hpp"

#include <format>
#include <functional>
#include <set>
#include <string>

namespace VS::Save::MemoryCard {

static_assert(kActionUnlockBytes * 8 == Content::kActionCount);

// decomp: SLUS_010.40 vs_main_captureSaveState (src/SLUS_010.40/main.c:1237;
// was func_80042CB0), the learned-action loop. The original shifts a char held
// in a register; the copied C read four bytes through `*(int*)&actionsLearned`.
std::expected<ActionUnlockImage, std::string> EncodeActionUnlocks(
    const std::set<std::string, std::less<>>& identities,
    const Content::ActionCatalog& catalog) {
  ActionUnlockImage image{};
  for (const auto& identity : identities) {
    if (catalog.RuleByIdentity(identity) == nullptr) {
      return std::unexpected(std::format(
          "unlocked action '{}' is not in the action catalog", identity));
    }
    const auto legacy = catalog.LegacyId(identity);
    if (!legacy) {
      return std::unexpected(std::format(
          "unlocked action '{}' has no original memory-card action number",
          identity));
    }
    const auto byte = static_cast<std::size_t>(*legacy) / 8;
    const auto bit = static_cast<unsigned>(*legacy) % 8;
    image.at(byte) |= static_cast<std::byte>(0x80u >> bit);
  }
  return image;
}

std::expected<std::set<std::string, std::less<>>, std::string>
DecodeActionUnlocks(std::span<const std::byte> image,
                    const Content::ActionCatalog& catalog) {
  if (image.size() != kActionUnlockBytes) {
    return std::unexpected("memory-card action unlock image has wrong size");
  }
  std::set<std::string, std::less<>> identities;
  for (std::size_t byte = 0; byte < image.size(); ++byte) {
    const auto bits = std::to_integer<std::uint8_t>(image[byte]);
    for (unsigned bit = 0; bit < 8; ++bit) {
      if ((bits & (0x80u >> bit)) == 0) continue;
      const auto legacy = static_cast<int>(byte * 8 + bit);
      const auto* rule = catalog.Rule(legacy);
      if (rule == nullptr) {
        return std::unexpected(std::format(
            "memory-card action number {} has no catalog identity", legacy));
      }
      identities.emplace(rule->id);
    }
  }
  return identities;
}

}  // namespace VS::Save::MemoryCard
