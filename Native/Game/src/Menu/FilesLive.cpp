// Hand-maintained (tools/port/owned.csv).
#include "Menu/FilesLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>

#include "Audio/MusicLive.hpp"
#include "Audio/SfxLive.hpp"
#include "Audio/SoundBanksLive.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/CdDriveLive.hpp"
#include "Content/DiscLayout.hpp"
#include "Content/DiscQueue.hpp"
#include "Core/Log.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Core/RandomLive.hpp"
#include "Field/ChestInteractionsLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/RoomRenderingLive.hpp"
#include "Input/ControllerLive.hpp"
#include "Input/ControllerLiveState.hpp"
#include "Input/Settings.hpp"
#include "Items/ItemRecords.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Files.hpp"
#include "Menu/FilesLiveState.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/TextBoxes.hpp"
#include "Menu/Sounds.hpp"
#include "Menu/TextBox.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Render/Display.hpp"
#include "Render/EncodedTextLive.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/PaletteAnimationLive.hpp"
#include "Render/Render.hpp"
#include "Render/TexturePagesLive.hpp"
#include "Render/UiPackets.hpp"
#include "Render/UiPacketsLive.hpp"
#include "Render/UiPrimitives.hpp"
#include "Save/FileMenuLive.hpp"
#include "Save/MemoryCard/CardResources.hpp"
#include "Save/MemoryCard/GameFilesLive.hpp"
#include "Save/MemoryCard/SaveImage.hpp"
#include "Save/MenuAssetsLive.hpp"
#include "Save/NativeMenu.hpp"
#include "State/PlayTime.hpp"
#include "State/StateFlags.hpp"
#include "Title/SaveCard.hpp"
#include "Title/SaveFiles.hpp"

using VS::Content::disc::Locate;

using VS::Legacy::ClearImage;
using VS::Legacy::DISPENV;
using VS::Legacy::DRAWENV;
using VS::Legacy::DrawPrim;
using VS::Legacy::PutDispEnv;
using VS::Legacy::PutDrawEnv;
using VS::Legacy::RECT;
using VS::Legacy::SetDefDispEnv;
using VS::Legacy::SetDefDrawEnv;
using VS::Legacy::SetDispMask;

// decomp: _containerStrings (_containerStrings@src/MENU/MENU7.PRG/260.c)
std::uint16_t
    VS::Menu::Files::containerStrings[VS::Menu::Files::kContainerStringCount];
// decomp: _dataNotSaved (_dataNotSaved@src/MENU/MENU7.PRG/260.c)
char VS::Menu::Files::dataNotSaved;
// decomp: _fileProgressCounter (_fileProgressCounter@src/MENU/MENU7.PRG/260.c)
int VS::Menu::Files::fileProgressCounter;
// decomp: _memoryCardMessage (_memoryCardMessage@src/MENU/MENU7.PRG/260.c)
char* VS::Menu::Files::memoryCardMessage;
// decomp: _selectCursorXy (_selectCursorXy@src/MENU/MENU7.PRG/260.c)
int VS::Menu::Files::selectCursorXy;
// decomp: _textTable (_textTable@src/MENU/MENU7.PRG/260.c)
std::uint16_t* VS::Menu::Files::textTable;
// decomp: _frameBuf (_frameBuf@src/TITLE/TITLE.PRG/22C.c)
char VS::Menu::Files::frameBuf;

namespace VS::Menu::Files {
namespace {
static_assert(sizeof(VS::Input::Settings) == kSettingsBytes);
static_assert(sizeof(containerStrings) ==
              kContainerStringHalfwords * sizeof(std::uint16_t));
static_assert(Locate("MENU/GAMEOVER.BIN").size >=
              kGameOverImageHalfwords * sizeof(std::uint16_t));

// MCMAN.BIN's table (VS::Save::CardUiResources::text_table) in halfwords and
// bytes.
using TextTable = decltype(VS::Save::CardUiResources::text_table);
using Palettes = decltype(VS::Save::CardUiResources::location_palettes);
constexpr std::size_t kTextTableHalfwords = std::extent_v<TextTable>;
constexpr std::size_t kTextTableBytes = sizeof(TextTable);
static_assert(kTextTableBytes == kTextTableHalfwords * sizeof(std::uint16_t));
constexpr std::size_t kLocationPalettes = std::extent_v<Palettes>;
constexpr std::size_t kLocationPaletteColors = std::extent_v<Palettes, 1>;
// _spmcimg's fourth 0x80-byte record (_rMemcpy(&_saveFileInfo[saveId],
// _spmcimg + sizeof _saveFileInfo[saveId] * 3, ...), 260.c:2471).
constexpr std::size_t kFileInfoRecordBytes = sizeof(Save::CardFileInfoRecord);
constexpr std::size_t kWrittenSummaryOffset = kFileInfoRecordBytes * 3;
// The workspace (_spmcimg) starts with three save images; the outgoing image
// is kept in the third.
constexpr std::size_t kSaveImageBytes = sizeof(VS::Save::GameSaveImage);
constexpr std::size_t kWorkspaceImages = 3;
static_assert(kSaveImageBytes * kWorkspaceImages <=
              Locate("MENU/SPMCIMG.BIN").size);
static_assert(kWrittenSummaryOffset + sizeof(VS::Save::CardFileInfoRecord) <=
              kSaveImageBytes);
static_assert(offsetof(VS::Save::CardFileInfoRecord, summary) ==
              sizeof(VS::Save::CardFileInfoRecord::key));
// The packets the screens build fill the original's primBuf_t
// (MENU7.PRG 260.c:150): a tag word and a 15-word packet union.
constexpr std::size_t kImmediatePacketWords = 16;
// The compact text links 0x14 bytes before the scene ordering table
// (((u_char*)orderingTable) - 0x14).
constexpr int kCompactTextSlot = -5;
// vs_battle_menuState.currentMenu's row width for the data menu's strings.
constexpr std::size_t kMaxRowStrings = 8;
// The information text box (textBoxes[7]).
constexpr std::size_t kInformationTextBox = 7;
// The screen both buffers cover, and the title screen's 320x240 buffers
// shown from line 8 for 224 lines.
constexpr std::int16_t kScreenWidth = 640;
constexpr std::int16_t kScreenHeight = 240;
constexpr int kBufferWidth = 320;
constexpr int kBufferHeight = 240;
constexpr std::int16_t kDisplayTop = 8;
constexpr std::int16_t kDisplayHeight = 224;
constexpr int kHalfwordBits = 16;
constexpr std::uint32_t kHalfwordMask = 0xFFFF;
// vs_main_playSfxDefault's interface random draw.
constexpr std::int32_t kInterfaceRandomBits = 15;

State filesState{};

void Warn(std::string_view what) {
  VS::Core::LogWarn("menu.files", "{}", what);
}

// The packet drawn at once from a copy (DrawPrim of the original's primBuf).
void SubmitLive(std::span<const std::uint32_t> packet) {
  std::array<std::uint32_t, kImmediatePacketWords> words{};
  if (packet.size() > words.size()) {
    Warn(std::format("file menu packet of {} words exceeds the {}-word buffer",
                     packet.size(), words.size()));
    return;
  }
  std::ranges::copy(packet, words.begin());
  DrawPrim(words.data());
}

class LiveImmediateTarget final : public Render::ImmediatePacketTarget {
 public:
  void Submit(std::span<const std::uint32_t> packet) override {
    SubmitLive(packet);
  }
};

[[nodiscard]] std::uint32_t Word(std::int32_t value) {
  return static_cast<std::uint32_t>(value);
}

// The pixels a packed w | h << 16 size covers.
[[nodiscard]] std::size_t PixelCount(std::int32_t size) {
  const std::uint32_t packed = Word(size);
  return static_cast<std::size_t>(packed & kHalfwordMask) *
         static_cast<std::size_t>(packed >> kHalfwordBits);
}

[[nodiscard]] RECT RectAt(std::int32_t position, std::int32_t size) {
  const std::uint32_t xy = Word(position);
  const std::uint32_t wh = Word(size);
  return {.x = static_cast<std::int16_t>(xy & kHalfwordMask),
          .y = static_cast<std::int16_t>(xy >> kHalfwordBits),
          .w = static_cast<std::int16_t>(wh & kHalfwordMask),
          .h = static_cast<std::int16_t>(wh >> kHalfwordBits)};
}

// ClearImage of both buffers to black.
void ClearBothBuffers() {
  RECT rect{.x = 0, .y = 0, .w = kScreenWidth, .h = kScreenHeight};
  ClearImage(&rect, 0, 0, 0);
}

[[nodiscard]] std::span<const std::uint16_t> TableSpan(
    const std::uint16_t* table) {
  if (table == nullptr) {
    return {};
  }
  return {table, kTextTableHalfwords};
}

// The byte offset of `text` inside the `bytes` at `base`, or none.
[[nodiscard]] std::optional<std::size_t> OffsetIn(const void* base,
                                                  std::size_t bytes,
                                                  const void* text) {
  if (base == nullptr || text == nullptr) {
    return std::nullopt;
  }
  const auto start = reinterpret_cast<std::uintptr_t>(base);
  const auto address = reinterpret_cast<std::uintptr_t>(text);
  if (address < start || address - start >= bytes) {
    return std::nullopt;
  }
  return address - start;
}

// Only the still-unmigrated MCMAN table consumers use encoded text.
[[nodiscard]] std::span<const std::uint8_t> TextTail(const char* text) {
  const std::array<std::span<const std::uint8_t>, 2> regions{
      std::span(reinterpret_cast<const std::uint8_t*>(textTable),
                textTable != nullptr ? kTextTableBytes : 0),
      std::span(reinterpret_cast<const std::uint8_t*>(VS::Title::saveMenuText),
                VS::Title::saveMenuText != nullptr ? kTextTableBytes : 0)};
  for (const std::span<const std::uint8_t> region : regions) {
    const std::optional<std::size_t> offset =
        OffsetIn(region.data(), region.size(), text);
    if (offset) {
      return region.subspan(*offset);
    }
  }
  return {};
}

// The table's text at `offset` as the message pointer, or null for none or
// an offset the table does not hold.
char* TableMessage(std::uint16_t* table, std::optional<std::uint16_t> offset,
                   CardHost& host) {
  if (!offset) {
    return nullptr;
  }
  if (table == nullptr || *offset >= kTextTableHalfwords) {
    host.Refuse(std::format(
        "memory-card message at halfword {} without its loaded table",
        *offset));
    return nullptr;
  }
  return reinterpret_cast<char*>(table + *offset);
}

VS::Save::CardFileInfoRecord* SummaryRecord(int slot) {
  if (VS::Title::saveFileSummaries == nullptr || slot < 0 ||
      slot >= static_cast<int>(kSaveSlots)) {
    return nullptr;
  }
  return &VS::Title::saveFileSummaries[slot];
}

Element* TitleElement(int id) {
  if (id < 0 || id >= static_cast<int>(kElementCount)) {
    return nullptr;
  }
  return &VS::Title::fileMenuElements[id];
}

// The ordering table and GPU half of the data and game-over screens.
class LiveGpuHost : public Host {
 public:
  explicit LiveGpuHost(
      VS::Game::Save::FileMenuLiveResources* file_menu_resources = nullptr)
      : file_menu_resources_(file_menu_resources) {}

  void Submit(std::span<const std::uint32_t> packet) override {
    SubmitLive(packet);
  }
  void Refuse(std::string_view what) override { Warn(what); }
  Render::PacketQueue& OverlayQueue() override {
    return queue_.emplace(
        Render::LiveFrameOrderingEntry(Render::LiveOrderingBase::kOverlay, 0));
  }
  void UploadImage(std::int32_t position, std::span<const std::uint16_t> pixels,
                   std::int32_t size) override {
    if (PixelCount(size) > pixels.size()) {
      Refuse("file menu image upload larger than its pixels");
      return;
    }
    Render::UploadLiveImageRectangle(position, pixels.data(), size);
  }
  void ReadImage(std::int32_t position, std::span<std::uint16_t> pixels,
                 std::int32_t size) override {
    if (PixelCount(size) > pixels.size()) {
      Refuse("file menu image read larger than its buffer");
      return;
    }
    Render::ReadLiveImageRectangle(position, pixels.data(), size);
  }
  void StoreImage(std::int32_t position, std::span<std::uint16_t> pixels,
                  std::int32_t size) override {
    if (PixelCount(size) > pixels.size()) {
      Refuse("file menu image store larger than its buffer");
      return;
    }
    RECT rect = RectAt(position, size);
    VS::Legacy::StoreImage(&rect,
                           reinterpret_cast<std::uint32_t*>(pixels.data()));
  }
  void DrawFileOverlay() override {
    if (file_menu_resources_ != nullptr) {
      VS::Game::Save::DrawFileOverlay(*file_menu_resources_, false);
    } else {
      VS::Game::Save::DrawFileOverlay(false);
    }
  }
  void DrawCompactText(std::string_view text, std::uint32_t position) override {
    std::uint32_t* const chain = Render::LiveFrameOrderingEntry(
        Render::LiveOrderingBase::kScene, kCompactTextSlot);
    if (chain == nullptr) {
      Refuse("play time text outside the frame's ordering table");
      return;
    }
    const std::string terminated(text);
    Render::DrawLiveCompactText(terminated.c_str(), static_cast<int>(position),
                                chain);
  }
  std::uint32_t InterfaceRandomBits() override {
    return Core::NextLiveInterfaceRandomBits(kInterfaceRandomBits);
  }
  std::span<const std::uint16_t> LocationPalette(int index) override {
    if (VS::Save::MemoryCard::uiResources == nullptr || index < 0 ||
        index >= static_cast<int>(kLocationPalettes)) {
      return {};
    }
    return {VS::Save::MemoryCard::uiResources->location_palettes[index],
            kLocationPaletteColors};
  }
  void SetDisplayMask(bool shown) override { SetDispMask(shown ? 1 : 0); }
  void LoadClutColors(std::span<const std::uint16_t> colors, int row,
                      int first) override {
    Render::LoadLiveClutColors(colors.data(), static_cast<std::uint32_t>(row),
                               static_cast<std::uint32_t>(first),
                               static_cast<std::uint32_t>(colors.size()));
  }
  void RetireTexturePages(std::uint32_t first, std::uint32_t count,
                          int owner) override {
    Render::RetireLiveTexturePageRange(first, count, owner);
  }
  int FrameBuffer() override { return VS::Render::frameBuf; }
  void ClearScreen() override { ClearBothBuffers(); }

 private:
  VS::Game::Save::FileMenuLiveResources* file_menu_resources_ = nullptr;
  std::optional<Render::LivePacketQueue> queue_;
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

  std::span<const std::uint16_t> TextTable() override {
    return TableSpan(textTable);
  }
  void SetCardMessage(std::optional<std::uint16_t> offset) override {
    char* const message = TableMessage(textTable, offset, *this);
    if (owned_state_ != nullptr) {
      owned_state_->memory_card_message_offset =
          message != nullptr ? offset : std::nullopt;
    } else {
      memoryCardMessage = message;
    }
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
  std::span<const std::uint16_t> ContainerStrings() override {
    return containerStrings;
  }
  bool CardMessageIs(std::uint16_t offset) override {
    if (owned_state_ != nullptr) {
      return textTable != nullptr && offset < kTextTableHalfwords &&
             owned_state_->memory_card_message_offset == offset;
    }
    return textTable != nullptr && offset < kTextTableHalfwords &&
           memoryCardMessage == reinterpret_cast<char*>(textTable + offset);
  }
  std::span<const std::uint8_t> CardMessage() override {
    char* message = memoryCardMessage;
    if (owned_state_ != nullptr) {
      if (!owned_state_->memory_card_message_offset) return {};
      message = TableMessage(textTable,
                             owned_state_->memory_card_message_offset, *this);
    }
    if (message == nullptr) {
      return {};
    }
    const std::span<const std::uint8_t> text = TextTail(message);
    if (text.empty()) {
      Refuse("memory-card message outside the MCMAN.BIN table");
    }
    return text;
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
            .error_offset = VS::Title::saveTransferErrorOffset};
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
    VS::Save::CardFileInfoRecord* const record = SummaryRecord(slot);
    if (record == nullptr || VS::Title::memoryCardUiResource == nullptr) {
      Refuse("written save summary without the loaded save workspace");
      return;
    }
    std::memcpy(record, VS::Title::memoryCardUiResource + kWrittenSummaryOffset,
                sizeof *record);
    VS::Save::MemoryCard::DecodeLiveSaveBytes(
        record->key, &record->summary.base.slot_state,
        sizeof *record - sizeof record->key);
  }
  void ClearCardDirectory() override {
    std::ranges::fill(VS::Title::cardDirectoryEntries, nullptr);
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
  std::span<std::uint8_t> Settings() override {
    return {reinterpret_cast<std::uint8_t*>(&VS::Input::settings),
            sizeof VS::Input::settings};
  }
  void ClearDoorEntered() override { VS::State::stateFlags.door_entered = 0; }
  std::uint32_t PlayTime() override {
    return VS::State::PackPlayTime(VS::State::playTime);
  }
  void SetPlayTime(std::uint32_t time) override {
    VS::State::playTime = VS::State::UnpackPlayTime(time);
  }

 private:
  State* owned_state_ = nullptr;
  // One save image of the workspace over another (_rMemcpy of
  // (savedata_t*)_spmcimg + from); the images do not overlap.
  void MoveSaveImage(std::size_t to, std::size_t from) {
    if (VS::Title::memoryCardUiResource == nullptr) {
      Refuse("save image copy without the loaded save workspace");
      return;
    }
    std::memcpy(VS::Title::memoryCardUiResource + (to * kSaveImageBytes),
                VS::Title::memoryCardUiResource + (from * kSaveImageBytes),
                kSaveImageBytes);
  }
};

// The menu framework, the boot transitions and the game-over image. With a
// framework context the host acts on the context's State and opens a
// LiveCallOut around each call into copied code; without one it uses the
// Live entries.
class LiveHost : public LiveCardHost {
 public:
  explicit LiveHost(
      GameOverLiveResources* game_over_resources = nullptr,
      VS::Game::Save::FileMenuLiveResources* file_menu_resources = nullptr,
      State* owned_state = nullptr, Framework::Context* framework = nullptr)
      : LiveCardHost(file_menu_resources, owned_state),
        game_over_resources_(game_over_resources),
        file_menu_resources_(file_menu_resources),
        framework_(framework) {}

  void PlaySound(MenuSound sound) override { PlayMenuSound(sound); }
  void PlaySoundEffect(int effect) override {
    Audio::LivePlaySfxCentered(kMenuSoundChannelGroup, effect);
  }
  Framework::MenuRow& SetMenuItem(const Framework::RowPlacement& placement,
                                  std::span<const std::uint8_t> text) override {
    if (framework_ != nullptr) {
      return Framework::SetMenuItemText(*framework_, placement, text);
    }
    return Framework::SetLiveMenuItemText(placement, text);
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
  void CreateMenuRows(std::span<const std::span<const std::uint8_t>> strings,
                      std::span<int> row_types, int row_info) override {
    std::array<char*, kMaxRowStrings> pointers{};
    if (strings.size() > pointers.size() ||
        strings.size() != row_types.size() * 2) {
      Refuse("data menu rows do not pair a name and a description each");
      return;
    }
    for (std::size_t i = 0; i < strings.size(); ++i) {
      const std::optional<std::size_t> offset =
          OffsetIn(textTable, textTable != nullptr ? kTextTableBytes : 0,
                   strings[i].data());
      if (!offset) {
        Refuse("data menu row text outside the MCMAN.BIN table");
        return;
      }
      pointers[i] = reinterpret_cast<char*>(textTable) + *offset;
    }
    if (framework_ != nullptr) {
      std::array<Framework::RowText, kMaxRowStrings / 2> texts{};
      for (std::size_t row = 0; row < row_types.size(); ++row) {
        texts[row] = {.name = strings[row * 2],
                      .description = strings[(row * 2) + 1]};
      }
      Framework::CreateMenuRows(
          *framework_, static_cast<int>(row_types.size()), row_info,
          std::span(texts).first(row_types.size()), row_types);
      return;
    }
    Framework::CreateLiveMenuRows(static_cast<int>(row_types.size()), row_info,
                                  pointers.data(), row_types.data());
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
    return VS::Menu::Framework::backgroundFadeStep;
  }
  void InitInformationBox(Framework::InformationHeader header) override {
    VS::Menu::InitLiveInformationTextBox(header);
  }
  void SetInformationBoxState(int state) override {
    textBoxes[kInformationTextBox].state = static_cast<std::int16_t>(state);
  }
  void SetInformationMessage(std::uint16_t offset) override {
    char* const message = TableMessage(textTable, offset, *this);
    if (message == nullptr) {
      return;
    }
    if (framework_ != nullptr) {
      Framework::SetInformationMessage(*framework_, TextTail(message));
      return;
    }
    Framework::SetLiveInformationMessage(message);
  }
  int CurrentSavePointId() override {
    return VS::Field::LiveCurrentSavePointId();
  }
  int SaveLocationId() override {
    if (framework_ != nullptr) {
      return framework_->state.save_location_id;
    }
    return static_cast<unsigned char>(VS::Menu::saveLocationId);
  }
  void SetSaveLocationId(int id) override {
    if (framework_ != nullptr) {
      framework_->state.save_location_id = static_cast<std::uint8_t>(id);
      return;
    }
    VS::Menu::saveLocationId = static_cast<char>(id);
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
    return static_cast<std::uint8_t>(VS::Input::settings.cursor_memory);
  }
  void SetCursorMemory(std::uint8_t memory) override {
    VS::Input::settings.cursor_memory = static_cast<char>(memory);
  }
  Input::SoundOutput CurrentSoundOutput() override {
    return Input::LiveDeviceSettings().sound_output;
  }

  int UpdateDataSaveMenu(int init) override {
    const Framework::LiveCallOut call_out(framework_);
    if (file_menu_resources_ != nullptr) {
      return VS::Menu::UpdateLiveDataSaveMenu(init, *file_menu_resources_);
    }
    return VS::Menu::UpdateLiveDataSaveMenu(init);
  }
  int UpdateDataLoadMenu(int init) override {
    const Framework::LiveCallOut call_out(framework_);
    if (file_menu_resources_ != nullptr) {
      return VS::Menu::UpdateLiveDataLoadMenu(init, *file_menu_resources_);
    }
    return VS::Menu::UpdateLiveDataLoadMenu(init);
  }
  int StepMenuResources(int init) override {
    const Framework::LiveCallOut call_out(framework_);
    return VS::Save::MemoryCard::StepLiveMenuResources(init);
  }
  void ReleaseMenuResources() override {
    const Framework::LiveCallOut call_out(framework_);
    VS::Save::MemoryCard::ReleaseLiveMenuResources();
  }
  void EnterBattle() override {
    const Framework::LiveCallOut call_out(framework_);
    Boot::EnterBattleLive();
  }
  void ResetToTitle() override {
    const Framework::LiveCallOut call_out(framework_);
    Boot::ResetToTitleLive();
  }
  void SetFieldRendering(bool enabled) override {
    const Framework::LiveCallOut call_out(framework_);
    VS::Field::LiveSetFieldRenderingEnabled(enabled ? 1 : 0);
  }
  void FreeMusicSlot(int slot) override { Audio::LiveFreeMusicSlot(slot); }
  void FadeMusicSlotVolume(int slot, int volume, int frames) override {
    Audio::LiveFadeMusicSlotVolume(slot, volume, frames);
  }
  void SetSoundOutput(Input::SoundOutput output) override {
    Audio::LiveSetSoundOutput(output);
  }
  int LoadIntroSnapshotStep(int action) override {
    const Framework::LiveCallOut call_out(framework_);
    return VS::Save::MemoryCard::LoadLiveIntroSnapshotStep(action);
  }
  void SetCurrentMenu(int menu) override {
    if (framework_ != nullptr) {
      framework_->state.control.current_menu = static_cast<std::uint8_t>(menu);
      return;
    }
    VS::Menu::Framework::menuState.control.current_menu =
        static_cast<std::uint8_t>(menu);
  }

  void BeginGameOverLoad() override {
    if (game_over_resources_ == nullptr) {
      Refuse("GAMEOVER.BIN load without owned screen resources");
      return;
    }
    if (game_over_resources_->request != nullptr ||
        game_over_resources_->image != nullptr) {
      Refuse("GAMEOVER.BIN load started with existing screen resources");
      return;
    }
    VS::Content::DiscFile file{.lba = Locate("MENU/GAMEOVER.BIN").lba,
                               .size = Locate("MENU/GAMEOVER.BIN").size};
    game_over_resources_->image =
        static_cast<std::uint16_t*>(Core::Memory::AllocateLiveFromHighEnd(
            Locate("MENU/GAMEOVER.BIN").size));
    if (game_over_resources_->image == nullptr) {
      Refuse("GAMEOVER.BIN buffer allocation failed");
      return;
    }
    game_over_resources_->request = Content::AllocateLiveDiscRequest(&file);
    if (game_over_resources_->request != nullptr) {
      Content::EnqueueLiveDiscRequest(game_over_resources_->request,
                                      game_over_resources_->image);
    } else {
      game_over_resources_->request = Content::CompleteLiveRefusedDiscRequest(
          &file, game_over_resources_->image);
    }
  }
  std::optional<bool> GameOverLoaded() override {
    if (game_over_resources_ == nullptr ||
        game_over_resources_->request == nullptr) {
      return std::nullopt;
    }
    return game_over_resources_->request->state ==
           VS::Content::DiscRequestState::kLoaded;
  }
  std::span<const std::uint16_t> FinishGameOverLoad() override {
    if (game_over_resources_ == nullptr) {
      Refuse("GAMEOVER.BIN read finished without owned screen resources");
      return {};
    }
    Content::ReleaseLiveDiscRequest(game_over_resources_->request);
    game_over_resources_->request = nullptr;
    if (game_over_resources_->image == nullptr) {
      return {};
    }
    return {game_over_resources_->image, kGameOverImageHalfwords};
  }
  void FreeGameOverImage() override {
    if (game_over_resources_ != nullptr &&
        game_over_resources_->image != nullptr) {
      Core::Memory::FreeLiveFromHighEnd(game_over_resources_->image);
      game_over_resources_->image = nullptr;
    }
  }

 private:
  GameOverLiveResources* game_over_resources_ = nullptr;
  VS::Game::Save::FileMenuLiveResources* file_menu_resources_ = nullptr;
  Framework::Context* framework_ = nullptr;
};

// TITLE.PRG's MCMAN.BIN message table, message pointer and card check (22C.c)
// for either title host.
template <typename Base>
class TitleCardMessages : public Base {
 public:
  std::span<const std::uint16_t> TextTable() override {
    return TableSpan(VS::Title::saveMenuText);
  }
  void SetCardMessage(std::optional<std::uint16_t> offset) override {
    VS::Title::memoryCardMessage =
        TableMessage(VS::Title::saveMenuText, offset, *this);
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

  bool CardMessageIs(std::uint16_t offset) override {
    return VS::Title::saveMenuText != nullptr && offset < kTextTableHalfwords &&
           VS::Title::memoryCardMessage ==
               reinterpret_cast<char*>(VS::Title::saveMenuText + offset);
  }
  std::span<const std::uint8_t> CardMessage() override {
    if (VS::Title::memoryCardMessage == nullptr) {
      return {};
    }
    const std::span<const std::uint8_t> text =
        TextTail(VS::Title::memoryCardMessage);
    if (text.empty()) {
      Refuse("title memory-card message outside the MCMAN.BIN table");
    }
    return text;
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

// TITLE.PRG's save search, display and clear-save reminder.
class TitleLiveHost final : public TitleCardMessages<TitleHost> {
 public:
  void Submit(std::span<const std::uint32_t> packet) override {
    SubmitLive(packet);
  }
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
  void PutDisplay(int display_x, int draw_x) override {
    DISPENV display{};
    DRAWENV draw{};
    SetDefDispEnv(&display, display_x, 0, kBufferWidth, kBufferHeight);
    SetDefDrawEnv(&draw, draw_x, 0, kBufferWidth, kBufferHeight);
    display.screen.y = kDisplayTop;
    display.screen.h = kDisplayHeight;
    PutDispEnv(&display);
    PutDrawEnv(&draw);
  }
  void ClearScreen() override { ClearBothBuffers(); }
  void SetDisplayMask(bool shown) override { SetDispMask(shown ? 1 : 0); }
  void InitializeElement(int id, std::uint32_t position, std::uint32_t size,
                         std::uint16_t text_offset) override {
    if (!InitializeLiveTitleElement(id, position, size, text_offset)) {
      Refuse("title reminder element without its text or slot");
    }
  }
  void AnimateElement(int id, ElementState state,
                      std::int16_t target) override {
    Element* const element = TitleElement(id);
    if (element == nullptr) {
      Refuse("title reminder element outside the table");
      return;
    }
    element->state = static_cast<std::uint8_t>(state);
    element->target = target;
  }
  void SetElementSelected(int id, bool selected) override {
    Element* const element = TitleElement(id);
    if (element == nullptr) {
      Refuse("title reminder element outside the table");
      return;
    }
    element->selected = selected ? 1 : 0;
  }
  bool AnimationsComplete() override {
    return AreLiveTitleAnimationsComplete();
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
  LiveHost host(nullptr, &resources, nullptr, &framework);
  Context context{.state = state, .host = host};
  return UpdateDataMenu(context, screen);
}

int UpdateLiveGameOver(
    Framework::Context& framework, GameOverScreen& screen, State& state,
    VS::Game::Save::FileMenuLiveResources& file_menu_resources,
    GameOverLiveResources& resources) {
  file_menu_resources.files_state = &state;
  LiveHost host(&resources, &file_menu_resources, &state, &framework);
  Context context{.state = state, .host = host};
  return UpdateGameOver(context, screen);
}

bool CleanupLiveGameOverResources(GameOverLiveResources& resources) {
  std::size_t image_bytes = 0;
  if (resources.image != nullptr) {
    const auto capacity = Core::Memory::LivePayloadCapacity(resources.image);
    if (!capacity || *capacity == 0) {
      VS::Core::LogError("menu.files",
                         "Game Over cleanup found an invalid image buffer");
      return false;
    }
    image_bytes = *capacity;
  }
  if (resources.request != nullptr) {
    if (resources.image == nullptr || image_bytes == 0 ||
        Content::LiveDiscRequestGeneration(resources.request) == 0) {
      VS::Core::LogError("menu.files",
                         "Game Over cleanup found an invalid disc request");
      return false;
    }
    if (!Content::CancelLiveDiscWrites(
            {reinterpret_cast<std::byte*>(resources.image), image_bytes})) {
      VS::Core::LogError("menu.files",
                         "Game Over cleanup could not cancel its disc read");
      return false;
    }
    Content::ReleaseLiveDiscRequest(resources.request);
    resources.request = nullptr;
  }
  if (resources.image != nullptr) {
    Core::Memory::FreeLiveFromHighEnd(resources.image);
    resources.image = nullptr;
  }
  return true;
}

int UpdateLiveContainerConfirmation(int init) {
  return WithLiveContext([init](Context& context) {
    return UpdateContainerConfirmation(context, init);
  });
}

int UpdateLiveContainerConfirmation(Framework::Context& framework, int init) {
  LiveHost host(nullptr, nullptr, nullptr, &framework);
  Context context{.state = filesState, .host = host};
  return UpdateContainerConfirmation(context, init);
}

void ResetLiveElements() {
  WithLiveContext([](Context& context) { ResetElements(context); });
}

void ResetLiveElements(State& state) {
  LiveHost host(nullptr, nullptr, &state);
  Context context{.state = state, .host = host};
  ResetElements(context);
}

void DrawLiveFrame(int frame_buffer) {
  WithLiveContext(
      [frame_buffer](Context& context) { DrawFrame(context, frame_buffer); });
}

void DrawLiveFrame(int frame_buffer, State& state,
                   VS::Game::Save::FileMenuLiveResources& file_menu_resources) {
  file_menu_resources.files_state = &state;
  LiveHost host(nullptr, &file_menu_resources, &state);
  Context context{.state = state, .host = host};
  DrawFrame(context, frame_buffer);
}

void ResetLiveTitleElements() {
  WithLiveTitleContext([](Context& context) { ResetElements(context); });
}

void ResetLiveTitleElements(State& state) {
  WithLiveTitleContext(state, nullptr, true,
                       [](Context& context) { ResetElements(context); });
}

void DrawLiveTitleFrame(int frame_buffer) {
  WithLiveTitleContext(
      [frame_buffer](Context& context) { DrawFrame(context, frame_buffer); });
}

void DrawLiveTitleFrame(
    int frame_buffer, State& state,
    VS::Game::Save::FileMenuLiveResources& file_menu_resources) {
  WithLiveTitleContext(
      state, &file_menu_resources, false,
      [frame_buffer](Context& context) { DrawFrame(context, frame_buffer); });
}

void DrawLiveTitleElement(Element& element) {
  WithLiveTitleContext(
      [&element](Context& context) { DrawElement(context, element); });
}

bool InitializeLiveTitleElement(int id, std::uint32_t position,
                                std::uint32_t size, std::uint16_t text_offset) {
  if (VS::Title::saveMenuText == nullptr ||
      text_offset >= kTextTableHalfwords) {
    return false;
  }
  const std::span<const std::uint8_t> text =
      std::span(reinterpret_cast<const std::uint8_t*>(VS::Title::saveMenuText),
                kTextTableBytes)
          .subspan(static_cast<std::size_t>(text_offset) *
                   sizeof(std::uint16_t));
  return WithLiveTitleContext([&](Context& context) {
    return InitializeElement(context, id, position, size, text) != nullptr;
  });
}

bool AreLiveTitleAnimationsComplete() {
  LoadTitleState(titleState);
  return AreAnimationsComplete(titleState);
}

bool AreLiveTitleAnimationsComplete(State& state) {
  return AreAnimationsComplete(state);
}

void CopyLiveSelectedContainerItems(
    VS::Items::ContainerData* target, const VS::Items::ContainerData* source,
    const VS::Items::ContainerIndices* to_copy) {
  if (target == nullptr || source == nullptr || to_copy == nullptr) {
    Warn("container copy without its records");
    return;
  }
  CopySelectedContainerItems(*target, *source, *to_copy);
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

void DrawLiveText(const char* text, int x, int y, int clut) {
  const std::span<const std::uint8_t> tail = TextTail(text);
  if (tail.empty()) {
    Warn("file menu text outside the MCMAN.BIN table");
    return;
  }
  LiveImmediateTarget target;
  DrawText(target, filesState.text_arrow, tail, x, y, clut);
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

int UpdateLiveClearSaveReminder(int init) {
  TitleLiveHost host;
  TitleContext context{.state = filesState, .host = host};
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
