// Hand-maintained (tools/port/owned.csv).
#include "Menu/FilesLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include "Audio/MusicLive.hpp"
#include "Audio/SfxLive.hpp"
#include "Audio/SoundBanksLive.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/MenuImages.hpp"
#include "Content/SaveScreenAssets.hpp"
#include "Core/Log.hpp"
#include "Core/RandomLive.hpp"
#include "Field/ChestInteractionsLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/RoomRenderingLive.hpp"
#include "Input/ControllerLive.hpp"
#include "Input/Settings.hpp"
#include "Items/ItemRecords.hpp"
#include "Menu/FileDisplayArt.hpp"
#include "Menu/Files.hpp"
#include "Menu/FilesLiveState.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/ItemRowsLiveHost.hpp"
#include "Menu/Framework/TextBoxes.hpp"
#include "Menu/Sounds.hpp"
#include "Menu/TextBox.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Menu/TextBoxTextLive.hpp"
#include "Render/DisplayControlLive.hpp"
#include "Render/EncodedTextLive.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldText.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/ImmediateDisplay.hpp"
#include "Render/InterfaceArt.hpp"
#include "Save/FileMenuLive.hpp"
#include "Save/MemoryCard/GameFilesLive.hpp"
#include "Save/MemoryCard/SaveImage.hpp"
#include "Save/MenuAssetsLive.hpp"
#include "Save/NativeMenu.hpp"
#include "State/PlayTime.hpp"
#include "State/StateFlags.hpp"
#include "Title/SaveFiles.hpp"

// decomp: _containerStrings (_containerStrings@src/MENU/MENU7.PRG/260.c)
// decomp: _dataNotSaved (_dataNotSaved@src/MENU/MENU7.PRG/260.c)
char VS::Menu::Files::dataNotSaved;
// decomp: _fileProgressCounter (_fileProgressCounter@src/MENU/MENU7.PRG/260.c)
int VS::Menu::Files::fileProgressCounter;
// decomp: _memoryCardMessage (_memoryCardMessage@src/MENU/MENU7.PRG/260.c)
std::optional<std::uint16_t> VS::Menu::Files::memoryCardMessage;
// decomp: _selectCursorXy (_selectCursorXy@src/MENU/MENU7.PRG/260.c)
int VS::Menu::Files::selectCursorXy;
// decomp: _textTable (_textTable@src/MENU/MENU7.PRG/260.c)
const VS::Content::CardMessages* VS::Menu::Files::dataMessages;
// decomp: _frameBuf (_frameBuf@src/TITLE/TITLE.PRG/22C.c)
char VS::Menu::Files::frameBuf;

namespace VS::Menu::Files {
namespace {
constexpr int kCompactTextSlot = -5;
// The information text box (textBoxes[7]).
constexpr std::size_t kInformationTextBox = 7;
// vs_main_playSfxDefault's interface random draw.
constexpr std::int32_t kInterfaceRandomBits = 15;

State filesState{};

void Warn(std::string_view what) {
  VS::Core::LogWarn("menu.files", "{}", what);
}

void SubmitLive(const Render::DrawPolygon& draw) {
  if (!Render::DrawImmediate(std::span(&draw, 1))) {
    Warn("file menu draw without a waiting picture");
  }
}

std::span<const std::uint16_t> FileAdvances() {
  const auto widths = VS::Save::MemoryCard::LiveFileGlyphAdvances();
  if (widths.empty()) Warn("file text has no active font");
  return widths;
}

class LiveImmediateTarget final : public TextTarget {
 public:
  std::span<const std::uint16_t> GlyphAdvances() const override {
    return FileAdvances();
  }
  void Submit(const Render::DrawPolygon& draw) override { SubmitLive(draw); }
  void Sprite(const FileSprite& sprite) override { DrawLiveSprite(sprite); }
};

std::span<const Content::CardMessage> LoadedMessages(
    const Content::CardMessages* messages) {
  if (!messages) return {};
  return *messages;
}

const Content::CardMessage* CurrentMessage(CardHost& host,
                                           std::optional<std::uint16_t> entry) {
  if (!entry) return nullptr;
  const auto messages = host.Messages();
  if (*entry >= messages.size()) {
    host.Refuse(std::format("memory-card message {} unavailable", *entry));
    return nullptr;
  }
  return &messages[*entry];
}

VS::Save::CardFileInfoRecord* SummaryRecord(int slot) {
  return VS::Save::MemoryCard::LiveCardSummary(slot);
}

// The native drawing half of the data and game-over screens.
class LiveGpuHost : public Host {
 public:
  std::span<const std::uint16_t> GlyphAdvances() const override {
    return FileAdvances();
  }
  explicit LiveGpuHost(
      VS::Game::Save::FileMenuLiveResources* file_menu_resources = nullptr)
      : file_menu_resources_(file_menu_resources) {}

  void Submit(const Render::DrawPolygon& draw) override { SubmitLive(draw); }
  void Sprite(const FileSprite& sprite) override { DrawLiveSprite(sprite); }
  void Refuse(std::string_view what) override { Warn(what); }
  void GameOverOverlay(std::span<const Render::DrawPolygon> draws) override {
    if (!Render::SubmitFieldOverlay(Render::OverlayLayer::kMenuFront, draws)) {
      Refuse("Game Over overlay has no field layer or capacity");
    }
  }
  void DrawFileOverlay() override {
    if (file_menu_resources_ != nullptr) {
      VS::Game::Save::DrawFileOverlay(*file_menu_resources_, false);
    } else {
      VS::Game::Save::DrawFileOverlay(false);
    }
  }
  void DrawCompactText(std::string_view text, std::uint32_t position) override {
    const auto layer = Render::SceneOverlayLayer(kCompactTextSlot);
    const auto* field = Render::LiveFieldText();
    const auto* font = Render::LiveCompactFont();
    if (!layer || !field || !font ||
        !Render::SubmitCompactText(field->Art(), *layer, *font, text,
                                   static_cast<std::int32_t>(position),
                                   Render::kInterfaceNeutralTint)) {
      Refuse("play time text requires field art, font and capacity");
    }
  }
  std::uint32_t InterfaceRandomBits() override {
    return Core::NextLiveInterfaceRandomBits(kInterfaceRandomBits);
  }
  void SetDisplayMask(bool shown) override {
    if (shown) {
      Render::ShowLiveDisplay();
    } else {
      Render::HideLiveDisplay();
    }
  }
  void ClearScreen() override {
    if (auto* field = Render::LiveFieldText()) field->Reset();
  }

 private:
  VS::Game::Save::FileMenuLiveResources* file_menu_resources_ = nullptr;
};

// The memory card and save summaries, with legacy scalars or owned state.
class LiveCardHost : public LiveGpuHost {
 public:
  explicit LiveCardHost(
      VS::Game::Save::FileMenuLiveResources* file_menu_resources = nullptr,
      State* owned_state = nullptr)
      : LiveGpuHost(file_menu_resources),
        owned_state_(owned_state != nullptr
                         ? owned_state
                         : (file_menu_resources != nullptr
                                ? file_menu_resources->files_state
                                : nullptr)) {}

  std::span<const Content::CardMessage> Messages() override {
    return LoadedMessages(dataMessages);
  }
  void SetCardMessage(std::optional<std::uint16_t> entry) override {
    auto& selected = owned_state_ ? owned_state_->memory_card_message_entry
                                  : memoryCardMessage;
    selected = CurrentMessage(*this, entry) ? entry : std::nullopt;
  }
  int AdvanceCardReadiness(int port) override {
    return VS::Save::MemoryCard::AdvanceLiveCardReadiness(port);
  }
  int ScanSaveDirectory(int port) override {
    return VS::Save::MemoryCard::ScanLiveSaveDirectory(port);
  }
  int FindMatchingSaveSlot() override {
    return VS::Save::MemoryCard::FindLiveMatchingSaveSlot();
  }
  Framework::Buttons Input() override { return Framework::LiveButtons(); }
  bool CardMessageIs(std::uint16_t entry) override {
    const auto selected = owned_state_ ? owned_state_->memory_card_message_entry
                                       : memoryCardMessage;
    return selected == entry && entry < Messages().size();
  }
  const Content::CardMessage* CardMessage() override {
    return CurrentMessage(*this, owned_state_
                                     ? owned_state_->memory_card_message_entry
                                     : memoryCardMessage);
  }
  std::int32_t CursorPosition() override {
    return owned_state_ != nullptr ? owned_state_->cursor_position
                                   : selectCursorXy;
  }
  void SetCursorPosition(std::int32_t position) override {
    if (owned_state_ != nullptr) {
      owned_state_->cursor_position = position;
    } else {
      selectCursorXy = position;
    }
  }
  std::uint8_t DataNotSaved() override {
    if (owned_state_ != nullptr) return owned_state_->data_not_saved;
    return static_cast<std::uint8_t>(dataNotSaved);
  }
  void SetDataNotSaved(std::uint8_t not_saved) override {
    if (owned_state_ != nullptr) {
      owned_state_->data_not_saved = not_saved;
    } else {
      dataNotSaved = static_cast<char>(not_saved);
    }
  }
  std::int32_t ProgressCounter() override {
    return owned_state_ != nullptr ? owned_state_->file_progress_counter
                                   : fileProgressCounter;
  }
  void SetProgressCounter(std::int32_t counter) override {
    if (owned_state_ != nullptr) {
      owned_state_->file_progress_counter = counter;
    } else {
      fileProgressCounter = counter;
    }
  }
  TransferProgress Transfer() override {
    if (owned_state_ != nullptr) return owned_state_->transfer_progress;
    return {.position = VS::Title::transferProgressPosition,
            .previous = VS::Title::previousTransferProgress,
            .target = VS::Title::transferProgressTarget,
            .error_offset = static_cast<std::uint8_t>(
                VS::Save::MemoryCard::LiveTransferErrorOffset())};
  }
  void SetTransferTarget(std::uint16_t target) override {
    if (owned_state_ != nullptr) {
      owned_state_->transfer_progress.target = target;
    } else {
      VS::Title::transferProgressTarget = target;
    }
  }

  SlotSummary Summary(int slot) override {
    const VS::Save::CardFileInfoRecord* const record = SummaryRecord(slot);
    if (record == nullptr) {
      return {};
    }
    const VS::Save::SaveFileStats& stats = record->summary.stats;
    return {
        .status = static_cast<std::uint32_t>(record->summary.base.slot_state),
        .hours = stats.game_time.hours,
        .minutes = stats.game_time.minutes,
        .seconds = stats.game_time.seconds,
        .save_count = stats.cumulative_save_count,
        .current_hp = stats.current_hp,
        .max_hp = stats.max_hp,
        .current_mp = stats.current_mp,
        .max_mp = stats.max_mp,
        .save_location = static_cast<std::uint8_t>(stats.save_location),
        .clear_count = static_cast<std::uint8_t>(stats.clear_count),
        .map_completion = static_cast<std::uint8_t>(stats.map_completion)};
  }
  void ZeroSummary(int slot) override {
    VS::Save::CardFileInfoRecord* const record = SummaryRecord(slot);
    if (record == nullptr) {
      Refuse("cleared save summary outside the loaded summaries");
      return;
    }
    std::memset(record, 0, sizeof *record);
  }
  void SetSummaryStatus(int slot, std::uint32_t status) override {
    VS::Save::CardFileInfoRecord* const record = SummaryRecord(slot);
    if (record == nullptr) {
      Refuse("save summary status outside the loaded summaries");
      return;
    }
    record->summary.base.slot_state =
        static_cast<VS::Save::CardFileSlotStatus>(status);
  }
  void LoadWrittenSummary(int slot) override {
    if (!VS::Save::MemoryCard::LoadLiveWrittenSummary(slot)) {
      Refuse("written save summary without the loaded save workspace");
    }
  }
  void ClearCardDirectory() override {
    VS::Save::MemoryCard::ClearLiveCardDirectory();
  }
  int NewestSaveSlot() override {
    return VS::Save::MemoryCard::NewestLiveSaveSlot();
  }
  int CreateSaveFile(int port, int file) override {
    return VS::Save::MemoryCard::CreateLiveSaveFile(port, file);
  }
  int FormatCard(int channel) override {
    return VS::Legacy::_card_format(channel);
  }
  int WriteSaveStep(int request) override {
    return VS::Save::MemoryCard::WriteLiveSaveStep(request);
  }
  int ReadSaveStep(int request) override {
    return VS::Save::MemoryCard::ReadLiveSaveStep(request);
  }
  int ValidateAndApplyLoadedSave(int apply) override {
    return VS::Save::MemoryCard::ValidateAndApplyLiveLoadedSave(apply);
  }
  void PackageGameSave(int slot) override {
    VS::Save::MemoryCard::PackageLiveGameSave(slot);
  }
  void StashSaveImage() override { MoveSaveImage(2, 1); }
  void RestoreSaveImage() override { MoveSaveImage(1, 2); }
  VS::Input::Settings& Settings() override { return Input::LiveSettings(); }
  void ClearDoorEntered() override { VS::State::stateFlags.door_entered = 0; }
  std::uint32_t PlayTime() override {
    return VS::State::PackPlayTime(VS::State::playTime);
  }
  void SetPlayTime(std::uint32_t time) override {
    VS::State::playTime = VS::State::UnpackPlayTime(time);
  }

 private:
  State* owned_state_ = nullptr;
  void MoveSaveImage(std::size_t to, std::size_t from) {
    if (!VS::Save::MemoryCard::MoveLiveSaveImage(to, from)) {
      Refuse("save image copy without the loaded save workspace");
    }
  }
};

// The menu framework, the boot transitions and the game-over image. With a
// framework context the host acts on the context's State; without one it uses
// the Live entries.
class LiveHost : public LiveCardHost {
 public:
  explicit LiveHost(
      VS::Game::Save::FileMenuLiveResources* file_menu_resources = nullptr,
      State* owned_state = nullptr, Framework::Context* framework = nullptr)
      : LiveCardHost(file_menu_resources, owned_state),
        file_menu_resources_(file_menu_resources),
        framework_(framework) {}

  void PlaySound(MenuSound sound) override { PlayMenuSound(sound); }
  void PlaySoundEffect(int effect) override {
    Audio::LivePlaySfxCentered(kMenuSoundChannelGroup, effect);
  }
  Framework::MenuRow* SetContainerChoice(
      const Framework::RowPlacement& placement, std::string_view id) override {
    Framework::LiveItemRowsHost rows(framework_);
    return rows.SetMenuItemLabel(placement, id);
  }
  Framework::MenuRow& MenuItem(int row) override {
    if (framework_ != nullptr) {
      return Framework::MenuItem(*framework_, row);
    }
    return Framework::LiveMenuRow(row);
  }
  bool RowsIdle() override {
    if (framework_ != nullptr) {
      return Framework::AreMenuRowsIdle(*framework_);
    }
    return Framework::AreLiveMenuRowsIdle() != 0;
  }
  void ClearMenuExcept(int row) override {
    if (framework_ != nullptr) {
      Framework::ClearMenuExcept(*framework_, row);
      return;
    }
    Framework::ClearLiveMenuExcept(row);
  }
  int DrawMainMenuCursor(int step, int position) override {
    if (framework_ != nullptr) {
      return Framework::DrawMainMenuCursor(*framework_, step, position);
    }
    return Framework::DrawLiveMainMenuCursor(step, position);
  }
  void CreateMenuRows(std::span<const Framework::RowText> strings,
                      std::span<int> row_types, int row_info) override {
    if (strings.size() != row_types.size()) {
      Refuse("data menu rows do not pair a name and a description each");
      return;
    }
    const auto publish = [&](Framework::Context& ctx) {
      Framework::CreateMenuRows(ctx, static_cast<int>(row_types.size()),
                                row_info, strings, row_types);
    };
    if (framework_ != nullptr) {
      publish(*framework_);
      return;
    }
    Framework::WithLiveContext(publish);
  }
  int SelectedRow() override {
    if (framework_ != nullptr) {
      return Framework::GetSelectedRow(*framework_);
    }
    return Framework::LiveSelectedRow();
  }
  int HighlightedRow() override {
    if (framework_ != nullptr) {
      return Framework::HighlightedRow(*framework_);
    }
    return Framework::LiveHighlightedRow();
  }
  void ClearCommandLabel() override {
    if (framework_ != nullptr) {
      Framework::SetCommandLabel(*framework_, Framework::MenuCommand::kNone);
      return;
    }
    Framework::SetLiveCommandLabel(Framework::MenuCommand::kNone);
  }
  void DismissInformationBox() override {
    if (framework_ != nullptr) {
      Framework::DismissInformationBox(*framework_);
      return;
    }
    Framework::DismissLiveInformationBox();
  }
  void SetBackgroundFade(int fade) override {
    if (framework_ != nullptr) {
      Framework::SetBackgroundFade(*framework_, fade);
      return;
    }
    Framework::SetLiveBackgroundFade(fade);
  }
  int BackgroundFadeStep() override {
    if (framework_ != nullptr) {
      return framework_->state.main_menu.background_fade_step;
    }
    return VS::Menu::Framework::SessionState().main_menu.background_fade_step;
  }
  void InitInformationBox(Framework::InformationHeader header) override {
    VS::Menu::InitLiveInformationTextBox(header);
  }
  void SetInformationBoxState(int state) override {
    textBoxes[kInformationTextBox].state = static_cast<std::int16_t>(state);
  }
  void SetInformationMessage(std::uint16_t entry) override {
    const auto* message = CurrentMessage(*this, entry);
    if (!message) return;
    if (auto shown = ShowLiveInformationText(Content::kCardTextIds.at(entry),
                                             message->text);
        !shown) {
      Refuse(shown.error());
    }
  }
  int CurrentSavePointId() override {
    return VS::Field::LiveCurrentSavePointId();
  }
  int SaveLocationId() override {
    if (framework_ != nullptr) {
      return framework_->state.save_location_id;
    }
    return VS::Menu::Framework::SessionState().save_location_id;
  }
  void SetSaveLocationId(int id) override {
    if (framework_ != nullptr) {
      framework_->state.save_location_id = static_cast<std::uint8_t>(id);
      return;
    }
    VS::Menu::Framework::SessionState().save_location_id =
        static_cast<std::uint8_t>(id);
  }
  GameFlags Flags() override {
    const VS::State::StateFlags& flags = VS::State::stateFlags;
    return {.save_disabled = static_cast<std::uint8_t>(flags.save_disabled),
            .intro_state = static_cast<std::uint8_t>(flags.intro_state),
            .clear_count = static_cast<std::uint8_t>(flags.clear_count),
            .difficulty = static_cast<std::uint8_t>(flags.difficulty)};
  }
  void SetGameOver(bool game_over) override {
    VS::State::stateFlags.game_over = game_over ? 1 : 0;
  }
  void SetDifficulty(std::uint8_t difficulty) override {
    VS::State::stateFlags.difficulty = static_cast<char>(difficulty);
  }
  std::uint8_t CursorMemory() override {
    return static_cast<std::uint8_t>(VS::Input::LiveSettings().cursor_memory);
  }
  void SetCursorMemory(std::uint8_t memory) override {
    VS::Input::LiveSettings().cursor_memory = static_cast<char>(memory);
  }
  Input::SoundOutput CurrentSoundOutput() override {
    return Input::LiveDeviceSettings().sound_output;
  }

  int UpdateDataSaveMenu(int init) override {
    if (file_menu_resources_ != nullptr) {
      return VS::Menu::UpdateLiveDataSaveMenu(init, *file_menu_resources_);
    }
    return VS::Menu::UpdateLiveDataSaveMenu(init);
  }
  int UpdateDataLoadMenu(int init) override {
    if (file_menu_resources_ != nullptr) {
      return VS::Menu::UpdateLiveDataLoadMenu(init, *file_menu_resources_);
    }
    return VS::Menu::UpdateLiveDataLoadMenu(init);
  }
  int StepMenuResources(int init) override {
    return VS::Save::MemoryCard::StepLiveMenuResources(init);
  }
  void ReleaseMenuResources() override {
    VS::Save::MemoryCard::ReleaseLiveMenuResources();
  }
  void EnterBattle() override { Boot::EnterBattleLive(); }
  void ResetToTitle() override { Boot::ResetToTitleLive(); }
  void SetFieldRendering(bool enabled) override {
    VS::Field::LiveSetFieldRenderingEnabled(enabled ? 1 : 0);
  }
  void FreeMusicSlot(int slot) override { Audio::LiveFreeMusicSlot(slot); }
  void FadeMusicSlotVolume(int slot, int volume, int frames) override {
    Audio::LiveFadeMusicSlotVolume(slot, volume, frames);
  }
  void SetSoundOutput(Input::SoundOutput output) override {
    Audio::LiveSetSoundOutput(output);
  }
  VS::Save::MemoryCard::IntroSnapshotResult LoadIntroSnapshotStep(
      int action) override {
    return VS::Save::MemoryCard::LoadLiveIntroSnapshotStep(action);
  }
  void SetCurrentMenu(int menu) override {
    if (framework_ != nullptr) {
      framework_->state.control.current_menu = static_cast<std::uint8_t>(menu);
      return;
    }
    VS::Menu::Framework::SessionState().control.current_menu =
        static_cast<std::uint8_t>(menu);
  }

  std::expected<Content::NativeImage, std::string> LoadGameOverImage()
      override {
    return Content::LoadLiveMenuImage(Content::kGameOverImage);
  }

 private:
  VS::Game::Save::FileMenuLiveResources* file_menu_resources_ = nullptr;
  Framework::Context* framework_ = nullptr;
};

// TITLE.PRG's message selection and card check for either title host.
template <typename Base>
class TitleCardMessages : public Base {
 public:
  std::span<const Content::CardMessage> Messages() override {
    return LoadedMessages(VS::Title::fileMessages);
  }
  void SetCardMessage(std::optional<std::uint16_t> entry) override {
    VS::Title::memoryCardMessage =
        CurrentMessage(*this, entry) ? entry : std::nullopt;
  }
  int AdvanceCardReadiness(int port) override {
    return VS::Save::MemoryCard::AdvanceLiveTitleCardReadiness(port);
  }
};

// The same screens over TITLE.PRG's copies (22C.c) of the message, cursor,
// unsaved-data and progress variables, its card check and its file overlay;
// the summaries, the card driver and the 0x7E sound group are shared.
class TitleFilesLiveHost final : public TitleCardMessages<LiveHost> {
 public:
  explicit TitleFilesLiveHost(
      VS::Game::Save::FileMenuLiveResources* file_menu_resources = nullptr)
      : file_menu_resources_(file_menu_resources) {}

  bool CardMessageIs(std::uint16_t entry) override {
    return VS::Title::memoryCardMessage == entry && entry < Messages().size();
  }
  const Content::CardMessage* CardMessage() override {
    return CurrentMessage(*this, VS::Title::memoryCardMessage);
  }
  std::int32_t CursorPosition() override {
    return VS::Title::selectionCursorPosition;
  }
  void SetCursorPosition(std::int32_t position) override {
    VS::Title::selectionCursorPosition = position;
  }
  std::uint8_t DataNotSaved() override { return VS::Title::hasUnsavedData; }
  void SetDataNotSaved(std::uint8_t not_saved) override {
    VS::Title::hasUnsavedData = not_saved;
  }
  std::int32_t ProgressCounter() override {
    return VS::Title::transferProgressCounter;
  }
  void SetProgressCounter(std::int32_t counter) override {
    VS::Title::transferProgressCounter = counter;
  }
  void DrawFileOverlay() override {
    if (file_menu_resources_ == nullptr) {
      VS::Game::Save::DrawFileOverlay(true);
    } else {
      VS::Game::Save::DrawFileOverlay(*file_menu_resources_, true);
    }
  }

 private:
  VS::Game::Save::FileMenuLiveResources* file_menu_resources_;
};

// Legacy calls import globals into titleState on each call; owned screen entry
// imports them into its State. Both paths mirror changes back for copied code.
State titleState{};

void LoadTitleState(State& state) {
  std::ranges::copy(VS::Title::fileMenuElements, state.elements.begin());
  state.is_saving = VS::Title::isSaving != 0;
  state.container_data_empty = VS::Title::isContainerDataEmpty != 0;
  state.backup_main_setting = VS::Title::savedMainMenuSetting;
  state.screen_fade = VS::Title::fileMenuScreenFade;
  state.cursor_color = VS::Title::selectionCursorColor;
}

void StoreTitleState(const State& state) {
  std::ranges::copy(state.elements, std::begin(VS::Title::fileMenuElements));
  VS::Title::isSaving = state.is_saving ? 1 : 0;
  VS::Title::isContainerDataEmpty = state.container_data_empty ? 1 : 0;
  VS::Title::savedMainMenuSetting = state.backup_main_setting;
  VS::Title::fileMenuScreenFade = state.screen_fade;
  VS::Title::selectionCursorColor = state.cursor_color;
}

class TitleStateBinding {
 public:
  TitleStateBinding(State& state, bool load_from_live) : state_(state) {
    if (load_from_live) {
      LoadTitleState(state_);
    }
  }
  ~TitleStateBinding() { StoreTitleState(state_); }
  TitleStateBinding(const TitleStateBinding&) = delete;
  TitleStateBinding& operator=(const TitleStateBinding&) = delete;
  TitleStateBinding(TitleStateBinding&&) = delete;
  TitleStateBinding& operator=(TitleStateBinding&&) = delete;

 private:
  State& state_;
};

template <typename Function>
auto WithLiveTitleContext(
    State& state, VS::Game::Save::FileMenuLiveResources* file_menu_resources,
    bool load_from_live, Function&& function) {
  TitleFilesLiveHost host(file_menu_resources);
  const TitleStateBinding binding(state, load_from_live);
  Context context{.state = state, .host = host};
  return function(context);
}

template <typename Function>
auto WithLiveTitleContext(Function&& function) {
  return WithLiveTitleContext(titleState, nullptr, true, function);
}

template <typename Function>
auto WithLiveTitleContext(
    VS::Game::Save::FileMenuLiveResources* file_menu_resources,
    Function&& function) {
  return WithLiveTitleContext(titleState, file_menu_resources, true, function);
}

// TITLE.PRG's save search, display and clear-save reminder. The reminder's
// options are elements of the title file screen's owned State (#555).
class TitleLiveHost final : public TitleCardMessages<TitleHost> {
 public:
  TitleLiveHost() = default;
  TitleLiveHost(State& screen,
                VS::Game::Save::FileMenuLiveResources& file_menu_resources)
      : screen_(&screen), file_menu_resources_(&file_menu_resources) {}

  void Submit(const Render::DrawPolygon& draw) override { SubmitLive(draw); }
  void Sprite(const FileSprite& sprite) override { DrawLiveSprite(sprite); }
  void Refuse(std::string_view what) override { Warn(what); }
  int ScanSaveDirectory(int port) override {
    return VS::Save::MemoryCard::ScanLiveSaveDirectory(port);
  }
  int FindMatchingSaveSlot() override {
    return VS::Save::MemoryCard::FindLiveMatchingSaveSlot();
  }
  Framework::Buttons Input() override { return Framework::LiveButtons(); }

  std::uint8_t FrameBuffer() override {
    return static_cast<std::uint8_t>(frameBuf);
  }
  void SetFrameBuffer(std::uint8_t buffer) override {
    frameBuf = static_cast<char>(buffer);
  }
  void BeginDisplay() override { Render::BeginImmediateDisplay(); }
  void SwapDisplay() override { Render::SwapImmediateDisplay(); }
  void InitializeElement(int id, std::uint32_t position, std::uint32_t size,
                         std::uint16_t entry) override {
    const auto* message = CurrentMessage(*this, entry);
    const bool initialized =
        screen_ != nullptr && message &&
        WithLiveTitleContext(
            *screen_, file_menu_resources_, false, [&](Context& context) {
              return Files::InitializeElement(context, id, position, size,
                                              message->text) != nullptr;
            });
    if (!initialized) {
      Refuse("title reminder element without its text or slot");
    }
  }
  void AnimateElement(int id, ElementState state,
                      std::int16_t target) override {
    Element* const element = ScreenElement(id);
    if (element == nullptr) {
      Refuse("title reminder element outside the table");
      return;
    }
    element->state = static_cast<std::uint8_t>(state);
    element->target = target;
  }
  void SetElementSelected(int id, bool selected) override {
    Element* const element = ScreenElement(id);
    if (element == nullptr) {
      Refuse("title reminder element outside the table");
      return;
    }
    element->selected = selected ? 1 : 0;
  }
  bool AnimationsComplete() override {
    return screen_ == nullptr || AreAnimationsComplete(*screen_);
  }
  void SetCursorPosition(std::int32_t position) override {
    VS::Title::selectionCursorPosition = position;
  }
  // TITLE.PRG's _playMenuSelectSfx, _playMenuLeaveSfx and
  // _playMenuChangeSfx play the same 0x7E effects.
  void PlaySound(MenuSound sound) override { PlayMenuSound(sound); }
  void PlaySoundEffect(int effect) override {
    Audio::LivePlaySfxCentered(kMenuSoundChannelGroup, effect);
  }

 private:
  Element* ScreenElement(int id) {
    if (screen_ == nullptr || id < 0 || id >= static_cast<int>(kElementCount)) {
      return nullptr;
    }
    return &screen_->elements[static_cast<std::size_t>(id)];
  }

  State* screen_ = nullptr;
  VS::Game::Save::FileMenuLiveResources* file_menu_resources_ = nullptr;
};

template <typename Function>
auto WithLiveContext(Function&& function) {
  LiveHost host;
  Context context{.state = filesState, .host = host};
  return function(context);
}
}  // namespace

int UpdateLiveDataMenu(Framework::Context& framework, DataMenuScreen& screen,
                       State& state,
                       VS::Game::Save::FileMenuLiveResources& resources) {
  resources.files_state = &state;
  LiveHost host(&resources, nullptr, &framework);
  Context context{.state = state, .host = host};
  return UpdateDataMenu(context, screen);
}

int UpdateLiveGameOver(
    Framework::Context& framework, GameOverScreen& screen, State& state,
    VS::Game::Save::FileMenuLiveResources& file_menu_resources) {
  file_menu_resources.files_state = &state;
  LiveHost host(&file_menu_resources, &state, &framework);
  Context context{.state = state, .host = host};
  return UpdateGameOver(context, screen);
}

int UpdateLiveContainerConfirmation(int init) {
  return WithLiveContext([init](Context& context) {
    return UpdateContainerConfirmation(context, init);
  });
}

int UpdateLiveContainerConfirmation(Framework::Context& framework, int init) {
  LiveHost host(nullptr, nullptr, &framework);
  Context context{.state = filesState, .host = host};
  return UpdateContainerConfirmation(context, init);
}

void ResetLiveElements() {
  WithLiveContext([](Context& context) { ResetElements(context); });
}

void ResetLiveElements(State& state) {
  LiveHost host(nullptr, &state);
  Context context{.state = state, .host = host};
  ResetElements(context);
}

void DrawLiveFrame() {
  WithLiveContext([](Context& context) { DrawFrame(context); });
}

void DrawLiveFrame(State& state,
                   VS::Game::Save::FileMenuLiveResources& file_menu_resources) {
  file_menu_resources.files_state = &state;
  LiveHost host(&file_menu_resources, &state);
  Context context{.state = state, .host = host};
  DrawFrame(context);
}

void ResetLiveTitleElements() {
  WithLiveTitleContext([](Context& context) { ResetElements(context); });
}

void ResetLiveTitleElements(State& state) {
  WithLiveTitleContext(state, nullptr, true,
                       [](Context& context) { ResetElements(context); });
}

void DrawLiveTitleFrame() {
  WithLiveTitleContext([](Context& context) { DrawFrame(context); });
}

void DrawLiveTitleFrame(
    State& state, VS::Game::Save::FileMenuLiveResources& file_menu_resources) {
  WithLiveTitleContext(state, &file_menu_resources, false,
                       [](Context& context) { DrawFrame(context); });
}

void DrawLiveTitleElement(Element& element) {
  WithLiveTitleContext(
      [&element](Context& context) { DrawElement(context, element); });
}

bool InitializeLiveTitleElement(int id, std::uint32_t position,
                                std::uint32_t size, std::uint16_t entry) {
  return WithLiveTitleContext([&](Context& context) {
    const auto* message = CurrentMessage(context.host, entry);
    return message && InitializeElement(context, id, position, size,
                                        message->text) != nullptr;
  });
}

bool AreLiveTitleAnimationsComplete() {
  LoadTitleState(titleState);
  return AreAnimationsComplete(titleState);
}

bool AreLiveTitleAnimationsComplete(State& state) {
  return AreAnimationsComplete(state);
}

bool CopyLiveSelectedContainerItems(Items::InventoryModel* target,
                                    const Items::InventoryModel* source) {
  if (target == nullptr || source == nullptr) {
    Warn("container copy without its inventory owners");
    return false;
  }
  const auto copied = CopySelectedContainerItems(*target, *source);
  if (!copied) Warn(copied.error());
  return copied.has_value();
}

int DrawLiveGlyph(std::uint32_t glyph, int x, int y, int clut) {
  LiveImmediateTarget target;
  return DrawGlyph(target, glyph, x, y, clut);
}

void DrawLiveSummaryLabel(std::int32_t position, Label label) {
  LiveHost host;
  DrawSummaryLabel(host, position, label);
}

void DrawLiveHpMpSummary(std::int32_t position, Stat stat,
                         std::uint32_t current, std::uint32_t max) {
  LiveHost host;
  DrawHpMpSummary(host, position, stat, current, max);
}

void DrawLiveElement(Element& element) {
  WithLiveContext(
      [&element](Context& context) { DrawElement(context, element); });
}

void DrawLiveElement(Element& element, State& state) {
  LiveHost host;
  Context context{.state = state, .host = host};
  DrawElement(context, element);
}

void DrawLiveInteger(std::int32_t position, std::uint32_t value,
                     std::uint32_t divisor) {
  LiveImmediateTarget target;
  DrawInteger(target, position, value, divisor);
}

void DrawLiveText(const Content::CardMessage& message, int x, int y, int clut) {
  LiveImmediateTarget target;
  DrawText(target, filesState.text_arrow, message, x, y, clut);
}

void DrawLiveLabel(std::span<const Content::TextToken> text, int x, int y,
                   int clut, int right) {
  LiveImmediateTarget target;
  DrawLabel(target, text, x, y, clut, right);
}

std::uint32_t LiveElementBackgroundColor(std::uint32_t outer,
                                         std::uint32_t inner) {
  const std::optional<std::uint32_t> color =
      ElementBackgroundColor(outer, inner);
  if (!color) {
    Warn(std::format("file menu element colour factor {} lies past the tables",
                     inner));
    return 0;
  }
  return *color;
}

void DrawLiveSprite(const FileSprite& sprite) {
  const auto* art = VS::Save::MemoryCard::LiveFileArt();
  const auto* field = Render::LiveFieldText();
  if (!art || !field) {
    Warn("file sprite without bound artwork or renderer");
    return;
  }
  const bool glyph = sprite.sheet == FileSheet::kGlyphs;
  Render::NativeTextureMaterial material;
  if (sprite.sheet == FileSheet::kBackground) {
    material = {art->background, 0};
  } else if (sprite.sheet == FileSheet::kLocations) {
    material = {art->locations, sprite.palette};
  } else {
    const auto& icons = art->title ? *art->title : field->Art();
    material = icons.Material(
        glyph ? Render::InterfaceSheet::kVariable
              : Render::InterfaceSheet::kHud,
        static_cast<Render::InterfacePalette>(sprite.palette),
        glyph ? Render::BlendMode::kAdd : Render::BlendMode::kAverage);
  }
  constexpr std::uint32_t kGray = 0x010101;
  SubmitLive(Render::TextureRectangle(std::move(material), sprite.area,
                                      {sprite.u, sprite.v},
                                      sprite.brightness * kGray, glyph));
}

void DrawLiveBackground() {
  LiveImmediateTarget target;
  DrawBackground(target);
}

void InitializeLiveDisplay() {
  TitleLiveHost host;
  InitializeDisplay(host);
}

void SwapLiveBuffers() {
  TitleLiveHost host;
  SwapBuffers(host);
}

int UpdateLiveClearSaveReminder(
    int init, State& state,
    VS::Game::Save::FileMenuLiveResources& file_menu_resources) {
  TitleLiveHost host(state, file_menu_resources);
  TitleContext context{.state = state, .host = host};
  return UpdateClearSaveReminder(context, init != 0);
}

void DrawLiveExitFade() {
  TitleLiveHost host;
  DrawExitFade(host);
}

State& LiveFilesState() { return filesState; }

Host& LiveFilesHost() {
  static LiveHost host;
  return host;
}

void ResetLiveFilesStatics() { ResetStatics(filesState); }
}  // namespace VS::Menu::Files
