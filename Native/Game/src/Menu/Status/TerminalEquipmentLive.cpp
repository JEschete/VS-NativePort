#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "Items/EquipmentStats.hpp"
#include "Items/ItemRecordsLive.hpp"
#include "Menu/Framework/ItemRowsLiveHost.hpp"
#include "Menu/Framework/ItemRowsLiveState.hpp"
#include "Menu/Status/ComponentDescriptionsLive.hpp"
#include "Menu/Status/DetailTransitions.hpp"
#include "Menu/Status/DetailTransitionsLive.hpp"
#include "Menu/Status/TerminalControllersLiveInternal.hpp"
#include "Menu/TextBoxTextLive.hpp"

// NOLINTNEXTLINE(readability-identifier-naming): the catalog's component.
namespace VS::Menu::Status::terminal_live {
namespace {
constexpr int kWeapon = 0;
constexpr int kShield = 1;
constexpr int kFirstArmor = 2;
constexpr std::int32_t kEquipmentListStyle = 0x19142;

[[nodiscard]] std::span<const std::uint8_t> ByteView(const void* data,
                                                     std::size_t count) {
  return {static_cast<const std::uint8_t*>(data), count};
}
[[nodiscard]] int LimbRows(const VS::Battle::ActorStats& actor) {
  std::vector<LimbName> names(actor.limbs.size());
  for (std::size_t index = 0; index < names.size(); ++index) {
    names[index] = {actor.limbs[index].name_index,
                    actor.limbs[index].display_name,
                    actor.limbs[index].compact_name};
  }
  return LimbCount(names);
}
[[nodiscard]] std::span<const std::uint8_t> Resolve(
    Framework::TextRef ref, std::span<std::uint8_t> buffer,
    const VS::Battle::ActorStats& actor, Framework::LiveItemRowsHost& host) {
  if (ref.source == Framework::TextSource::kBuffer) {
    return ref.offset < buffer.size() ? Encoded(buffer.subspan(ref.offset))
                                      : std::span<const std::uint8_t>{};
  }
  if (ref.source == Framework::TextSource::kWeaponName) {
    return Encoded(
        ByteView(actor.weapon.name.data(), actor.weapon.name.size()));
  }
  return Encoded(host.TextBytes(ref));
}

class EquipmentHost final : public HostBase<EquipmentTerminalHost> {
 public:
  EquipmentHost() = default;
  EquipmentHost(TerminalFrame& frame, TerminalView& view,
                Framework::Context& context)
      : HostBase(frame, view, &context) {}

  std::span<Framework::MenuRow> Rows() override {
    if (!Workspace()) {
      return {};
    }
    return framework_context != nullptr
               ? framework_context->host.Rows()
               : std::span(&Framework::LiveMenuRow(0), Framework::kRowCount);
  }
  bool HideHud() override {
    Invoke([] { Battle::SetLiveHudHidden(1); });
    return true;
  }
  bool HoistRow(int row) override {
    if (!Workspace()) {
      return false;
    }
    Nest([this, row] {
      if (framework_context != nullptr) {
        HoistOwnedEquipmentRow(*framework_context, row);
      } else {
        HoistLiveEquipmentRow(row);
      }
    });
    return true;
  }
  bool InitializeDetail(int row, int pages) override {
    constexpr int kWeaponTitle = 9;
    constexpr int kArmorTitle = 11;
    if (!Workspace() || terminal_live::StatusText(
                            row < 2 ? row + kWeaponTitle : kArmorTitle, true)
                            .empty()) {
      return false;
    }
    Nest([this, row, pages] {
      if (framework_context != nullptr) {
        InitializeOwnedDetailPanel(*framework_context, row, pages);
      } else {
        InitializeLiveDetailPanel(row, pages);
      }
    });
    return true;
  }
  bool DpPpBars(int command) override {
    Invoke([command] { Framework::UpdateLiveDpPpBars(command); });
    return true;
  }
  bool EquipmentStats(int row) override {
    auto* actor = Selected();
    if (actor == nullptr || !ValidRow(*actor, row)) {
      return false;
    }
    Invoke([=] {
      if (row == kWeapon) {
        Framework::PopulateLiveWeaponStats(&actor->weapon);
      } else if (row == kShield) {
        Framework::PopulateLiveShieldStats(&actor->shield);
      } else if (row - kFirstArmor < LimbRows(*actor)) {
        Framework::PopulateLiveArmorStats(
            &actor->limbs[row - kFirstArmor].armor);
      } else {
        Framework::PopulateLiveAccessoryStats(&actor->accessory);
      }
    });
    return true;
  }
  bool ComponentRow(int equipment, int part, bool slide) override {
    auto* actor = Selected();
    if (actor == nullptr || !ItemText() || !Workspace()) {
      return false;
    }
    constexpr int kWeaponParts = 5;
    if (equipment < 0 || equipment > kShield || part < 1 ||
        part > kWeaponParts) {
      return false;
    }
    const bool absent =
        equipment == kWeapon
            ? part >= 3 && part - 3 >= static_cast<std::uint8_t>(
                                           actor->weapon.grip.gem_slots)
            : part > static_cast<std::uint8_t>(actor->shield.base.gem_slots);
    auto* context = framework_context;
    auto* row = Nest([=] {
      Framework::LiveItemRowsHost items(context);
      return equipment == kWeapon
                 ? SetWeaponComponentRow(items, part, actor->weapon, slide)
                 : SetShieldGemRow(items, part, actor->shield, slide);
    });
    return row != nullptr || absent;
  }
  bool Deactivate(int row) override {
    if (!Workspace()) {
      return false;
    }
    if (framework_context != nullptr) {
      OnContext([row](Framework::Context& context) {
        Framework::DeactivateRow(context, row);
      });
      return true;
    }
    Invoke([row] { Framework::DeactivateLiveRow(row); });
    return true;
  }
  std::span<std::uint8_t> DescriptionBuffer() override {
    if (!Workspace()) {
      return {};
    }
    if (framework_context != nullptr) {
      return framework_context->host.Strings();
    }
    const std::span<char> strings =
        VS::Menu::Framework::SessionWorkspace().strings;
    return {reinterpret_cast<std::uint8_t*>(strings.data()), strings.size()};
  }
  std::optional<TerminalRowText> FormatRow(
      int row, std::span<std::uint8_t> buffer) override {
    auto* actor = Selected();
    if (actor == nullptr || !ValidRow(*actor, row) || !ItemText() ||
        buffer.size() < Framework::kRowDescriptionBufferBytes) {
      return std::nullopt;
    }
    Framework::LiveItemRowsHost items(framework_context);
    const auto text = Nest([&] { return Format(*actor, row, buffer, items); });
    TerminalRowText row_text{{}, {}, text.row_type, text.name_id, text.help_id};
    if (text.name) row_text.name = Resolve(*text.name, buffer, *actor, items);
    if (text.description) {
      row_text.description = Resolve(*text.description, buffer, *actor, items);
    }
    if (!row_text.Complete()) return std::nullopt;
    return row_text;
  }
  Framework::MenuRow* CreateRow(const Framework::RowPlacement& placement,
                                std::span<const std::uint8_t> text,
                                std::string_view name_id) override {
    if (!Workspace() || placement.row < 0 ||
        static_cast<std::size_t>(placement.row) >= Framework::kRowCount ||
        (name_id.empty() && Encoded(text).empty())) {
      return nullptr;
    }
    if (!name_id.empty()) {
      return Nest([&] {
        Framework::LiveItemRowsHost host(framework_context);
        return host.SetMenuItemLabel(placement, name_id);
      });
    }
    if (framework_context != nullptr) {
      return OnContext([&placement, text](Framework::Context& context) {
        return &Framework::SetMenuItem(context, placement, Encoded(text));
      });
    }
    return Invoke([&placement, text] {
      return &Framework::SetLiveMenuItemText(placement, text);
    });
  }
  bool ShowItemHelp(std::string_view id,
                    std::span<const std::uint8_t> detail) override {
    return Nest([&] {
      const auto shown = ShowLiveInformationHelp(id, detail);
      if (!shown) Refuse(shown.error());
      return shown.has_value();
    });
  }
  bool CreateList(std::span<const TerminalRowText> rows,
                  std::span<const std::int32_t> flags) override {
    if (!Workspace() || rows.empty() || rows.size() != flags.size()) {
      return false;
    }
    std::vector<Framework::RowText> row_text(rows.size());
    for (std::size_t index = 0; index < rows.size(); ++index) {
      const auto& row = rows[index];
      if ((row.name_id.empty() && Encoded(row.name).empty()) ||
          (!row.help_id && Encoded(row.description).empty())) {
        return false;
      }
      row_text[index] = {row.name, row.description, row.name_id, row.help_id};
    }
    const auto create = [&](Framework::Context& context) {
      Framework::CreateMenuRows(context, static_cast<int>(rows.size()),
                                kEquipmentListStyle, row_text, flags);
      return context.host.HasItems(Framework::ItemList::kRows);
    };
    return framework_context
               ? OnContext(create)
               : Invoke([&] { return Framework::WithLiveContext(create); });
  }
  std::optional<int> NavigateDetail(std::uint8_t selected,
                                    std::uint32_t flags) override {
    const Framework::StatusViewNavigation links =
        VS::Menu::Framework::StatusViewNavigationTable();
    return NavigateDetailElements(
        {selected, flags, frame.repeat, frame.stat_page, links});
  }
  TerminalRowText DescribeComponent(int equipment, int component) override {
    auto* actor = Selected();
    if (actor == nullptr || !ValidRow(*actor, equipment) || !Workspace() ||
        !ItemText()) {
      return {};
    }
    const auto describe = [&](Framework::Context& ctx) -> TerminalRowText {
      Framework::LiveItemRowsHost host(&ctx);
      ComponentDescription ref;
      if (equipment == kWeapon) {
        ref = DescribeWeaponComponent(ctx, component, actor->weapon);
      } else if (equipment == kShield) {
        ref = DescribeShieldComponent(ctx, component, actor->shield);
      } else if (equipment - kFirstArmor < LimbRows(*actor)) {
        ref =
            ArmorDescription(host, actor->limbs[equipment - kFirstArmor].armor,
                             host.StringBuffer());
      } else {
        ref = AccessoryDescription(host, actor->accessory, host.StringBuffer());
      }
      if (!ref) return {};
      return {{}, Encoded(host.TextBytes(*ref)), 0, {}, ref->help_id};
    };
    return framework_context
               ? OnContext(describe)
               : Invoke([&] { return Framework::WithLiveContext(describe); });
  }
  std::span<const std::uint8_t> HelpText(int index) override {
    if (!ItemText()) {
      return {};
    }
    Framework::LiveItemRowsHost items;
    const auto ref = Framework::ItemHelpEntry(items.HelpText(), index);
    return ref ? Encoded(items.TextBytes(*ref))
               : std::span<const std::uint8_t>{};
  }
  bool Tabs() override {
    if (!RenderSpace()) {
      return false;
    }
    if (framework_context != nullptr) {
      OnContext([](Framework::Context& context) {
        Framework::DrawTabNavigation(context, 1);
      });
      return true;
    }
    Invoke([] { Framework::DrawLiveTabNavigation(1); });
    return true;
  }
  bool ExitDetail() override {
    if (!Workspace()) {
      return false;
    }
    Nest([this] {
      if (framework_context != nullptr) {
        ExitOwnedEquipmentDetails(*framework_context, true);
      } else {
        ExitLiveEquipmentDetails(1);
      }
    });
    return true;
  }
  bool ComparisonStats(int actor) override {
    constexpr int kComparedActorBase = 16;
    if (Stats(actor - kComparedActorBase) == nullptr) {
      return false;
    }
    Invoke([actor] { Framework::SetLiveActorComparisonStats(actor); });
    return true;
  }
  std::optional<int> SelectedRow() override {
    if (!Workspace()) {
      return std::nullopt;
    }
    if (framework_context != nullptr) {
      return OnContext([](Framework::Context& context) {
        return Framework::GetSelectedRow(context);
      });
    }
    return Invoke([] { return Framework::LiveSelectedRow(); });
  }
  bool StoreCursor() override {
    if (!Workspace()) {
      return false;
    }
    if (framework_context != nullptr) {
      OnContext([](Framework::Context& context) {
        static_cast<void>(Framework::CloseRowsAndRememberCursor(context));
      });
      return true;
    }
    Invoke(
        [] { static_cast<void>(Framework::CloseLiveRowsAndRememberCursor()); });
    return true;
  }

 private:
  VS::Battle::ActorStats* Selected() { return Stats(frame.selected_actor - 1); }
  static bool ValidRow(const VS::Battle::ActorStats& actor, int row) {
    const int count =
        LimbRows(actor) + 2 + Items::HasEquipment(actor.accessory.accessory);
    return row >= 0 && row < count;
  }
  static Framework::ItemRowText Format(const VS::Battle::ActorStats& actor,
                                       int row, std::span<std::uint8_t> buffer,
                                       Framework::LiveItemRowsHost& items) {
    if (row == kWeapon) {
      auto text = Framework::FormatWeaponRow(items, actor.weapon, buffer);
      text.name =
          Framework::TextRef{.source = Framework::TextSource::kWeaponName};
      return text;
    }
    if (row == kShield) {
      return Framework::FormatShieldRow(items, actor.shield, buffer);
    }
    if (row - kFirstArmor < LimbRows(actor)) {
      return Framework::FormatArmorRow(
          items, actor.limbs[row - kFirstArmor].armor, buffer);
    }
    Items::ArmorLoadout accessory{};
    Items::BuildArmorStatsFromPart(
        accessory, {.equipment = actor.accessory.accessory,
                    .material = actor.accessory.accessory.material});
    return Framework::FormatArmorRow(items, accessory, buffer);
  }
};
}  // namespace
}  // namespace VS::Menu::Status::terminal_live

// NOLINTNEXTLINE(readability-identifier-naming): the catalog's component.
namespace VS::Menu::Status {
// decomp: equipmentDetailScreen (src/MENU/MENU4.PRG/120.c:1485; was
// _equipmentDetailScreen)
int LiveUpdateEquipmentDetails(int row) {
  if (!terminal_live::Workspace()) {
    return 0;
  }
  terminal_live::EquipmentHost host;
  return terminal_live::Report(
      "equipment details",
      UpdateEquipmentDetails(terminal_live::TerminalState().detail, host, row));
}
// decomp: equipmentScreen (src/MENU/MENU4.PRG/120.c:1877; was _equipmentScreen)
int LiveUpdateEquipmentList(int element) {
  if (!terminal_live::Workspace()) {
    return 0;
  }
  terminal_live::EquipmentHost host;
  return terminal_live::Report(
      "equipment list",
      UpdateEquipmentList(terminal_live::TerminalState().list,
                          terminal_live::TerminalState().detail, host,
                          element));
}
int LiveUpdateOwnedEquipmentList(Framework::Context& context,
                                 EquipmentListState& list,
                                 EquipmentDetailState& detail,
                                 TerminalFrame& frame, TerminalView& view,
                                 int element) {
  if (!terminal_live::Workspace()) {
    return 0;
  }
  terminal_live::EquipmentHost host(frame, view, context);
  return terminal_live::Report(
      "equipment list", UpdateEquipmentList(list, detail, host, element));
}
}  // namespace VS::Menu::Status
