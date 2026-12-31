#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Save/FileMenu.hpp"

namespace {
namespace file_menu = VS::Menu::Files;
using file_menu::FileMenuFault;
using file_menu::FileMenuInput;
using file_menu::FileMenuPhase;
using file_menu::FileMenuResult;
using file_menu::FileMenuSound;
using file_menu::SlotStatus;
using VS::Save::WriteConsent;

// Fields in order: accept, cancel, up, down.
constexpr FileMenuInput kAccept{true, false, false, false};
constexpr FileMenuInput kCancel{false, true, false, false};
constexpr FileMenuInput kUp{false, false, true, false};
constexpr FileMenuInput kDown{false, false, false, true};
constexpr FileMenuInput kUpAndDown{false, false, true, true};
constexpr FileMenuInput kNone{};

class FakeFileHost final : public file_menu::FileMenuHost {
 public:
  FakeFileHost() {
    for (std::size_t i = 0; i < slots.size(); ++i) {
      slots.at(i).slot = static_cast<int>(i);
    }
  }

  std::array<file_menu::FileSlot, file_menu::kFileSlotCount> slots{};
  std::array<std::optional<std::uint32_t>, file_menu::kFileSlotCount>
      generations{};
  std::vector<std::string> statuses;
  std::vector<FileMenuSound> sounds;
  std::vector<std::pair<std::string, std::string>> errors;
  std::optional<std::string> resume_error;
  std::optional<std::string> clear_error;
  bool cached = false;
  std::optional<file_menu::FileMenuError> read_error;
  std::optional<file_menu::FileMenuError> confirm_error;
  bool gameplay = true;
  bool save_point = true;
  std::optional<std::string> write_error;
  std::optional<std::string> resume_failure;
  std::optional<std::string> open_failure;
  std::vector<WriteConsent> writes;
  std::vector<int> windows;
  int begins = 0;
  int forgets = 0;
  int empty_opens = 0;
  int opens = 0;
  int resumes = 0;
  bool cards = false;
  std::vector<file_menu::CardCopy> copies;

  file_menu::FileSlot& Slot(int slot) {
    return slots.at(static_cast<std::size_t>(slot));
  }

  void BeginScreen(file_menu::FileMenuScreen) override { ++begins; }
  void ShowStatus(file_menu::FileMenuScreen, std::string_view text) override {
    statuses.emplace_back(text);
  }
  void PlaySound(FileMenuSound sound) override { sounds.push_back(sound); }
  void ReportError(std::string_view text, std::string_view detail) override {
    errors.emplace_back(text, detail);
  }
  std::optional<std::string> TakeResumeError() override {
    return std::exchange(resume_error, std::nullopt);
  }
  [[nodiscard]] std::expected<void, std::string> ClearSaveStaged()
      const override {
    if (clear_error) return std::unexpected(*clear_error);
    return {};
  }
  void ForgetPreviews() override { ++forgets; }
  std::optional<std::uint32_t> SaveGeneration(int slot) override {
    return generations.at(static_cast<std::size_t>(slot));
  }
  [[nodiscard]] bool WindowCached(int) const override { return cached; }
  std::expected<file_menu::FileWindow, file_menu::FileMenuError> ReadWindow(
      int first_slot) override {
    windows.push_back(first_slot);
    if (read_error) return std::unexpected(*read_error);
    return file_menu::FileWindow{Slot(first_slot), Slot(first_slot + 1),
                                 Slot(first_slot + 2)};
  }
  std::expected<file_menu::FileSlot, file_menu::FileMenuError> ConfirmSelection(
      const file_menu::FileMenu& menu) override {
    if (confirm_error) return std::unexpected(*confirm_error);
    return Slot(menu.first_slot + menu.row);
  }
  [[nodiscard]] bool GameplayActive() const override { return gameplay; }
  [[nodiscard]] bool SavePointEnabled() const override { return save_point; }
  std::expected<void, std::string> WriteSelection(
      const file_menu::FileMenu&, WriteConsent consent) override {
    writes.push_back(consent);
    if (write_error) return std::unexpected(*write_error);
    return {};
  }
  std::expected<void, std::string> OpenEmptyContainer() override {
    ++empty_opens;
    if (open_failure) return std::unexpected(*open_failure);
    return {};
  }
  std::expected<void, std::string> OpenConfirmedContainer() override {
    ++opens;
    if (open_failure) return std::unexpected(*open_failure);
    return {};
  }
  std::expected<void, std::string> ResumeConfirmedSelection() override {
    ++resumes;
    if (resume_failure) return std::unexpected(*resume_failure);
    return {};
  }
  bool CardTransfersEnabled() const override { return cards; }
  std::expected<void, std::string> CopyCard(
      const file_menu::FileMenu& menu) override {
    if (!menu.copy) FAIL("Missing card copy request");
    copies.push_back(*menu.copy);
    if (write_error) return std::unexpected(*write_error);
    return {};
  }
};

using Entry = FileMenuResult (*)(file_menu::FileMenuSession&,
                                 file_menu::FileMenuHost&, int,
                                 const FileMenuInput&);

struct Picker {
  FakeFileHost host;
  file_menu::FileMenuSession session;

  FileMenuResult Frame(Entry entry, const FileMenuInput& input = kNone) {
    return entry(session, host, 0, input);
  }
  void Open(Entry entry, int init = 1) {
    REQUIRE(entry(session, host, init, kNone) == FileMenuResult::kRunning);
    REQUIRE(Frame(entry) == FileMenuResult::kRunning);
  }
  void Store(int slot, SlotStatus status, std::string message = {}) {
    auto& stored = host.Slot(slot);
    stored.status = status;
    stored.has_document =
        status == SlotStatus::kValid || status == SlotStatus::kRecovered;
    stored.message = std::move(message);
  }
  // Accepts the selected file and moves the consent cursor to Yes.
  void ChooseYes(Entry entry) {
    REQUIRE(Frame(entry, kAccept) == FileMenuResult::kRunning);
    REQUIRE(session.menu.phase == FileMenuPhase::kConfirm);
    REQUIRE(Frame(entry, kDown) == FileMenuResult::kRunning);
    REQUIRE(Frame(entry, kAccept) == FileMenuResult::kRunning);
    REQUIRE(session.menu.phase == FileMenuPhase::kExecute);
  }
  void CopyFifthFile() {
    const auto load = file_menu::UpdateDataLoadMenu;
    Open(load);
    Frame(load, kDown);
    Frame(load, {.card = true});
    Frame(load, kUp);
    Frame(load, {.change_format = true});
    Frame(load, kAccept);
    Frame(load, {.change_answer = true});
    Frame(load, kAccept);
  }
};
}  // namespace

TEST_CASE(
    "Card copy is confined to eligible slots of the enabled Data load picker",
    "[save-menu][file-menu][card-live]") {
  Picker picker;
  picker.Open(file_menu::UpdateDataLoadMenu);
  CHECK_FALSE(file_menu::CanCopyCard(picker.session.menu));
  picker.host.cards = true;
  picker.Open(file_menu::UpdateDataLoadMenu, 2);
  CHECK_FALSE(file_menu::CanCopyCard(picker.session.menu));
  picker.Open(file_menu::UpdateLoadMenu);
  CHECK_FALSE(file_menu::CanCopyCard(picker.session.menu));
  picker.Open(file_menu::UpdateDataSaveMenu);
  CHECK_FALSE(file_menu::CanCopyCard(picker.session.menu));
  picker.Open(file_menu::UpdateContainerMenu);
  CHECK_FALSE(file_menu::CanCopyCard(picker.session.menu));
  picker.Store(0, GENERATE(SlotStatus::kInvalid, SlotStatus::kRecovered));
  picker.Open(file_menu::UpdateDataLoadMenu);
  CHECK_FALSE(file_menu::CanCopyCard(picker.session.menu));
}

TEST_CASE("Card copy defaults to No and a held direction cannot grant consent",
          "[save-menu][file-menu][card-live]") {
  Picker picker;
  picker.host.cards = true;
  const auto load = file_menu::UpdateDataLoadMenu;
  picker.Open(load);
  picker.Frame(load, {.card = true});
  picker.Frame(load, kAccept);
  picker.Frame(load, kUp);
  picker.Frame(load, kAccept);
  CHECK(picker.host.copies.empty());
  picker.Frame(load, kCancel);
  CHECK_FALSE(picker.session.menu.copy);
  CHECK(picker.host.resumes == 0);
}

TEST_CASE(
    "Card transfer keeps independent file numbers and refreshes the preview",
    "[save-menu][file-menu][card-live]") {
  Picker picker;
  const bool importing = GENERATE(true, false);
  picker.host.cards = true;
  if (!importing) picker.Store(1, SlotStatus::kValid);
  picker.CopyFifthFile();
  REQUIRE(picker.host.copies.size() == 1);
  const auto& copy = picker.host.copies.front();
  CHECK(copy.importing == importing);
  CHECK(copy.slot == 2);
  CHECK(copy.file == 5);
  CHECK(copy.srm);
  CHECK(picker.host.forgets == 1);
  picker.Frame(file_menu::UpdateDataLoadMenu, kAccept);
  CHECK(picker.session.menu.phase == FileMenuPhase::kRead);
  CHECK(picker.host.resumes == 0);
}

TEST_CASE("Save pickers open on the window around the last chosen slot",
          "[save-menu][file-menu]") {
  const auto [last, first, row] = GENERATE(
      std::tuple{0, 0, 0}, std::tuple{1, 0, 1}, std::tuple{50, 49, 1},
      std::tuple{99, 97, 2}, std::tuple{500, 97, 2}, std::tuple{-4, 0, 0});
  Picker picker;
  picker.session.last_slot = last;
  // The newest save does not move a save picker.
  picker.host.generations.at(60) = 9;
  picker.Open(file_menu::UpdateDataSaveMenu);
  CHECK(picker.host.begins == 1);
  CHECK(picker.session.menu.first_slot == first);
  CHECK(picker.session.menu.row == row);
  CHECK(picker.session.menu.ready);
  CHECK(picker.session.menu.phase == FileMenuPhase::kPick);
  CHECK(picker.host.windows == std::vector<int>{first});
  CHECK(picker.host.statuses ==
        std::vector<std::string>{"text.save.reading", "text.save.select"});
}

TEST_CASE("Load pickers open on the save with the highest generation",
          "[save-menu][file-menu]") {
  const auto entry = GENERATE(as<Entry>{}, file_menu::UpdateDataLoadMenu,
                              file_menu::UpdateLoadMenu);
  // Generations of slots 0 and 1 and the slot the picker opens on.
  const auto [first_generation, second_generation, newest] =
      GENERATE(std::tuple{1U, 2U, 1}, std::tuple{2U, 1U, 0});
  Picker picker;
  picker.session.last_slot = 50;
  picker.Store(0, SlotStatus::kValid);
  picker.Store(1, SlotStatus::kValid);
  picker.host.generations.at(0) = first_generation;
  picker.host.generations.at(1) = second_generation;
  picker.Open(entry);
  CHECK(picker.session.menu.first_slot == 0);
  CHECK(picker.session.menu.row == newest);
  CHECK(picker.host.windows == std::vector<int>{0});
}

TEST_CASE("Load pickers keep the original's newest-save tie and empty rules",
          "[save-menu][file-menu]") {
  // Generations by slot and the slot the picker opens on: ties go to the
  // first, a zero generation never wins, and no save opens on slot 0.
  const auto [generations, newest, first] = GENERATE(
      std::tuple{std::vector<std::pair<int, std::uint32_t>>{}, 0, 0},
      std::tuple{std::vector<std::pair<int, std::uint32_t>>{{5, 0}}, 0, 0},
      std::tuple{std::vector<std::pair<int, std::uint32_t>>{{70, 4}, {80, 4}},
                 70, 69},
      std::tuple{std::vector<std::pair<int, std::uint32_t>>{{99, 3}}, 99, 97});
  Picker picker;
  picker.session.last_slot = 30;
  for (const auto& [slot, generation] : generations) {
    picker.host.generations.at(static_cast<std::size_t>(slot)) = generation;
  }
  picker.Open(file_menu::UpdateLoadMenu);
  CHECK(picker.session.menu.first_slot == first);
  CHECK(picker.session.menu.first_slot + picker.session.menu.row == newest);
}

TEST_CASE("A failed resume is reported once and leaves the picker",
          "[save-menu][file-menu]") {
  Picker picker;
  picker.host.resume_error = "Missing room";
  REQUIRE(file_menu::UpdateLoadMenu(picker.session, picker.host, 1, kNone) ==
          FileMenuResult::kRunning);
  CHECK(picker.session.menu.phase == FileMenuPhase::kNotice);
  CHECK(picker.host.errors.at(0) ==
        std::pair<std::string, std::string>{"text.save.resume-failed",
                                            "Missing room"});
  CHECK(picker.Frame(file_menu::UpdateLoadMenu) == FileMenuResult::kRunning);
  CHECK(picker.Frame(file_menu::UpdateLoadMenu, kCancel) ==
        FileMenuResult::kLeft);
  CHECK(picker.session.menu.phase == FileMenuPhase::kInactive);
  CHECK(picker.host.sounds == std::vector{FileMenuSound::kLeave});
}

TEST_CASE("Storage failures while reading the window leave the picker",
          "[save-menu][file-menu]") {
  const auto [fault, text] =
      GENERATE(std::pair{FileMenuFault::kOpen, "text.save.open-error"},
               std::pair{FileMenuFault::kRead, "text.save.read-error"},
               std::pair{FileMenuFault::kSummary, "text.save.summary-error"});
  Picker picker;
  picker.host.read_error = file_menu::FileMenuError{fault, "disk"};
  REQUIRE(file_menu::UpdateDataSaveMenu(picker.session, picker.host, 1,
                                        kNone) == FileMenuResult::kRunning);
  CHECK(picker.Frame(file_menu::UpdateDataSaveMenu) ==
        FileMenuResult::kRunning);
  CHECK(picker.session.menu.phase == FileMenuPhase::kNotice);
  CHECK(picker.host.statuses.back() == text);
  CHECK(picker.host.forgets == 1);
  CHECK(picker.Frame(file_menu::UpdateDataSaveMenu, kAccept) ==
        FileMenuResult::kLeft);
}

namespace {
// Up from the first slot wraps to the last window and rereads it.
void CheckWrapToLastWindow(Picker& picker) {
  CHECK(picker.Frame(file_menu::UpdateLoadMenu, kUp) ==
        FileMenuResult::kRunning);
  CHECK(picker.session.menu.first_slot == 97);
  CHECK(picker.session.menu.row == 2);
  CHECK_FALSE(picker.session.menu.ready);
  CHECK(picker.session.menu.phase == FileMenuPhase::kRead);
  CHECK(picker.host.statuses.back() == "text.save.reading");
  CHECK(picker.host.sounds.back() == FileMenuSound::kChange);
  CHECK(picker.Frame(file_menu::UpdateLoadMenu) == FileMenuResult::kRunning);
  CHECK(picker.host.windows == std::vector{0, 97});
}

// Rows move inside a cached window without rereading it; Up wins when both
// repeat.
void CheckRowsMoveInsideWindow(Picker& picker) {
  CHECK(picker.Frame(file_menu::UpdateLoadMenu, kDown) ==
        FileMenuResult::kRunning);
  CHECK(picker.session.menu.row == 1);
  CHECK(picker.host.windows.size() == 3);
  CHECK(picker.Frame(file_menu::UpdateLoadMenu, kUpAndDown) ==
        FileMenuResult::kRunning);
  CHECK(picker.session.menu.row == 0);
}
}  // namespace

TEST_CASE("Pickers wrap through all slots and reread uncached windows",
          "[save-menu][file-menu]") {
  Picker picker;
  picker.Open(file_menu::UpdateLoadMenu);
  CheckWrapToLastWindow(picker);

  picker.host.cached = true;
  CHECK(picker.Frame(file_menu::UpdateLoadMenu, kDown) ==
        FileMenuResult::kRunning);
  CHECK(picker.session.menu.first_slot == 0);
  CHECK(picker.session.menu.row == 0);
  CHECK(picker.session.menu.phase == FileMenuPhase::kPick);
  CHECK(picker.host.windows == std::vector{0, 97, 0});
  CheckRowsMoveInsideWindow(picker);

  CHECK(picker.Frame(file_menu::UpdateLoadMenu, kCancel) ==
        FileMenuResult::kLeft);
  CHECK(picker.session.menu.phase == FileMenuPhase::kInactive);
}

namespace {
// Dismisses the first refusal: a load notice rereads the window and a save
// confirmation is cancelled.
void DismissFirstRefusal(Picker& picker, Entry entry, bool save) {
  if (!save) {
    CHECK(picker.host.statuses.back() == "text.save.unusable");
    CHECK(picker.Frame(entry, kAccept) == FileMenuResult::kRunning);
    CHECK(picker.session.menu.phase == FileMenuPhase::kRead);
    CHECK(picker.Frame(entry) == FileMenuResult::kRunning);
  } else {
    CHECK(picker.host.statuses.back() == "text.save.confirm.save");
    CHECK(picker.Frame(entry, kCancel) == FileMenuResult::kRunning);
  }
}
}  // namespace

TEST_CASE("Loads refuse empty and invalid slots and saves refuse invalid ones",
          "[save-menu][file-menu]") {
  const bool save = GENERATE(false, true);
  const auto entry =
      save ? file_menu::UpdateDataSaveMenu : file_menu::UpdateDataLoadMenu;
  Picker picker;
  picker.Store(1, SlotStatus::kInvalid, "Bad checksum");
  picker.Open(entry);

  CHECK(picker.Frame(entry, kAccept) == FileMenuResult::kRunning);
  CHECK(picker.session.menu.phase ==
        (save ? FileMenuPhase::kConfirm : FileMenuPhase::kNotice));
  CHECK(picker.host.sounds.back() ==
        (save ? FileMenuSound::kSelect : FileMenuSound::kInvalid));
  DismissFirstRefusal(picker, entry, save);
  CHECK(picker.Frame(entry, kDown) == FileMenuResult::kRunning);
  CHECK(picker.host.statuses.back() == "text.save.invalid");
  CHECK(picker.Frame(entry, kAccept) == FileMenuResult::kRunning);
  CHECK(picker.session.menu.phase == FileMenuPhase::kNotice);
  CHECK(picker.host.errors.back() == std::pair<std::string, std::string>{
                                         "text.save.unusable", "Bad checksum"});
  CHECK(picker.host.writes.empty());
}

namespace {
// Consent opens on No; accepting No returns to the picker.
void CheckConsentDefaultsToNo(Picker& picker) {
  CHECK(picker.host.statuses.back() == "text.save.backup-available");
  CHECK(picker.Frame(file_menu::UpdateLoadMenu, kAccept) ==
        FileMenuResult::kRunning);
  CHECK(picker.host.statuses.back() == "text.save.confirm.recover");
  CHECK_FALSE(picker.session.menu.affirmative);
  CHECK(picker.Frame(file_menu::UpdateLoadMenu, kAccept) ==
        FileMenuResult::kRunning);
  CHECK(picker.session.menu.phase == FileMenuPhase::kPick);
  CHECK(picker.host.sounds.back() == FileMenuSound::kLeave);
}

// Up and Down toggle the answer and Cancel leaves without resuming.
void CheckConsentTogglesAndCancels(Picker& picker) {
  CHECK(picker.Frame(file_menu::UpdateLoadMenu, kAccept) ==
        FileMenuResult::kRunning);
  CHECK(picker.Frame(file_menu::UpdateLoadMenu, kUp) ==
        FileMenuResult::kRunning);
  CHECK(picker.session.menu.affirmative);
  CHECK(picker.Frame(file_menu::UpdateLoadMenu, kDown) ==
        FileMenuResult::kRunning);
  CHECK_FALSE(picker.session.menu.affirmative);
  CHECK(picker.Frame(file_menu::UpdateLoadMenu, kCancel) ==
        FileMenuResult::kRunning);
  CHECK(picker.session.menu.phase == FileMenuPhase::kPick);
  CHECK(picker.host.resumes == 0);
}
}  // namespace

TEST_CASE("Consent defaults to No, toggles and can be cancelled",
          "[save-menu][file-menu]") {
  Picker picker;
  picker.Store(0, SlotStatus::kRecovered);
  picker.Open(file_menu::UpdateLoadMenu);
  CheckConsentDefaultsToNo(picker);
  CheckConsentTogglesAndCancels(picker);

  picker.ChooseYes(file_menu::UpdateLoadMenu);
  CHECK(picker.host.statuses.back() == "text.save.loading");
  CHECK(picker.Frame(file_menu::UpdateLoadMenu) == FileMenuResult::kFinished);
  CHECK(picker.host.resumes == 1);
  CHECK(picker.session.menu.phase == FileMenuPhase::kInactive);
}

TEST_CASE("Saves need active gameplay and an enabled save point",
          "[save-menu][file-menu]") {
  const auto [gameplay, save_point, init, detail] =
      GENERATE(std::tuple{false, true, 1, "No active gameplay checkpoint"},
               std::tuple{false, true, 2, "No active gameplay checkpoint"},
               std::tuple{true, false, 1,
                          "Saving is available only at an enabled save point"});
  Picker picker;
  picker.host.gameplay = gameplay;
  picker.host.save_point = save_point;
  picker.Open(file_menu::UpdateDataSaveMenu, init);
  picker.ChooseYes(file_menu::UpdateDataSaveMenu);
  CHECK(picker.Frame(file_menu::UpdateDataSaveMenu) ==
        FileMenuResult::kRunning);
  CHECK(picker.host.writes.empty());
  CHECK(picker.host.sounds.back() == FileMenuSound::kInvalid);
  CHECK(picker.host.statuses.back() == "text.save.save-failed");
  CHECK(picker.host.errors.back() ==
        std::pair<std::string, std::string>{"text.save.save-failed", detail});
  CHECK(picker.Frame(file_menu::UpdateDataSaveMenu, kAccept) ==
        FileMenuResult::kRunning);
  CHECK(picker.session.menu.phase == FileMenuPhase::kRead);
}

namespace {
// A container save on a recovered file asks for replacement consent first.
void ConfirmRecoveredReplacement(Picker& picker) {
  CHECK(picker.session.menu.container);
  CHECK(picker.Frame(file_menu::UpdateDataSaveMenu, kAccept) ==
        FileMenuResult::kRunning);
  CHECK(picker.host.statuses.back() == "text.save.confirm.replace-invalid");
  CHECK(picker.Frame(file_menu::UpdateDataSaveMenu, kUp) ==
        FileMenuResult::kRunning);
  CHECK(picker.Frame(file_menu::UpdateDataSaveMenu, kAccept) ==
        FileMenuResult::kRunning);
  CHECK(picker.host.statuses.back() == "text.save.saving");
}

void CheckSavedRow(const Picker& picker, int slot) {
  const auto& row = picker.session.menu.rows[picker.session.menu.row];
  CHECK(row.status == SlotStatus::kValid);
  CHECK(row.has_document);
  CHECK(picker.session.last_slot == slot);
}
}  // namespace

TEST_CASE(
    "Container saves need no save point and recovered files need "
    "replacement consent",
    "[save-menu][file-menu]") {
  Picker picker;
  picker.host.save_point = false;
  picker.session.last_slot = 42;
  picker.Store(42, SlotStatus::kRecovered);
  picker.Open(file_menu::UpdateDataSaveMenu, file_menu::kContainerSaveInit);
  ConfirmRecoveredReplacement(picker);
  CHECK(picker.Frame(file_menu::UpdateDataSaveMenu) ==
        FileMenuResult::kRunning);
  CHECK(picker.host.writes == std::vector{WriteConsent::kReplaceRecovered});
  CHECK(picker.host.sounds.back() == FileMenuSound::kComplete);
  CHECK(picker.host.statuses.back() == "text.save.complete");
  CHECK(picker.host.errors.empty());
  CheckSavedRow(picker, 42);
  CHECK(picker.Frame(file_menu::UpdateDataSaveMenu, kCancel) ==
        FileMenuResult::kFinished);
  CHECK(picker.session.menu.phase == FileMenuPhase::kInactive);
}

TEST_CASE("Failed writes keep the file and offer a retry",
          "[save-menu][file-menu]") {
  Picker picker;
  picker.host.write_error = "Disk full";
  picker.session.last_slot = 5;
  picker.Open(file_menu::UpdateDataSaveMenu);
  picker.ChooseYes(file_menu::UpdateDataSaveMenu);
  CHECK(picker.Frame(file_menu::UpdateDataSaveMenu) ==
        FileMenuResult::kRunning);
  CHECK(picker.host.writes == std::vector{WriteConsent::kNormal});
  CHECK(picker.session.menu.rows[1].status == SlotStatus::kEmpty);
  CHECK_FALSE(picker.session.menu.rows[1].has_document);
  CHECK(picker.host.errors.back().second == "Disk full");
  CHECK(picker.session.last_slot == 5);
  CHECK(picker.Frame(file_menu::UpdateDataSaveMenu, kAccept) ==
        FileMenuResult::kRunning);
  CHECK(picker.session.menu.phase == FileMenuPhase::kRead);
}

TEST_CASE("Changed or unreadable selections return to the picker",
          "[save-menu][file-menu]") {
  const auto [fault, detail, text, shown, result] = GENERATE(
      std::tuple{FileMenuFault::kChanged, "", "text.save.changed",
                 "Selected file content or status changed",
                 FileMenuResult::kRunning},
      std::tuple{FileMenuFault::kChanged, "Backup used", "text.save.changed",
                 "Backup used", FileMenuResult::kRunning},
      std::tuple{FileMenuFault::kRead, "io", "text.save.read-error", "io",
                 FileMenuResult::kRunning},
      std::tuple{FileMenuFault::kVerify, "diff", "text.save.verify-error",
                 "diff", FileMenuResult::kRunning},
      std::tuple{FileMenuFault::kOpen, "gone", "text.save.open-error", "gone",
                 FileMenuResult::kLeft});
  Picker picker;
  picker.Store(0, SlotStatus::kValid);
  picker.Open(file_menu::UpdateDataLoadMenu);
  picker.ChooseYes(file_menu::UpdateDataLoadMenu);
  picker.host.confirm_error = file_menu::FileMenuError{fault, detail};
  CHECK(picker.Frame(file_menu::UpdateDataLoadMenu) ==
        FileMenuResult::kRunning);
  CHECK(picker.host.resumes == 0);
  CHECK(picker.host.statuses.back() == text);
  CHECK(picker.host.errors.back() ==
        std::pair<std::string, std::string>{text, shown});
  CHECK(picker.Frame(file_menu::UpdateDataLoadMenu, kAccept) == result);
}

TEST_CASE("Loads without a document or with a failed resume change nothing",
          "[save-menu][file-menu]") {
  Picker picker;
  picker.Store(0, SlotStatus::kValid);
  picker.Open(file_menu::UpdateDataLoadMenu);
  picker.ChooseYes(file_menu::UpdateDataLoadMenu);
  picker.host.Slot(0).has_document = false;
  CHECK(picker.Frame(file_menu::UpdateDataLoadMenu) ==
        FileMenuResult::kRunning);
  CHECK(picker.host.errors.back() ==
        std::pair<std::string, std::string>{"text.save.load-failed",
                                            "Selected file has no document"});
  CHECK(picker.host.resumes == 0);

  picker.host.Slot(0).has_document = true;
  picker.host.resume_failure = "Unknown zone";
  CHECK(picker.Frame(file_menu::UpdateDataLoadMenu, kAccept) ==
        FileMenuResult::kRunning);
  CHECK(picker.Frame(file_menu::UpdateDataLoadMenu) ==
        FileMenuResult::kRunning);
  picker.ChooseYes(file_menu::UpdateDataLoadMenu);
  CHECK(picker.Frame(file_menu::UpdateDataLoadMenu) ==
        FileMenuResult::kRunning);
  CHECK(picker.host.resumes == 1);
  CHECK(picker.host.errors.back().second == "Unknown zone");
  CHECK(picker.session.menu.phase == FileMenuPhase::kNotice);
}

namespace {
// Opening a container neither resumes nor writes and keeps the chosen slot.
void CheckContainerOpened(const Picker& picker, bool empty) {
  CHECK(picker.host.empty_opens == (empty ? 1 : 0));
  CHECK(picker.host.opens == (empty ? 0 : 1));
  CHECK(picker.host.resumes == 0);
  CHECK(picker.host.writes.empty());
  CHECK(picker.session.last_slot == 7);
}
}  // namespace

TEST_CASE("Container pickers open empty banks and confirmed containers",
          "[save-menu][file-menu]") {
  const bool empty = GENERATE(false, true);
  Picker picker;
  picker.session.last_slot = 7;
  if (!empty) picker.Store(7, SlotStatus::kValid);
  picker.Open(file_menu::UpdateContainerMenu);
  CHECK(picker.Frame(file_menu::UpdateContainerMenu, kAccept) ==
        FileMenuResult::kRunning);
  CHECK(picker.host.statuses.back() ==
        (empty ? "text.save.confirm.empty-container"
               : "text.save.confirm.container"));
  CHECK(picker.Frame(file_menu::UpdateContainerMenu, kUp) ==
        FileMenuResult::kRunning);
  CHECK(picker.Frame(file_menu::UpdateContainerMenu, kAccept) ==
        FileMenuResult::kRunning);
  CHECK(picker.host.statuses.back() == "text.save.opening-container");
  CHECK(picker.Frame(file_menu::UpdateContainerMenu) ==
        FileMenuResult::kFinished);
  CheckContainerOpened(picker, empty);
}

TEST_CASE("A container that cannot be staged is reported and not opened",
          "[save-menu][file-menu]") {
  Picker picker;
  picker.session.last_slot = 7;
  picker.Store(7, SlotStatus::kValid);
  picker.host.open_failure = "unknown item definition 'gem.lost'";
  picker.Open(file_menu::UpdateContainerMenu);
  CHECK(picker.Frame(file_menu::UpdateContainerMenu, kAccept) ==
        FileMenuResult::kRunning);
  CHECK(picker.Frame(file_menu::UpdateContainerMenu, kUp) ==
        FileMenuResult::kRunning);
  CHECK(picker.Frame(file_menu::UpdateContainerMenu, kAccept) ==
        FileMenuResult::kRunning);
  CHECK(picker.Frame(file_menu::UpdateContainerMenu) ==
        FileMenuResult::kRunning);
  CHECK(picker.host.opens == 1);
  CHECK(picker.host.errors.back() ==
        std::pair<std::string, std::string>{
            "text.save.load-failed", "unknown item definition 'gem.lost'"});
  CHECK(picker.session.menu.phase == FileMenuPhase::kNotice);
  CHECK(picker.host.resumes == 0);
}

TEST_CASE("Empty container catalog refusals can be retried",
          "[save-menu][file-menu]") {
  Picker picker;
  picker.host.open_failure = "the item catalog is unavailable";
  picker.Open(file_menu::UpdateContainerMenu);
  picker.ChooseYes(file_menu::UpdateContainerMenu);
  CHECK(picker.Frame(file_menu::UpdateContainerMenu) ==
        FileMenuResult::kRunning);
  CHECK(picker.session.menu.phase == FileMenuPhase::kNotice);
  CHECK(picker.host.errors.back() ==
        std::pair<std::string, std::string>{"text.save.load-failed",
                                            "the item catalog is unavailable"});
  picker.host.open_failure.reset();
  CHECK(picker.Frame(file_menu::UpdateContainerMenu, kAccept) ==
        FileMenuResult::kRunning);
  CHECK(picker.Frame(file_menu::UpdateContainerMenu) ==
        FileMenuResult::kRunning);
  picker.ChooseYes(file_menu::UpdateContainerMenu);
  CHECK(picker.Frame(file_menu::UpdateContainerMenu) ==
        FileMenuResult::kFinished);
  CHECK(picker.host.empty_opens == 2);
}

TEST_CASE("The ending clear save is refused unless one is staged",
          "[save-menu][file-menu][save-clear]") {
  Picker picker;
  picker.host.clear_error = "Ending not reached";
  picker.host.gameplay = false;
  picker.host.save_point = false;
  REQUIRE(file_menu::UpdateSaveMenu(picker.session, picker.host, 1, kNone) ==
          FileMenuResult::kRunning);
  CHECK(picker.session.menu.clear_game);
  CHECK(picker.session.menu.phase == FileMenuPhase::kNotice);
  CHECK(picker.host.errors.back() ==
        std::pair<std::string, std::string>{"text.save.no-clear-save",
                                            "Ending not reached"});
  CHECK(picker.Frame(file_menu::UpdateSaveMenu, kAccept) ==
        FileMenuResult::kLeft);

  picker.host.clear_error.reset();
  picker.Open(file_menu::UpdateSaveMenu);
  picker.ChooseYes(file_menu::UpdateSaveMenu);
  CHECK(picker.Frame(file_menu::UpdateSaveMenu) == FileMenuResult::kRunning);
  CHECK(picker.host.writes == std::vector{WriteConsent::kNormal});
  CHECK(picker.host.statuses.back() == "text.save.complete");
}

TEST_CASE("Save counters stop at 9999 and refuse an exhausted generation",
          "[save-menu][file-menu]") {
  using file_menu::SaveCounters;
  CHECK(file_menu::AdvanceSaveCounters({1, 2, 3}, false) ==
        SaveCounters{2, 3, 4});
  CHECK(file_menu::AdvanceSaveCounters({1, 2, 3}, true) ==
        SaveCounters{2, 3, 3});
  CHECK(file_menu::AdvanceSaveCounters({7, 9999, 9999}, false) ==
        SaveCounters{8, 9999, 9999});
  CHECK_FALSE(file_menu::AdvanceSaveCounters(
                  {std::numeric_limits<std::uint32_t>::max(), 0, 0}, false)
                  .has_value());
  CHECK(file_menu::NextFileGeneration(0) == 1U);
  CHECK_FALSE(
      file_menu::NextFileGeneration(std::numeric_limits<std::uint64_t>::max())
          .has_value());
}
