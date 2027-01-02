// Hand-maintained (tools/port/owned.csv).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "Input/Actions.hpp"
#include "Input/Settings.hpp"
#include "Render/DisplayControl.hpp"

// TITLE.PRG's title screen (22C.c:18-4741): the publisher and developer
// logos, the four-item menu over the intro movie with its vibration and sound
// submenus, the continue and clear-save file screens, and the new-game state
// it hands to the field. The menu items animate in State; everything else
// (artwork, display, pad, sound, movie, heap, file screens and game state) is
// reached through the Host (TitleMenuLive.cpp binds it to the game).
namespace VS::Title {
inline constexpr std::size_t kMenuItemCount = 10;
inline constexpr std::size_t kOutlinePaletteSlot = kMenuItemCount;
inline constexpr std::size_t kPaletteColors = 16;
using MenuPalette = std::array<std::uint16_t, kPaletteColors>;

// _menuItemState.motion (22C.c:3989).
enum class MenuItemMotion : std::uint8_t {
  kStationary = 0,
  kMovingUp = 1,
  kMovingDown = 2,
  kSubmenu = 3
};

// The menu items and vs_title_exec's result (22C.c:4491): a timeout plays
// an opening cutscene; New Game and Continue leave the title.
enum class MenuItemId : std::int8_t {
  kTimeout = -1,
  kNewGame = 0,
  kContinue = 1,
  kVibration = 2,
  kSound = 3,
  kMono = 4,
  kVibrationOff = 5,
  kVibrationOn = 6,
  kStereo = 7,
  kExitDesktop = 8
};

// decomp: TITLE.PRG _menuItemState (src/TITLE/TITLE.PRG/22C.c:3989). The
// positions are scanlines of the menu strip; they wrap as bytes.
struct MenuItem {
  std::uint8_t is_enabled = 0;
  MenuItemMotion motion = MenuItemMotion::kStationary;
  std::uint8_t text_saturation = 0;
  std::uint8_t outline_saturation = 0;
  std::uint8_t text_position = 0;
  std::uint8_t target_position = 0;
  std::uint8_t outline_position = 0;
  std::uint8_t text_blend_factor = 0;

  friend bool operator==(const MenuItem&, const MenuItem&) = default;
};

struct State {
  std::array<MenuItem, kMenuItemCount> items{};
};

enum class MenuPlane { kUpperStrip, kLowerStrip, kBackdrop, kCopyright };
enum class MenuPart { kStrip, kOutline, kText };

struct MenuSprite {
  MenuPart part{};
  std::size_t item = 0;
  int x = 0;
  int y = 0;
  int u = 0;
  int v = 0;
  int width = 0;
  int height = 0;
  std::uint8_t brightness = 0;
  bool additive = false;

  bool operator==(const MenuSprite&) const = default;
};

struct MenuFade {
  int width;
  int height;
  std::uint8_t subtract;
};

// The images the title uploads or blends, each a part of one converted image
// (Title/TitleArt.hpp).
enum class Image : std::uint8_t {
  kSaveUiPageZero,
  kSaveUiPageOne,
  kSaveFontPageZero,
  kSaveFontPageOne,
  kDebugFont,
  kSaveBackgroundPalette,
  kSaveBackgroundPixels,
  kPublisherPalette,
  kPublisherPixels,
  kDeveloperLogo,
  kTitleBackground,
  kMenuStrip,
  kCopyright
};

enum class Logo : std::uint8_t { kPublisher, kDeveloper };

// A display area with its screen window (SetDefDispEnv) and a draw area
// (SetDefDrawEnv), put together.
struct DisplaySetup {
  Render::ScreenRect display{};
  Render::ScreenRect screen{};
  bool interlaced = false;
  Render::ScreenRect draw{};

  friend bool operator==(const DisplaySetup&, const DisplaySetup&) = default;
};

// _initScreen's request (22C.c:4658): the gameplay resolution, projection
// distance and clear colour.
struct GameDisplayRequest {
  int width = 0;
  int height = 0;
  int projection_distance = 0;
  Render::ClearColor background{};
};

// The two gameplay buffers _initScreen sets up: buffer b draws at
// draw_areas[b] and shows display_areas[b], clearing to `background` without
// dithering.
struct GameDisplayLayout {
  std::array<Render::ScreenRect, Render::kFrameBufferCount> draw_areas{};
  std::array<Render::ScreenRect, Render::kFrameBufferCount> display_areas{};
  Render::ScreenRect screen{};
  Render::ClearColor background{};

  friend bool operator==(const GameDisplayLayout&,
                         const GameDisplayLayout&) = default;
};

// The title's commands for a tick (plan §6.5), from the logical actions the
// host reports. `any`: any action held, which skips the developer logo and
// holds off the menu's timeout. `confirm`: Start or Circle held. `back`:
// Cross held. `toggle`: Up, Down or Select newly pressed, which switches a
// settings choice. `step`: -1 while Up or Left is held, +1 while Select,
// Right or Down is, 0 when neither or both are.
struct MenuCommands {
  bool any = false;
  bool confirm = false;
  bool back = false;
  bool toggle = false;
  int step = 0;

  friend bool operator==(const MenuCommands&, const MenuCommands&) = default;
};

// One boss time-trial record (VS::State::TrialScore).
struct TimeTrialScore {
  std::int32_t time = 0;
  std::uint8_t round = 0;
  std::uint8_t difficulty = 0;

  friend bool operator==(const TimeTrialScore&,
                         const TimeTrialScore&) = default;
};

// The saved entry door's tile, surface and facing quadrant a new game starts
// from.
struct EntryDoor {
  std::uint8_t tile_x = 0;
  std::uint8_t tile_z = 0;
  std::uint8_t surface = 0;
  std::uint8_t facing = 0;

  friend bool operator==(const EntryDoor&, const EntryDoor&) = default;
};

struct Destination {
  std::uint8_t zone = 0;
  std::uint8_t room = 0;

  friend bool operator==(const Destination&, const Destination&) = default;
};

// _setTitleExitFlags (22C.c:4741): the unused state flags at 0x0C-0x0E and
// the entry door's destination; unset fields are left alone.
struct ExitPlan {
  std::uint8_t state_flag_0c = 0;
  std::uint8_t state_flag_0d = 0;
  std::optional<std::uint8_t> state_flag_0e;
  std::optional<Destination> destination;

  friend bool operator==(const ExitPlan&, const ExitPlan&) = default;
};

// The difficulty and puzzle mode _initEnvironment sets in the unused state
// flags (22C.c:4463).
struct GameModes {
  std::uint8_t difficulty = 0;
  std::uint8_t puzzle_mode = 0;

  friend bool operator==(const GameModes&, const GameModes&) = default;
};

class Host {
 public:
  virtual ~Host() = default;
  // Reports a request the title refused (an exhausted heap, a capture too
  // small for the menu or a setting outside its items).
  virtual void Refuse(std::string_view what) = 0;
  // Sound effect `effect` of the menu group, centred.
  virtual void PlaySoundEffect(int effect) = 0;
  [[nodiscard]] virtual VS::Input::DeviceSettings Settings() = 0;
  // Writes only the sound output and vibration settings.
  virtual void SetSettings(VS::Input::DeviceSettings settings) = 0;
  // VS::Boot::InitializePlayerSettings.
  virtual void ResetPlayerSettings() = 0;
  virtual void SetSoundOutput(VS::Input::SoundOutput output) = 0;
  virtual void SetDiscMixVolume(std::uint32_t volume) = 0;

  virtual void UpdateControllers() = 0;
  // Player 1's actions as of the last UpdateControllers.
  [[nodiscard]] virtual VS::Input::ActionState Actions() = 0;
  virtual void InvalidateControllerConnections() = 0;
  virtual void UpdateVibrationPatterns() = 0;
  virtual void PlayVibrationPreset(int preset) = 0;

  // Logical ticks replace the original's vertical blanks: VSync(0) waits for
  // the next tick, VSync(count) for `count` ticks and VSync(-1) reads the
  // ticks since start-up.
  virtual void WaitTick() = 0;
  virtual void WaitTicks(int count) = 0;
  [[nodiscard]] virtual int ElapsedTicks() = 0;
  // Waits `ticks` ticks, then advances pending loads and play time.
  virtual void AdvanceFrameClock(int ticks) = 0;

  virtual void BeginLogos() = 0;
  virtual void DrawLogo(Logo logo, std::uint8_t brightness) = 0;
  virtual void PresentLogoFrame(std::size_t buffer) = 0;
  virtual void EndLogos() noexcept = 0;

  virtual void LoadMenuArt() = 0;
  virtual void SetPalette(std::size_t slot, const MenuPalette& colors) = 0;
  virtual void ReadMenuPlane(MenuPlane plane,
                             std::span<std::uint16_t> pixels) = 0;
  virtual void UpdateMenuPlane(MenuPlane plane,
                               std::span<const std::uint16_t> pixels) = 0;
  virtual void Submit(const MenuSprite& sprite) = 0;
  virtual void FinishMenuField() = 0;
  virtual void Darken(MenuFade fade) = 0;
  virtual void EndMenu() noexcept = 0;
  virtual void SetDisplayEnabled(bool enabled) = 0;
  virtual void PresentMenu() = 0;
  virtual void SetGeometryOffset(int x, int y) = 0;
  virtual void SetProjectionDistance(int distance) = 0;
  virtual void ApplyGameDisplay(const GameDisplayLayout& layout) = 0;
  [[nodiscard]] virtual int FrameBuffer() = 0;
  virtual void SetFrameBuffer(int buffer) = 0;
  // Puts the gameplay buffer's display and draw environments.
  virtual void ShowFrameBuffer(int buffer) = 0;

  // A low-end heap block, or an empty span when the heap is exhausted.
  [[nodiscard]] virtual std::span<std::uint16_t> AllocateLow(
      std::size_t halfwords) = 0;
  virtual void FreeLow(std::span<std::uint16_t> block) = 0;
  // _menuCopyright: 180x24 pixels (image.title.copyright).
  [[nodiscard]] virtual std::span<const std::uint16_t> CopyrightPixels() = 0;

  virtual void StartIntroMovie() = 0;
  virtual void PlayIntroMovie() = 0;
  virtual void StopIntroMovie() = 0;
  virtual void StopIntroMovieAfterAudioTail() = 0;
  [[nodiscard]] virtual bool IntroMoviePlaying() = 0;
  virtual void ClearIntroMoviePlaying() = 0;

  [[nodiscard]] virtual int VisitCount() = 0;
  virtual void SetVisitCount(int count) = 0;
  [[nodiscard]] virtual bool ClearSavePending() = 0;
  virtual void ClearPendingClearSave() = 0;
  // Stages the cleared game's save before the clear-save screen.
  virtual void StageClearGame() = 0;
  [[nodiscard]] virtual int InitialTitleSelection() = 0;

  // The file screens (Menu/FilesLive.hpp, Save/FileMenuLive.hpp).
  virtual void InitializeFileDisplay() = 0;
  virtual void SwapFileBuffers() = 0;
  virtual int StepCardResources(int init) = 0;
  virtual void ReleaseCardResources() = 0;
  virtual void AdvanceCardCipher() = 0;
  virtual void ResetFileElements() = 0;
  virtual int UpdateLoadMenu(int init) = 0;
  virtual int UpdateSaveMenu(int init) = 0;
  // Shows MCMAN.BIN's save prompt as the card message.
  virtual void ShowSavePrompt() = 0;
  virtual int UpdateClearSaveReminder(int init) = 0;
  virtual void DrawFileBackground() = 0;
  virtual void DrawFileFrame() = 0;
  virtual void DrawExitFade() = 0;

  // The game state a new game starts from.
  virtual void ResetSession() = 0;
  virtual void ClearStateFlags() = 0;
  virtual void RestoreInitialLearnedActions() = 0;
  // Room visits, play time, scores, the room slot, the recent room enemies
  // and the arts status.
  virtual void ClearProgressRecords() = 0;
  virtual void SetBossTimeTrialScores(const TimeTrialScore& score) = 0;
  virtual void ClearAshleySnapshot(std::size_t bytes) = 0;
  virtual void ClearSavedEntryDoor() = 0;
  virtual void RestoreNewGameInventory() = 0;
  virtual void SetTickSpeed(int speed) = 0;
  virtual void SetEntryDoor(const EntryDoor& door) = 0;
  virtual void ClearInventoryIndices() = 0;
  virtual void SetGameModes(const GameModes& modes) = 0;
  virtual void ApplyExit(const ExitPlan& plan) = 0;
};

enum class ExitChoice { kClosed, kNo, kYes };

struct Context {
  State& state;
  Host& host;
  bool direct_menu = false;
  bool enhanced = false;
  ExitChoice exit_choice = ExitChoice::kClosed;
};

// decomp: TITLE.PRG playNewGameSfx (src/TITLE/TITLE.PRG/22C.c:18; was
// _playNewGameSfx)
void PlayNewGameSounds(Host& host);
// decomp: TITLE.PRG playMenuChangeSfx (src/TITLE/TITLE.PRG/22C.c:25; was
// _playMenuChangeSfx)
void PlayMenuChangeSound(Host& host);
// decomp: TITLE.PRG playMenuSelectSfx (src/TITLE/TITLE.PRG/22C.c:27; was
// _playMenuSelectSfx)
void PlayMenuSelectSound(Host& host);
// decomp: TITLE.PRG playMenuLeaveSfx (src/TITLE/TITLE.PRG/22C.c:29; was
// _playMenuLeaveSfx)
void PlayMenuLeaveSound(Host& host);
// decomp: TITLE.PRG gameLoadScreen (src/TITLE/TITLE.PRG/22C.c:140; was
// _gameLoadScreen)
int ShowContinueScreen(Host& host);
// decomp: TITLE.PRG gameSaveScreen (src/TITLE/TITLE.PRG/22C.c:324; was
// _gameSaveScreen)
void ShowClearSaveScreen(Host& host);
// decomp: TITLE.PRG displayPublisherAndDeveloper
// (src/TITLE/TITLE.PRG/22C.c:590; was _displayPublisherAndDeveloper)
void ShowPublisherAndDeveloper(Host& host);
// decomp: TITLE.PRG setMenuItemFadeIn (src/TITLE/TITLE.PRG/22C.c:772; was
// _setMenuItemFadeIn)
void InitializeMenuItem(State& state, int item, std::uint8_t position);
// decomp: TITLE.PRG copyTitleBgData (src/TITLE/TITLE.PRG/22C.c:784; was
// _copyTitleBgData)
void LoadBackgroundTextures(Host& host);
// decomp: TITLE.PRG initTitleScreen (src/TITLE/TITLE.PRG/22C.c:832; was
// _initTitleScreen)
void InitializeTitleDisplay(Host& host);
// decomp: TITLE.PRG initMenu (src/TITLE/TITLE.PRG/22C.c:849; was _initMenu):
// the capture block, empty when the heap had no room.
std::span<std::uint16_t> InitializeMenu(Context& context, int item);
// decomp: TITLE.PRG freeHeap (src/TITLE/TITLE.PRG/22C.c:878; was _freeHeap)
void ReleaseMenuCapture(Host& host, std::span<std::uint16_t> capture);
// decomp: TITLE.PRG fadeInMenu (src/TITLE/TITLE.PRG/22C.c:880; was _fadeInMenu)
void BlendMenuBackground(Host& host, std::span<std::uint16_t> capture,
                         int factor);
// decomp: TITLE.PRG fadeInMenuCopyright (src/TITLE/TITLE.PRG/22C.c:925; was
// _fadeInMenuCopyright)
void BlendCopyright(Host& host, std::span<std::uint16_t> capture, int factor);
// decomp: TITLE.PRG setMenuItemClut (src/TITLE/TITLE.PRG/22C.c:968; was
// _setMenuItemClut): the item's palette `factor` sixteenths of the way from
// palette row `from` to row `to`.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
void BlendMenuItemClut(Host& host, int item, int factor, int from, int to);
// decomp: TITLE.PRG setTitleMenuState (src/TITLE/TITLE.PRG/22C.c:1008; was
// _setTitleMenuState)
void UpdateMenuAnimation(Context& context);
// decomp: TITLE.PRG drawTitleMenuItems (src/TITLE/TITLE.PRG/22C.c:1089; was
// _drawTitleMenuItems)
void DrawMenuItems(Context& context);
// decomp: TITLE.PRG drawTitleMenu (src/TITLE/TITLE.PRG/22C.c:1193; was
// _drawTitleMenu)
void DrawMenu(Context& context);
// decomp: TITLE.PRG drawAndSyncTitleMenu (src/TITLE/TITLE.PRG/22C.c:1232; was
// _drawAndSyncTitleMenu)
void DrawMenuAndPollInput(Context& context);
// decomp: TITLE.PRG menuVibrationSettings (src/TITLE/TITLE.PRG/22C.c:1251; was
// _menuVibrationSettings)
void ShowVibrationSettings(Context& context);
// decomp: TITLE.PRG menuSoundSettings (src/TITLE/TITLE.PRG/22C.c:1358; was
// _menuSoundSettings)
void ShowSoundSettings(Context& context);
// decomp: TITLE.PRG noop (src/TITLE/TITLE.PRG/22C.c:1466; was _nop): New Game.
[[nodiscard]] int NewGameChoice() noexcept;
// decomp: TITLE.PRG initEnvironment (src/TITLE/TITLE.PRG/22C.c:1468; was
// _initEnvironment)
void InitializeSettings(Context& context);
// decomp: TITLE.PRG vs_title_exec (src/TITLE/TITLE.PRG/22C.c:1496): the
// MenuItemId the title left with, never kTimeout.
int Run(Context& context);
// decomp: TITLE.PRG initScreen (src/TITLE/TITLE.PRG/22C.c:1663; was
// _initScreen)
void InitializeGameDisplay(Host& host, const GameDisplayRequest& request);
// decomp: TITLE.PRG renderScreen (src/TITLE/TITLE.PRG/22C.c:1689; was
// _renderScreen). The original returned vs_main_gametimeUpdate's VSync result,
// which no caller read.
void PresentGameFrame(Host& host);
// decomp: TITLE.PRG initGameData (src/TITLE/TITLE.PRG/22C.c:1703; was
// _initGameData)
void InitializeNewGameData(Host& host);
// decomp: TITLE.PRG setTitleExitFlags (src/TITLE/TITLE.PRG/22C.c:1748; was
// _setTitleExitFlags)
void PrepareExit(Host& host, int cause);

// The policies the functions above apply, for the tests.
[[nodiscard]] MenuCommands MenuCommandsFor(
    const VS::Input::ActionState& actions) noexcept;
[[nodiscard]] ExitPlan PlanExit(int cause) noexcept;
[[nodiscard]] GameDisplayLayout PlanGameDisplay(
    const GameDisplayRequest& request) noexcept;
// _fadeInMenu's pixel: `factor` 32nds of the way from `source` to `target`.
[[nodiscard]] std::uint16_t BlendMenuBackgroundPixel(std::uint16_t target,
                                                     std::uint16_t source,
                                                     int factor) noexcept;
// _fadeInMenuCopyright's pixel: `factor` 32nds of the way from the copyright
// to the captured background.
[[nodiscard]] std::uint16_t BlendCopyrightPixel(std::uint16_t capture,
                                                std::uint16_t copyright,
                                                int factor) noexcept;
// _setMenuItemClut's entry: `factor` sixteenths of the way from `from` to
// `to`.
[[nodiscard]] std::uint16_t BlendPaletteEntry(std::uint16_t from,
                                              std::uint16_t to,
                                              int factor) noexcept;
// The outline sprite of item `index`.
[[nodiscard]] MenuSprite OutlineSprite(const MenuItem& item,
                                       std::size_t index) noexcept;
// Scanline `line` (0-31) of item `index`'s text, or nothing for a line in
// the strip's hidden band.
[[nodiscard]] std::optional<MenuSprite> TextLineSprite(const MenuItem& item,
                                                       std::size_t index,
                                                       int line) noexcept;
[[nodiscard]] MenuFade TransitionTile() noexcept;
}  // namespace VS::Title
