# The settings description

A space's settings are described once, as data, and GraceUI draws every row from that description in both views
(§6.9, invariant 12). A mod writes no settings page of its own. It places a setting's rows with `settings` blocks on
its home page, and `shortcuts` blocks elsewhere. It owns the values: GraceUI's views send `settings.set` and
`settings.reset` to the space's one entry point, which checks and keeps them.

In `space.toml` each setting is a `[[setting]]` table.

## A setting

| Field | Meaning |
|---|---|
| `key` | Its id, unique in the space |
| `type` | `bool`, `integer`, `number`, `duration_s`, `choice`, `tri_state`, `key_name`, `text` or `secret` |
| `default` | Its default, of its type and within its bounds |
| `min`, `max`, `step` | A number's bounds and step, each of at most four decimals; numbers alone have them |
| `unit` | A number's unit after its value, at most 16 characters ("s", "%") |
| `choices` | A choice's `{value, label}`, two or more, its default one of them |
| `choices_from` | A text setting's picker: a state topic of the space's whose body is `{choices: [{value, label}]}` (1.2). While it has none, its `empty` is said, 1 to 120 characters of your own on what to do about it, or else "Nothing to choose from yet" (0.2.165, D445): in the box itself while nothing is chosen and the words fit it, so keep them under 30 characters or so (0.2.166, D447) |
| `third` | A tri-state's third value: `auto` (the space decides at the moment) or `inherit` (taken from a chain the space resolves) |
| `label`, `help` | Its row's label (at most 128) and its help, which ends with the default as the view words it |
| `synonyms` | Other words search finds it by |
| `home` | The one page whose `settings` block shows it |
| `effect` | When a change takes hold: `now`, `next_moment`, `next_request` or `next_launch`. Only the last is shown, "At the next launch", as a faint word (0.2.157, D420); say anything else that matters in the help |
| `availability` | `live`; `later` (locked, "Later version"); `inert` ("No effect in this version"); `check:<id>` ("Waits on a game check"); `version:<x.y>` ("Takes effect in vX.Y"); `requires:<key>` ("Off because … is off") |
| `locked` | It does not change in this version |
| `sensitive` | It is set or reset from this PC alone, never from a paired device (1.8) |
| `with` | A number's or a picker's: `{key, label}`, the setting on whose row it stands, and its own words there, at most 24 characters, such as "Every" (1.35, D425; a picker's 1.37, D444; below) |
| `example` | A text setting's that is no picker: one line of 1 to 60 characters, faint while its field is empty, never its value and never sent (1.38, D448) |
| `preview` | A number's whose value is a size: a small picture under its slider, which grows and shrinks with it (1.45, D543). `beside` is a person with a screen next to them, `box` the display with a box at its foot. What it shows is the value as a share of the default, which stays as a faint edge; so the default and `min` are above 0, 100 in % as a rule |

**A number on its switch's row** (1.35, D425). Where one switch turns a thing on and a number says how often, or how much,
give the number `with`. The two are one row then: the switch's label and the switch, and at the right the number under
its own words, quiet while the switch is off.
- The switch is a `bool` of the same `home`, and the number comes right after it in its `settings` block.
- A switch holds one number.
- Write the number's `label` in full all the same: search, a shortcut and a narrow window have it alone, and a screen
  reader says it after the short one.
- The number stands there while it is `live` or `requires:` that switch, and takes hold before the next launch. Anything
  else to be said of it, such as "Waits on a game check", needs a row of its own, and it has one until then.

**A picker on another's row** (1.37, D444). Where one choice depends on another, such as a server and the model it runs,
give the second picker `with`: the first one's label and list stand at the left, the second's list under its own words
at the right, and rows of such pairs line up.
- Both are `text` settings with `choices_from`, of the same `home`, the second right after the first in its `settings`
  block. A picker holds one other, and one that stands on another's row holds none.
- In a `shortcuts` block, a flow's step included, two such keys one after the other share a row too.
- Write the second one's `label` in full all the same, as a number's.

A secret's default is empty, never a value: a secret is write-only, and every view sees only whether one is set.

## The settings topic

GraceUI serves the space's `settings` topic from what the space publishes:

| Member | Meaning |
|---|---|
| `schema` | The description's number and a hash of it |
| `description` | Every setting, as above |
| `values` | Each key's value; a key not in it shows its default |
| `changed` | The keys changed from their defaults, which carry the row's lozenge and its reset (D198) |
| `inherited` | What each tri-state left on `inherit` resolves to now: `{key, on, source, page}`, drawn faint beside it (D163) |

## The commands

| Command | Arguments | The space checks |
|---|---|---|
| `settings.set` | `key`, `value`, `moving` | The key is its own, the value of its type and in its bounds, the setting not locked. `moving` is `true` while the player still moves the number on the screen (1.42, [Actions](pages.md#actions)): show it, and store the one that comes without it |
| `settings.reset` | `scope` (`key`, `page` or `all`) and its `target`; `confirm` for a page or all | A page or all needs `confirm: true` |

GraceUI refuses a sensitive setting's change from a paired device itself, before the space hears of it (1.8). A refusal
names its reason in the space's own words (`detail`), and the view puts them under the row and returns focus to it
(§5.7).

Answer the command, then publish the settings state with the value as you keep it. Until your answer, a view shows what
the player chose, whatever state comes; after it, your next state is what it shows. If you keep another value than the
one sent (rounded, say), a state that came before the answer is shown within a second (D440).
