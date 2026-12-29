#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Battle/Hud.hpp"
#include "Battle/TextBoxes.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/GameTextCodec.hpp"
#include "Content/ModuleData.hpp"
#include "Content/NativeText.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Effects/ScreenEffectState.hpp"
#include "Event/ScriptVmLiveState.hpp"
#include "Menu/CommandTextFixture.hpp"
#include "Menu/EquipmentDetailControllersLiveFixture.hpp"
#include "Menu/GameClearLifecycleLiveFixture.hpp"
#include "Menu/SceneNotifications.hpp"
#include "Menu/SceneNotificationsLive.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Menu/TextBoxTextLive.hpp"
#include "Menu/TextBoxUpdate.hpp"
#include "Menu/TextBoxUpdateLive.hpp"
#include "Menu/TextBoxUpdateLiveRestore.hpp"
#include "Render/EncodedTextLive.hpp"
#include "Render/Frame.hpp"
#include "Render/FrameDrawListProbe.hpp"
#include "Render/NativeTextLayout.hpp"
#include "State/Timers.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace {
namespace menu = VS::Menu;
namespace memory = VS::Core::Memory;
using equipment_detail_tests::ValueRestore;
constexpr std::size_t kAction = 24;
constexpr std::int32_t kFirstItem = 0x1CA;
constexpr std::size_t kActionType = 2;
constexpr char kEnd = static_cast<char>(VS::Render::kTextTerminator);
constexpr std::size_t kFirstBox = 7;

struct NotificationFixture : equipment_detail_tests::LiveFixture {
  VS::test_support::CommandTextFixture actions;
  std::vector<std::byte> arena = std::vector<std::byte>(0x20000);
  memory::ScopedLiveGameHeap heap{arena};
  ValueRestore<int*> saved_buffer{menu::sceneNotificationBuffer};
  ValueRestore<std::uint8_t> saved_timer{menu::sceneNotificationTimer};
  ValueRestore<std::uint8_t> saved_timed{menu::sceneNotificationTimed};
  text_box_tests::LiveUpdateRestore saved_update;

  NotificationFixture() {
    menu::sceneNotificationBuffer = nullptr;
    menu::sceneNotificationTimer = 77;
    menu::sceneNotificationTimed = 0;
    VS::Battle::stringContext = {};
    std::ranges::fill(menu::textBoxes, menu::TextBoxState{});
    actions.definitions.actions[kAction].kind = kActionType;
    actions.Publish();
    menu::SessionTextBoxOrdering().Begin(0);
    VS::State::tickSpeed = 2;
    VS::Battle::lowerScreenUiState = 0;
    VS::Effects::screenEffectOverlay = nullptr;
    VS::Effects::screenEffectDefaults = {};
  }
  ~NotificationFixture() { menu::ReleaseLiveSceneNotification(); }
  static std::vector<std::uint32_t> Expected(const std::string& name) {
    std::vector<std::uint32_t> cells;
    const auto tokens = VS::Content::ParseNativeText(name, "action");
    if (!tokens) throw std::runtime_error(tokens.error());
    for (const auto& token : *tokens) {
      if (token.identity == " ") continue;
      const auto cell = VS::Content::VariableFontCell(token.identity);
      if (!cell) throw std::runtime_error("unknown action glyph");
      cells.push_back(*cell);
    }
    return cells;
  }
  static std::vector<std::uint32_t> Cells() {
    const auto* notice = menu::LiveSceneNotice();
    if (!notice) throw std::runtime_error("no owned notification");
    std::vector<std::uint32_t> cells;
    for (const auto& glyph : notice->current.glyphs) {
      cells.push_back(VS::Render::VariableLayoutCell(glyph));
    }
    return cells;
  }
};
}  // namespace

// The historical case name identifies the heap contract superseded by the
// owned layout. Neither the old pointer nor its formatted bytes are required.
TEST_CASE("Live action and mastered notices format into a bounded heap owner",
          "[scene-notifications-live][F01379]") {
  NotificationFixture fixture;
  const int kind = GENERATE(11, 12);
  const auto refusals = menu::RefusedLiveSceneNotificationCount();
  menu::ShowLiveSceneNotification(kind, kAction, 0x101);
  const auto expected = NotificationFixture::Expected(
      fixture.actions.definitions.actions[kAction].name);
  CHECK(fixture.Cells() == expected);
  const auto box = menu::ReadLiveTextBox(kFirstBox);
  CHECK(box.text == nullptr);
  CHECK(menu::sceneNotificationBuffer == nullptr);
  CHECK(box.flags.kind ==
        static_cast<std::uint8_t>(menu::TextBoxKind::kInformation));
  CHECK(box.flags.frame_shape == (kind == 11 ? 0 : 3));
  CHECK(menu::sceneNotificationTimer == 120);
  CHECK(menu::sceneNotificationTimed == 1);
  CHECK(menu::RefusedLiveSceneNotificationCount() == refusals);
}

TEST_CASE("Live action notices name native-only actions past the legacy table",
          "[scene-notifications-live][F01379]") {
  NotificationFixture fixture;
  const int kind = GENERATE(11, 12);
  auto native = fixture.actions.definitions.actions[kAction];
  native.id = "action.authored-notice";
  native.name = "Authored Notice";
  fixture.actions.definitions.native_actions.push_back(native);
  fixture.actions.Publish();
  const auto native_index =
      static_cast<std::int32_t>(VS::Content::kActionCount);
  const auto refusals = menu::RefusedLiveSceneNotificationCount();
  menu::ShowLiveSceneNotification(kind, native_index, 1);
  const auto expected = NotificationFixture::Expected(native.name);
  CHECK(fixture.Cells() == expected);
  CHECK(menu::RefusedLiveSceneNotificationCount() == refusals);
}

TEST_CASE(
    "Action notice text outlives a reload and keeps the next template separate",
    "[scene-notifications-live][action-notice-native]") {
  NotificationFixture fixture;
  auto& strings = fixture.actions.text["strings"];
  strings["text.battle.menu.action.ability"] =
      "{value:action} " + std::string(114, 'A');
  strings["text.battle.menu.spell-mastered"] = "Learned {value:action}";
  fixture.actions.definitions.actions[kAction].name = "Test {level}2";
  fixture.actions.Publish();
  menu::ShowLiveSceneNotification(11, kAction, 1);
  const auto expected =
      fixture.Expected("Test {level}2 " + std::string(114, 'A'));
  CHECK(fixture.Cells() == expected);
  CHECK(menu::ReadLiveTextBox(kFirstBox).line_count > 3);
  strings["text.battle.menu.action.ability"] = "Changed {value:action}";
  fixture.actions.Publish();
  CHECK(fixture.Cells() == expected);
  menu::ReleaseLiveSceneNotification();
  menu::ShowLiveSceneNotification(12, kAction, 1);
  CHECK(fixture.Cells() == fixture.Expected("Learned Test {level}2"));
  CHECK(menu::ReadLiveTextBox(kFirstBox).flags.frame_shape == 3);
  CHECK(menu::sceneNotificationBuffer == nullptr);
}

TEST_CASE("A blank action template still waits for its completed box",
          "[scene-notifications-live][action-notice-native]") {
  NotificationFixture fixture;
  fixture.actions.definitions.actions[kAction].kind = 0;
  fixture.actions.text["strings"]["text.battle.menu.action.none"] = "";
  fixture.actions.Publish();
  menu::ShowLiveSceneNotification(11, kAction, 1);
  CHECK(fixture.Cells().empty());
  CHECK(menu::IsLiveSceneNotificationPending() == 1);
  CHECK(menu::sceneNotificationTimer == 120);
  menu::DrawLiveProgressiveTextBoxText(&menu::textBoxes[kFirstBox]);
  CHECK(menu::ReadLiveTextBox(kFirstBox).flags.done);
  CHECK(menu::IsLiveSceneNotificationPending() == 1);
  CHECK(menu::sceneNotificationTimer == 118);
}

namespace {
void CheckSubject(const VS::Render::TextLayout& page,
                  std::span<const std::byte> name) {
  std::vector<std::uint32_t> cells;
  for (std::size_t i = 0; i < name.size(); ++i) {
    const auto code = std::to_integer<std::uint8_t>(name[i]);
    if (code == VS::Render::kTextSpacing) {
      ++i;
    } else if (code != VS::Render::kTextSpaceGlyph) {
      cells.push_back(code);
    }
  }
  REQUIRE_FALSE(cells.empty());
  CHECK_FALSE(std::ranges::search(page.glyphs, cells, {},
                                  VS::Render::VariableLayoutCell)
                  .empty());
}

void CheckItemNotice(int kind, int item, std::span<const std::byte> name) {
  INFO("item " << item << " kind " << kind);
  const auto before = menu::RefusedLiveSceneNotificationCount();
  menu::ShowLiveSceneNotification(kind, item, 1);
  const auto* pages = menu::LiveSceneNotice();
  if (!pages) FAIL("missing native notice");
  CHECK(menu::sceneNotificationBuffer == nullptr);
  CHECK(menu::RefusedLiveSceneNotificationCount() == before);
  CheckSubject(pages->current, name);
  CHECK(pages->next.has_value() == (kind == 9));
  if (kind == 9) {
    if (!pages->next) FAIL("missing second sigil page");
    CheckSubject(*pages->next, name);
  }
  CHECK(menu::sceneNotificationTimer == 120);
  menu::ReleaseLiveSceneNotification();
  CHECK(menu::LiveSceneNotice() == nullptr);
  CHECK(menu::ReadLiveTextBox(kFirstBox).text == nullptr);
}
}  // namespace

TEST_CASE("Live key and sigil notices retain all 32 complete original subjects",
          "[scene-notifications-live][notification-items][extract]") {
  NotificationFixture fixture;
  VS::Content::DataStore::ScopedOverride restore;
  const auto opened = VS::Content::DataStore::OpenShared("Native\\data");
  if (!opened) FAIL(opened.error());
  const auto book =
      VS::test_support::ReadTestFile(std::filesystem::path("Native") / "data" /
                                     "disc" / "MENU" / "ITEMNAME.BIN");
  constexpr std::size_t kSlotBytes = 24;
  const auto battle =
      VS::test_support::ReadTestFile(std::filesystem::path("Native") / "data" /
                                     "disc" / "BATTLE" / "BATTLE.PRG");
  CHECK(battle.substr(0x83758, 32 * kSlotBytes) ==
        book.substr(kFirstItem * kSlotBytes, 32 * kSlotBytes));
  for (int item = kFirstItem; item < kFirstItem + 32; ++item) {
    const auto slot =
        std::as_bytes(std::span(book))
            .subspan(static_cast<std::size_t>(item) * kSlotBytes, kSlotBytes);
    const auto decoded =
        VS::Content::DecodeGameText(slot, "notification subject");
    if (!decoded || decoded->consumed < 2) FAIL("invalid original item name");
    const auto name = slot.first(decoded->consumed - 1);
    const bool sigil = item >= 466;
    CheckItemNotice(sigil ? 8 : 6, item, name);
    CheckItemNotice(sigil ? 9 : 7, item, name);
  }
}

TEST_CASE("Live item notices refuse adjacent data and unterminated subjects",
          "[scene-notifications-live][notification-items][extract]") {
  NotificationFixture fixture;
  VS::Content::DataStore::ScopedOverride restore;
  const auto opened = VS::Content::DataStore::OpenShared("Native\\data");
  if (!opened) FAIL(opened.error());
  const std::array<std::byte, 24> broken{};
  CHECK_FALSE(VS::Content::DecodeGameText(broken, "unterminated subject"));
  const auto previous = menu::ReadLiveTextBox(kFirstBox);
  const auto refusals = menu::RefusedLiveSceneNotificationCount();
  menu::ShowLiveSceneNotification(8, kFirstItem + 32, 1);
  CHECK(menu::RefusedLiveSceneNotificationCount() == refusals + 1);
  CHECK(menu::sceneNotificationBuffer == nullptr);
  CHECK(menu::ReadLiveTextBox(kFirstBox) == previous);
  CHECK(menu::sceneNotificationTimer == 77);
}

TEST_CASE("Live item notices do not index the smaller action table",
          "[scene-notifications-live][F01379][notification-items][extract]") {
  NotificationFixture fixture;
  VS::Content::DataStore::ScopedOverride restore;
  const auto opened = VS::Content::DataStore::OpenShared("Native\\data");
  if (!opened) FAIL(opened.error());
  menu::ShowLiveSceneNotification(2, kFirstItem, 256);
  CHECK(menu::LiveSceneNotice() != nullptr);
  CHECK(menu::sceneNotificationBuffer == nullptr);
  CHECK(VS::Battle::stringContext.strings[0] == nullptr);
  CHECK(menu::sceneNotificationTimed == 0);
  CHECK(menu::sceneNotificationTimer == 77);
}

TEST_CASE("Live notification rejects invalid and oversized text before opening",
          "[scene-notifications-live][F01379]") {
  NotificationFixture fixture;
  const int failure = GENERATE(0, 1, 2, 3);
  int kind = 1;
  int subject = kFirstItem;
  if (failure == 0) {
    kind = -1;
  } else if (failure == 1) {
    kind = 11;
    subject = 256;
  } else if (failure == 2) {
    subject += 33;
  } else {
    kind = 11;
    subject = kAction;
    fixture.actions.text["strings"]["text.battle.menu.action.ability"] =
        std::string(1000, 'A') + "{value:action}";
    fixture.actions.Publish();
  }
  const auto box = menu::ReadLiveTextBox(kFirstBox);
  const auto refusals = menu::RefusedLiveSceneNotificationCount();
  menu::ShowLiveSceneNotification(kind, subject, 1);
  CHECK(menu::sceneNotificationBuffer == nullptr);
  CHECK(menu::ReadLiveTextBox(kFirstBox) == box);
  CHECK(menu::sceneNotificationTimer == 77);
  CHECK(menu::RefusedLiveSceneNotificationCount() == refusals + 1);
}

TEST_CASE("A busy notification retains its original allocation and text",
          "[scene-notifications-live][F01379]") {
  NotificationFixture fixture;
  menu::ShowLiveSceneNotification(11, kAction, 1);
  const auto text = fixture.Cells();
  const auto* owner = menu::LiveSceneNotice();
  const auto refusals = menu::RefusedLiveSceneNotificationCount();
  menu::ShowLiveSceneNotification(1, kFirstItem, 0);
  CHECK(menu::LiveSceneNotice() == owner);
  CHECK(fixture.Cells() == text);
  CHECK(menu::RefusedLiveSceneNotificationCount() == refusals + 1);
}

TEST_CASE(
    "Long native notice pages survive catalog release and box replacement",
    "[scene-notifications-live][notification-items]") {
  NotificationFixture fixture;
  VS::Content::NativeTextCatalog catalog;
  using VS::Content::BattleNotice;
  const auto text = [](const std::string& value) {
    auto parsed = VS::Content::ParseNativeText(value, "test.notice");
    if (!parsed) throw std::runtime_error(parsed.error());
    return std::move(*parsed);
  };
  catalog.strings["text.battle.notice.door.sigil-unlocked"] =
      text(std::string(115, 'A') + " {value:item}");
  catalog.strings["text.battle.notice.door.sigil-consumed"] =
      text("{value:item}");
  auto pages = VS::Battle::LayoutBattleNotice(
      catalog, BattleNotice::kDoorSigilUnlocked, text("Seal"),
      VS::Render::LiveVariableFontGlyphWidths());
  if (!pages) FAIL(pages.error());
  menu::StartLiveNotice(std::move(*pages), false);
  catalog.strings.clear();
  const auto* owner = menu::LiveSceneNotice();
  if (!owner || !owner->next) FAIL("missing owned pages");
  CHECK(owner->current.glyphs.size() == 119);
  CHECK(owner->next->glyphs.size() == 4);
  CHECK(menu::ReadLiveTextBox(kFirstBox).line_count > 3);
  std::array<char, 2> replacement{9, kEnd};
  menu::SetLiveTextBoxText(kFirstBox, replacement.data());
  CHECK(menu::LiveSceneNotice() == nullptr);
  CHECK(menu::IsLiveSceneNotificationPending() == 0);
}

TEST_CASE(
    "No-target text keeps its vertical inset and never owns a scene timer",
    "[scene-notifications-live][notification-items]") {
  NotificationFixture fixture;
  VS::Content::NativeTextCatalog catalog;
  auto text =
      VS::Content::ParseNativeText(std::string(160, 'A'), "test.notice");
  if (!text) FAIL(text.error());
  catalog.strings["text.battle.notice.no-targets"] = std::move(*text);
  auto pages = VS::Battle::LayoutBattleNotice(
      catalog, VS::Content::BattleNotice::kNoTargets, {},
      VS::Render::LiveVariableFontGlyphWidths());
  if (!pages) FAIL(pages.error());
  REQUIRE(pages->current.glyphs.size() == 160);
  CHECK(pages->current.glyphs.front().y == 7);
  menu::StartLiveNotice(std::move(*pages), true);
  const auto box = menu::ReadLiveTextBox(kFirstBox);
  CHECK(box.flags.frame_shape == 1);
  CHECK(box.y_indent < 190);
  CHECK(menu::IsLiveSceneNotificationPending() == 0);
  menu::DismissLiveTextBox(kFirstBox);
}

TEST_CASE("Live notification polling waits for the box then narrows its timer",
          "[scene-notifications-live][F01380]") {
  NotificationFixture fixture;
  menu::ShowLiveSceneNotification(11, kAction, 1);
  CHECK(menu::IsLiveSceneNotificationPending() == 1);
  CHECK(menu::sceneNotificationTimer == 120);
  auto box = menu::ReadLiveTextBox(kFirstBox);
  box.flags.done = true;
  menu::WriteLiveTextBox(kFirstBox, box);
  CHECK(menu::IsLiveSceneNotificationPending() == 1);
  CHECK(menu::sceneNotificationTimer == 118);
  menu::sceneNotificationTimer = 2;
  CHECK(menu::IsLiveSceneNotificationPending() == 0);
  CHECK(menu::sceneNotificationTimer == 0);
  CHECK(menu::LiveSceneNotice() != nullptr);
}

TEST_CASE("Live untimed notification polls text completion without ticking",
          "[scene-notifications-live][F01380]") {
  NotificationFixture fixture;
  menu::ShowLiveSceneNotification(11, kAction, 0);
  auto box = menu::ReadLiveTextBox(kFirstBox);
  box.flags.done = true;
  box.speed = menu::kTextBoxFinishedSpeed;
  menu::WriteLiveTextBox(kFirstBox, box);
  CHECK(menu::IsLiveSceneNotificationPending() == 0);
  CHECK(menu::sceneNotificationTimer == 77);
}

namespace {
void CheckClosingBackdrop(int prior_state) {
  auto* cursor = VS::Render::packetScratch.primitive_cursor;
  menu::UpdateLiveTextBoxes();
  CHECK(menu::ReadLiveTextBox(kFirstBox).state < prior_state);
  CHECK(VS::Render::packetScratch.primitive_cursor == cursor);
  const auto draws = render_tests::ListedItems();
  CHECK(std::ranges::any_of(draws, [](const auto& item) {
    return item.slot == 12 &&
           item.polygon.material.picture ==
               VS::Render::PictureSample{VS::Render::Picture::kShadeRow};
  }));
}
}  // namespace

TEST_CASE(
    "Live notification release detaches its text while the backdrop closes",
    "[scene-notifications-live][F01381]") {
  NotificationFixture fixture;
  menu::ShowLiveSceneNotification(11, kAction, 1);
  REQUIRE(menu::LiveSceneNotice() != nullptr);
  menu::ReleaseLiveSceneNotification();
  CHECK(menu::sceneNotificationBuffer == nullptr);
  CHECK(menu::LiveSceneNotice() == nullptr);
  const auto closing = menu::ReadLiveTextBox(kFirstBox);
  CHECK(closing.state < 0);
  CHECK(closing.text == nullptr);
  CheckClosingBackdrop(closing.state);
  CHECK(menu::sceneNotificationTimer == 120);
  CHECK(menu::sceneNotificationTimed == 1);
}

TEST_CASE("Live notification release preserves a foreign text borrow",
          "[scene-notifications-live][F01381]") {
  NotificationFixture fixture;
  menu::ShowLiveSceneNotification(11, kAction, 1);
  const std::array<char, 2> foreign{9, kEnd};
  auto box = menu::ReadLiveTextBox(kFirstBox);
  box.text = foreign.data();
  menu::WriteLiveTextBox(kFirstBox, box);
  menu::ReleaseLiveSceneNotification();
  CHECK(menu::ReadLiveTextBox(kFirstBox).text == foreign.data());
  CHECK(menu::ReadLiveTextBox(kFirstBox).state < 0);
  const auto refused_frees = memory::RefusedLiveHeapRequestCount();
  menu::ReleaseLiveSceneNotification();
  CHECK(memory::RefusedLiveHeapRequestCount() == refused_frees);
}

TEST_CASE("Invalid live notification ownership never reports false completion",
          "[scene-notifications-live][F01380]") {
  NotificationFixture fixture;
  ValueRestore<int*> restore{menu::sceneNotificationBuffer};
  std::array<int, menu::kSceneNotificationBytes / sizeof(int)> foreign{};
  menu::sceneNotificationBuffer = foreign.data();
  const auto refusals = menu::RefusedLiveSceneNotificationCount();
  CHECK(menu::IsLiveSceneNotificationPending() == 1);
  CHECK(menu::sceneNotificationBuffer == foreign.data());
  CHECK(menu::RefusedLiveSceneNotificationCount() == refusals + 1);
}

namespace {
template <typename Entry>
Entry NotificationModuleEntry(unsigned address, Entry expected) {
  auto* resolved = VS::Content::ResolveModuleAddress(
      VS::Content::ModuleSymbols(), "BATTLE/BATTLE.PRG", address);
  CHECK(resolved == reinterpret_cast<void*>(expected));
  if (resolved != reinterpret_cast<void*>(expected)) {
    throw std::runtime_error("incorrect scene notification module entry");
  }
  return reinterpret_cast<Entry>(resolved);
}

void CheckColdNotificationReleased() {
  CHECK(menu::sceneNotificationBuffer == nullptr);
  CHECK(menu::LiveSceneNotice() == nullptr);
  CHECK(menu::ReadLiveTextBox(kFirstBox).text == nullptr);
  CHECK(menu::sceneNotificationTimer == 0);
  CHECK(menu::sceneNotificationTimed == 0);
}
}  // namespace

TEST_CASE("Original notification module entries operate the real text owner",
          "[scene-notification-integration][F01379][F01380][F01381]") {
  NotificationFixture fixture;
  NotificationModuleEntry(0x800CB2B8, &menu::ShowLiveSceneNotification)(
      11, kAction, 1);
  REQUIRE(menu::LiveSceneNotice() != nullptr);
  CHECK_FALSE(fixture.Cells().empty());
  CHECK(NotificationModuleEntry(0x800CB45C,
                                &menu::IsLiveSceneNotificationPending)() == 1);
  NotificationModuleEntry(0x800CB50C, &menu::ReleaseLiveSceneNotification)();
  CHECK(menu::sceneNotificationBuffer == nullptr);
  CHECK(menu::LiveSceneNotice() == nullptr);
}

TEST_CASE(
    "Cold session releases notification storage before clearing its alias",
    "[scene-notification-integration][scene-notification-boundary]"
    "[F01381]") {
  const game_clear_live_tests::SavedModuleData saved_module;
  const game_clear_live_tests::SavedGlobals<menu::textBoxSelector,
                                            VS::Event::isTextBoxAwaitingClose>
      saved_ui;
  NotificationFixture fixture;
  const int timed = GENERATE(0, 1);
  menu::ShowLiveSceneNotification(11, kAction, timed);
  auto* const foreign = memory::AllocateLiveFromLowEnd(32);
  REQUIRE(menu::LiveSceneNotice() != nullptr);
  REQUIRE(foreign != nullptr);
  CHECK(VS::Boot::RunLiveSessionLoop([] { return 7; }, [] { return 9; }) == 7);
  CheckColdNotificationReleased();
  CHECK(memory::LivePayloadCapacity(foreign).has_value());
  memory::FreeLiveFromLowEnd(foreign);
}

TEST_CASE(
    "Stopped-frame heap reset detaches notification text and permits reentry",
    "[scene-notification-integration][scene-notification-boundary]"
    "[F01381]") {
  const game_clear_live_tests::SavedModuleData saved_module;
  NotificationFixture fixture;
  menu::ShowLiveSceneNotification(11, kAction, 1);
  const std::array<char, 2> foreign{9, kEnd};
  auto other = menu::ReadLiveTextBox(6);
  other.text = foreign.data();
  menu::WriteLiveTextBox(6, other);
  VS::Boot::ResetLiveSessionHeap();
  REQUIRE(menu::sceneNotificationBuffer == nullptr);
  REQUIRE(menu::ReadLiveTextBox(kFirstBox).text == nullptr);
  CHECK(menu::ReadLiveTextBox(6) == other);
  CHECK(menu::sceneNotificationTimer == 120);
  CHECK(menu::sceneNotificationTimed == 1);
  menu::ShowLiveSceneNotification(11, kAction, 1);
  CHECK(menu::LiveSceneNotice() != nullptr);
  CHECK(menu::IsLiveSceneNotificationPending() == 1);
}

TEST_CASE(
    "Checked notification cleanup refuses invalid ownership without mutation",
    "[scene-notification-integration][scene-notification-boundary]"
    "[F01381]") {
  NotificationFixture fixture;
  ValueRestore<int*> restore{menu::sceneNotificationBuffer};
  const bool undersized_heap = GENERATE(false, true);
  std::array<int, menu::kSceneNotificationBytes / sizeof(int)> foreign{};
  auto* const owner =
      undersized_heap
          ? static_cast<int*>(memory::AllocateLiveFromHighEnd(sizeof(int)))
          : foreign.data();
  if (owner == nullptr) throw std::runtime_error("missing refusal-test owner");
  menu::sceneNotificationBuffer = owner;
  const auto box = menu::ReadLiveTextBox(kFirstBox);
  const auto refusals = menu::RefusedLiveSceneNotificationCount();
  CHECK_FALSE(menu::CleanupLiveSceneNotificationOwnedState());
  CHECK(menu::sceneNotificationBuffer == owner);
  CHECK(menu::ReadLiveTextBox(kFirstBox) == box);
  CHECK(menu::sceneNotificationTimer == 77);
  CHECK(menu::sceneNotificationTimed == 0);
  CHECK(menu::RefusedLiveSceneNotificationCount() == refusals + 1);
  if (undersized_heap) {
    CHECK(memory::LivePayloadCapacity(owner).has_value());
    if (memory::LivePayloadCapacity(owner)) memory::FreeLiveFromHighEnd(owner);
  }
}
