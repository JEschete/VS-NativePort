#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

// Remaining module-image inputs at startup. Maintain the active table in
// Boot/ModuleData.cpp and the source crosswalk in Docs/ledgers/MODULE_DATA.csv.

namespace VS::Content {
class DataStore;

struct ModuleDataEntry {
  const char* module;  // disc path of the module file (e.g. "TITLE/TITLE.PRG")
  unsigned offset;     // byte offset in that file
  unsigned size;       // bytes to copy (sizeof the native global)
  void* target;
  unsigned capacity;
};

extern const ModuleDataEntry kModuleData[];
extern const unsigned kModuleDataCount;

// Arrays of pointers kept in the module images (generated:
// Native\Game\src\Boot\ModulePointers.cpp). Each element on the disc is a PS1
// address; the loader resolves it through the symbol map: exactly for a
// function, within the symbol's extent for data.
struct ModuleSymbol {
  const char* module;
  unsigned address;  // PS1 address
  unsigned size;     // bytes (data); 0 for a function
  void* target;      // the native function or global
  unsigned nativeSize;
  unsigned sourceElementSize;
  unsigned nativeElementSize;
};

struct ModulePointerTable {
  const char* module;
  unsigned offset;  // byte offset of the table in the module file
  unsigned count;   // pointers
  void** target;    // the native array
  unsigned capacity;
  // LFO references are original short sample/control data, even at code labels.
  const ModuleSymbol* sample_source;
};

extern const ModuleSymbol kModuleSymbols[];
extern const unsigned kModuleSymbolCount;
extern const ModulePointerTable kModulePointers[];
extern const unsigned kModulePointerCount;

[[nodiscard]] inline std::span<const ModuleDataEntry> ModuleDataEntries() {
  return {kModuleData, kModuleDataCount};
}
// Runtime state initialized on every boot, including re-entry in one process.
void ResetModuleDefaults();
// Fills the globals whose data a published catalog owns instead of a module
// image (the game defines it). Returns how many could not be filled (logged).
int LoadCatalogBackedGlobals(const DataStore& store);
[[nodiscard]] inline std::span<const ModuleSymbol> ModuleSymbols() {
  return {kModuleSymbols, kModuleSymbolCount};
}
[[nodiscard]] inline std::span<const ModulePointerTable> ModulePointerTables() {
  return {kModulePointers, kModulePointerCount};
}

bool CopyModuleDataEntry(const ModuleDataEntry& entry,
                         std::span<const unsigned char> image);

// Reading a module file again on the PS1 wrote its bytes back over every
// global in the module's image. LoadModuleData captures the bytes of every
// data symbol's native global once it has filled them, and
// RestoreModuleImageState writes them back over `module`'s globals that have
// changed since. A symbol's global must be trivially copyable unless it is in
// `typed_state`, which the caller resets by type. Returns how many globals
// were written; none until a capture.
std::size_t CaptureModuleImageState();
std::size_t RestoreModuleImageState(std::string_view module,
                                    std::span<const void* const> typed_state);
void* ResolveModuleAddress(std::span<const ModuleSymbol> symbols,
                           std::string_view module, unsigned address);
bool RelocateModulePointerTable(const ModulePointerTable& table,
                                std::span<const unsigned char> image,
                                std::span<const ModuleSymbol> symbols);

// Extents of the module-image buffers below: 32-bit words, except the
// resident LFO table, which is 16-bit samples.
inline constexpr std::size_t kBattleShadowVertexWords = 18;
inline constexpr std::size_t kBattleShadowFaceWords = 24;
inline constexpr std::size_t kBattleLimbNameWords = 38;
inline constexpr std::size_t kBattleGimmickTemplateWords = 455;
inline constexpr std::size_t kBattleTextboxFrameWords = 631;
inline constexpr std::size_t kBattleTriggerMarkerWords = 29;
inline constexpr std::size_t kBattleSkyDomeWords = 166;
inline constexpr std::size_t kResidentLfoSampleCount = 167936;

// Module-image buffers ModuleData.cpp defines and the loader fills from the
// disc; ModulePointers.cpp registers them.
extern unsigned int battleShadowVertices[kBattleShadowVertexWords];
extern unsigned int battleShadowFaces[kBattleShadowFaceWords];
extern unsigned int battleLimbNameBytes[kBattleLimbNameWords];
extern unsigned int battleGimmickTemplateBytes[kBattleGimmickTemplateWords];
extern unsigned int battleTextboxFrameBytes[kBattleTextboxFrameWords];
extern unsigned int battleTriggerMarkerBytes[kBattleTriggerMarkerWords];
extern unsigned int battleSkyDome[kBattleSkyDomeWords];
extern std::int16_t residentLfoSamples[kResidentLfoSampleCount];
}  // namespace VS::Content
