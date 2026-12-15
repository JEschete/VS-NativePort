#pragma once

#include <cstddef>
#include <span>
#include <string_view>

// The behavior (Effects::BehaviorCatalog) each EFFECT\EFFPURGE.BIN entry point
// runs (#216). The original's entry points are renderer addresses in the PLG
// module its effect loads; the native runtime runs a named behavior in their
// place, so the effect package converter names each package's renderer slots
// with these names. A name is a behavior template (PLGnnn.<Template>), which
// effects loading other PLG files may share.
namespace VS::Extract {

// The entry points EFFPURGE.BIN lists.
inline constexpr std::size_t kEffectEntryPointCount = 343;

// Each entry point's behavior name; empty where the original's address is 0.
[[nodiscard]] std::span<const std::string_view, kEffectEntryPointCount>
EffectEntryPointBehaviors();

}  // namespace VS::Extract
