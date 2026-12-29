#include "Render/EffectPathTrace.hpp"

#include <charconv>
#include <stdexcept>
#include <string>

#include "Core/Log.hpp"

namespace VS::Render {
std::expected<EffectPathTraceRange, std::string> EffectPathTraceRange::Parse(
    std::string_view text) {
  const auto colon = text.find(':');
  EffectPathTraceRange range{};
  const auto number = [](std::string_view value, u64& output) {
    const auto parsed =
        std::from_chars(value.data(), value.data() + value.size(), output);
    return parsed.ec == std::errc() &&
           parsed.ptr == value.data() + value.size();
  };
  if (colon == std::string_view::npos ||
      !number(text.substr(0, colon), range.first) ||
      !number(text.substr(colon + 1), range.last) || range.first == 0 ||
      range.last < range.first) {
    return std::unexpected(
        "--trace-effect-paths requires first:last positive logical ticks");
  }
  return range;
}

void EffectPathTrace::ConfigureEffectPathTrace(
    std::optional<EffectPathTraceRange> range) {
  if (range && (range->first == 0 || range->last < range->first)) {
    throw std::invalid_argument("Invalid effect-path trace range");
  }
  range_ = range;
  enabled_ = false;
}

void EffectPathTrace::SetEffectPathTraceTick(u64 tick) {
  enabled_ = range_ && tick >= range_->first && tick <= range_->last;
  if (enabled_) {
    VS::Core::LogTrace("effect-path",
                       "{{\"kind\":\"frame\",\"logical_tick\":{}}}", tick);
  }
}

EffectPathTrace& FieldEffectTrace() {
  static EffectPathTrace trace;
  return trace;
}
}  // namespace VS::Render
