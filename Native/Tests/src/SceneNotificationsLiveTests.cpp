#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Battle/Hud.hpp"
#include "Battle/TextBoxes.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/GameTextCodec.hpp"
#include "Content/ModuleData.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Effects/ScreenEffectState.hpp"
#include "Event/ScriptVmLiveState.hpp"
#include "Menu/EquipmentDetailControllersLiveFixture.hpp"
#include "Menu/Framework/Menus.hpp"
#include "Menu/GameClearLifecycleLiveFixture.hpp"
#include "Menu/SceneNotifications.hpp"
#include "Menu/SceneNotificationsLive.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Menu/TextBoxUpdate.hpp"
#include "Menu/TextBoxUpdateLive.hpp"
#include "Menu/TextBoxUpdateLiveRestore.hpp"
#include "State/Timers.hpp"
#include "TestSupport/ActionRoot.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace {
namespace menu = VS::Menu;
namespace memory = VS::Core::Memory;
using equipment_detail_tests::ArrayRestore;
using equipment_detail_tests::ValueRestore;
constexpr std::size_t kAction = 24;
constexpr std::int32_t kFirstItem = 0x1CA;
constexpr std::size_t kNotificationText = 32;
constexpr std::size_t kActionText = 100;
constexpr std::size_t kSpellText = 224;
constexpr std::size_t kActionType = 2;
constexpr std::size_t kActionTextIndex = 22 + kActionType;
constexpr char kEnd = static_cast<char>(VS::Render::kTextTerminator);
constexpr std::size_t kFirstBox = 7;

struct NotificationFixture : equipment_detail_tests::LiveFixture {
  VS::test_support::ActionRoot actions;
  std::vector<std::byte> arena = std::vector<std::byte>(0x20000);
  memory::ScopedLiveGameHeap heap{arena};
  ValueRestore<int*> saved_buffer{menu::sceneNotificationBuffer};
  ValueRestore<std::uint8_t> saved_timer{menu::sceneNotificationTimer};
  ValueRestore<std::uint8_t> saved_timed{menu::sceneNotificationTimed};
  ArrayRestore<std::uint16_t, std::size(VS::Battle::doorStrings)> saved_door{
      VS::Battle::doorStrings};
  ArrayRestore<std::uint16_t, std::size(VS::Menu::menuStrings)> saved_menu{
      VS::Menu::menuStrings};
  game_clear_live_tests::SavedGlobals<menu::kNotificationItemNames> saved_items;
  text_box_tests::LiveUpdateRestore saved_update;

  NotificationFixture() {
    menu::sceneNotificationBuffer = nullptr;
    menu::sceneNotificationTimer = 77;
    menu::sceneNotificationTimed = 0;
    VS::Battle::stringContext = {};
    std::ranges::fill(menu::textBoxes, menu::TextBoxState{});
    std::ranges::fill(VS::Battle::doorStrings, std::uint16_t{0});
    std::ranges::fill(VS::Menu::menuStrings, std::uint16_t{0});
    VS::Battle::doorStrings[1] = kNotificationText;
    SetTemplate(VS::Battle::doorStrings, kNotificationText);
    VS::Menu::menuStrings[kActionTextIndex] = kActionText;
    SetTemplate(VS::Menu::menuStrings, kActionText);
    SetTemplate(VS::Menu::menuStrings, kSpellText);
    actions.definitions.actions[kAction].kind = kActionType;
    actions.Publish();
    menu::kNotificationItemNames[0][0] = 7;
    menu::kNotificationItemNames[0][1] = 8;
    menu::kNotificationItemNames[0][2] = kEnd;
    menu::SessionTextBoxOrdering().Begin(0);
    VS::State::tickSpeed = 2;
    VS::Battle::lowerScreenUiState = 0;
    VS::Effects::screenEffectOverlay = nullptr;
    VS::Effects::screenEffectDefaults = {};
  }
  ~NotificationFixture() { menu::ReleaseLiveSceneNotification(); }
  // The notice's opening bytes: the template's prefix, then the name through
  // its terminator.
  static std::vector<std::uint8_t> Expected(const std::string& name) {
    std::vector<std::uint8_t> bytes{0xF8, 0, 0xFB, 4};
    const auto encoded = VS::Content::EncodeActionName(name);
    if (!encoded) throw std::runtime_error(encoded.error());
    for (const auto byte : *encoded) {
      bytes.push_back(static_cast<std::uint8_t>(byte));
      if (byte == std::byte{0xE7}) break;
    }
    return bytes;
  }
  static void SetTemplate(std::span<std::uint16_t> table, std::size_t offset) {
    table[offset] = 0x00FF;
    table[offset + 1] = 0x00E7;
  }
  std::span<const std::uint8_t> Buffer() const {
    const auto capacity =
        memory::LivePayloadCapacity(menu::sceneNotificationBuffer);
    if (!capacity || *capacity < menu::kSceneNotificationBytes) {
      throw std::runtime_error("notification did not allocate its text");
    }
    return {
        reinterpret_cast<const std::uint8_t*>(menu::sceneNotificationBuffer),
        menu::kSceneNotificationBytes};
  }
};
}  // namespace

TEST_CASE("Live action and mastered notices format into a bounded heap owner",
          "[scene-notifications-live][F01379]") {
  NotificationFixture fixture;
  const int kind = GENERATE(11, 12);
  const auto refusals = menu::RefusedLiveSceneNotificationCount();
  menu::ShowLiveSceneNotification(kind, kAction, 0x101);
  const auto bytes = fixture.Buffer();
  const auto expected = NotificationFixture::Expected(
      fixture.actions.definitions.actions[kAction].name);
  CHECK(std::ranges::equal(bytes.first(expected.size()), expected));
  const auto box = menu::ReadLiveTextBox(kFirstBox);
  CHECK(box.text == reinterpret_cast<const char*>(bytes.data()));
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
  const auto bytes = fixture.Buffer();
  const auto expected = NotificationFixture::Expected(native.name);
  CHECK(std::ranges::equal(bytes.first(expected.size()), expected));
  CHECK(menu::RefusedLiveSceneNotificationCount() == refusals);
}

namespace {
void LoadNoticeTables() {
  const auto program =
      VS::test_support::ReadTestFile(std::filesystem::path("Native") / "data" /
                                     "disc" / "BATTLE" / "BATTLE.PRG");
  const std::vector<unsigned char> bytes(program.begin(), program.end());
  const auto entries = VS::Content::ModuleDataEntries();
  for (auto* target : {static_cast<void*>(&VS::Battle::doorStrings),
                       static_cast<void*>(&menu::kNotificationItemNames)}) {
    const auto owner = std::ranges::find(entries, target,
                                         &VS::Content::ModuleDataEntry::target);
    if (owner == entries.end() ||
        !VS::Content::CopyModuleDataEntry(*owner, bytes)) {
      FAIL("missing bounded scene notification table");
    }
  }
}

void CheckItemNotice(NotificationFixture& fixture, int kind, int item,
                     std::span<const std::byte> name) {
  INFO("item " << item << " kind " << kind);
  const auto before = menu::RefusedLiveSceneNotificationCount();
  menu::ShowLiveSceneNotification(kind, item, 1);
  REQUIRE(menu::sceneNotificationBuffer != nullptr);
  CHECK(menu::RefusedLiveSceneNotificationCount() == before);
  const auto buffer = std::as_bytes(fixture.Buffer());
  const auto end = std::ranges::find(buffer, std::byte{0xE7});
  REQUIRE(end != buffer.end());
  const auto first =
      std::ranges::search(buffer.begin(), end, name.begin(), name.end());
  REQUIRE(!first.empty());
  if (kind == 9) {
    const auto second =
        std::ranges::search(first.end(), end, name.begin(), name.end());
    CHECK_FALSE(second.empty());
  }
  CHECK(menu::sceneNotificationTimer == 120);
  menu::ReleaseLiveSceneNotification();
  CHECK(menu::sceneNotificationBuffer == nullptr);
  CHECK(menu::ReadLiveTextBox(kFirstBox).text == nullptr);
}
}  // namespace

TEST_CASE("Live key and sigil notices retain all 32 complete original subjects",
          "[scene-notifications-live][notification-items][extract]") {
  NotificationFixture fixture;
  LoadNoticeTables();
  const auto book =
      VS::test_support::ReadTestFile(std::filesystem::path("Native") / "data" /
                                     "disc" / "MENU" / "ITEMNAME.BIN");
  constexpr std::size_t kSlotBytes = 24;
  for (int item = kFirstItem; item < kFirstItem + 32; ++item) {
    const auto slot =
        std::as_bytes(std::span(book))
            .subspan(static_cast<std::size_t>(item) * kSlotBytes, kSlotBytes);
    const auto decoded =
        VS::Content::DecodeGameText(slot, "notification subject");
    if (!decoded || decoded->consumed < 2) FAIL("invalid original item name");
    const auto name = slot.first(decoded->consumed - 1);
    const bool sigil = item >= 466;
    CheckItemNotice(fixture, sigil ? 8 : 6, item, name);
    CheckItemNotice(fixture, sigil ? 9 : 7, item, name);
  }
}

TEST_CASE("Live item notices refuse adjacent data and unterminated subjects",
          "[scene-notifications-live][notification-items]") {
  NotificationFixture fixture;
  auto item = kFirstItem;
  SECTION("first address after the final subject") {
    item += 32;
    VS::Battle::doorStrings[kNotificationText] = 0xE701;
  }
  SECTION("no terminator before the next subject") {
    std::ranges::fill(menu::kNotificationItemNames[0], char{1});
    menu::kNotificationItemNames[1][0] = kEnd;
  }
  const auto previous = menu::ReadLiveTextBox(kFirstBox);
  const auto refusals = menu::RefusedLiveSceneNotificationCount();
  menu::ShowLiveSceneNotification(1, item, 1);
  CHECK(menu::RefusedLiveSceneNotificationCount() == refusals + 1);
  CHECK(menu::sceneNotificationBuffer == nullptr);
  CHECK(menu::ReadLiveTextBox(kFirstBox) == previous);
  CHECK(menu::sceneNotificationTimer == 77);
}

TEST_CASE("Live item notices do not index the smaller action table",
          "[scene-notifications-live][F01379]") {
  NotificationFixture fixture;
  menu::ShowLiveSceneNotification(1, kFirstItem, 256);
  const auto bytes = fixture.Buffer();
  const std::array<std::uint8_t, 4> expected{7, 8, 0xE7, 4};
  CHECK(std::ranges::equal(bytes.first(expected.size()), expected));
  CHECK(VS::Battle::stringContext.strings[0] ==
        menu::kNotificationItemNames[0].data());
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
    constexpr std::size_t kLongTextWords = 60;
    std::fill_n(VS::Battle::doorStrings + kNotificationText, kLongTextWords,
                std::uint16_t{0x0101});
    VS::Battle::doorStrings[kNotificationText + kLongTextWords] = 0x00E7;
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
  const auto bytes = fixture.Buffer();
  const std::vector<std::uint8_t> text(bytes.begin(), bytes.end());
  auto* owner = menu::sceneNotificationBuffer;
  const auto refusals = menu::RefusedLiveSceneNotificationCount();
  menu::ShowLiveSceneNotification(1, kFirstItem, 0);
  CHECK(menu::sceneNotificationBuffer == owner);
  CHECK(std::ranges::equal(fixture.Buffer(), text));
  CHECK(menu::RefusedLiveSceneNotificationCount() == refusals + 1);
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
  CHECK(memory::LivePayloadCapacity(menu::sceneNotificationBuffer).has_value());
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

TEST_CASE(
    "Live notification release detaches its text while the backdrop closes",
    "[scene-notifications-live][F01381]") {
  NotificationFixture fixture;
  menu::ShowLiveSceneNotification(11, kAction, 1);
  auto* owner = menu::sceneNotificationBuffer;
  menu::ReleaseLiveSceneNotification();
  CHECK(menu::sceneNotificationBuffer == nullptr);
  CHECK_FALSE(memory::LivePayloadCapacity(owner).has_value());
  const auto closing = menu::ReadLiveTextBox(kFirstBox);
  CHECK(closing.state < 0);
  CHECK(closing.text == nullptr);
  auto* cursor = VS::Render::FrameScratchpad().primitive_cursor;
  menu::UpdateLiveTextBoxes();
  CHECK(menu::ReadLiveTextBox(kFirstBox).state < closing.state);
  CHECK(VS::Render::FrameScratchpad().primitive_cursor != cursor);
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

void CheckColdNotificationReleased(void* owner) {
  CHECK(menu::sceneNotificationBuffer == nullptr);
  CHECK_FALSE(memory::LivePayloadCapacity(owner).has_value());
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
  auto* const owner = menu::sceneNotificationBuffer;
  REQUIRE(owner != nullptr);
  CHECK(fixture.Buffer()[0] == 0xF8);
  CHECK(NotificationModuleEntry(0x800CB45C,
                                &menu::IsLiveSceneNotificationPending)() == 1);
  NotificationModuleEntry(0x800CB50C, &menu::ReleaseLiveSceneNotification)();
  CHECK(menu::sceneNotificationBuffer == nullptr);
  CHECK_FALSE(memory::LivePayloadCapacity(owner).has_value());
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
  auto* const owner = menu::sceneNotificationBuffer;
  auto* const foreign = memory::AllocateLiveFromLowEnd(32);
  REQUIRE(owner != nullptr);
  REQUIRE(foreign != nullptr);
  CHECK(VS::Boot::RunLiveSessionLoop([] { return 7; }, [] { return 9; }) == 7);
  CheckColdNotificationReleased(owner);
  CHECK(memory::LivePayloadCapacity(foreign).has_value());
  memory::FreeLiveFromLowEnd(foreign);
  if (memory::LivePayloadCapacity(owner)) memory::FreeLiveFromHighEnd(owner);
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
  CHECK(memory::LivePayloadCapacity(menu::sceneNotificationBuffer).has_value());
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
