#pragma once

#include <memory>
#include <string_view>

namespace VS::Game::Save {
struct NativeFileTextSession;

// Per-picker text assets/layouts and current prompt selection.
class NativeFileTextResources {
 public:
  NativeFileTextResources();
  ~NativeFileTextResources();
  NativeFileTextResources(const NativeFileTextResources&) = delete;
  NativeFileTextResources& operator=(const NativeFileTextResources&) = delete;

 private:
  std::unique_ptr<NativeFileTextSession> session_;

  friend void BeginNativeFileText(NativeFileTextResources& resources);
  friend void ResetNativeFileText(NativeFileTextResources& resources);
  friend void SelectNativeFileText(NativeFileTextResources& resources,
                                   std::string_view id);
  friend void DrawNativeFileText(const NativeFileTextResources& resources,
                                 bool confirmation);
};

void BeginNativeFileText();
void BeginNativeFileText(NativeFileTextResources& resources);
void ResetNativeFileText();
void ResetNativeFileText(NativeFileTextResources& resources);
void SelectNativeFileText(std::string_view id);
void SelectNativeFileText(NativeFileTextResources& resources,
                          std::string_view id);
void DrawNativeFileText(bool confirmation);
void DrawNativeFileText(const NativeFileTextResources& resources,
                        bool confirmation);
}  // namespace VS::Game::Save
