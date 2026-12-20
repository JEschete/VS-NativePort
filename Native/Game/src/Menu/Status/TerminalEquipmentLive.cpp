#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "Items/EquipmentStats.hpp"
#include "Items/ItemRecordsLive.hpp"
#include "Menu/Framework/ItemRowsLiveHost.hpp"
#include "Menu/Framework/ItemRowsLiveState.hpp"
#include "Menu/Status/ComponentDescriptionsLive.hpp"
#include "Menu/Status/DetailTransitions.hpp"
#include "Menu/Status/DetailTransitionsLive.hpp"
#include "Menu/Status/TerminalControllersLiveInternal.hpp"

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
[[nodiscard]] std::span<const std::uint8_t> Slice(
    std::span<const std::uint8_t> bank, const void* pointer) {
  const auto start = reinterpret_cast<std::uintptr_t>(bank.data());
  const auto address = reinterpret_cast<std::uintptr_t>(pointer);
  if (pointer == nullptr || address < start || address - start >= bank.size()) {
    return {};
  }
  return Encoded(bank.subspan(address - start));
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
    if (!text.name || !text.description) {
      return std::nullopt;
    }
    auto name = Resolve(*text.name, buffer, *actor, items);
    auto description = Resolve(*text.description, buffer, *actor, items);
    if (name.empty() || description.empty()) {
      return std::nullopt;
    }
    return TerminalRowText{name, description, text.row_type};
  }
  Framework::MenuRow* CreateRow(const Framework::RowPlacement& placement,
                                std::span<const std::uint8_t> text) override {
    if (!Workspace() || placement.row < 0 ||
        static_cast<std::size_t>(placement.row) >= Framework::kRowCount ||
        Encoded(text).empty()) {
      return nullptr;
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
  bool CreateList(std::span<const TerminalRowText> rows,
                  std::span<const std::int32_t> flags) override {
    if (!Workspace() || rows.empty() || rows.size() != flags.size()) {
      return false;
    }
    std::vector<Framework::RowText> row_text(rows.size());
    std::vector<char*> strings(rows.size() * 2);
    std::vector<int> types(rows.size());
    for (std::size_t index = 0; index < rows.size(); ++index) {
      if (Encoded(rows[index].name).empty() ||
          Encoded(rows[index].description).empty()) {
        return false;
      }
      // The framework copies these synchronous borrows into its owned list.
      strings[index * 2] = reinterpret_cast<char*>(
          const_cast<std::uint8_t*>(rows[index].name.data()));
      strings[index * 2 + 1] = reinterpret_cast<char*>(
          const_cast<std::uint8_t*>(rows[index].description.data()));
      row_text[index] = {.name = rows[index].name,
                         .description = rows[index].description};
      types[index] = flags[index];
    }
    if (framework_context != nullptr) {
      return OnContext([&](Framework::Context& context) {
        Framework::CreateMenuRows(
            context, static_cast<int>(rows.size()), kEquipmentListStyle,
            std::span<const Framework::RowText>{row_text}.first(rows.size()),
            flags.first(rows.size()));
        return context.host.HasItems(Framework::ItemList::kRows);
      });
    }
    Invoke([&] {
      Framework::CreateLiveMenuRows(static_cast<int>(rows.size()),
                                    kEquipmentListStyle, strings.data(),
                                    types.data());
    });
    return VS::Menu::Framework::SessionItemRows().items != nullptr;
  }
  std::optional<int> NavigateDetail(std::uint8_t selected,
                                    std::uint32_t flags) override {
    const Framework::StatusViewNavigation links =
        VS::Menu::Framework::StatusViewNavigationTable();
    return NavigateDetailElements(
        {selected, flags, frame.repeat, frame.stat_page, links});
  }
  std::span<const std::uint8_t> DescribeComponent(int equipment,
                                                  int component) override {
    auto* actor = Selected();
    if (actor == nullptr || !ValidRow(*actor, equipment) || !Workspace() ||
        !ItemText()) {
      return {};
    }
    const char* text = Invoke([=, this] {
      if (equipment == kWeapon) {
        return framework_context != nullptr
                   ? SelectOwnedWeaponComponent(*framework_context, component,
                                                &actor->weapon)
                   : SelectLiveWeaponComponent(component, &actor->weapon);
      }
      if (equipment == kShield) {
        return framework_context != nullptr
                   ? SelectOwnedShieldComponent(*framework_context, component,
                                                &actor->shield)
                   : SelectLiveShieldComponent(component, &actor->shield);
      }
      if (equipment - kFirstArmor < LimbRows(*actor)) {
        return LiveArmorDescription(
            &actor->limbs[equipment - kFirstArmor].armor);
      }
      return LiveAccessoryDescription(&actor->accessory);
    });
    if (text == nullptr) {
      return {};
    }
    const auto buffer = DescriptionBuffer();
    auto view = Slice(buffer, text);
    if (view.empty()) {
      view = Slice(
          ByteView(VS::Menu::Framework::itemHelp, Framework::kItemHelpBytes),
          text);
    }
    if (view.empty()) {
      Refuse("component returned text outside its current owners");
    }
    return view;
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
