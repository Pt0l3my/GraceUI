// SPDX-License-Identifier: MIT
// The name a given file is saved under (D464): plain characters, an archive or text by its ending, never a device's.
#include <doctest/doctest.h>

#include <string>

#include "grace/serve/downloads.h"

using namespace grace::serve;

TEST_CASE("a given file's name: plain characters, an archive or text, never a path or a device (D464)") {
  for (const std::string& good : {
           std::string("EldenNet logs 2026-12-25.7z"), std::string("a.txt"), std::string("7.zip"),
           std::string("lamp_report-2.json"), std::string("roster.v2.toml"), std::string("console.txt"),
           std::string("com.txt"), std::string("com10.txt"), std::string(kMaxFileName - 4, 'n') + ".zip",
       }) {
    CAPTURE(good);
    CHECK(file_name_ok(good));
  }
  for (const std::string& bad : {
           std::string(), std::string(".7z"), std::string(".hidden.txt"), std::string(" a.txt"), std::string("-a.txt"),
           std::string("a"), std::string("a.exe"), std::string("a.html"), std::string("a.TXT"), std::string("a.txt "),
           std::string("a.txt."), std::string("a.7z.lnk"), std::string("../a.txt"), std::string("a/b.txt"),
           std::string("a\\b.txt"), std::string("c:a.txt"), std::string("a\".txt"), std::string("a\r\nb.txt"),
           std::string("a\0.txt", 6), std::string("caf\xC3\xA9.txt"), std::string("a%20b.txt"),
           std::string("nul.txt"), std::string("CON.7z"), std::string("Com1.txt"), std::string("lpt9.log.txt"),
           std::string("aux .txt"), std::string(kMaxFileName - 3, 'n') + ".zip",
       }) {
    CAPTURE(bad);
    CHECK_FALSE(file_name_ok(bad));
  }
}
