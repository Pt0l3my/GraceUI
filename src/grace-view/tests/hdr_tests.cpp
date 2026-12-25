// SPDX-License-Identifier: MIT
// hdr_tests.cpp: the in-game HDR path's choice and arithmetic (hdr.h; DESIGN §3.14, D26, D321).
#include <doctest/doctest.h>

#include <cmath>
#include <limits>
#include <string_view>

#include "grace/tokens.h"
#include "grace/view/hdr.h"

using namespace grace::view;

TEST_CASE("the path: a float buffer is scRGB, a 10-bit one HDR10 on an HDR display or when on, else direct (D321)") {
  using F = BufferFormat;
  using D = DisplaySpace;
  using S = HdrSetting;
  const auto path = [](F f, D d, S s) { return hdr_choice(f, d, GameSpace::unknown, s, 203.0f).path; };
  for (const D d : {D::sdr, D::hdr10, D::unknown}) {
    CHECK(path(F::rgba16f, d, S::automatic) == HdrPath::scrgb);  // linear light in every case
    CHECK(path(F::rgba16f, d, S::on) == HdrPath::scrgb);
    CHECK(path(F::rgba16f, d, S::off) == HdrPath::scrgb);  // linear light whatever the setting
    CHECK(path(F::rgba8, d, S::on) == HdrPath::direct);
    CHECK(path(F::other, d, S::on) == HdrPath::direct);
    CHECK(path(F::rgb10a2, d, S::on) == HdrPath::hdr10);
    CHECK(path(F::rgb10a2, d, S::off) == HdrPath::direct);
  }
  CHECK(path(F::rgb10a2, D::hdr10, S::automatic) == HdrPath::hdr10);
  CHECK(path(F::rgb10a2, D::sdr, S::automatic) == HdrPath::direct);
  CHECK(path(F::rgb10a2, D::unknown, S::automatic) == HdrPath::direct);
  // A float buffer with ui.hdr off: sRGB white at 80 nits, as on an SDR screen, and not called HDR.
  const HdrChoice off = hdr_choice(F::rgba16f, D::hdr10, GameSpace::unknown, S::off, 300.0f);
  CHECK(off.paper_white == doctest::Approx(80.0));
  CHECK_FALSE(off.hdr);
  const HdrChoice on = hdr_choice(F::rgba16f, D::hdr10, GameSpace::unknown, S::automatic, 300.0f);
  CHECK(on.paper_white == doctest::Approx(300.0));
  CHECK(on.hdr);
  // On auto, a float buffer on a display not in HDR is drawn as SDR: scRGB above 1.0 would clip (D324).
  for (const D d : {D::sdr, D::unknown}) {
    const HdrChoice sdr = hdr_choice(F::rgba16f, d, GameSpace::unknown, S::automatic, 300.0f);
    CHECK(sdr.path == HdrPath::scrgb);
    CHECK(sdr.paper_white == doctest::Approx(80.0));
    CHECK_FALSE(sdr.hdr);
  }
  // ui.hdr on: at paper white whatever the display says.
  const HdrChoice forced = hdr_choice(F::rgba16f, D::sdr, GameSpace::unknown, S::on, 300.0f);
  CHECK(forced.paper_white == doctest::Approx(300.0));
  CHECK(forced.hdr);
  CHECK_FALSE(hdr_choice(F::rgba8, D::hdr10, GameSpace::unknown, S::on, 203.0f).hdr);
}

TEST_CASE("a 10-bit buffer goes by the game's own word, and by the display only without one (G51, D463)") {
  const auto path = [](DisplaySpace display, GameSpace game, HdrSetting setting) {
    return hdr_choice(BufferFormat::rgb10a2, display, game, setting, 203.0f).path;
  };
  for (const DisplaySpace display : {DisplaySpace::hdr10, DisplaySpace::sdr, DisplaySpace::unknown}) {
    CHECK(path(display, GameSpace::sdr, HdrSetting::automatic) == HdrPath::direct);
    CHECK(path(display, GameSpace::hdr10, HdrSetting::automatic) == HdrPath::hdr10);
    for (const GameSpace game : {GameSpace::unknown, GameSpace::sdr, GameSpace::hdr10}) {
      CHECK(path(display, game, HdrSetting::off) == HdrPath::direct);
      CHECK(path(display, game, HdrSetting::on) == HdrPath::hdr10);
      // The other formats say themselves what they hold.
      CHECK(hdr_choice(BufferFormat::rgba8, display, game, HdrSetting::on, 203.0f).path == HdrPath::direct);
      CHECK(hdr_choice(BufferFormat::rgba16f, display, game, HdrSetting::automatic, 203.0f).path == HdrPath::scrgb);
    }
  }
  CHECK(path(DisplaySpace::hdr10, GameSpace::unknown, HdrSetting::automatic) == HdrPath::hdr10);
  CHECK(path(DisplaySpace::sdr, GameSpace::unknown, HdrSetting::automatic) == HdrPath::direct);
}

TEST_CASE("paper white is held to 80 to 400 nits, its default 203; the backdrop is opaque in HDR on auto (D26)") {
  CHECK(clamp_paper_white(203.0f) == doctest::Approx(203.0));
  CHECK(clamp_paper_white(20.0f) == doctest::Approx(80.0));
  CHECK(clamp_paper_white(1000.0f) == doctest::Approx(400.0));
  CHECK(clamp_paper_white(std::numeric_limits<float>::quiet_NaN()) == doctest::Approx(203.0));
  const HdrChoice hdr = hdr_choice(BufferFormat::rgb10a2, DisplaySpace::hdr10, GameSpace::unknown, HdrSetting::automatic, 203.0f);
  const HdrChoice sdr = hdr_choice(BufferFormat::rgba8, DisplaySpace::sdr, GameSpace::unknown, HdrSetting::automatic, 203.0f);
  CHECK(opaque_backdrop(Backdrop::automatic, hdr));
  CHECK_FALSE(opaque_backdrop(Backdrop::automatic, sdr));
  CHECK_FALSE(opaque_backdrop(Backdrop::dim, hdr));
  CHECK(opaque_backdrop(Backdrop::opaque, sdr));
}

TEST_CASE("PQ: ST 2084's signal for 0, 100, 203 and 10,000 nits, and back") {
  CHECK(pq_encode(0.0f) == doctest::Approx(0.0).epsilon(1e-3));
  CHECK(pq_encode(100.0f) == doctest::Approx(0.5081).epsilon(1e-3));
  CHECK(pq_encode(203.0f) == doctest::Approx(0.5806).epsilon(1e-3));
  CHECK(pq_encode(10000.0f) == doctest::Approx(1.0).epsilon(1e-4));
  for (const float nits : {1.0f, 80.0f, 154.0f, 400.0f, 1000.0f}) {
    CAPTURE(nits);
    CHECK(pq_decode(pq_encode(nits)) == doctest::Approx(nits).epsilon(1e-3));
  }
}

TEST_CASE("the theme's ceiling: ink.hi about 154 nits at the default paper white, gold.hi 117, gold 82 (§3.14)") {
  const grace::tokens::Palette& palette = grace::tokens::kGrace.colour;
  const auto nits = [&](grace::tokens::Colour c) { return nits_of(colour(palette, c).rgb(), kPaperWhiteDefault); };
  CHECK(nits(grace::tokens::Colour::ink_hi) == doctest::Approx(154.0).epsilon(0.01));
  CHECK(nits(grace::tokens::Colour::gold_hi) == doctest::Approx(117.0).epsilon(0.01));
  CHECK(nits(grace::tokens::Colour::gold) == doctest::Approx(82.0).epsilon(0.015));
}

TEST_CASE("the composite: scRGB is linear light at paper white / 80; HDR10 is BT.2020 in PQ; premultiplied (D321)") {
  const HdrChoice scrgb = hdr_choice(BufferFormat::rgba16f, DisplaySpace::hdr10, GameSpace::unknown, HdrSetting::automatic, 203.0f);
  const HdrChoice hdr10 = hdr_choice(BufferFormat::rgb10a2, DisplaySpace::hdr10, GameSpace::unknown, HdrSetting::automatic, 203.0f);
  CHECK(composite_scale(scrgb) == doctest::Approx(203.0 / 80.0));
  CHECK(composite_scale(hdr10) == doctest::Approx(203.0));
  // White, opaque: paper white.
  const Texel white{1, 1, 1, 1};
  const Texel w1 = composite(white, scrgb);
  CHECK(w1.r == doctest::Approx(203.0 / 80.0));
  CHECK(w1.a == doctest::Approx(1.0));
  const Texel w2 = composite(white, hdr10);
  CHECK(w2.r == doctest::Approx(pq_encode(203.0f)).epsilon(1e-3));
  CHECK(w2.g == doctest::Approx(pq_encode(203.0f)).epsilon(1e-3));  // grey stays grey in BT.2020
  // Mid-grey at half coverage: its colour linearised before the coverage is applied again.
  const Texel half{0.25f, 0.25f, 0.25f, 0.5f};
  const Texel h = composite(half, scrgb);
  CHECK(h.r == doctest::Approx(srgb_to_linear(0.5f) * 203.0 / 80.0 * 0.5).epsilon(1e-4));
  CHECK(h.a == doctest::Approx(0.5));
  // Nothing drawn: nothing written; the direct path writes the texel as it is.
  const Texel none = composite(Texel{}, hdr10);
  CHECK(none.a == 0.0f);
  CHECK(none.r == 0.0f);
  const Texel direct = composite(half, HdrChoice{});
  CHECK(direct.r == doctest::Approx(0.25));
  // Pure BT.709 red is inside BT.2020: less red, a little green and blue.
  const Texel red = composite(Texel{1, 0, 0, 1}, hdr10);
  CHECK(red.r > red.g);
  CHECK(red.g > 0.0f);
  CHECK(pq_decode(red.r) == doctest::Approx(0.6274 * 203.0).epsilon(2e-3));
}

TEST_CASE("the composite's HLSL has the same constants as its reference (D321)") {
  const std::string_view hlsl(kCompositeHlsl, kCompositeHlslLength);
  for (const std::string_view constant : {"0.1593017578125", "78.84375", "0.8359375", "18.8515625", "18.6875",
                                          "0.04045", "12.92", "2.4", "0.6274039", "0.9195404", "0.8955953"}) {
    CAPTURE(constant);
    CHECK(hlsl.find(constant) != std::string_view::npos);
  }
  CHECK(hlsl.find("vs_main") != std::string_view::npos);
  CHECK(hlsl.find("ps_main") != std::string_view::npos);
}
