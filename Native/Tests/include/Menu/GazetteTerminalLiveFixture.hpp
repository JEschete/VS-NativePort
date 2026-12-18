#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Audio/SfxChannelGroups.hpp"
#include "Audio/SoundPlaybackLive.hpp"
#include "Battle/ActionTable.hpp"
#include "Battle/Hud.hpp"
#include "Content/CdDriveLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/DiscQueue.hpp"
#include "Content/DiscReaderLive.hpp"
#include "Content/EndingResultsCatalog.hpp"
#include "Core/Diagnostics.hpp"
#include "Field/RoomRenderingLiveState.hpp"
#include "Input/ControllerLive.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/Menus.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/GazetteStatisticsLiveFixture.hpp"
#include "Menu/MenuSessionRestore.hpp"
#include "Menu/Score/Encyclopedia.hpp"
#include "Menu/Score/GazetteCameraLive.hpp"
#include "Menu/Score/GazetteRows.hpp"
#include "Menu/Score/GazetteRowsLive.hpp"
#include "Menu/Score/GazetteTerminal.hpp"
#include "Menu/Score/GazetteTerminalLive.hpp"
#include "Menu/Score/ScoreRankLive.hpp"
#include "Menu/Score/ScoreScreen.hpp"
#include "Render/RoomDrawLive.hpp"
#include "State/Progress.hpp"
#include "State/StateFlags.hpp"
#include "State/Timers.hpp"

namespace gazette_terminal_live_tests {
namespace shared = gazette_times_live_tests;
namespace score = VS::Menu::Score;
namespace content = VS::Content;
namespace memory = VS::Core::Memory;
namespace fw = VS::Menu::Framework;
using shared::BytesOf;
inline constexpr std::size_t kEnemyStride = 44;
inline constexpr std::size_t kDescriptionOffset = 150 * kEnemyStride;
inline constexpr unsigned kCircle = 0x20;
inline constexpr unsigned kCross = 0x40;
inline constexpr unsigned kTriangle = 0x10;
inline constexpr unsigned kDown = 0x4000;
inline constexpr std::size_t kFrameBudget = 128;

class SavedRegions {
 public:
  SavedRegions() = default;
  SavedRegions(const SavedRegions&) = delete;
  SavedRegions& operator=(const SavedRegions&) = delete;
  void Keep(std::span<std::byte> region) {
    regions_.push_back({region, {region.begin(), region.end()}});
  }
  ~SavedRegions() { Restore(); }
  void Restore() {
    for (auto& entry : regions_) {
      std::ranges::copy(entry.bytes, entry.region.begin());
    }
    regions_.clear();
  }

 private:
  struct Entry {
    std::span<std::byte> region;
    std::vector<std::byte> bytes;
  };
  std::vector<Entry> regions_;
};

inline auto ControlOwners() {
  return std::array{BytesOf(VS::Input::LiveControllerState().buttons.pressed),
                    BytesOf(VS::Input::LiveControllerState().buttons.repeat),
                    BytesOf(VS::Input::LiveControllerState().buttons.previous),
                    BytesOf(VS::Input::LiveControllerState().buttons.released),
                    BytesOf(VS::Input::LiveControllerState().sticks),
                    BytesOf(VS::Input::LiveSettings()),
                    BytesOf(VS::State::stateFlags),
                    BytesOf(VS::Audio::nextSfxChannelGroup7E),
                    BytesOf(VS::Menu::Framework::SessionItemRows()),
                    BytesOf(VS::Menu::Framework::SessionWorkspace().row_types),
                    BytesOf(VS::Menu::textBoxSelector),
                    BytesOf(VS::Battle::hudHidden),
                    BytesOf(VS::Battle::hudSlideOffset),
                    BytesOf(VS::Field::isFieldRenderingEnabled),
                    BytesOf(VS::State::tickSpeed),
                    BytesOf(VS::State::roomVisitProgress),
                    BytesOf(VS::Battle::actionDefinitions),
                    BytesOf(VS::Content::discRequestSlots),
                    BytesOf(VS::Content::discRequestCounts),
                    BytesOf(VS::Content::discDriveState)};
}

inline std::uint16_t Halfword(std::span<const std::byte> bytes,
                              std::size_t offset) {
  if (offset + 2 > bytes.size()) {
    throw std::runtime_error("terminal test halfword outside MON owner");
  }
  return static_cast<std::uint16_t>(
      std::to_integer<unsigned>(bytes[offset]) |
      (std::to_integer<unsigned>(bytes[offset + 1]) << 8));
}

// Extends the immutable shared frame/text/row/font world; it does not replace
// any production service. The nested heap outlives every terminal borrow.
class TerminalFixture
    : public gazette_statistics_live_tests::StatisticsFixture {
 private:
  SavedRegions saved_;
  std::vector<std::byte> arena_ = std::vector<std::byte>(0x800000);
  memory::ScopedLiveGameHeap heap_{arena_};
  content::DataStore::ScopedOverride store_;
  std::array<int, fw::kRowTypeCount> row_types_{};
  std::array<std::uint32_t, 0x180> sound_offsets_{};
  std::array<std::uint16_t, 0x180> sound_banks_{};
  VS::Audio::Playback::ScopedLiveEffectTables sounds_{
      {.program_offsets = sound_offsets_,
       .bank_selectors = sound_banks_,
       .program_data = {}}};
  VS::Render::ScreenOffset projection_ =
      VS::Render::GetLiveProjectionScreenOffset();
  menu_session_tests::SavedMenuState saved_menu_;

 public:
  TerminalFixture() {
    if (score::LiveBestiaryGeneration() != 0 ||
        content::LiveRefusedDiscRecordsInUse() != 0 ||
        !std::ranges::all_of(
            VS::Content::discRequestSlots, [](const auto& slot) {
              return slot.state == VS::Content::DiscRequestState::kFree;
            })) {
      throw std::runtime_error("terminal fixture requires idle disc owners");
    }
    for (const auto owner : ControlOwners()) saved_.Keep(owner);
    ImportTable(score::menuText);
    ImportTable(VS::Menu::menuStrings);
    const auto* root = std::getenv("VS_BESTIARY_DATA_ROOT");
    if (!content::DataStore::OpenShared(root != nullptr ? root
                                                        : R"(Native\data)")) {
      throw std::runtime_error("terminal fixture needs extracted data");
    }
    content::ResetLiveDiscDrive();
    content::InitializeLiveDiscQueue();
    fw::DestroyLiveMenuScreens();
    fw::ResetLiveMainMenuStatics();
    VS::Menu::Framework::SessionItemRows() = {};
    VS::Menu::Framework::SessionWorkspace().row_types = row_types_;
    menu_session_tests::ClearMenuControl();
    VS::Menu::Framework::SessionState().action_selection = {};
    VS::Menu::Framework::SessionState().action_restrictions = 0;
    VS::Menu::Framework::SessionState().main_menu.background_fade_step = 0;
    score::ScoreScreen().character_rank = 0;
    VS::Input::LiveSettings().cursor_memory = 1;
    VS::State::stateFlags.intro_state = 3;
    sound_offsets_.fill(std::numeric_limits<std::uint32_t>::max());
    VS::State::tickSpeed = 4;
    Input();
  }
  ~TerminalFixture() {
    fw::DestroyLiveMenuScreens();
    if (VS::Menu::Framework::SessionItemRows().items != nullptr) {
      static_cast<void>(fw::CloseLiveRowsAndRememberCursor());
    }
    ReleaseBorrowedMon();
    // Release the bestiary session before its heap and the disc drive go.
    fw::EndProgramState(fw::MenuProgram::kMenu9);
    content::ResetLiveDiscDrive();
    VS::Render::SetLiveProjectionScreenOffset(projection_);
    saved_.Restore();
  }
  TerminalFixture(const TerminalFixture&) = delete;
  TerminalFixture& operator=(const TerminalFixture&) = delete;

  template <typename T>
  void ImportTable(T& table) {
    ImportRegion(BytesOf(table));
  }

  void ImportRegion(std::span<std::byte> region) {
    const auto entries = VS::Content::ModuleDataEntries();
    const auto found =
        std::ranges::find(entries, static_cast<void*>(region.data()),
                          &VS::Content::ModuleDataEntry::target);
    if (found == entries.end() || found->module == nullptr ||
        found->capacity != region.size() ||
        (std::string_view(found->module) != shared::kGazetteModule &&
         std::string_view(found->module) != shared::kBattleModule &&
         std::string_view(found->module) != "MENU/MAINMENU.PRG")) {
      throw std::runtime_error("terminal original table owner mismatch");
    }
    saved_.Keep(region);
    std::string path = R"(Native\data\disc\)";
    path += found->module;
    std::ranges::replace(path, '/', '\\');
    const auto image = shared::ReadImage(path.c_str());
    if (!content::CopyModuleDataEntry(*found, image)) {
      throw std::runtime_error("terminal original table import failed");
    }
  }

  static void Input(unsigned pressed = 0, unsigned repeated = 0,
                    unsigned held = 0, unsigned released = 0) {
    VS::Input::LiveControllerState().buttons.pressed = pressed;
    VS::Input::LiveControllerState().buttons.repeat =
        std::bit_cast<std::int32_t>(repeated);
    VS::Input::LiveControllerState().buttons.previous =
        std::bit_cast<std::int32_t>(held);
    VS::Input::LiveControllerState().buttons.released =
        std::bit_cast<std::int32_t>(released);
    VS::Input::LiveControllerState().sticks.right.x = 128;
    VS::Input::LiveControllerState().sticks.right.y = 128;
    VS::Input::LiveControllerState().sticks.left.x = 128;
    VS::Input::LiveControllerState().sticks.left.y = 128;
  }

  void BorrowMon() {
    if (!score::BeginLiveBestiary() || !score::FinishLiveBestiary()) {
      throw std::runtime_error("native bestiary did not load");
    }
  }

  void ReleaseBorrowedMon() {
    if (!score::ReleaseLiveGazetteEnemyData()) std::abort();
  }

  // The rank text box's line, bounded by the open catalog's label of the
  // screen's rank.
  static shared::EncodedText RankText() {
    const auto ranks = score::LiveRiskbreakerRanks();
    const std::size_t rank = score::ScoreScreen().character_rank;
    if (rank >= ranks.size()) {
      throw std::runtime_error("rank text box has no catalog rank");
    }
    const auto label = content::EncodeRiskbreakerRankLabel(ranks[rank]);
    if (!label) throw std::runtime_error(label.error());
    const std::span text(
        reinterpret_cast<const std::uint8_t*>(VS::Menu::textBoxes[0].text),
        label->size());
    return shared::TerminatedText(text);
  }

  static void UnlockAll() {
    std::ranges::fill(VS::State::scoreData.enemy_kill_flags, -1);
    score::InitializeLiveEnemyList();
  }
};
using Fixture = TerminalFixture;
}  // namespace gazette_terminal_live_tests
