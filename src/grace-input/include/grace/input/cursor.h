// cursor.h: the game's own cursor while a holder of GraceUI's has the mouse (D442), judged by where it is seen. A game
// that turns its camera by the mouse puts its cursor back at its centre each frame (D232): it hides it itself, and it is
// left to it. One that leaves its cursor free, on a title screen or in a menu, shows it, whether Windows draws it or the
// game does from its position: that one is put aside while the holder has the mouse. Pure: no Win32.
#pragma once

#include <cstdint>
#include <cstdlib>

namespace grace::input {

inline constexpr std::int64_t kCursorLookMs = 30;    // between looks until it is judged
inline constexpr std::int64_t kCursorSlowMs = 100;   // and once it has been for a while, or while it is put aside
inline constexpr std::int64_t kCursorSoonMs = 2000;  // how long the looks stay close together

// Whether the game leaves its cursor free, from looks at it one after another with the mouse's motion between them. A game
// that keeps it at its centre has it there, or off it by what the mouse moved in one frame; so it is free once it is
// seen to rest elsewhere with the mouse still, or to have gone along with the mouse over several looks.
class FreeCursor {
 public:
  static constexpr int kStillLooks = 4;
  static constexpr int kMovingLooks = 6;
  static constexpr int kMovingCounts = 60;

  // The cursor at x, y in a client area of `width` by `height`, the mouse having moved by dx, dy counts since the last
  // look: true once it is judged free, and from then on.
  bool look(int x, int y, int width, int height, int dx, int dy) noexcept {
    const bool centre = std::abs(x - width / 2) <= 2 && std::abs(y - height / 2) <= 2;
    const bool rests = seen_ && !centre && dx == 0 && dy == 0 && x == x_ && y == y_;
    still_ = rests ? still_ + 1 : 0;
    if (!seen_ || centre || moving_ >= 2 * kMovingLooks || (dx == 0 && dy == 0 && !rests)) {
      from_x_ = x;  // followed from here: a fresh start, the centre, or a place the mouse did not take it to
      from_y_ = y;
      counts_x_ = counts_y_ = 0;
      moving_ = 0;
    } else if (dx != 0 || dy != 0) {
      counts_x_ += dx;
      counts_y_ += dy;
      ++moving_;
    }
    seen_ = true;
    x_ = x;
    y_ = y;
    const double counts = static_cast<double>(counts_x_) * counts_x_ + static_cast<double>(counts_y_) * counts_y_;
    const double along = static_cast<double>(x - from_x_) * counts_x_ + static_cast<double>(y - from_y_) * counts_y_;
    free_ = free_ || still_ >= kStillLooks ||
            (moving_ >= kMovingLooks && counts >= kMovingCounts * kMovingCounts && along >= 0.4 * counts);
    return free_;
  }
  void forget() noexcept { *this = FreeCursor{}; }

 private:
  bool seen_ = false;
  bool free_ = false;
  int x_ = 0;
  int y_ = 0;
  int still_ = 0;
  int from_x_ = 0;
  int from_y_ = 0;
  int counts_x_ = 0;
  int counts_y_ = 0;
  int moving_ = 0;
};

// Under Wine and Proton a cursor that is set to a place can come back as the mouse's own motion, by as much, one way or the
// other: it is no one's hand.
class CursorEcho {
 public:
  static constexpr std::int64_t kWithinMs = 1000;
  static constexpr int kNear = 24;  // what the hand adds in the same report

  void moved(int dx, int dy, std::int64_t now) noexcept {
    dx_ = std::abs(dx);
    dy_ = std::abs(dy);
    at_ = dx_ > 2 * kNear || dy_ > 2 * kNear ? now : 0;  // a small one does no harm
  }
  // Whether a report of the mouse's is the last move's echo; each is heard once.
  bool heard(int dx, int dy, std::int64_t now) noexcept {
    if (at_ == 0 || now - at_ > kWithinMs || std::abs(std::abs(dx) - dx_) > kNear || std::abs(std::abs(dy) - dy_) > kNear) {
      return false;
    }
    at_ = 0;
    return true;
  }

 private:
  int dx_ = 0;
  int dy_ = 0;
  std::int64_t at_ = 0;
};

// The mouse's motion while the cursor is put aside: it alone moves the pointer then, so it must still come. The cursor
// moves with the mouse too, a little, within the place it was put; if it does and no motion is given for it, the game has
// stopped giving any, and the cursor's position is the pointer's again.
class MotionWatch {
 public:
  static constexpr std::int64_t kFreshMs = 50;    // motion this lately is the same move's
  static constexpr std::int64_t kMissingMs = 200;  // a move this long without any: none comes
  static constexpr std::int64_t kApartMs = 500;    // moves this far apart are not one: the first says nothing of the next

  // The cursor moved from its place at `now`; the last motion came at `motion`. False once motion is missing.
  bool moved(std::int64_t now, std::int64_t motion) noexcept {
    since_ = now - last_ > kApartMs ? 0 : since_;
    last_ = now;
    if (now - motion <= kFreshMs || (since_ != 0 && motion >= since_)) {
      since_ = 0;
      return true;
    }
    if (since_ == 0) {
      since_ = now;
      return true;
    }
    return now - since_ < kMissingMs;
  }
  void forget() noexcept { since_ = 0; }

 private:
  std::int64_t since_ = 0;  // the first move no motion came for
  std::int64_t last_ = 0;   // the last move
};

}  // namespace grace::input
