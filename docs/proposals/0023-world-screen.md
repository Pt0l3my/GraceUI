# 0023: a screen that stands in the world

*2026-12-27 · Grace, with Engine (EldenNet's proposal 0024 holds its half) · Decided the same day: G54 (a)*

The owner, on 2026-12-27: "I would like graceUI to be able to open NPC menu outside of the game's. It would open next to
the NPC as a 2D floating screen facing the player character (not the camera). basically the same UI that the game would
show, but instead it opens next to the NPC floating in the 3D world and not as UI element on screen. … I would also like
a hotkey for this to show the NPC menu when the key is held down. there could be also a setting to have the NPC menu
always show when within range (same distance as the traditional E interaction key distance). Let's find out if this can
be done in the first place."

## 1. What was tried

A mod of our own, outside the repository, on GraceUI 0.2.193 as it is (ABI 1.26), with an invented merchant and invented
goods in the stand-in game. It lays its menu out flat, once. In each frame, in its `on_present` callback, it moves every
point of it to where that point of a flat screen in the world would be seen, for a camera that turns around the player's
character.

| Asked | Found |
|---|---|
| Can it be drawn? | Yes, through today's interface: one panel over the whole display, its points moved each frame. The text stays sharp enough to read, and lines and grounds are exact |
| What does it cost? | About 0.1 ms a frame for some 6,000 points, the scene of the trial included; the mean over 600 frames was 0.2 ms while other tests loaded the machine, with single frames far longer that a quiet run has to explain. A mod's callbacks have 0.5 ms |
| Does the mouse find its row? | Yes. The pointer's ray is met with the screen's plane: the row under it was the one lit, on a tilted screen |
| How large must it be? | At 1.2 m it is 223 px high on a 1080 px display with the camera 6.5 m away, which nobody can read. Kept at 46 % of the display's height it is about 2.7 m high there, and reads well |
| Can it be read while it faces the character, not the camera? | From about half of all directions of the camera (within 60 degrees of it) if it always stands on the same side of the person; from about 70 % if it takes the side nearer to the camera. From behind, 15 %, nothing can be read |

Not tried: Elden Ring itself; keys and a pad; a screen beside somebody who walks; HDR.

## 2. What it can't do

- **Nothing in the world covers it.** GraceUI draws over the finished frame and does not know how far away what is in it
  lies: a wall, a passer-by and the player's own character are all behind the screen. The words over people's heads have
  the same limit. The game's depth would need a new hook (D102), and is a question of its own if this turns out to matter.
- **It is not the game's own menu.** It shows the same things in GraceUI's look. The game's own drawing can't be moved
  into the world.
- **It does nothing by itself.** What stands on it, and what a press does, are the mod's (invariant 3).

## 3. How GraceUI would offer it

**The mod says what and where, GraceUI draws it.** A mod registers a small page as it does its others: a title, tabs, a
list with pictures, prices and actions, all from page data (§6). It opens it as a **world screen** and gives, in each
frame, the camera (matrix and field of view), the place it stands beside, and the place it faces. GraceUI never reads the
game: both come from the mod, as EldenNet gives its words their places now.

- **Its look** is the menu's, from the same tokens, with Plain text and Menu size as they are set.
- **Its size** is kept on the display: 46 % of the height, less for few rows, between a least and a most size in metres.
- **Its side** is the one nearer to the camera, changed only when the other has been clearly better for a second, and
  with a fade, never a jump. It faces the character upright, as asked.
- **From behind or edge-on** it fades out, and comes back as the camera does.
- **Input.** Shown because the key is held or the person is near, it takes none: the game goes on under it. A press of
  its own key, or the mod after something was said, makes it the input holder (D77) with the arrows, Enter, Escape, the
  mouse and a pad. Danger closes it (invariant 9), as does walking away.
- **The held key.** A mod's hotkey tells of its press alone today; it would tell of its release too.
- **Near enough.** The mod says when. EldenNet knows the distances, and the game's own list of who is near.

**What it needs:** ABI 1.27 (a world screen's description, its place in each frame, a hotkey's release), the placing and
its reverse for the pointer in `grace-view`, the holder in `grace-host`, a scenario in the harness with a camera that
turns, and a page of the guide. No new hook, no new library, nothing read or written in the game.

**Instead of that:** EldenNet draws the whole screen itself, as the trial did. That works today, but each mod would then
build rows, focus, scrolling, pad and Plain text again, and it would not look like the menu for long.

*As built (0.2.194, D519 to D521):* the same day it came apart into two calls that work without each other. The mod sets
the panel's place once a frame, and no page is registered for it: a panel stands in the world whoever draws on it, and
the rows are a list given as JSON, with a title, tabs, prices, a note, an icon, a reason and a mark, and no actions of
their own. A row's press goes to the mod, which knows what it means. The placing is in `grace-draw`, the list in
`grace-view`.

## 4. The order

1. **What the person can offer, in words.** EldenNet reads the titles of the rows (its proposal 0024): for the prompt,
   and for the list on the screen.
2. **The screen with that list.** Shown on the held key or in range; a row leads into talk about it.
3. **What a merchant sells, shown:** pictures, prices, stock. Reading only.
4. **Buying and selling.** It changes the game or calls its code, which EldenNet's O41 and R2 rule out today. A decision
   of the owner's, worded by Engine once 1 to 3 stand. Nothing here depends on its answer.

## 5. The question

[G54](../DECISIONS.md#g54): may GraceUI gain a screen that stands in the world, for any mod? *Answered by the owner on
2026-12-27: "Build floating menu", option (a).*
