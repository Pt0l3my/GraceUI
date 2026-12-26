# SPDX-License-Identifier: MIT
"""Tests of tools/release/reproduce.py (D489), without a build: which commit, whose folder, and what differs.

    python3 -I -m unittest discover -s tools/release
"""
import pathlib
import struct
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import manifest  # noqa: E402
import reproduce  # noqa: E402


def program(text=b"code", data=b"data"):
    """A Windows program as far as its section table goes, with two sections of 16 bytes."""
    head = bytearray(b"MZ".ljust(0x40, b"\0"))
    struct.pack_into("<I", head, 0x3C, 0x40)
    head += b"PE\0\0" + struct.pack("<HHIIIHH", 0x8664, 2, 0, 0, 0, 0, 0)
    first = len(head) + 80
    for i, name in enumerate((b".text", b".rdata")):
        head += name.ljust(8, b"\0") + struct.pack("<IIII", 16, 0, 16, first + 16 * i) + bytes(16)
    return bytes(head) + text.ljust(16, b"\0") + data.ljust(16, b"\0")


class Reproduce(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.at = pathlib.Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def folder(self, name, **changed):
        folder = self.at / name / "GraceUI"
        for path, data in {"graceui.dll": program(), "web/index.html": b"<!doctype html>", **changed}.items():
            (folder / path).parent.mkdir(parents=True, exist_ok=True)
            (folder / path).write_bytes(data)
        manifest.write(folder, "2026-12-26")
        return folder

    def test_two_folders_alike_and_apart(self):
        first = self.folder("a")
        self.assertEqual(reproduce.compare(first, self.folder("b")), [])
        words = reproduce.compare(first, self.folder("c", **{"graceui.dll": program(data=b"dbta")}))
        self.assertEqual(words[0], "graceui.dll: 1 bytes in .rdata")
        self.assertTrue(words[1].startswith("graceui.toml: "))  # its hash of the DLL
        words = reproduce.compare(first, self.folder("d", **{"web/index.html": b"<!doctype html>\n"}))
        self.assertIn("web/index.html: 15 bytes and 16", words)
        words = reproduce.compare(first, self.folder("e", **{"web/more.js": b"1"}))
        self.assertIn("web/more.js: in one of them alone", words)
        with self.assertRaises(reproduce.Refused):
            reproduce.compare(first, self.at)

    def test_a_place_that_is_somebody_elses_is_left_alone(self):
        place = self.at / "place"
        self.assertEqual(reproduce.empty_place(place), place)
        (place / "old").write_text("x", encoding="utf-8")
        reproduce.empty_place(place)
        self.assertEqual([p.name for p in place.iterdir()], [reproduce.MARK])
        other = self.at / "other"
        other.mkdir()
        (other / "kept").write_text("x", encoding="utf-8")
        with self.assertRaises(reproduce.Refused):
            reproduce.empty_place(other)
        self.assertTrue((other / "kept").is_file())
        (self.at / "link").symlink_to(place)
        with self.assertRaises(reproduce.Refused):
            reproduce.empty_place(self.at / "link")

    def test_a_commit_is_looked_up_by_any_of_its_names(self):
        def git(*words):
            who = ["-c", "user.name=T", "-c", "user.email=t@example.invalid"]
            subprocess.run(["git", "-C", str(self.at), *who, *words], check=True, capture_output=True)
        git("init", "-q")
        git("commit", "-q", "--allow-empty", "-m", "one")
        whole = reproduce.whole_commit("HEAD", self.at)
        self.assertEqual(len(whole), 40)
        self.assertEqual(reproduce.whole_commit(whole[:10], self.at), whole)
        # A commit no branch leads to any more: its files, whole, and none of what is not committed.
        (self.at / "folder").mkdir()
        (self.at / "folder" / "kept.txt").write_text("kept\n", encoding="utf-8")
        git("add", "folder")
        git("commit", "-q", "-m", "two")
        two = reproduce.whole_commit("HEAD", self.at)
        git("reset", "-q", "--hard", whole)
        (self.at / "loose.txt").write_text("loose\n", encoding="utf-8")
        reproduce.put_files(two, self.at / "source", self.at)
        found = [str(p.relative_to(self.at / "source")) for p in sorted((self.at / "source").rglob("*")) if p.is_file()]
        self.assertEqual(found, ["folder/kept.txt"])
        reproduce.name_commit(two, self.at)
        self.assertEqual((self.at / "COMMIT").read_text(encoding="ascii"), two + "\n")
        for name in ("no-such-branch", "--help"):
            with self.assertRaises(reproduce.Refused):
                reproduce.whole_commit(name, self.at)


if __name__ == "__main__":
    unittest.main()
