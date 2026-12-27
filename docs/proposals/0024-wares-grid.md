# 0024: a merchant's wares as a grid of pictures

*2026-12-27 · Grace · Decided by the owner's own words: G55*

The owner, on 2026-12-27, under a picture of the floating screen with goods as rows: "for wares, I want their grid based
inventory copied and shown as is 1 : 1 on the floating panel, not like this. i want the items with their picture shown."

## 1. What it is

A list on a panel (D520) may be laid out as a grid. Each cell shows its row's picture, with how many are left at its
corner; the one in focus, or the one talked about, has its name, its words, its price and its stock written out beside
the grid. The order, the number of columns and what stands where follow the game's own shop, which the owner knows by
heart: they check it against a picture of theirs. The frames of the cells, the lettering and the ground are GraceUI's, in the
menu's look, and nothing of the game's art goes into GraceUI (the licence rule on FromSoftware).

## 2. Who does what

- **EldenNet** reads, in the player's own copy of the game: the merchant's goods in the shop's order, with name, words,
  price, stock and tab, and each one's picture as pixels.
- **GraceUI** takes the goods as the list's rows and the pictures as one sheet, draws, moves the focus by keys, pad and
  mouse, and tells the mod which cell was chosen. What that means is the mod's.

## 3. The pictures

One sheet for a mod at a time, of equal cells, RGBA, copied before the call returns. GraceUI's own thread hands it to the
present thread as it does the portrait's (D434): two textures in turn, the old one drawn until the new one is there, so
that nothing flickers and the present thread neither waits nor allocates. It is uploaded when it is given, never per
frame: the fourth exception to invariant 11 (G55). It is kept in memory alone, and let go with the list or the mod.

A cell whose picture has not come yet, or has none, shows its name instead, so that a grid can open at once and fill.

## 4. Without pictures

Plain text keeps the grid, with each cell's name under its picture. A structure dump, for the tests, names a cell by its
label as it does a row.

## 5. Not here

Buying and selling. The pictures of what the player carries. The browser view, where a page of a space may show a grid of
its own one day.

*As built (0.2.195, D524):* after a picture of the game's own shop that the owner sent, and their words "keep in mind you
only really need the items with the tabs and header, and then description of the selected items": so the character's
status, the attribute scaling and what is held are left out (a mod may still give up to four facts). The sheet is taken
by a call of its own, `set_list_pictures`, one for all of a mod's lists.
