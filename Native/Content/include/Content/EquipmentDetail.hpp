#pragma once

#include <expected>
#include <string>
#include <string_view>

#include "Content/NativeText.hpp"

namespace VS::Content {
// The IDs refer to static equipment roles. A material supplied directly by
// a mod is the one value that must be copied from the originating catalog.
struct EquipmentDetail {
  std::string_view line{};
  std::string_view prefix{};
  std::string_view title{};
  std::string_view category{};
  std::string_view damage{};
  std::string_view hands{};
  std::string_view grip{};
  std::string_view material{};
  NativeText material_name{};
  [[nodiscard]] bool empty() const { return line.empty(); }
  friend bool operator==(const EquipmentDetail&,
                         const EquipmentDetail&) = default;
};

[[nodiscard]] std::expected<NativeText, std::string> BindEquipmentHelp(
    const NativeTextCatalog& catalog, std::string_view help,
    const EquipmentDetail& detail);
}  // namespace VS::Content
