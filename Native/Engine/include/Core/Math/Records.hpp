#pragma once

#include <cstddef>
#include <cstdint>

// The original vector and matrix records (libgte's SVECTOR, VECTOR, DVECTOR,
// CVECTOR and MATRIX) with their names and layouts. Ported structures that
// keep the original layout hold these fields; the typed math converts them at
// its boundary (PositionOf, MatrixOf, TransformOf). They carry no GTE register
// state. Plan section 6.1 replaces them with typed value types.
namespace VS::Core::Math {

// Keep the Win32 calling convention without widening records on LP64.
#ifdef _WIN32
using Word = long;  // NOLINT(runtime/int, google-runtime-int): Win32 ABI word
#else
using Word = std::int32_t;
#endif

// Rotation rows and columns, and translation components.
inline constexpr std::size_t kRecordAxes = 3;

inline constexpr std::size_t kRecordWordBytes = 4;
inline constexpr std::size_t kSvectorRecordBytes = 8;
inline constexpr std::size_t kVectorRecordBytes = 16;
inline constexpr std::size_t kDvectorRecordBytes = 4;
inline constexpr std::size_t kCvectorRecordBytes = 4;
inline constexpr std::size_t kMatrixRecordBytes = 32;

struct SVECTOR {
  std::int16_t vx, vy, vz, pad;
};

struct VECTOR {
  Word vx, vy, vz, pad;
};

struct DVECTOR {
  std::int16_t vx, vy;
};

struct CVECTOR {
  std::uint8_t r, g, b, cd;
};

struct MATRIX {
  std::int16_t m[kRecordAxes][kRecordAxes];
  Word t[kRecordAxes];
};

// Each record ends with its last field, so no field has moved.
static_assert(sizeof(Word) == kRecordWordBytes);
static_assert(sizeof(SVECTOR) == kSvectorRecordBytes &&
              offsetof(SVECTOR, pad) == sizeof(SVECTOR) - sizeof(SVECTOR::pad));
static_assert(sizeof(VECTOR) == kVectorRecordBytes &&
              offsetof(VECTOR, pad) == sizeof(VECTOR) - sizeof(VECTOR::pad));
static_assert(sizeof(DVECTOR) == kDvectorRecordBytes &&
              offsetof(DVECTOR, vy) == sizeof(DVECTOR) - sizeof(DVECTOR::vy));
static_assert(sizeof(CVECTOR) == kCvectorRecordBytes &&
              offsetof(CVECTOR, cd) == sizeof(CVECTOR) - sizeof(CVECTOR::cd));
static_assert(sizeof(MATRIX) == kMatrixRecordBytes &&
              offsetof(MATRIX, t) == sizeof(MATRIX) - sizeof(MATRIX::t));

}  // namespace VS::Core::Math
