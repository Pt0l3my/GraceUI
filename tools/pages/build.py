#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""tools/pages/build.py: the page descriptions of GraceUI's built-in spaces, checked and compiled (GraceUI DESIGN §2.5,
§4, §6.9; D160; invariant 12).

    python3 -I tools/pages/build.py                 check every space, then write its outputs
    python3 -I tools/pages/build.py --check         check, and fail if an output is not what the spaces build
    python3 -I tools/pages/build.py --lint FILE...  check other spaces' sources (EldenNet's, against this GraceUI)
    python3 -I tools/pages/build.py --build FILE --out DIR [--minor N] [--header FILE] [--check]
                                                    check a mod's space, then compile it (D283): DIR/pages.json and
                                                    DIR/settings.json, a space folder as grace-dev and check:space
                                                    read it, and with --header a C header holding both, compact

A mod's space is linted as --lint does, with the topics.json beside its space.toml as its fixtures if there is one.
--minor names in its page data the protocol minor of the GraceUI it names as its floor (§6.4, D264), 0 to this
GraceUI's; by default this GraceUI's own. The header (C89 or C++, any compiler) defines <ID>_PAGES and <ID>_SETTINGS
as char arrays of ASCII JSON, with <ID>_PAGES_LENGTH and <ID>_SETTINGS_LENGTH, <ID> the space's id in capitals with
every other character an underscore, after SPACE_ if it starts with a digit: what the mod hands register_pages.

Each space is one TOML file, src/grace-pages/spaces/<id>/space.toml: its rail, pages, topics, commands and settings.
Its outputs: fixtures/<id>/pages.json (the protocol's space_pages), fixtures/<id>/settings.json (its settings
description) and src/grace-pages/builtin.cpp, which compiles every built-in space into grace-pages. Both JSON documents
are checked against the protocol's schema as grace-protocol's decoders check them, then by the page lint:

  1. Ids: pages, categories, topics and settings unique in the space; tabs, sections and actions unique in their page.
  2. The rail: every category's pages exist, and every page is in exactly the category it names; categories at the
     rail's foot come after every other (D248).
  3. A page: tabs or sections, not both; an increment or a tag; help of three to five steps; Related links to pages
     that exist (this space's, or another built-in space's as "<space>/<page>"), never itself.
  4. Settings (invariant 12): every key on a settings block is the space's, homed on that page; every setting appears
     on exactly one settings block, on its home page; a shortcut is to a key homed elsewhere.
  5. A setting's description: its default of its type and within its bounds; min, max and step only for numbers,
     each of at most four decimals, the default and the max on the step's grid from the min (D379);
     choices only for a choice, and its default one of them; a secret's default empty (PV3); an availability in its
     form (live, later, inert, check:<id>, version:<x.y>, requires:<key>); a later setting locked; a tri-state's
     default on, off or its third value (auto, or inherit, D163).
  6. Components: a component's topic declared by the space and of the shape it draws (a feed or a log tail a stream,
     every other a state topic); a block's fields those of its kind; its props (D185 to D187): `field` a name on a
     state component, `empty` 1 to 80 characters on a component with a topic, `newest_first` a boolean on a log tail.
     The framework topic `space.state` (D188), if declared, a state topic that no component draws; its fixture greys
     pages of the space's, each text 1 to 200 bytes, and names a setting behind one only on another page (D389).
  7. Actions: each command one the space declares; a destructive action has a confirmation; an action's
     confirm_after_ms (D274) 1 to 3000 on one that asks first, never on a header switch.
  8. Fixtures, where fixtures/<id>/topics.json exists: every declared topic but `settings` has one, a state topic's an
     object and a stream topic's a list of rows with rising sequence numbers; a flow's state names its own steps.
  9. Flows (D278): a flow page is listed in no category (it is outside the rail) and names one of the space's; its
     steps are its tabs, two to twelve, with no sections of its own, no master list, no setting homed on it, neither
     live nor scoped; its state a state topic of the space's own, neither a family nor private; its command the
     space's, neither a settings nor a file command; its optional steps its own, never the last; its `then` a page of
     the rail's, in game too. An action's `opens` names another page of the space's and is no switch's.
 10. Maps (D296): at most 8, ids of 1 to 32 of a-z, 0-9, '.', '_' and '-', unique; one to six levels, each 1 to 64
     tiles a side, level 0's scale 1 and each next one smaller, above 0; heights 1 to 64 tiles a side and 1 to 6
     levels, with `metres`; metres two numbers of 1 to 1,000,000; each map's revision a state topic of the space's own,
     neither a family nor private nor another map's, its fixture {rev, name} with rev a whole number below 2^32 and name
     1 to 64 characters. A map block's props name one of the space's maps and nothing else, and its topic is that
     map's revision topic.
 11. Graphs (D361): at most 4, ids of 1 to 32 of a-z, 0-9, '.', '_' and '-', unique; 1 to 16 kinds and 1 to 8 link
     kinds, each id once and named in 1 to 32 characters; the time axis's words 1 to 32 characters; a detail family
     a family of the space's own; a family of parts (D364) another. A graph block's props name one of the space's
     graphs and nothing else, and its topic is a state topic of the space's own. In the fixtures, every node and link
     is whole (an id once across the body and its parts, a declared kind, a one-line label of at most 64 characters, a
     whole t of 0 or more), at most 4096 nodes and 16384 links counted across its parts, at most 64 parts, and each
     body, the topic's and each part's, at most 256 KiB as JSON (one frame, §6.8).
 12. What a page follows (1.36, D429 to D432): a family's `of` goes on a family alone, drawn by a page's blocks: "row"
     and "both" on a page with a master list, "scope" and "both" on a scoped page, and never a family of a map's, a
     graph's or a table's own; a member of both is <family>/<scope>.<key> in the fixtures. A master list's `unscoped`
     is a plain state topic, on a scoped page whose list is a family. A tab's shown_with, and a section's (1.37, D443),
     names a state topic a block of the page could draw, and the tab or the section is no setting's home, for a setting
     is always reachable; a flow's steps have none, though their sections may.
Exit status 0 when every space passes (and, with --check, nothing has drifted).
"""
import argparse
import hashlib
import json
import pathlib
import re
import sys
import tomllib

ROOT = pathlib.Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "tools" / "protocol"))
import generate as protocol  # noqa: E402

SPACES = ROOT / "src" / "grace-pages" / "spaces"
FIXTURES = ROOT / "fixtures"
BUILTIN = ROOT / "src" / "grace-pages" / "builtin.cpp"

STREAM_COMPONENTS = {"live_feed", "log_tail"}
FIELD_NAME = re.compile(r"^[a-z0-9_]{1,32}$")
SPACE_STATE = "space.state"  # the framework topic a space's greyed pages come on (D188)
NO_TOPIC_COMPONENTS = {"statement", "filter_bar", "segmented_switch", "action_button"}
NUMERIC = {"integer", "number", "duration_s"}
TRI_THIRDS = ("auto", "inherit")
AVAILABILITY = re.compile(r"live|later|inert|check:[a-z0-9._-]{1,48}|version:\d+\.\d+|requires:[a-z0-9._/-]{1,64}")
PAGE_FIELDS = ("id", "category", "name", "description", "help", "related", "increment", "tag", "actions", "tabs",
               "sections", "master", "live", "scoped", "browser_only", "shown_with", "gate", "ribbon", "pc_only", "flow")
SETTING_FIELDS = ("key", "type", "default", "min", "max", "step", "unit", "choices", "choices_from", "third", "label", "help", "synonyms",
                  "home", "effect", "availability", "locked", "sensitive", "with", "example", "preview")


class PagesError(Exception):
    pass


# ---- From a space's TOML to the protocol's documents.

def documents(path, schema):
    source = tomllib.loads(path.read_text(encoding="utf-8"))
    space = source.get("space", {})
    if not isinstance(space.get("id"), str):
        raise PagesError(f"{path}: no [space] with an id")
    pages = []
    for page in source.get("page", []):
        unknown = set(page) - set(PAGE_FIELDS)
        if unknown:
            raise PagesError(f"{space['id']}: page {page.get('id')} has fields the format does not know: "
                             f"{', '.join(sorted(unknown))}")
        pages.append({k: page[k] for k in PAGE_FIELDS if k in page})
    space_pages = {
        "space": space["id"],
        "name": space.get("name"),
        "minor": schema["protocol"]["minor"],
        "categories": source.get("category", []),
        "pages": pages,
        "topics": source.get("topic", []),
        "commands": space.get("commands", []),
    }
    if "slow_commands" in space:
        space_pages["slow_commands"] = space["slow_commands"]  # D216
    if "sensitive_commands" in space:
        space_pages["sensitive_commands"] = space["sensitive_commands"]  # D221
    if "file_commands" in space:
        space_pages["file_commands"] = space["file_commands"]  # D226
    if "download_commands" in space:
        space_pages["download_commands"] = space["download_commands"]  # D464
    if "quick" in space:
        space_pages["quick"] = space["quick"]  # D252
    if "scope" in space:
        space_pages["scope"] = space["scope"]  # D254
    if "map" in source:
        space_pages["maps"] = source["map"]  # D296: each [[map]] of the space's
    if "graph" in source:
        space_pages["graphs"] = source["graph"]  # D361: each [[graph]] of the space's
    if "finds" in space:
        space_pages["finds"] = space["finds"]  # D508
    settings = []
    for entry in source.get("setting", []):
        unknown = set(entry) - set(SETTING_FIELDS)
        if unknown:
            raise PagesError(f"{space['id']}: setting {entry.get('key')} has fields §6.9 does not name: "
                             f"{', '.join(sorted(unknown))}")
        one = {k: entry[k] for k in SETTING_FIELDS if k in entry}
        one.setdefault("synonyms", [])
        one.setdefault("locked", False)
        settings.append({k: one[k] for k in SETTING_FIELDS if k in one})
    canonical = json.dumps(settings, ensure_ascii=False, separators=(",", ":"), sort_keys=True)
    description = {"schema": {"number": space.get("settings_schema", 1),
                              "hash": hashlib.sha256(canonical.encode("utf-8")).hexdigest()[:16]},
                   "settings": settings}
    return space_pages, description


# ---- The lint.

def lint_setting(space, s, failures):
    key, kind, default = s["key"], s["type"], s["default"]
    where = f"{space}: setting {key}"
    if kind in NUMERIC:
        if isinstance(default, bool) or not isinstance(default, (int, float)):
            failures.append(f"{where}: its default is not a number")
        else:
            if kind == "integer" and not isinstance(default, int):
                failures.append(f"{where}: an integer's default is not whole")
            lo, hi = s.get("min"), s.get("max")
            if lo is None or hi is None or s.get("step") is None:
                failures.append(f"{where}: a number needs min, max and step")
            elif not lo <= default <= hi:
                failures.append(f"{where}: its default {default} is outside {lo} to {hi}")
            elif s["step"] <= 0:
                failures.append(f"{where}: its step {s['step']} is not above 0")
            else:
                # The settings store takes a value on the step's grid from the least alone, and refuses a whole space
                # whose default it would not take (D379); a slider's last stop is its most.
                for what, x in (("default", default), ("max", hi)):
                    steps = (x - lo) / s["step"]
                    if abs(steps - round(steps)) > 1e-6:
                        failures.append(f"{where}: its {what} {x} is not on its steps of {s['step']} from {lo}")
            for bound in ("min", "max", "step"):
                # Both views round a number to four decimals at most, so a finer bound or step would leave the grid
                # the settings store checks (D266).
                x = s.get(bound)
                if isinstance(x, (int, float)) and not isinstance(x, bool) and abs(x * 1e4 - round(x * 1e4)) > 1e-6:
                    failures.append(f"{where}: its {bound} {x} has more than four decimals")
    else:
        for bound in ("min", "max", "step"):
            if bound in s:
                failures.append(f"{where}: {bound} on a {kind}")
    if kind == "choice":
        values = [c["value"] for c in s.get("choices", [])]
        if len(values) < 2 or len(set(values)) != len(values):
            failures.append(f"{where}: a choice needs two or more distinct choices")
        if default not in values:
            failures.append(f"{where}: its default is not one of its choices")
    elif "choices" in s:
        failures.append(f"{where}: choices on a {kind}")
    if kind == "bool" and not isinstance(default, bool):
        failures.append(f"{where}: its default is not true or false")
    if kind == "tri_state":
        third = s.get("third", "auto")
        if default not in ("on", "off", third):
            failures.append(f"{where}: a tri-state's default is on, off or {third}")
    elif "third" in s:
        failures.append(f"{where}: third on a {kind}")
    if kind in ("text", "key_name", "secret") and not isinstance(default, str):
        failures.append(f"{where}: its default is not text")
    if kind == "key_name" and not re.fullmatch(r"(Ctrl\+|Shift\+|Alt\+)*[A-Za-z0-9]{1,12}", default):
        failures.append(f"{where}: its default is not a key's name")
    if kind == "secret" and default != "":
        failures.append(f"{where}: a secret's default is empty, never a value (PV3)")
    if not AVAILABILITY.fullmatch(s["availability"]):
        failures.append(f"{where}: availability {s['availability']} is not live, later, inert, check:<id>, "
                        "version:<x.y> or requires:<key>")
    if s["availability"] == "later" and not s.get("locked"):
        failures.append(f"{where}: a later setting is locked")


def lint_with(space, s, settings, failures):
    # A setting on another's row: a number on its switch's (1.35, D425), or a picker on a picker's (1.37, D444); both on
    # the same page, one to a row.
    held = s["with"]
    where = f"{space}: setting {s['key']}"
    lead = settings.get(held.get("key"))
    picker = "choices_from" in s
    if not picker and s["type"] not in NUMERIC:
        failures.append(f"{where}: only a number stands on a switch's row (D425), and only a picker, a text with "
                        "choices_from, on a picker's (D444)")
    elif lead is None or lead["home"] != s["home"] or lead is s or (
            "choices_from" not in lead or "with" in lead if picker else lead["type"] != "bool"):
        failures.append(f"{where}: its with names a {'picker with a row of its own' if picker else 'switch'} of the "
                        f"space's, homed on the same page ({'D444' if picker else 'D425'})")
    if not 1 <= len(held.get("label", "")) <= 24:
        failures.append(f"{where}: its words on that row are 1 to 24 characters (D425)")
    if [k for k, one in settings.items() if one.get("with", {}).get("key") == held.get("key")][0] != s["key"]:
        failures.append(f"{where}: another setting stands on the row of {held.get('key')} already (D425)")


def names_member(topic, page):
    """What names the member a block of `page` draws of family `topic` (D215, D254, D429), as both views read it: the
    family's own `of`; else on a scoped page the scope, but for its list's detail; else its list's chosen row."""
    if "of" in topic:
        return topic["of"]
    master = page.get("master")
    if page.get("scoped") and (master is None or topic["id"] != master.get("detail")):
        return "scope"
    return "row" if master is not None else None


def lint_of(where, topic, page, failures):
    """A family that says what names its members (1.36, D429) is drawn where that is chosen."""
    of = topic.get("of")
    if of in ("row", "both") and "master" not in page:
        failures.append(f"{where}: family {topic['id']} follows the chosen row (of = \"{of}\"), on a page with no "
                        "master list (D429)")
    if of in ("scope", "both") and not page.get("scoped"):
        failures.append(f"{where}: family {topic['id']} follows the scope (of = \"{of}\"), on a page that is not "
                        "scoped (D429)")


def lint_columns(where, sections, flow, failures):
    # Sections in two columns (1.35, D426): each run of them gives the left's, then the right's, so that the page's order
    # is the order it is read in; never in a flow, whose steps are read from their top down (D422).
    run = []
    for section in sections + [{}]:
        column = section.get("column")
        if column is not None and (column not in (1, 2) or flow):
            failures.append(f"{where}, section {section['id']}: its column is 1 or 2, and not in a flow (D426)")
            return
        if run and (column is None or column < run[-1]):
            if set(run) != {1, 2}:
                failures.append(f"{where}: sections in columns come as column 1's, then column 2's, each run with both "
                                "(D426)")
            run = []
        if column is not None:
            run.append(column)


def lint(space_pages, description, fixtures, known_spaces):
    failures = []
    space = space_pages["space"]
    pages = {p["id"]: p for p in space_pages["pages"]}
    settings = {s["key"]: s for s in description["settings"]}
    topics = {t["id"]: t for t in space_pages["topics"]}
    commands = set(space_pages["commands"])
    maps = {m["id"]: m for m in space_pages.get("maps", [])}
    graphs = {g["id"]: g for g in space_pages.get("graphs", [])}

    def unique(kind, ids, where):
        seen = set()
        for i in ids:
            if i in seen:
                failures.append(f"{where}: {kind} {i} twice")
            seen.add(i)

    def filter_bar(bar, where, paged=False):
        # A table's or a master list's filter bar (G43, D250): at least one part; each filter on a column by its name;
        # each sort option on a column or a member of each row by its name; the search on one to four columns. Its
        # columns are the topic's, published later, so a view leaves out any it does not find.
        filters, sorts, search = bar.get("filters") or [], bar.get("sort") or [], bar.get("search")
        if not filters and not sorts and search is None:
            failures.append(f"{where}: its filter bar has a filter, a sort option or a search (D250)")
        for f in filters:
            if not FIELD_NAME.fullmatch(f.get("column", "")) or not f.get("label"):
                failures.append(f"{where}: a filter names its column (a name) and has a label (D250)")
            # Rows read a page at a time (D254): the view holds one page, so a filter names its choices, itself or by a
            # state topic's list of them; anywhere else they come from the rows.
            named = [k for k in ("choices", "choices_from") if k in f]
            if paged and len(named) != 1:
                failures.append(f"{where}: a filter on rows read a page at a time names its choices, or a state "
                                "topic's list of them, one of the two (D254)")
            if not paged and "choices_from" in f:
                failures.append(f"{where}: a filter takes its choices from a state topic only on rows read a page at "
                                "a time; others' come from the rows, or its own choices word them (D254, D262)")
            source = f.get("choices_from")
            if source is not None and (source.get("topic") not in topics or
                                       topics[source["topic"]]["shape"] != "state" or
                                       source["topic"] in ("settings", SPACE_STATE) or
                                       topics[source["topic"]].get("family") or
                                       ("field" in source and not FIELD_NAME.fullmatch(source["field"]))):
                failures.append(f"{where}: a filter's choices_from is a state topic of the space's own, not a "
                                "family, and a member's name (D254)")
        unique("filter on column", [f.get("column") for f in filters], where)
        for s in sorts:
            if not FIELD_NAME.fullmatch(s.get("key", "")) or not s.get("label"):
                failures.append(f"{where}: a sort option names its key (a name) and has a label (D250)")
        unique("sort on key", [s.get("key") for s in sorts], where)
        if search is not None and (not 1 <= len(search.get("columns", [])) <= 4 or not search.get("label") or
                                   not all(FIELD_NAME.fullmatch(c) for c in search.get("columns", []))):
            failures.append(f"{where}: its search names one to four columns (names) and has a label (D250)")

    unique("page", [p["id"] for p in space_pages["pages"]], space)
    unique("category", [c["id"] for c in space_pages["categories"]], space)
    unique("topic", list(t["id"] for t in space_pages["topics"]), space)
    unique("setting", [s["key"] for s in description["settings"]], space)
    for name in space_pages.get("slow_commands", []):
        if name not in commands or name in ("settings.set", "settings.reset"):
            failures.append(f"{space}: slow command {name} is a command of the space's own, not a settings command "
                            "(D216)")
    unique("slow command", space_pages.get("slow_commands", []), space)
    for name in space_pages.get("sensitive_commands", []):
        if name not in commands or name in ("settings.set", "settings.reset"):
            failures.append(f"{space}: sensitive command {name} is a command of the space's own, not a settings "
                            "command: a setting is marked sensitive itself (D221)")
    unique("sensitive command", space_pages.get("sensitive_commands", []), space)
    for name in space_pages.get("file_commands", []):
        if name not in commands or name in ("settings.set", "settings.reset"):
            failures.append(f"{space}: file command {name} is a command of the space's own, not a settings command (D226)")
        if name not in space_pages.get("sensitive_commands", []):
            failures.append(f"{space}: file command {name} is marked sensitive too: never from a paired device (D226)")
    unique("file command", space_pages.get("file_commands", []), space)
    downloads = set(space_pages.get("download_commands", []))
    for name in space_pages.get("download_commands", []):
        if name not in commands or name in ("settings.set", "settings.reset"):
            failures.append(f"{space}: download command {name} is a command of the space's own, not a settings command "
                            "(D464)")
        if name not in space_pages.get("sensitive_commands", []):
            failures.append(f"{space}: download command {name} is marked sensitive too: never from a paired device "
                            "(D464)")
        if name in space_pages.get("file_commands", []):
            failures.append(f"{space}: {name} takes a file or gives one, not both (D464)")
    unique("download command", space_pages.get("download_commands", []), space)

    def download_uses(node, where, acts=False):
        # A download command is an action's alone (D464): a page's, a section's or a row's; not a switch, nor one that
        # captures a key first.
        if isinstance(node, dict):
            named = [value for key, value in node.items()
                     if key in ("command", "save", "check", "reset", "restore", "draft", "seen_command")]
            for name in named:
                if isinstance(name, str) and name in downloads and (not acts or "state" in node or "capture" in node):
                    failures.append(f"{where}: {name} is a download command, sent only by a page's, a section's or a "
                                    "row's action (D464)")
            where = f"{space}: {node['id']}" if isinstance(node.get("id"), str) and "category" in node else where
            for key, value in node.items():
                download_uses(value, where, key in ("actions", "row_actions"))
        elif isinstance(node, list):
            for value in node:
                download_uses(value, where, acts)

    for part in ("pages", "quick", "maps"):
        download_uses(space_pages.get(part, []), space)
    files = set(space_pages.get("file_commands", []))

    def file_uses(node, where):
        # A file command is sent only by an upload block (D229): never by an action, a row's, a form or an editor.
        if isinstance(node, dict):
            named = [node.get("command")] if node.get("kind") != "upload" else []
            named += [node.get(part) for part in ("save", "check", "reset", "restore", "draft")]
            for name in named:
                if isinstance(name, str) and name in files:
                    failures.append(f"{where}: {name} is a file command, sent only by an upload block (D229)")
            where = f"{space}: {node['id']}" if isinstance(node.get("id"), str) and "category" in node else where
            for value in node.values():
                file_uses(value, where)
        elif isinstance(node, list):
            for value in node:
                file_uses(value, where)

    file_uses(space_pages.get("pages", []), space)
    for t in space_pages["topics"]:
        if (t["shape"] == "stream") != ("ring" in t):
            failures.append(f"{space}: topic {t['id']}: a stream names its ring, a state does not")
        if t["id"] == SPACE_STATE and t["shape"] != "state":
            failures.append(f"{space}: topic {SPACE_STATE} is a state topic (D188)")
        if t.get("family") and (t["shape"] != "state" or t["id"] in ("settings", SPACE_STATE)):
            failures.append(f"{space}: topic {t['id']}: a family is a state topic of the space's own (D215)")
        if "of" in t and not t.get("family"):
            failures.append(f"{space}: topic {t['id']}: of says what names a family's members, and it is no family "
                            "(D429)")
    families = {tid for tid, t in topics.items() if t.get("family")}

    # 2. The rail.
    placed = {}
    for c in space_pages["categories"]:
        for p in c["pages"]:
            if p not in pages:
                failures.append(f"{space}: category {c['id']} lists {p}, which is not a page")
            elif p in placed:
                failures.append(f"{space}: page {p} in two categories")
            placed[p] = c["id"]
    category_ids = {c["id"] for c in space_pages["categories"]}
    for pid, p in pages.items():
        if "flow" in p:
            # A flow (D278) is outside the rail: no category lists it, and its own names the one open while it is.
            if pid in placed:
                failures.append(f"{space}: page {pid} is a flow, outside the rail: no category lists it (D278)")
            elif p["category"] not in category_ids:
                failures.append(f"{space}: flow {pid} names category {p['category']}, which is not one of the "
                                "space's (D278)")
        elif placed.get(pid) != p["category"]:
            failures.append(f"{space}: page {pid} names category {p['category']}, but is not listed in it")
    foot = None
    for c in space_pages["categories"]:
        if c.get("foot"):
            foot = c["id"]
        elif foot is not None:
            failures.append(f"{space}: category {c['id']} follows {foot}, at the rail's foot; the foot's categories "
                            f"come last (D248)")

    # The top bar's Quick switches (G45, D252): each a shortcut to a switch or a choice of the space's, by its key
    # alone; or a session switch of the space's own, its command sent {on}, its state a boolean member of a state topic
    # of the space's, and the page it lives in.
    quick = space_pages.get("quick", [])
    for q in quick:
        qwhere = f"{space}: quick switch {q.get('key') or q.get('id')}"
        if "key" in q:
            if set(q) != {"key"}:
                failures.append(f"{qwhere}: a setting's shortcut names its key alone; its words and home are the "
                                "setting's (D252)")
            setting = settings.get(q["key"])
            if setting is None or setting["type"] not in ("bool", "choice"):
                failures.append(f"{qwhere}: names a switch or a choice of the space's settings (D252)")
            continue
        if set(q) != {"id", "label", "command", "state", "home"}:
            failures.append(f"{qwhere}: a session switch has an id, a label, a command, a state and a home, and no "
                            "key (D252)")
            continue
        name = q["command"]
        if (name not in commands or name in ("settings.set", "settings.reset") or name in files or
                name in space_pages.get("slow_commands", [])):
            failures.append(f"{qwhere}: sends a command of the space's own, neither a settings, a file nor a slow "
                            "command (D252)")
        topic = q["state"].get("topic")
        if (topic not in topics or topics[topic]["shape"] != "state" or topic in ("settings", SPACE_STATE) or
                topic in families):
            failures.append(f"{qwhere}: its state is on a state topic of the space's own, not a family (D252)")
        if not FIELD_NAME.fullmatch(q["state"].get("field", "")):
            failures.append(f"{qwhere}: its state field is a name (a-z, 0-9, _; 1 to 32)")
        if q["home"] not in pages:
            failures.append(f"{qwhere}: its home {q['home']} is not a page of the space's (D252)")
        elif pages[q["home"]].get("browser_only"):
            failures.append(f"{qwhere}: its home is a page in game too, not a browser-only one (D258)")
        if not q["label"]:
            failures.append(f"{qwhere}: has a label")
    unique("quick switch", [q.get("key") or q.get("id") for q in quick], space)

    # A space's scope (G45, D254): its chooser's label and the state topic (or member) holding its choices; a scoped
    # page follows it.
    scope = space_pages.get("scope")
    if scope is not None:
        st = scope.get("topic")
        if st not in topics or topics[st]["shape"] != "state" or st in families or st in ("settings", SPACE_STATE):
            failures.append(f"{space}: its scope is on a state topic of the space's own, not a family (D254)")
        if "field" in scope and not FIELD_NAME.fullmatch(scope["field"]):
            failures.append(f"{space}: its scope's field is a name (a-z, 0-9, _; 1 to 32)")
        if not 1 <= len(scope.get("label", "")) <= 32:
            failures.append(f"{space}: its scope's label is 1 to 32 characters")

    # What the search finds of the space's own (1.43, D508): a state topic no page draws, and the empty search's words.
    finds = space_pages.get("finds")
    if finds is not None:
        lint_finds(space, finds, space_pages, topics, families, fixtures, failures)

    def page_source(src, where):
        # Rows read a page at a time (D254): a command of the space's own that answers within 10 s, and a state topic
        # of the space's own whose change means new rows.
        name = src.get("command")
        if (name not in commands or name in ("settings.set", "settings.reset") or name in files or
                name in space_pages.get("slow_commands", [])):
            failures.append(f"{where}: its rows come from a command of the space's own, neither a settings, a file "
                            "nor a slow command (D254)")
        changes = src.get("changes")
        if changes is not None and (changes not in topics or topics[changes]["shape"] != "state" or
                                    changes in families or changes in ("settings", SPACE_STATE)):
            failures.append(f"{where}: its changes topic is a state topic of the space's own, not a family (D254)")

    # 3 and 4: each page, its blocks and its settings.
    homed = {}
    for pid, p in pages.items():
        where = f"{space}: page {pid}"
        if ("tabs" in p) == ("sections" in p):
            failures.append(f"{where}: tabs or sections, not both or neither")
        if ("increment" in p) == ("tag" in p):
            failures.append(f"{where}: an increment or a tag, one of them")
        if not 3 <= len(p["help"]["steps"]) <= 5:
            failures.append(f"{where}: its help has {len(p['help']['steps'])} steps, not three to five")
        for link in p["related"]:
            other, _, target = link.rpartition("/")
            if link == pid:
                failures.append(f"{where}: links to itself")
            elif other:
                if target not in known_spaces.get(other, set()):
                    failures.append(f"{where}: Related link {link} names no page of a built-in space")
            elif link not in pages:
                failures.append(f"{where}: Related link {link} is not a page")
        sections = list(p.get("sections", []))
        for tab in p.get("tabs", []):
            sections += tab["sections"]
        if p.get("live"):
            # A live page (D252): something on it moves by itself, a topic a block draws or its master list's.
            drawn = [b for sec in sections for b in sec["blocks"] + sec.get("advanced", [])
                     if b.get("topic") not in (None, "settings") or "page" in b]
            if not drawn and "master" not in p:
                failures.append(f"{where}: a live page draws a topic of the space's, which Live updates holds (D252)")
        if p.get("scoped") and scope is None:
            failures.append(f"{where}: a scoped page follows the space's scope, which the space does not declare (D254)")
        master = p.get("master")  # a master list, its detail the page's own tabs and sections (D215)
        # A map's chosen item names a member of its layer's detail family, as a master's chosen row does (D307).
        map_details = {layer["detail_family"] for sec in sections for b in sec["blocks"] + sec.get("advanced", [])
                       if b.get("component") == "map"
                       for layer in maps.get((b.get("props") or {}).get("map"), {}).get("layers", [])
                       if "detail_family" in layer}
        # A graph's chosen node names a member of its detail family, as a map's chosen item does (D361).
        map_details |= {graphs[g]["detail_family"] for sec in sections for b in sec["blocks"] + sec.get("advanced", [])
                        if b.get("component") == "graph"
                        for g in [(b.get("props") or {}).get("graph")]
                        if isinstance(g, str) and g in graphs and "detail_family" in graphs[g]}
        if master is not None:
            mt = master.get("topic")
            if ("topic" in master) == ("page" in master):
                failures.append(f"{where}: its master list reads a topic or a page source, one of the two (D254)")
            elif "page" in master:
                page_source(master["page"], f"{where}: its master list")
            elif (mt not in topics or topics[mt]["shape"] != "state" or mt in ("settings", SPACE_STATE) or
                  (mt in families and not p.get("scoped"))):
                failures.append(f"{where}: its master list's topic is a state topic of the space's own; a family only "
                                "on a scoped page, whose scope names its member (D215, D254)")
            if mt in families and topics[mt].get("of", "scope") != "scope":
                failures.append(f"{where}: its master list is the scope's member of its family, which says "
                                f"of = \"{topics[mt]['of']}\" (D429)")
            if master.get("detail") not in families:
                failures.append(f"{where}: its master list's detail is a family the space declares (D215)")
            elif topics[master["detail"]].get("of") == "scope":
                failures.append(f"{where}: its master list's detail follows the chosen row, alone or with the scope, "
                                "not the scope alone (D429)")
            else:
                lint_of(f"{where}: its master list's detail", topics[master["detail"]], p, failures)
            if "unscoped" in master and (not p.get("scoped") or mt not in families or
                                         not own_state(master["unscoped"], topics, families)):
                failures.append(f"{where}: its master list's unscoped is a plain state topic of the space's own, in "
                                "place of a scoped page's family while no scope is in view (D431)")
            if not FIELD_NAME.fullmatch(master.get("key", "")) or not master.get("label"):
                failures.append(f"{where}: its master list has a key column (a name) and a label")
            if "group" in master and ("page" in master or not FIELD_NAME.fullmatch(master["group"]) or
                                      master["group"] == master.get("key")):
                failures.append(f"{where}: its master list's group is a member of its rows (a name), not their key, and "
                                "only of a list that comes whole, not a page at a time (D409)")
            if "filter_bar" in master:
                filter_bar(master["filter_bar"], f"{where}: its master list", paged="page" in master)
            for words in ("empty", "none"):
                if words in master and not 1 <= len(master[words]) <= 160:
                    failures.append(f"{where}: its master list's {words} is 1 to 160 characters")
        flow = p.get("flow")
        if flow is not None:
            # A flow (D278): its tabs its steps, the space's state topic saying which is shown and its command moving it.
            fwhere = f"{where}: its flow"
            steps = [t["id"] for t in p.get("tabs", [])]
            if not 2 <= len(steps) <= 12 or "sections" in p:
                failures.append(f"{where}: a flow's steps are its tabs, two to twelve, and it has no sections of its "
                                "own (D278)")
            if master is not None or p.get("live") or p.get("scoped"):
                failures.append(f"{where}: a flow has no master list and is neither live nor scoped: its steps follow "
                                "the space at once (D278)")
            ft = flow.get("topic")
            if (ft not in topics or topics[ft]["shape"] != "state" or ft in ("settings", SPACE_STATE) or
                    ft in families or topics[ft].get("private")):
                failures.append(f"{fwhere}: its state is a state topic of the space's own, neither a family nor "
                                "private (D278)")
            name = flow.get("command")
            if name not in commands or name in ("settings.set", "settings.reset") or name in files:
                failures.append(f"{fwhere}: it sends a command of the space's own, neither a settings nor a file "
                                "command (D278)")
            optional = flow.get("optional", [])
            unique("optional step", optional, fwhere)
            for step in optional:
                if step not in steps:
                    failures.append(f"{fwhere}: optional step {step} is not one of its steps (D278)")
            if steps and steps[-1] in optional:
                failures.append(f"{fwhere}: its last step is never optional: its button is Done (D278)")
            if "done" in flow and not 1 <= len(flow["done"]) <= 32:
                failures.append(f"{fwhere}: its done label is 1 to 32 characters")
            then = flow.get("then")
            if then is not None and (then not in pages or "flow" in pages[then] or
                                     pages[then].get("browser_only")):
                failures.append(f"{fwhere}: then names a page of the space's rail, in game too, not a flow (D278)")
            homed_here = [k for k, st in settings.items() if st.get("home") == pid]
            if homed_here:
                failures.append(f"{where}: a flow is no setting's home, for every setting's is on the rail "
                                f"({homed_here[0]}); a step links to it with a shortcut (invariant 12, D278)")
        # A tab shown while a topic has something for it (1.36, D432), and a section (1.37, D443), in a flow's step too:
        # one a block of the page could draw.
        follows = [("tab", t, t["sections"], "D432") for t in p.get("tabs", []) if "shown_with" in t]
        follows += [("section", s, [s], "D443") for s in sections if "shown_with" in s]
        for what, held, holds, why in follows:
            shown = held["shown_with"]
            twhere = f"{where}: {what} {held['id']}"
            topic = shown.get("topic")
            if flow is not None and what == "tab":
                failures.append(f"{twhere}: a flow's steps are its space's, never shown with a topic (D432)")
            elif topic not in topics or topics[topic]["shape"] != "state" or topic in ("settings", SPACE_STATE):
                failures.append(f"{twhere}: it is shown with a state topic of the space's ({why})")
            elif topic in families and (topic in map_details or names_member(topics[topic], p) is None):
                failures.append(f"{twhere}: it is shown with family {topic}, whose member neither a chosen row nor the "
                                f"scope names on this page ({why})")
            elif topic in families:
                lint_of(twhere, topics[topic], p, failures)
            if "field" in shown and not FIELD_NAME.fullmatch(shown["field"]):
                failures.append(f"{twhere}: its shown_with's field is a name (a-z, 0-9, _; 1 to 32)")
            for key in sorted(k for sec in holds for b in sec["blocks"] + sec.get("advanced", [])
                              if b["kind"] == "settings" for k in b.get("keys", [])):
                failures.append(f"{twhere}: {key} is homed on a {what} that may not be shown; a setting is "
                                f"always reachable (invariant 12, {why})")
        # (A block may draw any family on a page with a master list: the chosen row's key names its member, D215.)
        unique("tab", [t["id"] for t in p.get("tabs", [])], where)
        unique("section", [s["id"] for s in sections], where)
        unique("action", [a["id"] for a in p.get("actions", [])], where)
        # A page in the browser alone, shown with a setting, gated, with a ribbon (D258; D5, D10's Workshop).
        if "shown_with" in p:
            setting = settings.get(p["shown_with"])
            if setting is None or setting["type"] != "bool":
                failures.append(f"{where}: it is shown with a switch of the space's settings (D258)")
        if "gate" in p:
            if not p.get("browser_only"):
                failures.append(f"{where}: a gate is a browser-only page's (D258)")
            if not 1 <= len(p["gate"].get("words", "")) <= 256 or not 1 <= len(p["gate"].get("confirm", "")) <= 32:
                failures.append(f"{where}: its gate has its words (1 to 256 characters) and a confirm label (1 to 32)")
        if "ribbon" in p and not 1 <= len(p["ribbon"]) <= 32:
            failures.append(f"{where}: its ribbon is 1 to 32 characters")
        if p.get("browser_only"):
            homed_here = [k for k, st in settings.items() if st.get("home") == p["id"]]
            if homed_here:
                failures.append(f"{where}: a browser-only page is no setting's home, for every setting is reachable "
                                f"in game ({homed_here[0]}) (D258)")
        for run in [list(p.get("sections", []))] + [t["sections"] for t in p.get("tabs", [])]:
            lint_columns(where, run, "flow" in p, failures)
        for section in sections:  # a section's chip, live status and own actions (D202)
            swhere = f"{where}, section {section['id']}"
            if "chip" in section and not 1 <= len(section["chip"]) <= 24:
                failures.append(f"{swhere}: its chip is 1 to 24 characters")
            status = section.get("status")
            if status is not None:
                topic = status.get("topic")
                if (topic not in topics or topics[topic]["shape"] != "state" or topic in ("settings", SPACE_STATE) or
                        topic in families):
                    failures.append(f"{swhere}: its status names a state topic of the space's own")
                if "field" in status and not FIELD_NAME.fullmatch(status["field"]):
                    failures.append(f"{swhere}: its status field is a name (a-z, 0-9, _; 1 to 32)")
            unique("section action", [a["id"] for a in section.get("actions", [])], swhere)
            for action in section.get("actions", []):
                lint_opens(f"{swhere}: action {action['id']}", action, pid, pages, failures)
                if "state" in action:
                    failures.append(f"{swhere}: action {action['id']} has a state; a switch is a header action's "
                                    "alone (D256)")
                if action["command"] not in commands or not action["label"]:
                    failures.append(f"{swhere}: action {action['id']} has a label and sends a command of the space")
                if action["tone"] == "destructive" and not action.get("confirm"):
                    failures.append(f"{swhere}: destructive action {action['id']} has no confirmation")
                lint_confirm_after(f"{swhere}: action {action['id']}", action, failures)
                lint_choice(f"{swhere}: action {action['id']}", action, topics, families, master, failures)
                lint_place(f"{swhere}: action {action['id']}", action, settings, pid, failures)
        for action in p.get("actions", []):
            lint_opens(f"{where}: action {action['id']}", action, pid, pages, failures)
            if action["command"] not in commands:
                failures.append(f"{where}: action {action['id']} sends {action['command']}, not a command of the space")
            if action["tone"] == "destructive" and not action.get("confirm"):
                failures.append(f"{where}: destructive action {action['id']} has no confirmation")
            lint_confirm_after(f"{where}: action {action['id']}", action, failures)
            lint_choice(f"{where}: action {action['id']}", action, topics, families, p.get("master"), failures)
            lint_place(f"{where}: action {action['id']}", action, settings, pid, failures)
            state = action.get("state")
            if state is not None:
                # A header switch (D256): a session switch's form, as a quick switch's (D252), drawn in the header.
                awhere = f"{where}: action {action['id']}"
                name = action["command"]
                if (name in ("settings.set", "settings.reset") or name in files or
                        name in space_pages.get("slow_commands", [])):
                    failures.append(f"{awhere}: a switch sends a command of the space's own, neither a settings, a "
                                    "file nor a slow command (D256)")
                if action["tone"] == "destructive" or "confirm_after_ms" in action:
                    failures.append(f"{awhere}: a switch is never destructive, and its confirmation never waits (D256)")
                if "confirm" in action and not action["confirm"]:
                    failures.append(f"{awhere}: its confirm has words, asked before it is turned on (D410)")
                topic = state.get("topic")
                if (topic not in topics or topics[topic]["shape"] != "state" or topic in ("settings", SPACE_STATE) or
                        topic in families):
                    failures.append(f"{awhere}: its state is on a state topic of the space's own, not a family (D256)")
                if not FIELD_NAME.fullmatch(state.get("field", "")):
                    failures.append(f"{awhere}: its state field is a name (a-z, 0-9, _; 1 to 32)")
        for section in sections:
            for block in section["blocks"] + section.get("advanced", []):
                kind = block["kind"]
                bwhere = f"{where}, section {section['id']}"
                if block.get("topic") in families and block["topic"] not in map_details:
                    lint_of(bwhere, topics[block["topic"]], p, failures)
                if "row_detail" in block and "of" in topics.get(block["row_detail"].get("family"), {}):
                    failures.append(f"{bwhere}: family {block['row_detail']['family']} is a table row's, which its key "
                                    "alone names, and says of (D400, D429)")
                preview = kind == "component" and block.get("component") == "report_preview"
                if kind not in ("form", "upload") and any(k in block for k in ("fields", "submit")):
                    failures.append(f"{bwhere}: command, fields and submit belong to a form block (D195)")
                if kind not in ("form", "upload") and "command" in block and not preview:
                    failures.append(f"{bwhere}: command, fields and submit belong to a form block (D195), and a "
                                    "command to a report preview (D251)")
                if preview and "command" in block and (block["command"] not in commands or
                                                       block["command"] in space_pages.get("file_commands", [])):
                    failures.append(f"{bwhere}: a report preview's switches send a command of the space's, not a file "
                                    "command (D251)")
                if "share" in block:
                    # A report preview's Copy and Save (D263): one or both; Save the space's own command, sensitive
                    # (never from a paired device, D221) and not a file command.
                    share = block["share"]
                    save = share.get("save")
                    if not preview:
                        failures.append(f"{bwhere}: share belongs to a report preview (D263)")
                    elif share.get("copy") is not True and save is None:
                        failures.append(f"{bwhere}: a report preview's share offers Copy, Save or both (D263)")
                    elif block.get("topic") in families:
                        failures.append(f"{bwhere}: a report preview's share is on a topic of its own, not a family "
                                        "(D263: its Save names no member)")
                    if save is not None and (save not in commands or save.startswith("settings.") or
                                             save in space_pages.get("file_commands", []) or
                                             save not in space_pages.get("sensitive_commands", [])):
                        failures.append(f"{bwhere}: a report preview's Save sends a command of the space's, sensitive "
                                        "and not a file command (D221, D263)")
                if kind == "document":
                    # A document (G44, D251): a family's member on a master page, drawn whole, and nothing else.
                    topic = block.get("topic")
                    if master is None or topic not in families:
                        failures.append(f"{bwhere}: a document block draws a family on a page with a master list (D251)")
                    if any(k in block for k in ("keys", "component", "props", "row_actions", "row_secret", "editor",
                                                "command", "fields", "submit", "accept", "filter_bar", "row_detail")):
                        failures.append(f"{bwhere}: a document block has its topic, and nothing else (D251)")
                    continue
                if "key" in block and (kind not in ("form", "upload") or master is None or
                                       block["key"] in [f.get("id") for f in block.get("fields") or []]):
                    failures.append(f"{bwhere}: key belongs to a form or an upload block on a page with a master list, "
                                    "and is no field's id (D499)")
                if "file_name" in block and (kind != "upload" or block["file_name"] in (block.get("key"), "confirm")):
                    failures.append(f"{bwhere}: file_name belongs to an upload block, and is not its key (D504)")
                if "several" in block and (kind != "upload" or block["several"] is not True):
                    failures.append(f"{bwhere}: several is an upload block's, and true where it stands (D499)")
                if kind != "upload" and "accept" in block:
                    failures.append(f"{bwhere}: accept belongs to an upload block (D226)")
                if kind == "upload":
                    accept = block.get("accept", "")
                    if (block.get("command") not in space_pages.get("file_commands", []) or not block.get("submit") or
                            any(k in block for k in ("keys", "component", "topic", "props", "fields", "row_actions",
                                                     "row_secret", "editor"))):
                        failures.append(f"{bwhere}: an upload block has a file command of the space's, a submit label "
                                        "and an optional accept, and nothing else (D226)")
                    if accept and not all(re.fullmatch(r"\.[a-z0-9]{1,8}", part.strip()) for part in accept.split(",")):
                        failures.append(f"{bwhere}: an upload block's accept lists extensions such as \".zip, .toml\"")
                    continue
                if kind != "editor" and "editor" in block:
                    failures.append(f"{bwhere}: editor belongs to an editor block (D217)")
                if kind == "editor":
                    ed = block.get("editor") or {}
                    topic = block.get("topic")
                    if (not ed or any(k in block for k in ("keys", "component", "props", "row_actions", "row_secret"))):
                        failures.append(f"{bwhere}: an editor block has its topic and its editor, and nothing else (D217)")
                    if (topic not in topics or topics[topic]["shape"] != "state" or
                            topic in ("settings", SPACE_STATE)):
                        failures.append(f"{bwhere}: an editor's topic is a state topic or a family of the space's own")
                    elif topic in families and master is None and not p.get("scoped") and topic not in map_details:
                        failures.append(f"{bwhere}: an editor draws family {topic} on a page with no master list (D215)")
                    for part in ("save", "check", "reset", "restore", "draft"):
                        if part in ed and ed[part] not in commands:
                            failures.append(f"{bwhere}: the editor's {part} sends {ed[part]}, not a command of the space")
                    if "save" not in ed:
                        failures.append(f"{bwhere}: an editor has a save command")
                    if "draft" in ed and ed["draft"] not in space_pages.get("slow_commands", []):
                        failures.append(f"{bwhere}: the editor's draft is a slow command (D216)")
                    if "notes_max" in ed and not 1 <= ed["notes_max"] <= 400:
                        failures.append(f"{bwhere}: the editor's notes_max is 1 to 400")
                    continue
                if (("row_actions" in block or "row_secret" in block) and
                        (kind != "component" or block.get("component") != "table")):
                    failures.append(f"{bwhere}: row actions and a row secret go on a table (D192, D194)")
                if "row_detail" in block:
                    # What a table's row opens under it (1.33, D400): a family's member, by one of the row's columns.
                    if kind != "component" or block.get("component") != "table":
                        failures.append(f"{bwhere}: a row's detail goes on a table (D400)")
                    if block["row_detail"].get("family") not in families:
                        failures.append(f"{bwhere}: a row's detail is a family the space declares (D400)")
                stream = kind == "component" and block.get("component") in ("log_tail", "live_feed")
                if "filter_bar" in block and not stream and (kind != "component" or block.get("component") != "table"):
                    failures.append(f"{bwhere}: a filter bar goes on a table, a stream or a page's master list (D250, "
                                    "D257)")
                elif "filter_bar" in block:
                    if stream and block["filter_bar"].get("sort"):
                        failures.append(f"{bwhere}: a stream's filter bar has filters and a search, and no sort: its "
                                        "rows come in time's order (D257)")
                    filter_bar(block["filter_bar"], bwhere, paged="page" in block)
                if "page" in block and (kind != "component" or block.get("component") != "table"):
                    failures.append(f"{bwhere}: a page source belongs to a table block (D254)")
                if kind == "component" and block.get("component") == "wizard_steps":
                    failures.append(f"{bwhere}: a flow's steps are drawn from its tabs, by its flow; wizard_steps is "
                                    "no block of its own (D278)")
                if kind == "component" and block.get("component") == "filter_bar":
                    failures.append(f"{bwhere}: a filter bar is a table's own field, filter_bar, not a block of its own "
                                    "(D250)")
                if kind == "form":
                    fields = block.get("fields") or []
                    if (block.get("command") not in commands or not 1 <= len(fields) <= 4 or
                            not block.get("submit") or any(k in block for k in ("keys", "component", "topic"))):
                        failures.append(f"{bwhere}: a form block has a declared command, one to four fields and a "
                                        "submit label, and nothing else (D195)")
                    unique("form field", [f["id"] for f in fields], bwhere)
                    for f in fields:
                        most = 2000 if f.get("prose") else 200  # a prose field takes several lines (D251)
                        if not f.get("label") or not 1 <= f.get("max", 0) <= most:
                            failures.append(f"{bwhere}: form field {f['id']} has a label and a max of 1 to {most}")
                        if "example" in f and (not 1 <= len(f["example"]) <= 60 or "\n" in f["example"]):
                            failures.append(f"{bwhere}: form field {f['id']}'s example is one line of 1 to 60 "
                                            "characters (D445)")
                    continue
                if kind in ("settings", "shortcuts"):
                    if not block.get("keys") or "component" in block or "topic" in block:
                        failures.append(f"{bwhere}: a {kind} block has keys alone")
                    for key in block.get("keys", []):
                        if key not in settings:
                            failures.append(f"{bwhere}: {key} is not a setting of the space")
                        elif kind == "settings":
                            if settings[key]["home"] != pid:
                                failures.append(f"{bwhere}: {key} is homed on {settings[key]['home']}, not here")
                            homed.setdefault(key, []).append(pid)
                            beside = settings[key].get("with", {}).get("key")
                            keys = block["keys"]
                            if beside is not None and (keys.index(key) == 0 or keys[keys.index(key) - 1] != beside):
                                failures.append(f"{bwhere}: {key} comes right after {beside}, on whose row it stands "
                                                "(D425)")
                        elif settings[key]["home"] == pid:
                            failures.append(f"{bwhere}: a shortcut to {key}, which is homed here")
                else:
                    component = block.get("component")
                    if component is None or "keys" in block:
                        failures.append(f"{bwhere}: a component block names its component, and no keys")
                        continue
                    topic = block.get("topic")
                    if "page" in block:
                        # A table read a page at a time (D254): its source instead of a topic.
                        if topic is not None:
                            failures.append(f"{bwhere}: a table reads a topic or a page source, one of the two (D254)")
                        elif component == "table":
                            page_source(block["page"], bwhere)
                    elif component in NO_TOPIC_COMPONENTS:
                        if topic is not None:
                            failures.append(f"{bwhere}: {component} takes no topic")
                    elif topic not in topics:
                        failures.append(f"{bwhere}: {component}'s topic {topic} is not one the space declares")
                    elif (topics[topic]["shape"] == "stream") != (component in STREAM_COMPONENTS):
                        failures.append(f"{bwhere}: {component} cannot draw {topics[topic]['shape']} topic {topic}")
                    elif topic == SPACE_STATE:
                        failures.append(f"{bwhere}: {SPACE_STATE} is the framework's topic, drawn by no component")
                    elif topic in families and master is None and not p.get("scoped") and topic not in map_details:
                        failures.append(f"{bwhere}: {component} draws family {topic} on a page with no master list, "
                                        "whose chosen row names its member (D215)")
                    props = block.get("props") or {}
                    if "field" in props and (component in STREAM_COMPONENTS or topic is None or
                                             not isinstance(props["field"], str) or
                                             not FIELD_NAME.fullmatch(props["field"])):
                        failures.append(f"{bwhere}: props.field is a name (a-z, 0-9, _; 1 to 32) on a state component")
                    if "empty" in props and ((topic is None and "page" not in block) or not isinstance(props["empty"], str) or
                                             not 1 <= len(props["empty"]) <= 80):
                        failures.append(f"{bwhere}: props.empty is 1 to 80 characters on a component with a topic")
                    if "newest_first" in props and (component != "log_tail" or
                                                    not isinstance(props["newest_first"], bool)):
                        failures.append(f"{bwhere}: props.newest_first is a boolean on a log tail")
                    if component == "map":
                        # A map block (D296): its map one of the space's, its topic that map's revision topic.
                        drawn = maps.get(props.get("map")) if isinstance(props.get("map"), str) else None
                        if drawn is None:
                            failures.append(f"{bwhere}: a map block names one of the space's maps in props.map (D296)")
                        elif topic != drawn["revision"]:
                            failures.append(f"{bwhere}: a map block's topic is its map's revision topic, "
                                            f"{drawn['revision']} (D296)")
                        if set(props) - {"map"}:
                            failures.append(f"{bwhere}: a map block's props are its map alone (D296)")
                    elif "map" in props:
                        failures.append(f"{bwhere}: props.map is on a map block alone (D296)")
                    if component == "graph":
                        # A graph block (D361): its graph one of the space's, its topic a state topic of its own; on a
                        # scoped page a family of its own too, whose scope's member it draws (D365), as a master's
                        # list may be (D254), but neither the master's detail nor the graph's own families.
                        named = graphs.get(props.get("graph")) if isinstance(props.get("graph"), str) else None
                        if named is None:
                            failures.append(f"{bwhere}: a graph block names one of the space's graphs in props.graph "
                                            "(D361)")
                        scoped_family = p.get("scoped") and topic in families and \
                            topics[topic]["shape"] == "state" and not topics[topic].get("private") and \
                            names_member(topics[topic], p) == "scope" and \
                            topic not in ((named or {}).get("family"), (named or {}).get("detail_family"))
                        if not own_state(topic, topics, families) and not scoped_family:
                            failures.append(f"{bwhere}: a graph block's topic is a state topic of the space's own, "
                                            "neither a family nor private, or on a scoped page a family whose scope's "
                                            "member it draws (D361, D365)")
                        if set(props) - {"graph"}:
                            failures.append(f"{bwhere}: a graph block's props are its graph alone (D361)")
                    elif "graph" in props:
                        failures.append(f"{bwhere}: props.graph is on a graph block alone (D361)")
                    unique("row action", [a["id"] for a in block.get("row_actions", [])], bwhere)
                    for action in block.get("row_actions", []):
                        if action["command"] not in commands or not action["label"]:
                            failures.append(f"{bwhere}: row action {action['id']} has a label and sends a command "
                                            "of the space")
                        if action["tone"] == "destructive" and not action.get("confirm"):
                            failures.append(f"{bwhere}: destructive row action {action['id']} has no confirmation")
                        lint_confirm_after(f"{bwhere}: row action {action['id']}", action, failures)
                        lint_choice(f"{bwhere}: row action {action['id']}", action, topics, families, master, failures,
                                    row=True)
                    if "row_secret" in block and block["row_secret"]["command"] not in commands:
                        failures.append(f"{bwhere}: the row secret sends {block['row_secret']['command']}, "
                                        "not a command of the space")
    for key, s in settings.items():
        lint_setting(space, s, failures)
        if "with" in s:
            lint_with(space, s, settings, failures)
        if "example" in s and (s["type"] != "text" or "choices_from" in s or not 1 <= len(s["example"]) <= 60 or
                               "\n" in s["example"]):
            failures.append(f"{space}: setting {key}: an example is on a text setting that is no picker, one line of 1 to 60 "
                            "characters (D448)")
        if "preview" in s and (s["type"] not in NUMERIC or not s["default"] > 0 or not s.get("min", 0) > 0 or "with" in s):
            failures.append(f"{space}: setting {key}: a preview is on a number with a row of its own, whose default and least "
                            "are above 0: the picture shows the value as a share of the default (D543)")
        source = s.get("choices_from")
        if source is not None and (s["type"] != "text" or "choices" in s or source not in topics or
                                   topics[source]["shape"] != "state" or source in ("settings", SPACE_STATE) or
                                   source in families):
            failures.append(f"{space}: setting {key}: choices_from is on a text setting, naming a state topic of "
                            "the space's own (D193)")
        if source is not None and len(str(s["default"]).encode("utf-8")) > 200:
            failures.append(f"{space}: setting {key}: a picked choice is at most 200 bytes")
        if s["home"] not in pages:
            failures.append(f"{space}: setting {key} is homed on {s['home']}, which is not a page")
        found = homed.get(key, [])
        if len(found) != 1:
            failures.append(f"{space}: setting {key} appears on {len(found)} settings blocks, not exactly one "
                            "(invariant 12)")

    # 8. Fixtures.
    if fixtures is not None:
        for tid, t in topics.items():
            if tid == "settings":
                continue
            if tid in families:
                members = [k for k in fixtures if k.startswith(tid + "/")]
                if not members:
                    failures.append(f"{space}: family {tid} has no member's fixture")
                for k in members:
                    if "/" in k[len(tid) + 1:] or not isinstance(fixtures[k], dict):
                        failures.append(f"{space}: fixture {k} is not an object for one member of {tid}")
                continue
            body = fixtures.get(tid)
            if body is None:
                failures.append(f"{space}: topic {tid} has no fixture")
            elif t["shape"] == "state" and not isinstance(body, dict):
                failures.append(f"{space}: fixture {tid} is not an object (a state)")
            elif t["shape"] == "stream":
                seqs = [row.get("seq") for row in body] if isinstance(body, list) else None
                if not seqs or any(not isinstance(r, dict) for r in body) or \
                        any(not isinstance(q, int) for q in seqs) or seqs != sorted(set(seqs)):
                    failures.append(f"{space}: fixture {tid} is not a list of rows with rising seq numbers")
        for tid in sorted(choice_topics(space_pages)):
            if tid in topics and tid in fixtures:
                lint_choices_body(space, tid, fixtures[tid], failures)
        for tid in fixtures:
            if tid not in topics and tid.rpartition("/")[0] not in families:
                failures.append(f"{space}: fixture {tid} is for no declared topic or family")
        lint_members(space, scope, topics, fixtures, failures)
        state = fixtures.get(SPACE_STATE) if SPACE_STATE in topics else None
        if isinstance(state, dict):
            # The space's greyed pages (D188): a view draws no words over 200 bytes, and so leaves such a page usable;
            # and the setting behind a page's words (D389), whose link both views leave out unless it leads somewhere.
            def said(words):
                return isinstance(words, str) and 1 <= len(words.encode()) <= 200

            greyed, by = state.get("greyed", {}), state.get("settings", {})
            if not isinstance(greyed, dict) or any(p not in pages or not said(w) for p, w in greyed.items()) or \
                    ("inactive" in state and not said(state["inactive"])):
                failures.append(f"{space}: fixture {SPACE_STATE}: greyed names pages of the space, each with words of "
                                "1 to 200 bytes, as inactive's (D188)")
            if not isinstance(by, dict) or any(p not in pages or not isinstance(k, str) or k not in settings or
                                               settings[k]["home"] == p for p, k in by.items()):
                failures.append(f"{space}: fixture {SPACE_STATE}: settings names, for a page, the key of a setting of "
                                "the space homed on another page (D389)")
        for pid, p in pages.items():
            # A flow's state (D278): the step it shows one of its own, the steps done its own, its blocked words at
            # most 160 characters and start a boolean.
            body = fixtures.get(p.get("flow", {}).get("topic", ""))
            if "flow" not in p or not isinstance(body, dict):
                continue
            steps = [t["id"] for t in p.get("tabs", [])]
            done = body.get("done", [])
            if ("step" in body and body["step"] not in steps) or not isinstance(done, list) or \
                    any(d not in steps for d in done) or \
                    ("blocked" in body and (not isinstance(body["blocked"], str) or len(body["blocked"]) > 160)) or \
                    ("start" in body and not isinstance(body["start"], bool)):
                failures.append(f"{space}: fixture {p['flow']['topic']}: a flow's state names its own steps, its "
                                "blocked words at most 160 characters and start a boolean (D278)")
        # A document's quotation (1.31, D372): named below 1.31, as a node's image is, so that an older GraceUI
        # refuses the pages rather than leave the words out.
        quoted = sorted(k for k, v in fixtures.items() if isinstance(v, dict) and isinstance(v.get("blocks"), list)
                        and any(isinstance(b, dict) and "quote" in b for b in v["blocks"]))
        if quoted and space_pages.get("minor", 0) < 31:
            failures.append(f"{space}: fixture {quoted[0]}: a document's quotation arrived in protocol 1.31, after "
                            f"this page data's minor {space_pages.get('minor', 0)}; build with --minor 31 or more "
                            "(D331, D372)")
    lint_maps(space, space_pages, topics, families, fixtures, failures, settings, commands)
    lint_graphs(space, space_pages, topics, families, fixtures, failures)
    lint_pc_only(space, space_pages, description, failures)
    lint_private(space, space_pages, description, failures)
    return failures


MAP_ID = re.compile(r"^[a-z0-9._-]{1,32}$")


def lint_members(space, scope, topics, fixtures, failures):
    """In the fixtures, the scopes a family of both is named by (D429): a choice's id with no dot, so that no two pairs
    of a scope and a key name one member, and every member <family>/<scope>.<key> of one of them."""
    both = sorted(tid for tid, t in topics.items() if t.get("of") == "both")
    body = fixtures.get((scope or {}).get("topic"))
    if scope is not None and "field" in scope and isinstance(body, dict):
        body = body.get(scope["field"])
    if not both or not isinstance(body, dict) or not isinstance(body.get("choices"), list):
        return
    ids = [c.get("id") for c in body["choices"] if isinstance(c, dict) and isinstance(c.get("id"), str)]
    for one in ids:
        if "." in one:
            failures.append(f"{space}: fixture {scope['topic']}: scope {one} has a dot, which parts a scope from a key in "
                            f"a member of {both[0]} (D429)")
    for tid in both:
        for name in sorted(k for k in fixtures if k.startswith(tid + "/")):
            of, dot, key = name[len(tid) + 1:].partition(".")
            if of not in ids or not key:
                failures.append(f"{space}: fixture {name}: a member of {tid} is {tid}/<scope>.<key>, its scope one the "
                                "scope's topic lists (D429)")


def lint_maps(space, space_pages, topics, families, fixtures, failures, settings=None, commands=None):
    """10. A space's maps (D296): their ids, levels, heights, metres and revision topics, and those topics' fixtures;
    since 1.25 their layers, time now and seen command (D307 to D310), and the layers' items in the fixtures; since
    1.26 their glow level's setting (D314)."""
    seen, revisions = set(), {}
    settings = settings or {}
    commands = commands or set()
    layer_topics = {}
    for m in space_pages.get("maps", []):
        mid = m["id"]
        where = f"{space}: map {mid}"
        if not MAP_ID.fullmatch(mid):
            failures.append(f"{where}: a map's id is 1 to 32 of a-z, 0-9, '.', '_' and '-' (D296)")
        if mid in seen:
            failures.append(f"{where} twice")
        seen.add(mid)

        def grid(tiles, what):
            if len(tiles) != 2 or any(not 1 <= t <= 64 for t in tiles):
                failures.append(f"{where}: {what} is [columns, rows], 1 to 64 tiles each (D296)")

        levels = m["levels"]
        if not levels:
            failures.append(f"{where}: a map has one to six levels (D296)")
        last = None
        for i, level in enumerate(levels):
            grid(level["tiles"], f"level {i}'s grid")
            scale = level["scale"]
            if (i == 0 and scale != 1) or not 0 < scale <= 1 or (last is not None and scale >= last):
                failures.append(f"{where}: level {i}'s scale: 1 for level 0, then each smaller, above 0 (D296)")
            last = scale
        heights = m.get("heights")
        if heights is not None:
            grid(heights["tiles"], "its heights' grid")
            if not 1 <= heights["levels"] <= 6:
                failures.append(f"{where}: its heights have 1 to 6 levels (D296)")
            if "metres" not in m:
                failures.append(f"{where}: a map with heights says the ground it covers in metres (D296)")
        metres = m.get("metres")
        if metres is not None and (len(metres) != 2 or any(not 1 <= x <= 1_000_000 for x in metres)):
            failures.append(f"{where}: metres is [width, height], 1 to 1,000,000 each (D296)")
        rev = m["revision"]
        t = topics.get(rev)
        if t is None or t["shape"] != "state" or rev in families or t.get("private") or \
                rev in ("settings", SPACE_STATE):
            failures.append(f"{where}: its revision {rev} is a state topic of the space's own, neither a family nor "
                            "private (D296)")
        if rev in revisions:
            failures.append(f"{where}: its revision {rev} is map {revisions[rev]}'s too (D296)")
        revisions[rev] = mid
        body = fixtures.get(rev) if fixtures is not None else None
        if isinstance(body, dict):
            r, name = body.get("rev"), body.get("name")
            if not isinstance(r, int) or isinstance(r, bool) or not 0 <= r < 2 ** 32 or \
                    (name is not None and (not isinstance(name, str) or not 1 <= len(name) <= 64)) or \
                    set(body) - {"rev", "name"}:
                failures.append(f"{space}: fixture {rev}: a map's revision is {{rev, name}}, rev a whole number "
                                "below 2^32 and name 1 to 64 characters (D296)")
        lint_map_layers(space, m, topics, families, fixtures, failures, settings, commands, layer_topics)


GRAPH_NODE_ID = re.compile(r"^[a-z0-9._/-]{1,64}$")
PICTURE_KEY = re.compile(r"^[a-z0-9._-]{1,64}$")
WINDOWS_DEVICE = re.compile(r"^(con|prn|aux|nul|com[0-9]|lpt[0-9])$")


def picture_key(key):
    """A picture key of a space's (1.31; grace-pictures' valid_key, D369): 1 to 64 of a-z, 0-9, '.', '_' and '-', and
    not a name Windows keeps for a device before its first '.'."""
    return isinstance(key, str) and PICTURE_KEY.fullmatch(key) is not None and key not in (".", "..") and \
        WINDOWS_DEVICE.fullmatch(key.split(".", 1)[0]) is None
GRAPH_LIMITS = {"nodes": 4096, "links": 16384, "label": 64, "tip": 160, "detail": 64, "parts": 64, "chains": 256,
                "title": 80}
# A topic reaches a view as one frame, at most 256 KiB to a page (§6.8, protocol::frame_limit): so is each body of a
# graph's, its topic's and each part's (D364, correcting D361's 384 KiB, which no frame could carry).
GRAPH_BODY_BYTES = 256 * 1024


def lint_graphs(space, space_pages, topics, families, fixtures, failures):
    """11. A space's graphs (D361, proposal 0020): their ids, kinds and link kinds, their detail family and family of
    parts (D364); and in the fixtures, each graph block's body {nodes, links, parts, chains} and its parts whole: every
    node of a declared kind, an id of the protocol's form once, a label of one line, a whole play time; every link
    between two of its nodes, of a declared kind; every chain (1.30) whole and every node's chain one of them. A view
    leaves out what is not whole; the lint names it, so that a space's author sees it. A detail family may be private
    from 1.30 (proposal 0021 §2.6): a step's conversation is drawn in its blocks alone (D274)."""
    seen = set()
    drawn = {}
    for p in space_pages.get("pages", []):
        for sec in p.get("sections", []) + [x for t in p.get("tabs", []) for x in t["sections"]]:
            for b in sec["blocks"] + sec.get("advanced", []):
                if b.get("component") == "graph" and isinstance((b.get("props") or {}).get("graph"), str):
                    drawn.setdefault(b["props"]["graph"], set()).add(b.get("topic"))
    for g in space_pages.get("graphs", []):
        gid = g["id"]
        where = f"{space}: graph {gid}"
        if not MAP_ID.fullmatch(gid):
            failures.append(f"{where}: a graph's id is 1 to 32 of a-z, 0-9, '.', '_' and '-' (D361)")
        if gid in seen:
            failures.append(f"{where} twice")
        seen.add(gid)
        if not 1 <= len(g["name"]) <= 64:
            failures.append(f"{where}: its name is 1 to 64 characters (D361)")
        kinds = [k["id"] for k in g["kinds"]]
        links = [l["id"] for l in g["links"]]
        if not 1 <= len(kinds) <= 16 or len(set(kinds)) != len(kinds) or \
                any(not GRAPH_NODE_ID.fullmatch(k) for k in kinds) or \
                any(not 1 <= len(k["name"]) <= 32 for k in g["kinds"]):
            failures.append(f"{where}: its kinds are 1 to 16, each id once, of a-z, 0-9, '.', '_', '/' and '-', and a "
                            "name of 1 to 32 characters (D361)")
        if not 1 <= len(links) <= 8 or len(set(links)) != len(links) or \
                any(not GRAPH_NODE_ID.fullmatch(l) for l in links) or \
                any(not 1 <= len(l["name"]) <= 32 for l in g["links"]):
            failures.append(f"{where}: its link kinds are 1 to 8, each id once, and a name of 1 to 32 characters "
                            "(D361)")
        if "time" in g and not 1 <= len(g["time"]) <= 32:
            failures.append(f"{where}: its time axis's words are 1 to 32 characters (D361)")
        detail = g.get("detail_family")
        if detail is not None and detail not in families:
            failures.append(f"{where}: its detail family {detail} is a family topic of the space's (D361)")
        for own in (detail, g.get("family")):
            if "of" in topics.get(own, {}):
                failures.append(f"{where}: family {own} is the graph's own, which its nodes and parts name, and says of "
                                "(D429)")
        family = g.get("family")
        if family is not None and (family not in families or topics.get(family, {}).get("private") or
                                   family == detail):
            failures.append(f"{where}: its family of parts {family} is a family topic of the space's, not private, "
                            "other than its detail family (D364)")
        for drawn_topic in sorted(t for t in drawn.get(gid, set()) if isinstance(t, str)):
            # A scoped graph's topic is a family (D365): each of its members in the fixtures, `<family>/<scope>`.
            names = [drawn_topic] if drawn_topic not in families else \
                sorted(k for k in (fixtures or {}) if k.startswith(drawn_topic + "/"))
            for tid in names:
                body = fixtures.get(tid) if fixtures is not None else None
                if isinstance(body, dict):
                    for name, problem in graph_body_problems(tid, body, family, fixtures, set(kinds), set(links),
                                                             detail is not None):
                        failures.append(f"{space}: fixture {name}: {problem}")
                    chained = [n for n, b in graph_bodies(tid, body, family, fixtures) if "chains" in b]
                    if chained and space_pages.get("minor", 0) < 30:
                        failures.append(f"{space}: fixture {chained[0]}: a graph's chains arrived in protocol 1.30, "
                                        f"after this page data's minor {space_pages.get('minor', 0)}; build with "
                                        "--minor 30 or more, so that an older GraceUI refuses the pages rather than "
                                        "draw the journey without its chains (D331, proposal 0021)")
                    pictured = [n for n, b in graph_bodies(tid, body, family, fixtures)
                                if isinstance(b.get("nodes"), list) and
                                any(isinstance(x, dict) and "image" in x for x in b["nodes"])]
                    if pictured and space_pages.get("minor", 0) < 31:
                        failures.append(f"{space}: fixture {pictured[0]}: a node's image arrived in protocol 1.31, "
                                        f"after this page data's minor {space_pages.get('minor', 0)}; build with "
                                        "--minor 31 or more (D331, proposal 0021 §3.4)")


def graph_bodies(tid, body, family, fixtures):
    """A graph's bodies as both views read them: each part its topic names that the fixtures hold, then its own."""
    parts = body.get("parts") if family is not None else None
    found = [(f"{family}/{k}", (fixtures or {}).get(f"{family}/{k}")) for k in (parts if isinstance(parts, list)
                                                                                 else []) if isinstance(k, str)]
    return [(n, b) for n, b in found if isinstance(b, dict)] + [(tid, body)]


def graph_body_problems(tid, body, family, fixtures, kinds, links, details):
    """What is not whole in a graph's body, as (fixture, words): its topic's body {nodes, links, parts}, and each
    member <family>/<key> its parts name, {nodes, links}, read as both views read them (D364): the parts in the order
    named, then the topic's own, every node id once across them all and every link between two of their nodes. Nothing
    for a whole one."""
    out = []
    bodies = [(tid, body)]
    parts = body.get("parts")
    if parts is not None:
        if family is None or not isinstance(parts, list) or len(parts) > GRAPH_LIMITS["parts"] or \
                any(not isinstance(k, str) or not MAP_ID.fullmatch(k) for k in parts) or len(set(parts)) != len(parts):
            out.append((tid, "parts are a graph's with a family, at most 64 distinct keys of 1 to 32 of a-z, 0-9, "
                             "'.', '_' and '-' (D364)"))
            parts = []
        for key in parts:
            member = (fixtures or {}).get(f"{family}/{key}")
            if not isinstance(member, dict):
                out.append((f"{family}/{key}", f"a part of graph topic {tid} is {{nodes, links}} (D364)"))
            else:
                bodies.insert(len(bodies) - 1, (f"{family}/{key}", member))
    # The chains first, across the bodies (1.30): the nodes' `chain` names one of them.
    chain_ids, chain_count = set(), 0
    for name, part in bodies:
        chains = part.get("chains", [])
        if not isinstance(chains, list):
            continue
        chain_count += len(chains)
        for i, c in enumerate(chains):
            what = f"chain {c.get('id', i + 1) if isinstance(c, dict) else i + 1}"
            if not isinstance(c, dict) or set(c) - {"id", "title", "kind", "detail"} or \
                    not {"id", "title", "kind"} <= set(c):
                out.append((name, f"{what}: a chain is {{id, title, kind, detail}} (proposal 0021)"))
                continue
            if not isinstance(c["id"], str) or not GRAPH_NODE_ID.fullmatch(c["id"]) or c["id"] in chain_ids:
                out.append((name, f"{what}: its id is of a-z, 0-9, '.', '_', '/' and '-', 1 to 64, and once in its "
                                  "graph (proposal 0021)"))
            chain_ids.add(c["id"])
            if not isinstance(c["title"], str) or not 1 <= len(c["title"]) <= GRAPH_LIMITS["title"] or \
                    "\n" in c["title"]:
                out.append((name, f"{what}: its title is one line of 1 to {GRAPH_LIMITS['title']} characters "
                                  "(proposal 0021)"))
            if c["kind"] not in kinds:
                out.append((name, f"{what}: its kind is one of its graph's kinds (proposal 0021)"))
            if "detail" in c and (not details or not isinstance(c["detail"], str) or
                                  not GRAPH_NODE_ID.fullmatch(c["detail"])):
                out.append((name, f"{what}: its detail names a member of its graph's detail family (proposal 0021)"))
    if chain_count > GRAPH_LIMITS["chains"]:
        out.append((tid, f"a graph holds at most {GRAPH_LIMITS['chains']} chains, counted across its parts "
                         "(proposal 0021)"))
    ids, count, edges_in = set(), 0, []
    for name, part in bodies:
        nodes = part.get("nodes", [])
        edges = part.get("links", [])
        if set(part) - ({"nodes", "links", "parts", "chains"} if name == tid else {"nodes", "links", "chains"}) or \
                not isinstance(nodes, list) or not isinstance(edges, list) or \
                not isinstance(part.get("chains", []), list):
            out.append((name, "a graph's body is {nodes, links, chains}, lists, and {parts} on its topic's (D361, "
                              "D364, proposal 0021)"))
            continue
        size = len(json.dumps(part, ensure_ascii=False, separators=(",", ":")).encode("utf-8"))
        if size > GRAPH_BODY_BYTES:
            out.append((name, f"a graph's body is at most {GRAPH_BODY_BYTES // 1024} KiB as JSON ({size // 1024} KiB "
                              "here), one frame to a view; more goes in parts (§6.8, D364)"))
        count += len(nodes)
        edges_in.extend((name, i, l) for i, l in enumerate(edges))
        for problem in graph_node_problems(nodes, ids, kinds, details, chain_ids):
            out.append((name, f"{problem} (D361)"))
    if count > GRAPH_LIMITS["nodes"] or len(edges_in) > GRAPH_LIMITS["links"]:
        out.append((tid, f"a graph holds at most {GRAPH_LIMITS['nodes']} nodes and {GRAPH_LIMITS['links']} links, "
                         "counted across its parts (D361, D364)"))
    for name, i, l in edges_in:
        if not isinstance(l, dict) or set(l) != {"from", "to", "kind"} or l.get("from") not in ids or \
                l.get("to") not in ids or l.get("from") == l.get("to") or l.get("kind") not in links:
            out.append((name, f"link {i + 1}: a link is {{from, to, kind}} between two of its graph's nodes, of one "
                              "of its link kinds (D361)"))
    return out


def graph_node_problems(nodes, ids, kinds, details, chains=frozenset()):
    """What is not whole in one body's nodes, in words; `ids` gathers their ids across the graph's bodies, and
    `chains` holds the chains' ids across them (1.30)."""
    out = []
    for i, n in enumerate(nodes):
        what = f"node {n.get('id', i + 1) if isinstance(n, dict) else i + 1}"
        if not isinstance(n, dict) or set(n) - {"id", "kind", "label", "t", "group", "chain", "detail", "tip", "image"}:
            out.append(f"{what}: a node is {{id, kind, label, t, group, chain, detail, tip, image}}")
            continue
        if "image" in n and not picture_key(n["image"]):
            out.append(f"{what}: its image is a picture key: 1 to 64 of a-z, 0-9, '.', '_' and '-', not a device's "
                       "name before its first '.' (1.31, D369)")
        if "chain" in n and n["chain"] not in chains:
            out.append(f"{what}: its chain is one of its graph's chains (proposal 0021)")
        nid, label, t = n.get("id"), n.get("label"), n.get("t")
        if not isinstance(nid, str) or not GRAPH_NODE_ID.fullmatch(nid) or nid in ids:
            out.append(f"{what}: its id is of a-z, 0-9, '.', '_', '/' and '-', 1 to 64, and once in its graph")
        ids.add(nid)
        if n.get("kind") not in kinds:
            out.append(f"{what}: its kind is one of its graph's kinds")
        if not isinstance(label, str) or not 1 <= len(label) <= GRAPH_LIMITS["label"] or "\n" in label:
            out.append(f"{what}: its label is one line of 1 to {GRAPH_LIMITS['label']} characters")
        if not isinstance(t, int) or isinstance(t, bool) or t < 0:
            out.append(f"{what}: its t is a whole number of seconds of play, 0 or more")
        if "group" in n and (not isinstance(n["group"], str) or not GRAPH_NODE_ID.fullmatch(n["group"])):
            out.append(f"{what}: its group is of an id's form")
        if "tip" in n and (not isinstance(n["tip"], str) or not 1 <= len(n["tip"]) <= GRAPH_LIMITS["tip"] or
                           "\n" in n["tip"]):
            out.append(f"{what}: its tip is one line of 1 to {GRAPH_LIMITS['tip']} characters")
        if "detail" in n and (not details or not isinstance(n["detail"], str) or
                              not GRAPH_NODE_ID.fullmatch(n["detail"])):
            out.append(f"{what}: its detail names a member of its graph's detail family, of an id's form")
    return out


def own_state(tid, topics, families):
    """A state topic of the space's own: neither a family, private, its settings nor its state."""
    t = topics.get(tid)
    return t is not None and t["shape"] == "state" and tid not in families and not t.get("private") and \
        tid not in ("settings", SPACE_STATE)


def lint_map_layers(space, m, topics, families, fixtures, failures, settings, commands, layer_topics):
    """A map's layers (D307, D308), its time now (D309) and its seen command (D310)."""
    mid = m["id"]
    where = f"{space}: map {mid}"
    level0 = m["levels"][0]["tiles"] if m["levels"] else [0, 0]
    grid = (level0[0] * 256, level0[1] * 256) if len(level0) == 2 else (0, 0)
    ids = set()
    for layer in m.get("layers", []):
        lid, kind = layer["id"], layer["kind"]
        lwhere = f"{where}, layer {lid}"
        if not MAP_ID.fullmatch(lid):
            failures.append(f"{lwhere}: a layer's id is 1 to 32 of a-z, 0-9, '.', '_' and '-' (D307)")
        if lid in ids:
            failures.append(f"{lwhere} twice")
        ids.add(lid)
        if not 1 <= len(layer["name"]) <= 64:
            failures.append(f"{lwhere}: its name, the legend's words, is 1 to 64 characters (D307)")
        tid = layer["topic"]
        if not own_state(tid, topics, families) or tid == m["revision"]:
            failures.append(f"{lwhere}: its topic {tid} is a state topic of the space's own, neither a family, "
                            "private nor its map's revision (D307)")
        if tid in layer_topics:
            failures.append(f"{lwhere}: its topic {tid} is layer {layer_topics[tid]}'s too (D307)")
        layer_topics[tid] = f"{mid}/{lid}"
        if "icon" in layer and kind != "marks":
            failures.append(f"{lwhere}: an icon is a marks layer's alone (D307)")
        shown = layer.get("shown")
        if shown is not None and (shown not in settings or settings[shown]["type"] != "bool"):
            failures.append(f"{lwhere}: shown names a switch of the space's settings (D307)")
        detail = layer.get("detail_family")
        if detail is not None and detail not in families:
            failures.append(f"{lwhere}: detail_family names a family of the space's (D307, D215)")
        for own in (detail, layer.get("family")):
            if "of" in topics.get(own, {}):
                failures.append(f"{lwhere}: family {own} is the layer's own, which its items name, and says of (D429)")
        family = layer.get("family")
        if family is not None and (kind != "lines" or family not in families or family == detail):
            failures.append(f"{lwhere}: a family of parts is a lines layer's, a family of the space's other than "
                            "its detail's (D308)")
        if fixtures is None or not isinstance(fixtures.get(tid), dict):
            continue
        body = fixtures[tid]
        bodies = [(tid, body)]
        parts = body.get("parts")
        if parts is not None:
            if family is None or not isinstance(parts, list) or len(parts) > 64 or \
                    any(not isinstance(k, str) or not MAP_ID.fullmatch(k) for k in parts) or \
                    len(set(parts)) != len(parts):
                failures.append(f"{space}: fixture {tid}: parts are a lines layer's with a family, at most 64 "
                                "distinct keys of 1 to 32 of a-z, 0-9, '.', '_' and '-' (D308)")
                parts = []
            for key in parts:
                member = fixtures.get(f"{family}/{key}")
                if not isinstance(member, dict) or set(member) - {"items"}:
                    failures.append(f"{space}: fixture {family}/{key}: a part of layer {lid} is {{items}} (D308)")
                else:
                    bodies.insert(len(bodies) - 1, (f"{family}/{key}", member))
        seen_items, count = set(), 0
        for name, part in bodies:
            if set(part) - ({"items", "parts"} if name == tid else {"items"}):
                failures.append(f"{space}: fixture {name}: a layer's body is {{items}}, and {{parts}} for lines "
                                "(D307)")
            if len(json.dumps(part, ensure_ascii=False).encode("utf-8")) > 262144:
                failures.append(f"{space}: fixture {name}: a layer's body is at most 256 KiB (§6.8)")
            items = part.get("items", [])
            if not isinstance(items, list):
                failures.append(f"{space}: fixture {name}: items is a list (D307)")
                continue
            count += len(items)
            for i, item in enumerate(items):
                for problem in map_item_problems(kind, item, grid, detail is not None):
                    failures.append(f"{space}: fixture {name}: item {i}: {problem}")
                if isinstance(item, dict) and isinstance(item.get("id"), str):
                    if item["id"] in seen_items:
                        failures.append(f"{space}: fixture {name}: item {item['id']} twice in layer {lid} (D307)")
                    seen_items.add(item["id"])
        if count > 4096:
            failures.append(f"{space}: layer {lid} has {count} items, more than 4096 (D307, D308)")
    now = m.get("now_topic")
    if now is not None:
        if not own_state(now, topics, families):
            failures.append(f"{where}: its now_topic {now} is a state topic of the space's own, neither a family nor "
                            "private (D309)")
        body = fixtures.get(now) if fixtures is not None else None
        if isinstance(body, dict) and (set(body) != {"now"} or not is_number(body["now"]) or body["now"] < 0):
            failures.append(f"{space}: fixture {now}: the time now is {{now}}, play seconds from 0 (D309)")
    seen = m.get("seen_command")
    if seen is not None and seen not in commands:
        failures.append(f"{where}: its seen_command {seen} is a command of the space's (D310)")
    glow = m.get("glow")
    if glow is not None:
        setting = settings.get(glow)
        values = sorted(c["value"] for c in setting.get("choices", [])) if setting is not None else []
        if setting is None or setting["type"] != "choice" or values != ["full", "off", "soft"]:
            failures.append(f"{where}: its glow {glow} names a choice of the space's settings whose choices are full, "
                            "soft and off (D314)")


def is_number(value):
    return isinstance(value, (int, float)) and not isinstance(value, bool) and value == value and \
        value not in (float("inf"), float("-inf"))


MAP_SIZES = ("small", "normal", "large")


def map_point_problem(p, grid, timed):
    """A point in level 0's pixels, inside its grid; [x, y], or [x, y, t] where `timed` (a line's)."""
    if not isinstance(p, list) or len(p) not in ((2, 3) if timed else (2,)) or not all(is_number(v) for v in p):
        return "a point is [x, y]" + (" or [x, y, t]" if timed else "") + " in numbers (D307)"
    if not (0 <= p[0] <= grid[0] and 0 <= p[1] <= grid[1]):
        return f"point {p[:2]} is outside level 0's grid, {grid[0]} by {grid[1]} pixels (D307)"
    if len(p) == 3 and p[2] < 0:
        return "a point's t is play seconds from 0 (D309)"
    return None


def segments_cross(a, b, c, d):
    """Whether segments ab and cd cross or touch (an area's edges, not neighbours)."""
    def orient(p, q, r):
        v = (q[0] - p[0]) * (r[1] - p[1]) - (q[1] - p[1]) * (r[0] - p[0])
        return (v > 0) - (v < 0)

    def on(p, q, r):
        return min(p[0], q[0]) <= r[0] <= max(p[0], q[0]) and min(p[1], q[1]) <= r[1] <= max(p[1], q[1])
    o1, o2, o3, o4 = orient(a, b, c), orient(a, b, d), orient(c, d, a), orient(c, d, b)
    if o1 != o2 and o3 != o4:
        return True
    return (o1 == 0 and on(a, b, c)) or (o2 == 0 and on(a, b, d)) or (o3 == 0 and on(c, d, a)) or \
        (o4 == 0 and on(c, d, b))


def simple_polygon(points):
    """One simple polygon: no two edges cross or touch but neighbours at their shared corner."""
    n = len(points)
    for i in range(n):
        a, b = points[i], points[(i + 1) % n]
        if a[:2] == b[:2]:
            return False
        for j in range(i + 1, n):
            if j == i or (j + 1) % n == i or j == (i + 1) % n:
                continue
            if segments_cross(a, b, points[j], points[(j + 1) % n]):
                return False
    return True


def map_item_problems(kind, item, grid, has_detail):
    """An item of a layer (D307): what the views would leave out, each the lint's refusal. web/src/map/layers.ts and
    grace-view's map_layers.cpp keep the same rules (fixtures/map-layer-cases.json)."""
    if not isinstance(item, dict):
        return ["an item is an object (D307)"]
    out = []
    allowed = {"id", "tip", "detail", "t", "new"} | {
        "marks": {"at", "label", "size"}, "lines": {"points", "fade"}, "areas": {"points"},
        "labels": {"at", "text", "size"}}[kind]
    one = {"marks": "a mark", "lines": "a line", "areas": "an area", "labels": "a label"}[kind]
    if set(item) - allowed:
        out.append(f"{one} has no {sorted(set(item) - allowed)[0]} (D307)")
    iid = item.get("id")
    if not isinstance(iid, str) or not 1 <= len(iid.encode("utf-8")) <= 64:
        out.append("its id is 1 to 64 bytes (D307)")
    tip = item.get("tip")
    if tip is not None and (not isinstance(tip, str) or not 1 <= len(tip.encode("utf-8")) <= 160 or
                            any(c in tip for c in "\n\r\t")):
        out.append("its tip is one line, 1 to 160 bytes (D307)")
    if "detail" in item:
        if not has_detail:
            out.append("a detail needs the layer's detail_family (D307)")
        elif not isinstance(item["detail"], str) or not MAP_ID.fullmatch(item["detail"]):
            out.append("its detail is a member's key, 1 to 32 of a-z, 0-9, '.', '_' and '-' (D307)")
    if "t" in item and (not is_number(item["t"]) or item["t"] < 0):
        out.append("its t is play seconds from 0 (D309)")
    if "new" in item and not isinstance(item["new"], bool):
        out.append("new is true or false (D310)")
    if "size" in item and item["size"] not in MAP_SIZES:
        out.append("its size is small, normal or large (D307)")
    if "fade" in item and not isinstance(item["fade"], bool):
        out.append("fade is true or false (D307)")
    if kind in ("marks", "labels"):
        problem = map_point_problem(item.get("at"), grid, False)
        if problem:
            out.append(f"its at: {problem}")
    if kind == "marks" and "label" in item and (not isinstance(item["label"], str) or
                                                 not 1 <= len(item["label"].encode("utf-8")) <= 64):
        out.append("its label is 1 to 64 bytes (D307)")
    if kind == "labels":
        text = item.get("text")
        if not isinstance(text, str) or not 1 <= len(text.encode("utf-8")) <= 64 or \
                any(c in text for c in "\n\r\t"):
            out.append("its text is one line, 1 to 64 bytes (D307)")
    if kind in ("lines", "areas"):
        points = item.get("points")
        low = 2 if kind == "lines" else 3
        if not isinstance(points, list) or not low <= len(points) <= 256:
            out.append(f"{one} has {low} to 256 points (D307)")
        else:
            problems = [map_point_problem(p, grid, kind == "lines") for p in points]
            problems = [p for p in problems if p]
            if problems:
                out.append(problems[0])
            elif kind == "areas" and not simple_polygon(points):
                out.append("an area is one simple polygon, never crossing itself (D307)")
    return out


def topics_named(node):
    """Every topic a part of page data names: a "topic" or "changes" id, a "choices_from" id or its topic."""
    out = set()
    if isinstance(node, dict):
        for key, value in node.items():
            if key in ("topic", "changes", "unscoped") and isinstance(value, str):
                out.add(value)
            elif key == "choices_from" and isinstance(value, str):
                out.add(value)
            out |= topics_named(value)
    elif isinstance(node, list):
        for item in node:
            out |= topics_named(item)
    return out


def keys_named(node):
    """Every setting a part of page data shows: the keys of its settings and shortcut blocks."""
    out = set()
    if isinstance(node, dict):
        for key, value in node.items():
            if key == "keys" and isinstance(value, list):
                out |= {k for k in value if isinstance(k, str)}
            out |= keys_named(value)
    elif isinstance(node, list):
        for item in node:
            out |= keys_named(item)
    return out


# protocol.toml's limits.confirm_after_max_ms (test_build checks that they agree).
CONFIRM_AFTER_MAX_MS = 3000


def lint_opens(where, action, pid, pages, failures):
    # An action that opens a page once its command is answered ok (D278): another page of the space's; a switch opens
    # nothing.
    opens = action.get("opens")
    if opens is None:
        return
    if opens not in pages or opens == pid:
        failures.append(f"{where}: opens {opens}, which is not another page of the space's (D278)")
    if "state" in action:
        failures.append(f"{where}: a switch opens no page (D278)")


def choice_topics(node):
    """The topics the space's actions take a choice from (D502), wherever they are: a page's, a section's or a row's."""
    out = set()
    if isinstance(node, dict):
        for key, value in node.items():
            if key in ("actions", "row_actions") and isinstance(value, list):
                out |= {a["choices_from"] for a in value if isinstance(a, dict) and isinstance(a.get("choices_from"), str)}
            out |= choice_topics(value)
    elif isinstance(node, list):
        for item in node:
            out |= choice_topics(item)
    return out


def lint_choice(where, action, topics, families, master, failures, row=False):
    """An action that asks for one of a topic's choices first, in a window over the page (1.41, D502): the topic a state
    topic of the space's own, whose choices have the picker's form; its OK is its second press, so that it asks nothing
    else. `chosen` names the one in use: a row's column, or a member of a state topic, a family's being the chosen row's.
    And a page's action may name the chosen row with `key` (D503)."""
    source = action.get("choices_from")
    if source is not None:
        if source not in topics or topics[source]["shape"] != "state" or source in ("settings", SPACE_STATE) or \
                source in families or topics[source].get("private"):
            failures.append(f"{where}: its choices_from is a state topic of the space's own, neither a family nor "
                            "private (D502)")
        if action["tone"] == "destructive" or any(k in action for k in ("confirm", "capture", "state", "opens")):
            failures.append(f"{where}: with choices_from it asks nothing else: not destructive, and no confirm, capture, "
                            "state or opens (D502)")
    words = action.get("words")
    if words is not None:
        # The player changes one of the row's texts first (1.44, D511), in a window with one field whose OK is its second
        # press.
        if action["tone"] == "destructive" or action.get("key") == "value" or \
                any(k in action for k in ("confirm", "capture", "choices_from")):
            failures.append(f"{where}: with words it asks nothing else: not destructive, and no confirm, capture or "
                            "choices_from, and its key is not value (D511)")
        if not 1 <= words["max"] <= 1000:
            failures.append(f"{where}: its words take 1 to 1000 bytes (D511)")
        if not words["label"]:
            failures.append(f"{where}: its words' field has a label (D511)")
    chosen = action.get("chosen")
    if chosen is not None:
        if source is None:
            failures.append(f"{where}: chosen says which of its choices_from is in use (D502)")
        if not row and (chosen["topic"] not in topics or topics[chosen["topic"]]["shape"] != "state" or
                        chosen["topic"] in ("settings", SPACE_STATE) or
                        (chosen["topic"] in families and master is None)):
            failures.append(f"{where}: its chosen names a member of a state topic of the space's own, a family's on a "
                            "page with a master list (D502)")
    key = action.get("key")
    if key in ("value", "confirm") and (source is not None or not row):
        failures.append(f"{where}: its key is neither value nor confirm, which GraceUI sends itself (D502)")
    if not row and key is not None and (master is None or "state" in action):
        failures.append(f"{where}: its key names the chosen row, on a page with a master list, and never a switch's (D503)")


def lint_finds(space, finds, space_pages, topics, families, fixtures, failures):
    """What the search over every page finds of the space's own (1.43, D508): its topic is a state topic of the space's own,
    neither a family, private nor on this PC alone (every view may watch it, and GraceUI searches it), that no page draws;
    its rows as the fixtures give them are things, each once, on a page of the space's and, where they name a row, on one
    with a list to choose it in."""
    tid = finds["topic"]
    if tid not in topics or topics[tid]["shape"] != "state" or tid in families or tid in ("settings", SPACE_STATE) or \
            topics[tid].get("private") or topics[tid].get("pc_only"):
        failures.append(f"{space}: what its search finds is on a state topic of its own, not a family, nor private, nor on "
                        "this PC alone (D508)")
    if any(tid in topics_named(p) for p in space_pages["pages"]):
        failures.append(f"{space}: {tid} is what its search finds, and no page draws it (D508)")
    if not 1 <= len(finds["hint"]) <= 48:
        failures.append(f"{space}: the empty search's words are 1 to 48 characters (D508)")
    if fixtures is None or tid not in fixtures:
        return
    body = fixtures[tid]
    rows = body.get("rows") if isinstance(body, dict) else None
    if not isinstance(rows, list) or len(rows) > 1000 or any(not isinstance(r, dict) for r in rows):
        failures.append(f"{space}: fixture {tid}: what the search finds is a list of at most 1000 rows (D508)")
        return
    pages = {p["id"]: p for p in space_pages["pages"]}
    ids = [r.get("id") for r in rows]
    if len(set(ids)) != len(ids):
        failures.append(f"{space}: fixture {tid}: each thing has an id of its own (D508)")
    for r in rows:
        where = f"{space}: fixture {tid}: {r.get('id')}"
        words = [r.get(k, "") for k in ("id", "label", "note", "page", "row")]
        if any(not isinstance(w, str) for w in words) or not r.get("id") or not r.get("label") or \
                len(r["label"].encode("utf-8")) > 200 or len(r.get("note", "").encode("utf-8")) > 200:
            failures.append(f"{where}: a thing has an id and a label, and perhaps a note, in words of at most 200 bytes (D508)")
        elif r.get("page") not in pages or (r.get("row") and "master" not in pages[r["page"]]):
            failures.append(f"{where}: a thing is on a page of the space's, with a list if it names a row (D508)")
        also = r.get("also", [])
        if not isinstance(also, list) or len(also) > 16 or any(not isinstance(w, str) or not w for w in also):
            failures.append(f"{where}: a thing's other words are at most 16, none empty (D508)")
        if set(r) - {"id", "label", "note", "also", "page", "row"}:
            failures.append(f"{where}: a thing has no other member (D508)")


def lint_place(where, action, settings, pid, failures):
    """An action that moves two numbers of the space's settings on the screen (1.42, D506): each a number between a min
    and a max, homed on the action's own page, so that both can be read and typed there too, and taking effect at once, so
    that the player sees what they move. Its command is settings.set, and it does nothing else."""
    place = action.get("place")
    if place is None:
        return
    if action["command"] != "settings.set" or action["tone"] == "destructive" or \
            any(k in action for k in ("state", "confirm", "opens", "choices_from", "chosen", "key")):
        failures.append(f"{where}: with place its command is settings.set, and it is no switch, not destructive, and has "
                        "no confirm, opens, choices_from, chosen or key (D506)")
    if place["x"] == place["y"]:
        failures.append(f"{where}: its place names two settings, X and Y (D506)")
    for axis in ("x", "y"):
        s = settings.get(place[axis])
        if s is None or s["type"] not in ("integer", "number") or "min" not in s or "max" not in s or \
                not s["min"] < s["max"]:
            failures.append(f"{where}: its place's {axis} is a number of the space's settings, with a min and a max (D506)")
        elif s["home"] != pid or s["effect"] != "now":
            failures.append(f"{where}: its place's {axis}, {place[axis]}, is homed on this page and takes effect now (D506)")
    shown = place.get("shown_with")
    if shown is not None and settings.get(shown, {}).get("type") != "bool":
        failures.append(f"{where}: its place's shown_with is a switch of the space's settings (D506)")


def lint_choices_body(space, topic, body, failures):
    """The choices a window offers (D502), as the fixtures give them: each a value of at most 200 bytes, once, its label,
    and a note of 1 to 120 characters if it has one; at most 256; and the words for none, 1 to 120 characters."""
    choices = body.get("choices") if isinstance(body, dict) else None
    if not isinstance(choices, list) or len(choices) > 256:
        failures.append(f"{space}: fixture {topic}: an action's choices are a list of at most 256 (D502)")
        return
    values = [c.get("value") if isinstance(c, dict) else None for c in choices]
    if any(not isinstance(v, str) or not 1 <= len(v.encode("utf-8")) <= 200 for v in values) or \
            len(set(values)) != len(values):
        failures.append(f"{space}: fixture {topic}: each choice has a value of 1 to 200 bytes, once (D502)")
    elif any(not isinstance(c.get("label"), str) or not c["label"] or
             ("note" in c and (not isinstance(c["note"], str) or not 1 <= len(c["note"]) <= 120)) for c in choices):
        failures.append(f"{space}: fixture {topic}: each choice has a label, and a note of 1 to 120 characters if any "
                        "(D502)")


def lint_confirm_after(where, action, failures):
    """An action's confirmation that waits (D274): 1 to 3000 ms, on an action that asks first (a destructive one, or
    one with words to confirm), its second press counting only after it."""
    if "confirm_after_ms" not in action:
        return
    wait = action["confirm_after_ms"]
    if not isinstance(wait, int) or isinstance(wait, bool) or not 1 <= wait <= CONFIRM_AFTER_MAX_MS:
        failures.append(f"{where}: confirm_after_ms is 1 to {CONFIRM_AFTER_MAX_MS} (D274)")
    if action.get("tone") != "destructive" and not action.get("confirm"):
        failures.append(f"{where}: confirm_after_ms waits on a confirmation: it is destructive or has confirm words "
                        "(D274)")
    if action.get("capture"):
        failures.append(f"{where}: confirm_after_ms on a capture: its key or chord is asked for, never a second press "
                        "(D274)")


def topics_under(node, keys):
    """The topics named as {"topic": ...} under any of `keys`, anywhere in `node`."""
    out = set()
    if isinstance(node, dict):
        for k, value in node.items():
            if k in keys and isinstance(value, dict) and isinstance(value.get("topic"), str):
                out.add(value["topic"])
            out |= topics_under(value, keys)
    elif isinstance(node, list):
        for item in node:
            out |= topics_under(item, keys)
    return out


def lint_private(space, space_pages, description, failures):
    """A private topic (D274), as chat or a model's words: its text stays in the blocks that draw it. Never a section's
    status, a header switch's state, a filter's choices, a setting's choices, the scope or a quick switch, where GraceUI
    would show its text beside the page's own words, in the top bar or among the settings that search finds."""
    private = {t["id"] for t in space_pages["topics"] if t.get("private")}
    if not private:
        return
    for p in space_pages["pages"]:
        for tid in sorted(topics_under(p, ("status", "state", "choices_from")) & private):
            failures.append(f"{space}: page {p['id']} names {tid}, a private topic, as a status, a switch's state or a "
                            "filter's choices: a private topic is drawn in its blocks alone (D274)")
    if (space_pages.get("scope") or {}).get("topic") in private:
        failures.append(f"{space}: the scope names {space_pages['scope']['topic']}, a private topic (D274)")
    for tid in sorted(topics_under({"quick": space_pages.get("quick")}, ("state",)) & private):
        failures.append(f"{space}: a quick switch's state is on {tid}, a private topic (D274)")
    for s in description["settings"]:
        if s.get("choices_from") in private:
            failures.append(f"{space}: setting {s['key']} takes its choices from {s['choices_from']}, a private topic "
                            "(D274)")


def lint_pc_only(space, space_pages, description, failures):
    """This PC alone (D264): a pc_only topic is drawn on pc_only pages alone, never on a page, the scope or a quick
    switch a paired device sees; a setting homed on a pc_only page is sensitive, so that no device changes it."""
    pc_topics = {t["id"] for t in space_pages["topics"] if t.get("pc_only")}
    pc_pages = {p["id"] for p in space_pages["pages"] if p.get("pc_only")}
    for p in space_pages["pages"]:
        if p["id"] in pc_pages:
            continue
        for tid in sorted(topics_named(p) & pc_topics):
            failures.append(f"{space}: page {p['id']} draws {tid}, a topic on this PC alone: on pc_only pages alone "
                            "(D264)")
    for tid in sorted(topics_named({"scope": space_pages.get("scope"), "quick": space_pages.get("quick")}) & pc_topics):
        failures.append(f"{space}: the top bar names {tid}, a topic on this PC alone, which a paired device sees (D264)")
    pc_keys = {s["key"] for s in description["settings"] if s.get("home") in pc_pages}
    for p in space_pages["pages"]:
        if p["id"] not in pc_pages:
            for key in sorted(keys_named(p) & pc_keys):
                failures.append(f"{space}: page {p['id']} shows setting {key}, which lives on a pc_only page a paired "
                                "device never sees (D264)")
    for q in space_pages.get("quick", []):
        if q.get("key") in pc_keys or q.get("home") in pc_pages:
            failures.append(f"{space}: quick switch {q.get('key') or q.get('id')} is a pc_only page's, which a paired "
                            "device's top bar would show (D264)")
    for s in description["settings"]:
        if s.get("choices_from") in pc_topics and s.get("home") not in pc_pages:
            failures.append(f"{space}: setting {s['key']} takes its choices from {s['choices_from']}, a topic on this PC "
                            "alone, but lives on a page a paired device sees (D264)")
        if s.get("home") in pc_pages and not s.get("sensitive") and s.get("type") != "secret":
            failures.append(f"{space}: setting {s['key']} lives on pc_only page {s['home']}: it is sensitive too, so that "
                            "no paired device changes it (D264)")


def lint_minor(schema, space_pages, description):
    """What the page data and the settings description use that arrived after the page data's minor (D331, D264).
    GraceUI refuses page data of a minor above its own, but an older GraceUI ignores a field it does not know: a space
    whose --minor names an older floor than one of its fields would lose that field there without a word."""
    minor = space_pages["minor"]
    found = protocol.newer_than(schema, space_pages, "type.space_pages", minor)
    found += [(f"settings.{where}", what, since)
              for where, what, since in protocol.newer_than(schema, description, "type.settings_description", minor)]
    # Eight a field alone does not say: a filter's own choices outside a table read a page at a time (1.18, D262), a
    # filter bar on a stream (1.16, D257), a report preview's command (1.12, D251), a graph's private detail family
    # (1.30, proposal 0021 §2.6), more than 64 topics (1.32, D379), a picker on another's row (1.37, D444), more than
    # 16 sensitive commands (1.39, D467) or 24 (1.40, D500) and a file command that is slow (1.40, D500).
    for s in description["settings"]:
        if "with" in s and "choices_from" in s:
            found.append((f"settings[{s['key']}].with", "a picker on another's row", 37))
    if len(space_pages["topics"]) > 64:
        found.append(("topics", f"{len(space_pages['topics'])} topics, more than 64,", 32))
    if len(space_pages.get("sensitive_commands", [])) > 16:
        many = len(space_pages["sensitive_commands"])
        found.append(("sensitive_commands", f"{many} sensitive commands, more than {24 if many > 24 else 16},",
                      40 if many > 24 else 39))
    for name in space_pages.get("file_commands", []):
        if name in space_pages.get("slow_commands", []):
            found.append(("slow_commands", f"{name}, a file command that is slow,", 40))
    streams = {t["id"] for t in space_pages["topics"] if t["shape"] == "stream"}
    private = {t["id"] for t in space_pages["topics"] if t.get("private")}
    for g in space_pages.get("graphs", []):
        if g.get("detail_family") in private:
            found.append((f"graphs[{g['id']}].detail_family", "a graph's private detail family", 30))
    for page in space_pages["pages"]:
        sections = page.get("sections", []) + [s for t in page.get("tabs", []) for s in t["sections"]]
        bars = [(f"pages[{page['id']}].master", page["master"])] if "master" in page else []
        for section in sections:
            for i, block in enumerate(section["blocks"] + section.get("advanced", [])):
                where = f"pages[{page['id']}].sections[{section['id']}].blocks[{i + 1}]"
                bars.append((where, block))
                if "filter_bar" in block and block.get("topic") in streams:
                    found.append((f"{where}.filter_bar", "filter_bar on a stream", 16))
                if block.get("component") == "report_preview" and "command" in block:
                    found.append((f"{where}.command", "a report preview's command", 12))
        for where, holder in bars:
            if "page" not in holder and any("choices" in f for f in holder.get("filter_bar", {}).get("filters", [])):
                found.append((f"{where}.filter_bar.filters", "a filter's own choices on a bar not read a page at a "
                                                              "time", 18))
    failures, said = [], set()
    for where, what, since in sorted(found, key=lambda f: -f[2]):
        if since > minor and what not in said:
            said.add(what)
            failures.append(f"{space_pages['space']}: {where}: {what} arrived in protocol 1.{since}, after this page "
                            f"data's minor {minor}; build with --minor {since} or more, or leave it out, so that an older "
                            "GraceUI refuses the pages rather than lose it (D331, D264)")
    return failures


def check(schema, space_pages, description, fixtures, known_spaces):
    failures = [f"{space_pages['space']}: pages: {e}" for e in protocol.validate(schema, space_pages, "type.space_pages")]
    failures += [f"{space_pages['space']}: settings: {e}"
                 for e in protocol.validate(schema, description, "type.settings_description")]
    if failures:
        return failures  # the lint reads the documents' shape: fix it first
    return lint(space_pages, description, fixtures, known_spaces) + lint_minor(schema, space_pages, description)


# ---- Outputs.

def pretty(value):
    return json.dumps(value, ensure_ascii=False, indent=2) + "\n"


def compact(value):
    return json.dumps(value, ensure_ascii=False, separators=(",", ":"))


def build_builtin(spaces):
    out = ["// SPDX-License-Identifier: MIT",
           "// Generated by tools/pages/build.py from src/grace-pages/spaces/*/space.toml: do not edit (GraceUI D160). The",
           "// built-in spaces' page data and settings descriptions, as the protocol's JSON, checked by the page lint.",
           '#include "grace/pages/builtin.h"', "", "#include <array>", "", "namespace grace::pages {", "namespace {", ""]
    for space_pages, description in spaces:
        name = space_pages["space"].replace("-", "_")
        for what, value in (("pages", space_pages), ("settings", description)):
            text = compact(value)
            if ")grace\"" in text:
                raise PagesError("a space's text holds the raw string's delimiter")
            out.append(f'constexpr std::string_view k{name.capitalize()}{what.capitalize()} = R"grace({text})grace";')
    out += ["", f"constexpr std::array<BuiltinSpace, {len(spaces)}> kSpaces = {{{{"]
    for space_pages, _ in spaces:
        name = space_pages["space"].replace("-", "_")
        out.append(f'    {{"{space_pages["space"]}", k{name.capitalize()}Pages, k{name.capitalize()}Settings}},')
    out += ["}};", "", "}  // namespace", "",
            "std::span<const BuiltinSpace> builtin_spaces() noexcept { return kSpaces; }", "",
            "}  // namespace grace::pages", ""]
    return "\n".join(out)


def c_name(space_id):
    name = re.sub(r"[^A-Z0-9]", "_", space_id.upper())
    return "SPACE_" + name if name[:1].isdigit() else name  # an identifier never starts with a digit


def build_header(space_pages, description, source_name):
    """A C header with the space's two documents as char arrays of ASCII JSON (no string literal's length limit)."""
    name = c_name(space_pages["space"])
    guard = f"{name}_SPACE_DATA_H"
    out = ["/* SPDX-License-Identifier: MIT */",
           f"/* Generated by GraceUI's tools/pages/build.py --build from {source_name}: do not edit (GraceUI D283). The",
           " * space's page data and settings description, as the protocol's JSON, checked by GraceUI's page lint: what",
           " * the mod hands register_pages. */",
           f"#ifndef {guard}", f"#define {guard}", ""]
    for what, value in (("PAGES", space_pages), ("SETTINGS", description)):
        data = json.dumps(value, ensure_ascii=True, separators=(",", ":")).encode("ascii")
        out.append(f"#define {name}_{what}_LENGTH {len(data)}u")
        out.append(f"static const char {name}_{what}[{len(data)}] = {{")
        for at in range(0, len(data), 16):
            out.append("    " + ", ".join(f"0x{b:02x}" for b in data[at:at + 16]) + ",")
        out += ["};", ""]
    out += [f"#endif /* {guard} */", ""]
    return "\n".join(out)


def build_one(args, schema, builtin):
    """--build: one mod's space, linted, then written as a space folder's two documents and, if asked, a header."""
    source = pathlib.Path(args.build)
    space_pages, description = documents(source, schema)
    newest = schema["protocol"]["minor"]
    if args.minor is not None:
        if not 0 <= args.minor <= newest:
            raise PagesError(f"--minor {args.minor}: this GraceUI's protocol is 1.{newest}, so 0 to {newest}")
        space_pages["minor"] = args.minor
    if space_pages["space"] in {sp["space"] for sp, _ in builtin}:
        raise PagesError(f"{source}: the space {space_pages['space']} is one of GraceUI's own")
    known = {sp["space"]: {p["id"] for p in sp["pages"]} for sp, _ in builtin}
    known[space_pages["space"]] = {p["id"] for p in space_pages["pages"]}
    beside = source.parent / "topics.json"
    fixtures = json.loads(beside.read_text(encoding="utf-8")) if beside.is_file() else None
    failures = check(schema, space_pages, description, fixtures, known)
    if failures:
        return failures, {}
    out = pathlib.Path(args.out)
    outputs = {out / "pages.json": pretty(space_pages), out / "settings.json": pretty(description)}
    if args.header:
        outputs[pathlib.Path(args.header)] = build_header(space_pages, description, source.name)
    return [], outputs


def load_all(schema):
    spaces = []
    for path in sorted(SPACES.glob("*/space.toml")):
        spaces.append(documents(path, schema))
    order = {"graceui": 0}
    spaces.sort(key=lambda d: (order.get(d[0]["space"], 1), d[0]["space"]))
    return spaces


def fixtures_of(space):
    path = FIXTURES / space / "topics.json"
    return json.loads(path.read_text(encoding="utf-8")) if path.is_file() else None


def run(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true", help="fail if an output is not what the spaces build")
    parser.add_argument("--lint", nargs="+", metavar="FILE", help="check other spaces' space.toml files only")
    parser.add_argument("--build", metavar="FILE", help="check a mod's space.toml, then compile it (D283)")
    parser.add_argument("--out", metavar="DIR", help="with --build: the folder for pages.json and settings.json")
    parser.add_argument("--minor", type=int, help="with --build: the protocol minor of the mod's floor GraceUI")
    parser.add_argument("--header", metavar="FILE", help="with --build: a C header holding both documents too")
    args = parser.parse_args(argv)
    if args.build is not None and (args.lint or not args.out or not args.build):
        parser.error("--build takes a file and --out, and not --lint")
    if args.build is None and (args.out is not None or args.minor is not None or args.header is not None):
        parser.error("--out, --minor and --header go with --build")
    if args.build is not None:
        return run_build(args)
    try:
        schema = protocol.load()
        builtin = load_all(schema)
        known = {sp["space"]: {p["id"] for p in sp["pages"]} for sp, _ in builtin}
        targets = [documents(pathlib.Path(f), schema) for f in args.lint] if args.lint else builtin
        for sp, _ in targets:
            known.setdefault(sp["space"], {p["id"] for p in sp["pages"]})
        failures = []
        for space_pages, description in targets:
            failures += check(schema, space_pages, description,
                              None if args.lint else fixtures_of(space_pages["space"]), known)
    except (PagesError, protocol.SchemaError, tomllib.TOMLDecodeError, KeyError, TypeError) as error:
        print(f"pages: {error}", file=sys.stderr)
        return 1
    if failures:
        for failure in failures:
            print(f"pages: {failure}", file=sys.stderr)
        return 1
    if args.lint:
        print(f"pages: {len(targets)} space(s) pass the page lint")
        return 0
    outputs = {BUILTIN: build_builtin(builtin)}
    for space_pages, description in builtin:
        outputs[FIXTURES / space_pages["space"] / "pages.json"] = pretty(space_pages)
        outputs[FIXTURES / space_pages["space"] / "settings.json"] = pretty(description)
    if args.check:
        stale = [p for p, text in outputs.items() if not p.is_file() or p.read_text(encoding="utf-8") != text]
        for path in stale:
            print(f"pages: {path.relative_to(ROOT).as_posix()} is not what the spaces build: run "
                  "python3 -I tools/pages/build.py", file=sys.stderr)
        if not stale:
            print(f"pages: ok ({len(builtin)} spaces)")
        return 1 if stale else 0
    for path, text in outputs.items():
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
    print("pages: wrote " + ", ".join(p.relative_to(ROOT).as_posix() for p in outputs))
    return 0


def run_build(args):
    try:
        schema = protocol.load()
        failures, outputs = build_one(args, schema, load_all(schema))
    except (PagesError, protocol.SchemaError, tomllib.TOMLDecodeError, KeyError, TypeError, OSError,
            json.JSONDecodeError, UnicodeDecodeError) as error:
        print(f"pages: {error}", file=sys.stderr)
        return 1
    if failures:
        for failure in failures:
            print(f"pages: {failure}", file=sys.stderr)
        return 1
    if args.check:
        stale = [p for p, text in outputs.items() if not p.is_file() or p.read_text(encoding="utf-8") != text]
        for path in stale:
            print(f"pages: {path.as_posix()} is not what {args.build} builds", file=sys.stderr)
        if not stale:
            print(f"pages: ok ({len(outputs)} outputs)")
        return 1 if stale else 0
    for path, text in outputs.items():
        path.parent.mkdir(parents=True, exist_ok=True)
        if not path.is_file() or path.read_text(encoding="utf-8") != text:  # an unchanged output keeps its time
            path.write_text(text, encoding="utf-8")
    print("pages: wrote " + ", ".join(p.as_posix() for p in outputs))
    return 0


if __name__ == "__main__":
    sys.exit(run(sys.argv[1:]))
