#pragma once

#include <cstdint>
#include <memory>

namespace VS::Platform {

class ProgressWatchdog {
 public:
  explicit ProgressWatchdog(bool enabled);
  ~ProgressWatchdog();
  void Pulse(std::uint64_t tick);
  ProgressWatchdog(const ProgressWatchdog&) = delete;
  ProgressWatchdog& operator=(const ProgressWatchdog&) = delete;

 private:
  struct State;
  std::unique_ptr<State> m_state_;
};

// Logs unhandled termination. Windows also records structured exceptions
// and source lines; Linux leaves fatal signals to the system core handler.
void InstallCrashHandler();

// Logs the current call stack (symbolized) under `why`: for errors that are not
// crashes, to find the caller.
void LogCallStack(const char* why);
void LogAddress(const void* address);

#ifdef _WIN32
// Development aid: a hardware write watchpoint on `bytes` (1, 2, 4 or 8) at
// `address` for the calling thread; each write logs the writing code's stack.
// One watchpoint at a time; null clears it.
void WatchWrites(const void* address, int bytes);
#endif

}  // namespace VS::Platform
