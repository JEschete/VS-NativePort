#pragma once
#include "Items/ItemRecords.hpp"
#include "Menu/Status/ComponentDescriptions.hpp"

namespace VS::Menu::Framework {
struct Context;
}  // namespace VS::Menu::Framework

namespace VS::Menu::Status {  // NOLINT(readability-identifier-naming)
[[nodiscard]] ComponentDescription DescribeWeaponComponent(
    Framework::Context& framework, int row, const Items::WeaponLoadout& weapon);
[[nodiscard]] ComponentDescription DescribeShieldComponent(
    Framework::Context& framework, int row, const Items::ShieldLoadout& shield);
int IsLiveDetailElementSelectable(int element, int flags);
}  // namespace VS::Menu::Status
