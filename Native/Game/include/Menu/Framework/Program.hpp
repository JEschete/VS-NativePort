#pragma once

#include <concepts>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <optional>

namespace VS::Menu::Framework {
// The programs the framework loads into the menu overlay slots: MAINMENU.PRG
// and each MENU*.PRG. The original's reload of a program re-read its image, so
// the screens and state that program held end with the reload.
enum class MenuProgram : std::uint8_t {
  kMainMenu,
  kMenu0,
  kMenu1,
  kMenu2,
  kMenu3,
  kMenu4,
  kMenu5,
  kMenu7,
  kMenu8,
  kMenu9,
  kMenuA,
  kMenuB,
  kMenuC,
  kMenuD,
  kMenuE,
  kMenuF,
};

// The program whose image starts at a disc LBA, if any.
[[nodiscard]] std::optional<MenuProgram> ProgramAt(int lba);

// The programs whose reload ends a state instance.
class ProgramSet {
 public:
  constexpr ProgramSet(std::initializer_list<MenuProgram> programs) {
    for (const MenuProgram program : programs) {
      bits_ |= Bit(program);
    }
  }

  [[nodiscard]] constexpr bool Contains(MenuProgram program) const {
    return (bits_ & Bit(program)) != 0;
  }

 private:
  [[nodiscard]] static constexpr std::uint32_t Bit(MenuProgram program) {
    return std::uint32_t{1} << static_cast<unsigned>(program);
  }

  std::uint32_t bits_ = 0;
};

// State a module keeps while its program stays loaded, as that program's
// statics did. T::kPrograms names the programs whose reload ends it; it starts
// from its member initializers, and T::Release, when present, releases its
// outside resources before it ends (and aborts when they cannot be released).
template <class T>
concept ProgramStateType = std::default_initializable<T> && requires {
  { T::kPrograms } -> std::convertible_to<ProgramSet>;
};

namespace detail {
class ProgramStateSlot {
 public:
  explicit ProgramStateSlot(ProgramSet programs) : programs_(programs) {}
  ProgramStateSlot(const ProgramStateSlot&) = delete;
  ProgramStateSlot& operator=(const ProgramStateSlot&) = delete;
  ProgramStateSlot(ProgramStateSlot&&) = delete;
  ProgramStateSlot& operator=(ProgramStateSlot&&) = delete;
  virtual ~ProgramStateSlot() = default;

  virtual void Release() = 0;
  [[nodiscard]] ProgramSet Programs() const { return programs_; }

 private:
  ProgramSet programs_;
};

template <ProgramStateType T>
class TypedProgramStateSlot final : public ProgramStateSlot {
 public:
  TypedProgramStateSlot() : ProgramStateSlot(T::kPrograms) {}

  void Release() override {
    if constexpr (requires(T& owned) { owned.Release(); }) {
      state.Release();
    }
  }

  T state{};
};

// Adds a slot to the framework's store. `cache` is the accessor's pointer to
// it, which EndProgramState clears when the slot ends.
ProgramStateSlot& AddProgramState(std::unique_ptr<ProgramStateSlot> slot,
                                  ProgramStateSlot** cache);
}  // namespace detail

// The framework-owned instance of T, entered on first use.
template <ProgramStateType T>
[[nodiscard]] T& ProgramState() {
  static constinit detail::ProgramStateSlot* slot = nullptr;
  if (slot == nullptr) {
    detail::AddProgramState(
        std::make_unique<detail::TypedProgramStateSlot<T>>(), &slot);
  }
  return static_cast<detail::TypedProgramStateSlot<T>*>(slot)->state;
}

// Ends every state instance `program`'s reload ends, newest first: each
// releases its outside resources and the next use starts a fresh one.
void EndProgramState(MenuProgram program);
}  // namespace VS::Menu::Framework
