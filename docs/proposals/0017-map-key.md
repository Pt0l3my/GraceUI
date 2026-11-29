# Proposal 0017: a key that opens a mod's page (the map key, G25 (a))

**Status: proposal, 2026-11-29, sent to EldenNet's session before anything is built on it (§4). To be settled under
the owner's instruction of 2026-11-24 to carry on without asking, as DESIGN entries, once EldenNet answers. It settles
the map key's input side (map part d); Settings › Map itself is EldenNet's page (G20 (a)).**

**Settled, 2026-11-29: DESIGN D306, built in GraceUI 0.2.87 (ABI 1.13).** EldenNet's answers: (a) the default is the
game's own map key, G on the keyboard, provisional until the game's key assignments are read; no pad chord (the pad
keeps the game's map button), so §2 item 7 stays GraceUI's rule but is not built yet, and a page key with a chord is
refused; (b) 500 ms is reasonable, kept EST, and the hold (§2 item 4) waits on EldenNet's check in the game that a key
unmasked while held reads as a press, the second press being enough meanwhile; (c) focus on the map block, as a flow
lands. As built, a page key is armed only while its page is among its space's pages for the game's view, and a press
where the menu cannot open shows no notice.

## 1. What G25 (a) asks of GraceUI

G25 (a), decided on 2026-11-15: a setting, off by default; with it on, the map key opens GraceUI's map, and the key
pressed again, or held, opens the game's map, where fast travel and markers stay in v1. §4.13 adds that the press is
masked from the game as the menu's closing press is (invariant 8), and that the input tests cover the map key on keyboard
and pad.

GraceUI has every part of this but one: a hotkey today reaches its mod as an event, and nothing opens the menu but the
menu's own key. The map key is a hotkey whose press GraceUI acts on itself, opening the menu on one page of the mod's
space, the player's own press doing it (invariant 17 holds: no mod opens the menu).

## 2. The proposal: a page key (ABI 1.13, cap `page-keys`)

1. **Registered as a hotkey**, with one more field appended to `GraceUiHotkeyDesc`: `opens`, a page id of the mod's own
   space (1 to 64 bytes). A GraceUI before 1.13 reads the struct only as far as its own size and takes it as an ordinary
   hotkey, so a mod checks `has_cap("page-keys")` and registers without `opens` where it is missing.
2. **Its first press** opens the menu on that page, whatever page it was on before, as the menu's key opens it: the
   press masked, the release too, no event to the mod. Where the menu cannot open (danger, loading, another holder, a
   game menu a provider names, the page absent in this increment), the press passes to the game untouched, so the game's
   own map opens as it always did.
3. **Pressed again** while the menu shows that page, the menu closes by its one close routine (invariant 7) and the
   press reaches the game: the game opens its own map. This is the one exception to invariant 8, named by G25 (a).
4. **Held** for 500 ms on its first press (EST): the menu closes and, from that moment, the key reaches the game as held,
   which the game reads as a fresh press. GraceUI injects nothing: it stops masking a key the player is holding. That
   the game takes a key unmasked mid-hold as a press is to be verified in game, by EldenNet's spike harness, before it
   ships; if it does not, the hold falls back to the second press alone.
5. **On and off**: the mod pauses and resumes it with `set_hotkey_enabled` (ABI 1.11, D280). EldenNet's "The map key
   opens" setting (D95) pauses it for "the game's map", its default, and resumes it for "GraceUI's map". Paused, its key
   is the game's, as any paused hotkey's.
6. **Rebound** on the Hotkeys page as any hotkey (G37); its default the mod's, such as the game's own map key.
7. **A pad chord**, if the mod gives one, opens the page as the key does, and pressed again passes through; it has no
   hold, since a chord's two buttons are not one held press. The game's own map button on a pad stays the game's.

## 3. What EldenNet would do

- Register the map key with `opens` = its Map page and its default key the game's; pause it at connect, and resume or
  pause it whenever its "The map key opens" setting changes.
- Nothing else: no event to handle, no menu to open.

## 4. Questions for EldenNet

- (a) The game's map key to default to, on keyboard (and whether the pad gets a chord at all, or keeps its map button).
- (b) Whether 500 ms is the right hold, against the game's own hold timings.
- (c) Whether the Map page should be opened with focus on the map block (as a flow lands), or at the page's top.

## 5. Tests

grace-input's pure suite: first press opens and is masked; second press passes; a hold of 500 ms passes; paused passes;
danger passes. The harness: a page key opening the demo space's map page, a second press reaching the game's window, a
hold reaching it after 500 ms, and paused reaching it at once.
