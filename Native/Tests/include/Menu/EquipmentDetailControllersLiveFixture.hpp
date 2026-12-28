#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#include "Battle/HudRenderingFixture.hpp"
#include "Battle/HudRenderingLiveFixture.hpp"
#include "Battle/TargetingState.hpp"
#include "Content/DataStore.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Input/ControllerLive.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/InventoryModel.hpp"
#include "Items/ItemRecords.hpp"
#include "Items/ItemRecordsLive.hpp"
#include "Menu/Framework/EquipmentDetails.hpp"
#include "Menu/Framework/EquipmentDetailsLive.hpp"
#include "Menu/Framework/EquipmentDetailsLiveState.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/ItemRows.hpp"
#include "Menu/Framework/ItemRowsLive.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Framework/TextBoxes.hpp"
#include "Menu/Inventory/EquipmentDetailControllersLive.hpp"
#include "Menu/Inventory/Inventory.hpp"
#include "Menu/Inventory/ItemList.hpp"
#include "Menu/TextBox.hpp"
#include "Render/Display.hpp"
#include "Render/EncodedText.hpp"
#include "Render/Frame.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/Render.hpp"
#include "Render/Sprites.hpp"
#include "Render/UiPrimitives.hpp"
#include "TestSupport/CompactFontFixture.hpp"
#include "TestSupport/Inventory.hpp"
#include "TestSupport/NativeGpu.hpp"

namespace equipment_detail_tests {
namespace inventory = VS::Menu::Inventory;
namespace fw = VS::Menu::Framework;
namespace test = VS::test_support;
constexpr std::size_t kPrimitiveBytes = 0x20000;
constexpr std::size_t kOrderingEntries = 32;
constexpr std::size_t kSceneOrderingEntry = 18;
constexpr int kPreviewOffset = 5;
constexpr int kMaxDp = 1000;
constexpr int kMaxPp = 100;
constexpr int kCurrentDp = 500;
constexpr int kCurrentPp = 40;
constexpr int kBladeStrength = 7;
constexpr int kSecondBladeStrength = 9;
constexpr int kBladeCost = 4;
constexpr int kBladeRange = 21;
constexpr int kBladeClass = -3;
constexpr int kBladeAffinity = 4;
constexpr int kGripStrength = 5;
constexpr int kShieldCategory = 6;
constexpr int kSelectedRow = 20;
constexpr int kWaitFrames = 11;
constexpr int kCountIcon = 0x116;
constexpr int kCountIconX = 256;
constexpr int kCountIconY = 32;
constexpr int kCountTextX = 280;
constexpr int kCountTextY = 36;
constexpr std::size_t kPacketVisitLimit = 1024;
constexpr std::uint32_t kDrawModeCommand = 0xE1;
constexpr std::uint32_t kRgbMask = 0xFFFFFF;
constexpr std::uint32_t kCompactClut = 0x37F6;
enum CompactWord : std::size_t {
  kCompactTag,
  kCompactColor,
  kCompactPosition,
  kCompactTexture,
  kCompactSize,
  kCompactWords,
};

template <typename T>
struct ValueRestore {
  T& target;
  T previous;
  explicit ValueRestore(T& value) : target(value), previous(value) {}
  ~ValueRestore() { target = std::move(previous); }
};

template <typename T, std::size_t Count>
struct ArrayRestore {
  std::span<T, Count> target;
  std::array<T, Count> previous{};
  explicit ArrayRestore(T* value) : target(value, Count) {
    std::copy(target.begin(), target.end(), previous.begin());
  }
  explicit ArrayRestore(std::array<T, Count>& value)
      : ArrayRestore(value.data()) {}
  ~ArrayRestore() {
    std::copy(previous.begin(), previous.end(), target.begin());
  }
};

struct DrawnSprite {
  std::uint32_t color = 0;
  std::uint32_t position = 0;
  std::uint32_t texture = 0;
  std::uint32_t size = 0;
  std::uint32_t draw_mode = 0;
  bool compact = false;
  friend bool operator==(DrawnSprite, DrawnSprite) = default;
};

inline DrawnSprite ObserveSprite(const VS::Render::DrawPolygon& draw) {
  namespace r = VS::Render;
  const auto& material = draw.material.native_texture;
  if (!material) throw std::runtime_error("menu sprite has no image");
  const auto& first = draw.corners.front();
  const auto& last = draw.corners.back();
  const auto palette = static_cast<r::InterfacePalette>(material->palette_row);
  const auto tint = first.red | (first.green << fw::kByteShift) |
                    (first.blue << fw::kHalfwordShift);
  const auto uv = static_cast<std::uint16_t>(fw::PackUv(first.u, first.v));
  const auto command =
      r::kSpriteCommand |
      (draw.material.semi_transparent ? r::kSemiTransparentSpriteFlag : 0U);
  const auto mode = material->blend == r::BlendMode::kAdd
                        ? 0xE100002DU
                        : r::kDefaultSpriteDrawMode;
  return {(command << r::kPacketLengthShift) | static_cast<std::uint32_t>(tint),
          fw::PackXy(first.x, first.y),
          hud_rendering_fixture::TextureWord({.palette = palette, .uv = uv}),
          fw::PackXy(last.x - first.x, last.y - first.y),
          mode,
          palette == r::InterfacePalette::kCompact};
}

struct LiveFixture {
  ValueRestore<std::span<fw::MenuRow>> saved_rows{
      VS::Menu::Framework::SessionWorkspace().rows};
  VS::test_support::LiveInventoryScope saved_inventory;
  ValueRestore<VS::Menu::Framework::MenuMemory> saved_memory{
      VS::Menu::Framework::SessionMenuMemory()};
  ValueRestore<std::uint32_t> saved_held{
      VS::Input::LiveControllerState().buttons.held};
  ValueRestore<std::uint32_t> saved_repeat{
      VS::Input::LiveControllerState().buttons.repeat};
  ValueRestore<decltype(VS::Input::LiveControllerState().buttons.pressed)>
      saved_pressed{VS::Input::LiveControllerState().buttons.pressed};
  ValueRestore<int> saved_preview{
      VS::Menu::Inventory::AshleyPreview().render_state};
  ValueRestore<int> saved_y{VS::Menu::Inventory::AshleyPreview().y_offset};
  ValueRestore<int> saved_return{VS::Menu::Inventory::exitToBattle};
  ValueRestore<std::uint8_t> saved_title{
      VS::Menu::Inventory::secondaryTitleEnabled};
  ValueRestore<std::uint8_t> saved_categories{
      VS::Menu::Inventory::itemCategoryIconsEnabled};
  ValueRestore<std::uint8_t> saved_command{
      VS::Menu::Inventory::statusCommandState};
  ValueRestore<std::uint8_t> saved_header{
      VS::Menu::Inventory::selectedItemCategoryIconOnTop};
  ValueRestore<fw::EquipmentDetailsState> saved_details{
      fw::SessionEquipmentDetails()};
  ValueRestore<VS::Menu::Framework::ShownItems> saved_shown{
      VS::Menu::Framework::SessionShownItems()};
  VS::Content::DataStore::ScopedOverride item_store;
  ValueRestore<std::span<char>> saved_buffer{
      VS::Menu::Framework::SessionWorkspace().strings};
  ValueRestore<decltype(VS::Battle::stringContext)> saved_arguments{
      VS::Battle::stringContext};
  ArrayRestore<VS::Menu::TextBoxState, std::size(VS::Menu::textBoxes)>
      saved_text_boxes{VS::Menu::textBoxes};
  ValueRestore<VS::Render::FrameScratch> saved_frame{
      VS::Render::FrameScratchpad()};
  ValueRestore<void*> saved_primitive{VS::Render::legacyPrimitiveBuffers[0]};
  ValueRestore<void*> saved_ordering{VS::Render::legacyOrderingTables[0]};
  ValueRestore<int> saved_framebuffer{VS::Render::frameBuf};
  ValueRestore<VS::Render::FontStyle> saved_font{VS::Render::LiveFontStyle()};
  VS::Render::ScopedLiveCompactFont compact{
      VS::test_support::StockCompactFont()};
  VS::Render::ScopedLiveVariableFont variable{
      VS::test_support::StockFonts().advances};

  std::array<fw::MenuRow, fw::kRowCount> rows{};
  std::array<char, fw::kStringBufferBytes> description{};
  std::vector<std::uint32_t> primitives =
      std::vector<std::uint32_t>(kPrimitiveBytes / sizeof(std::uint32_t) + 2);
  std::array<std::uint32_t, kOrderingEntries> ordering{};
  test::GpuFixture gpu;
  hud_rendering_fixture::InterfaceScene scene{&gpu.renderer};

  LiveFixture() {
    const auto images = hud_rendering_fixture::Artwork();
    scene.field.BindFont(images.Get(VS::Content::SystemImage::kPrimaryFont),
                         images.Get(VS::Content::SystemImage::kSecondaryFont));
    inventory::ResetLiveEquipmentDetailControllers();
    fw::EndProgramState(fw::MenuProgram::kMainMenu);
    BuildText();
    VS::Items::ReplaceLiveInventory(
        test::InventoryValue(VS::Items::InventoryModel::Create(
            MenuCatalog(), VS::Items::kCarriedPolicy)));
    BindInventory();
    VS::Render::SetLiveMenuFontStyle(0);
    ResetFrame();
  }
  ~LiveFixture() {
    inventory::ResetLiveEquipmentDetailControllers();
    fw::EndProgramState(fw::MenuProgram::kMainMenu);
  }

  void BindInventory() {
    VS::Menu::Framework::SessionWorkspace().rows = rows;
    VS::Menu::Framework::SessionShownItems().Show(VS::Items::LiveInventory());
    VS::Input::LiveControllerState().buttons.held = 0;
    VS::Input::LiveControllerState().buttons.repeat = 0;
    VS::Input::LiveControllerState().buttons.pressed = 0;
    VS::Menu::Inventory::selectedItemCategoryIconOnTop = 1;
    VS::Menu::Inventory::exitToBattle = 0;
    VS::Menu::Inventory::AshleyPreview().render_state = 0;
    VS::Menu::Inventory::AshleyPreview().y_offset = kPreviewOffset;
  }
  void BuildText() {
    const auto opened = VS::Content::DataStore::OpenShared(R"(Native\data)");
    if (!opened) throw std::runtime_error(opened.error());
    if (!fw::LoadLiveItemText(1)) throw std::runtime_error("missing item text");
    VS::Menu::Framework::SessionWorkspace().strings = description;
  }
  static const VS::Items::InventoryModel::Catalog& MenuCatalog() {
    static const auto catalog = [] {
      const auto* store = VS::Content::DataStore::Get();
      if (!store || !store->Items())
        throw std::runtime_error("missing item definitions");
      const auto source = test::InventoryCatalog()->Definitions();
      std::vector<VS::Content::ItemDefinition> definitions(source.begin(),
                                                           source.end());
      for (auto& item : definitions) {
        const auto ref = store->Items()->FindLegacy(item.legacy_id.value_or(0));
        if (!ref) continue;
        const auto* original = store->Items()->Get(*ref);
        if (!original) throw std::runtime_error("invalid test item reference");
        item.name = original->name;
        item.help = original->help;
      }
      return std::make_shared<const VS::Content::ItemCatalog>(
          test::InventoryValue(
              VS::Content::ItemCatalog::Create(std::move(definitions))));
    }();
    return catalog;
  }
  void ResetFrame() {
    scene.Open(ordering);
    VS::Render::frameBuf = 0;
    VS::Render::legacyPrimitiveBuffers[0] = primitives.data() + 1;
    VS::Render::FrameScratchpad().primitive_cursor = primitives.data() + 1;
    VS::Render::legacyOrderingTables[0] = ordering.data();
    VS::Render::FrameScratchpad().overlay_ordering_table = ordering.data() + 2;
    VS::Render::FrameScratchpad().ordering_table =
        ordering.data() + kSceneOrderingEntry;
    VS::Legacy::ClearOTagR(ordering.data(), static_cast<int>(ordering.size()));
  }
  void IdleRows() {
    for (auto& row : rows) {
      if (row.state != fw::RowState::kInactive) {
        row.state = fw::RowState::kIdle;
      }
    }
  }
  fw::ItemText FirstItem() const {
    const auto capacity = VS::Core::Memory::LivePayloadCapacity(
        VS::Menu::Framework::SessionItemRows().items);
    if (!capacity || *capacity < sizeof(fw::ItemText)) {
      throw std::runtime_error("menu did not produce an owned row");
    }
    fw::ItemText result;
    std::memcpy(&result, VS::Menu::Framework::SessionItemRows().items,
                sizeof result);
    return result;
  }
  void AddParts() {
    auto& owner = VS::Items::LiveInventory();
    if (!owner.State().blades.empty() || !owner.State().grips.empty()) return;
    auto state = owner.State();
    auto blade = test::InventoryBlade();
    blade.model = 0;
    blade.durability = {kCurrentDp, kMaxDp, kCurrentPp, kMaxPp};
    blade.attributes = {.strength = kBladeStrength};
    blade.cost = kBladeCost;
    blade.damage_type = 1;
    blade.cost_type = 0;
    blade.range.range = kBladeRange;
    blade.material = "material.wood";
    blade.classes[0] = kBladeClass;
    blade.affinities[0] = kBladeAffinity;
    state.blades.push_back({0, blade});
    blade.definition = test::ItemDefinition(2);
    blade.attributes.strength = kSecondBladeStrength;
    state.blades.push_back({VS::Items::kBladeSlots - 1, blade});
    auto grip = test::InventoryGrip();
    grip.gem_capacity = 2;
    grip.attributes.strength = kGripStrength;
    grip.types[1] = -2;
    state.grips.push_back({0, grip});
    grip.definition = test::ItemDefinition(97);
    grip.gem_capacity = VS::Items::kWeaponGemCount;
    state.grips.push_back({VS::Items::kGripSlots - 1, grip});
    state.order.blades = {VS::Items::kBladeSlots - 1, 0};
    state.order.grips = {0, VS::Items::kGripSlots - 1};
    VS::Items::ReplaceLiveInventory(
        test::InventoryValue(VS::Items::InventoryModel::FromState(
            MenuCatalog(), owner.Policy(), std::move(state))));
    fw::SessionShownItems().Show(VS::Items::LiveInventory());
  }
  void AddWeapon() {
    AddParts();
    auto& owner = VS::Items::LiveInventory();
    if (!owner.State().weapons.empty()) return;
    VS::Items::ItemName name{};
    name.fill(static_cast<char>(VS::Render::kTextTerminator));
    name[0] = 1;
    const auto weapon = test::InventoryValue(owner.Assemble(
        {.blade =
             test::InventoryHandle(owner, VS::Items::InventoryTable::kBlade),
         .grip = test::InventoryHandle(owner, VS::Items::InventoryTable::kGrip),
         .name = name}));
    test::InventoryOk(
        owner.SetOrder(VS::Items::InventoryTable::kWeapon, std::array{weapon}));
  }
  void AddShield() {
    auto& owner = VS::Items::LiveInventory();
    if (!owner.State().shields.empty()) return;
    auto base = test::InventoryArmor(127);
    base.model = 0;
    base.category = kShieldCategory;
    base.material = "material.wood";
    base.durability = {.max_dp = kMaxDp, .max_pp = kMaxPp};
    base.gem_capacity = VS::Items::kWeaponGemCount;
    const auto shield = test::InventoryValue(
        owner.Deliver(VS::Items::ShieldDelivery{.base = base}));
    test::InventoryOk(
        owner.SetOrder(VS::Items::InventoryTable::kShield, std::array{shield}));
  }
  void Open(int (*entry)(int)) {
    (void)entry((kSelectedRow << fw::kByteShift) | 1);
    IdleRows();
    (void)entry(0);
  }
  void Wait(int (*entry)(int), int ticks = kWaitFrames) {
    for (int tick = 0; tick < ticks; ++tick) {
      (void)entry(0);
    }
  }
  bool Owns(const void* packet) const {
    const auto address = reinterpret_cast<std::uintptr_t>(packet);
    const auto first = reinterpret_cast<std::uintptr_t>(primitives.data() + 1);
    const auto end = reinterpret_cast<std::uintptr_t>(
        VS::Render::FrameScratchpad().primitive_cursor);
    const auto table = reinterpret_cast<std::uintptr_t>(ordering.data());
    return (address >= first && address < end) ||
           (address >= table && address < table + sizeof ordering);
  }
  std::vector<DrawnSprite> Sprites(bool include_translucent = false) const {
    std::vector<DrawnSprite> sprites;
    std::unordered_set<const void*> visited;
    const void* packet = &ordering.back();
    std::uint32_t draw_mode = 0;
    for (std::size_t count = 0; packet != nullptr && count < kPacketVisitLimit;
         ++count) {
      if (!Owns(packet) || !visited.insert(packet).second) {
        throw std::runtime_error(
            "menu sprite traversal left its frame or cycled");
      }
      const auto* words = static_cast<const std::uint32_t*>(packet);
      const auto length = static_cast<const VS::Legacy::P_TAG*>(packet)->len;
      if (length == 1 &&
          (words[1] >> VS::Render::kPacketLengthShift) == kDrawModeCommand) {
        draw_mode = words[1];
      } else if (length == VS::Render::kSpritePacketWords - 1) {
        const auto command = words[VS::Render::kSpriteColorWord] >>
                             VS::Render::kPacketLengthShift;
        if (command == VS::Render::kSpriteCommand ||
            (include_translucent &&
             command == (VS::Render::kSpriteCommand |
                         VS::Render::kSemiTransparentSpriteFlag))) {
          sprites.push_back({words[VS::Render::kSpriteColorWord],
                             words[VS::Render::kSpritePositionWord],
                             words[VS::Render::kSpriteTextureWord],
                             words[VS::Render::kSpriteSizeWord],
                             words[VS::Render::kSpriteDrawModeWord], false});
        }
      } else if (length == kCompactWords - 1 &&
                 (words[kCompactColor] >> VS::Render::kPacketLengthShift) ==
                     VS::Render::kSpriteCommand) {
        // GameFont.cpp BuildCompactGlyph omits the per-glyph draw-mode word.
        sprites.push_back({words[kCompactColor], words[kCompactPosition],
                           words[kCompactTexture], words[kCompactSize],
                           draw_mode, true});
      }
      VS::Render::GameFrameDrawList().ForEachItemBefore(
          *words, visited,
          [&](const VS::Render::DrawPolygon& draw, std::size_t, bool) {
            if (draw.material.native_texture &&
                (include_translucent || !draw.material.semi_transparent)) {
              sprites.push_back(ObserveSprite(draw));
            }
          });
      packet = VS::Legacy::isendprim(packet) ? nullptr
                                             : VS::Legacy::nextPrim(packet);
    }
    if (packet) {
      throw std::runtime_error("menu sprite traversal exceeded its frame");
    }
    return sprites;
  }
  std::string CountLabel(std::span<const DrawnSprite> sprites) const {
    std::vector<std::pair<std::int16_t, char>> glyphs;
    for (const auto& sprite : sprites) {
      if (!sprite.compact ||
          sprite.draw_mode != VS::Render::kDefaultSpriteDrawMode ||
          (sprite.position >> fw::kHalfwordShift) != kCountTextY ||
          (sprite.color & kRgbMask) != VS::Render::kCompactTextGray) {
        continue;
      }
      glyphs.emplace_back(static_cast<std::int16_t>(sprite.position),
                          CompactCharacter(sprite));
    }
    std::sort(glyphs.begin(), glyphs.end());
    if (glyphs.empty() || glyphs.front().first != kCountTextX) {
      throw std::runtime_error("equipment count has no positioned font glyphs");
    }
    std::string text;
    for (const auto& [x, character] : glyphs) {
      (void)x;
      text += character;
    }
    return text;
  }
  static char CompactCharacter(const DrawnSprite& sprite) {
    return VS::test_support::StockCompactCharacter(sprite.texture, sprite.size);
  }
};
}  // namespace equipment_detail_tests
