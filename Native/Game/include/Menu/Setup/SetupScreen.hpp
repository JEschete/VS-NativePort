#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/ActorAssets.hpp"
#include "Items/InventoryModel.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/ItemRows.hpp"
#include "Menu/Rename.hpp"
#include "Menu/Sounds.hpp"

// MENUC.PRG, the workshop ("Setup") menu (src/MENU/MENUC.PRG/168.c and
// 9258.c): the top menu, the shared prompts and item list, disassembly,
// renaming and repair (this header), weapon assembly and gem attachment
// (Assembly.hpp) and blade, shield and armor combination (Combination.hpp).
// Every function works on a Context: the menu's State and a Host
// (SetupLive.hpp binds it to the menu framework, the pad, the inventory, the
// item texts, the disc queue and Ashley's equipment).
namespace VS::Menu::Setup {
// MENU12.BIN's fixed texts as halfword offsets
// (VS::Content::text::menu12_bin::offset); SetupLive.cpp pins them.
namespace menu12 {
inline constexpr std::size_t kSetup = 87;
inline constexpr std::size_t kAttachGems = 123;
inline constexpr std::size_t kDisassemble = 147;
inline constexpr std::size_t kRename = 184;
inline constexpr std::size_t kCombine = 237;
inline constexpr std::size_t kAssemble = 273;
inline constexpr std::size_t kInvalidGrip = 309;
inline constexpr std::size_t kInvalidBlade = 337;
inline constexpr std::size_t kInvalidBladeMaterial = 365;
inline constexpr std::size_t kInvalidShieldMaterial = 395;
inline constexpr std::size_t kInvalidArmorMaterial = 426;
inline constexpr std::size_t kChooseWeaponRename = 456;
inline constexpr std::size_t kRenamePrompt = 470;
inline constexpr std::size_t kNoGems = 480;
inline constexpr std::size_t kChooseWeaponDisassemble = 497;
inline constexpr std::size_t kChooseShieldDisassemble = 513;
inline constexpr std::size_t kRepairConfirm = 770;
inline constexpr std::size_t kRepairComplete = 781;
inline constexpr std::size_t kNotInWorkshop = 817;
inline constexpr std::size_t kWeaponsFull = 840;
inline constexpr std::size_t kNoWeapons = 858;
inline constexpr std::size_t kNoItems = 884;
inline constexpr std::size_t kSelectGem = 919;
inline constexpr std::size_t kPressOk = 926;
inline constexpr std::size_t kWeapon = 1030;
inline constexpr std::size_t kBlades = 1034;
inline constexpr std::size_t kBladesDesc = 1038;
inline constexpr std::size_t kGrips = 1046;
inline constexpr std::size_t kGripsDesc = 1049;
inline constexpr std::size_t kGems = 1057;
inline constexpr std::size_t kGemsDesc = 1060;
inline constexpr std::size_t kAttachmentConfirm = 1067;
inline constexpr std::size_t kBlade = 1078;
inline constexpr std::size_t kShield = 1081;
inline constexpr std::size_t kArmor = 1085;
inline constexpr std::size_t kSelectBladeToCombine = 1113;
inline constexpr std::size_t kSelectShield = 1121;
inline constexpr std::size_t kSelectArmor = 1130;
inline constexpr std::size_t kCombineBlade = 1159;
inline constexpr std::size_t kCombineShield = 1167;
inline constexpr std::size_t kCombineArmor = 1175;
inline constexpr std::size_t kCancelCombine = 1183;
inline constexpr std::size_t kCancelCombineConfirm = 1191;

// MENU12.BIN's offset-table entries
// (VS::Content::text::menu12_bin::index).
inline constexpr int kAssembleWeaponsIndex = 1;
inline constexpr int kAssembleWeaponsDescIndex = 2;
inline constexpr int kAssembleIndex = 13;
inline constexpr int kWeaponsIndex = 28;
inline constexpr int kAttachWeaponIndex = 32;
inline constexpr int kOptionYesIndex = 34;
inline constexpr int kDisassembleWeaponDescIndex = 37;
inline constexpr int kDisassembleWeaponConfirmIndex = 39;
inline constexpr int kDisassembleWeaponIndex = 41;
inline constexpr int kNoItemsIndex = 53;
inline constexpr int kSelectBladeToAssembleIndex = 54;
inline constexpr int kSelectGemIndex = 56;
inline constexpr int kPressOkIndex = 57;
inline constexpr int kWeaponGemSlotsIndex = 58;
inline constexpr int kWeaponNoGemSlotsIndex = 59;
inline constexpr int kBladeIndex = 70;
inline constexpr int kCombineBladesIndex = 73;
inline constexpr int kNewBladeIndex = 79;
}  // namespace menu12

// The logical button edges and repeat events the menu reads.
namespace pad {
inline constexpr std::uint32_t kTriangle = 0x10;
inline constexpr std::uint32_t kCircle = 0x20;
inline constexpr std::uint32_t kCross = 0x40;
inline constexpr std::uint32_t kStart = 0x800;
inline constexpr std::uint32_t kUp = 0x1000;
inline constexpr std::uint32_t kDown = 0x4000;
// Any button in the low byte (the repair result's dismissal).
inline constexpr std::uint32_t kLowByte = 0xFF;
}  // namespace pad

[[nodiscard]] inline bool Pressed(const Framework::Buttons& buttons,
                                  std::uint32_t bits) {
  return (buttons.pressed & bits) != 0;
}
[[nodiscard]] inline bool Repeated(const Framework::Buttons& buttons,
                                   std::uint32_t bits) {
  return (buttons.repeat & bits) != 0;
}

// The menu rows the screens use.
inline constexpr int kTitleRow = 0;
inline constexpr int kDetailRow = 10;
inline constexpr int kItemListRow = 20;
inline constexpr int kPromptRow = 29;
inline constexpr int kHeaderRow = 32;
inline constexpr int kNoRow = Framework::kNoRow;
// The item list shows six rows; its capacity follows the inventory policy.
inline constexpr int kItemListVisibleRows = 6;
// The description buffer one formatted row text takes.
inline constexpr auto kRowTextBytes = Framework::kRowDescriptionBufferBytes;
// _slotSelectionHistory.
inline constexpr std::size_t kSlotHistoryCount = 5;
// The header row icons: a weapon, a shield and an armor piece.
inline constexpr int kWeaponIcon = 24;
inline constexpr int kShieldIcon = 27;
inline constexpr int kArmorIcon = 28;

// The workshop's sound effects (vs_main_playSfxDefault(0x7E, id)).
namespace sfx {
inline constexpr int kRepair = 0xD;
inline constexpr int kCombine = 0x18;
inline constexpr int kDisassemble = 0x19;
inline constexpr int kListChoice = 0x21;
inline constexpr int kListFirstChoice = 0x22;
}  // namespace sfx

// Primary-stat bonuses from one native material definition.
struct MaterialBonus {
  std::int32_t strength = 0;
  std::int32_t intelligence = 0;
  std::int32_t agility = 0;
};
using MaterialBonuses = std::map<std::string, MaterialBonus, std::less<>>;

// BLADE, SHIELD and ARMOR (the workshop recipe tables, once BLADE.SYD,
// SHIELD.SYD and ARMOR.SYD): _loadSyd's id - 1, in Content::WorkshopKind's
// order.
enum class RecipeKind : std::uint8_t { kBlade, kShield, kArmor };
inline constexpr std::size_t kRecipeKindCount = 3;
// A kind's recipe book (Combination.hpp).
struct RecipeBook;

using ItemSelection = std::optional<Items::ItemHandle>;
using GemSelection = std::array<ItemSelection, Items::kWeaponGemCount>;

// The item list (_populateItemsList, _navigateItemsList).
struct ItemListState {
  // _itemsList: the entries, open while the list runs.
  std::vector<Framework::ItemText> items;
  std::vector<Framework::ListTextIds> labels;
  bool open = false;
  // _itemCount, _itemsListWindow, _itemsListSelection, _itemsListState,
  // _rowInfoUnused and the cursor animation.
  int count = 0;
  int window = 0;
  int selection = 0;
  std::uint8_t step = 0;
  std::uint8_t row_info_unused = 0;
  std::uint8_t cursor = 0;
};

// _confirmationPrompt and _confirmCombine.
struct PromptState {
  std::uint8_t step = 0;
  std::uint8_t selected = 0;
  // The three-choice prompt's row that reads "cancel combine".
  std::uint8_t cancel_row = 0;
  std::uint8_t cursor = 0;
};

// _disassembleMenu, _renameWeaponMenu and _attachGemsMenu's selection.
struct EquipmentScreenState {
  int selected_row = 0;
  int menu_row = kDetailRow;
  ItemSelection item;
  std::uint8_t step = 0;
  std::uint8_t appear_step = 0;
  bool is_shield = false;
};

// A category menu's state and whether it keeps the cursor where it was.
struct CategoryState {
  std::uint8_t step = 0;
  bool keep_cursor = false;
};

// _repairMenu.
struct RepairState {
  int returned_from_prompt = 0;
  std::uint8_t step = 0;
};

// _assembleMenu.
struct AssemblyState {
  std::uint8_t step = 0;
  std::uint8_t selected_option = 0;
  ItemSelection weapon;
  ItemSelection blade;
  ItemSelection grip;
  GemSelection gems{};
  std::uint8_t cursor = 0;
  std::uint8_t ok_blink = 0;
};

// _assembleBladeMenu, _assembleGripMenu and _attachGem: the chosen row, the
// part on show and the other part it must fit.
struct PartSelectionState {
  int selected_row = 0;
  std::uint8_t step = 0;
  ItemSelection current;
  ItemSelection partner;
  ItemSelection chosen;
};

struct PartSelectionRequest {
  ItemSelection current{};
  ItemSelection partner{};
  int header_row = 0;
};

// _attachGemsMenu.
struct GemAttachmentState {
  EquipmentScreenState screen;
  bool active = false;
  std::uint8_t selected_slot = 0;
  std::uint8_t gem_slots = 0;
  std::uint8_t cursor = 0;
  std::uint8_t ok_blink = 0;
  GemSelection staged{};
  GemSelection target{};
};

// _combineBladeMenu, _combineShieldMenu and _combineArmorMenu.
struct CombinationMenuState {
  std::uint8_t step = 0;
  std::uint8_t row = 0;
  std::uint8_t ok_blink = 0;
  std::uint8_t cursor = 0;
};

// _selectBlade, _selectShields and _initUiArmor.
struct IngredientSelectionState {
  int selected_row = 0;
  std::uint8_t step = 0;
  std::uint8_t slot = 0;
  ItemSelection chosen;
};

struct CombinationState {
  CombinationMenuState blade_menu;
  CombinationMenuState shield_menu;
  CombinationMenuState armor_menu;
  IngredientSelectionState blade_selection;
  IngredientSelectionState shield_selection;
  IngredientSelectionState armor_selection;
  // _bladeBuf, _shieldBuf and _armorBuf: the preview.
  Items::BladeItem blade{};
  Items::ShieldItem shield{};
  Items::ArmorItem armor{};
  // _combiningBladeIds, _itemsToCombine and _combiningArmorIds.
  // (_itemsToCombine holds 16 bytes; the menu only uses the first two.)
  std::array<ItemSelection, 2> blade_ids{};
  std::array<ItemSelection, 2> shield_ids{};
  std::array<ItemSelection, 2> armor_ids{};
  // _currentWorkshop.
  std::uint8_t workshop = 0;
  // _loadSyd's request in flight.
  bool recipes_loading = false;
  // The preview's recipe lookup was refused; confirming refuses too.
  bool refused = false;
  CategoryState category;
};

// The menu state the copied statics held.
struct State {
  ItemListState item_list;
  PromptState confirmation;
  PromptState three_choice;
  EquipmentScreenState disassembly;
  CategoryState disassembly_category;
  EquipmentScreenState rename;
  RepairState repair;
  bool first_entry = false;
  AssemblyState assembly;
  PartSelectionState blade_selection;
  PartSelectionState grip_selection;
  PartSelectionState gem_selection;
  GemAttachmentState gem_attachment;
  CategoryState gem_category;
  CombinationState combination;
  // _availableItems, _combiningItem and _slotSelectionHistory.
  std::vector<ItemSelection> available_items;
  std::vector<std::int32_t> menu_row_types;
  ItemSelection combining_item;
  std::array<std::uint32_t, kSlotHistoryCount> slot_history{};
  Content::ActorAssetTicket equipment_reload_ticket =
      Content::ActorAssetTicket::kNone;
};

class Host {
 public:
  virtual ~Host() = default;
  virtual void Refuse(std::string_view what) = 0;
  [[nodiscard]] virtual Framework::Buttons Input() = 0;
  virtual void PlaySound(MenuSound sound) = 0;
  // vs_main_playSfxDefault(0x7E, effect).
  virtual void PlaySoundEffect(int effect) = 0;

  // The menu rows.
  [[nodiscard]] virtual Framework::MenuRow& MenuItem(int row) = 0;
  [[nodiscard]] virtual std::span<Framework::RowTextState> RowLabels() = 0;
  virtual Framework::MenuRow& SetMenuItem(
      const Framework::RowPlacement& placement,
      std::span<const std::uint8_t> text) = 0;
  [[nodiscard]] virtual bool RowsIdle() = 0;
  virtual void ClearMenuExcept(int row) = 0;
  virtual void FlyOutRowLeft(int row) = 0;
  virtual void FlyOutRowRight(int row) = 0;
  virtual void FlyOutRowsAndHoistSelection(int row, int offset) = 0;
  virtual void DeactivateRow(int row) = 0;
  // vs_mainmenu_setMenuRows: one row per text pair.
  virtual void CreateMenuRows(int row_info,
                              std::span<const Framework::RowText> texts,
                              std::span<const std::int32_t> row_types) = 0;
  [[nodiscard]] virtual int SelectedRow() = 0;
  [[nodiscard]] virtual int SelectedMenuRow() = 0;
  [[nodiscard]] virtual int HighlightedRow() = 0;
  [[nodiscard]] virtual int DrawCursor(int step, std::uint32_t position) = 0;
  [[nodiscard]] virtual int DrawMainMenuCursor(int step, int position) = 0;
  // "OK" in the compact font, in front of the scene's ordering table.
  virtual void DrawConfirmationText(std::uint32_t position,
                                    std::uint32_t color) = 0;
  // The command label: the menu's.
  virtual void SetMenuCommandLabel() = 0;
  virtual void SetBackgroundPriority(int ot_offset, int brightness) = 0;
  virtual void SetCursorColor(int color) = 0;
  [[nodiscard]] virtual int ItemsListRow() = 0;
  // vs_battle_rowTypeBuf and vs_battle_stringBuf.
  [[nodiscard]] virtual std::span<std::int32_t> RowTypes() = 0;
  [[nodiscard]] virtual std::span<std::uint8_t> StringBuffer() = 0;
  // The native player's cursor-memory setting.
  [[nodiscard]] virtual int CursorMemory() = 0;
  virtual void SetCursorMemory(int value) = 0;

  // The information box.
  virtual void InitInformationTextBox(int header) = 0;
  virtual void InitializeInformationBox() = 0;
  virtual void DismissInformationBox() = 0;
  // textBoxes[7].state = 0.
  virtual void CloseInformationTextBox() = 0;
  virtual void SetInformationMessage(std::span<const std::uint8_t> text) = 0;
  virtual void ShowItemHelp(std::string_view id,
                            std::span<const std::uint8_t> detail) = 0;
  virtual void UpdateInformationVisibility(int row, int state) = 0;

  // Leaves for the menu framework: currentMenu takes returnState, which
  // becomes `return_state`, and the action restriction 0x200 lifts.
  virtual void ReturnFromSetup(int return_state) = 0;
  // currentMenu = `menu`.
  virtual void OpenMenu(int menu) = 0;
  [[nodiscard]] virtual bool RequestRename(Rename::Request request) = 0;

  // The equipment details (EquipmentDetails.hpp).
  virtual void ResetEquipmentStats() = 0;
  virtual void SetWeaponStats(ItemSelection weapon) = 0;
  virtual void SetBladeStats(ItemSelection blade) = 0;
  virtual void SetGripStats(ItemSelection grip) = 0;
  virtual void SetShieldStats(ItemSelection shield) = 0;
  virtual void SetArmorStats(ItemSelection armor) = 0;
  virtual void SetGemStats(ItemSelection gem) = 0;
  virtual void SetEnabledStatPages(int pages) = 0;
  virtual void UpdateEquipmentStatPages(int command) = 0;
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
  virtual void SetRangeAndRisk(int range, int risk, int unused, int shown) = 0;
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
  virtual void SetPrimaryStats(int strength, int intelligence, int agility,
                               int shown) = 0;
  virtual void UpdatePrimaryStatPanel(int command) = 0;
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
  virtual void SetDpPp(int current_dp, int max_dp, int current_pp,
                       int max_pp) = 0;
  virtual void UpdateDpPpBars(int flags) = 0;
  // The session's equipment details' subtype, stats and primary stats.
  virtual void SetEquipmentSubtype(int subtype) = 0;
  virtual void SetEquipmentStat(std::size_t index, int value) = 0;
  virtual void SetPrimaryStatValue(std::size_t index, int value) = 0;

  // MENU12.BIN (Framework::kMenu12Bytes); empty before the item text load.
  [[nodiscard]] virtual std::span<const std::uint8_t> Menu12() = 0;
  // The item rows (texts, tables, the string context).
  [[nodiscard]] virtual Framework::ItemRowsHost& ItemRows() = 0;
  // VS::Battle::stringContext.integers[slot].
  virtual void SetTextInteger(std::size_t slot, int value) = 0;

  // Ashley's inventory; changes reach the game before the next call that
  // reads it.
  [[nodiscard]] virtual Items::InventoryModel& Inventory() = 0;
  virtual void UnequipWeapon() = 0;
  virtual void UnequipShield() = 0;
  virtual void EquipWeapon(Items::ItemHandle weapon) = 0;
  virtual void EquipShield(Items::ItemHandle shield) = 0;
  virtual void EquipArmor(int body_part, ItemSelection armor) = 0;
  [[nodiscard]] virtual std::expected<MaterialBonuses, std::string>
  Materials() = 0;
  // VS::Field::IsCurrentRoomWorkshop: 0 outside a workshop.
  [[nodiscard]] virtual int CurrentWorkshop() = 0;

  // _loadSyd's request: the kind's recipe book from the loaded tables.
  virtual void StartRecipeLoad(RecipeKind kind) = 0;
  // True once built; nothing when no load is pending.
  [[nodiscard]] virtual std::optional<bool> RecipeLoaded() = 0;
  // Releases the finished load; its book becomes the recipe tables.
  virtual void ReleaseRecipeRequest() = 0;
  // The loaded recipe book; null before one loaded or after it was freed.
  [[nodiscard]] virtual const RecipeBook* Recipes() = 0;
  virtual void FreeRecipes() = 0;

  // Ashley's weapon model (_loadObject): nothing without an actor.
  [[nodiscard]] virtual std::optional<int> AshleySequenceModel() = 0;
  virtual void ReleaseWeaponModel(int slot) = 0;
  [[nodiscard]] virtual std::optional<Content::ActorAssetTicket>
  QueueWeaponAnimations(int sequence_model) = 0;
  // Advances the actor-asset queue, which nothing else runs while the menu is
  // open (#551).
  virtual void UpdateAssetQueue() = 0;
  [[nodiscard]] virtual Content::ActorAssetOutcome AssetOutcome(
      Content::ActorAssetTicket ticket) = 0;
  virtual void ForgetAsset(Content::ActorAssetTicket ticket) = 0;
  virtual void ResetEquipmentPose() = 0;
  // VS::Content::objectDataLoadStep.
  [[nodiscard]] virtual int EquipmentModelLoadStep() = 0;
  virtual void SetEquipmentModelLoadStep(int step) = 0;
};

struct Context {
  State& state;
  Host& host;
};

// MENU12.BIN's text at a halfword offset, or at an offset-table entry; empty
// (refused) outside the block.
[[nodiscard]] std::span<const std::uint8_t> Menu12Text(Context& context,
                                                       std::size_t offset);
// The offset-table entry `index` (an offset past the block when refused).
[[nodiscard]] std::size_t Menu12EntryOffset(Context& context, int index);
[[nodiscard]] std::span<const std::uint8_t> Menu12Entry(Context& context,
                                                        int index);
// Whether 1-based `reference` names a slot of a `count`-slot table; refuses
// (naming `table`) when it does not.
[[nodiscard]] bool CheckReference(Context& context, int reference,
                                  std::size_t count, std::string_view table);
[[nodiscard]] bool CheckItem(Context& context, Items::ItemHandle item,
                             Items::InventoryTable table);
[[nodiscard]] std::vector<Items::ItemHandle> OrderedItems(
    Context& context, Items::ItemCategory category);
[[nodiscard]] std::uint8_t MaterialIndex(Context& context,
                                         std::string_view material);
// A formatted row's text: the empty text, ITEMHELP or ITEMNAME bytes, the
// formatter's buffer or the weapon's name; empty (refused) outside them.
[[nodiscard]] std::span<const std::uint8_t> RowTextBytes(
    Context& context, std::optional<Framework::TextRef> text,
    std::span<const std::uint8_t> buffer,
    std::span<const std::uint8_t> weapon_name = {});
// Lays a formatted row's texts over `row`; an absent text leaves its part as
// it was.
void ApplyRowText(Context& context, Framework::RowText& row,
                  const Framework::ItemRowText& text,
                  std::span<const std::uint8_t> buffer);
void ShowPartInformation(Context& context, const Framework::ItemRowText& text,
                         std::span<const std::uint8_t> buffer,
                         std::span<const std::uint8_t> prompt);

// The selection screens' shared steps: the title, the list, picking a row,
// settling it into the header and the parts appearing.
enum ScreenStep : std::uint8_t {
  kScreenTitle,
  kScreenList,
  kScreenPick,
  kScreenSettle,
  kScreenParts,
};
// The category menus' steps: their rows, the choice, the screen it opened
// and the return to the rows.
enum CategoryStep : std::uint8_t {
  kCategoryRows,
  kCategoryChoose,
  kCategoryRun,
  kCategoryReturn,
};

// The weapon or shield list the selection screens build (_disassembleMenu,
// _renameWeaponMenu, _attachGemsMenu): one row per listed record, its texts
// held here until CreateMenuRows copies them.
inline constexpr std::size_t kItemNameRowBytes = 24;
struct EquipmentRows {
  explicit EquipmentRows(std::size_t capacity)
      : texts(capacity),
        types(capacity),
        names(capacity),
        descriptions(capacity) {}
  std::vector<Framework::RowText> texts;
  std::vector<std::int32_t> types;
  std::vector<std::array<std::uint8_t, kItemNameRowBytes>> names;
  std::vector<std::array<std::uint8_t, kRowTextBytes>> descriptions;
  std::size_t count = 0;
};
// Formats a checked weapon or shield into row `rows.count` with
// its description buffer `buffer` (the shared string buffer, or the row's).
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
void FormatEquipmentRow(Context& context, EquipmentRows& rows, bool is_shield,
                        Items::ItemHandle item, std::span<std::uint8_t> buffer);
// The part lists (_assembleBladeMenu, _assembleGripMenu, _attachGem,
// _selectBlade, _selectShields, _initUiArmor): row 0 shows the current part
// or its placeholder, then one row per listed part, each formatted into its
// own description buffer.
struct PartListRows {
  explicit PartListRows(std::size_t capacity)
      : texts(capacity + 1), types(capacity + 1), buffers(capacity + 1) {}
  std::vector<Framework::RowText> texts;
  std::vector<std::int32_t> types;
  std::vector<std::array<std::uint8_t, kRowTextBytes>> buffers;
  std::size_t count = 0;
};
// The buffer the next row formats into; empty once the list is full.
[[nodiscard]] std::span<std::uint8_t> NextPartBuffer(PartListRows& rows);
// Adds the formatted row and retains its checked item separately from flags;
// false (refused) once the list is full.
bool AddPartRow(Context& context, PartListRows& rows,
                const Framework::ItemRowText& text, ItemSelection item);
// Adds row 0's placeholder: two MENU12 texts, unselectable.
void AddPlaceholderRow(Context& context, PartListRows& rows,
                       std::size_t name_offset, std::size_t description_offset);
// Marks the last row unselectable with the MENU12 text saying why.
void MarkLastPartInvalid(Context& context, PartListRows& rows,
                         std::size_t description_offset);
// Opens the item list over the rows; their types also fill the shared row
// type buffer the information box reads.
void ShowPartList(Context& context, const PartListRows& rows);
// The available part under the list's selection, checked against its owner.
[[nodiscard]] ItemSelection ListedPart(Context& context);
// Runs the list, retaining the chosen handle and a positive completion code
// (or a negative cancellation), then advances to step 2.
int ChoosePart(Context& context, int& selected_row, ItemSelection& chosen,
               std::uint8_t& step);

// The category menus' rows (_disassembleTopMenu, _attachGemsTopMenu,
// _combineTopMenu): the cursor starts on the first row unless the menu was
// just entered.
void CreateCategoryRows(Context& context, CategoryState& menu, int row_info,
                        std::span<const Framework::RowText> texts,
                        std::span<const std::int32_t> row_types);
void CreateMenuRows(Context& context, int row_info,
                    std::span<const Framework::RowText> texts,
                    std::span<const std::int32_t> row_types);
// The information box of a menu list's highlighted row while the list is open
// (`selected`, its SelectedRow, is kNoRow) or once a row is chosen. A list
// closed without a choice, by cancel (-2) or back (-3), has no highlighted
// row: the box stays as it is, and the menu returns or closes it (#552).
void UpdateListInformation(Context& context, int selected);
// Their return from a screen: once the rows are idle, the titles come back.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
void ReturnToCategory(Context& context, CategoryState& menu, int subtitle_row,
                      std::size_t subtitle_offset);

// The selection screens' step 2: the chosen row (0 while choosing, < 0 when
// left); sliding the title and the chosen row up.
int PickEquipmentRow(Context& context, EquipmentScreenState& screen);
// Their step 3: the header and the chosen row move into place and the
// chosen handle becomes the combining item; nothing when refused.
ItemSelection SettleEquipmentRow(Context& context,
                                 const EquipmentScreenState& screen, int icon);

void DrawConfirmationLabel(Context& context, int row, int brightness);
void SetTitleRow(Context& context, int row_id, std::size_t text_offset);
void InitializeEquipmentHeader(Context& context, std::size_t text_offset,
                               int icon);
void MoveMenuRow(Context& context, int source, int target);
int UpdateConfirmationPrompt(Context& context, bool initialize);
int UpdateThreeChoicePrompt(Context& context, int cancel_row);
int LeaveItemSelection(Context& context, bool hide_equipment_panels);
void BuildItemList(Context& context, std::span<const Framework::RowText> texts,
                   std::span<const std::int32_t> row_types);
[[nodiscard]] int GetSelectedItemRow(const State& state);
void UpdateItemList(Context& context, int flags);
void AnimateItemHeader(Context& context, int row);
int UpdateDisassembly(Context& context, int category);
int UpdateDisassemblyCategory(Context& context, bool initialize);
int UpdateWeaponRename(Context& context, bool initialize);
int UpdateRepair(Context& context, bool initialize);
int Update(Context& context, std::uint8_t& step);
int ReloadAshleyEquipment(Context& context, int mode);
}  // namespace VS::Menu::Setup
