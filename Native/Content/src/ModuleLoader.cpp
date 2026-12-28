#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/DataAccess.hpp"
#include "Content/DataStore.hpp"
#include "Content/ModuleData.hpp"
#include "Core/Log.hpp"

namespace {

using VS::u32;
using VS::u64;
using VS::u8;
using VS::usize;
using VS::Content::DataStore;
namespace Content = VS::Content;

constexpr std::string_view kResidentModule = "SLUS_010.40";

// Every data symbol's native bytes at the last capture, by symbol index.
std::vector<std::vector<u8>> capturedImageState;

// Module files read once per start-up.
class Modules {
 public:
  explicit Modules(const DataStore& store) : store_(store) {}

  const std::vector<u8>& Get(const char* module) {
    auto it = images_.find(module);
    if (it == images_.end()) {
      std::vector<u8> bytes;
      if (const DataStore::Entry* entry = store_.Find(module)) {
        if (auto all = store_.ReadAll(*entry)) {
          bytes = std::move(*all);
        }
      }
      if (bytes.empty()) {
        VS::Core::LogError("content", "module data: {} not extracted", module);
      }
      it = images_.emplace(module, std::move(bytes)).first;
    }
    return it->second;
  }

  usize Count() const { return images_.size(); }

 private:
  const DataStore& store_;
  std::map<std::string, std::vector<u8>, std::less<>> images_;
};

// PS1 address -> native pointer, searching the table's own module, then the
// resident one.
class SymbolMap {
 public:
  explicit SymbolMap(std::span<const VS::Content::ModuleSymbol> symbols) {
    for (const VS::Content::ModuleSymbol& symbol : symbols) {
      if (symbol.module != nullptr) {
        by_module_[symbol.module].push_back(&symbol);
      }
    }
    for (auto& [module, list] : by_module_) {
      std::ranges::sort(list, {}, &VS::Content::ModuleSymbol::address);
    }
  }

  void* Resolve(std::string_view module, u32 address) const {
    if (void* target = ResolveIn(module, address)) {
      return target;
    }
    return module == kResidentModule ? nullptr
                                     : ResolveIn(kResidentModule, address);
  }

 private:
  void* ResolveIn(std::string_view module, u32 address) const {
    auto it = by_module_.find(module);
    if (it == by_module_.end()) {
      return nullptr;
    }
    const auto& list = it->second;
    auto at = std::ranges::upper_bound(list, address, {},
                                       &VS::Content::ModuleSymbol::address);
    if (at == list.begin()) {
      return nullptr;
    }
    const VS::Content::ModuleSymbol* symbol = *(at - 1);
    if (symbol->target == nullptr) {
      return nullptr;
    }
    if (symbol->address == address) {
      return symbol->target;
    }
    const u64 offset = static_cast<u64>(address) - symbol->address;
    if (offset < symbol->size && symbol->sourceElementSize != 0 &&
        symbol->nativeElementSize != 0) {
      const u64 element = offset / symbol->sourceElementSize;
      const u64 within = offset % symbol->sourceElementSize;
      if (within != 0 &&
          symbol->sourceElementSize != symbol->nativeElementSize) {
        return nullptr;
      }
      const u64 native_offset = element * symbol->nativeElementSize + within;
      if (native_offset < symbol->nativeSize) {
        return static_cast<u8*>(symbol->target) + native_offset;
      }
    }
    return nullptr;
  }

  std::map<std::string, std::vector<const VS::Content::ModuleSymbol*>,
           std::less<>>
      by_module_;
};

int LoadData(Modules& modules) {
  int failed = 0;
  for (const VS::Content::ModuleDataEntry& entry :
       VS::Content::ModuleDataEntries()) {
    const std::vector<u8>& image = modules.Get(entry.module);
    if (!Content::CopyModuleDataEntry(entry, image)) {
      if (!image.empty()) {
        VS::Core::LogError(
            "content",
            "module data: {} +0x{:X} ({} bytes, capacity {}) is invalid",
            entry.module, entry.offset, entry.size, entry.capacity);
      }
      ++failed;
      continue;
    }
  }
  return failed;
}

class SamplePrograms {
 public:
  explicit SamplePrograms(const VS::Content::ModuleSymbol& source)
      : source_(source) {}

  bool Valid(std::string_view module) const {
    return source_.module != nullptr && module == source_.module &&
           source_.target != nullptr && source_.size >= sizeof(std::int16_t) &&
           source_.size <= source_.nativeSize && source_.address % 2 == 0 &&
           reinterpret_cast<std::uintptr_t>(source_.target) %
                   alignof(std::int16_t) ==
               0 &&
           source_.sourceElementSize == sizeof(std::int16_t) &&
           source_.nativeElementSize == sizeof(std::int16_t);
  }

  bool Contains(std::int64_t address) const {
    const auto offset = address - static_cast<std::int64_t>(source_.address);
    return offset >= 0 && offset % kSampleBytes == 0 &&
           static_cast<u64>(offset) + sizeof(std::int16_t) <= source_.size;
  }

  void* Resolve(u32 address, unsigned selector) {
    const auto [entry, inserted] = bounded_.try_emplace(address, false);
    if (inserted) entry->second = Bounded(address);
    if (!entry->second) {
      VS::Core::LogDebug(
          "content",
          "LFO selector {} at 0x{:08X} leaves source sample data; "
          "selection is unavailable",
          selector, address);
      return nullptr;
    }
    return static_cast<u8*>(source_.target) + (address - source_.address);
  }

 private:
  std::optional<std::int16_t> Read(std::int64_t address) const {
    if (!Contains(address)) return std::nullopt;
    std::int16_t value = 0;
    const auto offset = static_cast<usize>(address - source_.address);
    std::memcpy(&value, static_cast<const u8*>(source_.target) + offset,
                sizeof value);
    return value;
  }

  bool Bounded(u32 address) const {
    std::set<std::int64_t> visited;
    std::int64_t cursor = address;
    while (visited.insert(cursor).second) {
      const auto first = Read(cursor);
      if (!first) return false;
      if (*first == 0) {
        const auto second = Read(cursor + kSampleBytes);
        if (!second) return false;
        if (*second == 0) {
          const auto jump = Read(cursor + 2 * kSampleBytes);
          if (!jump) return false;
          cursor += static_cast<std::int64_t>(*jump) * kSampleBytes;
        }
      }
      if (!Read(cursor)) return false;
      cursor += kSampleBytes;
    }
    return true;
  }

  static constexpr std::int64_t kSampleBytes = 2;
  const VS::Content::ModuleSymbol& source_;
  std::map<u32, bool> bounded_;
};

bool RelocateTable(const VS::Content::ModulePointerTable& table,
                   std::span<const u8> image, const SymbolMap& symbols) {
  if (table.module == nullptr ||
      (table.count != 0 && table.target == nullptr) ||
      table.count > table.capacity ||
      static_cast<u64>(table.offset) +
              static_cast<u64>(table.count) * sizeof(u32) >
          image.size()) {
    VS::Core::LogError(
        "content",
        "pointer table {} +0x{:X}: {} entries exceed source or capacity {}",
        table.module ? table.module : "<missing>", table.offset, table.count,
        table.capacity);
    return false;
  }
  std::optional<SamplePrograms> samples;
  if (table.sample_source != nullptr) {
    samples.emplace(*table.sample_source);
    if (!samples->Valid(table.module)) {
      VS::Core::LogError("content",
                         "LFO table {} has an invalid sample-data owner",
                         table.module);
      return false;
    }
  }
  std::vector<void*> resolved(table.count);
  unsigned unresolved = 0;
  for (unsigned index = 0; index < table.count; ++index) {
    std::array<u8, sizeof(u32)> address_bytes{};
    std::ranges::copy(
        image.subspan(table.offset + static_cast<usize>(index) * sizeof(u32),
                      sizeof(u32)),
        address_bytes.begin());
    const u32 address = std::bit_cast<u32>(address_bytes);
    if (address == 0) {
      resolved[index] = nullptr;
      continue;
    }
    if (samples) {
      if (!samples->Contains(address)) {
        VS::Core::LogError(
            "content",
            "LFO table {} selector {} address 0x{:08X} is outside "
            "source sample data",
            table.module, index, address);
        ++unresolved;
      } else {
        resolved[index] = samples->Resolve(address, index);
      }
      continue;
    }
    resolved[index] = symbols.Resolve(table.module, address);
    if (address != 0 && resolved[index] == nullptr) {
      VS::Core::LogError(
          "content",
          "pointer table {} +0x{:X}: [{}] 0x{:08X} has no safe native mapping",
          table.module, table.offset, index, address);
      ++unresolved;
    }
  }
  if (unresolved != 0) {
    return false;
  }
  std::ranges::copy(resolved, table.target);
  return true;
}

int RelocatePointers(Modules& modules) {
  const SymbolMap symbols(VS::Content::ModuleSymbols());
  int failed = 0;
  for (const VS::Content::ModulePointerTable& table :
       VS::Content::ModulePointerTables()) {
    if (!RelocateTable(table, modules.Get(table.module), symbols)) {
      ++failed;
    }
  }
  return failed;
}

}  // namespace

namespace VS::Content {

bool CopyModuleDataEntry(const ModuleDataEntry& entry,
                         std::span<const unsigned char> image) {
  if (entry.target == nullptr || entry.size > entry.capacity ||
      static_cast<u64>(entry.offset) + entry.size > image.size()) {
    return false;
  }
  if (entry.size != 0) {
    std::ranges::copy(image.subspan(entry.offset, entry.size),
                      static_cast<u8*>(entry.target));
  }
  return true;
}

std::size_t CaptureModuleImageState() {
  const std::span<const ModuleSymbol> symbols = ModuleSymbols();
  capturedImageState.assign(symbols.size(), {});
  std::size_t bytes = 0;
  for (std::size_t index = 0; index < symbols.size(); ++index) {
    const ModuleSymbol& symbol = symbols[index];
    if (symbol.size == 0 || symbol.target == nullptr) continue;
    const std::span<const u8> global(static_cast<const u8*>(symbol.target),
                                     symbol.nativeSize);
    capturedImageState[index].assign(global.begin(), global.end());
    bytes += global.size();
  }
  return bytes;
}

std::size_t RestoreModuleImageState(std::string_view module,
                                    std::span<const void* const> typed_state) {
  const std::span<const ModuleSymbol> symbols = ModuleSymbols();
  if (capturedImageState.size() != symbols.size()) return 0;
  std::size_t restored = 0;
  for (std::size_t index = 0; index < symbols.size(); ++index) {
    const ModuleSymbol& symbol = symbols[index];
    const std::vector<u8>& bytes = capturedImageState[index];
    if (bytes.empty() || symbol.module == nullptr || symbol.module != module ||
        std::ranges::find(typed_state, symbol.target) != typed_state.end()) {
      continue;
    }
    const std::span<u8> global(static_cast<u8*>(symbol.target), bytes.size());
    // Unchanged globals, constant data among them, are left untouched.
    if (std::ranges::equal(bytes, global)) continue;
    std::ranges::copy(bytes, global.begin());
    VS::Core::LogTrace("content", "module image {}: restored 0x{:08X}", module,
                       symbol.address);
    ++restored;
  }
  return restored;
}

void* ResolveModuleAddress(std::span<const ModuleSymbol> symbols,
                           std::string_view module, unsigned address) {
  return SymbolMap(symbols).Resolve(module, address);
}

bool RelocateModulePointerTable(const ModulePointerTable& table,
                                std::span<const unsigned char> image,
                                std::span<const ModuleSymbol> symbols) {
  return RelocateTable(table, image, SymbolMap(symbols));
}

}  // namespace VS::Content

int VS::Content::LoadModuleData(void) {
  const DataStore* store = DataStore::Get();
  if (store == nullptr) {
    VS::Core::LogError("content", "module data: no extracted data");
    return static_cast<int>(VS::Content::kModuleDataCount +
                            VS::Content::kModulePointerCount);
  }
  Modules modules(*store);
  ResetModuleDefaults();
  const int data_failed = LoadData(modules) + LoadCatalogBackedGlobals(*store);
  const int pointers_failed = RelocatePointers(modules);
  const std::size_t captured = VS::Content::CaptureModuleImageState();
  VS::Core::LogInfo(
      "content",
      "module data: {} globals, {} pointer tables ({} symbols) from {} "
      "modules; {} failed; {} image state bytes captured",
      VS::Content::kModuleDataCount, VS::Content::kModulePointerCount,
      VS::Content::kModuleSymbolCount, modules.Count(),
      data_failed + pointers_failed, captured);
  return data_failed + pointers_failed;
}
