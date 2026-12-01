// The MENUF.PRG results screens' DIS files.
#include "Menu/Results/TimeAttack.hpp"

#include <cstdint>

#include "Content/DiscLayout.hpp"
#include "Content/DiscQueue.hpp"

using VS::Content::disc::LocateAs;

namespace VS::Menu::Results {
// decomp: _disFiles (_disFiles@src/MENU/MENUF.PRG/3B8.c)
const VS::Content::DiscFile kDisFiles[kDisFileCount] = {
    LocateAs<VS::Content::DiscFile>("SMALL/RANK.DIS"),
    LocateAs<VS::Content::DiscFile>("SMALL/TIME.DIS"),
    LocateAs<VS::Content::DiscFile>("SMALL/ATTACK.DIS"),
    LocateAs<VS::Content::DiscFile>("SMALL/IQ.DIS"),
    LocateAs<VS::Content::DiscFile>("SMALL/ESC.DIS"),
};
}  // namespace VS::Menu::Results
