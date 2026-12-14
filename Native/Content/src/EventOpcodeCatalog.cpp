// The catalog's lookups (Content/EventOpcodeCatalog.hpp holds the data).

#include "Content/EventOpcodeCatalog.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "Content/EventScript.hpp"

namespace VS::Content {
namespace {

using event_catalog::kOpcodes;

constexpr std::size_t kCodes = 256;
constexpr std::uint8_t kNoOpcode = 0xFF;

// kOpcodes' index of each code, or kNoOpcode.
constexpr auto kByCode = [] {
  static_assert(kOpcodes.size() < kNoOpcode);
  std::array<std::uint8_t, kCodes> index{};
  index.fill(kNoOpcode);
  for (std::size_t at = 0; at < kOpcodes.size(); ++at) {
    index.at(kOpcodes.at(at).code) = static_cast<std::uint8_t>(at);
  }
  return index;
}();

}  // namespace

const EventOpcodeSpec* FindEventOpcode(std::uint8_t code) {
  const std::uint8_t at = kByCode.at(code);
  return at == kNoOpcode ? nullptr : &kOpcodes.at(at);
}

const EventOpcodeSpec* FindEventOpcode(std::string_view name) {
  const auto found = std::ranges::find(kOpcodes, name, &EventOpcodeSpec::name);
  return found == kOpcodes.end() ? nullptr : &*found;
}

std::span<const EventOpcodeSpec> EventOpcodes() { return kOpcodes; }

std::optional<std::size_t> EventArgumentIndex(const EventOpcodeSpec& spec,
                                              std::string_view name) {
  const auto found =
      std::ranges::find(spec.arguments, name, &EventArgumentSpec::name);
  if (found == spec.arguments.end()) return std::nullopt;
  return static_cast<std::size_t>(found - spec.arguments.begin());
}

}  // namespace VS::Content
