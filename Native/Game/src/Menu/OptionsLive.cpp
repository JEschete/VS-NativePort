// Hand-maintained (tools/port/owned.csv).
#include "Menu/OptionsLive.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "Audio/SoundBanksLive.hpp"
#include "Core/Log.hpp"
#include "Input/ControllerLive.hpp"
#include "Input/Settings.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Options.hpp"
#include "Menu/OptionsLiveState.hpp"
#include "State/StateFlags.hpp"

// decomp: menuStringTable (src/MENU/MENU8.PRG/88.c:12; was _menuStrings)
std::uint16_t
    VS::Menu::Options::menuStrings[VS::Menu::Options::kMenuStringCount];

namespace VS::Menu::Options {
namespace {
static_assert(sizeof(menuStrings) ==
              kMenuStringHalfwords * sizeof(std::uint16_t));

constexpr std::uint8_t kPuzzleModeOffBit = 0x08;

void SetFlag(std::uint8_t& flags, std::uint8_t bit, bool on) {
  flags = static_cast<std::uint8_t>(on ? (flags | bit) : (flags & ~bit));
}

class LiveHost final : public Host {
 public:
  explicit LiveHost(Framework::Context& ctx) : ctx_(ctx) {}

  void Refuse(std::string_view what) override {
    VS::Core::LogWarn("menu.options", "{}", what);
  }
  std::span<const std::uint16_t> MenuStrings() override { return menuStrings; }
  bool RowsIdle() override { return Framework::AreMenuRowsIdle(ctx_); }
  void CreateRows(int row_count, int row_info, std::span<const RowText> texts,
                  std::span<const std::int32_t> row_types) override {
    std::array<Framework::RowText, kChoiceCount> rows{};
    if (texts.size() > rows.size() || row_types.size() < texts.size()) {
      Refuse("options row request exceeds the owned row capacity");
      return;
    }
    for (std::size_t row = 0; row < texts.size(); ++row) {
      rows[row] = {.name = Text(texts[row].name),
                   .description = Text(texts[row].description)};
    }
    Framework::CreateMenuRows(ctx_, row_count, row_info,
                              std::span(rows).first(texts.size()), row_types);
  }
  int SelectedRow() override { return Framework::GetSelectedRow(ctx_); }
  int HighlightedRow() override { return Framework::HighlightedRow(ctx_); }
  void ClearRowsExcept(int row) override {
    Framework::ClearMenuExcept(ctx_, row);
  }
  void FlyOutRowsAndHoistSelection(int row, int offset) override {
    Framework::FlyOutRowsAndHoistSelection(ctx_, row, offset);
  }
  int RememberedRow() override {
    const auto memory = ctx_.host.MenuMemory();
    constexpr std::size_t kOffset =
        Framework::menu_memory_layout::kOptionsRowOffset;
    if (kOffset >= memory.size()) {
      Refuse("options cursor memory is outside the menu memory record");
      return 0;
    }
    return memory[kOffset];
  }
  void DismissInformationBox() override {
    Framework::DismissInformationBox(ctx_);
  }
  void InitializeInformationBox() override {
    Framework::InitializeInformationBox(ctx_);
  }
  void SetCommandLabel(Framework::MenuCommand action) override {
    Framework::SetCommandLabel(ctx_, action);
  }
  void InitInformationTextBox(Framework::InformationHeader header) override {
    ctx_.host.InitInformationBox(header);
  }
  void SetInformationTextBoxState(int state) override {
    ctx_.host.SetInformationBoxState(static_cast<std::uint8_t>(state));
  }
  Settings LoadSettings() override {
    const auto& live = Input::LiveSettings();
    return {.puzzle_mode_off = (live.mode_flags & kPuzzleModeOffBit) != 0,
            .ability_timing = live.ability_timing_display,
            .weapon_status = live.weapon_stat_change,
            .armor_status = live.armor_stat_change,
            .cursor_memory = live.cursor_memory,
            .information = live.information,
            .simple_map = live.simple_map,
            .device = Input::LiveDeviceSettings()};
  }
  void StoreSettings(const Settings& settings) override {
    auto& live = Input::LiveSettings();
    SetFlag(live.mode_flags, kPuzzleModeOffBit, settings.puzzle_mode_off);
    live.ability_timing_display = settings.ability_timing;
    live.weapon_stat_change = settings.weapon_status;
    live.armor_stat_change = settings.armor_status;
    live.cursor_memory = settings.cursor_memory;
    live.information = settings.information;
    live.simple_map = settings.simple_map;
    Input::SetLiveDeviceSettings(settings.device);
  }
  bool PuzzleModeDisabled() override {
    return VS::State::stateFlags.puzzle_mode_disabled != 0;
  }
  void SetPuzzleMode(bool enabled) override {
    VS::State::stateFlags.puzzle_mode = enabled ? 1 : 0;
  }
  void SetSoundOutput(Input::SoundOutput output) override {
    Audio::LiveSetSoundOutput(output);
  }
  void PlayVibrationPreset(int preset) override {
    Input::PlayLiveVibrationPreset(preset);
  }

 private:
  static std::span<const std::uint8_t> Text(std::uint16_t offset) {
    const std::size_t byte_offset =
        static_cast<std::size_t>(offset) * sizeof(std::uint16_t);
    const auto bytes = std::as_bytes(std::span(menuStrings));
    if (byte_offset >= bytes.size()) {
      return {};
    }
    return {reinterpret_cast<const std::uint8_t*>(bytes.data() + byte_offset),
            bytes.size() - byte_offset};
  }

  Framework::Context& ctx_;
};
}  // namespace

int RunLiveScreen(Framework::Context& ctx,
                  Framework::OwnedScreen<Screen>& screen, int state_index) {
  if (state_index < 0 || static_cast<std::size_t>(state_index) >=
                             ctx.state.submenu_states.size()) {
    VS::Core::LogWarn("menu.options", "Options state {} outside the menu",
                      state_index);
    return 0;
  }
  std::uint8_t& byte =
      ctx.state.submenu_states[static_cast<std::size_t>(state_index)];
  if (byte == static_cast<std::uint8_t>(Step::kNone)) {
    screen.Destroy();
    return 0;
  }
  Screen* current = screen.Get();
  if (current == nullptr) {
    current = &screen.Enter(byte);
  }
  LiveHost host(ctx);
  const Framework::ScreenOutcome outcome = current->Update(host);
  if (outcome == Framework::ScreenOutcome::kRunning) {
    return 0;
  }
  screen.Destroy();
  return Framework::ApplyScreenExit(
      ctx, state_index,
      {.outcome = outcome, .screen = Framework::Submenu::kOptions});
}
}  // namespace VS::Menu::Options
