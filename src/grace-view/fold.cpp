// fold.cpp: words as a search compares them (D505). See fold.h.
#include "grace/view/fold.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>

namespace grace::view {
namespace {

struct Plain {
  std::uint16_t first, last;
  std::string_view to;
};

// In order, for the search below; fold.ts has the same rows. What is left out stands as it is: the signs for times
// and divided by, and every other script.
constexpr Plain kPlain[] = {
    {0x00A0, 0x00A0, " "},  {0x00C0, 0x00C5, "a"},  {0x00C6, 0x00C6, "ae"}, {0x00C7, 0x00C7, "c"},
    {0x00C8, 0x00CB, "e"},  {0x00CC, 0x00CF, "i"},  {0x00D0, 0x00D0, "d"},  {0x00D1, 0x00D1, "n"},
    {0x00D2, 0x00D6, "o"},  {0x00D8, 0x00D8, "o"},  {0x00D9, 0x00DC, "u"},  {0x00DD, 0x00DD, "y"},
    {0x00DE, 0x00DE, "th"}, {0x00DF, 0x00DF, "ss"}, {0x00E0, 0x00E5, "a"},  {0x00E6, 0x00E6, "ae"},
    {0x00E7, 0x00E7, "c"},  {0x00E8, 0x00EB, "e"},  {0x00EC, 0x00EF, "i"},  {0x00F0, 0x00F0, "d"},
    {0x00F1, 0x00F1, "n"},  {0x00F2, 0x00F6, "o"},  {0x00F8, 0x00F8, "o"},  {0x00F9, 0x00FC, "u"},
    {0x00FD, 0x00FD, "y"},  {0x00FE, 0x00FE, "th"}, {0x00FF, 0x00FF, "y"},  {0x0100, 0x0105, "a"},
    {0x0106, 0x010D, "c"},  {0x010E, 0x0111, "d"},  {0x0112, 0x011B, "e"},  {0x011C, 0x0123, "g"},
    {0x0124, 0x0127, "h"},  {0x0128, 0x0131, "i"},  {0x0132, 0x0133, "ij"}, {0x0134, 0x0135, "j"},
    {0x0136, 0x0138, "k"},  {0x0139, 0x0142, "l"},  {0x0143, 0x0148, "n"},  {0x0149, 0x0149, "'n"},
    {0x014A, 0x014B, "n"},  {0x014C, 0x0151, "o"},  {0x0152, 0x0153, "oe"}, {0x0154, 0x0159, "r"},
    {0x015A, 0x0161, "s"},  {0x0162, 0x0167, "t"},  {0x0168, 0x0173, "u"},  {0x0174, 0x0175, "w"},
    {0x0176, 0x0178, "y"},  {0x0179, 0x017E, "z"},  {0x017F, 0x017F, "s"},  {0x0300, 0x036F, ""},
    {0x2010, 0x2015, "-"},  {0x2018, 0x201B, "'"},  {0x201C, 0x201F, "\""},
};

const Plain* plain_of(std::uint32_t code) {
  const Plain* row = std::lower_bound(std::begin(kPlain), std::end(kPlain), code,
                                      [](const Plain& p, std::uint32_t c) { return p.last < c; });
  return row != std::end(kPlain) && row->first <= code ? row : nullptr;
}

}  // namespace

std::string fold(std::string_view text) {
  const auto byte = [&](std::size_t i) { return i < text.size() ? static_cast<unsigned char>(text[i]) : 0u; };
  const auto follows = [&](std::size_t i) { return (byte(i) & 0xC0u) == 0x80u; };
  std::string out;
  out.reserve(text.size());
  for (std::size_t i = 0; i < text.size();) {
    const unsigned lead = byte(i);
    std::size_t length = 1;
    std::uint32_t code = 0;  // 0: a byte that begins none of the table's letters, kept as it is
    if (lead >= 'A' && lead <= 'Z') {
      out.push_back(static_cast<char>(lead - 'A' + 'a'));
      ++i;
      continue;
    }
    if (lead >= 0xC2u && lead <= 0xDFu && follows(i + 1)) {
      length = 2;
      code = ((lead & 0x1Fu) << 6) | (byte(i + 1) & 0x3Fu);
    } else if (lead >= 0xE1u && lead <= 0xEFu && follows(i + 1) && follows(i + 2)) {
      length = 3;
      code = ((lead & 0x0Fu) << 12) | ((byte(i + 1) & 0x3Fu) << 6) | (byte(i + 2) & 0x3Fu);
    }
    const Plain* const row = code != 0 ? plain_of(code) : nullptr;
    out.append(row != nullptr ? row->to : text.substr(i, length));
    i += length;
  }
  return out;
}

std::vector<std::string> typed_words(std::string_view typed) {
  constexpr std::string_view kBlank = " \t\r\n";
  const std::string plain = fold(typed);
  std::vector<std::string> out;
  for (std::size_t at = plain.find_first_not_of(kBlank); at != std::string::npos;) {
    const std::size_t end = std::min(plain.find_first_of(kBlank, at), plain.size());
    out.push_back(plain.substr(at, end - at));
    at = plain.find_first_not_of(kBlank, end);
  }
  return out;
}

}  // namespace grace::view
