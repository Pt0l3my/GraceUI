# SPDX-License-Identifier: MIT
"""Tests of tools/pages/build.py (D160): the built-in spaces pass and their outputs are current, and each rule of the
page lint fails on a space seeded to break it.

    python3 -I -m unittest discover -s tools/pages
"""
import contextlib
import copy
import io
import json
import pathlib
import re
import shutil
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import build  # noqa: E402

SCHEMA = build.protocol.load()
SPACES = {sp["space"]: (sp, desc) for sp, desc in build.load_all(SCHEMA)}
KNOWN = {name: {p["id"] for p in sp["pages"]} for name, (sp, _) in SPACES.items()}


def demo():
    space_pages, description = copy.deepcopy(SPACES["demo"])
    return space_pages, description, copy.deepcopy(build.fixtures_of("demo"))


def recalled(sp):
    """The Edit of the folk's What they remember table, whose words are changed in a window (D511)."""
    tab = next(t for t in page(sp, "demo.folk")["tabs"] if t["id"] == "recalled")
    return tab["sections"][0]["blocks"][0]["row_actions"][0]


def page(space_pages, pid):
    return next(p for p in space_pages["pages"] if p["id"] == pid)


def without_previews(description):
    """The demo's settings without the pictures of their size (D543), for a check of an older minor."""
    for one in description["settings"]:
        one.pop("preview", None)


def setting(description, key):
    return next(s for s in description["settings"] if s["key"] == key)


def failures(space_pages, description, fixtures=None):
    return build.check(SCHEMA, space_pages, description, fixtures, KNOWN)


class Builtin(unittest.TestCase):
    def test_every_builtin_space_passes(self):
        for name, (space_pages, description) in SPACES.items():
            self.assertEqual(failures(space_pages, description, build.fixtures_of(name)), [], name)

    def test_outputs_are_current(self):
        self.assertEqual(build.BUILTIN.read_text(encoding="utf-8"), build.build_builtin(build.load_all(SCHEMA)))
        for name, (space_pages, description) in SPACES.items():
            self.assertEqual((build.FIXTURES / name / "pages.json").read_text(encoding="utf-8"),
                             build.pretty(space_pages))
            self.assertEqual((build.FIXTURES / name / "settings.json").read_text(encoding="utf-8"),
                             build.pretty(description))

    def test_a_cross_space_link(self):
        sp, desc, fx = demo()
        page(sp, "demo.overview")["related"].append("graceui/graceui.menu")
        self.assertEqual(failures(sp, desc, fx), [])
        page(sp, "demo.overview")["related"].append("graceui/graceui.nowhere")
        self.assertTrue(any("names no page of a built-in space" in f for f in failures(sp, desc, fx)))

    def test_the_hash_follows_the_description(self):
        _, desc = SPACES["demo"]
        changed = copy.deepcopy(desc["settings"])
        changed[0]["label"] = "Lit"
        self.assertNotEqual(build.hashlib.sha256(build.json.dumps(changed, ensure_ascii=False, separators=(",", ":"),
                                                                    sort_keys=True).encode()).hexdigest()[:16],
                            desc["schema"]["hash"])


class Seeded(unittest.TestCase):
    """Each rule of the lint fails on a demo space seeded to break it."""

    def expect(self, words, sp, desc, fx=None):
        found = failures(sp, desc, fx)
        self.assertTrue(any(words in f for f in found), f"{words!r} not in {found}")

    def test_schema_shape_first(self):
        sp, desc, fx = demo()
        page(sp, "demo.log")["name"] = "L" * 65
        self.expect("pages: pages[2].name: longer than 64 bytes", sp, desc, fx)

    def test_setting_homed_elsewhere(self):
        sp, desc, fx = demo()
        setting(desc, "lantern.wicks")["home"] = "demo.overview"
        self.expect("lantern.wicks is homed on demo.overview, not here", sp, desc, fx)

    def test_setting_on_no_block_and_twice(self):
        sp, desc, fx = demo()
        flame = page(sp, "demo.behaviour")["tabs"][0]["sections"][0]["blocks"][0]
        flame["keys"].remove("lantern.mode")
        self.expect("lantern.mode appears on 0 settings blocks", sp, desc, fx)
        flame["keys"] += ["lantern.mode", "lantern.mode"]
        self.expect("lantern.mode appears on 2 settings blocks", sp, desc, fx)

    def test_shortcut_to_its_own_home(self):
        sp, desc, fx = demo()
        page(sp, "demo.behaviour")["tabs"][0]["sections"][0]["blocks"].append({"kind": "shortcuts",
                                                                               "keys": ["lantern.enabled"]})
        self.expect("a shortcut to lantern.enabled, which is homed here", sp, desc, fx)

    def test_the_rail(self):
        sp, desc, fx = demo()
        sp["categories"][0]["pages"].append("demo.nowhere")
        self.expect("lists demo.nowhere, which is not a page", sp, desc, fx)
        sp, desc, fx = demo()
        sp["categories"][1]["pages"].append("demo.overview")
        self.expect("page demo.overview in two categories", sp, desc, fx)

    def test_the_foot_comes_last(self):
        sp, desc, fx = demo()
        self.assertTrue(sp["categories"][-1].get("foot"))  # the demo's Records, at the rail's foot (D248)
        sp["categories"].reverse()
        self.expect("category lanterns follows records, at the rail's foot", sp, desc, fx)

    def test_filter_bars(self):
        # The demo's Keepers table and Lamps master list carry one each (G43, D250).
        sp, desc, fx = demo()
        keepers = page(sp, "demo.keepers")["sections"][0]["blocks"][0]
        self.assertIn("filter_bar", keepers)
        self.assertIn("filter_bar", page(sp, "demo.lamps")["master"])
        keepers["filter_bar"] = {}
        self.expect("its filter bar has a filter, a sort option or a search", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.keepers")["sections"][0]["blocks"][0]["filter_bar"]["filters"].append(
            {"column": "post", "label": "Again"})
        self.expect("filter on column post twice", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.keepers")["sections"][0]["blocks"][0]["filter_bar"]["search"] = {"columns": [], "label": "X"}
        self.expect("its search names one to four columns", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.lamps")["master"]["filter_bar"]["sort"].append({"key": "a.b", "label": "Bad"})
        self.expect("its master list: a sort option names its key", sp, desc, fx)

    def test_master_groups(self):
        # The demo's handbook is under headings (1.34, D409): a member of its rows, and of a list that comes whole.
        sp, desc, fx = demo()
        self.assertEqual(page(sp, "demo.handbook")["master"]["group"], "part")
        for group in ("id", "a.part"):
            page(sp, "demo.handbook")["master"]["group"] = group
            self.expect("its master list's group is a member of its rows", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.lightings")["master"]["group"] = "lamp"
        self.expect("only of a list that comes whole", sp, desc, fx)

    def test_a_setting_on_its_switchs_row(self):
        # The demo's bells have their gaps on their rows (1.35, D425).
        sp, desc, fx = demo()
        gap = setting(desc, "lantern.hour_gap_s")
        self.assertEqual(gap["with"], {"key": "lantern.hour_bell", "label": "Every"})
        for held in ({"key": "lantern.enabled", "label": "Every"},  # another page's
                     {"key": "lantern.fog_gap_s", "label": "Every"}, {"key": "lantern.nobody", "label": "Every"}):
            gap["with"] = held
            self.expect("its with names a switch of the space's, homed on the same page", sp, desc, fx)
        gap["with"] = {"key": "lantern.hour_bell", "label": ""}
        self.expect("its words on that row are 1 to 24 characters", sp, desc, fx)
        sp, desc, fx = demo()
        setting(desc, "lantern.fog_gap_s")["with"]["key"] = "lantern.hour_bell"
        self.expect("another setting stands on the row of lantern.hour_bell already", sp, desc, fx)
        sp, desc, fx = demo()
        setting(desc, "lantern.wakes_watch")["with"] = {"key": "lantern.fog_bell", "label": "Too"}
        self.expect("only a number stands on a switch's row", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.watch")["sections"][0]["blocks"][0]["keys"].reverse()
        self.expect("lantern.hour_gap_s comes right after lantern.hour_bell", sp, desc, fx)

    def test_a_picker_on_a_pickers_row(self):
        # The demo's oil has its grade beside it (1.37, D444).
        sp, desc, fx = demo()
        grade = setting(desc, "lantern.oil_grade")
        self.assertEqual(grade["with"], {"key": "lantern.oil_kind", "label": "Grade"})
        words = "its with names a picker with a row of its own of the space's, homed on the same page"
        for key in ("lantern.hour_bell", "lantern.keeper", "lantern.nobody", "lantern.oil_grade"):
            grade["with"] = {"key": key, "label": "Grade"}
            self.expect(words, sp, desc, fx)
        sp, desc, fx = demo()
        setting(desc, "lantern.oil_kind")["with"] = {"key": "lantern.oil_grade", "label": "Oil"}
        self.expect(words, sp, desc, fx)  # one to a row: never a third, nor each on the other's
        sp, desc, fx = demo()
        setting(desc, "lantern.keeper")["with"] = {"key": "lantern.oil_kind", "label": "Keeper"}
        self.expect("only a picker, a text with choices_from, on a picker's", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.keepers")["sections"][2]["blocks"][0]["keys"].reverse()
        self.expect("lantern.oil_grade comes right after lantern.oil_kind", sp, desc, fx)

    def test_what_a_family_follows(self):  # D429
        def with_of(tid, of):
            sp, desc, fx = demo()
            next(t for t in sp["topics"] if t["id"] == tid)["of"] = of
            return sp, desc, fx

        # Said outright, what each family of the demo follows already is no change.
        for tid, of in (("lantern.lamp", "row"), ("lantern.season", "scope"), ("lantern.year", "scope"),
                        ("lantern.folk", "scope"), ("lantern.lighting", "row")):
            sp, desc, fx = with_of(tid, of)
            if tid == "lantern.lamp":  # a map's and a graph's own detail family here: their items name its members
                self.expect("family lantern.lamp is the graph's own", sp, desc, fx)
                self.expect("family lantern.lamp is the layer's own", sp, desc, fx)
                continue
            self.assertEqual(failures(sp, desc, fx), [], tid)
        self.expect("says what names a family's members, and it is no family", *with_of("lantern.lamps", "row"))
        self.expect("is a table row's, which its key alone names", *with_of("lantern.signal", "row"))
        self.expect("a graph block's topic is", *with_of("lantern.year", "both"))
        self.expect("its master list is the scope's member of its family", *with_of("lantern.folk", "both"))
        self.expect("its master list's detail follows the chosen row, alone or with the scope",
                    *with_of("lantern.met", "scope"))
        self.expect("follows the chosen row (of = \"row\"), on a page with no master", *with_of("lantern.year", "row"))
        self.expect("follows the scope (of = \"both\"), on a page that is not scoped", *with_of("lantern.note", "both"))
        self.expect("follows the scope (of = \"scope\"), on a page that is not scoped", *with_of("lantern.note", "scope"))

    def test_a_member_of_both(self):  # D429
        sp, desc, fx = demo()
        fx["lantern.met/ivo"] = fx.pop("lantern.met/winter.ivo")
        self.expect("a member of lantern.met is lantern.met/<scope>.<key>", sp, desc, fx)
        sp, desc, fx = demo()
        fx["lantern.met/spring.ivo"] = {}
        self.expect("fixture lantern.met/spring.ivo: a member of lantern.met is", sp, desc, fx)
        sp, desc, fx = demo()
        fx["lantern.seasons"]["choices"].append({"id": "last.winter"})
        self.expect("scope last.winter has a dot", sp, desc, fx)

    def test_a_list_without_a_scope(self):  # D431
        for change in (lambda p: p["master"].update(unscoped="lantern.folk"),
                       lambda p: p["master"].update(unscoped="lantern.journal"),
                       lambda p: p["master"].update(unscoped="space.state"),
                       lambda p: p["master"].update(topic="lantern.folk_all"),
                       lambda p: p.pop("scoped")):
            sp, desc, fx = demo()
            change(page(sp, "demo.folk"))
            self.expect("its master list's unscoped is a plain state topic", sp, desc, fx)

    def test_a_tab_shown_with_a_topic(self):  # D432
        def with_tab(change, pid="demo.folk"):
            sp, desc, fx = demo()
            change(page(sp, pid)["tabs"][0])
            return sp, desc, fx

        self.assertEqual(failures(*with_tab(lambda t: t.update(shown_with={"topic": "lantern.status"}))), [])
        self.assertEqual(failures(*with_tab(lambda t: t.update(shown_with={"topic": "lantern.season"}))), [])
        for topic in ("lantern.nowhere", "lantern.journal", "space.state", "settings"):
            self.expect("it is shown with a state topic of the space's",
                        *with_tab(lambda t, topic=topic: t.update(shown_with={"topic": topic})))
        self.expect("follows the scope (of = \"both\"), on a page that is not scoped",
                    *with_tab(lambda t: t.update(shown_with={"topic": "lantern.met"}), "demo.lamps"))
        self.expect("whose member neither a chosen row nor the scope names",
                    *with_tab(lambda t: t.update(shown_with={"topic": "lantern.season"}), "demo.behaviour"))
        self.expect("its shown_with's field is a name",
                    *with_tab(lambda t: t.update(shown_with={"topic": "lantern.met", "field": "a field"})))
        self.expect("a flow's steps are its space's, never shown with a topic",
                    *with_tab(lambda t: t.update(shown_with={"topic": "lantern.status"}), "demo.setup"))
        self.expect("is homed on a tab that may not be shown",
                    *with_tab(lambda t: t.update(shown_with={"topic": "lantern.status"}), "demo.behaviour"))

    def test_a_section_shown_with_a_topic(self):  # D443
        def with_section(change, pid="demo.keepers", at=3):
            sp, desc, fx = demo()
            p = page(sp, pid)
            sections = p["sections"] if "sections" in p else p["tabs"][1]["sections"]
            change(sections[at])
            return sp, desc, fx

        def shown(topic, **more):
            return lambda s: s.update(shown_with={"topic": topic, **more})

        self.assertEqual(failures(*with_section(shown("lantern.status"))), [])
        self.assertEqual(failures(*with_section(shown("lantern.status", field="hushed"), "demo.setup", 0)), [])
        for topic in ("lantern.nowhere", "lantern.journal", "space.state", "settings"):
            self.expect("section roster_file: it is shown with a state topic of the space's (D443)",
                        *with_section(shown(topic)))
        self.expect("section roster_file: it is shown with family lantern.season, whose member neither a chosen row nor "
                    "the scope names on this page (D443)", *with_section(shown("lantern.season")))
        self.expect("follows the scope (of = \"both\"), on a page that is not scoped", *with_section(shown("lantern.met")))
        self.expect("section roster_file: its shown_with's field is a name",
                    *with_section(shown("lantern.status", field="a field")))
        self.expect("lantern.oil_kind is homed on a section that may not be shown; a setting is always reachable",
                    *with_section(shown("lantern.status"), at=2))

    def test_sections_in_columns(self):
        # The demo's watch has two sides (1.35, D426): column 1's sections, then column 2's.
        sp, desc, fx = demo()
        sections = page(sp, "demo.watch")["sections"]
        self.assertEqual([s.get("column") for s in sections], [None, None, 1, 1, 2, None])
        sections = sections[1:5]  # the bells stay whole over them, the sizes under them
        for columns in ([None, 1, 1, 1], [None, 2, 1, 1], [1, None, 1, 2], [2, 2, 2, 2]):
            for section, column in zip(sections, columns):
                section.pop("column", None)
                if column is not None:
                    section["column"] = column
            self.expect("sections in columns come as column 1's, then column 2's", sp, desc, fx)
        for section, column in zip(sections, (1, 2, 1, 2)):  # two runs, one after the other
            section["column"] = column
        self.assertEqual(failures(sp, desc, fx), [])
        sections[3]["column"] = 3
        self.expect("its column is 1 or 2, and not in a flow", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.setup")["tabs"][0]["sections"][0]["column"] = 1
        self.expect("its column is 1 or 2, and not in a flow", sp, desc, fx)

    def test_filter_bars_elsewhere(self):
        sp, desc, fx = demo()
        page(sp, "demo.overview")["sections"][0]["blocks"][0]["filter_bar"] = {"sort": [{"key": "a", "label": "A"}]}
        self.expect("a filter bar goes on a table, a stream or a page's master list", sp, desc, fx)
        # A stream's bar (D257): filters and a search, never a sort.
        sp, desc, fx = demo()
        feed = next(b for sec in page(sp, "demo.log")["sections"] for b in sec["blocks"]
                    if b.get("component") == "live_feed")
        feed["filter_bar"]["sort"] = [{"key": "time", "label": "Time"}]
        self.expect("a stream's filter bar has filters and a search, and no sort", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.overview")["sections"][0]["blocks"].append(
            {"kind": "component", "component": "filter_bar", "topic": "lantern.keepers"})
        self.expect("a filter bar is a table's own field", sp, desc, fx)

    def test_tabs_and_sections(self):
        sp, desc, fx = demo()
        page(sp, "demo.behaviour")["sections"] = [{"id": "x", "title": "X", "blocks": []}]
        self.expect("tabs or sections, not both or neither", sp, desc, fx)

    def test_help_steps_and_increment(self):
        sp, desc, fx = demo()
        page(sp, "demo.log")["help"]["steps"] = ["One.", "Two."]
        self.expect("its help has 2 steps", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.festival")["increment"] = "0.2"
        self.expect("an increment or a tag, one of them", sp, desc, fx)

    def test_related_links(self):
        sp, desc, fx = demo()
        page(sp, "demo.log")["related"] = ["demo.archive"]
        self.expect("Related link demo.archive is not a page", sp, desc, fx)
        page(sp, "demo.log")["related"] = ["demo.log"]
        self.expect("links to itself", sp, desc, fx)

    def test_components_and_topics(self):
        sp, desc, fx = demo()
        page(sp, "demo.log")["sections"][0]["blocks"][0]["topic"] = "lantern.status"
        self.expect("live_feed cannot draw state topic lantern.status", sp, desc, fx)
        page(sp, "demo.log")["sections"][0]["blocks"][0]["topic"] = "lantern.smoke"
        self.expect("topic lantern.smoke is not one the space declares", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.festival")["sections"][0]["blocks"][0]["topic"] = "lantern.status"
        self.expect("statement takes no topic", sp, desc, fx)

    def test_component_props(self):
        sp, desc, fx = demo()
        page(sp, "demo.overview")["sections"][0]["blocks"][0]["props"] = {"field": "Tiles!"}
        self.expect("props.field is a name", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.log")["sections"][0]["blocks"][0]["props"] = {"field": "lines"}
        self.expect("props.field is a name (a-z, 0-9, _; 1 to 32) on a state component", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.overview")["sections"][0]["blocks"][0]["props"] = {"empty": "E" * 81}
        self.expect("props.empty is 1 to 80 characters", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.overview")["sections"][0]["blocks"][0]["props"] = {"newest_first": True}
        self.expect("props.newest_first is a boolean on a log tail", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.overview")["sections"][0]["blocks"][0]["props"] = {"field": "now", "empty": "All quiet."}
        self.assertEqual([f for f in failures(sp, desc, fx) if "props." in f], [])
        sp, desc, fx = demo()
        sp["topics"].append({"id": "space.state", "shape": "stream", "ring": 10})
        self.expect("topic space.state is a state topic", sp, desc, fx)
        # Its fixture: pages of the space, words a view draws, and a setting behind a page's words, on another page
        # (D389).
        good = {"greyed": {"demo.log": "\u00e9" * 100}, "inactive": "Not now.",
                "settings": {"demo.log": "lantern.enabled"}}
        for change, words in (
                ({}, None), ({"greyed": {"demo.nowhere": "Not now."}}, "greyed names pages of the space"),
                ({"greyed": {"demo.log": "\u00e9" * 101}}, "words of 1 to 200 bytes"),
                ({"greyed": {"demo.log": ""}}, "words of 1 to 200 bytes"), ({"inactive": 4}, "words of 1 to 200 bytes"),
                ({"settings": {"demo.log": "lantern.nothing"}}, "homed on another page"),
                ({"settings": {"demo.behaviour": "lantern.enabled"}}, "homed on another page"),
                ({"settings": {"demo.nowhere": "lantern.enabled"}}, "homed on another page"),
                ({"settings": ["lantern.enabled"]}, "homed on another page")):
            sp, desc, fx = demo()
            sp["topics"].append({"id": "space.state", "shape": "state"})
            fx["space.state"] = {**good, **change}
            if words is None:
                self.assertEqual(failures(sp, desc, fx), [])
            else:
                self.expect(words, sp, desc, fx)

    def test_actions(self):
        sp, desc, fx = demo()
        page(sp, "demo.overview")["actions"][0]["command"] = "lantern.polish"
        self.expect("not a command of the space", sp, desc, fx)
        sp, desc, fx = demo()
        del page(sp, "demo.log")["actions"][0]["confirm"]
        self.expect("destructive action clear has no confirmation", sp, desc, fx)

    def test_rows_forms_and_choices(self):  # G34, D192 to D195
        def keepers(sp):
            return page(sp, "demo.keepers")["sections"]
        sp, desc, fx = demo()
        self.assertEqual(failures(sp, desc, fx), [])
        sp, desc, fx = demo()
        del keepers(sp)[0]["blocks"][0]["row_actions"][0]["confirm"]
        self.expect("destructive row action dismiss has no confirmation", sp, desc, fx)
        sp, desc, fx = demo()
        keepers(sp)[0]["blocks"][0]["row_actions"][0]["command"] = "keepers.sack"
        self.expect("row action dismiss has a label and sends a command of the space", sp, desc, fx)
        sp, desc, fx = demo()
        keepers(sp)[0]["blocks"][0]["row_secret"]["command"] = "keepers.whisper"
        self.expect("the row secret sends keepers.whisper", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.overview")["sections"][0]["blocks"][0]["row_actions"] = \
            keepers(sp)[0]["blocks"][0]["row_actions"]
        self.expect("row actions and a row secret go on a table", sp, desc, fx)
        sp, desc, fx = demo()
        keepers(sp)[1]["blocks"][0]["fields"] = []
        self.expect("a form block has a declared command, one to four fields", sp, desc, fx)
        sp, desc, fx = demo()
        keepers(sp)[1]["blocks"][0]["fields"][1]["max"] = 201
        self.expect("form field post has a label and a max of 1 to 200", sp, desc, fx)
        for example in ("", "two\nlines"):
            sp, desc, fx = demo()
            page(sp, "demo.keepers")["sections"][1]["blocks"][0]["fields"][1]["example"] = example
            self.expect("form field post's example is one line of 1 to 60 characters (D445)", sp, desc, fx)
        sp, desc, fx = demo()
        keepers(sp)[2]["blocks"][0]["submit"] = "Go"
        self.expect("command, fields and submit belong to a form block", sp, desc, fx)
        sp, desc, fx = demo()
        setting(desc, "lantern.oil_kind")["choices_from"] = "lantern.log"
        self.expect("choices_from is on a text setting, naming a state topic", sp, desc, fx)
        sp, desc, fx = demo()
        setting(desc, "lantern.keeper")["choices_from"] = "lantern.oils"
        self.assertEqual([f for f in failures(sp, desc, fx) if "choices_from" in f], [])
        for key, example in (("lantern.keeper", ""), ("lantern.keeper", "two\nlines"), ("lantern.oil_kind", "Tallow"),
                             ("lantern.wicks", "3")):
            sp, desc, fx = demo()
            setting(desc, key)["example"] = example
            self.expect("an example is on a text setting that is no picker, one line of 1 to 60 characters (D448)", sp, desc, fx)
        for key, field, value in (("lantern.keeper", "preview", "box"), ("lantern.hour_gap_s", "preview", "box"),
                                  ("board.size", "default", 0), ("board.size", "min", 0)):
            sp, desc, fx = demo()
            setting(desc, key)[field] = value
            self.expect("a preview is on a number with a row of its own, whose default and least are above 0", sp, desc, fx)
        sp, desc, fx = demo()
        setting(desc, "lantern.wicks")["choices_from"] = "lantern.oils"
        self.expect("choices_from is on a text setting", sp, desc, fx)

    def test_section_cards(self):  # G36, D202
        def keepers(sp):
            return page(sp, "demo.keepers")["sections"]
        sp, desc, fx = demo()
        keepers(sp)[2]["chip"] = "a very long chip for a card"
        self.expect("chip: longer than 24 bytes", sp, desc, fx)  # the schema's bound, before the lint
        sp, desc, fx = demo()
        keepers(sp)[2]["chip"] = ""
        self.expect("its chip is 1 to 24 characters", sp, desc, fx)
        sp, desc, fx = demo()
        keepers(sp)[2]["status"] = {"topic": "lantern.log"}
        self.expect("its status names a state topic of the space's own", sp, desc, fx)
        sp, desc, fx = demo()
        keepers(sp)[2]["status"]["field"] = "Stock!"
        self.expect("its status field is a name", sp, desc, fx)
        sp, desc, fx = demo()
        del keepers(sp)[0]["actions"][0]["confirm"]
        self.expect("destructive action dismiss_all has no confirmation", sp, desc, fx)
        sp, desc, fx = demo()
        keepers(sp)[2]["actions"][0]["command"] = "oil.steal"
        self.expect("action order has a label and sends a command of the space", sp, desc, fx)

    def test_families_and_master_lists(self):  # G38, D215
        def topic(sp, tid):
            return next(t for t in sp["topics"] if t["id"] == tid)
        sp, desc, fx = demo()
        topic(sp, "lantern.lamp")["shape"] = "stream"
        topic(sp, "lantern.lamp")["ring"] = 10
        self.expect("a family is a state topic of the space's own", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.lamps")["master"]["detail"] = "lantern.lamps"
        self.expect("its master list's detail is a family the space declares", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.lamps")["master"]["topic"] = "lantern.lamp"
        self.expect("its master list's topic is a state topic of the space's own; a family only on a scoped page", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.lamps")["master"]["key"] = "lamp.id"
        self.expect("its master list has a key column (a name) and a label", sp, desc, fx)
        sp, desc, fx = demo()
        del page(sp, "demo.lamps")["master"]
        self.expect("draws family lantern.lamp on a page with no master list", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.keepers")["sections"][2]["status"] = {"topic": "lantern.lamp"}
        self.expect("its status names a state topic of the space's own", sp, desc, fx)
        sp, desc, fx = demo()
        for k in [k for k in fx if k.startswith("lantern.lamp/")]:
            del fx[k]
        self.expect("family lantern.lamp has no member's fixture", sp, desc, fx)
        sp, desc, fx = demo()
        fx["lantern.lamp/a/b"] = {}
        self.expect("is not an object for one member of lantern.lamp", sp, desc, fx)

    def test_rows_that_open_a_document(self):  # D400
        def signals(sp):
            return next(s for s in page(sp, "demo.log")["sections"] if s["id"] == "signals")["blocks"][0]
        sp, desc, fx = demo()
        self.assertEqual(signals(sp)["row_detail"], {"family": "lantern.signal", "key": "id"})
        signals(sp)["row_detail"]["family"] = "lantern.signals"  # a topic, not a family
        self.expect("a row's detail is a family the space declares", sp, desc, fx)
        sp, desc, fx = demo()
        signals(sp)["component"] = "live_feed"
        self.expect("a row's detail goes on a table", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.handbook")["sections"][0]["blocks"][0]["row_detail"] = signals(sp)["row_detail"]
        self.expect("a document block has its topic, and nothing else", sp, desc, fx)

    def test_slow_commands(self):  # D216
        sp, desc, fx = demo()
        sp["slow_commands"] = ["oil.steal"]
        self.expect("slow command oil.steal is a command of the space's own", sp, desc, fx)
        sp, desc, fx = demo()
        sp["slow_commands"] = ["settings.set"]
        self.expect("slow command settings.set is a command of the space's own, not a settings command", sp, desc, fx)
        sp, desc, fx = demo()
        sp["slow_commands"] = ["oil.order", "oil.order"]
        self.expect("slow command oil.order twice", sp, desc, fx)

    def test_quick_switches(self):  # G45, D252
        def hush(sp):
            return next(q for q in sp["quick"] if q.get("id") == "hush")
        sp, desc, fx = demo()
        sp["quick"].append({"key": "lantern.keeper"})  # a text setting
        self.expect("quick switch lantern.keeper: names a switch or a choice", sp, desc, fx)
        sp, desc, fx = demo()
        sp["quick"].append({"key": "lantern.nowhere"})
        self.expect("quick switch lantern.nowhere: names a switch or a choice", sp, desc, fx)
        sp, desc, fx = demo()
        sp["quick"][0]["label"] = "Lantern"
        self.expect("a setting's shortcut names its key alone", sp, desc, fx)
        sp, desc, fx = demo()
        del hush(sp)["home"]
        self.expect("quick switch hush: a session switch has an id, a label, a command, a state and a home", sp, desc, fx)
        for command in ("bell.ring", "settings.set", "keepers.import", "oil.order"):
            sp, desc, fx = demo()
            hush(sp)["command"] = command
            self.expect("quick switch hush: sends a command of the space's own", sp, desc, fx)
        for topic in ("lantern.log", "lantern.guide", "settings", "lantern.nowhere"):
            sp, desc, fx = demo()
            hush(sp)["state"]["topic"] = topic
            self.expect("quick switch hush: its state is on a state topic of the space's own", sp, desc, fx)
        sp, desc, fx = demo()
        hush(sp)["state"]["field"] = "Hushed"
        self.expect("quick switch hush: its state field is a name", sp, desc, fx)
        sp, desc, fx = demo()
        hush(sp)["home"] = "demo.nowhere"
        self.expect("quick switch hush: its home demo.nowhere is not a page", sp, desc, fx)
        sp, desc, fx = demo()
        sp["quick"].append({"key": "lantern.enabled"})
        self.expect("quick switch lantern.enabled twice", sp, desc, fx)

    def test_live_pages(self):  # G45, D252
        sp, desc, fx = demo()
        page(sp, "demo.behaviour")["live"] = True  # settings rows alone: nothing moves by itself
        self.expect("demo.behaviour: a live page draws a topic of the space's", sp, desc, fx)

    def test_a_gated_page(self):  # D258
        def bench(sp):
            return page(sp, "demo.workbench")
        for key in ("lantern.colour", "lantern.nowhere"):
            sp, desc, fx = demo()
            bench(sp)["shown_with"] = key
            self.expect("it is shown with a switch of the space's settings (D258)", sp, desc, fx)
        sp, desc, fx = demo()
        del bench(sp)["browser_only"]
        self.expect("a gate is a browser-only page's (D258)", sp, desc, fx)
        sp, desc, fx = demo()
        bench(sp)["gate"]["confirm"] = ""
        self.expect("its gate has its words (1 to 256 characters) and a confirm label (1 to 32)", sp, desc, fx)
        sp, desc, fx = demo()
        bench(sp)["ribbon"] = ""
        self.expect("its ribbon is 1 to 32 characters", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.behaviour")["browser_only"] = True
        self.expect("a browser-only page is no setting's home", sp, desc, fx)
        sp, desc, fx = demo()
        sp["quick"][2]["home"] = "demo.workbench"
        self.expect("its home is a page in game too, not a browser-only one (D258)", sp, desc, fx)

    def test_a_header_switch(self):  # D256
        def hush(sp):
            return next(a for a in page(sp, "demo.overview")["actions"] if a["id"] == "hush")
        for command in ("settings.set", "keepers.import", "oil.order"):
            sp, desc, fx = demo()
            hush(sp)["command"] = command
            self.expect("a switch sends a command of the space's own, neither a settings, a file nor a slow", sp, desc, fx)
        sp, desc, fx = demo()
        hush(sp)["confirm"] = "The bell warns of fog. Hush it?"
        self.assertEqual(failures(sp, desc, fx), [])  # asked before it is turned on (1.34, D410)
        hush(sp)["confirm"] = ""
        self.expect("its confirm has words, asked before it is turned on (D410)", sp, desc, fx)
        sp, desc, fx = demo()
        hush(sp)["tone"] = "destructive"
        hush(sp)["confirm"] = "Sure?"
        self.expect("a switch is never destructive, and its confirmation never waits", sp, desc, fx)
        for topic in ("lantern.lamp", "settings", "lantern.log", "lantern.nowhere"):
            sp, desc, fx = demo()
            hush(sp)["state"]["topic"] = topic
            self.expect("its state is on a state topic of the space's own, not a family (D256)", sp, desc, fx)
        sp, desc, fx = demo()
        hush(sp)["state"]["field"] = "Hushed!"
        self.expect("its state field is a name", sp, desc, fx)
        sp, desc, fx = demo()
        section = next(sec for sec in page(sp, "demo.keepers")["sections"] if sec.get("actions"))
        section["actions"][0]["state"] = {"topic": "lantern.status", "field": "hushed"}
        self.expect("a switch is a header action's alone (D256)", sp, desc, fx)

    def test_scope_and_pages_read_a_page_at_a_time(self):  # G45, D254
        def lightings(sp):
            return page(sp, "demo.lightings")
        def history(sp):
            return next(b for sec in page(sp, "demo.log")["sections"] for b in sec["blocks"] if "page" in b)
        sp, desc, fx = demo()
        del sp["scope"]
        self.expect("demo.lightings: a scoped page follows the space's scope, which the space does not declare", sp, desc, fx)
        for topic in ("lantern.season", "settings", "lantern.log", "lantern.nowhere"):
            sp, desc, fx = demo()
            sp["scope"]["topic"] = topic
            self.expect("its scope is on a state topic of the space's own, not a family", sp, desc, fx)
        sp, desc, fx = demo()
        sp["scope"]["label"] = ""
        self.expect("its scope's label is 1 to 32 characters", sp, desc, fx)
        # A master list: a topic or a page source; a family only on a scoped page.
        sp, desc, fx = demo()
        lightings(sp)["master"]["topic"] = "lantern.status"
        self.expect("its master list reads a topic or a page source, one of the two", sp, desc, fx)
        sp, desc, fx = demo()
        del lightings(sp)["master"]["page"]
        lightings(sp)["master"]["topic"] = "lantern.season"
        del lightings(sp)["scoped"]
        self.expect("a family only on a scoped page", sp, desc, fx)
        for command in ("lightings.steal", "settings.set", "keepers.import", "oil.order"):
            sp, desc, fx = demo()
            lightings(sp)["master"]["page"]["command"] = command
            self.expect("its rows come from a command of the space's own, neither a settings, a file nor a slow", sp, desc, fx)
        sp, desc, fx = demo()
        history(sp)["page"]["changes"] = "lantern.log"
        self.expect("its changes topic is a state topic of the space's own, not a family", sp, desc, fx)
        # A table: a topic or a page source; a page source on a table alone.
        sp, desc, fx = demo()
        history(sp)["topic"] = "lantern.status"
        self.expect("a table reads a topic or a page source, one of the two", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.overview")["sections"][0]["blocks"].append(
            {"kind": "component", "component": "key_value_list", "page": {"command": "lightings.page"}})
        self.expect("a page source belongs to a table block", sp, desc, fx)
        # A filter's own choices: on rows read a page at a time, and only there.
        sp, desc, fx = demo()
        del history(sp)["filter_bar"]["filters"][0]["choices_from"]
        self.expect("a filter on rows read a page at a time names its choices", sp, desc, fx)
        sp, desc, fx = demo()
        history(sp)["filter_bar"]["filters"][0]["choices"] = [{"value": "North light", "label": "North light"}]
        self.expect("a filter on rows read a page at a time names its choices", sp, desc, fx)
        sp, desc, fx = demo()
        history(sp)["filter_bar"]["filters"][0]["choices_from"] = {"topic": "lantern.season"}
        self.expect("a filter's choices_from is a state topic of the space's own, not a family", sp, desc, fx)
        sp, desc, fx = demo()
        keepers = next(b for sec in page(sp, "demo.keepers")["sections"] for b in sec["blocks"] if "filter_bar" in b)
        keepers["filter_bar"]["filters"][0]["choices"] = [{"value": "x", "label": "X"}]
        self.assertEqual(failures(sp, desc, fx), [])  # its own choices word its rows' values (D262)
        sp, desc, fx = demo()
        keepers = next(b for sec in page(sp, "demo.keepers")["sections"] for b in sec["blocks"] if "filter_bar" in b)
        keepers["filter_bar"]["filters"][0]["choices_from"] = {"topic": "lantern.season"}
        self.expect("a filter takes its choices from a state topic only on rows read a page at a time", sp, desc, fx)
        # A family on a scoped page with no master list is the scope's member.
        sp, desc, fx = demo()
        page(sp, "demo.overview")["sections"][0]["blocks"].append(
            {"kind": "component", "component": "key_value_list", "topic": "lantern.season"})
        self.expect("draws family lantern.season on a page with no master list", sp, desc, fx)
        page(sp, "demo.overview")["scoped"] = True
        self.assertFalse(any("lantern.season" in f for f in failures(sp, desc, fx)))

    def test_this_pc_alone(self):  # D264
        sp, desc, fx = demo()
        self.assertEqual(failures(sp, desc, fx), [])  # the Workbench and its readings, both on this PC alone
        del page(sp, "demo.workbench")["pc_only"]
        self.expect("page demo.workbench draws lantern.readings, a topic on this PC alone", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.overview")["sections"][0]["blocks"].append(
            {"kind": "component", "component": "key_value_list", "topic": "lantern.readings"})
        self.expect("page demo.overview draws lantern.readings, a topic on this PC alone", sp, desc, fx)
        sp, desc, fx = demo()
        setting(desc, "lantern.brightness")["home"] = "demo.workbench"
        self.expect("setting lantern.brightness lives on pc_only page demo.workbench: it is sensitive too", sp, desc, fx)
        setting(desc, "lantern.brightness")["sensitive"] = True
        self.assertFalse(any("it is sensitive too" in f for f in failures(sp, desc, fx)))
        # And shown on no page, nor by a quick switch, a paired device sees.
        self.expect("shows setting lantern.brightness, which lives on a pc_only page", sp, desc, fx)
        sp, desc, fx = demo()
        setting(desc, "lantern.enabled")["home"] = "demo.workbench"
        setting(desc, "lantern.enabled")["sensitive"] = True
        self.expect("quick switch lantern.enabled is a pc_only page's", sp, desc, fx)

    def test_a_confirmation_that_waits(self):  # D274
        sp, desc, fx = demo()
        self.assertEqual(failures(sp, desc, fx), [])  # Dismiss all waits a second before its second press counts
        self.assertEqual(build.CONFIRM_AFTER_MAX_MS, SCHEMA["limits"]["confirm_after_max_ms"])
        roster = page(sp, "demo.keepers")["sections"][0]
        roster["actions"][0]["confirm_after_ms"] = 0
        self.expect("action dismiss_all: confirm_after_ms is 1 to 3000", sp, desc, fx)
        roster["actions"][0]["confirm_after_ms"] = 3001
        self.expect("action dismiss_all: confirm_after_ms is 1 to 3000", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.overview")["actions"][0]["confirm_after_ms"] = 1000  # Trim the wick: primary, no confirm words
        self.expect("action trim: confirm_after_ms waits on a confirmation", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.overview")["actions"][1]["confirm_after_ms"] = 1000  # Hush the bell: a header switch
        self.expect("a switch is never destructive, and its confirmation never waits", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.keepers")["sections"][0]["blocks"][0]["row_actions"][0]["confirm_after_ms"] = 1000
        self.assertEqual(failures(sp, desc, fx), [])  # a destructive row action may wait too
        sp, desc = copy.deepcopy(SPACES["graceui"])
        fx = copy.deepcopy(build.fixtures_of("graceui"))
        key = next(a for sec in page(sp, "graceui.hotkeys")["sections"] for b in sec["blocks"]
                   for a in b.get("row_actions", []) if a.get("capture") == "key")
        key.update(confirm="Use this key?", confirm_after_ms=1000)
        self.expect("action key: confirm_after_ms on a capture", sp, desc, fx)

    def test_a_categorys_icon(self):  # D277
        sp, desc, fx = demo()
        self.assertEqual(failures(sp, desc, fx), [])  # the lantern and the book
        self.assertEqual(SCHEMA["enums"]["icon"]["values"][:3], ["home", "spark", "voice"])
        sp["categories"][0]["icon"] = "dragon"
        self.expect("categories[0].icon: not one of icon's names", sp, desc, fx)
        sp, desc, fx = demo()
        del sp["categories"][0]["icon"]
        self.assertEqual(failures(sp, desc, fx), [])  # optional: the rail draws its initial

    def test_a_map(self):  # D296
        sp, desc, fx = demo()
        self.assertEqual(failures(sp, desc, fx), [])  # the isle
        isle = sp["maps"][0]
        self.assertEqual([lv["scale"] for lv in isle["levels"]], [1.0, 0.5, 0.25])

        def broken(change, words, fixtures=True):
            sp, desc, fx = demo()
            change(sp, fx)
            self.expect(words, sp, desc, fx if fixtures else None)

        broken(lambda sp, fx: sp["maps"][0].update(id="isle/north"), "a map's id is 1 to 32 of a-z")
        broken(lambda sp, fx: sp["maps"][0].update(id="i" * 33), "a map's id is 1 to 32 of a-z")
        broken(lambda sp, fx: sp["maps"].append(copy.deepcopy(sp["maps"][0])), "map isle twice")
        broken(lambda sp, fx: sp["maps"][0].update(levels=[]), "a map has one to six levels")
        broken(lambda sp, fx: sp["maps"][0]["levels"][1].update(tiles=[8, 65]), "level 1's grid is [columns, rows]")
        broken(lambda sp, fx: sp["maps"][0]["levels"][1].update(tiles=[8]), "level 1's grid is [columns, rows]")
        broken(lambda sp, fx: sp["maps"][0]["levels"][0].update(scale=0.9), "level 0's scale: 1 for level 0")
        broken(lambda sp, fx: sp["maps"][0]["levels"][2].update(scale=0.5), "level 2's scale: 1 for level 0")
        broken(lambda sp, fx: sp["maps"][0]["levels"][2].update(scale=0.0), "level 2's scale")
        broken(lambda sp, fx: sp["maps"][0]["heights"].update(levels=7), "its heights have 1 to 6 levels")
        broken(lambda sp, fx: sp["maps"][0]["heights"].update(tiles=[0, 8]), "its heights' grid is [columns, rows]")
        broken(lambda sp, fx: sp["maps"][0].pop("metres"), "a map with heights says the ground it covers")
        broken(lambda sp, fx: sp["maps"][0].update(metres=[8000.0, 2e6]), "metres is [width, height]")
        broken(lambda sp, fx: sp["maps"][0].update(revision="lantern.log"), "is a state topic of the space's own")
        broken(lambda sp, fx: sp["maps"][0].update(revision="lantern.lamp"), "is a state topic of the space's own")
        broken(lambda sp, fx: sp["maps"][0].update(revision="nowhere"), "is a state topic of the space's own")

        def two(sp, fx):
            other = copy.deepcopy(sp["maps"][0])
            other["id"] = "isle.deep"
            sp["maps"].append(other)
        broken(two, "its revision isle.revision is map isle's too")
        broken(lambda sp, fx: fx.update({"isle.revision": {"rev": -1}}), "a map's revision is {rev, name}")
        broken(lambda sp, fx: fx.update({"isle.revision": {"rev": 2 ** 32}}), "a map's revision is {rev, name}")
        broken(lambda sp, fx: fx.update({"isle.revision": {"rev": 1, "name": ""}}), "a map's revision is {rev, name}")
        broken(lambda sp, fx: fx.update({"isle.revision": {"rev": 1, "words": "x"}}), "a map's revision is {rev, name}")
        # The block: its map one of the space's, its topic that map's revision, its props its map alone.
        block = lambda sp: page(sp, "demo.map")["sections"][0]["blocks"][0]  # noqa: E731
        broken(lambda sp, fx: block(sp)["props"].update(map="atlas"), "a map block names one of the space's maps")
        broken(lambda sp, fx: block(sp).update(topic="lantern.status"), "a map block's topic is its map's revision")
        broken(lambda sp, fx: block(sp)["props"].update(empty="Nothing yet."), "a map block's props are its map alone")
        broken(lambda sp, fx: page(sp, "demo.lamps")["tabs"][0]["sections"][0]["blocks"][0].update(
            props={"map": "isle"}), "props.map is on a map block alone")
        # Without maps, a space's page data has none; the schema caps them at 8.
        sp, desc, fx = demo()
        del sp["maps"]
        self.expect("a map block names one of the space's maps", sp, desc, fx)

    def test_a_graph(self):  # D361, proposal 0020
        sp, desc, fx = demo()
        self.assertEqual(failures(sp, desc, fx), [])  # the keepers' year
        self.assertEqual([k["id"] for k in sp["graphs"][0]["kinds"]], ["event", "person", "story", "place", "talk"])

        def broken(change, words):
            sp, desc, fx = demo()
            change(sp, fx)
            self.expect(words, sp, desc, fx)

        graph = lambda sp: sp["graphs"][0]  # noqa: E731
        broken(lambda sp, fx: graph(sp).update(id="year/one"), "a graph's id is 1 to 32 of a-z")
        broken(lambda sp, fx: sp["graphs"].append(copy.deepcopy(graph(sp))), "graph year twice")
        broken(lambda sp, fx: graph(sp)["kinds"].append(dict(graph(sp)["kinds"][0])), "its kinds are 1 to 16")
        broken(lambda sp, fx: graph(sp)["kinds"][0].update(name=""), "its kinds are 1 to 16")
        broken(lambda sp, fx: graph(sp).update(links=[]), "its link kinds are 1 to 8")
        broken(lambda sp, fx: graph(sp).update(time=""), "its time axis's words are 1 to 32 characters")
        broken(lambda sp, fx: graph(sp).update(detail_family="lantern.status"), "its detail family lantern.status")
        # Its family of parts (D364): a family of the space's, not its detail family.
        broken(lambda sp, fx: graph(sp).update(family="lantern.status"), "its family of parts lantern.status")
        broken(lambda sp, fx: graph(sp).update(family="lantern.lamp"), "other than its detail family")
        # The block: its graph one of the space's, its topic a state topic of its own, its props its graph alone.
        block = lambda sp: page(sp, "demo.year")["sections"][0]["blocks"][0]  # noqa: E731
        broken(lambda sp, fx: block(sp)["props"].update(graph="decade"), "a graph block names one of the space's")
        broken(lambda sp, fx: block(sp).update(topic="lantern.lamp"), "a graph block's topic is a state topic")
        broken(lambda sp, fx: block(sp)["props"].update(empty="Nothing yet."), "a graph block's props are its graph")
        broken(lambda sp, fx: page(sp, "demo.lamps")["tabs"][0]["sections"][0]["blocks"][0].update(
            props={"graph": "year"}), "props.graph is on a graph block alone")
        # The fixture's body: every node whole and of a declared kind, every link between two of its nodes.
        nodes = lambda fx: fx["lantern.year/winter"]["nodes"]  # noqa: E731
        links = lambda fx: fx["lantern.year/winter"]["links"]  # noqa: E731
        broken(lambda sp, fx: nodes(fx)[0].update(kind="weather"), "its kind is one of its graph's kinds")
        broken(lambda sp, fx: nodes(fx)[0].update(label="x" * 65), "its label is one line of 1 to 64")
        broken(lambda sp, fx: nodes(fx)[0].update(t=1.5), "its t is a whole number of seconds")
        broken(lambda sp, fx: nodes(fx)[1].update(id=nodes(fx)[0]["id"]), "its id is of a-z")
        broken(lambda sp, fx: nodes(fx)[0].update(colour="gold"),
               "a node is {id, kind, label, t, group, chain, detail, tip, image}")
        broken(lambda sp, fx: links(fx)[0].update(to="nowhere"),
               "a link is {from, to, kind} between two of its graph's nodes")
        broken(lambda sp, fx: links(fx)[0].update(kind="loves"),
               "a link is {from, to, kind} between two of its graph's nodes")
        # Each body one frame to a view (§6.8, D364): 1100 nodes of long tips are not.
        broken(lambda sp, fx: nodes(fx).extend({"id": f"bulk-{i}", "kind": "event", "label": "x" * 64, "t": i,
                                                "tip": "y" * 160} for i in range(1100)),
               "fixture lantern.year/winter: a graph's body is at most 256 KiB as JSON")
        # Its parts (D364): spring, drawn first; a part's link may join a node of another, and an id is once in all.
        spring = lambda fx: fx["lantern.year_part/spring"]  # noqa: E731
        self.assertEqual(fx["lantern.year/winter"]["parts"], ["spring"])
        self.assertTrue(any(l["from"] in {n["id"] for n in spring(fx)["nodes"]} for l in links(fx)))
        broken(lambda sp, fx: spring(fx)["nodes"].append(dict(nodes(fx)[0])),
               f"fixture lantern.year/winter: node {nodes(fx)[0]['id']}: its id is of a-z")
        broken(lambda sp, fx: spring(fx)["links"][0].update(to="nowhere"),
               "fixture lantern.year_part/spring: link 1: a link is {from, to, kind} between two of its graph's nodes")
        broken(lambda sp, fx: fx.pop("lantern.year_part/spring"),
               "fixture lantern.year_part/spring: a part of graph topic lantern.year/winter is {nodes, links}")
        broken(lambda sp, fx: spring(fx).update(parts=["summer"]),
               "fixture lantern.year_part/spring: a graph's body is {nodes, links, chains}")
        broken(lambda sp, fx: fx["lantern.year/winter"].update(parts=["spring", "spring"]), "at most 64 distinct keys")
        broken(lambda sp, fx: fx["lantern.year/winter"].update(parts=["Spring"]), "at most 64 distinct keys")
        # A scoped graph (D365): its topic a family on a scoped page, each member's fixture checked; autumn's too.
        broken(lambda sp, fx: fx["lantern.year/autumn"]["nodes"][0].update(kind="weather"),
               "fixture lantern.year/autumn: node place-00: its kind is one of its graph's kinds")
        broken(lambda sp, fx: page(sp, "demo.year").pop("scoped"), "a graph block's topic is a state topic")
        broken(lambda sp, fx: sp["topics"][[t["id"] for t in sp["topics"]].index("lantern.year")].update(private=True),
               "a graph block's topic is a state topic")
        broken(lambda sp, fx: block(sp).update(topic="lantern.year_part"), "a graph block's topic is a state topic")
        broken(lambda sp, fx: graph(sp).pop("family"), "parts are a graph's with a family")
        bulk = lambda fx: range(4100 - len(nodes(fx)) - len(spring(fx)["nodes"]))  # noqa: E731
        broken(lambda sp, fx: spring(fx)["nodes"].extend({"id": f"bulk-{i}", "kind": "event", "label": "x", "t": i}
                                                          for i in bulk(fx)),
               "at most 4096 nodes and 16384 links, counted across its parts")
        # A node's detail only where its graph has a detail family.
        broken(lambda sp, fx: graph(sp).pop("detail_family"), "its detail names a member of its graph's detail family")
        # Its chains (1.30, proposal 0021): the keepers', declared in the topic's own body, the spring's steps naming
        # them across the part; each whole, and every node's chain one of them.
        chains = lambda fx: fx["lantern.year/winter"]["chains"]  # noqa: E731
        self.assertEqual(len(chains(fx)), 12)
        self.assertTrue(any("chain" in n for n in spring(fx)["nodes"]))
        broken(lambda sp, fx: chains(fx)[0].update(kind="weather"), "its kind is one of its graph's kinds (proposal")
        broken(lambda sp, fx: chains(fx)[0].update(title="x" * 81), "its title is one line of 1 to 80 characters")
        broken(lambda sp, fx: chains(fx)[1].update(id=chains(fx)[0]["id"]), "once in its graph (proposal 0021)")
        broken(lambda sp, fx: chains(fx)[0].update(colour="gold"), "a chain is {id, title, kind, detail}")
        broken(lambda sp, fx: chains(fx)[0].update(detail="Not An Id"), "its detail names a member of its graph's")
        broken(lambda sp, fx: spring(fx)["nodes"][-1].update(chain="keeper.nobody"),
               "its chain is one of its graph's chains")
        broken(lambda sp, fx: chains(fx).extend({"id": f"bulk-{i}", "title": "B", "kind": "event"} for i in range(250)),
               "a graph holds at most 256 chains")
        broken(lambda sp, fx: fx["lantern.year/winter"].update(chains={"a": 1}), "a graph's body is {nodes, links, "
                                                                                  "chains}")
        # Chains below 1.30 are named, so that an older GraceUI refuses the pages rather than lose them.
        broken(lambda sp, fx: sp.update(minor=29), "a graph's chains arrived in protocol 1.30")
        # A node's image (1.31, proposal 0021 §3.4): a picture key, D369's rule; named below 1.31.
        broken(lambda sp, fx: nodes(fx)[0].update(image="Year.s1"), "its image is a picture key")
        broken(lambda sp, fx: nodes(fx)[0].update(image="con.s1"), "its image is a picture key")
        broken(lambda sp, fx: nodes(fx)[0].update(image=["year.s1"]), "its image is a picture key")
        broken(lambda sp, fx: (nodes(fx)[0].update(image="year.s1"), sp.update(minor=30)),
               "a node's image arrived in protocol 1.31")
        sp, desc, fx = demo()
        nodes(fx)[0]["image"] = "year.s1"
        spring(fx)["nodes"][0]["image"] = "year.con"  # a device's name after the first '.' is a key's
        self.assertFalse(any("image" in f for f in failures(sp, desc, fx)), failures(sp, desc, fx))
        # The whole string is the rule's, a last newline too, and a path's own names are no keys (D377).
        for key in ("year.s1\n", ".", ".."):
            nodes(fx)[0]["image"] = key
            self.assertTrue(any("image" in f for f in failures(sp, desc, fx)), key)
        # A private detail family (1.30, proposal 0021 §2.6): allowed, its words in its blocks alone; named below 1.30.
        sp, desc, fx = demo()
        sp["topics"][[t["id"] for t in sp["topics"]].index("lantern.lamp")]["private"] = True
        self.assertFalse(any("detail family" in f for f in failures(sp, desc, fx)), failures(sp, desc, fx))
        sp["minor"] = 29
        self.assertTrue(any("a graph's private detail family arrived in protocol 1.30" in f
                            for f in failures(sp, desc, fx)))
        # A graph page draws only from 1.28.
        sp, desc, fx = demo()
        sp["minor"] = 27
        self.assertTrue(any("graph" in f and "28" in f for f in failures(sp, desc, fx)))

    def test_a_documents_quotation(self):  # D372
        sp, desc, fx = demo()
        fx["lantern.guide/oil"]["blocks"].append({"quote": "Trim the wick before the bell.", "by": "Orla Venn"})
        self.assertFalse(any("quotation" in f for f in failures(sp, desc, fx)), failures(sp, desc, fx))
        sp["minor"] = 30
        self.assertTrue(any("fixture lantern.guide/oil: a document's quotation arrived in protocol 1.31" in f
                            for f in failures(sp, desc, fx)), failures(sp, desc, fx))

    def test_a_maps_layers(self):  # D307 to D310
        sp, desc, fx = demo()
        self.assertEqual(failures(sp, desc, fx), [])
        isle = sp["maps"][0]
        self.assertEqual([(lay["id"], lay["kind"]) for lay in isle["layers"]],
                         [("harbour", "areas"), ("walk", "lines"), ("lanterns", "marks"), ("names", "labels")])

        def broken(change, words, fixtures=True):
            sp, desc, fx = demo()
            change(sp, fx)
            self.expect(words, sp, desc, fx if fixtures else None)

        layer = lambda sp, lid: next(lay for lay in sp["maps"][0]["layers"] if lay["id"] == lid)  # noqa: E731
        items = lambda fx, tid: fx[tid]["items"]  # noqa: E731
        # The layers in page data.
        broken(lambda sp, fx: layer(sp, "names").update(id="names/west"), "a layer's id is 1 to 32 of a-z")
        broken(lambda sp, fx: layer(sp, "names").update(id="lanterns"), "layer lanterns twice")
        broken(lambda sp, fx: layer(sp, "names").update(name=""), "its name, the legend's words, is 1 to 64")
        broken(lambda sp, fx: layer(sp, "names").update(topic="lantern.lamp"),
               "its topic lantern.lamp is a state topic")
        broken(lambda sp, fx: layer(sp, "names").update(topic="lantern.log"), "its topic lantern.log is a state topic")
        broken(lambda sp, fx: layer(sp, "names").update(topic="lantern.journal"), "is a state topic of the space's own")
        broken(lambda sp, fx: layer(sp, "names").update(topic="isle.revision"), "nor its map's revision")
        broken(lambda sp, fx: layer(sp, "names").update(topic="isle.harbour"), "its topic isle.harbour is layer isle/")
        broken(lambda sp, fx: layer(sp, "names").update(icon="lamp"), "an icon is a marks layer's alone")
        broken(lambda sp, fx: layer(sp, "names").update(shown="lantern.colour"), "shown names a switch of the space's")
        broken(lambda sp, fx: layer(sp, "names").update(shown="nowhere"), "shown names a switch of the space's")
        broken(lambda sp, fx: layer(sp, "lanterns").update(detail_family="lantern.lamps"),
               "detail_family names a family")
        broken(lambda sp, fx: layer(sp, "harbour").update(family="isle.walk_part"),
               "a family of parts is a lines layer's")
        broken(lambda sp, fx: layer(sp, "walk").update(family="isle.walk"), "a family of parts is a lines layer's")
        broken(lambda sp, fx: layer(sp, "walk").update(detail_family="isle.walk_part"),
               "a family of the space's other than its detail's")
        broken(lambda sp, fx: sp["maps"][0].update(now_topic="lantern.lamp"), "its now_topic lantern.lamp is a state")
        broken(lambda sp, fx: sp["maps"][0].update(seen_command="isle.unseen"),
               "its seen_command isle.unseen is a command")
        # Its glow level (D314): a choice of the space's settings, full, soft and off, in any order.
        broken(lambda sp, fx: sp["maps"][0].update(glow="lantern.colour"), "its glow lantern.colour names a choice")
        broken(lambda sp, fx: sp["maps"][0].update(glow="isle.walk_shown"), "whose choices are full, soft and off")
        broken(lambda sp, fx: sp["maps"][0].update(glow="nowhere"), "its glow nowhere names a choice")
        sp, desc, fx = demo()
        glow = next(s for s in desc["settings"] if s["key"] == "isle.glow")
        glow["choices"].reverse()
        self.assertEqual(failures(sp, desc, fx), [])
        broken(lambda sp, fx: fx.update({"isle.now": {"now": -1}}), "the time now is {now}, play seconds from 0")
        broken(lambda sp, fx: fx.update({"isle.now": {"now": 5, "then": 4}}), "the time now is {now}")
        broken(lambda sp, fx: fx.update({"isle.now": {"now": True}}), "the time now is {now}")
        # A detail family's blocks belong on a page with a map whose layer names it, as a master's do (D215).
        broken(lambda sp, fx: layer(sp, "lanterns").pop("detail_family"), "key_value_list draws family lantern.lamp")
        # The items in the fixtures.
        broken(lambda sp, fx: items(fx, "isle.lanterns")[0].update(at=[4097, 10]), "outside level 0's grid, 4096 by")
        broken(lambda sp, fx: items(fx, "isle.lanterns")[0].update(at=[10, -1]), "outside level 0's grid")
        broken(lambda sp, fx: items(fx, "isle.lanterns")[0].update(at=[10, 10, 5]), "a point is [x, y] in numbers")
        broken(lambda sp, fx: items(fx, "isle.lanterns")[0].update(at=["10", 10]), "a point is [x, y] in numbers")
        broken(lambda sp, fx: items(fx, "isle.lanterns")[0].pop("at"), "its at: a point is [x, y]")
        broken(lambda sp, fx: items(fx, "isle.lanterns")[1].update(id="harbour-mouth"), "item harbour-mouth twice")
        broken(lambda sp, fx: items(fx, "isle.lanterns")[1].update(id=""), "its id is 1 to 64 bytes")
        broken(lambda sp, fx: items(fx, "isle.lanterns")[1].update(tip="Two\nlines"), "its tip is one line")
        broken(lambda sp, fx: items(fx, "isle.lanterns")[1].update(tip="x" * 161), "its tip is one line, 1 to 160")
        broken(lambda sp, fx: items(fx, "isle.lanterns")[1].update(label="x" * 65), "its label is 1 to 64 bytes")
        broken(lambda sp, fx: items(fx, "isle.lanterns")[1].update(size="huge"), "its size is small, normal or large")
        broken(lambda sp, fx: items(fx, "isle.lanterns")[1].update(new="yes"), "new is true or false")
        broken(lambda sp, fx: items(fx, "isle.lanterns")[1].update(t=-3), "its t is play seconds from 0")
        broken(lambda sp, fx: items(fx, "isle.lanterns")[1].update(detail="Fish Steps"), "its detail is a member's key")
        broken(lambda sp, fx: items(fx, "isle.lanterns")[1].update(points=[[1, 1], [2, 2]]), "a mark has no points")
        broken(lambda sp, fx: items(fx, "isle.names")[0].update(detail="high-moor"),
               "a detail needs the layer's detail_family")
        broken(lambda sp, fx: items(fx, "isle.names")[0].update(text="x" * 65), "its text is one line, 1 to 64 bytes")
        broken(lambda sp, fx: items(fx, "isle.names")[0].update(text="é" * 33), "its text is one line, 1 to 64 bytes")
        broken(lambda sp, fx: items(fx, "isle.names")[0].pop("text"), "its text is one line")
        broken(lambda sp, fx: items(fx, "isle.walk")[0].update(points=[[1, 1]]), "a line has 2 to 256 points")
        broken(lambda sp, fx: items(fx, "isle.walk")[0].update(points=[[1, 1]] * 257), "a line has 2 to 256 points")
        broken(lambda sp, fx: items(fx, "isle.walk")[0]["points"][1].append(9), "a point is [x, y] or [x, y, t]")
        broken(lambda sp, fx: items(fx, "isle.walk")[0]["points"][1].__setitem__(2, -1), "a point's t is play seconds")
        broken(lambda sp, fx: items(fx, "isle.walk")[0].update(fade=1), "fade is true or false")
        broken(lambda sp, fx: items(fx, "isle.harbour")[0].update(points=[[1, 1], [9, 9]]),
               "an area has 3 to 256 points")
        broken(lambda sp, fx: items(fx, "isle.harbour")[0]["points"][0].append(4), "a point is [x, y] in numbers")
        broken(lambda sp, fx: items(fx, "isle.harbour")[0].update(points=[[0, 0], [10, 10], [10, 0], [0, 10]]),
               "an area is one simple polygon, never crossing itself")
        broken(lambda sp, fx: items(fx, "isle.harbour")[0].update(points=[[0, 0], [10, 0], [10, 0], [0, 10]]),
               "an area is one simple polygon")
        broken(lambda sp, fx: items(fx, "isle.harbour")[0].update(fade=True), "an area has no fade")
        broken(lambda sp, fx: fx["isle.names"].update(parts=["x"]), "parts are a lines layer's with a family")
        broken(lambda sp, fx: fx["isle.names"].update(words="x"), "a layer's body is {items}")
        broken(lambda sp, fx: fx["isle.names"].update(items={}), "items is a list")
        broken(lambda sp, fx: fx["isle.walk"].update(parts=["first-evening", "first-evening"]),
               "at most 64 distinct keys")
        broken(lambda sp, fx: fx["isle.walk"].update(parts=["Early"]), "parts are a lines layer's with a family")
        broken(lambda sp, fx: fx["isle.walk"].update(parts=["first-evening", "second"]),
               "fixture isle.walk_part/second: a part of layer walk is {items}")
        broken(lambda sp, fx: fx["isle.walk_part/first-evening"].update(parts=[]), "a part of layer walk is {items}")
        broken(lambda sp, fx: fx["isle.walk_part/first-evening"]["items"].append(
            copy.deepcopy(fx["isle.walk"]["items"][0])), "item to-the-north twice in layer walk")
        # The budgets: 4096 items a layer, counted across its parts; 256 KiB a body.
        def many(sp, fx):
            line = {"id": "", "points": [[1, 1], [2, 2]]}
            fx["isle.walk_part/first-evening"]["items"] = [dict(line, id=f"a{i}") for i in range(2048)]
            fx["isle.walk"]["items"] = [dict(line, id=f"b{i}") for i in range(2049)]
        broken(many, "layer walk has 4097 items, more than 4096")
        broken(lambda sp, fx: items(fx, "isle.lanterns").extend(
            {"id": f"m{i}", "at": [1, 1], "tip": "x" * 120} for i in range(2000)), "a layer's body is at most 256 KiB")
        sp, desc, fx = demo()
        fx["isle.walk"]["parts"] = []
        fx["isle.lanterns"]["items"] = []
        self.assertEqual(failures(sp, desc, fx), [])  # an empty layer, and a lines layer of its own items alone
        fx["isle.walk"] = {"items": []}
        self.assertEqual(failures(sp, desc, fx), [])

    def test_the_lint_and_the_views_agree_on_items(self):  # fixtures/map-layer-cases.json (D307)
        cases = json.loads((pathlib.Path(__file__).resolve().parents[2] / "fixtures" / "map-layer-cases.json")
                           .read_text(encoding="utf-8"))
        grid = tuple(cases["grid"])
        known = {"id", "tip", "detail", "t", "new"}
        own = {"marks": {"at", "label", "size"}, "lines": {"points", "fade"}, "areas": {"points"},
               "labels": {"at", "text", "size"}}

        def expand(value):
            if isinstance(value, dict) and set(value) == {"repeat", "times"}:
                return [expand(value["repeat"]) for _ in range(value["times"])]
            if isinstance(value, dict):
                return {k: expand(v) for k, v in value.items()}
            if isinstance(value, list):
                return [expand(v) for v in value]
            return value
        checked = 0
        for c in cases["cases"]:
            if "kept_count" in c:
                continue
            kind = c.get("kind", "marks")
            items = expand(c["body"]).get("items")
            for item in items if isinstance(items, list) else []:
                # A field the views ignore is the lint's alone to refuse; every other rule is the same in all three.
                if isinstance(item, dict) and set(item) - known - own[kind]:
                    continue
                passed = not build.map_item_problems(kind, item, grid, c.get("detail", False))
                kept = isinstance(item, dict) and item.get("id") in c["kept"]
                self.assertEqual(passed, kept, f"{c['name']}: {item}")
                checked += 1
        self.assertGreater(checked, 40)

    def test_a_flow(self):  # D278
        sp, desc, fx = demo()
        self.assertEqual(failures(sp, desc, fx), [])  # the demo's setup flow, outside the rail
        flow = page(sp, "demo.setup")
        self.assertEqual([t["id"] for t in flow["tabs"]], ["welcome", "flame", "trim", "ready"])
        sp["categories"][0]["pages"].append("demo.setup")
        self.expect("page demo.setup is a flow, outside the rail: no category lists it", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.setup")["category"] = "nowhere"
        self.expect("flow demo.setup names category nowhere, which is not one of the space's", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.setup")["tabs"] = page(sp, "demo.setup")["tabs"][:1]
        self.expect("a flow's steps are its tabs, two to twelve", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.setup")["live"] = True
        self.expect("a flow has no master list and is neither live nor scoped", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.setup")["flow"]["topic"] = "lantern.journal"  # a stream, and private
        self.expect("its state is a state topic of the space's own, neither a family nor private", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.setup")["flow"]["command"] = "keepers.import"
        self.expect("it sends a command of the space's own, neither a settings nor a file command", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.setup")["flow"]["optional"] = ["trim", "ready"]
        self.expect("its last step is never optional: its button is Done", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.setup")["flow"]["optional"] = ["dusk"]
        self.expect("optional step dusk is not one of its steps", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.setup")["flow"]["then"] = "demo.workbench"
        self.expect("then names a page of the space's rail, in game too, not a flow", sp, desc, fx)
        sp, desc, fx = demo()
        setting(desc, "lantern.colour")["home"] = "demo.setup"
        self.expect("a flow is no setting's home", sp, desc, fx)
        sp, desc, fx = demo()
        fx["lantern.setup"]["step"] = "dusk"
        self.expect("a flow's state names its own steps", sp, desc, fx)
        sp, desc, fx = demo()
        fx["lantern.setup"]["start"] = "yes"
        self.expect("start a boolean", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.overview")["sections"][0]["blocks"].append({"kind": "component", "component": "wizard_steps",
                                                                    "topic": "lantern.setup"})
        self.expect("wizard_steps is no block of its own", sp, desc, fx)

    def test_an_action_that_opens_a_page(self):  # D278
        sp, desc, fx = demo()
        actions = page(sp, "demo.overview")["actions"]
        self.assertEqual(actions[2]["opens"], "demo.setup")
        actions[2]["opens"] = "demo.overview"
        self.expect("opens demo.overview, which is not another page of the space's", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.overview")["actions"][1]["opens"] = "demo.setup"  # the bell's header switch
        self.expect("a switch opens no page", sp, desc, fx)
        sp, desc, fx = demo()
        section = page(sp, "demo.setup")["tabs"][2]["sections"][0]
        section["actions"][0]["opens"] = "demo.lamps"
        self.assertEqual(failures(sp, desc, fx), [])  # a section's action may open one too

    def test_a_private_topic(self):  # D274
        sp, desc, fx = demo()
        self.assertEqual(failures(sp, desc, fx), [])  # the journal is private, drawn in its log tail alone
        section = page(sp, "demo.keepers")["sections"][2]  # Oil: its chip's status
        section["status"] = {"topic": "lantern.journal", "field": "line"}
        self.expect("names lantern.journal, a private topic, as a status", sp, desc, fx)
        sp, desc, fx = demo()
        setting(desc, "lantern.keeper")["choices_from"] = "lantern.journal"
        self.expect("setting lantern.keeper takes its choices from lantern.journal, a private topic", sp, desc, fx)
        sp, desc, fx = demo()
        sp["scope"]["topic"] = "lantern.journal"
        self.expect("the scope names lantern.journal, a private topic", sp, desc, fx)
        sp, desc, fx = demo()
        sp["quick"][2]["state"]["topic"] = "lantern.journal"
        self.expect("a quick switch's state is on lantern.journal, a private topic", sp, desc, fx)

    def test_a_report_previews_share(self):  # D263
        def report(sp):
            return next(b for sec in page(sp, "demo.log")["sections"] for b in sec["blocks"]
                        if b.get("component") == "report_preview")
        sp, desc, fx = demo()
        self.assertEqual(failures(sp, desc, fx), [])  # the demo's Copy and Save
        report(sp)["share"] = {"copy": True}
        self.assertEqual(failures(sp, desc, fx), [])  # Copy alone
        report(sp)["share"] = {"copy": False}
        self.expect("a report preview's share offers Copy, Save or both", sp, desc, fx)
        sp, desc, fx = demo()
        sp["sensitive_commands"].remove("report.save")
        self.expect("a report preview's Save sends a command of the space's, sensitive", sp, desc, fx)
        sp, desc, fx = demo()
        report(sp)["share"]["save"] = "report.nowhere"
        self.expect("a report preview's Save sends a command of the space's, sensitive", sp, desc, fx)
        sp, desc, fx = demo()
        report(sp)["share"]["save"] = "keepers.import"  # sensitive, but a file command
        self.expect("a report preview's Save sends a command of the space's, sensitive", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.overview")["sections"][0]["blocks"][0]["share"] = {"copy": True}
        self.expect("share belongs to a report preview", sp, desc, fx)
        sp, desc, fx = demo()
        report(sp)["topic"] = "lantern.lamp"  # a family: its Save would name no member
        self.expect("a report preview's share is on a topic of its own, not a family", sp, desc, fx)

    def test_file_commands_and_upload_blocks(self):  # D226
        def roster_block(sp):
            section = next(s for s in page(sp, "demo.keepers")["sections"] if s["id"] == "roster_file")
            return section["blocks"][0]
        sp, desc, fx = demo()
        sp["sensitive_commands"] = []
        self.expect("file command keepers.import is marked sensitive too", sp, desc, fx)
        sp, desc, fx = demo()
        sp["file_commands"] = ["keepers.import", "settings.set"]
        self.expect("file command settings.set is a command of the space's own, not a settings command", sp, desc, fx)
        sp, desc, fx = demo()
        sp["slow_commands"].append("keepers.import")  # its answer may take its time since 1.40 (D500)
        self.assertEqual(failures(sp, desc, fx), [])
        sp["minor"] = 39
        self.expect("slow_commands: keepers.import, a file command that is slow, arrived in protocol 1.40", sp, desc, fx)
        sp, desc, fx = demo()
        roster_block(sp)["command"] = "keepers.hire"
        self.expect("an upload block has a file command of the space's", sp, desc, fx)
        sp, desc, fx = demo()
        del roster_block(sp)["submit"]
        self.expect("an upload block has a file command of the space's", sp, desc, fx)
        sp, desc, fx = demo()
        roster_block(sp)["accept"] = "zip"
        self.expect("an upload block's accept lists extensions", sp, desc, fx)
        sp, desc, fx = demo()
        page(sp, "demo.keepers")["sections"][1]["blocks"][0]["accept"] = ".zip"
        self.expect("accept belongs to an upload block", sp, desc, fx)
        # Sent only by an upload block (D229): never by a form, a row action or a page's action.
        sp, desc, fx = demo()
        form = next(b for s in page(sp, "demo.keepers")["sections"] for b in s["blocks"] if b.get("kind") == "form")
        form["command"] = "keepers.import"
        self.expect("keepers.import is a file command, sent only by an upload block", sp, desc, fx)
        sp, desc, fx = demo()
        table = next(b for s in page(sp, "demo.keepers")["sections"] for b in s["blocks"] if b.get("row_actions"))
        table["row_actions"][0]["command"] = "keepers.import"
        self.expect("keepers.import is a file command, sent only by an upload block", sp, desc, fx)

    def test_download_commands(self):  # D464
        sp, desc, fx = demo()
        sp["sensitive_commands"].remove("keepers.roster")
        self.expect("download command keepers.roster is marked sensitive too", sp, desc, fx)
        sp, desc, fx = demo()
        sp["download_commands"] = ["keepers.roster", "settings.set"]
        self.expect("download command settings.set is a command of the space's own, not a settings command", sp, desc, fx)
        sp, desc, fx = demo()
        sp["download_commands"] = ["keepers.roster", "keepers.import"]
        self.expect("keepers.import takes a file or gives one, not both", sp, desc, fx)
        # A page's, a section's or a row's action sends it, and nothing else does.
        said = "keepers.roster is a download command, sent only by a page's, a section's or a row's action"
        table = lambda sp: next(b for s in page(sp, "demo.keepers")["sections"] for b in s["blocks"]
                                if b.get("row_actions"))
        form = lambda sp: next(b for s in page(sp, "demo.keepers")["sections"] for b in s["blocks"]
                               if b.get("kind") == "form")
        for at in (form, lambda sp: next(q for q in sp["quick"] if "command" in q)):
            sp, desc, fx = demo()
            at(sp)["command"] = "keepers.roster"
            self.expect(said, sp, desc, fx)
        sp, desc, fx = demo()
        table(sp)["row_actions"][0]["command"] = "keepers.roster"
        self.assertEqual([f for f in failures(sp, desc, fx) if "D464" in f], [])
        table(sp)["row_actions"][0]["capture"] = "key"
        self.expect(said, sp, desc, fx)

    def test_setting_descriptions(self):
        cases = [
            ("lantern.oil_token", "default", "hunter2", "a secret's default is empty"),
            ("lantern.colour", "default", "green", "not one of its choices"),
            ("lantern.festival", "locked", False, "a later setting is locked"),
            ("lantern.wicks", "default", 12, "outside 1 to 8"),
            ("lantern.wicks", "step", 3, "its default 3 is not on its steps of 3 from 1"),
            ("lantern.wicks", "max", 9.5, "its max 9.5 is not on its steps of 1 from 1"),
            ("lantern.wicks", "step", 0, "its step 0 is not above 0"),
            ("lantern.brightness", "step", 0.00025, "its step 0.00025 has more than four decimals"),
            ("lantern.brightness", "min", 0.00001, "its min 1e-05 has more than four decimals"),
            ("lantern.mode", "default", "maybe", "a tri-state's default"),
            ("lantern.shield", "third", "auto", "a tri-state's default is on, off or auto"),
            ("lantern.enabled", "availability", "soon", "is not live, later"),
            ("lantern.trim_key", "default", "Hyper+F9", "not a key's name"),
        ]
        for key, field, value, words in cases:
            with self.subTest(key=key):
                sp, desc, fx = demo()
                setting(desc, key)[field] = value
                self.expect(words, sp, desc, fx)
        sp, desc, fx = demo()
        setting(desc, "lantern.enabled")["min"] = 0
        self.expect("min on a bool", sp, desc, fx)
        sp, desc, fx = demo()
        setting(desc, "lantern.enabled")["third"] = "inherit"
        self.expect("third on a bool", sp, desc, fx)

    def test_fixtures(self):
        sp, desc, fx = demo()
        del fx["lantern.journal"]
        self.expect("topic lantern.journal has no fixture", sp, desc, fx)
        sp, desc, fx = demo()
        fx["lantern.log"][1]["seq"] = 1
        self.expect("not a list of rows with rising seq numbers", sp, desc, fx)
        sp, desc, fx = demo()
        fx["lantern.status"] = []
        self.expect("fixture lantern.status is not an object", sp, desc, fx)

    def test_unknown_fields_in_the_source(self):
        text = (build.SPACES / "demo" / "space.toml").read_text(encoding="utf-8")
        bad = build.SPACES.parent / "_test_bad_space.toml"
        try:
            bad.write_text(text.replace('label = "Lantern lit"', 'label = "Lantern lit"\ncolour = "gold"'), "utf-8")
            with self.assertRaises(build.PagesError):
                build.documents(bad, SCHEMA)
        finally:
            bad.unlink()


EXAMPLE = build.ROOT / "examples" / "hello-space" / "space"


def run_quietly(argv):
    """build.run with its output kept: (status, what it printed to stdout and stderr)."""
    out, err = io.StringIO(), io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        status = build.run(argv)
    return status, out.getvalue() + err.getvalue()


def header_arrays(text):
    """The char arrays of a header --build wrote, decoded: {NAME: bytes}, each checked against its _LENGTH."""
    arrays = {}
    for name, body in re.findall(r"static const char (\w+)\[\d+\] = \{([^}]*)\};", text):
        data = bytes(int(b, 16) for b in re.findall(r"0x([0-9a-f]{2})", body))
        length = re.search(rf"#define {name}_LENGTH (\d+)u", text)
        assert length and int(length.group(1)) == len(data), name
        arrays[name] = data
    return arrays


class MinorFloor(unittest.TestCase):
    """D331: an older GraceUI ignores a field it does not know, so the lint refuses one newer than the page data's minor
    (--minor, D264), each named once, where first met, the newest first."""

    def found(self, sp, desc, fx):
        return [f for f in failures(sp, desc, fx) if "(D331, D264)" in f]

    def test_a_blocks_key_and_several(self):  # D499
        def lamps(sp):
            return page(sp, "demo.lamps")["tabs"][0]["sections"][0]["blocks"]

        form = {"kind": "form", "command": "keepers.hire", "submit": "Keep it", "key": "id",
                "fields": [{"id": "says", "label": "What it says", "max": 600, "prose": True}]}
        files = {"kind": "upload", "command": "keepers.import", "submit": "Add files", "key": "id", "several": True}
        sp, desc, fx = demo()
        lamps(sp).extend([form, files])
        self.assertEqual(failures(sp, desc, fx), [])
        sp["minor"] = 39
        without_previews(desc)  # the newest of all (D543)
        del page(sp, "demo.lamps")["tabs"][0]["sections"][0]["actions"]  # newer still (D502)
        del page(sp, "demo.watch")["sections"][1]["actions"]             # and newer yet (D506)
        del sp["finds"]                                                  # and newer (D508)
        del recalled(sp)["words"]                                        # and the newest (D511)
        found = self.found(sp, desc, fx)
        self.assertEqual(len(found), 2, found)  # each new field named once
        self.assertTrue(all("1.40" in f for f in found) and "key" in found[0] and "several" in found[1], found)
        for block, wrong in ((form, {"key": "says"}), (form, {"several": True}), (files, {"several": False})):
            sp, desc, fx = demo()
            lamps(sp).append({**block, **wrong})
            self.assertTrue(any("D499" in f for f in failures(sp, desc, fx)), wrong)
        sp, desc, fx = demo()
        next(b for sec in page(sp, "demo.keepers")["sections"] for b in sec["blocks"] if b["kind"] == "form")["key"] = "id"
        self.assertTrue(any("master list" in f and "D499" in f for f in failures(sp, desc, fx)))

    def test_an_action_that_asks_for_a_choice(self):  # D502, D503
        def glass(sp):
            return page(sp, "demo.lamps")["tabs"][0]["sections"][0]["actions"][0]

        for wrong in ({"choices_from": "lantern.lamp"}, {"choices_from": "lantern.nothing"}, {"choices_from": "settings"},
                      {"tone": "destructive", "confirm": "Really?"}, {"confirm": "Really?"}, {"opens": "demo.overview"},
                      {"key": "value"}, {"chosen": {"topic": "lantern.nothing", "member": "glass"}}):
            sp, desc, fx = demo()
            glass(sp).update(wrong)
            self.assertTrue(any("D502" in f for f in failures(sp, desc, fx)), wrong)
        sp, desc, fx = demo()
        next(t for t in sp["topics"] if t["id"] == "lantern.glasses")["private"] = True
        self.assertTrue(any("neither a family nor private" in f for f in failures(sp, desc, fx)))  # D535's review
        sp, desc, fx = demo()
        del glass(sp)["choices_from"]
        self.assertTrue(any("chosen says which" in f for f in failures(sp, desc, fx)))
        sp, desc, fx = demo()
        page(sp, "demo.overview")["actions"][0]["key"] = "id"  # a page with no list to choose from
        self.assertTrue(any("D503" in f for f in failures(sp, desc, fx)))
        # A row's: its chosen is a column, and it neither captures nor confirms.
        for more, good in (({}, True), ({"chosen": "watch"}, True), ({"capture": "key"}, False), ({"key": "value"}, False)):
            sp, desc, fx = demo()
            rows = next(b for sec in page(sp, "demo.keepers")["sections"] for b in sec["blocks"] if b.get("row_actions"))
            rows["row_actions"] = [{"id": "glass", "label": "Glass", "command": "lantern.glass", "key": "id",
                                    "tone": "secondary", "choices_from": "lantern.glasses", **more}]
            self.assertEqual(any("D502" in f for f in failures(sp, desc, fx)), not good, more)
        for choices in ([{"value": "", "label": "None"}], [{"value": "a", "label": "A"}, {"value": "a", "label": "B"}],
                        [{"value": "a"}], [{"value": "a", "label": "A", "note": "n" * 121}], "all"):
            sp, desc, fx = demo()
            fx["lantern.glasses"] = {"choices": choices}
            self.assertTrue(any("D502" in f for f in failures(sp, desc, fx)), choices)

    def test_an_action_that_moves_something_on_the_screen(self):  # D506
        def dial(sp):
            return next(s for s in page(sp, "demo.watch")["sections"] if s["id"] == "dial")["actions"][0]

        sp, desc, fx = demo()
        self.assertEqual(failures(sp, desc, fx), [])
        dial(sp)["place"].pop("shown_with")
        self.assertEqual(failures(sp, desc, fx), [])
        for wrong in ({"command": "lantern.trim"}, {"tone": "destructive", "confirm": "Really?"}, {"confirm": "Really?"},
                      {"opens": "demo.overview"}, {"choices_from": "lantern.glasses"},
                      {"place": {"x": "dial.x", "y": "dial.x"}}, {"place": {"x": "dial.x", "y": "dial.none"}},
                      {"place": {"x": "dial.shown", "y": "dial.y"}}, {"place": {"x": "lantern.brightness", "y": "dial.y"}},
                      {"place": {"x": "dial.x", "y": "dial.y", "shown_with": "dial.x"}}):
            sp, desc, fx = demo()
            dial(sp).update(wrong)
            self.assertTrue(any("D506" in f for f in failures(sp, desc, fx)), wrong)
        for key, wrong in (("effect", "next_launch"), ("max", None)):
            sp, desc, fx = demo()
            x = next(s for s in desc["settings"] if s["key"] == "dial.x")
            if wrong is None:
                del x[key]
            else:
                x[key] = wrong
            self.assertTrue(any("D506" in f for f in failures(sp, desc, fx)), key)
        sp, desc, fx = demo()
        sp["minor"] = 41
        self.assertTrue(any("place arrived in protocol 1.42" in f for f in self.found(sp, desc, fx)))

    def test_a_row_whose_words_are_changed(self):  # D511
        sp, desc, fx = demo()
        self.assertEqual(failures(sp, desc, fx), [])
        for wrong in ({"confirm": "Really?"}, {"tone": "destructive", "confirm": "Really?"}, {"key": "value"},
                      {"capture": "key"}, {"choices_from": "lantern.glasses"}):
            sp, desc, fx = demo()
            recalled(sp).update(wrong)
            self.assertTrue(any("D511" in f for f in failures(sp, desc, fx)), wrong)
        for wrong in ({"max": 0}, {"max": 1001}, {"label": ""}):
            sp, desc, fx = demo()
            recalled(sp)["words"].update(wrong)
            self.assertTrue(any("D511" in f for f in failures(sp, desc, fx)), wrong)
        sp, desc, fx = demo()
        sp["minor"] = 43
        self.assertTrue(any("words arrived in protocol 1.44" in f for f in self.found(sp, desc, fx)))

    def test_what_the_search_finds(self):  # D508
        def fails(sp, desc, fx):
            return [f for f in failures(sp, desc, fx) if "D508" in f]

        sp, desc, fx = demo()
        self.assertEqual(failures(sp, desc, fx), [])
        for wrong in ({"topic": "settings"}, {"topic": "lantern.nothing"}, {"topic": "lantern.lamp"},
                      {"topic": "lantern.readings"}, {"topic": "lantern.keepers"}, {"hint": ""}, {"hint": "x" * 49}):
            sp, desc, fx = demo()
            sp["finds"].update(wrong)
            self.assertTrue(fails(sp, desc, fx), wrong)
        good = {"id": "a", "label": "A", "page": "demo.lamps", "row": "old-crane"}
        for body, ok in (({"rows": []}, True), ({"rows": [good]}, True), ({"rows": [{**good, "also": ["b", "c"]}]}, True),
                         ({"rows": [{"id": "a", "label": "A", "page": "demo.watch"}]}, True), ({}, False),
                         ({"rows": [good, good]}, False), ({"rows": [{**good, "label": ""}]}, False),
                         ({"rows": [{**good, "page": "demo.nowhere"}]}, False), ({"rows": [{**good, "page": "demo.watch"}]}, False),
                         ({"rows": [{**good, "also": [""]}]}, False), ({"rows": [{**good, "secret": "x"}]}, False),
                         ({"rows": [{**good, "id": str(i)} for i in range(1001)]}, False)):
            sp, desc, fx = demo()
            fx["lantern.finds"] = body
            self.assertEqual(not fails(sp, desc, fx), ok, str(body)[:200])
        sp, desc, fx = demo()
        next(t for t in sp["topics"] if t["id"] == "lantern.finds")["private"] = True
        self.assertTrue(fails(sp, desc, fx))

    def test_a_files_own_name(self):  # D504
        def add(sp):
            return next(b for sec in page(sp, "demo.keepers")["sections"] for b in sec["blocks"] if b["kind"] == "upload")

        sp, desc, fx = demo()
        add(sp)["file_name"] = "name"
        self.assertEqual(failures(sp, desc, fx), [])
        sp["minor"] = 40
        self.assertTrue(any("file_name arrived in protocol 1.41" in f for f in self.found(sp, desc, fx)))
        sp, desc, fx = demo()
        next(b for sec in page(sp, "demo.keepers")["sections"] for b in sec["blocks"] if b["kind"] == "form")["file_name"] = "n"
        self.assertTrue(any("D504" in f for f in failures(sp, desc, fx)))

    def test_more_sensitive_commands_need_their_minor(self):  # D467, D500
        sp, desc, fx = demo()
        del sp["download_commands"]
        del page(sp, "demo.lamps")["tabs"][0]["sections"][0]["actions"]  # newer still (D502)
        del page(sp, "demo.watch")["sections"][1]["actions"]             # and newer yet (D506)
        del sp["finds"]                                                  # and newer (D508)
        del recalled(sp)["words"]                                        # and newer (D511)
        without_previews(desc)                                           # and the newest (D543)
        added = [f"devkit.part{i}" for i in range(24 - len(sp["sensitive_commands"]))]
        sp["commands"] += added
        sp["sensitive_commands"] += added
        self.assertEqual(failures(sp, desc, fx), [])
        sp["minor"] = 38
        self.assertEqual(self.found(sp, desc, fx), [
            "demo: sensitive_commands: 24 sensitive commands, more than 16, arrived in protocol 1.39, after this page "
            "data's minor 38; build with --minor 39 or more, or leave it out, so that an older GraceUI refuses the pages "
            "rather than lose it (D331, D264)"])
        more = [f"devkit.more{i}" for i in range(8)]
        sp["commands"] += more
        sp["sensitive_commands"] += more  # 32 at the most
        sp["minor"] = 39
        self.assertEqual(self.found(sp, desc, fx), [
            "demo: sensitive_commands: 32 sensitive commands, more than 24, arrived in protocol 1.40, after this page "
            "data's minor 39; build with --minor 40 or more, or leave it out, so that an older GraceUI refuses the pages "
            "rather than lose it (D331, D264)"])
        sp["minor"] = 40
        self.assertEqual(failures(sp, desc, fx), [])
        sp["sensitive_commands"].append("bell.hush")
        self.assertTrue(any("sensitive_commands" in f and "32" in f for f in failures(sp, desc, fx)))

    def test_the_demo_at_its_minor_and_below(self):
        sp, desc, fx = demo()
        self.assertEqual(self.found(sp, desc, fx), [])
        sp["minor"] = 23
        self.assertEqual(self.found(sp, desc, fx), [
            "demo: settings.settings[25].preview: preview arrived in protocol 1.45, after this page data's minor 23; build "
            "with --minor 45 or more, or leave it out, so that an older GraceUI refuses the pages rather than lose it "
            "(D331, D264)",
            "demo: pages[demo.folk].tabs[recalled].sections[recalled].blocks[1].row_actions[change].words: words arrived in "
            "protocol 1.44, after this page data's minor 23; build with --minor 44 or more, or leave it out, so that an "
            "older GraceUI refuses the pages rather than lose it (D331, D264)",
            "demo: finds: finds arrived in protocol 1.43, after this page data's minor 23; build with --minor 43 or more, "
            "or leave it out, so that an older GraceUI refuses the pages rather than lose it (D331, D264)",
            "demo: pages[demo.watch].sections[dial].actions[move_dial].place: place arrived in protocol 1.42, after this "
            "page data's minor 23; build with --minor 42 or more, or leave it out, so that an older GraceUI refuses the "
            "pages rather than lose it (D331, D264)",
            "demo: pages[demo.lamps].tabs[lamp].sections[burning].actions[glass].choices_from: choices_from arrived in "
            "protocol 1.41, after this page data's minor 23; build with --minor 41 or more, or leave it out, so that an "
            "older GraceUI refuses the pages rather than lose it (D331, D264)",
            "demo: pages[demo.lamps].tabs[lamp].sections[burning].actions[glass].chosen: chosen arrived in protocol 1.41, "
            "after this page data's minor 23; build with --minor 41 or more, or leave it out, so that an older GraceUI "
            "refuses the pages rather than lose it (D331, D264)",
            "demo: pages[demo.lamps].tabs[lamp].sections[burning].actions[glass].key: key arrived in protocol 1.41, after "
            "this page data's minor 23; build with --minor 41 or more, or leave it out, so that an older GraceUI refuses "
            "the pages rather than lose it (D331, D264)",
            "demo: download_commands: download_commands arrived in protocol 1.39, after this page data's minor 23; build "
            "with --minor 39 or more, or leave it out, so that an older GraceUI refuses the pages rather than lose it "
            "(D331, D264)",
            "demo: settings.settings[9].example: example arrived in protocol 1.38, after this page data's minor 23; build "
            "with --minor 38 or more, or leave it out, so that an older GraceUI refuses the pages rather than lose it "
            "(D331, D264)",
            "demo: pages[demo.keepers].sections[order].shown_with: shown_with arrived in protocol 1.37, after this page "
            "data's minor 23; build with --minor 37 or more, or leave it out, so that an older GraceUI refuses the pages "
            "rather than lose it (D331, D264)",
            "demo: settings[lantern.oil_grade].with: a picker on another's row arrived in protocol 1.37, after this page "
            "data's minor 23; build with --minor 37 or more, or leave it out, so that an older GraceUI refuses the pages "
            "rather than lose it (D331, D264)",
            "demo: pages[demo.folk].master.unscoped: unscoped arrived in protocol 1.36, after this page data's minor 23; "
            "build with --minor 36 or more, or leave it out, so that an older GraceUI refuses the pages rather than lose "
            "it (D331, D264)",
            "demo: topics[lantern.note].of: of arrived in protocol 1.36, after this page data's minor 23; build with "
            "--minor 36 or more, or leave it out, so that an older GraceUI refuses the pages rather than lose it (D331, "
            "D264)",
            "demo: pages[demo.watch].sections[roster].column: column arrived in protocol 1.35, after this page data's minor "
            "23; build with --minor 35 or more, or leave it out, so that an older GraceUI refuses the pages rather than "
            "lose it (D331, D264)",
            "demo: pages[demo.watch].sections[talk].blocks[1].component: component = \"transcript\" arrived in protocol "
            "1.35, after this page data's minor 23; build with --minor 35 or more, or leave it out, so that an older "
            "GraceUI refuses the pages rather than lose it (D331, D264)",
            "demo: settings.settings[16].with: with arrived in protocol 1.35, after this page data's minor "
            "23; build with --minor 35 or more, or leave it out, so that an older GraceUI refuses the pages rather than "
            "lose it (D331, D264)",
            "demo: pages[demo.handbook].master.group: group arrived in protocol 1.34, after this page data's minor 23; "
            "build with --minor 34 or more, or leave it out, so that an older GraceUI refuses the pages rather than "
            "lose it (D331, D264)",
            "demo: pages[demo.log].sections[signals].blocks[1].row_detail: row_detail arrived in protocol 1.33, "
            "after this page data's minor 23; build with --minor 33 or more, or leave it out, so that an older GraceUI "
            "refuses the pages rather than lose it (D331, D264)",
            "demo: pages[demo.year].sections[year].blocks[1].component: component = \"graph\" arrived in protocol "
            "1.28, after this page data's minor 23; build with --minor 28 or more, or leave it out, so that an older "
            "GraceUI refuses the pages rather than lose it (D331, D264)",
            "demo: graphs: graphs arrived in protocol 1.28, after this page data's minor 23; build with --minor 28 or "
            "more, or leave it out, so that an older GraceUI refuses the pages rather than lose it (D331, D264)",
            "demo: pages[demo.map].sections[isle].blocks[1].component: component = \"map\" arrived in protocol 1.24, "
            "after this page data's minor 23; build with --minor 24 or more, or leave it out, so that an older GraceUI "
            "refuses the pages rather than lose it (D331, D264)",
            "demo: maps: maps arrived in protocol 1.24, after this page data's minor 23; build with --minor 24 or more, "
            "or leave it out, so that an older GraceUI refuses the pages rather than lose it (D331, D264)"])

    def test_a_field_within_a_newer_one_is_not_named_again(self):
        sp, desc, fx = demo()
        sp["minor"] = 2
        found = "\n".join(self.found(sp, desc, fx))
        self.assertIn("sections[roster].actions: actions arrived in protocol 1.3", found)
        self.assertNotIn("confirm_after_ms", found)  # within the section's actions, of 1.3

    def test_what_a_field_alone_does_not_say(self):
        sp, desc, fx = demo()
        sp["minor"] = 15
        self.assertIn("demo: pages[demo.log].sections[log].blocks[1].filter_bar: filter_bar on a stream arrived in "
                      "protocol 1.16", "\n".join(self.found(sp, desc, fx)))
        sp["minor"] = 11
        self.assertIn("demo: pages[demo.log].sections[report].blocks[1].command: a report preview's command arrived "
                      "in protocol 1.12", "\n".join(self.found(sp, desc, fx)))
        sp, desc, fx = demo()
        sp["minor"] = 17
        roster = page(sp, "demo.keepers")["sections"][0]["blocks"][0]
        roster["filter_bar"]["filters"][0]["choices"] = [{"value": "North light", "label": "The north light"}]
        self.assertIn("demo: pages[demo.keepers].sections[roster].blocks[1].filter_bar.filters: a filter's own "
                      "choices on a bar not read a page at a time arrived in protocol 1.18",
                      "\n".join(self.found(sp, desc, fx)))

    def test_more_than_64_topics(self):
        for count, minor, named in ((64, 31, False), (65, 31, True), (128, 32, False)):
            with self.subTest(count=count, minor=minor):
                sp, desc, fx = demo()
                sp["minor"] = minor
                sp["topics"] += [{"id": f"lantern.more{i}", "shape": "state"} for i in range(len(sp["topics"]), count)]
                found = "\n".join(self.found(sp, desc, fx))
                self.assertEqual(f"topics: {count} topics, more than 64, arrived in protocol 1.32" in found, named)
        sp, desc, fx = demo()
        sp["topics"] += [{"id": f"lantern.more{i}", "shape": "state"} for i in range(len(sp["topics"]), 129)]
        self.assertTrue(any("topics" in f and "128" in f
                            for f in build.protocol.validate(SCHEMA, sp, "type.space_pages")))

    def test_the_settings_too(self):
        sp, desc, fx = demo()
        sp["minor"] = 7
        desc["settings"][0]["sensitive"] = True
        self.assertIn("demo: settings.settings[1].sensitive: sensitive arrived in protocol 1.8",
                      "\n".join(self.found(sp, desc, fx)))


class BuildOne(unittest.TestCase):  # D283: --build, a mod's space compiled
    def setUp(self):
        self.dir = pathlib.Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.dir)

    def copy_example(self):
        source = self.dir / "src"
        shutil.copytree(EXAMPLE, source)
        return source

    def test_the_example_builds_and_its_outputs_hold(self):
        out, header = self.dir / "space", self.dir / "hello_space_data.h"
        args = ["--build", str(EXAMPLE / "space.toml"), "--out", str(out), "--header", str(header)]
        status, printed = run_quietly(args)
        self.assertEqual(status, 0, printed)
        pages = json.loads((out / "pages.json").read_text(encoding="utf-8"))
        settings = json.loads((out / "settings.json").read_text(encoding="utf-8"))
        self.assertEqual(pages["space"], "hello-space")
        self.assertEqual(pages["minor"], SCHEMA["protocol"]["minor"])
        arrays = header_arrays(header.read_text(encoding="ascii"))
        self.assertEqual(set(arrays), {"HELLO_SPACE_PAGES", "HELLO_SPACE_SETTINGS"})
        self.assertEqual(json.loads(arrays["HELLO_SPACE_PAGES"]), pages)
        self.assertEqual(json.loads(arrays["HELLO_SPACE_SETTINGS"]), settings)
        self.assertTrue(all(b < 0x80 for b in arrays["HELLO_SPACE_PAGES"]))  # ASCII: no narrowing in a C++ char
        self.assertEqual(run_quietly(args + ["--check"])[0], 0)
        (out / "settings.json").write_text("{}\n", encoding="utf-8")
        status, printed = run_quietly(args + ["--check"])
        self.assertEqual(status, 1)
        self.assertIn("settings.json is not what", printed)

    def test_the_minor_named(self):
        out = self.dir / "space"
        base = ["--build", str(EXAMPLE / "space.toml"), "--out", str(out)]
        self.assertEqual(run_quietly(base + ["--minor", "22"])[0], 0)
        self.assertEqual(json.loads((out / "pages.json").read_text(encoding="utf-8"))["minor"], 22)
        # Its category's icon arrived in 1.22: below, an older GraceUI would take the pages and lose it (D331).
        status, printed = run_quietly(base + ["--minor", "21"])
        self.assertEqual(status, 1)
        self.assertIn("categories[hello].icon: icon arrived in protocol 1.22, after this page data's minor 21; build "
                      "with --minor 22 or more", printed)
        newest = SCHEMA["protocol"]["minor"]
        for minor in (newest + 1, -1):
            status, printed = run_quietly(base + ["--minor", str(minor)])
            self.assertEqual(status, 1)
            self.assertIn(f"0 to {newest}", printed)

    def test_a_builtin_space_is_not_a_mods(self):
        status, printed = run_quietly(["--build", str(build.SPACES / "demo" / "space.toml"), "--out", str(self.dir)])
        self.assertEqual(status, 1)
        self.assertIn("one of GraceUI's own", printed)

    def test_its_fixtures_are_linted_and_a_failure_writes_nothing(self):
        source = self.copy_example()
        fixtures = json.loads((source / "topics.json").read_text(encoding="utf-8"))
        del fixtures["hello.log"]
        (source / "topics.json").write_text(json.dumps(fixtures), encoding="utf-8")
        out = self.dir / "space"
        status, printed = run_quietly(["--build", str(source / "space.toml"), "--out", str(out)])
        self.assertEqual(status, 1)
        self.assertIn("hello.log", printed)
        self.assertFalse(out.exists())

    def test_the_lints_rules_hold(self):
        source = self.copy_example()
        text = (source / "space.toml").read_text(encoding="utf-8")
        (source / "space.toml").write_text(text.replace('command = "hello.add"', 'command = "hello.double"'), "utf-8")
        status, printed = run_quietly(["--build", str(source / "space.toml"), "--out", str(self.dir / "space")])
        self.assertEqual(status, 1)
        self.assertIn("hello.double", printed)

    def test_lint_takes_a_source_with_no_fixtures(self):
        # As a mod's author runs it: every built-in space, which between them have all a space may have, by its source alone.
        sources = sorted(str(p) for p in build.SPACES.glob("*/space.toml"))
        self.assertGreaterEqual(len(sources), 2)
        status, printed = run_quietly(["--lint", *sources])
        self.assertEqual(status, 0, printed)
        # What the search finds is still held to its rules there (D508).
        source = self.dir / "space.toml"
        text = (build.SPACES / "demo" / "space.toml").read_text(encoding="utf-8")
        source.write_text(text.replace('finds = { topic = "lantern.finds"', 'finds = { topic = "lantern.lamp"'), "utf-8")
        status, printed = run_quietly(["--lint", str(source)])
        self.assertEqual(status, 1)
        self.assertIn("D508", printed)

    def test_its_options_go_together(self):
        for argv in (["--build", str(EXAMPLE / "space.toml")], ["--out", str(self.dir)], ["--minor", "3"],
                     ["--build", str(EXAMPLE / "space.toml"), "--out", str(self.dir), "--lint", "x.toml"],
                     ["--build", ""], ["--build", "", "--out", str(self.dir)], ["--out", ""], ["--header", ""]):
            with self.assertRaises(SystemExit, msg=argv):  # never the built-in spaces' outputs rewritten instead
                run_quietly(argv)

    def test_a_header_name_never_starts_with_a_digit(self):
        self.assertEqual(build.c_name("hello-space"), "HELLO_SPACE")
        self.assertEqual(build.c_name("3d-map"), "SPACE_3D_MAP")
        source = self.copy_example()
        text = (source / "space.toml").read_text(encoding="utf-8")
        (source / "space.toml").write_text(text.replace('id = "hello-space"', 'id = "3d-map"'), "utf-8")
        header = self.dir / "map.h"
        status, printed = run_quietly(["--build", str(source / "space.toml"), "--out", str(self.dir / "space"),
                                       "--header", str(header)])
        self.assertEqual(status, 0, printed)
        self.assertEqual(set(header_arrays(header.read_text(encoding="ascii"))), {"SPACE_3D_MAP_PAGES",
                                                                                  "SPACE_3D_MAP_SETTINGS"})
        self.assertIn("#ifndef SPACE_3D_MAP_SPACE_DATA_H", header.read_text(encoding="ascii"))

    def test_a_source_not_in_utf8_is_an_error_not_a_traceback(self):
        source = self.copy_example()
        (source / "topics.json").write_bytes(b'{"hello.status": "\xff"}')
        status, printed = run_quietly(["--build", str(source / "space.toml"), "--out", str(self.dir / "space")])
        self.assertEqual(status, 1)
        self.assertIn("pages:", printed)


if __name__ == "__main__":
    unittest.main()
