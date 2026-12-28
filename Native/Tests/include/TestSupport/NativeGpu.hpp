#pragma once

#include <SDL3/SDL.h>

#include <memory>
#include <stdexcept>

#include "Render/NativeRenderer.hpp"

namespace VS::test_support {
struct NativeVideo {
  NativeVideo() {
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
      throw std::runtime_error(SDL_GetError());
    }
  }
  ~NativeVideo() { SDL_QuitSubSystem(SDL_INIT_VIDEO); }
};

struct GpuFixture {
  NativeVideo video;
  std::unique_ptr<SDL_GPUDevice, decltype(&SDL_DestroyGPUDevice)> device{
      SDL_CreateGPUDevice(
          SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL, true,
          nullptr),
      SDL_DestroyGPUDevice};
  Render::NativeRenderer renderer;

  GpuFixture() {
    if (!device) throw std::runtime_error(SDL_GetError());
    const auto initialized = renderer.Init(device.get());
    if (!initialized) throw std::runtime_error(initialized.error());
  }
};
}  // namespace VS::test_support
