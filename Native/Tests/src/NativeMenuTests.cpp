#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Audio/Driver/SoundDriver.hpp"
#include "Audio/MixControlLive.hpp"
#include "Audio/Mixer/VoiceMixer.hpp"
#include "Audio/Seq/Channel.hpp"
#include "Audio/SfxChannelGroups.hpp"
#include "Audio/SoundBanksLive.hpp"
#include "Audio/SoundPlaybackLive.hpp"
#include "Audio/Stream.hpp"
#include "Boot/Session.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/CreditsFontCatalog.hpp"
#include "Content/CreditsTimeline.hpp"
#include "Content/DataStore.hpp"
#include "Content/FieldLocationCatalog.hpp"
#include "Content/ModuleData.hpp"
#include "Content/MpdFile.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/ZndFile.hpp"
#include "Content/ZoneTables.hpp"
#include "Core/Log.hpp"
#include "Ending/Credits/StaffRollCore.hpp"
#include "Ending/EndingLive.hpp"
#include "Extract/AreaMapConversion.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/EffectPackageConversion.hpp"
#include "Extract/RoomConversion.hpp"
#include "Extract/ZndConversion.hpp"
#include "Field/Mpd.hpp"
#include "Input/Actions.hpp"
#include "Input/ControllerLive.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/InventoryModel.hpp"
#include "Menu/Container/Storage.hpp"
#include "Menu/Files.hpp"
#include "Menu/FilesLive.hpp"
#include "Menu/FilesLiveState.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/MenuSessionRestore.hpp"
#include "Save/FileMenuLive.hpp"
#include "Save/NativeContainerLive.hpp"
#include "Save/NativeFilePresentation.hpp"
#include "Save/NativeMenu.hpp"
#include "Save/RuntimeSnapshot.hpp"
#include "State/Ashley.hpp"
#include "State/Location.hpp"
#include "State/PlayTime.hpp"
#include "State/Progress.hpp"
#include "State/RoomMemory.hpp"
#include "State/StateFlags.hpp"
#include "TestSupport/AreaScenes.hpp"
#include "TestSupport/EndingDisplayRecorder.hpp"
#include "TestSupport/EndingResultsRoot.hpp"
#include "TestSupport/FieldLocationsRoot.hpp"
#include "TestSupport/Inventory.hpp"
#include "TestSupport/ItemCatalogRoot.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/RoomInstances.hpp"
#include "TestSupport/StaffRollImages.hpp"
#include "Title/SaveFiles.hpp"
#include "Title/TitleMenuLive.hpp"

namespace {
namespace fs = std::filesystem;
namespace Save = VS::Game::Save;

constexpr std::size_t kSoundCount = 12;
std::array<unsigned, kSoundCount>* soundCalls = nullptr;

void CountSound(VS::Audio::CommandParams* parameters) {
  if (soundCalls != nullptr && parameters->param1 < soundCalls->size()) {
    ++(*soundCalls)[parameters->param1];
  }
}

struct MenuFixture {
  VS::test_support::ItemCatalogDataRoot catalog;
  VS::test_support::LiveInventoryScope inventory_scope;
  fs::path root;
  VS::Input::Settings settings = VS::Input::LiveSettings();
  bool active = VS::Boot::LiveSessionState().gameplay_active;
  decltype(VS::Input::LiveControllerState().buttons.pressed) pressed =
      VS::Input::LiveControllerState().buttons.pressed;
  std::uint32_t repeat = VS::Input::LiveControllerState().buttons.repeat;
  std::array<std::uint32_t, 12> sound_offsets{};
  std::array<std::uint16_t, 12> sound_selectors{};
  VS::Audio::Playback::ScopedLiveEffectTables sound_tables{
      {.program_offsets = sound_offsets,
       .bank_selectors = sound_selectors,
       .program_data = {}}};
  VS::Audio::CommandHandler sound_handler =
      VS::Audio::Mixer::kCommandHandlers[0x20];
  VS::Audio::DriverArguments sound_arguments =
      VS::Audio::Driver::commandArguments;
  VS::Audio::CommandParams sound_params = VS::Audio::Mixer::commandParams;
  int sound_group = VS::Audio::nextSfxChannelGroup7E;
  std::array<unsigned, kSoundCount> sounds{};
  std::array<unsigned, kSoundCount>* previous_calls = soundCalls;

  MenuFixture() {
    static std::atomic<unsigned> counter = 0;
    const auto tick =
        std::chrono::steady_clock::now().time_since_epoch().count();
    root = fs::current_path() / "build" / "quality" / "native-menu-tests" /
           ("vs-native-menu-" + std::to_string(tick) + "-" +
            std::to_string(counter.fetch_add(1)));
    fs::create_directories(root.parent_path());
    REQUIRE(fs::create_directory(root));
    Save::ConfigureDirectory(root);
    VS::Boot::LiveSessionState().gameplay_active = false;
    VS::Input::LiveControllerState().buttons.pressed = 0;
    VS::Input::LiveControllerState().buttons.repeat = 0;
    sound_selectors.fill(0x8000);
    VS::Audio::Mixer::kCommandHandlers[0x20] = CountSound;
    VS::Audio::nextSfxChannelGroup7E = 2;
    soundCalls = &sounds;
  }

  ~MenuFixture() {
    try {
      Save::ShutdownFileMenus();
      VS::Input::LiveSettings() = settings;
      VS::Boot::LiveSessionState().gameplay_active = active;
      VS::Input::LiveControllerState().buttons.pressed = pressed;
      VS::Input::LiveControllerState().buttons.repeat = repeat;
      VS::Audio::Mixer::kCommandHandlers[0x20] = sound_handler;
      VS::Audio::Driver::commandArguments = sound_arguments;
      VS::Audio::Mixer::commandParams = sound_params;
      VS::Audio::nextSfxChannelGroup7E = sound_group;
      soundCalls = previous_calls;
      std::error_code error;
      fs::remove_all(root, error);
      if (error) {
        VS::Core::LogError("test", "Cannot clean native menu fixture: {}",
                           error.message());
        std::abort();
      }
    } catch (...) {
      std::abort();
    }
  }
};

struct LegacyFileMenuState {
  static constexpr auto kMessageMarker = VS::Menu::Files::kTextSaving;
  decltype(VS::Menu::Files::memoryCardMessage) message =
      VS::Menu::Files::memoryCardMessage;
  int cursor = VS::Menu::Files::selectCursorXy;
  char not_saved = VS::Menu::Files::dataNotSaved;
  int progress = VS::Menu::Files::fileProgressCounter;
  std::uint16_t transfer_target = VS::Title::transferProgressTarget;

  LegacyFileMenuState() {
    VS::Menu::Files::memoryCardMessage = kMessageMarker;
    VS::Menu::Files::selectCursorXy = 81;
    VS::Menu::Files::dataNotSaved = 1;
    VS::Menu::Files::fileProgressCounter = 42;
    VS::Title::transferProgressTarget = 0x1234;
  }

  ~LegacyFileMenuState() {
    VS::Menu::Files::memoryCardMessage = message;
    VS::Menu::Files::selectCursorXy = cursor;
    VS::Menu::Files::dataNotSaved = not_saved;
    VS::Menu::Files::fileProgressCounter = progress;
    VS::Title::transferProgressTarget = transfer_target;
  }
};

template <typename T>
void Put(std::vector<std::uint8_t>& bytes, std::size_t offset, const T& value) {
  if (bytes.size() < offset + sizeof(value)) {
    bytes.resize(offset + sizeof(value));
  }
  std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

struct MenuContentFixture {
  VS::Content::DataStore::ScopedOverride service;
  MenuFixture& menu;
  fs::path root;
  std::string manifest = "lba\tsize\tform\tpath\n";

  explicit MenuContentFixture(MenuFixture& fixture)
      : menu(fixture), root(menu.root / "content") {
    AddMaps();
    AddAreaMap();
    {
      std::ofstream output(root / "files.tsv");
      output << manifest;
      REQUIRE(output.good());
    }
    VS::Content::ConversionManifest conversions;
    VS::test_support::AddItemCatalog(root, VS::test_support::AllItemRows(),
                                     conversions);
    VS::test_support::AddEndingResultsCatalog(
        root, VS::test_support::SampleEndingResults(), conversions);
    VS::test_support::AddFieldLocationsTable(root, Locations(), conversions);
    const auto converted =
        VS::Extract::WriteConversionManifest(root, conversions);
    INFO((converted ? "conversions written" : converted.error()));
    REQUIRE(converted.has_value());
    static_cast<void>(
        VS::test_support::Required(VS::Extract::ConvertDiscZones(root, false)));
    static_cast<void>(
        VS::test_support::Required(VS::Extract::ConvertDiscRooms(root, false)));
    static_cast<void>(VS::test_support::Required(
        VS::Extract::ConvertDiscAreaMaps(root, false)));
    static_cast<void>(VS::test_support::Required(
        VS::Extract::ConvertDiscEffects(root, false)));
    const auto opened = VS::Content::DataStore::Open(root);
    INFO((opened ? "content open" : opened.error()));
    REQUIRE(opened.has_value());
  }

  // A room the fixture converts: zone `zone`'s slot 0 holds a side x side
  // grid in area map scene `scene`.
  struct RoomFile {
    std::uint8_t zone = 0;
    std::uint32_t side = 0;
    std::int32_t scene = 0;
    unsigned zone_sector = 0;
    unsigned room_sector = 0;
  };

  // MAP009 in zone 9 and the starting room MAP001 in zone 1, which the save
  // and load checks read as converted rooms (#563).
  void AddMaps() {
    AddRoom({.zone = 9,
             .side = 1,
             .scene = 1,
             .zone_sector = 100,
             .room_sector = 200});
    AddRoom({.zone = 1,
             .side = 8,
             .scene = 0,
             .zone_sector = 101,
             .room_sector = 201});
  }

  void AddRoom(const RoomFile& file) {
    auto room = VS::test_support::CollisionRoom(
        VS::test_support::FlatCollision(file.side, file.side, 0, 0, 0));
    room.gameplay.environment.emplace().area_map_scene = file.scene;
    const auto mpd = VS::test_support::Required(VS::Content::EncodeMpdFile(
        VS::test_support::Required(VS::Content::EncodeRoom(room, nullptr))));
    constexpr std::size_t kSectorBytes =
        VS::Content::DataStore::kDataSectorBytes;
    VS::Content::ZndFile zone;
    zone.rooms.push_back(
        {.sector = static_cast<std::int32_t>(file.room_sector),
         .bytes = static_cast<std::int32_t>(
             ((mpd.size() + kSectorBytes - 1) / kSectorBytes) * kSectorBytes)});
    Add(std::format("MAP/MAP{:03}.MPD", file.zone), mpd, file.room_sector);
    Add(std::format("MAP/ZONE{:03}.ZND", file.zone),
        VS::test_support::Required(VS::Content::EncodeZndFile(zone)),
        file.zone_sector);
  }

  // Locations 0 and 1 lead to the rooms of zones 9 and 1; both count.
  [[nodiscard]] std::string Locations() const {
    VS::Content::FieldLocationCatalog catalog;
    for (const std::uint8_t zone : {std::uint8_t{9}, std::uint8_t{1}}) {
      const std::string room = VS::test_support::NamedRoomId(
          root, std::format("MAP/MAP{:03}.MPD", zone));
      catalog.locations.push_back(
          {.id = VS::Content::FieldLocationIdentity(room),
           .location = static_cast<std::uint16_t>(catalog.locations.size()),
           .zone = VS::test_support::NamedZoneId(root, zone),
           .room = room,
           .zone_number = zone,
           .room_slot = 0,
           .counted = true});
    }
    return VS::Content::FormatFieldLocations(catalog);
  }

  // Scene 1's area map names zone 9's slot 0, and the program naming areas.
  void AddAreaMap() {
    const auto name = VS::test_support::AreaRoomNameBytes("A");
    Add("SMALL/SCEN001.ARM",
        VS::test_support::OneRoomAreaFile(9, 0, std::span(name)), 300);
    Add("MENU/MENU5.PRG", VS::test_support::AreaNamesProgram(), 400);
  }

  ~MenuContentFixture() { service.Restore(); }

  void Add(std::string_view name, std::span<const std::byte> bytes,
           unsigned sector) {
    const auto path = root / "disc" / fs::path(name);
    fs::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<const char*>(bytes.data()),
                 static_cast<std::streamsize>(bytes.size()));
    REQUIRE(output.good());
    manifest += std::to_string(sector) + "\t" + std::to_string(bytes.size()) +
                "\traw\t" + std::string(name) + "\n";
  }

  static Save::Document Document() {
    Save::Document document;
    document.generation = 1;
    document.saved_unix_ms = 1;
    auto& state = document.state;
    state.location.zone = 9;
    state.location.scene = 1;
    state.ashley.current_hp = 250;
    state.ashley.max_hp = 250;
    state.ashley.current_mp = 50;
    state.ashley.max_mp = 50;
    state.ashley.camera_distance = 1536;
    state.camera.distance = 1536;
    state.camera.zoom_mode = 1;
    state.room_cache[0].recency = 1;
    state.room_cache[0].zone = 9;
    return document;
  }

  void Store(const Save::Document& document,
             std::string_view name = "slot00.vssave") {
    const auto valid = Save::ValidateContent(document.state);
    INFO((valid ? "valid content" : valid.error()));
    REQUIRE(valid.has_value());
    const auto encoded = Save::Encode(document);
    INFO((encoded ? "encoded document" : encoded.error()));
    REQUIRE(encoded.has_value());
    std::ofstream output(menu.root / fs::path(name), std::ios::binary);
    output << *encoded;
    REQUIRE(output.good());
  }
};

void Buttons(int pressed, int repeat = 0) {
  VS::Input::LiveControllerState().buttons.pressed = pressed;
  VS::Input::LiveControllerState().buttons.repeat = repeat;
}

void ConfirmSave() {
  Buttons(VS::Input::Circle);
  CHECK(VS::Menu::UpdateLiveDataSaveMenu(0) == 0);
  Buttons(0, VS::Input::Up);
  CHECK(VS::Menu::UpdateLiveDataSaveMenu(0) == 0);
  Buttons(VS::Input::Circle);
  CHECK(VS::Menu::UpdateLiveDataSaveMenu(0) == 0);
  Buttons(0);
  CHECK(VS::Menu::UpdateLiveDataSaveMenu(0) == 0);
}

Save::NativeFileScreen Screen() {
  const auto screen = Save::FileMenuPresentation();
  REQUIRE(screen);
  return *screen;
}

int SelectedSlot() {
  const auto screen = Screen();
  REQUIRE(screen.files.size() == 3);
  REQUIRE(screen.selected_row >= 0);
  REQUIRE(screen.selected_row < 3);
  return screen.files[screen.selected_row].slot;
}

void Move(int direction, int (*update)(int)) {
  Buttons(0, direction);
  REQUIRE(update(0) == 0);
  Buttons(0);
  REQUIRE(update(0) == 0);
}

void ChooseYes(int (*update)(int)) {
  Buttons(VS::Input::Circle);
  REQUIRE(update(0) == 0);
  REQUIRE(Screen().confirmation);
  CHECK_FALSE(Screen().affirmative);
  Move(VS::Input::Up, update);
  REQUIRE(Screen().affirmative);
  Buttons(VS::Input::Circle);
  REQUIRE(update(0) == 0);
}

void Tick(int (*update)(int)) { REQUIRE(update(0) == 0); }

void BeginPicker(int (*update)(int), int init) {
  REQUIRE(update(init) == 0);
  Buttons(0);
  Tick(update);
}

void Press(int buttons, int (*update)(int)) {
  Buttons(buttons);
  Tick(update);
}

void CheckSounds(const MenuFixture& fixture,
                 std::array<unsigned, 5> menu_sounds) {
  std::array<unsigned, kSoundCount> expected{};
  std::copy(menu_sounds.begin(), menu_sounds.end(), expected.begin() + 4);
  CHECK(fixture.sounds == expected);
}

std::string BankDefinition(const VS::Items::InventoryModel& bank,
                           std::uint32_t legacy) {
  const auto item = bank.Items().FindLegacy(legacy);
  if (!item) throw std::runtime_error("missing container test definition");
  const auto* definition = bank.Items().Get(*item);
  if (definition == nullptr) {
    throw std::runtime_error("missing container definition");
  }
  return definition->id;
}

void CheckStagedBank(const VS::Items::InventoryModel* bank) {
  CHECK(&VS::Game::Save::ContainerInventory() == bank);
  const auto item = bank->HandleAt(VS::Items::InventoryTable::kMisc, 0);
  REQUIRE(item);
  if (!item) return;
  CHECK(bank->Misc(*item)->definition == BankDefinition(*bank, 323));
  CHECK(bank->Misc(*item)->count == 2);
}

void CheckSelectedSlot(int slot) { CHECK(SelectedSlot() == slot); }

void CheckTitlePickerWrapAndCancel() {
  Move(VS::Input::Down, VS::Menu::UpdateLiveLoadMenu);
  CHECK(SelectedSlot() == 0);
  Move(VS::Input::Up, VS::Menu::UpdateLiveLoadMenu);
  CHECK(SelectedSlot() == 99);
  CHECK(Screen().files.front().slot == 97);
  CHECK(Screen().files.back().slot == 99);
  Buttons(VS::Input::Cross);
  CHECK(VS::Menu::UpdateLiveLoadMenu(0) == -1);
  CHECK_FALSE(Save::FileMenuPresentation());
}

void BeginDataPicker(Save::FileMenuLiveResources& picker) {
  if (VS::Menu::UpdateLiveDataSaveMenu(2, picker) != 0) {
    FAIL("Data picker did not start");
    return;
  }
  Buttons(0);
  if (VS::Menu::UpdateLiveDataSaveMenu(0, picker) != 0) {
    FAIL("Data picker did not finish its initial read");
  }
}

void CheckIndependentDataPickerPresentation(
    Save::FileMenuLiveResources& first, Save::FileMenuLiveResources& second) {
  first.session.menu.row = 2;
  second.session.menu.row = 1;
  first.files[0].slot = 17;
  second.files[0].slot = 29;

  const auto first_screen = Save::FileMenuPresentation(first);
  const auto second_screen = Save::FileMenuPresentation(second);
  if (!first_screen || !second_screen) {
    FAIL("Both owned Data picker presentations should be active");
    return;
  }
  CHECK(first_screen->selected_row == 2);
  CHECK(second_screen->selected_row == 1);
  CHECK(first_screen->files.front().slot == 17);
  CHECK(second_screen->files.front().slot == 29);
}

void BeginOwnedContainerPicker(Save::FileMenuLiveResources& picker) {
  REQUIRE(Save::SelectContainer(1, picker) == 0);
  Buttons(0);
  REQUIRE(Save::SelectContainer(0, picker) == 0);
}

void BeginOwnedTitlePicker(Save::FileMenuLiveResources& picker) {
  REQUIRE(VS::Menu::UpdateLiveLoadMenu(2, picker) == 0);
  Buttons(0);
  REQUIRE(VS::Menu::UpdateLiveLoadMenu(0, picker) == 0);
}

void CheckContainerTail(const VS::Items::InventoryModel* bank) {
  CHECK(&VS::Game::Save::ContainerInventory() == bank);
  const auto item = bank->HandleAt(VS::Items::InventoryTable::kMisc, 255);
  REQUIRE(item);
  if (!item) return;
  CHECK(bank->Misc(*item)->definition == BankDefinition(*bank, 308));
  CHECK(bank->Misc(*item)->count == 2);
}

void CheckVerticalConsent() {
  Move(VS::Input::Left, VS::Game::Save::SelectContainer);
  CHECK_FALSE(Screen().affirmative);
  Move(VS::Input::Right, VS::Game::Save::SelectContainer);
  CHECK_FALSE(Screen().affirmative);
  Move(VS::Input::Up, VS::Game::Save::SelectContainer);
  CHECK(Screen().affirmative);
  Move(VS::Input::Down, VS::Game::Save::SelectContainer);
  CHECK_FALSE(Screen().affirmative);
}

void CheckCanceledConsent(const fs::path& root) {
  CHECK_FALSE(Screen().confirmation);
  CHECK(fs::is_empty(root));
}

void CheckFirstTwoFiles(std::array<Save::FileStatus, 2> expected) {
  const auto screen = Screen();
  REQUIRE(screen.files.size() == 3);
  CHECK(screen.files[0].status == expected[0]);
  CHECK(screen.files[1].status == expected[1]);
}

void CheckFailedSave(const MenuFixture& fixture) {
  REQUIRE(VS::Menu::LiveFileMenuStatusId() == "text.save.save-failed");
  CHECK(fixture.sounds[8] == 0);
  CHECK(VS::Input::LiveSettings().cumulative_save_count ==
        fixture.settings.cumulative_save_count);
  CHECK(VS::Input::LiveSettings().current_game_save_count ==
        fixture.settings.current_game_save_count);
  CHECK(VS::Input::LiveSettings().save_file_generation ==
        fixture.settings.save_file_generation);
  CHECK_FALSE(fs::exists(fixture.root / "slot00.vssave"));
}
}  // namespace

TEST_CASE("Native Continue scrolls all one hundred files vertically",
          "[save-menu]") {
  MenuFixture fixture;
  CHECK(VS::Game::Save::InitialTitleSelection() == 0);
  BeginPicker(VS::Menu::UpdateLiveLoadMenu, 2);
  CHECK(SelectedSlot() == 0);
  CHECK(Screen().summaries.size() == 3);
  CHECK(VS::Menu::LiveFileMenuStatusId() == "text.save.select");
  REQUIRE_FALSE(VS::Title::memoryCardMessage);
  for (int slot = 1; slot < 100; ++slot) {
    Move(VS::Input::Down, VS::Menu::UpdateLiveLoadMenu);
    CHECK(SelectedSlot() == slot);
    CHECK(Screen().files.front().slot == std::max(0, slot - 2));
  }
  CheckTitlePickerWrapAndCancel();
}

TEST_CASE("Native file screens have three cards without generic row panels",
          "[save-menu]") {
  MenuFixture fixture;
  BeginPicker(VS::Menu::UpdateLiveLoadMenu, 2);
  REQUIRE(Screen().files.size() == 3);
  CHECK(Screen().title);
  CHECK_FALSE(Screen().save);
  for (int i = 0; i < 10; ++i) {
    CHECK(VS::Title::fileMenuElements[i].state ==
          static_cast<std::uint8_t>(VS::Menu::Files::ElementState::kInactive));
  }
  for (const auto& file : Screen().files) {
    CHECK(file.status == Save::FileStatus::kEmpty);
    CHECK_FALSE(file.document);
  }
  Move(VS::Input::Left, VS::Menu::UpdateLiveLoadMenu);
  CheckSelectedSlot(0);
  Move(VS::Input::Right, VS::Menu::UpdateLiveLoadMenu);
  CheckSelectedSlot(0);
}

TEST_CASE("Native Save cannot bypass production save-point eligibility",
          "[save-menu]") {
  MenuFixture fixture;
  const auto before = VS::Input::LiveSettings();
  REQUIRE(VS::Menu::UpdateLiveDataSaveMenu(1) == 0);
  REQUIRE(VS::Menu::UpdateLiveDataSaveMenu(0) == 0);
  ConfirmSave();
  CHECK(VS::Menu::LiveFileMenuStatusId() == "text.save.save-failed");
  CHECK(!fs::exists(fixture.root / "slot00.vssave"));
  CHECK(VS::Input::LiveSettings().cumulative_save_count ==
        before.cumulative_save_count);
  CHECK(VS::Input::LiveSettings().current_game_save_count ==
        before.current_game_save_count);
  CHECK(VS::Input::LiveSettings().save_file_generation ==
        before.save_file_generation);
}

TEST_CASE("Native picker never replaces an invalid existing file",
          "[save-menu]") {
  MenuFixture fixture;
  const auto path = fixture.root / "slot00.vssave";
  {
    std::ofstream output(path, std::ios::binary);
    output << "unsupported or damaged save";
    REQUIRE(output.good());
  }
  CHECK(VS::Game::Save::InitialTitleSelection() == 1);
  REQUIRE(VS::Menu::UpdateLiveDataSaveMenu(1) == 0);
  REQUIRE(VS::Menu::UpdateLiveDataSaveMenu(0) == 0);
  CHECK(Screen().files.front().status == Save::FileStatus::kInvalid);
  CHECK(VS::Menu::LiveFileMenuStatusId() == "text.save.invalid");
  Buttons(VS::Input::Circle);
  CHECK(VS::Menu::UpdateLiveDataSaveMenu(0) == 0);
  CHECK(VS::Menu::LiveFileMenuStatusId() == "text.save.unusable");
  std::ifstream input(path, std::ios::binary);
  CHECK(std::string(std::istreambuf_iterator<char>(input), {}) ==
        "unsupported or damaged save");
}

TEST_CASE("Container selection owns typed storage beyond picker reentry",
          "[save-menu]") {
  MenuFixture fixture;
  BeginPicker(VS::Game::Save::SelectContainer, 1);
  Press(VS::Input::Circle, VS::Game::Save::SelectContainer);
  REQUIRE(Screen().confirmation);
  CHECK_FALSE(Screen().affirmative);
  Buttons(0, VS::Input::Up);
  Tick(VS::Game::Save::SelectContainer);
  Press(VS::Input::Circle, VS::Game::Save::SelectContainer);
  Buttons(0);
  REQUIRE(VS::Game::Save::SelectContainer(0) == 1);
  auto* bank = &VS::Game::Save::ContainerInventory();
  REQUIRE(bank != nullptr);
  CHECK(VS::Input::LiveSettings().container_empty == 1);
  VS::Items::InventoryState state;
  state.misc.push_back(
      {255, {.definition = BankDefinition(*bank, 308), .count = 2}});
  auto restored = Save::StorageInventory(state);
  REQUIRE(restored);
  if (!restored) return;
  *bank = std::move(*restored);
  REQUIRE(VS::Menu::UpdateLiveDataSaveMenu(2) == 0);
  CheckContainerTail(bank);
  VS::Game::Save::ReleaseContainer();
}

TEST_CASE("Container picker sessions stay with their supplied owners",
          "[save-menu]") {
  MenuFixture fixture;
  Save::FileMenuLiveResources first;
  Save::FileMenuLiveResources second;

  BeginOwnedContainerPicker(first);
  BeginOwnedContainerPicker(second);

  first.session.menu.row = 2;
  second.session.menu.row = 1;
  first.files[0].slot = 17;
  second.files[0].slot = 29;
  const auto first_screen = Save::FileMenuPresentation(first);
  const auto second_screen = Save::FileMenuPresentation(second);
  if (!first_screen || !second_screen) {
    FAIL("Both owned container picker presentations should be active");
    return;
  }
  CHECK(first_screen->selected_row == 2);
  CHECK(second_screen->selected_row == 1);
  CHECK(first_screen->files.front().slot == 17);
  CHECK(second_screen->files.front().slot == 29);
  CHECK_FALSE(Save::FileMenuPresentation());
}

TEST_CASE("Title picker sessions stay with their supplied owners",
          "[save-menu]") {
  MenuFixture fixture;
  Save::FileMenuLiveResources first;
  Save::FileMenuLiveResources second;

  BeginOwnedTitlePicker(first);
  BeginOwnedTitlePicker(second);

  first.session.menu.row = 2;
  second.session.menu.row = 1;
  first.files[0].slot = 17;
  second.files[0].slot = 29;
  const auto first_screen = Save::FileMenuPresentation(first);
  const auto second_screen = Save::FileMenuPresentation(second);
  if (!first_screen || !second_screen) {
    FAIL("Both owned title picker presentations should be active");
    return;
  }
  CHECK(first_screen->title);
  CHECK(second_screen->title);
  CHECK(first_screen->selected_row == 2);
  CHECK(second_screen->selected_row == 1);
  CHECK(first_screen->files.front().slot == 17);
  CHECK(second_screen->files.front().slot == 29);
  CHECK_FALSE(Save::FileMenuPresentation());
}

TEST_CASE("Native confirmation is vertical explicit consent and cancelable",
          "[save-menu]") {
  MenuFixture fixture;
  BeginPicker(VS::Game::Save::SelectContainer, 1);
  Press(VS::Input::Circle, VS::Game::Save::SelectContainer);
  REQUIRE(Screen().confirmation);
  CHECK_FALSE(Screen().affirmative);
  CheckVerticalConsent();
  Press(VS::Input::Circle, VS::Game::Save::SelectContainer);
  CheckCanceledConsent(fixture.root);
  Press(VS::Input::Circle, VS::Game::Save::SelectContainer);
  CHECK_FALSE(Screen().affirmative);
  Move(VS::Input::Up, VS::Game::Save::SelectContainer);
  CHECK(Screen().affirmative);
  Press(VS::Input::Cross, VS::Game::Save::SelectContainer);
  CheckCanceledConsent(fixture.root);
}

TEST_CASE("Native reentry retains the last file at the end of the scroll",
          "[save-menu]") {
  MenuFixture fixture;
  BeginPicker(VS::Game::Save::SelectContainer, 1);
  Move(VS::Input::Up, VS::Game::Save::SelectContainer);
  CheckSelectedSlot(99);
  Press(VS::Input::Circle, VS::Game::Save::SelectContainer);
  Move(VS::Input::Up, VS::Game::Save::SelectContainer);
  Press(VS::Input::Circle, VS::Game::Save::SelectContainer);
  Buttons(0);
  REQUIRE(VS::Game::Save::SelectContainer(0) == 1);
  BeginPicker(VS::Menu::UpdateLiveDataSaveMenu, 2);
  CheckSelectedSlot(99);
  CHECK(Screen().files.front().slot == 97);
  CHECK(Screen().files.back().slot == 99);
  CHECK_FALSE(Screen().title);
  CHECK(Screen().save);
  VS::Game::Save::ReleaseContainer();
}

TEST_CASE("Native session reset clears borrowed presentation and footer",
          "[save-menu]") {
  MenuFixture fixture;
  REQUIRE(VS::Menu::UpdateLiveLoadMenu(2) == 0);
  REQUIRE(VS::Menu::UpdateLiveLoadMenu(0) == 0);
  REQUIRE(Save::FileMenuPresentation());
  REQUIRE_FALSE(VS::Menu::LiveFileMenuStatusId().empty());
  Save::ResetFileMenuSession();
  CHECK_FALSE(Save::FileMenuPresentation());
  CHECK(VS::Menu::LiveFileMenuStatusId().empty());
  CHECK_FALSE(VS::Title::memoryCardMessage);
  VS::Game::Save::DrawFileOverlay(false);
  VS::Game::Save::DrawFileOverlay(true);
}

TEST_CASE("Data picker sessions own independent native resources",
          "[save-menu]") {
  MenuFixture fixture;
  Save::FileMenuLiveResources first;
  Save::FileMenuLiveResources second;

  BeginDataPicker(first);
  BeginDataPicker(second);
  CheckIndependentDataPickerPresentation(first, second);

  Save::ResetFileMenuSession(first);
  CHECK_FALSE(Save::FileMenuPresentation(first));
  CHECK(Save::FileMenuPresentation(second));
  Save::ResetFileMenuSession(second);
}

TEST_CASE("Data picker reset clears its owned card state", "[save-menu]") {
  MenuFixture fixture;
  VS::Menu::Files::State state;
  state.memory_card_message_entry = 7;
  state.cursor_position = 18;
  state.data_not_saved = 1;
  state.file_progress_counter = 29;
  state.transfer_progress.target = 0x4321;
  Save::FileMenuLiveResources picker;
  picker.files_state = &state;
  BeginDataPicker(picker);

  CHECK_FALSE(state.memory_card_message_entry);
  CHECK(state.cursor_position == 0);
  CHECK(state.data_not_saved == 0);
  CHECK(state.file_progress_counter == 0);
  CHECK(state.transfer_progress.target == 0x180);
  Save::ResetFileMenuSession(picker);
}

TEST_CASE("Data picker reset leaves shared card globals unchanged",
          "[save-menu]") {
  MenuFixture fixture;
  LegacyFileMenuState legacy;
  VS::Menu::Files::State state;
  Save::FileMenuLiveResources picker;
  picker.files_state = &state;
  BeginDataPicker(picker);

  CHECK(VS::Menu::Files::memoryCardMessage ==
        LegacyFileMenuState::kMessageMarker);
  CHECK(VS::Menu::Files::selectCursorXy == 81);
  CHECK(VS::Menu::Files::dataNotSaved == 1);
  CHECK(VS::Menu::Files::fileProgressCounter == 42);
  CHECK(VS::Title::transferProgressTarget == 0x1234);
  Save::ResetFileMenuSession(picker);
}

TEST_CASE("Native clear saves require staged original ending inputs",
          "[save-menu]") {
  MenuFixture fixture;
  REQUIRE(VS::Menu::UpdateLiveSaveMenu(1) == 0);
  CHECK(VS::Menu::LiveFileMenuStatusId() == "text.save.no-clear-save");
  Buttons(VS::Input::Circle);
  CHECK(VS::Menu::UpdateLiveSaveMenu(0) == -1);
  CHECK(fs::is_empty(fixture.root));
}

namespace {
struct ClearInputsFixture {
  decltype(VS::State::stateFlags) flags = VS::State::stateFlags;
  VS::test_support::LiveInventoryScope inventory_scope;
  VS::State::AshleySnapshot ashley = VS::State::ashleySnapshot;
  VS::Field::MpdDoorRecord entry = VS::State::savedEntryDoor;
  VS::State::RoomVisitFlags visits = VS::State::roomVisitProgress;
  VS::State::ScoreData score = VS::State::scoreData;
  decltype(VS::State::playTime) time = VS::State::playTime;
  decltype(std::to_array(VS::State::recentRoomEnemyStates)) caches =
      std::to_array(VS::State::recentRoomEnemyStates);
  decltype(VS::State::unlockedActionIds) action_unlocks =
      VS::State::unlockedActionIds;
  int cache_slot = VS::State::currentRoomStateSlot;

  // Without `commit`, the inputs are set and the clear is left to the test.
  explicit ClearInputsFixture(bool commit = true) {
    SetInputs();
    if (!commit) {
      return;
    }
    const auto clear = VS::Ending::LiveCommitClearProgress();
    if (!clear) throw std::runtime_error("the fixture's clear was refused");
    const auto offer = Save::PrepareClearSaveOffer(clear->clear_count);
    if (!offer) throw std::runtime_error(offer.error());
    Save::StageClearGame(*offer);
  }

  // The records of a game that reaches the ending.
  static void SetInputs() {
    VS::State::stateFlags = {};
    auto inventory = VS::test_support::EmptyInventory();
    VS::test_support::InventoryValue(inventory.Add(
        VS::Items::MiscItem{VS::test_support::ItemDefinition(308), 2}));
    VS::Items::ReplaceLiveInventory(std::move(inventory));
    VS::State::ashleySnapshot.stats =
        MenuContentFixture::Document().state.ashley;
    VS::State::savedEntryDoor = {};
    VS::State::savedEntryDoor.entry_tile_x = 4;
    VS::State::savedEntryDoor.entry_tile_z = 2;
    VS::State::roomVisitProgress = {};
    VS::State::scoreData = {};
    VS::State::playTime = {.frames = 0, .seconds = 0, .minutes = 0, .hours = 1};
    VS::State::currentRoomStateSlot = 0;
    std::fill_n(VS::State::recentRoomEnemyStates,
                std::size(VS::State::recentRoomEnemyStates),
                VS::State::RoomEnemyStates{});
    VS::State::ClearActionUnlocks();
    VS::State::SetActionUnlocked("action.normal", true);
    VS::Input::LiveSettings() = {};
    VS::Input::LiveSettings().current_game_save_count = 7;
    VS::Input::LiveSettings().cumulative_save_count = 19;
    VS::Input::LiveSettings().save_file_generation = 3;
  }

  ~ClearInputsFixture() {
    VS::State::stateFlags = flags;
    VS::State::ashleySnapshot = ashley;
    VS::State::savedEntryDoor = entry;
    VS::State::roomVisitProgress = visits;
    VS::State::scoreData = score;
    VS::State::playTime = time;
    std::move(caches.begin(), caches.end(), VS::State::recentRoomEnemyStates);
    VS::State::unlockedActionIds = std::move(action_unlocks);
    VS::State::currentRoomStateSlot = cache_slot;
  }
};

std::string FileBytes(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  REQUIRE(input.good());
  return {std::istreambuf_iterator<char>(input), {}};
}

void ExecuteClearSave() {
  BeginPicker(VS::Menu::UpdateLiveSaveMenu, 1);
  ChooseYes(VS::Menu::UpdateLiveSaveMenu);
  Buttons(0);
  Tick(VS::Menu::UpdateLiveSaveMenu);
}
}  // namespace

namespace {
void CheckClearSaveProgress(const Save::Document& document) {
  CHECK(document.generation == 1);
  CHECK(document.state.settings.cumulative_save_count == 20);
  CHECK(document.state.settings.current_game_save_count == 0);
  CHECK(document.state.settings.save_file_generation == 4);
  CHECK(document.state.script_flags[0] == 1);
}

void CheckClearSaveCarryover(const Save::Document& document) {
  CHECK(document.state.ashley.current_hp == 250);
  CHECK(document.state.ashley.current_mp == 50);
  CHECK(document.state.inventory.misc.empty());
  CHECK(std::find(document.state.learned_actions.begin(),
                  document.state.learned_actions.end(),
                  "action.normal") != document.state.learned_actions.end());
}

void CheckClearSaveSession() {
  CHECK(VS::Input::LiveSettings().cumulative_save_count == 20);
  CHECK(VS::Input::LiveSettings().current_game_save_count == 0);
  CHECK(VS::Menu::Files::dataNotSaved == 1);
  CHECK(VS::Content::FormatNativeText(Screen().summaries[0].room_name,
                                      "summary") == "CLEAR GAME");
}
}  // namespace

namespace {
// The value of an optional a test has established must be present.
template <class Optional>
auto& Engaged(Optional& optional) {
  if (!optional.has_value()) throw std::runtime_error("expected a value");
  return *optional;
}
}  // namespace

TEST_CASE("Quick confirmation is separate from Continue and starts at No",
          "[save-menu][quick-files]") {
  MenuFixture fixture;
  MenuContentFixture content(fixture);
  REQUIRE(fs::create_directory(fixture.root / "quick"));
  content.Store(MenuContentFixture::Document(), "quick\\slot00.vssave");
  CHECK(Save::InitialTitleSelection() == 0);
  Save::BeginQuickFile(false);
  const auto prompt = Save::CurrentQuickPrompt();
  CHECK((prompt.confirming && prompt.load && !prompt.yes));
  Buttons(VS::Input::Circle);
  CHECK(Save::UpdateQuickFile(true) == Save::QuickResult::kClosed);
  CHECK_FALSE(Save::ResumePending());
  Save::BeginQuickFile(true);
  Buttons(VS::Input::Up);
  CHECK(Save::UpdateQuickFile(true) == Save::QuickResult::kWaiting);
  CHECK(Save::CurrentQuickPrompt().yes);
  Save::ResetFileMenuSession();
  CHECK(Save::CurrentQuickPrompt().message.empty());
}

TEST_CASE("Quick files refuse missing or corrupt data and stale permissions",
          "[save-menu][quick-files]") {
  MenuFixture fixture;
  const auto path = fixture.root / "quick" / "slot00.vssave";
  Save::BeginQuickFile(false);
  CHECK_FALSE(Save::CurrentQuickPrompt().confirming);
  Save::BeginQuickFile(true);
  Buttons(VS::Input::Up);
  REQUIRE(Save::UpdateQuickFile(true) == Save::QuickResult::kWaiting);
  Buttons(VS::Input::Circle);
  CHECK(Save::UpdateQuickFile(false) == Save::QuickResult::kWaiting);
  CHECK_FALSE(fs::exists(path));
  std::ofstream(path) << "not a checkpoint";
  Save::BeginQuickFile(true);
  CHECK_FALSE(Save::CurrentQuickPrompt().confirming);
  CHECK(FileBytes(path) == "not a checkpoint");
  CHECK_FALSE(Save::ResumePending());
}

TEST_CASE("Original ending component writes a distinct native clear save",
          "[save-menu][save-clear]") {
  MenuFixture fixture;
  MenuContentFixture content(fixture);
  ClearInputsFixture ending;
  ExecuteClearSave();
  REQUIRE(VS::Menu::LiveFileMenuStatusId() == "text.save.complete");
  auto files = Save::Files::Open(fixture.root);
  REQUIRE(files);
  const auto loaded = files->Load(0);
  REQUIRE(loaded);
  REQUIRE(loaded->document.new_game_entry);
  CheckClearSaveProgress(loaded->document);
  CheckClearSaveCarryover(loaded->document);
  CheckClearSaveSession();
  Buttons(VS::Input::Circle);
  CHECK(VS::Menu::UpdateLiveSaveMenu(0) == 1);
  Save::ShutdownFileMenus();
  Save::ConfigureDirectory(fixture.root);
  CHECK(VS::Game::Save::InitialTitleSelection() == 1);
  BeginPicker(VS::Menu::UpdateLiveLoadMenu, 1);
  CHECK(Engaged(Screen().files.front().document).new_game_entry.has_value());
}

namespace {
void CheckOverwrittenBank(const fs::path& root) {
  auto files = Save::Files::Open(root);
  REQUIRE(files);
  const auto loaded = files->Load(0);
  REQUIRE(loaded);
  CHECK(loaded->document.generation == 2);
  CHECK(loaded->document.new_game_entry.has_value());
  using Misc = VS::Items::Slotted<VS::Items::MiscItem>;
  CHECK(loaded->document.state.storage.misc ==
        std::vector<Misc>{{64, {"consumable.item-308", 2}},
                          {255, {"consumable.item-308", 3}}});
}

void CheckReplacedRecoveredFile(const fs::path& root) {
  const auto files = Save::Files::Open(root);
  REQUIRE(files);
  const auto loaded = files->Load(0);
  REQUIRE(loaded);
  CHECK_FALSE(loaded->recovered);
  CHECK(loaded->document.new_game_entry.has_value());
  CHECK(loaded->document.generation == 2);
}

void CheckFailedClearSaveChangedNothing(const fs::path& path,
                                        const std::string& bytes) {
  CHECK(VS::Menu::LiveFileMenuStatusId() == "text.save.save-failed");
  CHECK(VS::Input::LiveSettings().cumulative_save_count == 19);
  CHECK(VS::Input::LiveSettings().current_game_save_count == 7);
  CHECK(VS::Input::LiveSettings().save_file_generation == 3);
  CHECK(FileBytes(path) == bytes);
}
}  // namespace

TEST_CASE("Clear overwrite preserves per-file bank and exact original reset",
          "[save-menu][save-clear]") {
  MenuFixture fixture;
  MenuContentFixture content(fixture);
  auto checkpoint = MenuContentFixture::Document();
  checkpoint.state.storage.misc = {{0, {"consumable.item-308", 1}},
                                   {63, {"consumable.item-308", 1}},
                                   {64, {"consumable.item-308", 2}},
                                   {255, {"consumable.item-308", 3}}};
  content.Store(checkpoint);
  const auto path = fixture.root / "slot00.vssave";
  const auto original = FileBytes(path);
  ClearInputsFixture ending;
  ExecuteClearSave();
  REQUIRE(VS::Menu::LiveFileMenuStatusId() == "text.save.complete");
  CHECK(FileBytes(path.string() + ".bak") == original);
  CheckOverwrittenBank(fixture.root);
}

TEST_CASE("Clear-save consent rejects changed content and reset releases input",
          "[save-menu][save-clear]") {
  MenuFixture fixture;
  MenuContentFixture content(fixture);
  ClearInputsFixture ending;
  BeginPicker(VS::Menu::UpdateLiveSaveMenu, 1);
  ChooseYes(VS::Menu::UpdateLiveSaveMenu);
  content.Store(MenuContentFixture::Document());
  const auto original = FileBytes(fixture.root / "slot00.vssave");
  Buttons(0);
  Tick(VS::Menu::UpdateLiveSaveMenu);
  CHECK(VS::Menu::LiveFileMenuStatusId() == "text.save.changed");
  CHECK(FileBytes(fixture.root / "slot00.vssave") == original);
  CHECK(VS::Input::LiveSettings().cumulative_save_count == 19);
  CHECK(VS::Input::LiveSettings().current_game_save_count == 7);
  Save::ResetFileMenuSession();
  REQUIRE(VS::Menu::UpdateLiveSaveMenu(1) == 0);
  CHECK(VS::Menu::LiveFileMenuStatusId() == "text.save.no-clear-save");
}

TEST_CASE("Clear saves retain explicit recovered-file replacement consent",
          "[save-menu][save-clear]") {
  MenuFixture fixture;
  MenuContentFixture content(fixture);
  const auto checkpoint = MenuContentFixture::Document();
  content.Store(checkpoint, "slot00.vssave.bak");
  const auto path = fixture.root / "slot00.vssave";
  {
    std::ofstream broken(path);
    broken << "corrupt primary";
  }
  const auto original = FileBytes(path);
  const auto backup = FileBytes(path.string() + ".bak");
  ClearInputsFixture ending;
  BeginPicker(VS::Menu::UpdateLiveSaveMenu, 1);
  REQUIRE(Screen().files[0].status == Save::FileStatus::kRecovered);
  Press(VS::Input::Circle, VS::Menu::UpdateLiveSaveMenu);
  CHECK(VS::Menu::LiveFileMenuStatusId() ==
        "text.save.confirm.replace-invalid");
  CHECK_FALSE(Screen().affirmative);
  Press(VS::Input::Circle, VS::Menu::UpdateLiveSaveMenu);  // Default No.
  CHECK_FALSE(Screen().confirmation);
  CHECK(FileBytes(path) == original);
  CHECK(FileBytes(path.string() + ".bak") == backup);
  ChooseYes(VS::Menu::UpdateLiveSaveMenu);
  Press(0, VS::Menu::UpdateLiveSaveMenu);
  REQUIRE(VS::Menu::LiveFileMenuStatusId() == "text.save.complete");
  CHECK(FileBytes(path.string() + ".bak") == backup);
  CheckReplacedRecoveredFile(fixture.root);
}

TEST_CASE("Clear-save failure leaves counters and original bytes unchanged",
          "[save-menu][save-clear]") {
  MenuFixture fixture;
  MenuContentFixture content(fixture);
  content.Store(MenuContentFixture::Document());
  const auto path = fixture.root / "slot00.vssave";
  const auto original = FileBytes(path);
  ClearInputsFixture ending;
  BeginPicker(VS::Menu::UpdateLiveSaveMenu, 1);
  ChooseYes(VS::Menu::UpdateLiveSaveMenu);
  // The target preview remains identical, but replacement cannot reserve its
  // lock. Exercise the same existing persistence failure as ordinary Save.
  REQUIRE(fs::create_directory(path.string() + ".lock"));
  Press(0, VS::Menu::UpdateLiveSaveMenu);
  CheckFailedClearSaveChangedNothing(path, original);
  REQUIRE(fs::remove(path.string() + ".lock"));
  Press(VS::Input::Circle, VS::Menu::UpdateLiveSaveMenu);
  Press(0, VS::Menu::UpdateLiveSaveMenu);
  ChooseYes(VS::Menu::UpdateLiveSaveMenu);
  Press(0, VS::Menu::UpdateLiveSaveMenu);
  CHECK(VS::Menu::LiveFileMenuStatusId() == "text.save.complete");
  CHECK(VS::Input::LiveSettings().cumulative_save_count == 20);
}

TEST_CASE(
    "Native Load dispatches selection sounds at file and affirmative consent",
    "[save-menu]") {
  MenuFixture fixture;
  MenuContentFixture content(fixture);
  content.Store(MenuContentFixture::Document());
  BeginPicker(VS::Menu::UpdateLiveLoadMenu, 2);
  REQUIRE(Screen().files.front().status == Save::FileStatus::kValid);
  CheckSounds(fixture, {});
  Move(VS::Input::Left, VS::Menu::UpdateLiveLoadMenu);
  Move(VS::Input::Right, VS::Menu::UpdateLiveLoadMenu);
  CheckSounds(fixture, {});
  Press(VS::Input::Circle, VS::Menu::UpdateLiveLoadMenu);
  CheckSounds(fixture, {0, 1, 0, 0, 0});
  CHECK_FALSE(Screen().affirmative);
  Move(VS::Input::Left, VS::Menu::UpdateLiveLoadMenu);
  Move(VS::Input::Right, VS::Menu::UpdateLiveLoadMenu);
  CheckSounds(fixture, {0, 1, 0, 0, 0});
  Move(VS::Input::Up, VS::Menu::UpdateLiveLoadMenu);
  CheckSounds(fixture, {1, 1, 0, 0, 0});
  Press(VS::Input::Circle, VS::Menu::UpdateLiveLoadMenu);
  // Both dispatches precede Execute and the C-only gameplay transition.
  CheckSounds(fixture, {1, 2, 0, 0, 0});
  CHECK_FALSE(Save::ResumePending());
}

TEST_CASE(
    "Native confirmation No cancellation and invalid files use original sounds",
    "[save-menu]") {
  MenuFixture fixture;
  BeginPicker(VS::Game::Save::SelectContainer, 1);
  Press(VS::Input::Circle, VS::Game::Save::SelectContainer);
  CheckSounds(fixture, {0, 1, 0, 0, 0});
  Press(VS::Input::Circle, VS::Game::Save::SelectContainer);
  CHECK_FALSE(Screen().confirmation);
  CheckSounds(fixture, {0, 1, 1, 0, 0});
  Press(VS::Input::Circle, VS::Game::Save::SelectContainer);
  Move(VS::Input::Up, VS::Game::Save::SelectContainer);
  Press(VS::Input::Cross, VS::Game::Save::SelectContainer);
  CHECK_FALSE(Screen().confirmation);
  CheckSounds(fixture, {1, 2, 2, 0, 0});
  Buttons(VS::Input::Cross);
  REQUIRE(VS::Game::Save::SelectContainer(0) == -1);
  CheckSounds(fixture, {1, 2, 3, 0, 0});

  BeginPicker(VS::Menu::UpdateLiveDataLoadMenu, 1);
  Press(VS::Input::Circle, VS::Menu::UpdateLiveDataLoadMenu);
  CHECK(VS::Menu::LiveFileMenuStatusId() == "text.save.unusable");
  CheckSounds(fixture, {1, 2, 3, 1, 0});
}

TEST_CASE(
    "Native wrap restores cached valid cards immediately and reentry is fresh",
    "[save-menu]") {
  MenuFixture fixture;
  MenuContentFixture content(fixture);
  content.Store(MenuContentFixture::Document());
  BeginPicker(VS::Menu::UpdateLiveLoadMenu, 2);
  REQUIRE(Screen().files.front().status == Save::FileStatus::kValid);
  REQUIRE(fs::remove(fixture.root / "slot00.vssave"));
  Move(VS::Input::Up, VS::Menu::UpdateLiveLoadMenu);
  REQUIRE(SelectedSlot() == 99);
  Buttons(0, VS::Input::Down);
  Tick(VS::Menu::UpdateLiveLoadMenu);
  // A reread would show Empty. Cached wrap must also avoid a blank read frame.
  REQUIRE(Screen().files.size() == 3);
  CheckSelectedSlot(0);
  CHECK(Screen().files.front().status == Save::FileStatus::kValid);
  CHECK(VS::Menu::LiveFileMenuStatusId() == "text.save.select");
  Buttons(VS::Input::Cross);
  REQUIRE(VS::Menu::UpdateLiveLoadMenu(0) == -1);
  BeginPicker(VS::Menu::UpdateLiveLoadMenu, 2);
  CHECK(Screen().files.front().status == Save::FileStatus::kEmpty);
}

TEST_CASE("Native revisits keep invalid and missing previews until fresh entry",
          "[save-menu]") {
  MenuFixture fixture;
  {
    std::ofstream invalid(fixture.root / "slot00.vssave");
    invalid << "damaged";
  }
  BeginPicker(VS::Menu::UpdateLiveLoadMenu, 2);
  CheckFirstTwoFiles({Save::FileStatus::kInvalid, Save::FileStatus::kEmpty});
  REQUIRE(fs::remove(fixture.root / "slot00.vssave"));
  {
    std::ofstream appeared(fixture.root / "slot01.vssave");
    appeared << "new damaged file";
  }
  Move(VS::Input::Up, VS::Menu::UpdateLiveLoadMenu);
  Buttons(0, VS::Input::Down);
  Tick(VS::Menu::UpdateLiveLoadMenu);
  CheckFirstTwoFiles({Save::FileStatus::kInvalid, Save::FileStatus::kEmpty});
  Buttons(VS::Input::Cross);
  REQUIRE(VS::Menu::UpdateLiveLoadMenu(0) == -1);
  BeginPicker(VS::Menu::UpdateLiveLoadMenu, 2);
  CheckFirstTwoFiles({Save::FileStatus::kEmpty, Save::FileStatus::kInvalid});
}

TEST_CASE("Native browsing surfaces filesystem errors on uncached slots",
          "[save-menu]") {
  MenuFixture fixture;
  BeginPicker(VS::Menu::UpdateLiveLoadMenu, 2);
  REQUIRE(fs::create_directory(fixture.root / "slot03.vssave"));
  Move(VS::Input::Down, VS::Menu::UpdateLiveLoadMenu);
  Move(VS::Input::Down, VS::Menu::UpdateLiveLoadMenu);
  Move(VS::Input::Down, VS::Menu::UpdateLiveLoadMenu);
  CHECK(VS::Menu::LiveFileMenuStatusId() == "text.save.read-error");
  Buttons(VS::Input::Cross);
  REQUIRE(VS::Menu::UpdateLiveLoadMenu(0) == -1);
}

TEST_CASE("Native load pickers open on the save with the highest generation",
          "[save-menu]") {
  MenuFixture fixture;
  MenuContentFixture content(fixture);
  auto older = MenuContentFixture::Document();
  older.state.settings.save_file_generation = 2;
  content.Store(older, "slot05.vssave");
  auto newer = MenuContentFixture::Document();
  newer.state.settings.save_file_generation = 9;
  content.Store(newer, "slot40.vssave");
  BeginPicker(VS::Menu::UpdateLiveLoadMenu, 2);
  CheckSelectedSlot(40);
  CHECK(Screen().files[1].status == Save::FileStatus::kValid);
  Buttons(VS::Input::Cross);
  REQUIRE(VS::Menu::UpdateLiveLoadMenu(0) == -1);
}

TEST_CASE(
    "Native cached load consent rejects changed content and recovery status",
    "[save-menu]") {
  MenuFixture fixture;
  MenuContentFixture content(fixture);
  auto document = MenuContentFixture::Document();
  bool recovered = false;
  SECTION("A different document with unchanged generation is not consented") {
    content.Store(document);
  }
  SECTION("Recovery consent is not consent to a newly valid primary") {
    content.Store(document, "slot00.vssave.bak");
    std::ofstream invalid(fixture.root / "slot00.vssave");
    invalid << "damaged primary";
    recovered = true;
  }
  BeginPicker(VS::Menu::UpdateLiveLoadMenu, 2);
  REQUIRE(Screen().files[0].status == (recovered ? Save::FileStatus::kRecovered
                                                 : Save::FileStatus::kValid));
  ChooseYes(VS::Menu::UpdateLiveLoadMenu);
  document.state.ashley.current_hp = 249;
  content.Store(document);
  Press(0, VS::Menu::UpdateLiveLoadMenu);
  CHECK(VS::Menu::LiveFileMenuStatusId() == "text.save.changed");
  CHECK_FALSE(Save::ResumePending());
  CheckSounds(fixture, {1, 2, 0, 0, 0});
  Press(VS::Input::Cross, VS::Menu::UpdateLiveLoadMenu);
  Press(0, VS::Menu::UpdateLiveLoadMenu);
  const auto refreshed = Screen().files[0].document;
  REQUIRE(refreshed);
  CHECK(Screen().files[0].status == Save::FileStatus::kValid);
  if (refreshed) {
    CHECK(refreshed->state.ashley.current_hp == 249);
  }
}

TEST_CASE("Native empty container consent revalidates an appeared save",
          "[save-menu]") {
  MenuFixture fixture;
  MenuContentFixture content(fixture);
  BeginPicker(VS::Game::Save::SelectContainer, 1);
  REQUIRE(Screen().files[0].status == Save::FileStatus::kEmpty);
  ChooseYes(VS::Game::Save::SelectContainer);
  content.Store(MenuContentFixture::Document());
  Press(0, VS::Game::Save::SelectContainer);
  CHECK(VS::Menu::LiveFileMenuStatusId() == "text.save.changed");
  CHECK_FALSE(Save::ResumePending());
}

TEST_CASE("Native save retry refreshes previews without losing staged storage",
          "[save-menu]") {
  MenuFixture fixture;
  BeginPicker(VS::Game::Save::SelectContainer, 1);
  ChooseYes(VS::Game::Save::SelectContainer);
  Buttons(0);
  REQUIRE(VS::Game::Save::SelectContainer(0) == 1);
  auto* bank = &VS::Game::Save::ContainerInventory();
  REQUIRE(bank->Add(VS::Items::MiscItem{
      .definition = BankDefinition(*bank, 323), .count = 2}));
  BeginPicker(VS::Menu::UpdateLiveDataSaveMenu, 2);
  ConfirmSave();
  CheckFailedSave(fixture);
  {
    std::ofstream appeared(fixture.root / "slot00.vssave");
    appeared << "changed after failed write";
  }
  Press(VS::Input::Circle, VS::Menu::UpdateLiveDataSaveMenu);
  Press(0, VS::Menu::UpdateLiveDataSaveMenu);
  CHECK(Screen().files[0].status == Save::FileStatus::kInvalid);
  REQUIRE(fs::remove(fixture.root / "slot00.vssave"));
  Press(VS::Input::Circle, VS::Menu::UpdateLiveDataSaveMenu);
  REQUIRE(VS::Menu::LiveFileMenuStatusId() == "text.save.unusable");
  Press(VS::Input::Circle, VS::Menu::UpdateLiveDataSaveMenu);
  Press(0, VS::Menu::UpdateLiveDataSaveMenu);
  REQUIRE(Screen().files[0].status == Save::FileStatus::kEmpty);
  ConfirmSave();
  CheckFailedSave(fixture);
  CheckStagedBank(bank);
  VS::Game::Save::ReleaseContainer();
}

TEST_CASE("Native cached previews cannot conceal missing load content",
          "[save-menu]") {
  MenuFixture fixture;
  MenuContentFixture content(fixture);
  content.Store(MenuContentFixture::Document());
  BeginPicker(VS::Menu::UpdateLiveLoadMenu, 2);
  REQUIRE(Screen().files[0].status == Save::FileStatus::kValid);
  REQUIRE(fs::remove(content.root / VS::test_support::NamedRoomJson(
                                        content.root, "MAP/MAP009.MPD")));
  ChooseYes(VS::Menu::UpdateLiveLoadMenu);
  Press(0, VS::Menu::UpdateLiveLoadMenu);
  CHECK(VS::Menu::LiveFileMenuStatusId() == "text.save.changed");
  CHECK_FALSE(Save::ResumePending());
  Press(VS::Input::Cross, VS::Menu::UpdateLiveLoadMenu);
  Press(0, VS::Menu::UpdateLiveLoadMenu);
  CHECK(Screen().files[0].status == Save::FileStatus::kInvalid);
  CHECK_FALSE(Screen().files[0].message.empty());
}

TEST_CASE("Invalid container menu states are diagnosed without mutating state",
          "[save-menu][container-state]") {
  bool diagnosed = false;
  const auto previous =
      VS::Core::SetLogObserver([&diagnosed](const VS::Core::LogRecord& record) {
        diagnosed |= record.level == VS::Core::LogLevel::Error &&
                     record.channel == "save" &&
                     record.message == "Invalid container menu state: 255";
      });
  VS::Menu::Files::State file_state;
  Save::FileMenuLiveResources picker;
  char state = static_cast<char>(255);
  const auto result =
      VS::Menu::Files::UpdateLiveContainerSave(state, file_state, picker);
  VS::Core::SetLogObserver(previous);
  CHECK(result == 0);
  CHECK(static_cast<unsigned char>(state) == 255);
  CHECK(diagnosed);
}

namespace {
namespace fw = VS::Menu::Framework;

// Restores the framework variables and the container storage the container
// save's hand-off writes, and ends any screen a failed check leaves open.
class SavedContainerSave {
 public:
  SavedContainerSave() = default;
  ~SavedContainerSave() {
    fw::DestroyLiveMenuScreens();
    fw::SessionContainer().storage = storage_;
    fw::SessionState().submenu_states = states_;
    VS::Game::Save::ReleaseContainer();
  }
  SavedContainerSave(const SavedContainerSave&) = delete;
  SavedContainerSave& operator=(const SavedContainerSave&) = delete;
  SavedContainerSave(SavedContainerSave&&) = delete;
  SavedContainerSave& operator=(SavedContainerSave&&) = delete;

 private:
  decltype(fw::State::submenu_states) states_ =
      fw::SessionState().submenu_states;
  menu_session_tests::SavedMenuControl control_;
  VS::Menu::container::InventoryStorage* storage_ =
      fw::SessionContainer().storage;
};

// Stages an empty container file through the picker and puts one misc item
// in it.
void StageContainer() {
  BeginPicker(VS::Game::Save::SelectContainer, 1);
  ChooseYes(VS::Game::Save::SelectContainer);
  Buttons(0);
  REQUIRE(VS::Game::Save::SelectContainer(0) == 1);
  auto& bank = VS::Game::Save::ContainerInventory();
  REQUIRE(bank.Add(VS::Items::MiscItem{.definition = BankDefinition(bank, 323),
                                       .count = 2}));
}

// The container screen's storage holds the inventory and the staged container.
void CheckStoredForContainerScreen(
    const VS::Menu::container::InventoryStorage& storage) {
  const auto item =
      storage.stored_container.HandleAt(VS::Items::InventoryTable::kMisc, 0);
  REQUIRE(item);
  if (!item) return;
  CHECK(storage.stored_container.Misc(*item)->definition ==
        BankDefinition(storage.stored_container, 323));
  CHECK(storage.stored_container.Misc(*item)->count == 2);
  CHECK_FALSE(storage.saved_inventory);
  CHECK(storage.gadget_bag.items.State() == VS::Items::LiveInventory().State());
}
}  // namespace

TEST_CASE("Empty container catalog failure preserves staging and permits retry",
          "[save-menu]") {
  MenuFixture fixture;
  StageContainer();
  const auto before = Save::ContainerInventory().State();
  const auto empty = VS::Input::LiveSettings().container_empty;
  {
    VS::test_support::ScratchDataRoot missing(
        "test-native-menu-catalog-refusal");
    missing.Write(VS::Content::DataStore::ManifestName,
                  "lba\tsize\tform\tpath\n");
    missing.Open();
    BeginPicker(Save::SelectContainer, 1);
    ChooseYes(Save::SelectContainer);
    Buttons(0);
    CHECK(Save::SelectContainer(0) == 0);
    CHECK(VS::Menu::LiveFileMenuStatusId() == "text.save.load-failed");
    CHECK(Save::ContainerInventory().State() == before);
    CHECK(VS::Input::LiveSettings().container_empty == empty);
  }
  Press(VS::Input::Circle, Save::SelectContainer);
  Buttons(0);
  Tick(Save::SelectContainer);
  ChooseYes(Save::SelectContainer);
  Buttons(0);
  CHECK(Save::SelectContainer(0) == 1);
  CHECK(Save::ContainerInventory().State().misc.empty());
}

// The framework runs the container save on its State: the hand-off to the
// container screen sets the current and return menus in the State, which the
// framework entry stores last, after copying the inventory and the staged
// container into the screen's storage.
TEST_CASE("Container save hands off to the container screen through the State",
          "[save-menu][menu-screen]") {
  // vs_menu7_containerSave's staging step, the step that waits for the
  // container screen, the data menu's index and the container screen's menu.
  constexpr std::uint8_t kStageItems = 7;
  constexpr std::uint8_t kWaitForScreen = 8;
  constexpr int kDataMenu = 7;
  constexpr int kContainerMenu = 14;
  const MenuFixture fixture;
  StageContainer();
  const SavedContainerSave saved;
  const auto storage = std::make_unique<VS::Menu::container::InventoryStorage>(
      VS::Items::LiveInventory(), VS::Game::Save::ContainerInventory());
  fw::SessionContainer().storage = storage.get();
  fw::SessionState().control.current_menu = kDataMenu;
  fw::SessionState().control.return_state = 0;
  fw::SessionState().submenu_states[kDataMenu] = static_cast<char>(kStageItems);
  // No asset load runs here, so the release before the hand-off reports it.
  bool release_reported = false;
  const auto previous = VS::Core::SetLogObserver(
      [&release_reported](const VS::Core::LogRecord& record) {
        release_reported |=
            record.channel == "save.assets" &&
            record.message.find("release with nothing loaded") !=
                std::string_view::npos;
      });

  const int result = fw::RunLiveSubmenu(
      static_cast<int>(fw::Submenu::kContainerSave), kDataMenu);
  VS::Core::SetLogObserver(previous);

  CHECK(result == 0);
  CHECK(fw::SessionState().submenu_states[kDataMenu] ==
        static_cast<char>(kWaitForScreen));
  CHECK(fw::SessionState().control.current_menu == kContainerMenu);
  CHECK(fw::SessionState().control.return_state == kDataMenu);
  CheckStoredForContainerScreen(*storage);
  CHECK(release_reported);
}

// Title, ending and session flows (#62): the owned session runs the title,
// gameplay and ending modes through RunSession, the staff roll's core with the
// live clear commit, the title's clear-save branch on the live save picker and
// the title's new-game resets on its live host. Only the display, music and
// controller ports are fakes.
namespace {
namespace Credits = VS::Ending::Credits;
using VS::Boot::ClearSaveOffer;
using VS::Boot::Mode;
using VS::Title::MenuItemId;

// Two waits of 510 frames: the roll runs 1023 frames unless it is skipped.
constexpr std::uint32_t kCreditsWaitFrames = 510;
constexpr int kCreditsFrames = 1023;
constexpr int kNever = 0;
// A skip on the frame the first run's roll ended on.
constexpr int kSkipOnLastFrame = -1;
// Not a difficulty flag, so ResolveClear refuses the clear.
constexpr std::uint8_t kInvalidDifficulty = 2;
// More than any picker needs to finish an answered prompt.
constexpr int kPickerTicks = 8;

template <class T>
bool SameBytes(const T& before, const T& after) {
  return std::memcmp(&before, &after, sizeof(T)) == 0;
}

// The audio consumer PrepareResume checks, as RuntimeSnapshotTests sets it.
struct FlowAudioFixture {
  VS::Audio::DriverFlags latches = VS::Audio::Driver::controlLatches;
  VS::Audio::MusicConfig* active = VS::Audio::Seq::activeMusicConfig;
  VS::Audio::MusicConfig* secondary = VS::Audio::Seq::secondaryMusicConfig;
  VS::Audio::CommandHandler stereo = VS::Audio::Mixer::kCommandHandlers[0x80];
  VS::Audio::CommandHandler mono = VS::Audio::Mixer::kCommandHandlers[0x81];
  unsigned voices = VS::Audio::Mixer::voiceScheduler.active_voices;
  VS::Audio::MusicConfig silent{};

  FlowAudioFixture() {
    VS::Audio::Seq::activeMusicConfig = &silent;
    VS::Audio::Seq::secondaryMusicConfig = nullptr;
    VS::Audio::Mixer::voiceScheduler.active_voices = 0;
    VS::Audio::Mixer::kCommandHandlers[0x80] =
        VS::Audio::Mixer::LiveEnableStereoOutput;
    VS::Audio::Mixer::kCommandHandlers[0x81] =
        VS::Audio::Mixer::LiveEnableMonoOutput;
    VS::Audio::LiveSetMonoOutput(0);
  }

  ~FlowAudioFixture() {
    VS::Audio::Driver::controlLatches = latches;
    VS::Audio::Seq::activeMusicConfig = active;
    VS::Audio::Seq::secondaryMusicConfig = secondary;
    VS::Audio::Mixer::kCommandHandlers[0x80] = stereo;
    VS::Audio::Mixer::kCommandHandlers[0x81] = mono;
    VS::Audio::Mixer::voiceScheduler.active_voices = voices;
  }
};

// The records the title's resets and a resume write beyond the clear inputs.
// A staged resume is cancelled first, while the audio consumer still exists.
struct FlowStateGuard {
  VS::State::ArtsStatus arts = VS::State::artsStatus;
  decltype(VS::State::unlockedActionIds) action_unlocks =
      VS::State::unlockedActionIds;
  std::int32_t entry_mode = VS::Boot::LiveSessionState().game_entry_mode;
  char not_saved = VS::Menu::Files::dataNotSaved;

  ~FlowStateGuard() {
    Save::CancelResume();
    Save::ResetFileMenuSession();
    VS::State::artsStatus = arts;
    VS::State::unlockedActionIds = std::move(action_unlocks);
    VS::Boot::LiveSessionState().game_entry_mode = entry_mode;
    VS::Menu::Files::dataNotSaved = not_saved;
  }
};

// The staff roll's ports: blank images, a 1023-frame timeline and Start on
// one frame. Its clear commit is the live one.
class FlowCreditsHost final
    : public VS::test_support::EndingDisplayRecorder<Credits::StaffRollHost> {
 public:
  // The roll frame (from 1) Start is pressed on, or kNever.
  int skip_frame = kNever;
  // The roll frame a soft reset leaves the ending on, or kNever.
  int reset_frame = kNever;
  std::function<void()> soft_reset;
  int commits = 0;
  int results_shown = 0;
  std::optional<VS::Ending::ClearResults> committed;

  void BeginRippleProjection(int /*depth*/) override {}
  [[nodiscard]] std::array<VS::Ending::ScreenPoint, VS::Ending::kQuadCorners>
  ProjectQuad(const std::array<Credits::ModelVertex, VS::Ending::kQuadCorners>&
                  vertices) override {
    std::array<VS::Ending::ScreenPoint, VS::Ending::kQuadCorners> corners{};
    std::ranges::transform(vertices, corners.begin(),
                           [](const Credits::ModelVertex& vertex) {
                             return VS::Ending::ScreenPoint{vertex.x, vertex.y};
                           });
    return corners;
  }
  void StartEndingMusic(const VS::Audio::XaStreamRequest& /*music*/) override {
    roll_start_ = controller_updates;
  }
  void StopMusic() override {}
  void LoadStaffRollImages() override {
    images_ = VS::test_support::BlankStaffRollImages();
  }
  [[nodiscard]] const VS::Content::NativeImage* StaffRollImage(
      std::string_view id) const override {
    const auto found = images_.find(id);
    return found != images_.end() ? &found->second : nullptr;
  }
  void ReleaseStaffRollImages() override { images_.clear(); }
  [[nodiscard]] const VS::Content::CreditsTimeline* Timeline() override {
    return &timeline_;
  }
  // No glyphs: the timeline draws no text.
  [[nodiscard]] const VS::Content::CreditsFont* Font() override {
    return &font_;
  }
  [[nodiscard]] bool UpdateClearProgress() override {
    ++commits;
    committed = VS::Ending::LiveCommitClearProgress();
    return committed.has_value();
  }
  void ShowClearResults() override { ++results_shown; }
  void UpdateControllers() override {
    EndingDisplayRecorder::UpdateControllers();
    if (reset_frame != kNever && RollFrame() == reset_frame) {
      soft_reset();
    }
  }
  [[nodiscard]] std::uint32_t ButtonsPressed() const override {
    return skip_frame != kNever && RollFrame() == skip_frame
               ? Credits::kStartButton
               : 0U;
  }

 private:
  [[nodiscard]] int RollFrame() const {
    return controller_updates - roll_start_;
  }

  VS::test_support::StaffRollImageMap images_;
  VS::Content::CreditsTimeline timeline_{
      .events = {{.kind = VS::Content::CreditsEventKind::kWait,
                  .frames = kCreditsWaitFrames},
                 {.kind = VS::Content::CreditsEventKind::kWait,
                  .frames = kCreditsWaitFrames},
                 {.kind = VS::Content::CreditsEventKind::kEnd}}};
  VS::Content::CreditsFont font_;
  int roll_start_ = 0;
};

enum class Consent : std::uint8_t { kAccept, kDecline };
enum class Exit : std::uint8_t { kEnding, kSoftReset };

// What the player does at one title visit.
struct TitlePlan {
  Consent consent = Consent::kAccept;
  // The clear save's write fails (its slot's lock is taken).
  bool fail_write = false;
  MenuItemId entry = MenuItemId::kNewGame;
};

// What one game, from the title to the next title, does.
struct GamePlan {
  Exit exit = Exit::kEnding;
  bool refuse_clear = false;
  int skip_frame = kNever;
  int reset_frame = kNever;
};

// The game records a Continue left staged.
struct LoadedState {
  VS::State::StateFlags flags{};
  VS::State::ScoreData score{};
  VS::State::ActionUnlocks learned;
  VS::Field::MpdDoorRecord entry{};
  VS::State::PlayTime time{};
  int hp = 0;
  int ashley_pending = 0;
  int first_misc = 0;
  int cumulative_saves = 0;

  static int FirstMisc() {
    const auto& inventory = VS::Items::LiveInventoryOwner();
    if (!inventory || inventory->State().misc.empty()) return 0;
    const auto ref = inventory->Items().Find(
        inventory->State().misc.front().item.definition);
    const auto* definition = ref ? inventory->Items().Get(*ref) : nullptr;
    if (definition == nullptr) {
      throw std::runtime_error("missing loaded item definition");
    }
    if (!definition->legacy_id) {
      throw std::runtime_error("original loaded item has no import number");
    }
    return static_cast<int>(*definition->legacy_id);
  }

  static LoadedState Capture() {
    return {.flags = VS::State::stateFlags,
            .score = VS::State::scoreData,
            .learned = VS::State::unlockedActionIds,
            .entry = VS::State::savedEntryDoor,
            .time = VS::State::playTime,
            .hp = VS::State::ashleySnapshot.stats.current_hp,
            .ashley_pending = VS::State::ashleySnapshot.stats.is_pending,
            .first_misc = FirstMisc(),
            .cumulative_saves = static_cast<int>(
                VS::Input::LiveSettings().cumulative_save_count)};
  }
};

struct TitleRecord {
  std::optional<ClearSaveOffer> offered;
  // The native session resets before this title visit.
  int native_resets = 0;
  std::string save_status;
  int save_result = 0;
  int cumulative_after_save = 0;
  std::vector<std::string> entries_after_save;
  std::optional<Save::Document> saved;
  bool clear_staged = true;
  int selection = -1;
  Save::FileStatus continue_status = Save::FileStatus::kEmpty;
  std::string load_status;
  int load_result = 0;
  bool resume_pending = false;
  std::optional<LoadedState> loaded;
};

struct EndingRecord {
  int commits = 0;
  int results_shown = 0;
  int elapsed_frames = 0;
  bool skipped = false;
  std::optional<VS::Ending::ClearResults> results;
  VS::State::StateFlags flags{};
  VS::State::ScoreData score{};
  VS::State::ActionUnlocks learned;
};

// The slot files in the save root, without the content directory.
std::vector<std::string> SaveEntries(const fs::path& root) {
  std::vector<std::string> names;
  for (const auto& entry : fs::directory_iterator(root)) {
    auto name = entry.path().filename().string();
    if (name != "content") {
      names.push_back(std::move(name));
    }
  }
  std::ranges::sort(names);
  return names;
}

// Presses Cross until the picker leaves; its last result.
int LeavePicker(int (*update)(int)) {
  int result = 0;
  for (int tick = 0; tick < kPickerTicks && result == 0; ++tick) {
    Buttons(VS::Input::Cross);
    result = update(0);
  }
  Buttons(0);
  return result;
}

// Runs the picker without input until it finishes; its result.
int SettlePicker(int (*update)(int)) {
  int result = 0;
  for (int tick = 0; tick < kPickerTicks && result == 0; ++tick) {
    Buttons(0);
    result = update(0);
  }
  return result;
}

std::optional<Save::Document> LoadSlot(const fs::path& root) {
  auto files = Save::Files::Open(root);
  if (!files) {
    return std::nullopt;
  }
  auto loaded = files->Load(0);
  if (!loaded) {
    return std::nullopt;
  }
  return loaded->document;
}

class FlowSession;

class FlowModule final : public VS::Boot::ModeModule {
 public:
  explicit FlowModule(FlowSession& session) : session_(session) {}
  [[nodiscard]] std::optional<Mode> Run() override;

 private:
  FlowSession& session_;
};

// The session's modes and hosts. Each title visit and game follows the next
// plan; the game after the last plan ends the session.
class FlowSession final : public VS::Boot::SessionHost,
                          public VS::Boot::ModeModules,
                          public VS::Boot::TitleSessionHost,
                          public VS::Boot::TransitionHost {
 public:
  explicit FlowSession(fs::path root) : root_(std::move(root)) {}

  VS::Boot::SessionState state;
  std::vector<TitlePlan> titles;
  std::vector<GamePlan> games;
  std::vector<TitleRecord> title_records;
  std::vector<EndingRecord> endings;
  // The session's offer when each game began.
  std::vector<std::optional<ClearSaveOffer>> offers_in_game;
  std::vector<int> entry_modes;
  int native_resets = 0;
  int staff_rolls = 0;
  // The staff roll's state, kept across the session's endings.
  Credits::State credits;

  bool Run() { return VS::Boot::RunSession(state, *this, *this, Mode::kTitle); }

  std::optional<Mode> RunMode(Mode mode) {
    switch (mode) {
      case Mode::kTitle:
        return VS::Boot::RunTitleMode(state, *this);
      case Mode::kGameplay:
        return RunGame();
      case Mode::kEnding:
        VS::Boot::RunEndingMode(state, *this);
        return std::nullopt;
      case Mode::kBoot:
        return Mode::kTitle;
    }
    return std::nullopt;
  }

  // SessionHost.
  void InvalidateSceneUi() override {}
  void ResetGameplayInspection() override {}
  void ResetNativeSession() override {
    ++native_resets;
    VS::Boot::ResetLiveSessionState();
  }
  void AbandonInterruptedWork() override {}
  void EnterMode(Mode /*mode*/) override {}
  [[noreturn]] void Refuse(VS::Boot::SessionRefusal /*refusal*/) override {
    throw std::logic_error("the flow session refused a transition");
  }

  // ModeModules.
  VS::Boot::ModeModule& For(Mode /*mode*/) override { return module_; }

  // TitleSessionHost: Title::Run's clear-save branch on the live save picker
  // and its new-game resets on the live title host.
  void InitializeTitleSession() override {}
  int RunTitle(std::optional<ClearSaveOffer> clear_save) override {
    const TitlePlan plan = title_records.size() < titles.size()
                               ? titles[title_records.size()]
                               : TitlePlan{};
    TitleRecord record;
    record.offered = clear_save;
    record.native_resets = native_resets;
    if (clear_save) {
      Save::StageClearGame(*clear_save);
      OfferClearSave(plan, record);
    }
    ResetForNewGame();
    record.clear_staged = ClearSaveStaged();
    record.selection = Save::InitialTitleSelection();
    if (plan.entry == MenuItemId::kContinue) {
      Continue(record);
    }
    record.resume_pending = Save::ResumePending();
    title_records.push_back(std::move(record));
    return static_cast<int>(plan.entry);
  }
  void SetGameEntryMode(int mode) override {
    VS::Boot::LiveSessionState().game_entry_mode = mode;
    entry_modes.push_back(mode);
  }
  void ShowLoadingScreen() override {}
  void LoadBattleOverlays() override {}

  // TransitionHost.
  void HideDisplay() override {}
  void StopControllerMotors() override {}
  void RefreshControllers() override {}
  void ShutdownAudio() override {}
  void WaitTicks(int /*count*/) override {}
  void StopAllMusic() override {}
  void StopSceneSoundEffects() override {}
  void InvalidateSavedMusicId() override {}
  void ClearMusicBankIds() override {}
  void SetGameplayActive(bool active) override {
    VS::Boot::LiveSessionState().gameplay_active = active;
  }
  void CaptureAshleySnapshot() override {}
  // SessionLive's RunStaffRoll over the staff roll's core.
  std::optional<ClearSaveOffer> RunStaffRoll() override {
    ++staff_rolls;
    FlowCreditsHost host;
    host.skip_frame = skip_frame_;
    host.reset_frame = reset_frame_;
    host.soft_reset = [this] { VS::Boot::ResetToTitle(*this); };
    const bool shown = Credits::RunStaffRoll(credits, host);
    endings.push_back({.commits = host.commits,
                       .results_shown = host.results_shown,
                       .elapsed_frames = credits.elapsed_frames,
                       .skipped = credits.was_skip_requested,
                       .results = host.committed,
                       .flags = VS::State::stateFlags,
                       .score = VS::State::scoreData,
                       .learned = VS::State::unlockedActionIds});
    if (!shown || !host.committed) {
      return std::nullopt;
    }
    const auto offer = Save::PrepareClearSaveOffer(host.committed->clear_count);
    if (!offer) throw std::runtime_error(offer.error());
    return *offer;
  }
  void JumpToTitle() override { VS::Boot::JumpToTitle(state, *this); }
  void JumpToGameLoop() override { VS::Boot::JumpToGameLoop(state, *this); }
  void JumpToEnding() override { VS::Boot::JumpToEnding(state, *this); }

 private:
  // RunLoadedGame, then the game reaches the ending or soft resets.
  std::optional<Mode> RunGame() {
    if (game_index_ >= games.size()) {
      return std::nullopt;
    }
    const GamePlan plan = games[game_index_++];
    offers_in_game.push_back(state.clear_save);
    SetGameplayActive(true);
    ClearInputsFixture::SetInputs();
    if (plan.refuse_clear) {
      VS::State::stateFlags.difficulty = kInvalidDifficulty;
    }
    skip_frame_ = plan.skip_frame == kSkipOnLastFrame
                      ? endings.front().elapsed_frames
                      : plan.skip_frame;
    reset_frame_ = plan.reset_frame;
    if (plan.exit == Exit::kEnding) {
      VS::Boot::RunEndingAndReturnToTitle(*this);
    } else {
      VS::Boot::ResetToTitle(*this);
    }
    return std::nullopt;
  }

  void OfferClearSave(const TitlePlan& plan, TitleRecord& record) {
    BeginPicker(VS::Menu::UpdateLiveSaveMenu, 1);
    const fs::path lock = root_ / "slot00.vssave.lock";
    if (plan.consent == Consent::kDecline) {
      // The confirmation starts on No.
      Press(VS::Input::Circle, VS::Menu::UpdateLiveSaveMenu);
      Press(VS::Input::Circle, VS::Menu::UpdateLiveSaveMenu);
    } else {
      if (plan.fail_write) {
        REQUIRE(fs::create_directory(lock));
      }
      ChooseYes(VS::Menu::UpdateLiveSaveMenu);
      Press(0, VS::Menu::UpdateLiveSaveMenu);
    }
    record.save_status = VS::Menu::LiveFileMenuStatusId();
    record.cumulative_after_save =
        static_cast<int>(VS::Input::LiveSettings().cumulative_save_count);
    record.entries_after_save = SaveEntries(root_);
    record.save_result = LeavePicker(VS::Menu::UpdateLiveSaveMenu);
    if (plan.fail_write) {
      REQUIRE(fs::remove(lock));
    }
    if (record.save_status == "text.save.complete") {
      record.saved = LoadSlot(root_);
    }
  }

  static void ResetForNewGame() {
    VS::Title::Host& title = VS::Title::LiveTitleHost();
    title.ResetSession();
    title.ClearStateFlags();
    title.RestoreInitialLearnedActions();
    title.ClearProgressRecords();
    title.ClearSavedEntryDoor();
    title.RestoreNewGameInventory();
    title.ClearInventoryIndices();
  }

  // Whether the save picker would still offer a staged clear save.
  static bool ClearSaveStaged() {
    REQUIRE(VS::Menu::UpdateLiveSaveMenu(1) == 0);
    const bool staged =
        VS::Menu::LiveFileMenuStatusId() != "text.save.no-clear-save";
    Buttons(VS::Input::Circle);
    const int left = VS::Menu::UpdateLiveSaveMenu(0);
    Buttons(0);
    if (!staged) {
      CHECK(left == -1);
    }
    Save::ResetFileMenuSession();
    return staged;
  }

  static void Continue(TitleRecord& record) {
    BeginPicker(VS::Menu::UpdateLiveLoadMenu, 2);
    record.continue_status = Screen().files.front().status;
    if (record.continue_status == Save::FileStatus::kValid) {
      ChooseYes(VS::Menu::UpdateLiveLoadMenu);
      record.load_result = SettlePicker(VS::Menu::UpdateLiveLoadMenu);
      record.load_status = VS::Menu::LiveFileMenuStatusId();
    } else {
      Press(VS::Input::Circle, VS::Menu::UpdateLiveLoadMenu);
      record.load_status = VS::Menu::LiveFileMenuStatusId();
      record.load_result = LeavePicker(VS::Menu::UpdateLiveLoadMenu);
    }
    if (Save::ResumePending()) {
      record.loaded = LoadedState::Capture();
    }
  }

  fs::path root_;
  FlowModule module_{*this};
  std::size_t game_index_ = 0;
  int skip_frame_ = kNever;
  int reset_frame_ = kNever;
};

std::optional<Mode> FlowModule::Run() {
  return session_.RunMode(session_.state.mode);
}

// The fixtures a flow needs, torn down in reverse: the resume is cancelled
// before the audio consumer and the clear inputs are restored.
struct FlowFixture {
  MenuFixture menu;
  MenuContentFixture content{menu};
  ClearInputsFixture inputs{false};
  FlowAudioFixture audio;
  FlowStateGuard guard;
  FlowSession session{menu.root};
  std::vector<std::string> ending_log;
  VS::Core::LogObserver previous_observer =
      VS::Core::SetLogObserver([this](const VS::Core::LogRecord& record) {
        if (record.channel == "ending") {
          ending_log.emplace_back(record.message);
        }
      });

  ~FlowFixture() { VS::Core::SetLogObserver(previous_observer); }

  [[nodiscard]] bool Logged(std::string_view text) const {
    return std::ranges::any_of(ending_log, [text](const std::string& line) {
      return line.find(text) != std::string::npos;
    });
  }
};

void CheckCommittedOnce(const EndingRecord& ending) {
  CHECK(ending.commits == 1);
  CHECK(ending.results_shown == 1);
  REQUIRE(ending.results.has_value());
  CHECK(Engaged(ending.results).clear_count == 1);
  CHECK(ending.flags.clear_count == 1);
  // The best time keeps the clear count it was set at, before this clear.
  CHECK(ending.score.clear_count == 0);
  CHECK(ending.score.completion_time_minutes == 60);
}

// The resumed records are the ones the ending committed: its flags (the
// title's puzzle mode aside), score and learned actions.
void CheckResumedRecords(const LoadedState& loaded,
                         const EndingRecord& ending) {
  VS::State::StateFlags flags = loaded.flags;
  flags.puzzle_mode = ending.flags.puzzle_mode;
  CHECK(SameBytes(flags, ending.flags));
  CHECK(loaded.flags.clear_count == 1);
  CHECK(loaded.score.titles == ending.score.titles);
  CHECK(loaded.score.clear_count == ending.score.clear_count);
  CHECK(loaded.score.completion_time_minutes ==
        ending.score.completion_time_minutes);
  CHECK(loaded.score.map_completion == ending.score.map_completion);
  CHECK(loaded.score.opened_chest_count == ending.score.opened_chest_count);
  CHECK(loaded.learned == ending.learned);
}

// The resumed game starts a new game plus in the start room.
void CheckResumedStart(const LoadedState& loaded) {
  CHECK(loaded.entry.destination_zone_id == 1);
  CHECK(loaded.entry.destination_room_id == 0);
  CHECK(loaded.entry.entry_tile_x == 4);
  CHECK(loaded.entry.entry_tile_z == 2);
  CHECK(loaded.time.hours == 0);
  CHECK(loaded.time.minutes == 0);
  CHECK(loaded.ashley_pending == 1);
  CHECK(loaded.hp == 250);
  // New game plus starts without the reset misc items.
  CHECK(loaded.first_misc == 0);
  CHECK(loaded.cumulative_saves == 20);
}

// Each title visit follows one native session reset, and the session's end
// resets once more.
void CheckSessionResets(const FlowSession& session) {
  for (std::size_t visit = 0; visit < session.title_records.size(); ++visit) {
    INFO("title visit " << visit);
    CHECK(session.title_records[visit].native_resets ==
          static_cast<int>(visit));
  }
  CHECK(session.native_resets ==
        static_cast<int>(session.title_records.size()));
}

void CheckTitleClean(const TitleRecord& title) {
  CHECK_FALSE(title.clear_staged);
  CHECK(VS::State::stateFlags.clear_count == 0);
}

void CheckClearOffer(const std::optional<ClearSaveOffer>& offer, int count) {
  if (!offer) FAIL("the committed clear was not offered");
  CHECK(offer->clear_count == count);
  CHECK_FALSE(offer->gameplay_active);
  CHECK(offer->inputs != nullptr);
}

// A first run's ending accepted at the next title, then Continue.
void RunAcceptedClear(FlowSession& session) {
  session.titles = {{}, {.entry = MenuItemId::kContinue}};
  session.games = {{}};
  REQUIRE(session.Run());
  REQUIRE(session.endings.size() == 1);
  REQUIRE(session.title_records.size() == 2);
}

// Stores a previous save, declines the clear save over it and continues;
// returns the previous save's bytes.
std::string RunDeclinedOverSave(FlowFixture& fixture) {
  fixture.content.Store(MenuContentFixture::Document());
  std::string original = FileBytes(fixture.menu.root / "slot00.vssave");
  FlowSession& session = fixture.session;
  session.titles = {
      {}, {.consent = Consent::kDecline, .entry = MenuItemId::kContinue}};
  session.games = {{}};
  REQUIRE(session.Run());
  REQUIRE(session.title_records.size() == 2);
  return original;
}

void CheckDeclinedEnd(const FlowSession& session) {
  CheckTitleClean(session.title_records.back());
  CHECK(session.endings.size() == 1);
  CHECK_FALSE(session.state.clear_save);
}

// Three endings: a full roll, a skip on its first frame and one on its last.
void RunCreditSkips(FlowSession& session) {
  const TitlePlan decline{.consent = Consent::kDecline};
  session.titles = {{}, decline, decline, decline};
  session.games = {{}, {.skip_frame = 1}, {.skip_frame = kSkipOnLastFrame}};
  REQUIRE(session.Run());
  REQUIRE(session.endings.size() == 3);
  REQUIRE(session.title_records.size() == 4);
}

void RunRefusedClear(FlowSession& session) {
  session.titles = {{}, {}};
  session.games = {{.refuse_clear = true}};
  REQUIRE(session.Run());
  REQUIRE(session.endings.size() == 1);
  REQUIRE(session.title_records.size() == 2);
}

// Three endings: a skipped one declined, then two full ones accepted.
void RunRepeatedCycles(FlowSession& session) {
  session.titles = {{}, {.consent = Consent::kDecline}, {}, {}};
  session.games = {{.skip_frame = 1}, {}, {}};
  REQUIRE(session.Run());
  REQUIRE(session.endings.size() == 3);
  REQUIRE(session.title_records.size() == 4);
}

// Stores a previous save, fails the clear-save write over it and continues;
// returns the previous save's bytes.
std::string RunFailedOverSave(FlowFixture& fixture) {
  fixture.content.Store(MenuContentFixture::Document());
  std::string original = FileBytes(fixture.menu.root / "slot00.vssave");
  FlowSession& session = fixture.session;
  session.games = {{}};
  session.titles = {{}, {.fail_write = true, .entry = MenuItemId::kContinue}};
  REQUIRE(session.Run());
  REQUIRE(session.title_records.size() == 2);
  return original;
}

void RunFailedNoSave(FlowSession& session) {
  session.games = {{}};
  session.titles = {{}, {.fail_write = true, .entry = MenuItemId::kContinue}};
  REQUIRE(session.Run());
  REQUIRE(session.title_records.size() == 2);
}

void CheckFailedWriteEnd(const FlowSession& session) {
  CheckTitleClean(session.title_records[1]);
  CheckClearOffer(session.title_records[1].offered, 1);
}

// A soft reset during the first staff roll, then a full ending declined.
void RunResetDuringRoll(FlowSession& session) {
  constexpr int kResetFrame = 10;
  const TitlePlan decline{.consent = Consent::kDecline};
  session.titles = {{}, {}, decline};
  session.games = {{.reset_frame = kResetFrame}, {}};
  REQUIRE(session.Run());
}

// The title after a game left before its ending offers nothing.
void CheckLeftTitle(const FlowSession& session) {
  REQUIRE(session.title_records.size() >= 2);
  const TitleRecord& title = session.title_records[1];
  CHECK_FALSE(title.offered);
  CHECK(title.save_status.empty());
  CheckTitleClean(title);
  CHECK_FALSE(title.resume_pending);
  CHECK(title.selection == 0);
}

void CheckLeftSession(const FlowFixture& fixture) {
  const FlowSession& session = fixture.session;
  CHECK_FALSE(session.offers_in_game[0]);
  CHECK_FALSE(session.state.clear_save);
  // The soft reset resets the session, then so does the jump to the title.
  CHECK(session.title_records[1].native_resets == 2);
  CHECK(SaveEntries(fixture.menu.root).empty());
}
}  // namespace

TEST_CASE("Accepted clear save continues with the committed clear",
          "[title-ending-flows][save-clear][session]") {
  FlowFixture fixture;
  FlowSession& session = fixture.session;
  RunAcceptedClear(session);
  const TitleRecord& title = session.title_records[1];
  CHECK(title.selection == 1);
  CHECK(title.load_result == 1);
  CHECK(title.resume_pending);
  REQUIRE(title.loaded.has_value());
  CheckResumedRecords(Engaged(title.loaded), session.endings[0]);
  CheckResumedStart(Engaged(title.loaded));
  CHECK(session.entry_modes == std::vector<int>{0, 1});
  CHECK(VS::Boot::LiveSessionState().game_entry_mode == 1);
  CHECK_FALSE(session.state.clear_save);
}

TEST_CASE("Accepted clear save writes the committed clear once",
          "[title-ending-flows][save-clear][session]") {
  FlowFixture fixture;
  FlowSession& session = fixture.session;
  RunAcceptedClear(session);
  const TitleRecord& title = session.title_records[1];
  CheckCommittedOnce(session.endings[0]);
  CHECK_FALSE(session.title_records[0].offered);
  CheckClearOffer(title.offered, 1);
  CHECK(title.save_status == "text.save.complete");
  CHECK(title.save_result == 1);
  REQUIRE(title.saved.has_value());
  CHECK(Engaged(title.saved).new_game_entry.has_value());
  CheckClearSaveProgress(Engaged(title.saved));
  CHECK_FALSE(title.clear_staged);
  CheckSessionResets(session);
}

TEST_CASE("Declined clear save writes nothing and Continue keeps the old save",
          "[title-ending-flows][save-clear][session]") {
  FlowFixture fixture;
  const std::string original = RunDeclinedOverSave(fixture);
  const FlowSession& session = fixture.session;
  const TitleRecord& title = session.title_records[1];
  CheckClearOffer(title.offered, 1);
  CHECK(title.save_result == -1);
  CHECK(title.cumulative_after_save == 19);
  CHECK(title.entries_after_save == std::vector<std::string>{"slot00.vssave"});
  CHECK(FileBytes(fixture.menu.root / "slot00.vssave") == original);
  CheckDeclinedEnd(session);
}

TEST_CASE("Declined clear save over a previous save continues from that save",
          "[title-ending-flows][save-clear][session]") {
  FlowFixture fixture;
  RunDeclinedOverSave(fixture);
  const FlowSession& session = fixture.session;
  const TitleRecord& title = session.title_records[1];
  CHECK(title.selection == 1);
  CHECK(title.continue_status == Save::FileStatus::kValid);
  CHECK(title.load_result == 1);
  REQUIRE(title.loaded.has_value());
  const LoadedState& loaded = Engaged(title.loaded);
  CHECK(loaded.flags.clear_count == 0);
  CHECK(loaded.score.clear_count == 0);
  CHECK(loaded.entry.destination_zone_id == 9);
  CheckDeclinedEnd(session);
}

TEST_CASE("Declined clear save with no save writes no file",
          "[title-ending-flows][save-clear][session]") {
  FlowFixture fixture;
  FlowSession& session = fixture.session;
  session.titles = {{}, {.consent = Consent::kDecline}};
  session.games = {{}};
  REQUIRE(session.Run());
  REQUIRE(session.title_records.size() == 2);
  const TitleRecord& title = session.title_records[1];
  CheckClearOffer(title.offered, 1);
  CHECK(title.save_result == -1);
  CHECK(title.entries_after_save.empty());
  CHECK(title.selection == 0);
  CHECK(SaveEntries(fixture.menu.root).empty());
  CheckDeclinedEnd(session);
}

TEST_CASE("Credits skip on the first or last frame commits the clear once",
          "[title-ending-flows][ending][session]") {
  FlowFixture fixture;
  FlowSession& session = fixture.session;
  RunCreditSkips(session);
  const auto& endings = session.endings;
  for (std::size_t run = 0; run < endings.size(); ++run) {
    INFO("run " << run);
    CheckCommittedOnce(endings[run]);
    CHECK(endings[run].results == endings[0].results);
    CHECK(SameBytes(endings[run].flags, endings[0].flags));
    CheckClearOffer(session.title_records[run + 1].offered, 1);
    CheckTitleClean(session.title_records[run + 1]);
  }
  CHECK(session.staff_rolls == 3);
  CheckSessionResets(session);
  CHECK(SaveEntries(fixture.menu.root).empty());
}

TEST_CASE("Credits skip fades the roll out early, except on its last frame",
          "[title-ending-flows][ending][session]") {
  FlowFixture fixture;
  RunCreditSkips(fixture.session);
  const auto& endings = fixture.session.endings;
  CHECK(endings[0].elapsed_frames == kCreditsFrames);
  CHECK_FALSE(endings[0].skipped);
  // The skip fades the roll out long before its script ends.
  CHECK(endings[1].skipped);
  CHECK(endings[1].elapsed_frames > 1);
  CHECK(endings[1].elapsed_frames < kCreditsFrames / 2);
  // Start on the script's last frame is still a skip, but ends no sooner.
  CHECK(endings[2].skipped);
  CHECK(endings[2].elapsed_frames == kCreditsFrames);
}

TEST_CASE("A refused clear writes nothing and returns to a clean title",
          "[title-ending-flows][ending][save-clear][session]") {
  FlowFixture fixture;
  FlowSession& session = fixture.session;
  RunRefusedClear(session);
  const TitleRecord& title = session.title_records[1];
  CHECK_FALSE(title.offered);
  CHECK(title.save_status.empty());
  CheckTitleClean(title);
  CHECK(title.selection == 0);
  CHECK(SaveEntries(fixture.menu.root).empty());
  CHECK_FALSE(session.state.clear_save);
  CheckSessionResets(session);
}

TEST_CASE("A refused clear shows no results and keeps the game's records",
          "[title-ending-flows][ending][save-clear][session]") {
  FlowFixture fixture;
  RunRefusedClear(fixture.session);
  const EndingRecord& ending = fixture.session.endings[0];
  CHECK(ending.commits == 1);
  CHECK(ending.results_shown == 0);
  CHECK_FALSE(ending.results);
  // The refused clear left the game's records as the game ended them.
  CHECK(ending.flags.clear_count == 0);
  CHECK(ending.flags.difficulty == kInvalidDifficulty);
  CHECK(ending.score.clear_count == 0);
  CHECK(fixture.Logged("Clear refused"));
}

TEST_CASE("Repeated title and ending cycles start each run over",
          "[title-ending-flows][ending][save-clear][session]") {
  FlowFixture fixture;
  FlowSession& session = fixture.session;
  RunRepeatedCycles(session);
  for (std::size_t run = 0; run < session.endings.size(); ++run) {
    INFO("run " << run);
    CheckCommittedOnce(session.endings[run]);
    CHECK(session.endings[run].results == session.endings[0].results);
    CHECK(SameBytes(session.endings[run].flags, session.endings[0].flags));
    CheckClearOffer(session.title_records[run + 1].offered, 1);
    CheckTitleClean(session.title_records[run + 1]);
    CHECK_FALSE(session.title_records[run + 1].resume_pending);
    CHECK_FALSE(session.offers_in_game[run]);
  }
  CheckSessionResets(session);
}

TEST_CASE("Repeated ending cycles do not carry a credits skip over",
          "[title-ending-flows][ending][save-clear][session]") {
  FlowFixture fixture;
  RunRepeatedCycles(fixture.session);
  const auto& endings = fixture.session.endings;
  // The first run's skip does not carry into the next roll.
  CHECK(endings[0].skipped);
  CHECK_FALSE(endings[1].skipped);
  CHECK(endings[1].elapsed_frames == kCreditsFrames);
  CHECK(endings[2].elapsed_frames == kCreditsFrames);
}

TEST_CASE("Repeated accepted clear saves differ only by one generation",
          "[title-ending-flows][ending][save-clear][session]") {
  FlowFixture fixture;
  RunRepeatedCycles(fixture.session);
  // The second accepted clear save is the first one, one generation on.
  const auto& first = fixture.session.title_records[2].saved;
  const auto& second = fixture.session.title_records[3].saved;
  REQUIRE(first.has_value());
  REQUIRE(second.has_value());
  CHECK(Engaged(first).generation == 1);
  CHECK(Engaged(second).generation == 2);
  Save::Document rewritten = Engaged(second);
  rewritten.generation = Engaged(first).generation;
  rewritten.saved_unix_ms = Engaged(first).saved_unix_ms;
  const auto same = Save::SameDocument(Engaged(first), rewritten);
  REQUIRE(same.has_value());
  CHECK(Engaged(same));
}

TEST_CASE("Repeated title resets after ending cycles are idempotent",
          "[title-ending-flows][ending][save-clear][session]") {
  FlowFixture fixture;
  RunRepeatedCycles(fixture.session);
  for (int repeat = 0; repeat < 2; ++repeat) {
    VS::Boot::ResetLiveSessionState();
    VS::Title::LiveTitleHost().ResetSession();
    CHECK_FALSE(Save::ResumePending());
    CHECK_FALSE(Save::FileMenuPresentation());
    REQUIRE(VS::Menu::UpdateLiveSaveMenu(1) == 0);
    CHECK(VS::Menu::LiveFileMenuStatusId() == "text.save.no-clear-save");
    Save::ResetFileMenuSession();
  }
}

TEST_CASE("A failed clear-save write leaves Continue on the previous save",
          "[title-ending-flows][save-clear][session]") {
  FlowFixture fixture;
  RunFailedOverSave(fixture);
  const FlowSession& session = fixture.session;
  const TitleRecord& title = session.title_records[1];
  CHECK(title.selection == 1);
  CHECK(title.continue_status == Save::FileStatus::kValid);
  CHECK(title.load_result == 1);
  REQUIRE(title.loaded.has_value());
  CHECK(Engaged(title.loaded).flags.clear_count == 0);
  CHECK(Engaged(title.loaded).entry.destination_zone_id == 9);
  CheckFailedWriteEnd(session);
}

TEST_CASE("A failed clear-save write keeps the previous save's bytes",
          "[title-ending-flows][save-clear][session]") {
  FlowFixture fixture;
  const std::string original = RunFailedOverSave(fixture);
  const FlowSession& session = fixture.session;
  const TitleRecord& title = session.title_records[1];
  CHECK(title.save_status == "text.save.save-failed");
  CHECK(title.save_result == -1);
  CHECK(title.cumulative_after_save == 19);
  CHECK(title.entries_after_save ==
        std::vector<std::string>{"slot00.vssave", "slot00.vssave.lock"});
  CHECK(FileBytes(fixture.menu.root / "slot00.vssave") == original);
  CheckFailedWriteEnd(session);
}

TEST_CASE("A failed clear-save write with no save writes no file",
          "[title-ending-flows][save-clear][session]") {
  FlowFixture fixture;
  FlowSession& session = fixture.session;
  RunFailedNoSave(session);
  const TitleRecord& title = session.title_records[1];
  CHECK(title.save_status == "text.save.save-failed");
  CHECK(title.entries_after_save ==
        std::vector<std::string>{"slot00.vssave.lock"});
  CHECK(SaveEntries(fixture.menu.root).empty());
  CheckFailedWriteEnd(session);
}

TEST_CASE("A failed clear-save write with no save leaves nothing to continue",
          "[title-ending-flows][save-clear][session]") {
  FlowFixture fixture;
  FlowSession& session = fixture.session;
  RunFailedNoSave(session);
  const TitleRecord& title = session.title_records[1];
  CHECK(title.selection == 0);
  CHECK(title.continue_status == Save::FileStatus::kEmpty);
  CHECK(title.load_status == "text.save.unusable");
  CHECK(title.load_result == -1);
  CHECK_FALSE(title.resume_pending);
  CheckFailedWriteEnd(session);
}

TEST_CASE("Leaving a game before the ending leaves no ending state",
          "[title-ending-flows][ending][session]") {
  FlowFixture fixture;
  FlowSession& session = fixture.session;
  session.titles = {{}, {}};
  session.games = {{.exit = Exit::kSoftReset}};
  REQUIRE(session.Run());
  CHECK(session.staff_rolls == 0);
  CHECK(session.endings.empty());
  CheckLeftTitle(session);
  CheckLeftSession(fixture);
}

TEST_CASE("A soft reset during the staff roll commits only the next ending",
          "[title-ending-flows][ending][session]") {
  FlowFixture fixture;
  FlowSession& session = fixture.session;
  RunResetDuringRoll(session);
  CHECK(session.staff_rolls == 2);
  // The interrupted roll committed nothing; the next one is complete.
  REQUIRE(session.endings.size() == 1);
  CheckCommittedOnce(session.endings[0]);
  CHECK(session.endings[0].elapsed_frames == kCreditsFrames);
  REQUIRE(session.title_records.size() == 3);
  CheckClearOffer(session.title_records[2].offered, 1);
  CHECK_FALSE(session.offers_in_game[1]);
}

TEST_CASE("A soft reset during the staff roll leaves the title clean",
          "[title-ending-flows][ending][session]") {
  FlowFixture fixture;
  RunResetDuringRoll(fixture.session);
  CheckLeftTitle(fixture.session);
  CheckLeftSession(fixture);
}
