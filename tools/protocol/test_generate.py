# SPDX-License-Identifier: MIT
"""Tests of tools/protocol/generate.py (D159): the outputs current, and each check of the schema failing on a schema
seeded to break it.

    python3 -I -m unittest discover -s tools/protocol
"""
import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import generate  # noqa: E402


def schema():
    return generate.SCHEMA.read_text(encoding="utf-8")


# Every field of the page data and the settings description with no `since`, so from 1.0 (D331).
FIELDS_OF_1_0 = {
    "category": {"id", "name", "pages"},
    "choice": {"value", "label"},
    "page": {"id", "category", "name", "description", "help", "related", "increment", "tag", "actions", "tabs",
        "sections"},
    "page_action": {"id", "label", "command", "tone", "confirm"},
    "page_block": {"kind", "keys", "component", "topic", "props"},
    "page_help": {"purpose", "steps"},
    "page_section": {"id", "title", "description", "collapsed", "blocks", "advanced"},
    "page_tab": {"id", "name", "sections"},
    "setting": {"key", "type", "default", "min", "max", "step", "unit", "choices", "third", "label", "help",
        "synonyms", "home", "effect", "availability", "locked"},
    "settings_description": {"schema", "settings"},
    "settings_schema": {"number", "hash"},
    "space_pages": {"space", "name", "minor", "categories", "pages", "topics", "commands"},
    "topic_info": {"id", "shape", "ring"},
}


def page_types(data):
    """The types the page data and the settings description hold, theirs included."""
    found, stack = set(), ["space_pages", "settings_description"]
    while stack:
        name = stack.pop()
        if name not in found:
            found.add(name)
            for f in data["types"][name]["fields"]:
                kind = f["type"][5:] if f["type"].startswith("list.") else f["type"]
                if kind.startswith("type."):
                    stack.append(kind[5:])
    return found


class Outputs(unittest.TestCase):
    def test_outputs_are_current(self):
        for path, text in generate.outputs(generate.load()).items():
            self.assertEqual(path.read_text(encoding="utf-8"), text, path.name)

    def test_every_kind_in_every_output(self):
        data = generate.load()
        header, _ = generate.build_cpp(data)
        ts = generate.build_ts(data)
        for name in data["messages"]:
            self.assertIn(f"struct {generate.camel(name)} {{", header)
            self.assertIn(f'  t: "{name}";', ts)
        for name in data["commands"]:
            self.assertIn(f'"{name}": {generate.camel(name)}Args;', ts)


class Seeded(unittest.TestCase):
    def refused(self, old, new, words):
        text = schema()
        self.assertIn(old, text)
        with self.assertRaises(generate.SchemaError) as caught:
            generate.load(text.replace(old, new, 1))
        self.assertIn(words, str(caught.exception))

    def test_unknown_type(self):
        self.refused('{ name = "rev", type = "u64" }', '{ name = "rev", type = "u128" }', "unknown type")

    def test_unbounded_string(self):
        self.refused('{ name = "detail", type = "string", max = 256 }', '{ name = "detail", type = "string" }',
                     "needs max")

    def test_unbounded_list(self):
        self.refused('{ name = "caps", type = "list.id", max = 64 },\n  { name = "ticket"',
                     '{ name = "caps", type = "list.id" },\n  { name = "ticket"', "needs max items")

    def test_field_twice(self):
        self.refused('{ name = "topic", type = "id" },\n  { name = "rev"',
                     '{ name = "topic", type = "id" },\n  { name = "topic", type = "id" },\n  { name = "rev"', "twice")

    def test_envelope_field(self):
        self.refused('{ name = "reason", type = "enum.bye_reason" }',
                     '{ name = "reason", type = "enum.bye_reason" },\n  { name = "space", type = "id" }', "envelope")

    def test_unknown_enum(self):
        self.refused('type = "enum.bye_reason"', 'type = "enum.farewell"', "no enum named")

    def test_bad_direction(self):
        self.refused('[messages.bye]\nfrom = "grace"', '[messages.bye]\nfrom = "anyone"', "from is not one of")

    def test_since_a_minor_of_the_protocols(self):  # D331
        self.refused('{ name = "flow", type = "type.page_flow", optional = true, since = 23 }',
                     '{ name = "flow", type = "type.page_flow", optional = true, since = 99 }', "since is a minor")
        self.refused('since = { map = 24, graph = 28 }', 'since = { atlas = 24, graph = 28 }',
                     "since names a value of its")


class Since(unittest.TestCase):
    """D331: each field and enum value of the page data names the minor it arrived in, so that the page lint can refuse
    one newer than a space's floor."""

    def test_a_new_field_says_its_minor(self):
        data = generate.load()
        plain = {t: [f["name"] for f in data["types"][t]["fields"] if "since" not in f] for t in page_types(data)}
        self.assertEqual({t: set(n) for t, n in plain.items() if n}, FIELDS_OF_1_0,
                         "a field of the page data added since 1.0 names its minor with `since`")

    def test_newer_than(self):
        data = generate.load()
        pages = {"space": "s", "name": "S", "minor": 9, "topics": [{"id": "t", "shape": "state", "family": True}],
                 "commands": [], "categories": [{"id": "c", "name": "C", "pages": ["p"], "icon": "lamp"}],
                 "pages": [{"id": "p", "category": "c", "name": "P", "description": "D", "related": [],
                            "help": {"purpose": "x", "steps": []}, "flow": {"topic": "t", "command": "go"},
                            "sections": [{"id": "s1", "title": "T", "blocks": [{"kind": "document", "topic": "t"}]}]}]}
        self.assertEqual(generate.validate(data, pages, "type.space_pages"), [])
        found = generate.newer_than(data, pages, "type.space_pages", 9)
        self.assertEqual(sorted(found), [("categories[c].icon", "icon", 22),
                                         ("pages[p].flow", "flow", 23),
                                         ("pages[p].sections[s1].blocks[1].kind", 'kind = "document"', 12)])
        self.assertEqual(generate.newer_than(data, pages, "type.space_pages", 23), [])


if __name__ == "__main__":
    unittest.main()
