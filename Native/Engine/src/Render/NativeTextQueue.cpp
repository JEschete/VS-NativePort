#include <memory>
#include <stdexcept>
#include <utility>

#include "Render/FieldTextLive.hpp"
#include "Render/NativeTextDraw.hpp"

namespace VS::Render {
void ResetQueuedNativeText() { ReplaceFieldTextOverlay({}); }

void QueueLiveNativeText(std::span<const NativeTextDraw> draws,
                         const std::shared_ptr<const TextureInstance>& atlas) {
  auto quads = NativeTextGeometry(draws, atlas);
  if (!quads) throw std::runtime_error(quads.error());
  ReplaceFieldTextOverlay(*std::move(quads));
}
}  // namespace VS::Render
