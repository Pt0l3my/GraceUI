# Pictures of the game's screen

From GraceUI 0.2.136 (ABI 1.17, cap `pictures`), a mod may ask GraceUI to take a picture of the game's frame, or a
crop of it, when something happens that its pages will want to show later (D369,
[proposal 0021](../proposals/0021-chains-and-pictures.md) §3). EldenNet takes one at a step of a journey, with the
speaking character's box as the crop.

GraceUI takes the picture itself, from the frame the game presents, before GraceUI's own overlay draws: no menu,
panel, notice, chat box or window of any mod's is in it. It keeps the picture in its own store, on this PC only,
and never sends it anywhere.

## Asking

```c
GraceUiCaptureRequest request = {sizeof request};
request.flags = GRACEUI_CAPTURE_CROP;  /* or 0: the whole frame */
request.crop_x = 0.25f;                /* the crop's top left, 0 to 1 of the frame */
request.crop_y = 0.10f;
request.crop_w = 0.50f;                /* its size: at least 1/16 of the frame each way, inside it */
request.crop_h = 0.60f;
request.key = "j3.s41";                /* 1 to 64 of a-z, 0-9, '.', '_' and '-' */
request.key_length = 6;
uint64_t ticket = 0;
GraceUiStatus status = api->capture(me, &request, &ticket);
```

`capture` answers at once, from any of the mod's threads (never from a present callback):

| Answer | Means |
|---|---|
| `GRACEUI_OK` | Asked: `ticket` names it (from 1, never reused in the session). Its end comes to `poll` |
| `GRACEUI_BUSY` | Three of the mod's captures are waiting, in flight or ended and not yet polled: poll first |
| `GRACEUI_REFUSED` | A bad key or crop; a mod built before ABI 1.17 (its event cannot hold the end); its pictures at 256 MiB; a mod whose id is one of Windows's device names before its first `.`, which names no folder |
| `GRACEUI_INACTIVE` | GraceUI is inactive this session (an anti-cheat, D88) |

A key is the picture's name, and a key captured again replaces its picture. Name keys so that a prefix gathers what
belongs together: EldenNet keys a journey's steps `j3.s41`, `j3.s42`, and forgets the journey by `j3.`. A key may
not be one of Windows's device names (`con`, `nul`, `com1` and the like) before its first `.`.

GraceUI takes one capture at a time, at a later frame: usually within a few frames of the ask. The picture is the
frame at that moment, not the moment of the ask; ask when the thing to show is on the screen and will stay a little.

## The end

The end comes through `poll` with an event of ABI 1.17's size or more (216 bytes; `sizeof(GraceUiEvent)` is 224 from
ABI 1.18), as `GRACEUI_EVENT_CAPTURED`:

| `capture_status` | Means |
|---|---|
| `GRACEUI_CAPTURE_OK` | Taken and kept under its key; `picture_width` and `picture_height` give its size (512 on its longer side at most) |
| `GRACEUI_CAPTURE_OVERLAID` | Not taken: another program's hook on Present runs before GraceUI's and may have drawn into the frame |
| `GRACEUI_CAPTURE_FAILED` | Not taken: the frame changed size or format, the device was lost, the files could not be written, or the key was forgotten meanwhile |
| `GRACEUI_CAPTURE_OFF` | Not taken: the player turned the mod's pictures off on GraceUI › Installed mods |

`OVERLAID` is rare: the Steam overlay hooks Present before GraceUI loads, so GraceUI's capture runs first and the
overlay's toasts are never in a picture. A program that hooks Present later (a recorder, a frame counter) makes
every capture overlaid while it runs; a page then shows the step without its picture.

## Forgetting

```c
api->forget_pictures(me, "j3.", 3);  /* every picture whose key starts with "j3."; "" and 0 for all of them */
```

The files are gone when it returns. Captures of the mod's still waiting under the prefix are dropped, each ending
`GRACEUI_CAPTURE_FAILED`, and one in flight under it is not kept. Forget what the player forgets: a picture is the
player's own, and a mod keeps none it no longer shows.

## What GraceUI keeps

`Game\GraceUI\user\pictures\<mod id>\<key>.jpg`, the picture, mapped to SDR on an HDR screen as the player would
see it at their paper white; and `<key>.thumb` beside it, 96 by 96 pixels of its middle in a format of GraceUI's own,
which the game's menu reads with no decoder. A mod's pictures are held to 256 MiB; past that, `capture` is refused
until it forgets some. The mod's own folder holds none of them, and a mod reads none of them back: it names them in
its pages, or asks for one in its own panels, and GraceUI shows them. A picture a mod wants to read itself is asked for its bytes instead (below).

A mod's pictures are shown on this PC's views alone: never to a device paired at home, never in a log, a report or a
bug report.

## Shown in your pages

Name a picture's key as a graph node's `image` (protocol 1.31, [Pages](pages.md)). The browser on this PC fetches it
from GraceUI's store and draws it as the node's face and in its step's row. The game's menu composes the newest 210 a
graph names into one texture when the page opens, and again only at a later opening after one of them changed (G47,
D371). A key you have not captured, or have forgotten, shows the node's body: nothing is drawn in its place.

## In your own panels

From GraceUI 0.2.161 (ABI 1.23, cap `panel-picture`, D434), a mod may draw one of its kept pictures in its own panels
and windows, one at a time. Check the cap first: an older GraceUI refuses the flag, and its table has no
`show_picture`. Keep the picture for it with a flag on its capture:

```c
request.flags = GRACEUI_CAPTURE_PANEL;  /* with GRACEUI_CAPTURE_CROP too for a crop */
```

GraceUI then keeps its pixels beside the JPEG, `<key>.panel`, at most 768 KiB. Later, in this session or another, ask
for it by its key, once, when you want to draw it:

```c
GraceUiPictureRequest show = {sizeof show};
show.longest_side = 294;      /* as large as you draw it, 16 to 512 pixels, so that it stays sharp; 0: as it is kept */
show.key = "j3.portrait";
show.key_length = 11;
uint64_t texture = 0;
GraceUiStatus status = api->show_picture(me, &show, &texture);
```

It answers at once. The texture's id is the mod's own for as long as it is connected, whichever picture it shows, so
your lists may name it from then on: a command with it draws nothing until the picture is there. How it went comes to
`poll` as `GRACEUI_EVENT_PICTURE`, with an event of ABI 1.23's size (232 bytes):

| `picture_status` | Means |
|---|---|
| `GRACEUI_PICTURE_READY` | It is drawn from now; `picture_width` and `picture_height` give the texture's size |
| `GRACEUI_PICTURE_NOT_THERE` | No such picture, one kept without the flag, its file is not whole, or the graphics device refused its texture |
| `GRACEUI_PICTURE_OFF` | The player turned the mod's pictures off |
| `GRACEUI_PICTURE_GONE` | It was ready and is drawn no more: you forgot it, or the player turned the mod's pictures off |

Asking for another lets the one before go at once, and only the newest ask's word is told. A `key_length` of 0 shows
none, and says nothing. A picture captured again under its key is drawn from your next ask. Every ask copies a picture
to the GPU: ask when a picture is wanted, never each frame. An `on_present` callback cannot draw it.

Draw your panel as if there were no picture until it is ready, and say nothing of one that is not there.

## For its bytes

From GraceUI 0.2.138 (ABI 1.18, cap `picture-bytes`), a mod may ask for a capture's JPEG for its own use, such as a
vision model it sends the picture to (D373). GraceUI takes it as any capture, before its own overlay draws, and hands
it to the mod that asked it alone; it keeps nothing, counts nothing against the 256 MiB, and shows it in no view.

```c
GraceUiCaptureRequest request = {sizeof request};
request.flags = GRACEUI_CAPTURE_BYTES;  /* with GRACEUI_CAPTURE_CROP too for a crop, as above */
request.longest_side = 1280;            /* 64 to 2,048; 0 asks 1,280; never more than the crop's own */
uint64_t ticket = 0;
GraceUiStatus status = api->capture(me, &request, &ticket);  /* no key: it is not read */
```

It answers as any capture, and its end comes to `poll` as `GRACEUI_EVENT_CAPTURED`, with an event of ABI 1.18's size
(224 bytes): with `GRACEUI_CAPTURE_OK`, `picture_width` and `picture_height` give its size and `picture_bytes` its
length. Take it from any of the mod's threads (never from a present callback):

```c
uint8_t* jpeg = malloc(event.picture_bytes);
uint64_t length = 0;
status = api->take_capture(me, event.ticket, jpeg, event.picture_bytes, &length);
```

| Answer | Means |
|---|---|
| `GRACEUI_OK` | Copied: `length` bytes of a JPEG (quality 85, mapped to SDR on an HDR screen), and let go |
| `GRACEUI_FULL` | The buffer is smaller than it: `length` is its size, nothing is copied, and it is kept |
| `GRACEUI_REFUSED` | A ticket not the mod's, or not held: taken already, past its 10 s, or not a bytes capture; a null `length`; a mod built before ABI 1.18 |

GraceUI holds the bytes for 10 s from the end, then lets them go; a disconnect lets them go at once. Bytes held and not
yet taken count among the mod's three captures at a time, so take them, or let them lapse, before asking more.

What the mod does with the bytes is its own, under its own rules: a mod that sends a picture off this PC asks the
player first, in its own words, and says where it goes. GraceUI sends nothing anywhere and logs no picture.

## The player's switch

GraceUI › Installed mods lists, under Pictures, each mod that has asked for a picture, with what it keeps, how many
pictures it has read as bytes this session, and a switch, on by default. Off, the mod's captures end
`GRACEUI_CAPTURE_OFF`, its bytes captures too, and its pictures are not shown, though kept until it forgets them. The
switch is kept between sessions. A mod whose pictures are off says so in its own words where the player would miss
them, and goes on without them.

## Testing

The mock of the ABI ([Testing a mod](testing.md)) checks a request as GraceUI does and keeps it waiting until the test
ends it with `graceui_mock_end_capture(ticket, status, width, height)`; `graceui_mock_captures_waiting`,
`graceui_mock_has_picture` and `graceui_mock_pictures` read what it holds. A bytes capture is ended with
`graceui_mock_end_capture_bytes(ticket, width, height, bytes, length)`, the test's own bytes, held for `take_capture`
until `graceui_mock_expire_bytes()` lets them go as the 10 s would. `show_picture` is answered in the next poll;
`graceui_mock_keep_picture(mod, key, width, height, panel)` puts a picture of an earlier session in the store,
`graceui_mock_set_pictures_off(mod, off)` is the player's switch, and `graceui_mock_shown_picture(mod)` says which is
drawn. The mock takes no picture and writes no file.
