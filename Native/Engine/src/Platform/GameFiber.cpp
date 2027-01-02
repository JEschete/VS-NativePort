#include "Platform/GameFiber.hpp"

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <ucontext.h>
#include <unistd.h>

#include <cerrno>
#include <limits>
#include <memory>
#include <stdexcept>
#include <system_error>
#endif

#include <exception>
#include <utility>

#if __has_feature(address_sanitizer)
#include <sanitizer/common_interface_defs.h>
#endif

#include "Core/Log.hpp"
#include "Platform/CrashHandler.hpp"

namespace VS::Platform {

namespace {
thread_local GameFiber* currentFiber = nullptr;
#ifdef _WIN32
// The exception code of every MSVC C++ throw ('msc').
constexpr u32 kCppExceptionCode = 0xE06D7363;
#endif
}  // namespace

#ifndef _WIN32
struct GameFiber::Contexts {
  ucontext_t host{};
  ucontext_t game{};
  void* mapping = MAP_FAILED;
  usize bytes = 0;

  ~Contexts() {
    if (mapping != MAP_FAILED && munmap(mapping, bytes) != 0) {
      VS::Core::LogError("fiber", "Cannot release game stack ({})", errno);
    }
  }

  static void Switch(ucontext_t& from, ucontext_t& to) {
    if (swapcontext(&from, &to) != 0) {
      VS::Core::LogError("fiber", "Cannot switch game context ({})", errno);
      std::terminate();
    }
  }
};
#endif

GameFiber::GameFiber(Entry entry, usize stack_bytes) : m_entry_(entry) {
#ifdef _WIN32
  m_host_ =
      IsThreadAFiber() ? GetCurrentFiber() : ConvertThreadToFiber(nullptr);
  m_fiber_ = CreateFiber(stack_bytes, &GameFiber::Start, this);
  if (m_fiber_ == nullptr) {
    VS::Core::LogError("fiber", "CreateFiber failed ({})", GetLastError());
    m_finished_ = true;
    return;
  }
#if __has_feature(address_sanitizer)
  ULONG_PTR low = 0;
  ULONG_PTR high = 0;
  GetCurrentThreadStackLimits(&low, &high);
  m_host_stack_.bottom = reinterpret_cast<const void*>(low);
  m_host_stack_.bytes = high - low;
  // Discover the OS-owned stack before the first instrumented switch.
  SwitchToFiber(m_fiber_);
#endif
#else
  contexts_ = std::make_unique<Contexts>();
  auto& state = *contexts_;
  const auto page = sysconf(_SC_PAGESIZE);
  if (page <= 0 || stack_bytes < static_cast<usize>(page) ||
      stack_bytes >
          std::numeric_limits<usize>::max() - static_cast<usize>(page)) {
    throw std::invalid_argument("invalid game fiber stack size");
  }
  // Keep one inaccessible page below the downward-growing x86-64 stack.
  state.bytes = stack_bytes + static_cast<usize>(page);
  state.mapping = mmap(nullptr, state.bytes, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0);
  if (state.mapping == MAP_FAILED ||
      mprotect(state.mapping, static_cast<usize>(page), PROT_NONE) != 0 ||
      getcontext(&state.game) != 0) {
    throw std::system_error(errno, std::generic_category(), "game fiber");
  }
  state.game.uc_stack.ss_sp = static_cast<std::byte*>(state.mapping) + page;
  state.game.uc_stack.ss_size = stack_bytes;
  state.game.uc_link = &state.host;
  makecontext(&state.game, &GameFiber::Start, 0);
#if __has_feature(address_sanitizer)
  m_game_stack_.bottom = state.game.uc_stack.ss_sp;
  m_game_stack_.bytes = stack_bytes;
#endif
#endif
}

GameFiber::~GameFiber() {
  // Deleting the running fiber would end its thread under the game's frames.
  if (InGame()) {
    std::terminate();
  }
  // Start has already logged any exception this discards.
  Unwind();
#ifdef _WIN32
  if (m_fiber_ != nullptr) {
    DeleteFiber(m_fiber_);
  }
#endif
  if (currentFiber == this) {
    currentFiber = nullptr;
  }
}

void GameFiber::SwitchIn() {
  GameFiber* const previous = currentFiber;
  currentFiber = this;
#if __has_feature(address_sanitizer)
  __sanitizer_start_switch_fiber(&m_host_stack_.fake_stack,
                                 m_game_stack_.bottom, m_game_stack_.bytes);
#endif
#ifdef _WIN32
  SwitchToFiber(m_fiber_);
#else
  Contexts::Switch(contexts_->host, contexts_->game);
#endif
#if __has_feature(address_sanitizer)
  __sanitizer_finish_switch_fiber(m_host_stack_.fake_stack,
                                  &m_game_stack_.bottom, &m_game_stack_.bytes);
#endif
  currentFiber = previous;
}

bool GameFiber::Resume() {
  if (m_finished_) {
    return false;
  }
  if (InGame()) {
    VS::Core::LogError("fiber", "the game fiber cannot resume itself");
    return true;
  }
  m_started_ = true;
  SwitchIn();
  if (m_failure_) {
    std::rethrow_exception(std::exchange(m_failure_, nullptr));
  }
  return !m_finished_;
}

void GameFiber::Cancel() {
  if (m_finished_) {
    return;
  }
  if (InGame()) {
    VS::Core::LogError("fiber", "the game fiber cannot cancel itself");
    return;
  }
  if (Unwind()) {
    VS::Core::LogWarn("fiber", "discarding the game's exception on cancel");
  }
}

bool GameFiber::Unwind() noexcept {
  if (m_finished_) {
    return false;
  }
  m_cancel_requested_ = true;
  if (!m_started_) {
    m_cancelled_ = true;
    m_finished_ = true;
    return false;
  }
  // The pending wait throws FiberCancelled; waits reached while it unwinds
  // return at once, so the fiber comes back only once it has finished.
  SwitchIn();
  return std::exchange(m_failure_, nullptr) != nullptr;
}

void GameFiber::YieldToHost() {
  GameFiber* const fiber = currentFiber;
  if (!InGame()) {
    return;
  }
  if (!fiber->m_cancel_requested_) {
#if __has_feature(address_sanitizer)
    __sanitizer_start_switch_fiber(&fiber->m_game_stack_.fake_stack,
                                   fiber->m_host_stack_.bottom,
                                   fiber->m_host_stack_.bytes);
#endif
#ifdef _WIN32
    SwitchToFiber(fiber->m_host_);
#else
    Contexts::Switch(fiber->contexts_->game, fiber->contexts_->host);
#endif
#if __has_feature(address_sanitizer)
    __sanitizer_finish_switch_fiber(fiber->m_game_stack_.fake_stack,
                                    &fiber->m_host_stack_.bottom,
                                    &fiber->m_host_stack_.bytes);
#endif
  }
  // A destructor that waits while the cancellation unwinds just continues.
  if (fiber->m_cancel_requested_ && std::uncaught_exceptions() == 0) {
    throw FiberCancelled{};
  }
}

#ifdef _WIN32
// Start's catch handlers run only after the throwing frames are unwound; this
// filter runs while they are still on the stack, so it can log the throw site.
void GameFiber::RunEntry(GameFiber* fiber) {
  __try {
    fiber->m_entry_();
    // NOLINTNEXTLINE(whitespace/parens)
  } __except (fiber->LogThrowSite(GetExceptionCode())) {
  }
}

int GameFiber::LogThrowSite(u32 code) const {
  if (code == kCppExceptionCode && !m_cancel_requested_) {
    LogCallStack("game fiber exception thrown here");
  }
  return EXCEPTION_CONTINUE_SEARCH;
}

bool GameFiber::InGame() {
  return currentFiber != nullptr && GetCurrentFiber() == currentFiber->m_fiber_;
}
#else
bool GameFiber::InGame() { return currentFiber != nullptr; }
#endif

#if __has_feature(address_sanitizer)
__attribute__((no_sanitize("address")))
#endif
#ifdef _WIN32
void __stdcall GameFiber::Start(void* self) {
  auto* fiber = static_cast<GameFiber*>(self);
#else
void GameFiber::Start() {
  auto* fiber = currentFiber;
#endif
#if __has_feature(address_sanitizer)
#ifdef _WIN32
  ULONG_PTR low = 0;
  ULONG_PTR high = 0;
  GetCurrentThreadStackLimits(&low, &high);
  fiber->m_game_stack_.bottom = reinterpret_cast<const void*>(low);
  fiber->m_game_stack_.bytes = high - low;
  SwitchToFiber(fiber->m_host_);
#endif
  __sanitizer_finish_switch_fiber(fiber->m_game_stack_.fake_stack,
                                  &fiber->m_host_stack_.bottom,
                                  &fiber->m_host_stack_.bytes);
#endif
  // Nothing may leave a fiber's start routine: an exception ends the entry
  // here and the host sees it from Resume().
  try {
#ifdef _WIN32
    RunEntry(fiber);
#else
    fiber->m_entry_();
#endif
    VS::Core::LogInfo("fiber", "game entry returned");
  } catch (const FiberCancelled&) {
    fiber->m_cancelled_ = true;
    VS::Core::LogInfo("fiber", "game cancelled; its frames unwound");
  } catch (const std::exception& error) {
    VS::Core::LogError("fiber", "game failed: {}", error.what());
    fiber->m_failure_ = std::current_exception();
  } catch (...) {
    VS::Core::LogError("fiber", "game failed with a nonstandard exception");
    fiber->m_failure_ = std::current_exception();
  }
  fiber->m_finished_ = true;
  // a fiber must never return: hand control back for good
  for (;;) {
#if __has_feature(address_sanitizer)
    __sanitizer_start_switch_fiber(nullptr, fiber->m_host_stack_.bottom,
                                   fiber->m_host_stack_.bytes);
#endif
#ifdef _WIN32
    SwitchToFiber(fiber->m_host_);
#else
    Contexts::Switch(fiber->contexts_->game, fiber->contexts_->host);
#endif
  }
}

}  // namespace VS::Platform
