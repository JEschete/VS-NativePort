#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/MpdFields.hpp"
#include "Content/RoomGeometryLayout.hpp"

namespace VS::test_support {

// The canonical geometry section `layout` describes
// (Content/RoomGeometryLayout.hpp): the group count, each group record's
// polygon block offset and each block's triangle and quad counts; every other
// byte is zero. Empty for a layout without groups.
[[nodiscard]] inline std::vector<std::byte> CanonicalRoomGeometry(
    const Content::RoomGeometryLayout& layout) {
  std::vector<std::byte> bytes(Content::RoomGeometryBytes(layout));
  if (bytes.empty()) {
    return bytes;
  }
  Content::mpd::PutU32(bytes, 0,
                       static_cast<std::uint32_t>(layout.groups.size()));
  for (std::uint32_t group = 0; group < layout.groups.size(); ++group) {
    const auto block = Content::RoomGeometryBlockOffset(layout, group);
    if (!block) {
      FAIL(block.error());
      return {};
    }
    Content::mpd::PutU32(bytes,
                         Content::RoomGeometryGroupOffset(group) +
                             Content::kRoomGeometryBlockOffsetAt,
                         static_cast<std::uint32_t>(*block));
    Content::mpd::PutU32(bytes, *block, layout.groups[group].triangles);
    Content::mpd::PutU32(bytes, *block + 4, layout.groups[group].quads);
  }
  return bytes;
}

}  // namespace VS::test_support
