// Hand-maintained (tools/port/owned.csv).
// Live binding for the native file pickers (FileMenu.cpp): the native save
// files and their previews, the footer text, sounds, the staged container
// and clear-save documents, and the C entries the MENU7 and TITLE screens
// call.
#include "Save/FileMenuLive.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include "Audio/SfxLive.hpp"
#include "Boot/SessionLive.hpp"
#include "Core/Log.hpp"
#include "Field/ChestInteractionsLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Input/Actions.hpp"
#include "Input/ControllerLive.hpp"
#include "Menu/FilesLive.hpp"
#include "Menu/FilesLiveState.hpp"
#include "Menu/Sounds.hpp"
#include "Platform/App.hpp"
#include "Save/FileMenu.hpp"
#include "Save/NativeFilePresentation.hpp"
#include "Save/NativeFileText.hpp"
#include "Save/NativeFiles.hpp"
#include "Save/NativeMenu.hpp"
#include "Save/NativeResume.hpp"
#include "Save/RuntimeSnapshot.hpp"
#include "State/StateFlags.hpp"
#include "Title/SaveFiles.hpp"

namespace VS::Game::Save {
namespace {
namespace file_menu = VS::Menu::Files;
using file_menu::FileMenuError;
using file_menu::FileMenuFault;
using file_menu::FileMenuScreen;
using file_menu::kFileRows;
using file_menu::kFileSlotCount;

constexpr int kMenuChannelGroup = 0x7E;
// VS_SFX_FILEOPCOMPLETE (MENU7.PRG 260.c and TITLE.PRG 22C.c).
constexpr int kFileOperationCompleteSound = 8;

FileMenuLiveResources& DefaultPicker() {
  static FileMenuLiveResources picker;
  return picker;
}
std::optional<std::filesystem::path> directory;
std::optional<Files> files;
std::optional<VS::Items::InventoryModel> stagedStorage;
std::optional<Document> stagedClear;

struct QuickFile {
  QuickPrompt prompt{};
  bool save = false;
  std::optional<FileInfo> preview;
};

QuickFile& Quick() {
  static QuickFile quick;
  return quick;
}

std::string& ClearError() {
  static std::string error;
  return error;
}

[[noreturn]] void Fail(const char* message) {
  VS::Core::LogError("save", "{}", message);
  std::abort();
}

[[noreturn]] void FailWithoutConfirmedDocument() {
  Fail("Native save request requires a confirmed document");
}

void Require(bool valid, const char* message) {
  if (!valid) Fail(message);
}

void ForgetPicker(FileMenuLiveResources& picker) {
  picker.files = {};
  picker.summaries = {};
  for (auto& preview : picker.previews) preview.reset();
  picker.confirmed.reset();
}

bool BankEmpty(const VS::Items::InventoryModel& bank) {
  const auto& state = bank.State();
  return state.weapons.empty() && state.shields.empty() &&
         state.blades.empty() && state.grips.empty() && state.armor.empty() &&
         state.gems.empty() && state.misc.empty();
}

void Status(FileMenuLiveResources& picker, FileMenuScreen screen,
            std::string_view text) {
  SelectNativeFileText(picker.text, text);
  picker.status_id = text;
  if (screen == FileMenuScreen::kTitle) {
    VS::Title::memoryCardMessage.reset();
  } else if (picker.files_state != nullptr) {
    picker.files_state->memory_card_message_entry.reset();
  } else {
    VS::Menu::Files::memoryCardMessage.reset();
  }
}

std::expected<Files*, std::string> OpenFiles() {
  if (files) return &*files;
  if (!directory) {
    directory = Platform::ExecutableDir() / "saves";
  }
  auto opened = Files::Open(*directory);
  if (!opened) return std::unexpected(opened.error());
  files = std::move(*opened);
  const auto utf8 = directory->u8string();
  VS::Core::LogInfo("save", "Native save directory: {}",
                    std::string(utf8.begin(), utf8.end()));
  return &*files;
}

std::int64_t MicrosecondsSince(std::chrono::steady_clock::time_point started) {
  return std::chrono::duration_cast<std::chrono::microseconds>(
             std::chrono::steady_clock::now() - started)
      .count();
}

file_menu::SlotStatus SlotStatusOf(FileStatus status) {
  switch (status) {
    case FileStatus::kValid:
      return file_menu::SlotStatus::kValid;
    case FileStatus::kRecovered:
      return file_menu::SlotStatus::kRecovered;
    case FileStatus::kInvalid:
      return file_menu::SlotStatus::kInvalid;
    case FileStatus::kEmpty:
      break;
  }
  return file_menu::SlotStatus::kEmpty;
}

file_menu::FileSlot SlotOf(const FileInfo& file) {
  return {.slot = file.slot,
          .status = SlotStatusOf(file.status),
          .has_document = file.document.has_value(),
          .message = file.message};
}

std::expected<std::unique_ptr<LiveFilePreview>, FileMenuError> LoadPreview(
    Files& store, int slot) {
  const auto inspecting = std::chrono::steady_clock::now();
  auto info = store.Inspect(slot);
  const auto inspected = std::chrono::steady_clock::now();
  if (!info) {
    return std::unexpected(FileMenuError{FileMenuFault::kRead, info.error()});
  }
  NativeFileSummary summary;
  if (info->document) {
    const auto described = DescribeNativeFile(*info->document);
    if (!described) {
      return std::unexpected(
          FileMenuError{FileMenuFault::kSummary, described.error()});
    }
    summary = *described;
  }
  VS::Core::LogDebug("save.perf", "Preview slot={} inspect_us={} summary_us={}",
                     slot,
                     std::chrono::duration_cast<std::chrono::microseconds>(
                         inspected - inspecting)
                         .count(),
                     MicrosecondsSince(inspected));
  if (!info->message.empty()) {
    VS::Core::LogWarn("save", "Native slot {}: {}", info->slot, info->message);
  }
  return std::make_unique<LiveFilePreview>(std::move(*info), summary);
}

std::expected<bool, std::string> MatchesPreview(const FileInfo& current,
                                                const FileInfo& preview) {
  if (current.status != preview.status ||
      current.document.has_value() != preview.document.has_value()) {
    return false;
  }
  if (!current.document) return true;
  const auto started = std::chrono::steady_clock::now();
  const auto same = SameDocument(*preview.document, *current.document);
  VS::Core::LogDebug("save.perf", "Compare slot={} semantic_us={} valid={}",
                     current.slot, MicrosecondsSince(started),
                     same.has_value());
  return same;
}

// Previews are not load or overwrite consent for changed content. Inspect
// runs Files::Load's current primary/backup and content validation, including
// for an apparently empty container that appeared while browsing.
std::expected<FileInfo, FileMenuError> ReadConfirmedSelection(
    const Files& store, const FileInfo& selected) {
  auto current = store.Inspect(selected.slot);
  if (!current) {
    return std::unexpected(
        FileMenuError{FileMenuFault::kRead, current.error()});
  }
  const auto matches = MatchesPreview(*current, selected);
  if (!matches) {
    return std::unexpected(
        FileMenuError{FileMenuFault::kVerify, matches.error()});
  }
  if (!*matches) {
    return std::unexpected(
        FileMenuError{FileMenuFault::kChanged, current->message});
  }
  return std::move(*current);
}

std::expected<VS::Items::InventoryModel, std::string> BankFor(
    const file_menu::FileMenu& menu, const FileInfo& selected) {
  if (menu.container) {
    if (!stagedStorage) {
      return std::unexpected("No staged container transaction");
    }
    return *stagedStorage;
  }
  if (selected.document) {
    return StorageInventory(selected.document->state.storage);
  }
  return StorageInventory({});
}

std::expected<Document, std::string> BuildDocument(
    const file_menu::FileMenu& menu, const FileInfo& selected) {
  auto bank = BankFor(menu, selected);
  if (!bank) return std::unexpected(bank.error());
  Document document;
  if (menu.clear_game) {
    if (!stagedClear) {
      return std::unexpected("No staged original ending clear save");
    }
    document = *stagedClear;
    // F03601 TITLE 22C.c:698 preserves the source's partial container reset.
    for (std::size_t slot = 0; slot < kClearContainerResetStacks; ++slot) {
      const auto item = bank->HandleAt(VS::Items::InventoryTable::kMisc, slot);
      if (!item) continue;
      const auto removed = bank->Remove(*item);
      if (!removed) return std::unexpected(removed.error());
    }
    auto storage = StorageState(*bank);
    if (!storage) return std::unexpected(storage.error());
    document.state.storage = std::move(*storage);
  } else {
    auto captured = Capture(*bank);
    if (!captured) return std::unexpected(captured.error());
    document.state = std::move(*captured);
  }
  auto& settings = document.state.settings;
  settings.container_empty = BankEmpty(*bank);
  const auto counters = file_menu::AdvanceSaveCounters(
      {.generation = settings.save_file_generation,
       .cumulative = settings.cumulative_save_count,
       .current_game = settings.current_game_save_count},
      menu.clear_game);
  if (!counters) {
    return std::unexpected("Save generation has reached its limit");
  }
  settings.save_file_generation = counters->generation;
  settings.cumulative_save_count = counters->cumulative;
  settings.current_game_save_count = counters->current_game;
  const auto generation = file_menu::NextFileGeneration(
      selected.document ? selected.document->generation : 0);
  if (!generation) {
    return std::unexpected("Native file generation has reached its limit");
  }
  const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
                       std::chrono::system_clock::now().time_since_epoch())
                       .count();
  if (now < 0) return std::unexpected("System clock precedes the save epoch");
  document.generation = *generation;
  document.saved_unix_ms = static_cast<std::uint64_t>(now);
  return document;
}

void AdoptSettings(const Document& document) {
  const auto& settings = document.state.settings;
  VS::Input::LiveSettings().cumulative_save_count =
      settings.cumulative_save_count;
  VS::Input::LiveSettings().current_game_save_count =
      settings.current_game_save_count;
  VS::Input::LiveSettings().save_file_generation =
      settings.save_file_generation;
  VS::Input::LiveSettings().container_empty = settings.container_empty;
}

class LiveFileMenuHost final : public file_menu::FileMenuHost {
 public:
  explicit LiveFileMenuHost(FileMenuLiveResources& picker) : picker_(picker) {}

  void BeginScreen(FileMenuScreen screen) override {
    ForgetPicker(picker_);
    BeginNativeFileText(picker_.text);
    if (screen == FileMenuScreen::kTitle) {
      file_menu::ResetLiveTitleElements();
      VS::Title::selectionCursorPosition = 0;
    } else {
      if (picker_.files_state != nullptr) {
        VS::Menu::Files::ResetLiveElements(*picker_.files_state);
      } else {
        VS::Menu::Files::ResetLiveElements();
        VS::Menu::Files::selectCursorXy = 0;
      }
    }
    if (screen != FileMenuScreen::kTitle && picker_.files_state != nullptr) {
      picker_.files_state->data_not_saved = 0;
    } else {
      VS::Menu::Files::dataNotSaved = 0;
    }
  }
  void ShowStatus(FileMenuScreen screen, std::string_view text) override {
    Status(picker_, screen, text);
  }
  void PlaySound(file_menu::FileMenuSound sound) override;
  void ReportError(std::string_view text, std::string_view detail) override {
    VS::Core::LogError("save", "{}: {}", text, detail);
  }
  std::optional<std::string> TakeResumeError() override {
    return VS::Game::Save::TakeResumeError();
  }
  [[nodiscard]] std::expected<void, std::string> ClearSaveStaged()
      const override {
    if (stagedClear) return {};
    return std::unexpected(ClearError());
  }

  void ForgetPreviews() override {
    for (auto& preview : picker_.previews) preview.reset();
  }
  std::optional<std::uint32_t> SaveGeneration(int slot) override;
  [[nodiscard]] bool WindowCached(int first_slot) const override {
    return std::all_of(Window(first_slot).begin(), Window(first_slot).end(),
                       [](const auto& preview) { return preview != nullptr; });
  }
  std::expected<file_menu::FileWindow, FileMenuError> ReadWindow(
      int first_slot) override;
  std::expected<file_menu::FileSlot, FileMenuError> ConfirmSelection(
      const file_menu::FileMenu& menu) override;

  [[nodiscard]] bool GameplayActive() const override {
    return VS::Boot::LiveSessionState().gameplay_active;
  }
  [[nodiscard]] bool SavePointEnabled() const override {
    return EnabledSavePoint();
  }
  std::expected<void, std::string> WriteSelection(
      const file_menu::FileMenu& menu, VS::Save::WriteConsent consent) override;
  std::expected<void, std::string> OpenEmptyContainer() override {
    auto storage = StorageInventory({});
    if (!storage) return std::unexpected(storage.error());
    stagedStorage = std::move(*storage);
    VS::Input::LiveSettings().container_empty = 1;
    return {};
  }
  std::expected<void, std::string> OpenConfirmedContainer() override;
  std::expected<void, std::string> ResumeConfirmedSelection() override;

 private:
  std::span<std::unique_ptr<LiveFilePreview>, kFileRows> Window(
      int first_slot) const {
    Require(first_slot >= 0 && first_slot <= kFileSlotCount - kFileRows,
            "Native save window is outside the save slots");
    return std::span(picker_.previews)
        .subspan(static_cast<std::size_t>(first_slot))
        .first<kFileRows>();
  }
  const FileInfo& SelectedFile(const file_menu::FileMenu& menu) const {
    Require(menu.row >= 0 && menu.row < kFileRows,
            "Native save selection is outside the window");
    return picker_.files[static_cast<std::size_t>(menu.row)];
  }
  const FileInfo& ConfirmedFile() const {
    const auto& confirmed = picker_.confirmed;
    if (!confirmed || !confirmed->document) FailWithoutConfirmedDocument();
    return *confirmed;
  }
  const Document& ConfirmedDocument() const {
    const auto& document = ConfirmedFile().document;
    if (!document) FailWithoutConfirmedDocument();
    return *document;
  }

  FileMenuLiveResources& picker_;
};

void LiveFileMenuHost::PlaySound(file_menu::FileMenuSound sound) {
  switch (sound) {
    case file_menu::FileMenuSound::kChange:
      VS::Menu::PlayChangeSound();
      break;
    case file_menu::FileMenuSound::kSelect:
      VS::Menu::PlaySelectSound();
      break;
    case file_menu::FileMenuSound::kLeave:
      VS::Menu::PlayLeaveSound();
      break;
    case file_menu::FileMenuSound::kInvalid:
      VS::Menu::PlayInvalidSound();
      break;
    case file_menu::FileMenuSound::kComplete:
      VS::Audio::LivePlaySfxCentered(kMenuChannelGroup,
                                     kFileOperationCompleteSound);
      break;
  }
}

// Reads the slot without keeping its preview, so browsing still reads each
// window fresh and reports its errors.
std::optional<std::uint32_t> LiveFileMenuHost::SaveGeneration(int slot) {
  Require(slot >= 0 && slot < kFileSlotCount,
          "Native save slot is outside the save slots");
  const auto opened = OpenFiles();
  if (!opened) return std::nullopt;
  const auto info = (*opened)->Inspect(slot);
  if (!info || !info->document) return std::nullopt;
  return info->document->state.settings.save_file_generation;
}

std::expected<file_menu::FileWindow, FileMenuError>
LiveFileMenuHost::ReadWindow(int first_slot) {
  const auto started = std::chrono::steady_clock::now();
  const auto window = Window(first_slot);
  int cache_hits = 0;
  const auto opened = OpenFiles();
  if (!opened) {
    return std::unexpected(FileMenuError{FileMenuFault::kOpen, opened.error()});
  }
  file_menu::FileWindow rows;
  for (std::size_t i = 0; i < window.size(); ++i) {
    auto& preview = window[i];
    if (!preview) {
      // At most 100 owned previews, cleared on Begin/Notice/session reset.
      // Sliding the three-card window does not decode unchanged saves again.
      auto loaded = LoadPreview(**opened, first_slot + static_cast<int>(i));
      if (!loaded) return std::unexpected(std::move(loaded.error()));
      preview = std::move(*loaded);
    } else {
      ++cache_hits;
    }
    picker_.files[i] = preview->file;
    picker_.summaries[i] = preview->summary;
    rows[i] = SlotOf(preview->file);
  }
  VS::Core::LogDebug("save.perf",
                     "ReadFiles first_slot={} cache_hits={} total_us={}",
                     first_slot, cache_hits, MicrosecondsSince(started));
  return rows;
}

std::expected<file_menu::FileSlot, FileMenuError>
LiveFileMenuHost::ConfirmSelection(const file_menu::FileMenu& menu) {
  const auto& selected = SelectedFile(menu);
  VS::Core::LogInfo("save", "Native {} request: slot={} status={} container={}",
                    menu.select_container ? "container"
                    : menu.save           ? "save"
                                          : "load",
                    selected.slot, static_cast<int>(selected.status),
                    menu.container);
  const auto validating = std::chrono::steady_clock::now();
  const auto opened = OpenFiles();
  if (!opened) {
    return std::unexpected(FileMenuError{FileMenuFault::kOpen, opened.error()});
  }
  auto current = ReadConfirmedSelection(**opened, selected);
  VS::Core::LogDebug("save.perf", "Confirmed slot={} revalidate_us={} valid={}",
                     selected.slot, MicrosecondsSince(validating),
                     current.has_value());
  if (!current) return std::unexpected(std::move(current.error()));
  picker_.confirmed = std::move(*current);
  return SlotOf(*picker_.confirmed);
}

std::expected<void, std::string> LiveFileMenuHost::WriteSelection(
    const file_menu::FileMenu& menu, VS::Save::WriteConsent consent) {
  const auto opened = OpenFiles();
  if (!opened) return std::unexpected(opened.error());
  const auto& selected = SelectedFile(menu);
  auto document = BuildDocument(menu, selected);
  if (!document) return std::unexpected(document.error());
  const auto summary = DescribeNativeFile(*document);
  if (!summary) return std::unexpected(summary.error());
  const auto written = (*opened)->Write(selected.slot, *document, consent);
  if (!written) return std::unexpected(written.error());
  AdoptSettings(*document);
  if (menu.container) AcceptContainerChanges();
  VS::Menu::Files::dataNotSaved = 1;
  VS::Core::LogInfo(
      "save", "Saved native slot {} generation {} zone {} room {} scene {}",
      selected.slot, document->generation, document->state.location.zone,
      document->state.location.room, document->state.location.scene);
  const auto row = static_cast<std::size_t>(menu.row);
  picker_.summaries[row] = *summary;
  picker_.files[row] = FileInfo{.slot = selected.slot,
                                .status = FileStatus::kValid,
                                .document = std::move(*document),
                                .message = {}};
  return {};
}

std::expected<void, std::string> LiveFileMenuHost::OpenConfirmedContainer() {
  const auto& document = ConfirmedDocument();
  const auto& current = ConfirmedFile();
  auto storage = StorageInventory(document.state.storage);
  if (!storage) return std::unexpected(storage.error());
  stagedStorage = std::move(*storage);
  VS::Input::LiveSettings().container_empty = BankEmpty(*stagedStorage);
  VS::Core::LogInfo("save", "Opened native container in slot {} recovered {}",
                    current.slot, current.status == FileStatus::kRecovered);
  return {};
}

std::expected<void, std::string> LiveFileMenuHost::ResumeConfirmedSelection() {
  const auto& document = ConfirmedDocument();
  const auto& current = ConfirmedFile();
  const auto preparing = std::chrono::steady_clock::now();
  const auto prepared = PrepareResume(document);
  VS::Core::LogDebug("save.perf", "Prepare slot={} total_us={} valid={}",
                     current.slot, MicrosecondsSince(preparing),
                     prepared.has_value());
  if (!prepared) return std::unexpected(prepared.error());
  VS::Core::LogInfo("save",
                    "Prepared native slot {} generation {} recovered {}",
                    current.slot, document.generation,
                    current.status == FileStatus::kRecovered);
  return {};
}

using PickerEntry = file_menu::FileMenuResult (*)(
    file_menu::FileMenuSession&, file_menu::FileMenuHost&, int,
    const file_menu::FileMenuInput&);

int RunPicker(PickerEntry entry, int init, FileMenuLiveResources& picker) {
  const auto buttons = VS::Input::LiveButtons();
  const auto pressed = buttons.pressed;
  const file_menu::FileMenuInput input{
      .accept = (pressed & VS::Input::Circle) != 0,
      .cancel = (pressed & VS::Input::Cross) != 0,
      .up = (buttons.repeat & VS::Input::Up) != 0,
      .down = (buttons.repeat & VS::Input::Down) != 0};
  LiveFileMenuHost host(picker);
  const auto result = entry(picker.session, host, init, input);
  if (picker.session.menu.phase == file_menu::FileMenuPhase::kInactive) {
    picker.status_id.clear();
    ResetNativeFileText(picker.text);
  }
  return static_cast<int>(result);
}

int RunPicker(PickerEntry entry, int init) {
  return RunPicker(entry, init, DefaultPicker());
}

std::expected<Files, std::string> OpenQuickStore() {
  const auto regular = OpenFiles();
  if (!regular) return std::unexpected(regular.error());
  std::error_code error;
  const auto root = std::filesystem::canonical((*regular)->Root(), error);
  if (error) return std::unexpected(error.message());
  const auto path = root / "quick";
  if (std::filesystem::weakly_canonical(path, error) != path || error) {
    return std::unexpected("Quick save folder is redirected or inaccessible");
  }
  return Files::Open(path);
}

void QuickFailure(std::string_view message, std::string_view detail) {
  VS::Core::LogError("save", "Quick file: {}: {}", message, detail);
  Quick() = {.prompt = {message}, .preview = std::nullopt};
  VS::Menu::PlayInvalidSound();
}

std::expected<void, std::string> CommitQuickFile(const QuickFile& quick) {
  if (!quick.preview || !VS::Boot::LiveSessionState().gameplay_active ||
      !EnabledSavePoint()) {
    return std::unexpected("No eligible quick checkpoint");
  }
  auto opened = OpenQuickStore();
  if (!opened) return std::unexpected(opened.error());
  auto current = ReadConfirmedSelection(*opened, *quick.preview);
  if (!current) {
    return std::unexpected("Quick file changed or could not be read: " +
                           current.error().detail);
  }
  if (!quick.save) {
    if (!current->document) return std::unexpected("Missing quick file");
    return PrepareResume(*current->document);
  }
  auto document = BuildDocument(file_menu::FileMenu{.save = true}, *current);
  if (!document) return std::unexpected(document.error());
  using enum VS::Save::WriteConsent;
  const auto consent = current->status == FileStatus::kRecovered
                           ? kReplaceRecovered
                       : current->status == FileStatus::kEmpty ? kCreateOnly
                                                               : kNormal;
  const auto written = opened->Write(current->slot, *document, consent);
  if (!written) return std::unexpected(written.error());
  AdoptSettings(*document);
  VS::Menu::Files::dataNotSaved = 1;
  VS::Core::LogInfo("save", "Quick save generation {} zone {} room {}",
                    document->generation, document->state.location.zone,
                    document->state.location.room);
  return {};
}
}  // namespace

QuickPrompt CurrentQuickPrompt() { return Quick().prompt; }

void CancelQuickFile() {
  auto& quick = Quick();
  quick.prompt = {};
  quick.preview.reset();
}

void BeginQuickFile(bool save) {
  auto opened = OpenQuickStore();
  if (!opened) return QuickFailure("$QUICK FILE UNAVAILABLE", opened.error());
  auto info = opened->Inspect(0);
  if (!info) return QuickFailure("$QUICK FILE READ FAILED", info.error());
  if (info->status == FileStatus::kInvalid) {
    return QuickFailure("$INVALID QUICK FILE", info->message);
  }
  if (!save && !info->document) {
    CancelQuickFile();
    Quick().prompt.message = "$NO QUICK SAVE";
    VS::Core::LogInfo("save", "No quick file or backup");
    VS::Menu::PlayInvalidSound();
    return;
  }
  const bool recovered = info->status == FileStatus::kRecovered;
  const auto text =
      save ? (recovered ? "$REPLACE DAMAGED QUICK SAVE?"
                        : "$SAVE TO QUICK FILE?")
           : (recovered ? "$LOAD QUICK BACKUP?" : "$LOAD QUICK SAVE?");
  Quick() = {.prompt = {text, true, false, !save},
             .save = save,
             .preview = std::move(*info)};
  VS::Menu::PlaySelectSound();
}

QuickResult UpdateQuickFile(bool eligible) {
  auto& quick = Quick();
  const auto pressed = VS::Input::LiveButtons().pressed;
  if ((pressed & VS::Input::Cross) ||
      ((pressed & VS::Input::Circle) && !quick.prompt.yes)) {
    CancelQuickFile();
    VS::Menu::PlayLeaveSound();
    return QuickResult::kClosed;
  }
  if (!quick.prompt.confirming) return QuickResult::kWaiting;
  if (!eligible) {
    QuickFailure("$SAVE POINT UNAVAILABLE", "Eligibility changed");
  } else if (pressed & VS::Input::Circle) {
    if (auto result = CommitQuickFile(quick); !result) {
      QuickFailure(quick.save ? "$QUICK SAVE FAILED" : "$QUICK LOAD FAILED",
                   result.error());
    } else if (!quick.save) {
      CancelQuickFile();
      VS::Core::LogInfo("save", "Quick load prepared");
      return QuickResult::kResume;
    } else {
      quick = {.prompt = {"$QUICK SAVE COMPLETE"}, .preview = std::nullopt};
      VS::Audio::LivePlaySfxCentered(kMenuChannelGroup,
                                     kFileOperationCompleteSound);
    }
  } else if (pressed & (VS::Input::Up | VS::Input::Down)) {
    quick.prompt.yes = !quick.prompt.yes;
    VS::Menu::PlayChangeSound();
  }
  return QuickResult::kWaiting;
}

bool EnabledSavePoint() {
  return VS::Field::LiveCurrentSavePointId() != 0 &&
         !VS::State::stateFlags.save_disabled;
}

int InitialTitleSelection() {
  const auto opened = OpenFiles();
  if (!opened) {
    VS::Core::LogError("save", "Cannot inspect native saves: {}",
                       opened.error());
    // Focus Continue so its picker can display the actual storage failure.
    return 1;
  }
  const auto present = (*opened)->AnyFiles();
  if (!present) {
    VS::Core::LogError("save", "Cannot inspect native saves: {}",
                       present.error());
    return 1;
  }
  return *present ? 1 : 0;
}

void ConfigureDirectory(std::filesystem::path root) {
  if (ResumePending()) {
    throw std::logic_error("Cannot change save directory during resume");
  }
  ResetFileMenuSession();
  files.reset();
  directory = std::move(root);
}

void ResetFileMenuSession() {
  CancelQuickFile();
  CancelContainerSession();
  ResetFileMenuSession(DefaultPicker());
  stagedStorage.reset();
  stagedClear.reset();
  ClearError().clear();
}

void ResetFileMenuSession(FileMenuLiveResources& resources) {
  resources.session = {};
  ForgetPicker(resources);
  resources.status_id.clear();
  ResetNativeFileText(resources.text);
  resources.files_state = nullptr;
}

std::optional<NativeFileScreen> FileMenuPresentation() {
  return FileMenuPresentation(DefaultPicker());
}

std::optional<NativeFileScreen> FileMenuPresentation(
    const FileMenuLiveResources& picker) {
  const auto& menu = picker.session.menu;
  if (menu.phase == file_menu::FileMenuPhase::kInactive) return std::nullopt;
  return NativeFileScreen{
      .title = menu.screen == FileMenuScreen::kTitle,
      .save = menu.save,
      .select_container = menu.select_container,
      .files = menu.ready ? std::span<const FileInfo>(picker.files)
                          : std::span<const FileInfo>{},
      .summaries = picker.summaries,
      .selected_row = menu.row,
      .confirmation = menu.phase == file_menu::FileMenuPhase::kConfirm,
      .affirmative = menu.affirmative};
}

void ShutdownFileMenus() {
  CancelResume();
  ResetFileMenuSession();
  files.reset();
  directory.reset();
}

int SelectContainer(int init) {
  return RunPicker(VS::Menu::Files::UpdateContainerMenu, init);
}

int SelectContainer(int init, FileMenuLiveResources& resources) {
  return RunPicker(VS::Menu::Files::UpdateContainerMenu, init, resources);
}

void DrawFileOverlay(bool title) {
  const auto screen = FileMenuPresentation();
  if (screen && screen->title == title) {
    DrawNativeFileScreen(*screen, DefaultPicker().text);
  }
}

void DrawFileOverlay(FileMenuLiveResources& resources, bool title) {
  const auto screen = FileMenuPresentation(resources);
  if (!screen || screen->title != title) return;
  if (resources.files_state != nullptr) {
    DrawNativeFileScreen(*screen, *resources.files_state, resources.text);
  } else {
    DrawNativeFileScreen(*screen, resources.text);
  }
}

VS::Items::InventoryModel& ContainerInventory() {
  if (!stagedStorage) {
    VS::Core::LogError("save",
                       "Container access without a selected native file");
    std::abort();
  }
  return *stagedStorage;
}

void ReleaseContainer() { stagedStorage.reset(); }

void StageClearGame(const VS::Boot::ClearSaveOffer& offer) {
  stagedClear.reset();
  ClearError().clear();
  auto document = CaptureClearGame(offer);
  if (!document) {
    ClearError() = document.error();
    VS::Core::LogError("save", "Cannot stage ending clear save: {}",
                       document.error());
    return;
  }
  stagedClear = std::move(*document);
  VS::Core::LogInfo("save", "Staged original ending clear save");
}
}  // namespace VS::Game::Save

namespace VS::Menu {
// F02764 _showSaveMenu, MENU/MENU7.PRG/260.c:2673.
int UpdateLiveDataSaveMenu(int init_state) {
  return VS::Game::Save::RunPicker(Files::UpdateDataSaveMenu, init_state);
}
int UpdateLiveDataSaveMenu(int init_state,
                           VS::Game::Save::FileMenuLiveResources& resources) {
  return VS::Game::Save::RunPicker(Files::UpdateDataSaveMenu, init_state,
                                   resources);
}
// F02767 _loadFileMenu, MENU/MENU7.PRG/260.c:3187.
int UpdateLiveDataLoadMenu(int init_fadeout) {
  return VS::Game::Save::RunPicker(Files::UpdateDataLoadMenu, init_fadeout);
}
int UpdateLiveDataLoadMenu(int init_fadeout,
                           VS::Game::Save::FileMenuLiveResources& resources) {
  return VS::Game::Save::RunPicker(Files::UpdateDataLoadMenu, init_fadeout,
                                   resources);
}
// F03628 _loadFileMenu, TITLE/TITLE.PRG/22C.c:2213.
int UpdateLiveLoadMenu(int init_fadeout) {
  return VS::Game::Save::RunPicker(Files::UpdateLoadMenu, init_fadeout);
}
int UpdateLiveLoadMenu(int init_fadeout,
                       VS::Game::Save::FileMenuLiveResources& resources) {
  return VS::Game::Save::RunPicker(Files::UpdateLoadMenu, init_fadeout,
                                   resources);
}
// F03634 _showSaveMenu, TITLE/TITLE.PRG/22C.c:2880; clear-save gate only.
int UpdateLiveSaveMenu(int init_state) {
  return VS::Game::Save::RunPicker(Files::UpdateSaveMenu, init_state);
}
int UpdateLiveSaveMenu(int init_state,
                       VS::Game::Save::FileMenuLiveResources& resources) {
  return VS::Game::Save::RunPicker(Files::UpdateSaveMenu, init_state,
                                   resources);
}
std::string_view LiveFileMenuStatusId() {
  return VS::Game::Save::DefaultPicker().status_id;
}
}  // namespace VS::Menu
