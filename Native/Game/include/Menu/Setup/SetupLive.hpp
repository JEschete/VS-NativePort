#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>
#include <functional>
#include <optional>

#include "Menu/Setup/Combination.hpp"
#include "Menu/Setup/SetupScreen.hpp"

// Binds the workshop menu (SetupScreen.hpp, Assembly.hpp, Combination.hpp) to
// the menu framework, the frame's ordering tables, the pad, Ashley's
// inventory and equipment, the item texts, the battle string context and the
// data store's workshop recipe tables, in the shape the framework's submenu
// dispatch calls. The inventory and its display order are read once a call
// and written back before each legacy call that reads them and when the call
// returns. Refusals are logged on the "menu.setup" channel.
namespace VS::Menu::Setup {
// _sydData: the recipe book _loadSyd built (pending until the menu polls it)
// and the book the combination screens read. The books come from the
// workshop recipe tables the data store loaded (#499), not the SYD files.
struct RecipeStore {
  RecipeKind kind = RecipeKind::kBlade;
  std::optional<RecipeBook> pending;
  std::optional<RecipeBook> book;
};

// One workshop session: the menu state the MENUC.PRG statics held and the
// recipe books. The framework owns the live session from the first workshop
// frame until MENUC.PRG reloads (restoring the image's statics, #544), the
// interface resets or the scene changes. Ending a session forgets a weapon
// animation request still in flight; the books go with it (the original lost
// _sydData's block on a reload).
struct Session {
  Session() = default;
  Session(const Session&) = delete;
  Session& operator=(const Session&) = delete;
  Session(Session&&) = delete;
  Session& operator=(Session&&) = delete;
  ~Session();

  State state{};
  RecipeStore recipes{};
};

// MENUC.PRG vs_menuC_exec (168.c:4550) over `session`.
int UpdateLiveSetup(Session& session, std::uint8_t& step);
// UpdateLiveSetup on the framework's `framework` context: the menu rows, the
// information box, the cursor and the menu control run on its State, and each
// call into copied code that reads the live variables opens a
// Framework::LiveCallOut.
int UpdateLiveOwnedSetup(Framework::Context& framework, Session& session,
                         std::uint8_t& step);
// Runs `call` over `session` and the live host, as UpdateLiveSetup runs the
// menu (tests and tools).
int RunLiveSetup(Session& session, const std::function<int(Context&)>& call);
}  // namespace VS::Menu::Setup
