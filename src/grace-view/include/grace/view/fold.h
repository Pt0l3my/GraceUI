// fold.h: words as a search compares them (D505). Whoever looks for a name types it as their keyboard has it: without
// its capitals, its accents or its curled apostrophe. The browser view's fold.ts holds the same table, and both run
// fixtures/fold-cases.json, so the two views find the same.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace grace::view {

// Letters to lower case and without their marks, over the letters GraceUI's faces draw (ASCII, Latin-1 and Latin
// Extended-A, D139); a letter that is two in plain writing as two (ae, oe, th, ss, ij); a mark that comes after its
// letter as nothing; quotes and dashes as the keyboard has them. Every other byte as it is.
std::string fold(std::string_view text);

// What is typed in a search, word by word and folded: each has to be found, wherever it stands and in whichever order
// (D537).
std::vector<std::string> typed_words(std::string_view typed);

}  // namespace grace::view
