#include "Save/MemoryCard/CardImage.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <filesystem>
#include <format>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Core/Log.hpp"
#include "Platform/Paths.hpp"

namespace VS::Save::MemoryCard {
namespace {
namespace fs = std::filesystem;
using Bytes = std::vector<std::byte>;
using Chain = std::vector<std::size_t>;
using Chains = std::array<Chain, kSlotCount>;

// PSX-SPX, Memory Card Data Format. Links are zero-based indices into the
// directory; physical block zero holds the directory itself.
constexpr std::size_t kAllocationBytes = 0x2000;
constexpr std::size_t kCardBytes = (kDirectoryCapacity + 1) * kAllocationBytes;
constexpr auto kSaveBlocks = 1 + (kSaveImageBytes - 1) / kAllocationBytes;
constexpr std::size_t kSaveAllocation = kSaveBlocks * kAllocationBytes;
constexpr std::size_t kWriteTest = kAllocationBytes / kRecordBytes - 1;
constexpr std::size_t kFirstBrokenSector = kDirectoryCapacity + 1;
constexpr std::size_t kBrokenSectorCount = 20;
constexpr std::uint32_t kNoSector = 0xFFFFFFFF;
constexpr std::uint32_t kFirst = 0x51;
constexpr std::uint32_t kMiddle = 0x52;
constexpr std::uint32_t kLast = 0x53;
constexpr std::uint32_t kFree = 0xA0;
constexpr std::uint16_t kEnd = 0xFFFF;
constexpr std::size_t kSizeOffset = 4;
constexpr std::size_t kLinkOffset = 8;
constexpr std::size_t kNameOffset = 10;
constexpr std::size_t kChecksum = kRecordBytes - 1;

static_assert(std::endian::native == std::endian::little);

template <typename T>
T Load(std::span<const std::byte> bytes, std::size_t offset) {
  T value{};
  std::memcpy(&value, bytes.subspan(offset, sizeof(T)).data(), sizeof(T));
  return value;
}

template <typename T>
void Store(std::span<std::byte> bytes, std::size_t offset, T value) {
  std::memcpy(bytes.subspan(offset, sizeof(T)).data(), &value, sizeof(T));
}

template <typename T>
std::span<T> Frame(std::span<T> card, std::size_t index) {
  return card.subspan(index * kRecordBytes, kRecordBytes);
}

std::byte Checksum(std::span<const std::byte> frame) {
  std::byte result{};
  for (const auto value : frame.first(kChecksum)) result ^= value;
  return result;
}

bool ValidNumber(int number) {
  return number >= 1 && number <= static_cast<int>(kSlotCount);
}

std::string SaveName(int number) {
  const auto path = BuildSaveFilename(0, number);
  const std::string_view name(path.data());
  return std::string(name.substr(name.find(':') + 1));
}

struct Entry {
  std::uint32_t state = 0;
  std::uint32_t size = 0;
  std::uint16_t next = kEnd;
  std::string name{};
};
using Entries = std::array<Entry, kDirectoryCapacity>;

std::expected<Entries, std::string> ReadEntries(
    std::span<const std::byte> card) {
  const auto header = Frame(card, 0);
  constexpr std::array kMagic{std::byte{'M'}, std::byte{'C'}};
  if (!std::ranges::equal(header.first(kMagic.size()), kMagic) ||
      !std::ranges::all_of(header.first(kChecksum).subspan(2),
                           [](std::byte b) { return b == std::byte{}; })) {
    return std::unexpected("Invalid memory card header");
  }
  Entries entries;
  std::set<std::string> names;
  for (std::size_t index = 0; index < kFirstBrokenSector + kBrokenSectorCount;
       ++index) {
    const auto frame = Frame(card, index);
    if (Checksum(frame) != frame[kChecksum]) {
      return std::unexpected(
          std::format("Invalid memory card checksum in frame {}", index));
    }
    if (index == 0) continue;
    const auto state = Load<std::uint32_t>(frame, 0);
    if (index >= kFirstBrokenSector) {
      if (state != kNoSector) {
        return std::unexpected("Remapped memory card sectors are unsupported");
      }
      continue;
    }

    auto& entry = entries.at(index - 1);
    entry.state = state;
    entry.size = Load<std::uint32_t>(frame, kSizeOffset);
    entry.next = Load<std::uint16_t>(frame, kLinkOffset);
    const auto name = frame.subspan(kNameOffset, kDirectoryNameBytes + 1);
    if (state != kFirst) {
      // Never reclaim deleted or otherwise ambiguous allocations.
      if ((state != kFree && state != kMiddle && state != kLast) ||
          (state == kFree && entry.next != kEnd) || entry.size != 0 ||
          !std::ranges::all_of(name,
                               [](std::byte b) { return b == std::byte{}; })) {
        return std::unexpected("Unsupported memory card block allocation");
      }
      continue;
    }
    if (entry.size == 0 || entry.size > kDirectoryCapacity * kAllocationBytes ||
        entry.size % kAllocationBytes != 0) {
      return std::unexpected("Invalid memory card file size");
    }
    constexpr unsigned char kLastAscii = 0x7F;
    for (const auto value : name) {
      if (value == std::byte{}) break;
      const auto ch = std::to_integer<unsigned char>(value);
      if (ch < ' ' || ch > kLastAscii || ch == '*' || ch == '?') {
        return std::unexpected("Invalid memory card filename");
      }
      entry.name.push_back(static_cast<char>(ch));
    }
    if (entry.name.empty() || entry.name.size() > kDirectoryNameBytes ||
        !names.insert(entry.name).second) {
      return std::unexpected(
          "Missing, unterminated or duplicate card filename");
    }
  }
  return entries;
}

std::uint32_t BlockState(std::size_t position, std::size_t count) {
  if (position == 0) return kFirst;
  return position + 1 == count ? kLast : kMiddle;
}

std::expected<Chains, std::string> ReadChains(const Entries& entries) {
  Chains chains;
  std::array<bool, kDirectoryCapacity> claimed{};
  auto prefix = SaveName(1);
  prefix.pop_back();
  for (std::size_t start = 0; start < entries.size(); ++start) {
    const auto& file = entries.at(start);
    if (file.state != kFirst) continue;
    Chain chain;
    const auto count = file.size / kAllocationBytes;
    auto block = start;
    for (std::size_t pos = 0; pos < count; ++pos) {
      if (block >= entries.size() || claimed.at(block)) {
        return std::unexpected("Broken or shared memory card block chain");
      }
      const auto& entry = entries.at(block);
      if (entry.state != BlockState(pos, count) ||
          (pos + 1 == count && entry.next != kEnd)) {
        return std::unexpected("Memory card chain disagrees with file size");
      }
      claimed.at(block) = true;
      chain.push_back(block);
      block = entry.next;
    }

    if (!file.name.starts_with(prefix)) continue;
    // The in-game scan accepts longer names with the same suffix. Transfers
    // must not mistake them, or an interrupted temporary save, for a slot.
    const auto slot = ParseSaveFileNumber(file.name);
    if (!slot || slot->temporary || file.name != SaveName(slot->number) ||
        file.size != kSaveAllocation) {
      return std::unexpected("Temporary or unsupported save file: " +
                             file.name);
    }
    chains.at(static_cast<std::size_t>(slot->number - 1)) = std::move(chain);
  }
  for (std::size_t block = 0; block < entries.size(); ++block) {
    if (!claimed.at(block) && entries.at(block).state != kFree) {
      return std::unexpected("Orphaned memory card block");
    }
  }
  return chains;
}

void WriteEntry(std::span<std::byte> card, std::size_t block,
                const Entry& entry) {
  auto frame = Frame(card, block + 1);
  std::ranges::fill(frame, std::byte{});
  Store(frame, 0, entry.state);
  Store(frame, kSizeOffset, entry.size);
  Store(frame, kLinkOffset, entry.next);
  std::ranges::copy(std::as_bytes(std::span(entry.name)),
                    frame.subspan(kNameOffset).begin());
  frame[kChecksum] = Checksum(frame);
}

Chain Allocate(std::span<std::byte> card, int number) {
  Chain chain;
  for (std::size_t block = 0;
       block < kDirectoryCapacity && chain.size() < kSaveBlocks; ++block) {
    if (Load<std::uint32_t>(Frame(card, block + 1), 0) == kFree) {
      chain.push_back(block);
    }
  }
  if (chain.size() != kSaveBlocks) return {};

  for (std::size_t pos = 0; pos < chain.size(); ++pos) {
    Entry entry{.state = BlockState(pos, chain.size())};
    if (pos == 0) {
      entry.name = SaveName(number);
      entry.size = kSaveAllocation;
    }
    if (pos + 1 < chain.size()) {
      entry.next = static_cast<std::uint16_t>(chain.at(pos + 1));
    }
    const auto block = chain.at(pos);
    WriteEntry(card, block, entry);
    std::ranges::fill(
        card.subspan((block + 1) * kAllocationBytes, kAllocationBytes),
        std::byte{});
  }
  return chain;
}

struct CloseFile {
  void operator()(HANDLE handle) const {
    if (!CloseHandle(handle)) {
      Core::LogWarn("Save", "Closing memory card handle failed: {}",
                    GetLastError());
    }
  }
};
using File = std::unique_ptr<void, CloseFile>;

std::string FileError(std::string_view action, const fs::path& path) {
  const auto error = static_cast<int>(GetLastError());
  return std::format("{} '{}': {}", action, Platform::PathText(path),
                     std::system_category().message(error));
}

struct CardPath {
  fs::path path;
  std::vector<File> parents;
};

std::expected<CardPath, std::string> CheckPath(const fs::path& input) {
  if (input.empty() || input.native().contains(L'\0') ||
      input.relative_path().native().contains(L':')) {
    return std::unexpected("Invalid memory card path");
  }
  std::error_code error;
  CardPath checked;
  checked.path = fs::absolute(input, error).lexically_normal();
  const auto& path = checked.path;
  if (error || path.root_name().native().size() != 2 ||
      GetDriveTypeW(path.root_path().c_str()) == DRIVE_REMOTE) {
    return std::unexpected("Select a local memory card file");
  }
  const auto ext = path.extension();
  if (CompareStringOrdinal(ext.c_str(), -1, L".srm", -1, TRUE) != CSTR_EQUAL &&
      CompareStringOrdinal(ext.c_str(), -1, L".mcd", -1, TRUE) != CSTR_EQUAL) {
    return std::unexpected("Select a raw .srm or .mcd memory card");
  }

  // Pin each ancestor without delete sharing so a junction cannot be swapped
  // in between validation, backup and publication.
  auto parent = path.root_path();
  for (const auto& part : path.parent_path().relative_path()) {
    parent /= part;
    const auto raw = CreateFileW(
        parent.c_str(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (raw == INVALID_HANDLE_VALUE) {
      return std::unexpected(FileError("Open card directory", parent));
    }
    checked.parents.emplace_back(raw);
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(raw, &info) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
      return std::unexpected("Card directory must not be a link or junction");
    }
  }
  return checked;
}

struct Snapshot {
  File file;
  std::array<std::uint32_t, kFileIdentityWords> identity{};
  Bytes bytes;
};

// Do not publish over an 8.3 alias, or over a path that was renamed away
// while the backup was being flushed.
bool StillNamed(HANDLE file, const fs::path& path) {
  const auto expected = L"\\\\?\\" + path.native();
  std::wstring actual(expected.size() + 1, L'\0');
  const auto length = GetFinalPathNameByHandleW(
      file, actual.data(), static_cast<DWORD>(actual.size()), VOLUME_NAME_DOS);
  return length == expected.size() &&
         CompareStringOrdinal(actual.c_str(), -1, expected.c_str(), -1, TRUE) ==
             CSTR_EQUAL;
}

std::expected<Snapshot, std::string> ReadCard(const fs::path& path,
                                              DWORD sharing) {
  const auto raw =
      CreateFileW(path.c_str(), GENERIC_READ, sharing, nullptr, OPEN_EXISTING,
                  FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
  if (raw == INVALID_HANDLE_VALUE) {
    return std::unexpected(FileError("Open memory card", path));
  }
  Snapshot snapshot;
  snapshot.file.reset(raw);
  BY_HANDLE_FILE_INFORMATION info{};
  if (GetFileType(raw) != FILE_TYPE_DISK ||
      !GetFileInformationByHandle(raw, &info) || info.nNumberOfLinks != 1 ||
      (info.dwFileAttributes &
       (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) != 0 ||
      !StillNamed(raw, path)) {
    return std::unexpected(
        "Memory card must be a regular file without aliases");
  }
  if (info.nFileSizeHigh != 0 || info.nFileSizeLow != kCardBytes) {
    return std::unexpected("Expected a raw 128 KiB memory card");
  }
  snapshot.identity = {info.dwVolumeSerialNumber, info.nFileIndexHigh,
                       info.nFileIndexLow};
  snapshot.bytes.resize(kCardBytes);
  DWORD count = 0;
  if (!ReadFile(raw, snapshot.bytes.data(), kCardBytes, &count, nullptr)) {
    return std::unexpected(FileError("Read memory card", path));
  }
  if (count != kCardBytes) {
    return std::unexpected("Incomplete memory card read");
  }
  return snapshot;
}

void Discard(HANDLE file) {
  FILE_DISPOSITION_INFO discard{TRUE};
  if (!SetFileInformationByHandle(file, FileDispositionInfo, &discard,
                                  sizeof(discard))) {
    Core::LogWarn("Save", "Removing staged card failed: {}", GetLastError());
  }
}

std::expected<File, std::string> WriteNew(const fs::path& path,
                                          const Bytes& bytes) {
  const auto raw =
      CreateFileW(path.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
                  FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
  if (raw == INVALID_HANDLE_VALUE) {
    return std::unexpected(FileError("Create card file", path));
  }
  File file(raw);
  if (GetFileType(raw) != FILE_TYPE_DISK) {
    return std::unexpected("Invalid card file destination");
  }
  DWORD count = 0;
  if (!WriteFile(raw, bytes.data(), kCardBytes, &count, nullptr) ||
      count != kCardBytes || !FlushFileBuffers(raw)) {
    const auto error = FileError("Write and flush card file", path);
    Discard(raw);
    return std::unexpected(error);
  }
  return file;
}

// Rename the same handle we flushed; never reopen or delete a staging path by
// name. POSIX replacement keeps our read handle on the old bytes until commit.
std::expected<void, std::string> Publish(HANDLE file, const fs::path& path,
                                         bool replace) {
  FILE_RENAME_INFO rename{};
  if (replace) {
    rename.Flags =
        FILE_RENAME_FLAG_REPLACE_IF_EXISTS | FILE_RENAME_FLAG_POSIX_SEMANTICS;
  }
  const auto name = std::as_bytes(std::span(path.native()));
  rename.FileNameLength = static_cast<DWORD>(name.size());
  Bytes buffer(sizeof(rename) + name.size());
  std::memcpy(buffer.data(), &rename, sizeof(rename));
  std::ranges::copy(
      name,
      std::span(buffer).subspan(offsetof(FILE_RENAME_INFO, FileName)).begin());
  if (!SetFileInformationByHandle(
          file, replace ? FileRenameInfoEx : FileRenameInfo, buffer.data(),
          static_cast<DWORD>(buffer.size()))) {
    const auto error = FileError("Publish memory card", path);
    Discard(file);
    return std::unexpected(error);
  }
  return {};
}
}  // namespace

std::expected<CardImage, std::string> CardImage::Open(const fs::path& path) {
  const auto checked = CheckPath(path);
  if (!checked) return std::unexpected(checked.error());
  auto snapshot = ReadCard(checked->path, FILE_SHARE_READ);
  if (!snapshot) return std::unexpected(snapshot.error());
  const auto entries = ReadEntries(snapshot->bytes);
  if (!entries) return std::unexpected(entries.error());
  auto chains = ReadChains(*entries);
  if (!chains) return std::unexpected(chains.error());
  CardImage card;
  card.chains_ = std::move(*chains);
  card.source_ = checked->path;
  card.identity_ = snapshot->identity;
  card.bytes_ = snapshot->bytes;
  card.original_ = std::move(snapshot->bytes);
  return card;
}

CardImage CardImage::Blank() {
  CardImage card;
  card.bytes_.resize(kCardBytes);
  const auto bytes = std::span(card.bytes_);
  auto header = Frame(bytes, 0);
  header[0] = std::byte{'M'};
  header[1] = std::byte{'C'};
  header[kChecksum] = Checksum(header);
  std::ranges::copy(header, Frame(bytes, kWriteTest).begin());
  for (std::size_t block = 0; block < kDirectoryCapacity; ++block) {
    WriteEntry(bytes, block, Entry{.state = kFree});
  }
  for (std::size_t i = 0; i < kBrokenSectorCount; ++i) {
    auto frame = Frame(bytes, kFirstBrokenSector + i);
    Store(frame, 0, kNoSector);
    Store(frame, kLinkOffset, kEnd);
    frame[kChecksum] = Checksum(frame);
  }
  return card;
}

bool CardImage::HasFile(int number) const {
  return bytes_.size() == kCardBytes && ValidNumber(number) &&
         !chains_.at(static_cast<std::size_t>(number - 1)).empty();
}

std::expected<Bytes, std::string> CardImage::Read(int number) const {
  if (!HasFile(number)) return std::unexpected("Save file not found on card");
  Bytes image(kSaveImageBytes);
  auto remaining = std::span(image);
  for (const auto block : chains_.at(static_cast<std::size_t>(number - 1))) {
    const auto size = std::min(kAllocationBytes, remaining.size());
    std::ranges::copy(
        std::span(bytes_).subspan((block + 1) * kAllocationBytes, size),
        remaining.begin());
    remaining = remaining.subspan(size);
  }
  return image;
}

std::expected<void, std::string> CardImage::Put(int number,
                                                ConstSaveImage image,
                                                bool overwrite) {
  if (bytes_.size() != kCardBytes) return std::unexpected("No card loaded");
  if (!ValidNumber(number)) return std::unexpected("Choose a file from 1 to 5");
  auto& chain = chains_.at(static_cast<std::size_t>(number - 1));
  if (chain.empty()) {
    chain = Allocate(bytes_, number);
    if (chain.empty()) {
      return std::unexpected("Memory card needs three free blocks");
    }
  } else if (!overwrite) {
    return std::unexpected("Card file already exists; confirm overwrite");
  }
  std::span<const std::byte> remaining = image;
  for (const auto block : chain) {
    const auto size = std::min(kAllocationBytes, remaining.size());
    std::ranges::copy(remaining.first(size),
                      std::span(bytes_)
                          .subspan((block + 1) * kAllocationBytes, size)
                          .begin());
    remaining = remaining.subspan(size);
  }
  return {};
}

std::expected<void, std::string> CardImage::Commit(const fs::path& path) const {
  if (bytes_.size() != kCardBytes) return std::unexpected("No card loaded");
  const auto checked = CheckPath(path);
  if (!checked) return std::unexpected(checked.error());
  const auto& target = checked->path;
  const bool replace = !source_.empty();
  if (replace && target != source_) {
    return std::unexpected("Reopen the selected card before replacing it");
  }

  FILETIME time{};
  GetSystemTimePreciseAsFileTime(&time);
  auto sibling = target;
  sibling += std::format(L".{:08x}{:08x}-{}", time.dwHighDateTime,
                         time.dwLowDateTime, GetCurrentProcessId());
  auto temporary = sibling;
  temporary += L".tmp";
  auto staged = WriteNew(temporary, bytes_);
  if (!staged) return std::unexpected(staged.error());
  if (!replace) return Publish(staged->get(), target, false);

  // Exclude other readers and writers for the full compare/backup/replace.
  const auto current = ReadCard(target, FILE_SHARE_DELETE);
  if (!current || current->identity != identity_ ||
      current->bytes != original_) {
    Discard(staged->get());
    return std::unexpected(current ? "Memory card changed; reopen and retry"
                                   : current.error());
  }
  sibling += L".bak";
  const auto backup = WriteNew(sibling, original_);
  if (!backup) {
    Discard(staged->get());
    return std::unexpected("Cannot back up memory card: " + backup.error());
  }
  if (!StillNamed(current->file.get(), target)) {
    Discard(staged->get());
    return std::unexpected("Memory card moved; reopen and retry");
  }
  return Publish(staged->get(), target, true);
}

}  // namespace VS::Save::MemoryCard
