#pragma once
// Frozen packet oracle for the native GIM corpus comparison.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "Render/DisplayControl.hpp"
#include "Render/UiPackets.hpp"

namespace VS::Content {
struct GimCompositionAssets;
}

// The event scripts' full-screen artwork (logos, staff roll, epilogue and
// demo stills): a native composition of up to three tiled layers, loaded into
// lendable texture pages and drawn each frame with one of four routines. The
// set is a typed value; its composition and image assets are supplied by
// Content, its VRAM uploads, texture pages and random numbers come through a
// GimHost, and packets go to a PacketQueue, so the core reaches no global
// state.
namespace VS::Render::gim_reference {
inline constexpr std::size_t kGimLayerCount = 3;
inline constexpr std::size_t kGimScanlineCount = 240;
inline constexpr int kGimUnitScale = 0x1000;
// scaleAndOrder bit 14 draws the layer in the scene's ordering table rather
// than the overlay's; bits 0-13 are the 4.12 scale.
inline constexpr int kGimSceneOrderFlag = 0x4000;
inline constexpr int kGimScaleMask = 0x3FFF;
inline constexpr int kGimTextureOwner = 6;
inline constexpr std::uint8_t kGimFullBrightness = 0x80;
inline constexpr int kGimScreenWidth = 320;
inline constexpr int kGimScreenHeight = 240;
// Each tile is 64x15 texels; a page strip holds 17 tile rows (255 lines).
inline constexpr int kGimTileWidth = 64;
inline constexpr int kGimTileHeight = 15;
inline constexpr int kGimTileRowsPerPage = 17;

enum class GimDrawRoutine : std::uint8_t {
  kTiles = 0,
  kFramebufferFade = 1,
  kScanlineWipe = 2,
  kCrossfade = 3,
};
inline constexpr int kGimDrawRoutineCount = 4;

enum class GimLoadPhase : std::uint8_t {
  // The native composition and its images have not been uploaded yet.
  kReading = 1,
  // The tiles and palettes are in VRAM; image documents are released next
  // frame.
  kUploaded = 2,
  // The enabled layers draw each frame.
  kReady = 3,
};

// GIM texels: 4-bit through a layer's 16-colour CLUT, or 8-bit.
enum class GimTexelDepth : std::uint8_t { kFourBit = 0, kEightBit = 1 };

// The script-controlled placement of a layer (4A0A8.c:857-905).
struct GimPlacement {
  std::int16_t offset_x = 0;
  std::int16_t offset_y = 0;
  // The 4.12 scale and kGimSceneOrderFlag.
  std::int16_t scale_and_order = kGimUnitScale;
  std::uint8_t brightness = kGimFullBrightness;

  friend bool operator==(const GimPlacement&, const GimPlacement&) = default;
};

struct GimLayer {
  bool draw_enabled = false;
  bool loading = false;
  bool owns_palette = false;
  GimTexelDepth depth = GimTexelDepth::kFourBit;
  GimDrawRoutine routine = GimDrawRoutine::kTiles;
  std::uint8_t columns = 0;
  std::uint8_t rows = 0;
  // A 15-bit colour behind and around the tiles; 0 draws nothing there.
  std::uint16_t backdrop_color = 0;
  GimPlacement placement;
  // Each entry is an atlas cell (bits 0-1 column, 2-6 row, 8+ page); 0 is an
  // empty tile. Native compositions may exceed the legacy 250-cell table.
  std::vector<std::uint16_t> tiles;
  // The scanline wipe's per-line widths (func_800C8550).
  std::array<std::uint16_t, kGimScanlineCount> wipe_widths{};
};

struct GimImageSet {
  std::array<GimLayer, kGimLayerCount> layers{};
  std::uint8_t first_page = 0;
  std::uint8_t page_count = 0;
  GimLoadPhase phase = GimLoadPhase::kReading;
  // Invalid assets leave the set unable to draw, but its phases still advance
  // so scripts waiting on it continue.
  bool usable = false;
  bool pages_reserved = false;
  // The crossfade's workspace page (the page after the image's), reserved
  // once a crossfade layer is active and the image's page count is known.
  std::optional<std::uint8_t> workspace_page;
};

enum class GimRefusal : std::uint8_t {
  kInvalidAssets,
  kLayerOutOfRange,
  kRoutineOutOfRange,
  kPagesUnavailable,
  kNoSet,
  kNoOrderingEntry,
};

// VRAM, texture pages and random numbers the set loads through.
class GimHost {
 public:
  virtual ~GimHost() = default;
  // `pixels` covers the area.
  virtual void UploadImage(const ScreenRect& area,
                           std::span<const std::uint16_t> pixels) = 0;
  // 256 colours into CLUT row 3 from colour 0 (vs_main_loadClut).
  virtual void LoadClutColors(std::span<const std::uint16_t> colors) = 0;
  // True when the pages were lent to kGimTextureOwner.
  [[nodiscard]] virtual bool ReservePages(std::uint32_t first,
                                          std::uint32_t count) = 0;
  virtual void RetirePages(std::uint32_t first, std::uint32_t count) = 0;
  // vs_main_getRandSmall: a random number of `bit_count` bits.
  [[nodiscard]] virtual std::uint32_t RandomBits(int bit_count) = 0;
  virtual void Refuse(GimRefusal refusal) = 0;
};

// A set loading its native composition into `first_page`; every layer starts
// at full brightness and unit scale.
[[nodiscard]] GimImageSet MakeGimImageSet(int first_page);

// BATTLE.PRG func_800C8550 (5BF94.c:2377): the layer draws from now on; a
// scanline wipe draws fresh random widths and a crossfade reserves the
// workspace page. The original reserved it on every crossfade activation,
// before the composition sets the page count (taking the image's own first
// page); here it is reserved once, after native assets are loaded.
void ActivateGimLayer(GimImageSet& set, std::size_t layer, GimHost& host);

// BATTLE.PRG func_800B7014 (4A0A8.c:857): the script's routine and placement,
// then the activation.
struct GimLayerSetup {
  GimDrawRoutine routine = GimDrawRoutine::kTiles;
  GimPlacement placement;
};
bool ConfigureGimLayer(GimImageSet& set, std::size_t layer,
                       const GimLayerSetup& setup, GimHost& host);

// BATTLE.PRG func_800C86AC (5BF94.c:2422): once ready, the image's pages and
// the workspace page are retired and the set may be freed (true). Before
// then the original did nothing, and nothing is done. Only pages this set
// reserved are retired (the original retired the image's range even when
// its reservation had been refused, and the workspace once per crossfade
// layer).
[[nodiscard]] bool ReleaseGimImageSet(GimImageSet& set, GimHost& host);

// Reset/cancel paths retire only pages this set reserved, even before ready.
void RetireGimImageSetPages(GimImageSet& set, GimHost& host);

// Validates and uploads typed native assets in phase 1, then advances to ready
// in phase 2. Invalid resources are refused before any upload.
[[nodiscard]] bool UpdateGimImageSet(
    GimImageSet& set, const Content::GimCompositionAssets* assets,
    GimHost& host);

// What a routine draws with: the layer's CLUT word (getClut << 16), the
// image's pages and the frame being drawn (VS::Render::frameBuf).
struct GimTexture {
  std::uint32_t clut_word = 0;
  std::uint8_t first_page = 0;
  std::uint8_t page_count = 0;
  int framebuffer = 0;
};

// BATTLE.PRG func_800CBBCC (5BF94.c:4056): the tiles, as sprites at unit
// scale and quads otherwise, inside the backdrop colour. A grid past the tile
// table draws nothing and returns false.
bool DrawGimTiles(PacketQueue& queue, const GimLayer& layer,
                  const GimTexture& texture);
// BATTLE.PRG func_800CC128 (5BF94.c:4192): below full brightness, the tiles
// blend over the other framebuffer, drawn dimmed by the remainder.
bool DrawGimFramebufferFade(PacketQueue& queue, const GimLayer& layer,
                            const GimTexture& texture);
// BATTLE.PRG func_800CC204 (5BF94.c:4220): each scanline shows the image to
// its wipe width times the scale; brightness picks the wiped side.
bool DrawGimScanlineWipe(PacketQueue& queue, const GimLayer& layer,
                         const GimTexture& texture);
// BATTLE.PRG func_800CC600 (5BF94.c:4331): each tile column is composed in
// the workspace page and blended with the framebuffer.
bool DrawGimCrossfade(PacketQueue& queue, const GimLayer& layer,
                      const GimTexture& texture);

// BATTLE.PRG func_800CC580 (5BF94.c:4319): draws into the 64-wide workspace
// page from x = `page_x`.
bool SetGimWorkspaceDrawArea(PacketQueue& queue, int page_x);
// BATTLE.PRG func_800CC5C0 (5BF94.c:4325): draws into the 320x240
// framebuffer from x = `page_x`.
bool SetGimFramebufferDrawArea(PacketQueue& queue, int page_x);

// The ordering-table entry a layer draws in: entry 0x7FE - layer from the
// scene table (orderingTable) with kGimSceneOrderFlag, else 6 - 2 * layer
// from the overlay table (5BF94.c:4449).
struct GimOrderingEntry {
  bool scene = false;
  int entry = 0;

  friend bool operator==(const GimOrderingEntry&,
                         const GimOrderingEntry&) = default;
};
[[nodiscard]] GimOrderingEntry GimLayerOrderingEntry(const GimImageSet& set,
                                                     std::size_t layer);

// The layer's CLUT word: its own 16 colours for 4-bit texels, else the
// image's 256-colour palette or the shared row 227 CLUT.
[[nodiscard]] std::uint32_t GimLayerClutWord(const GimImageSet& set,
                                             std::size_t layer);

// BATTLE.PRG func_800CCA90 (5BF94.c:4429): the layer's routine, unless it is
// dark (a scanline wipe draws at any brightness) or the set is unusable.
bool DrawGimLayer(PacketQueue& queue, const GimImageSet& set, std::size_t layer,
                  int framebuffer);
}  // namespace VS::Render::gim_reference
