#pragma once

#include <cstdint>
#include <initializer_list>
#include <utility>

#include "Content/EffectPackage.hpp"
#include "Effects/Instance.hpp"
#include "Effects/SpawnRequest.hpp"

namespace VS::test_support {
// Owns a test effect script, which an instance runs the way it runs a bound
// package's script. Instances point at it, so it stays where it was built.
class EffectProgramScope {
 public:
  EffectProgramScope(std::initializer_list<Content::EffectInstruction> script)
      : script_(script) {}
  explicit EffectProgramScope(Effects::LiveEffectScript script)
      : script_(std::move(script)) {}
  EffectProgramScope(const EffectProgramScope&) = delete;
  EffectProgramScope& operator=(const EffectProgramScope&) = delete;
  EffectProgramScope(EffectProgramScope&&) = delete;
  EffectProgramScope& operator=(EffectProgramScope&&) = delete;
  ~EffectProgramScope() = default;

  [[nodiscard]] const Effects::LiveEffectScript* Script() const {
    return &script_;
  }

  // An instance running the script from instruction `index`.
  [[nodiscard]] Effects::LiveEffectInstance InstanceAt(
      std::uint16_t index) const {
    Effects::LiveEffectInstance instance{};
    instance.script = &script_;
    instance.script_index = index;
    return instance;
  }

 private:
  Effects::LiveEffectScript script_;
};
}  // namespace VS::test_support
