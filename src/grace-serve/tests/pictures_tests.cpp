// SPDX-License-Identifier: MIT
// The picture route's path (D370): a registered space's name and a picture key, parsed strictly, nothing else.
#include <doctest/doctest.h>

#include <string>

#include "grace/serve/pictures.h"

using namespace grace::serve;

TEST_CASE("a picture's path is a space's name and a picture key, parsed strictly (D370)") {
  PicturePath p;
  REQUIRE(parse_picture_path("/api/picture/eldennet/j3.s41", p));
  CHECK(p.space == "eldennet");
  CHECK(p.key == "j3.s41");
  REQUIRE(parse_picture_path("/api/picture/demo/year.con", p));  // a device's name after the first '.' is a key's
  CHECK(p.key == "year.con");
  const std::string longest = "/api/picture/" + std::string(64, 's') + "/" + std::string(64, 'k');
  CHECK(parse_picture_path(longest, p));
  for (const std::string& bad : {
           std::string("/api/picture/demo"),                    // no key
           std::string("/api/picture/demo/"),                   // an empty key
           std::string("/api/picture//j3.s41"),                 // an empty space
           std::string("/api/picture/demo/j3/s41"),             // a key holds no '/'
           std::string("/api/picture/demo/J3.s41"),             // a capital
           std::string("/api/picture/demo/."), std::string("/api/picture/demo/.."),  // a path's own names (D377)
           std::string("/api/picture/demo/nul.s1"),             // a device's name before the key's first '.'
           std::string("/api/picture/demo/com7"),
           std::string("/api/picture/lpt1/j3.s41"),             // and the space's
           std::string("/api/picture/./j3.s41"),
           std::string("/api/picture/../j3.s41"),
           std::string("/api/picture/demo/j3%2Es41"),           // no escapes
           std::string("/api/picture/demo/j3.s41/thumb"),       // no thumbnail route
           std::string("/api/pictures/demo/j3.s41"),            // another route
           "/api/picture/" + std::string(65, 's') + "/k",       // a space too long
           "/api/picture/demo/" + std::string(65, 'k'),         // a key too long
       }) {
    CAPTURE(bad);
    CHECK_FALSE(parse_picture_path(bad, p));
  }
}

TEST_CASE("a picture key is grace-pictures' rule (D369)") {
  CHECK(picture_key("j3.s41"));
  CHECK(picture_key("a"));
  CHECK(picture_key("lpt"));
  CHECK(picture_key("com10"));  // four characters: com0 to com9 alone
  CHECK_FALSE(picture_key(""));
  CHECK_FALSE(picture_key("con"));
  CHECK_FALSE(picture_key("aux.picture"));
  CHECK_FALSE(picture_key("a b"));
  CHECK_FALSE(picture_key("."));
  CHECK_FALSE(picture_key(".."));
  CHECK(picture_key("..."));
  CHECK_FALSE(picture_key(std::string(65, 'a')));
}
