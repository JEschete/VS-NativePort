#pragma once

#include <expected>
#include <optional>
#include <string>
#include <string_view>

#include "Core/Types.hpp"

namespace VS::Render {
struct EffectPathTraceRange {
  u64 first;
  u64 last;
  static std::expected<EffectPathTraceRange, std::string> Parse(
      std::string_view text);
};

class EffectPathTrace {
 public:
  void ConfigureEffectPathTrace(std::optional<EffectPathTraceRange> range);
  void SetEffectPathTraceTick(u64 tick);
  [[nodiscard]] bool IsEffectPathTraceEnabled() const { return enabled_; }

 private:
  std::optional<EffectPathTraceRange> range_;
  bool enabled_ = false;
};

EffectPathTrace& FieldEffectTrace();
}  // namespace VS::Render
