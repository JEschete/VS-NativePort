#include "Menu/TextBoxFrames.hpp"

#include <algorithm>
#include <bit>
#include <utility>
#include <vector>

namespace VS::Menu {
namespace {

constexpr std::size_t kRecordBytes = 4;
constexpr std::size_t kMaximumEncodedPart = 15;
constexpr std::uint8_t kTriangleSentinel = 255;
constexpr int kByteBits = 8;
constexpr std::size_t kTriangleCorners = 3;
constexpr std::size_t kBaseFacesOffset = 3;
using FramePoint = Render::ScreenVertex;
using FramePoints = std::vector<FramePoint>;

std::int16_t ScalePoint(std::int32_t origin, int coordinate,
                        std::int32_t extent) {
  const auto scaled =
      origin + ((static_cast<std::int64_t>(coordinate) * extent) >> kByteBits);
  return std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(scaled));
}

std::array<int, 2> AlignedPoint(std::array<std::uint8_t, 2> point,
                                std::uint8_t alignment) {
  constexpr std::uint32_t kByteMask = 255;
  const auto flipped = FlipTextBoxShapePoint(
      point[0] | (static_cast<std::uint32_t>(point[1]) << kByteBits),
      alignment);
  return {static_cast<int>(flipped & kByteMask),
          static_cast<int>(flipped >> kByteBits)};
}

FramePoints TransformPoints(const FrameDefinition& frame,
                            const FrameRequest& request) {
  FramePoints points(frame.vertices.size());
  const auto transform = [&request](const std::array<int, 2>& point) {
    return FramePoint{ScalePoint(request.x, point[0], request.width),
                      ScalePoint(request.y, point[1], request.height)};
  };
  for (std::size_t index = 0; index < frame.base_vertices; ++index) {
    points[index] =
        transform(AlignedPoint(frame.vertices[index], request.alignment));
  }
  if (request.part != 0) {
    constexpr int kSignedByteBoundary = 128;
    constexpr int kByteRange = 256;
    const FramePart& part = frame.parts[request.part - 1];
    const auto anchor =
        AlignedPoint(frame.vertices[part.start_edge], request.alignment);
    for (std::size_t index = frame.base_vertices; index < frame.vertices.size();
         ++index) {
      auto relative = AlignedPoint(frame.vertices[index], request.alignment);
      for (std::size_t axis = 0; axis < relative.size(); ++axis) {
        if (relative[axis] >= kSignedByteBoundary) {
          relative[axis] -= kByteRange;
        }
        relative[axis] += anchor[axis];
      }
      points[index] = transform(relative);
    }
  }
  return points;
}

bool DrawOutline(FrameTarget& target, const FrameDefinition& frame,
                 const FramePoints& points, std::size_t selected) {
  const FramePart* part = selected == 0 ? nullptr : &frame.parts[selected - 1];
  for (std::size_t edge = 0; edge < frame.base_vertices; ++edge) {
    if (part != nullptr && edge == part->start_edge) {
      for (std::size_t added = part->first_vertex;
           added < part->first_vertex + part->vertex_count; ++added) {
        if (!target.DrawEdge(points[edge], points[added])) {
          return false;
        }
        edge = added;
      }
      if (!target.DrawEdge(points[part->resume_edge], points[edge])) {
        return false;
      }
      edge = part->resume_edge;
    }
    if (!target.DrawEdge(points[edge],
                         points[(edge + 1) % frame.base_vertices])) {
      return false;
    }
  }
  return true;
}

bool DrawFace(FrameTarget& target, const FramePoints& points,
              const FrameFace& face, std::uint8_t brightness) {
  const bool quad = face[kTriangleCorners] != kTriangleSentinel;
  const std::size_t corners = quad ? kFrameFaceCorners : kTriangleCorners;
  std::array<FramePoint, kFrameFaceCorners> vertices{};
  FramePoint minimum = points[face[0]];
  for (std::size_t corner = 0; corner < corners; ++corner) {
    vertices[corner] = points[face[corner]];
    minimum.x = std::min(minimum.x, vertices[corner].x);
    minimum.y = std::min(minimum.y, vertices[corner].y);
  }
  constexpr int kTextureTileSize = 64;
  const FramePoint origin{
      static_cast<std::int16_t>((minimum.x >> 6) * kTextureTileSize),
      static_cast<std::int16_t>((minimum.y >> 6) * kTextureTileSize)};
  std::array<Render::DrawCorner, kFrameFaceCorners> fill{};
  for (std::size_t corner = 0; corner < corners; ++corner) {
    const auto& point = vertices.at(corner);
    fill.at(corner) = {point.x,
                       point.y,
                       brightness,
                       brightness,
                       brightness,
                       static_cast<std::uint8_t>(point.x - origin.x),
                       static_cast<std::uint8_t>(point.y - origin.y)};
  }
  return target.DrawFace(std::span(fill).first(corners));
}

bool ValidFace(const FrameFace& face, std::size_t initialized_vertices) {
  for (std::size_t corner = 0; corner < face.size(); ++corner) {
    const std::size_t vertex = face[corner];
    if (corner == face.size() - 1 && vertex == kTriangleSentinel) {
      continue;
    }
    if (vertex >= initialized_vertices) {
      return false;
    }
  }
  return true;
}

}  // namespace

// decomp: F01413 func_800CD0FC (src/BATTLE/BATTLE.PRG/5BF94.c:4198).
bool DrawInformationBoxHeader(InformationBoxWorld& world, std::int32_t y,
                              std::uint32_t kind) {
  constexpr std::size_t kHeaderCount = 3;
  constexpr std::int32_t kHeaderX = 10;
  return kind >= kHeaderCount || world.DrawHeader(kind, kHeaderX, y);
}

// decomp: F01414 func_800CD158 (src/BATTLE/BATTLE.PRG/5BF94.c:4207).
bool DrawInformationBoxBackdrop(InformationBoxWorld& world) {
  constexpr std::int32_t kScreenWidth = 320;
  constexpr std::int32_t kScreenHeight = 240;
  constexpr std::uint32_t kMinimumRows = 4;
  constexpr std::uint32_t kMaximumRows = 16;
  constexpr std::uint32_t kFullBrightness = 128;
  constexpr std::int32_t kLineHeight = 13;
  constexpr std::int32_t kMargin = 4;
  constexpr std::int32_t kHeaderOffset = 7;
  const auto box = world.ReadBox();
  const auto edge = box.frame_height;
  // Wrapped text can put the inner edge on the far half of the screen.
  const bool top = box.y == 0;
  std::int32_t y = top ? edge : kScreenHeight - edge;
  // The original loads these byte fields unsigned, then clamps an unsigned
  // count.
  const auto requested = static_cast<std::uint32_t>(
      static_cast<std::uint8_t>(box.line_count) * kLineHeight + kMargin - edge);
  const auto count = std::clamp(requested, kMinimumRows, kMaximumRows);
  for (std::uint32_t row = 0; row < count; ++row) {
    const auto brightness = static_cast<std::uint8_t>(
        ((count - row) * kFullBrightness) / (count + 1));
    if (!world.DrawFramebufferRow(0, y, kScreenWidth, brightness)) {
      return false;
    }
    y += top ? -1 : 1;
    if (y < 0 || y >= kScreenHeight) break;
  }
  if (top) {
    return y < 0 || y >= kScreenHeight ||
           world.DrawBlackFill(0, 0, kScreenWidth, y + 1);
  }
  if (y >= 0 && y < kScreenHeight &&
      !world.DrawBlackFill(0, y, kScreenWidth, kScreenHeight - y)) {
    return false;
  }
  const auto current = world.ReadBox();
  if (current.state == static_cast<std::uint8_t>(current.open_duration) + 1) {
    return DrawInformationBoxHeader(
        world, y - kHeaderOffset,
        static_cast<std::uint32_t>(current.flags.frame_shape) - 1);
  }
  return true;
}

// decomp: F01415 func_800CD3A0 (src/BATTLE/BATTLE.PRG/5BF94.c:4262).
std::uint32_t FlipTextBoxShapePoint(std::uint32_t packed_shape_point,
                                    std::uint32_t flip_axes) {
  constexpr std::uint32_t kByteMask = 255;
  constexpr std::uint32_t kSecondByteMask = 0xFF00;
  auto point = packed_shape_point;
  if ((flip_axes & 1) != 0) {
    point =
        (point & kByteMask) | ((kByteMask - (point >> kByteBits)) << kByteBits);
  }
  if ((flip_axes & 2) != 0) {
    point = (~point & kByteMask) | (point & kSecondByteMask);
  }
  return point;
}

// decomp: BATTLE.PRG func_800CD3E4 (src/BATTLE/BATTLE.PRG/5BF94.c:4280).
std::expected<FrameDefinition, FrameDecodeError> DecodeTextBoxFrame(
    std::span<const std::uint8_t> bytes) {
  if (bytes.size() < kRecordBytes) {
    return std::unexpected(FrameDecodeError::kTruncated);
  }
  const std::size_t vertex_count = bytes[0];
  const std::size_t part_count = bytes[1];
  FrameDefinition frame;
  frame.base_vertices = bytes[2];
  frame.base_faces = bytes[kBaseFacesOffset];
  const std::size_t vertex_offset = (part_count + 1) * kRecordBytes;
  const std::size_t face_offset = vertex_offset + vertex_count * 2;
  if (bytes.size() < face_offset) {
    return std::unexpected(FrameDecodeError::kTruncated);
  }
  if (frame.base_vertices == 0 || frame.base_vertices > vertex_count) {
    return std::unexpected(FrameDecodeError::kVertexCount);
  }
  std::size_t next_vertex = frame.base_vertices;
  std::size_t next_face = frame.base_faces;
  for (std::size_t index = 0; index < part_count; ++index) {
    const auto record = bytes.subspan((index + 1) * kRecordBytes, kRecordBytes);
    FramePart part{record[0], record[1], next_vertex,
                   record[2], next_face, record[kBaseFacesOffset]};
    if (part.start_edge >= frame.base_vertices ||
        part.resume_edge >= frame.base_vertices ||
        part.resume_edge < part.start_edge) {
      return std::unexpected(FrameDecodeError::kOutline);
    }
    next_vertex += part.vertex_count;
    next_face += part.face_count;
    frame.parts.push_back(part);
  }
  if (next_vertex > vertex_count) {
    return std::unexpected(FrameDecodeError::kVertexCount);
  }
  if (next_face > (bytes.size() - face_offset) / kRecordBytes) {
    return std::unexpected(FrameDecodeError::kTruncated);
  }
  for (std::size_t index = 0; index < vertex_count; ++index) {
    frame.vertices.push_back({bytes[vertex_offset + index * 2],
                              bytes[vertex_offset + index * 2 + 1]});
  }
  for (std::size_t index = 0; index < next_face; ++index) {
    const auto record =
        bytes.subspan(face_offset + index * kRecordBytes, kRecordBytes);
    frame.faces.push_back(
        {record[0], record[1], record[2], record[kBaseFacesOffset]});
  }
  if (const auto valid = ValidateTextBoxFrame(frame); !valid) {
    return std::unexpected(valid.error());
  }
  return frame;
}

std::expected<void, FrameDecodeError> ValidateTextBoxFrame(
    const FrameDefinition& frame) {
  const std::size_t vertex_count = frame.vertices.size();
  if (frame.base_vertices == 0 || frame.base_vertices > vertex_count) {
    return std::unexpected(FrameDecodeError::kVertexCount);
  }
  std::size_t next_vertex = frame.base_vertices;
  std::size_t next_face = frame.base_faces;
  for (const FramePart& part : frame.parts) {
    if (part.start_edge >= frame.base_vertices ||
        part.resume_edge >= frame.base_vertices ||
        part.resume_edge < part.start_edge) {
      return std::unexpected(FrameDecodeError::kOutline);
    }
    if (part.first_vertex != next_vertex || part.first_face != next_face) {
      return std::unexpected(FrameDecodeError::kVertexCount);
    }
    next_vertex += part.vertex_count;
    next_face += part.face_count;
  }
  if (next_vertex > vertex_count) {
    return std::unexpected(FrameDecodeError::kVertexCount);
  }
  if (next_face != frame.faces.size()) {
    return std::unexpected(FrameDecodeError::kTruncated);
  }
  for (std::size_t index = 0; index < frame.faces.size(); ++index) {
    const std::size_t initialized =
        index < frame.base_faces ? frame.base_vertices : vertex_count;
    if (!ValidFace(frame.faces[index], initialized)) {
      return std::unexpected(FrameDecodeError::kFace);
    }
  }
  return {};
}

// decomp: BATTLE.PRG func_800CD3E4 (src/BATTLE/BATTLE.PRG/5BF94.c:4280).
std::expected<void, FrameDecodeError> DrawTextBoxFrame(
    FrameTarget& target, std::span<const std::uint8_t> bytes,
    const FrameRequest& request) {
  const auto frame = DecodeTextBoxFrame(bytes);
  if (!frame) {
    return std::unexpected(frame.error());
  }
  return DrawTextBoxFrameDefinition(target, *frame, request);
}

std::expected<void, FrameDecodeError> DrawTextBoxFrameDefinition(
    FrameTarget& target, const FrameDefinition& frame_definition,
    const FrameRequest& request) {
  if (const auto valid = ValidateTextBoxFrame(frame_definition); !valid) {
    return std::unexpected(valid.error());
  }
  const FrameDefinition* const frame = &frame_definition;
  if (request.part > kMaximumEncodedPart) {
    return std::unexpected(FrameDecodeError::kSelectedPart);
  }
  auto effective = request;
  if (effective.part > frame->parts.size()) {
    effective.part = 0;
  }
  const auto points = TransformPoints(*frame, effective);
  if (!DrawOutline(target, *frame, points, effective.part)) {
    return std::unexpected(FrameDecodeError::kCapacity);
  }
  for (std::size_t index = 0; index < frame->faces.size(); ++index) {
    bool selected = index < frame->base_faces;
    if (!selected && effective.part != 0) {
      const auto& part = frame->parts[effective.part - 1];
      selected =
          index >= part.first_face && index - part.first_face < part.face_count;
    }
    if (selected &&
        !DrawFace(target, points, frame->faces[index], request.brightness)) {
      return std::unexpected(FrameDecodeError::kCapacity);
    }
  }
  return {};
}

}  // namespace VS::Menu
