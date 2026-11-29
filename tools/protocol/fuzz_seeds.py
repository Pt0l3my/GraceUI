#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""tools/protocol/fuzz_seeds.py: what grace_frame_fuzz starts from (BUILD.md).

  --seeds DIR   writes the golden frames (src/grace-protocol/tests/golden/frames.jsonl), one a file, into DIR
  --dict        writes src/grace-protocol/fuzz/frame.dict from protocol.toml: every message kind, field name, command
                name and enum value, quoted as a JSON string, so that the fuzzer reaches every kind of frame sooner
  --check       fails if frame.dict is not what --dict would write (CTest: protocol_fuzz_dict)
  --space-seeds DIR
                writes grace_registration_fuzz's seeds into DIR (D292): each space folder of the repository's own
                (fixtures/demo, fixtures/graceui, grace-dev's tidepool) as the fuzzer reads one, its page data, a NUL,
                its settings description, a NUL and its topics, the space's id made the fuzzer's own ("fuzz"); it
                prints each seed's size, and warns of one past -max_len=65536 with the -max_len to pass
  --from FOLDER with --space-seeds: a space folder to seed from instead (pages.json, settings.json and topics.json if
                any, as check:space reads one), such as a mod's own; repeat it for several

The standard library only; run with python3 -I.
"""
import argparse
import json
import pathlib
import sys
import tomllib

ROOT = pathlib.Path(__file__).resolve().parents[2]
SCHEMA = ROOT / "src" / "grace-protocol" / "protocol.toml"
GOLDEN = ROOT / "src" / "grace-protocol" / "tests" / "golden" / "frames.jsonl"
DICT = ROOT / "src" / "grace-protocol" / "fuzz" / "frame.dict"
SPACES = [ROOT / "fixtures" / "demo", ROOT / "fixtures" / "graceui", ROOT / "tools" / "grace-dev" / "tests" / "tidepool"]

HEADER = (
    "# frame.dict: grace_frame_fuzz's words (BUILD.md), written by tools/protocol/fuzz_seeds.py --dict from\n"
    "# src/grace-protocol/protocol.toml: every message kind, field name, command name and enum value, each quoted as a\n"
    "# JSON string. Never edit it; CTest's protocol_fuzz_dict fails when it is stale.\n"
)


def words(schema: dict) -> list[str]:
    found: set[str] = set(schema.get("messages", {})) | set(schema.get("commands", {}))
    for group in ("messages", "types", "commands"):
        for entry in schema.get(group, {}).values():
            for field in entry.get("fields", []):
                found.add(field["name"])
    for enum in schema.get("enums", {}).values():
        found.update(enum.get("values", []))
    found.update(("v", "t", "space", "id", "topic", "body", "rev", "ok", "error"))  # the envelope's own
    return sorted(w for w in found if isinstance(w, str) and w)


def dictionary() -> str:
    with SCHEMA.open("rb") as f:
        schema = tomllib.load(f)
    lines = ['"\\"%s\\""' % w.replace("\\", "\\\\").replace('"', '\\"') for w in words(schema)]
    return HEADER + "\n".join(lines) + "\n"


def seeds(folder: pathlib.Path) -> int:
    folder.mkdir(parents=True, exist_ok=True)
    count = 0
    for line in GOLDEN.read_text(encoding="utf-8").splitlines():
        if not line.strip():
            continue
        entry = json.loads(line)
        frame = entry["frame"]
        (folder / f"golden-{count:03d}.json").write_text(frame if isinstance(frame, str) else json.dumps(frame),
                                                        encoding="utf-8")
        count += 1
    return count


MAX_LEN = 65536  # BUILD.md's -max_len for grace_registration_fuzz: libFuzzer cuts a longer seed without a word


def space_seeds(folder: pathlib.Path, spaces: list[pathlib.Path]) -> int:
    """Writes the seeds and says each one's size; past MAX_LEN, it warns with the -max_len that keeps a seed whole."""
    folder.mkdir(parents=True, exist_ok=True)
    count = 0
    largest = 0
    for space in spaces:
        if not (space / "pages.json").is_file() or not (space / "settings.json").is_file():
            raise SystemExit(f"fuzz seeds: {space.name} holds no pages.json and settings.json")
        pages = json.loads((space / "pages.json").read_text(encoding="utf-8"))
        pages["space"] = "fuzz"  # the fuzzer registers as the mod "fuzz"; graceui is GraceUI's own id
        settings = (space / "settings.json").read_text(encoding="utf-8")
        topics = (space / "topics.json").read_text(encoding="utf-8") if (space / "topics.json").exists() else "{}"
        seed = json.dumps(pages) + "\0" + settings + "\0" + topics
        name = f"space-{count:02d}-{space.name}"
        (folder / name).write_text(seed, encoding="utf-8")
        size = len(seed.encode("utf-8"))
        largest = max(largest, size)
        print(f"fuzz seeds: {name}: {size} bytes")
        count += 1
    if largest > MAX_LEN:
        wanted = MAX_LEN
        while wanted < largest:
            wanted *= 2
        print(f"fuzz seeds: warning: the largest seed is {largest} bytes, past -max_len={MAX_LEN}, which would cut it: "
              f"run the fuzzer with -max_len={wanted}, and with -timeout=120 for a space this large (BUILD.md)",
              file=sys.stderr)
    return count


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--seeds", type=pathlib.Path, help="write the golden frames into this folder, one a file")
    parser.add_argument("--dict", action="store_true", help="write src/grace-protocol/fuzz/frame.dict")
    parser.add_argument("--check", action="store_true", help="fail if frame.dict is stale")
    parser.add_argument("--space-seeds", type=pathlib.Path, help="write grace_registration_fuzz's seeds into this folder")
    parser.add_argument("--from", dest="sources", type=pathlib.Path, action="append",
                        help="with --space-seeds: a space folder to seed from instead of the repository's own")
    args = parser.parse_args()
    if args.seeds is not None:
        print(f"fuzz seeds: wrote {seeds(args.seeds)} golden frames")
    if args.dict:
        DICT.write_text(dictionary(), encoding="utf-8")
        print(f"fuzz seeds: wrote {DICT.relative_to(ROOT)}")
    if args.check:
        if not DICT.exists() or DICT.read_text(encoding="utf-8") != dictionary():
            print("fuzz seeds: src/grace-protocol/fuzz/frame.dict is stale: run tools/protocol/fuzz_seeds.py --dict",
                  file=sys.stderr)
            return 1
        print("fuzz seeds: frame.dict is current")
    if args.sources and args.space_seeds is None:
        parser.error("--from needs --space-seeds")
    if args.space_seeds is not None:
        print(f"fuzz seeds: wrote {space_seeds(args.space_seeds, args.sources or SPACES)} spaces")
    if args.seeds is None and not args.dict and not args.check and args.space_seeds is None:
        parser.print_help()
    return 0


if __name__ == "__main__":
    sys.exit(main())
