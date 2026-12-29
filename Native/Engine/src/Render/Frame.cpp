#include "Render/DrawList.hpp"
#include "Render/FieldTextLive.hpp"
#include "Render/Render.hpp"

// decomp: vs_scratch (src/include/scratch.h:23): the frame's drawing context.
VS::Render::FrameScratch VS::Render::frameScratch{};

namespace VS::Render {
void AbandonFieldFrame() {
  static_cast<void>(GameFrameDrawList().Abandon());
  static_cast<void>(GameFrameTextureCopies().Abandon());
  ResetRoomPictures();
}
}  // namespace VS::Render
