// Copied from the decomp by tools/port/copy_to_native.py; see each item's
// decomp line.
#include "Menu/Score/Records.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <string_view>

#include "Content/DataStore.hpp"
#include "Core/Log.hpp"
#include "Menu/TextBoxTextLive.hpp"
#include "Menu/VariableText.hpp"

namespace VS::Menu::Score {  // NOLINT(readability-identifier-naming)

// decomp: _miscInfo (_miscInfo@src/MENU/MENU9.PRG/238.c)

// decomp: _statDescriptions (_statDescriptions@src/MENU/MENU9.PRG/238.c)

// decomp: _statHeaders (_statHeaders@src/MENU/MENU9.PRG/238.c)

// decomp: _timeAttackDescriptions
// (_timeAttackDescriptions@src/MENU/MENU9.PRG/238.c)

// decomp: _timeAttacks (_timeAttacks@src/MENU/MENU9.PRG/238.c)

// decomp: _titleDescriptions (_titleDescriptions@src/MENU/MENU9.PRG/238.c)

// decomp: _titleText (_titleText@src/MENU/MENU9.PRG/238.c)
std::string_view RecordText(std::string_view id) {
  const auto* store = Content::DataStore::Get();
  if (!store || !store->SaveText() || id.empty()) return {};
  const auto text = store->SaveText()->catalog.Find(id);
  return text && !text->empty() ? id : std::string_view{};
}

int RecordAdvance(Framework::Context& context, std::string_view id) {
  const auto* catalog = context.host.TextCatalog();
  if (!catalog) {
    context.host.Refuse("Score label without a text catalog");
    return -1;
  }
  const auto tokens = catalog->Find(id);
  if (!tokens) {
    context.host.Refuse(tokens.error());
    return -1;
  }
  const auto font =
      VariableTextFont(id, *tokens, context.tables.glyph_widths, false);
  if (!font) {
    context.host.Refuse(font.error());
    return -1;
  }
  std::uint64_t advance = 0;
  for (const auto& token : *tokens) {
    advance += token.kind == Content::TextTokenKind::kGlyph
                   ? static_cast<std::uint32_t>(
                         font->glyphs.at(token.identity).advance)
                   : token.advance;
  }
  return static_cast<int>(
      std::min<std::uint64_t>(advance, std::numeric_limits<int>::max()));
}

Framework::MenuRow* RecordLabel(Framework::Context& context,
                                const Framework::RowPlacement& placement,
                                std::string_view id, int width, int indent) {
  const auto* catalog = context.host.TextCatalog();
  if (!catalog) {
    context.host.Refuse("Score label without a text catalog");
    return nullptr;
  }
  const auto tokens = catalog->Find(id);
  if (!tokens) {
    context.host.Refuse(tokens.error());
    return nullptr;
  }
  if (indent <= 0) {
    return Framework::SetMenuItemTokens(context, placement, id, *tokens, width);
  }
  Content::NativeText aligned{{Content::TextTokenKind::kSpacing,
                               {},
                               static_cast<std::uint32_t>(indent)}};
  aligned.insert(aligned.end(), tokens->begin(), tokens->end());
  return Framework::SetMenuItemTokens(context, placement, id, aligned, width);
}

bool RecordHelp(std::string_view id) {
  auto shown = ShowLiveInformationHelp(id);
  if (!shown) Core::LogWarn("menu.score", "{}", shown.error());
  return shown.has_value();
}
}  // namespace VS::Menu::Score
