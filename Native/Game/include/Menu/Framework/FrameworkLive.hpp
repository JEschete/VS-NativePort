#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "Items/ItemRecords.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/Prompts.hpp"

namespace VS::Content {
struct NativeTextCatalog;
struct DiscFileExtent;
struct DiscQueueSlot;
}  // namespace VS::Content

namespace VS::Items {
struct LootListNode;
struct BattleLoot;
}  // namespace VS::Items

// Binds the menu framework (Framework.hpp) to its variables
// (FrameworkLiveState.hpp), native field layers, the disc queue, the text
// boxes, the battle interface and the submenus, in the shapes the copied
// menus and the battle flow call. Each entry runs the typed function on the
// session's State (SessionState()).
namespace VS::Menu::Framework {
struct ActionSelection;
enum class AshleyRenderMode : std::int32_t;
enum class Submenu : std::uint8_t;
struct Buttons;
struct Context;
struct MenuRow;
struct RowPlacement;
struct RowText;
struct SortStats;
struct MiscSortStats;

enum class MenuImageKind { kMainMenu, kSubmenu };

// Begins an owned image read; the returned queue record is a borrowed view.
[[nodiscard]] Content::DiscQueueSlot* BeginLiveMenuImageRead(
    MenuImageKind kind, Content::DiscFileExtent file);

// The typed live button snapshot in the menus' shape.
[[nodiscard]] Buttons LiveButtons();

// Work a registered entry runs on a context over the session's State.
class LiveWork {
 public:
  virtual void Run(Context& ctx) = 0;

 protected:
  LiveWork() = default;
  ~LiveWork() = default;
  LiveWork(const LiveWork&) = default;
  LiveWork& operator=(const LiveWork&) = default;
  LiveWork(LiveWork&&) = default;
  LiveWork& operator=(LiveWork&&) = default;
};

// Runs `work` as one Live entry: on the session's State (SessionState())
// through the live framework host.
void RunInLiveContext(LiveWork& work);

// A registered entry's body on one context over the session's State. The
// screens' helpers take their screen's Context; their registered entries,
// which have none, run them here.
template <typename Body>
auto WithLiveContext(Body&& body) -> std::invoke_result_t<Body&, Context&> {
  using Result = std::invoke_result_t<Body&, Context&>;
  using Function = std::remove_reference_t<Body>;
  if constexpr (std::is_void_v<Result>) {
    class Work final : public LiveWork {
     public:
      explicit Work(Function& body) : body_(&body) {}
      void Run(Context& ctx) override { (*body_)(ctx); }

     private:
      Function* body_;
    };
    Work work(body);
    RunInLiveContext(work);
  } else if constexpr (std::is_reference_v<Result>) {
    class Work final : public LiveWork {
     public:
      explicit Work(Function& body) : body_(&body) {}
      void Run(Context& ctx) override { result_ = &(*body_)(ctx); }
      [[nodiscard]] Result Get() const { return *result_; }

     private:
      Function* body_;
      std::remove_reference_t<Result>* result_ = nullptr;
    };
    Work work(body);
    RunInLiveContext(work);
    return work.Get();
  } else {
    class Work final : public LiveWork {
     public:
      explicit Work(Function& body) : body_(&body) {}
      void Run(Context& ctx) override { result_.emplace((*body_)(ctx)); }
      [[nodiscard]] Result Take() { return *std::move(result_); }

     private:
      Function* body_;
      std::optional<Result> result_;
    };
    Work work(body);
    RunInLiveContext(work);
    return work.Take();
  }
}

// The name and description pairs of a legacy row builder's text array, two
// strings per row read as trusted encoded text; a null array gives rows
// without text.
[[nodiscard]] std::vector<RowText> LegacyRowTexts(char* const* text,
                                                  std::size_t count);

// The fields the sort keys (WeaponSortValue, ShieldSortValue,
// EquipmentSortValue) read from a loadout or an equipment part.
[[nodiscard]] SortStats WeaponSortStats(const VS::Items::WeaponLoadout& weapon);
[[nodiscard]] SortStats ShieldSortStats(const VS::Items::ShieldLoadout& shield);
[[nodiscard]] SortStats EquipmentSortStats(
    const VS::Items::EquipmentPart& part);

// BATTLE.PRG (5BF94.c).
// 1 ready, 0 pending (including the post-load frame), -1 failed and closed.
int LoadLiveMenuOverlay(int packed_menu_state);
MenuRow* LiveMenuItem(int row);
MenuRow* SetLiveMenuItem(int row, int x, int y, int w, int background_width,
                         char* text);
// SetLiveMenuItem for typed hosts: the row builder trusts its text for
// kTrustedEncodedTextBytes, so it reads a terminator-padded copy of `text`.
MenuRow& SetLiveMenuItemText(const RowPlacement& placement,
                             std::span<const std::uint8_t> text);
[[nodiscard]] MenuRow* SetLiveMenuItemLabel(
    const RowPlacement& placement, const Content::NativeTextCatalog& catalog,
    std::string_view id);
[[nodiscard]] MenuRow* SetCommandTitle(Context* context, Submenu command,
                                       const RowPlacement& placement);
// SetLiveMenuItemText on a screen's framework context.
MenuRow& SetMenuItemText(Context& ctx, const RowPlacement& placement,
                         std::span<const std::uint8_t> text);
// LiveMenuItem for typed hosts.
MenuRow& LiveMenuRow(int row);
[[nodiscard]] std::span<std::uint8_t> LiveMenuCursorMemory();
int LiveGradientStopColor(std::uint32_t gradient, std::uint32_t color_index,
                          int brightness);
void DrawLiveMenuItem(MenuRow* row);
int UpdateLiveMainMenuSelection(int mode);
void UpdateLiveMenuOverlay();
void InitLiveGameInterface();
// Retire overlay requests and reset the battle program's session state.
void ResetLiveBattleProgramState();
void ResumeLiveAfterActionSelection();
// Ends the framework-owned screens and overlay requests without a menu frame
// on a scene change or session reset.
void DestroyLiveMenuScreens();
// Drains and destroys the framework-owned Map screen before a module or room
// reset replaces its scene/resource storage; a refused drain aborts.
void DrainLiveMapScreen();
// One RunSubmenu frame of a main-menu or event screen through the live host,
// as UpdateMainMenu dispatches it.
int RunLiveSubmenu(int submenu, int state_index);
// The Live entries (each a context-free call on the session's State) entered
// inside UpdateLiveMenuOverlay or RunLiveSubmenu since start-up; the owned
// screens those run act on their own contexts, so this stays zero.
[[nodiscard]] std::uint64_t LiveBridgeCallsInOwnedFrames();
int LiveActionRestrictionFlags(int mode);
int OpenLiveGameMenu(int menu_state, int mode);
int OpenLiveShortcutMenu(int shortcut);
void ReleaseLiveMenuRows();
void OpenLiveLootListMenu(VS::Items::LootListNode* lists);
void OpenLiveLootEntryMenu(VS::Items::BattleLoot* entry);
void OpenLiveChestStorageMenu(int location);
void OpenLiveAbilityUnlockMenu(int art, int ability);
void OpenLiveChallengeMenu();
ActionSelection* LiveActionSelectionState();
int DrawLiveMainMenuCursor(int step, int position);

// MAINMENU.PRG (58EC.c, C48.c).
void CreateLiveActionRows(int row_count, int sub_menu_id, char* menu_text[],
                          int row_types[]);
void CreateLiveActionRowsText(int sub_menu_id, std::span<const RowText> texts,
                              std::span<const std::int32_t> row_types);
int LiveHighlightedActionRow();
int LiveActionSelectionResult();
MenuRow* CreateLiveActionRow(int row, int x);
void UpdateLiveActionMenu();
void UpdateLiveInformationVisibility(int source_row, int action_menu_state);
void SetLiveCommandLabel(MenuCommand action);
void DrawLiveCommandLabel();
void SetLiveBackgroundFade(int fade_state);
void DeactivateLiveRow(int row);
void DismissLiveInformationBox();
void InitializeLiveInformationBox();
void SetLiveInformationMessage(char* message);
void SetLiveInformationMessageText(std::span<const std::uint8_t> message);
void DrawLiveButtonIcon(ButtonIcon button, int x, int y, Layer layer = {});
int DrawLiveCursor(std::uint32_t step, int position);
int DrawLiveColoredInteger(int value, int xy, int color, Layer layer = {});
int DrawLiveComparedInteger(int value, int xy, int threshold, Layer layer);
void DrawLiveNeutralInteger(int value, int xy, Layer layer);
void DrawLiveFeatheredRowIcon(int direction, int xy, std::uint16_t uv,
                              Layer layer);
void DrawLiveMaterialIndicator(int material, int xy);
void DrawLiveEquipmentStateIcon(int icon, int xy);
void DrawLiveRowIcon(int icon, int x, int y);
void SetLiveActionCostText(int index, char const* text, int x_offset,
                           int disabled);
void DrawLiveActionCostPanel();
void DrawLiveButtonPromptBackground(int x, int y, int w, int h);
[[nodiscard]] bool DrawStatusPrompt(Context* context, int offset,
                                    std::uint32_t color);
void SetLiveBackgroundPriority(int ot_offset, int brightness);
void CreateLiveMenuRows(int row_count, int row_info, char* strings[],
                        int row_types[]);
int CloseLiveRowsAndRememberCursor();
int LiveHighlightedRow();
int LiveSelectedRow();
MenuRow* CreateLiveListRow(int row, int x);
void UpdateLiveRowSelection();
void DrawLiveBackground(int brightness);
[[nodiscard]] bool DrawLiveMenuSides(std::int32_t depth);
int DrawLiveFeatheredRowCharacter(std::uint32_t character, int x, MenuRow* row,
                                  Layer layer);
void DrawLiveTabNavigation(int mode);
void DrawLiveScrollableRow(MenuRow* row);
void UpdateAndDrawLiveRows();
void UpdateLiveScreen();
int LiveNextFreeActorAssetRequest();
void FlyOutLiveRowLeft(int row);
void FlyOutLiveRowsLeftExcept(int row);
void FlyOutLiveRowRight(int row);
void ClearLiveMenuExcept(int row);
void FlyOutLiveRowsAndHoistSelection(int row, int offset);
int AreLiveMenuRowsIdle();
int LiveQuitDelay();
int ReturnLiveFromSubmenu(int packed_menu_state);
void UpdateLiveMainMenu(int packed_menu_state);

// The MENU*.PRG copies.
void RenderLiveAshley(AshleyRenderMode mode);
void ContinueLiveItemDetailsTransition(int row);
void UpdateLiveItemDetailsSelection(int row, char* text[],
                                    std::uint32_t row_type, int page);
int LiveWeaponSortValue(int stat, const VS::Items::WeaponLoadout* weapon);
int LiveShieldSortValue(int stat, const VS::Items::ShieldLoadout* shield);
int LiveMiscSortValue(int stat, const MiscSortStats* misc);
int LiveEquipmentSortValue(int stat, const VS::Items::EquipmentPart* equipment);
void SetLiveMenuVisible(int display);
void ClearLiveMenuExceptTitle();
void BuildLiveYawMatrix(VS::Core::Math::MATRIX* matrix, std::int16_t angle);
void BuildLivePitchMatrix(VS::Core::Math::MATRIX* matrix, std::int16_t angle);
void ShowLiveSecondaryTitle(char* text);

// Restores the MAINMENU.PRG statics a fresh load of the overlay brings back
// (the module image values) and drops both item lists' pointers.
void ResetLiveMainMenuStatics();
}  // namespace VS::Menu::Framework
