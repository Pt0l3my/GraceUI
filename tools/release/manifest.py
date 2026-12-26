# SPDX-License-Identifier: MIT
"""Writes and checks GraceUI's version file, graceui.toml (DESIGN §2.7, D52, D83).

    python3 -I tools/release/manifest.py write FOLDER [--released YYYY-MM-DD]
    python3 -I tools/release/manifest.py check FOLDER
    python3 -I tools/release/manifest.py zip FOLDER OUT.zip [--with FILE ...]

`write` lists every file of a GraceUI folder (FOLDER is the `GraceUI` folder as it will be installed: graceui.dll,
web/, fonts/ and the text files) with its size and SHA-256, under GraceUI's version (CMakeLists.txt), the ABI's major
and minor (graceui.h), the bridge protocol's MAJOR.MINOR and caps (protocol.toml) and the release date. It leaves out
graceui.toml itself and `user/`, which GraceUI writes at run time and no release carries (D84). `check` reads a
folder's graceui.toml and fails if a file is missing, extra, or of another size or hash, as EldenNet's release job and
launcher check it (§2.7). `zip` packs a folder for a player: the whole of it, under `GraceUI/`, with the files named
after --with beside it. It refuses a folder that `check` finds fault with, or that lacks what every package has, its fonts
and its web pages: a player who replaced theirs with one that came without its fonts had no menu (D484).

The file keeps to the strict subset grace-serve reads (files.h): one `key = value` a line, basic strings with no
escape, plain integers, one-line arrays and inline tables. A name that would need an escape, or that is not segments
of A-Z a-z 0-9 and "-._~" joined by '/', fails the write: such a file has no place in a release.
"""
import argparse
import datetime
import hashlib
import os
import pathlib
import re
import sys
import tomllib
import zipfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
CMAKE = ROOT / "CMakeLists.txt"
HEADER = ROOT / "src" / "grace-abi" / "include" / "graceui.h"
PROTOCOL = ROOT / "src" / "grace-protocol" / "protocol.toml"
NAME = "graceui.toml"
SKIPPED = ("user",)  # D84: written at run time, in no release

SEGMENT = re.compile(r"[A-Za-z0-9\-_~][A-Za-z0-9\-._~]*")
VERSION = re.compile(r"\d+\.\d+\.\d+")
DATE = re.compile(r"\d{4}-\d{2}-\d{2}")
HEX64 = re.compile(r"[0-9a-f]{64}")
MAX_NAME = 255
MAX_FILES = 512
# grace-serve's own limits and served types (src/grace-serve/include/grace/serve/files.h, io/files.cpp's
# content_type_of): since D348 the server and the host refuse a whole list over one name or file they would not take,
# so a release never carries one (D349). test_manifest.py reads them from the C++ and fails when the two part.
MAX_MANIFEST = 65536
MAX_WEB_FILE = 16 << 20
MAX_WEB_TOTAL = 64 << 20
SERVED_TYPES = ("html", "js", "mjs", "css", "json", "map", "txt", "svg", "png", "webp", "ico", "woff2")


# What a package for a player is never without (D484), whatever its graceui.toml lists.
FONTS = ("Cinzel-Bold.ttf", "Cinzel-OFL.txt", "Cinzel-Regular.ttf", "EBGaramond-Italic.ttf", "EBGaramond-Medium.ttf",
         "EBGaramond-OFL.txt", "EBGaramond-Regular.ttf", "EBGaramond-SemiBold.ttf", "NotoSans-Regular.ttf",
         "NotoSans-SemiBold.ttf", "NotoSansMono-Regular.ttf", "OFL.txt")  # cmake/fonts.cmake's, which a test compares
WHOLE = ("graceui.dll", "LICENSE.txt", "NOTICE.txt", *(f"fonts/{name}" for name in FONTS), "web/index.html",
         "web/licences.txt")


class ManifestError(Exception):
    pass


def lacking(names):
    """What a package is never without and `names`, the folder's files, lack: WHOLE, and in web/assets/ each font once
    more, as the browser view's build cuts it and names it by its content (D341, D494)."""
    names = set(names)
    faces = [name[:-len(".ttf")] for name in FONTS if name.endswith(".ttf")]
    return [name for name in WHOLE if name not in names] + [
        f"web/assets/{face}-*.woff2" for face in faces
        if not any(re.fullmatch(rf"web/assets/{face}-[A-Za-z0-9_-]{{8}}\.woff2", name) for name in names)]


def graceui_version():
    m = re.search(r"project\(GraceUI VERSION (\d+\.\d+\.\d+)\b", CMAKE.read_text(encoding="utf-8"))
    if not m:
        raise ManifestError("CMakeLists.txt names no project(GraceUI VERSION x.y.z)")
    return m.group(1)


def abi_version():
    text = HEADER.read_text(encoding="utf-8")
    m = re.search(r"#define GRACEUI_ABI1_MINOR (\d+)u", text)
    if not m:
        raise ManifestError("graceui.h defines no GRACEUI_ABI1_MINOR")
    return [1, int(m.group(1))]


def protocol_version():
    with PROTOCOL.open("rb") as f:
        schema = tomllib.load(f)
    p = schema["protocol"]
    caps = schema.get("caps", [])
    for cap in caps:
        if not re.fullmatch(r"[a-z0-9._\-]{1,64}", cap):
            raise ManifestError(f"protocol.toml: cap {cap!r} is not an id")
    return [int(p["major"]), int(p["minor"])], sorted(caps)


def check_name(name):
    if len(name.encode("utf-8")) > MAX_NAME:
        raise ManifestError(f"{name}: longer than {MAX_NAME} bytes")
    for segment in name.split("/"):
        if not SEGMENT.fullmatch(segment):
            raise ManifestError(f"{name}: a name a release may not carry (segments of A-Z a-z 0-9 and -._~, "
                                "none starting with '.')")
    served = name[len("web/"):] if name.startswith("web/") else name
    if served == "api" or served.startswith("api/"):
        raise ManifestError(f"{name}: a name a release may not carry (the server's own api/ path)")


def check_served(files):
    """The list as grace-serve takes it (D348, D349): its web files of a type the server serves, each within 16 MiB and
    all within 64 MiB, and at most MAX_FILES entries. `files` holds (name, size, ...)."""
    if len(files) > MAX_FILES:
        raise ManifestError(f"{len(files)} files, more than {MAX_FILES}")
    total = 0
    for name, size, *_ in files:
        if not name.startswith("web/"):
            continue
        last = name.rsplit("/", 1)[-1]
        extension = last.rsplit(".", 1)[-1] if "." in last[1:] else ""
        if extension not in SERVED_TYPES:
            raise ManifestError(f"{name}: a type the server does not serve ({', '.join(SERVED_TYPES)})")
        if size > MAX_WEB_FILE:
            raise ManifestError(f"{name}: {size} bytes, more than the server takes for one web file ({MAX_WEB_FILE})")
        total += size
        if total > MAX_WEB_TOTAL:
            raise ManifestError(f"the web files come to more than the server takes in all ({MAX_WEB_TOTAL} bytes)")


def listing(folder):
    """Every file of the folder as (name, size, sha256), sorted by name; links and other kinds fail."""
    out = []
    for dirpath, dirnames, filenames in os.walk(folder, followlinks=False):
        rel_dir = pathlib.Path(dirpath).relative_to(folder)
        if rel_dir == pathlib.Path("."):
            dirnames[:] = [d for d in dirnames if d not in SKIPPED]
        for d in dirnames:
            if (pathlib.Path(dirpath) / d).is_symlink():
                raise ManifestError(f"{(rel_dir / d).as_posix()}: a link, which a release may not carry")
        for f in filenames:
            path = pathlib.Path(dirpath) / f
            name = (rel_dir / f).as_posix()
            if name == NAME:
                continue
            if path.is_symlink() or not path.is_file():
                raise ManifestError(f"{name}: not a plain file")
            check_name(name)
            data = path.read_bytes()
            out.append((name, len(data), hashlib.sha256(data).hexdigest()))
    out.sort()
    check_served(out)
    return out


def render(version, abi, protocol, caps, released, files):
    def array(items):
        return "[" + ", ".join(f'"{i}"' if isinstance(i, str) else str(i) for i in items) + "]"

    lines = [
        "# GraceUI's version file (DESIGN §2.7, D52): written by tools/release/manifest.py; do not edit.",
        f'graceui = "{version}"',
        f"abi = {array(abi)}",
        f"protocol = {array(protocol)}",
        f"caps = {array(caps)}",
        f'released = "{released}"',
        "",
        "[files]",
    ]
    lines += [f'"{name}" = {{ size = {size}, sha256 = "{digest}" }}' for name, size, digest in files]
    return "\n".join(lines) + "\n"


def write(folder, released):
    folder = pathlib.Path(folder)
    if not folder.is_dir():
        raise ManifestError(f"{folder}: not a folder")
    try:
        if not DATE.fullmatch(released):
            raise ValueError
        datetime.date.fromisoformat(released)
    except ValueError:
        raise ManifestError(f"{released}: not a date as YYYY-MM-DD") from None
    files = listing(folder)
    if not any(name == "graceui.dll" for name, _, _ in files):
        raise ManifestError("the folder holds no graceui.dll")
    protocol, caps = protocol_version()
    text = render(graceui_version(), abi_version(), protocol, caps, released, files)
    if len(text.encode("utf-8")) > MAX_MANIFEST:
        raise ManifestError(f"{NAME} would be more than the {MAX_MANIFEST} bytes grace-serve reads")
    (folder / NAME).write_text(text, encoding="utf-8", newline="\n")
    return text


def read(folder):
    with (pathlib.Path(folder) / NAME).open("rb") as f:
        manifest = tomllib.load(f)
    for key, kind in (("graceui", str), ("abi", list), ("protocol", list), ("caps", list), ("released", str),
                      ("files", dict)):
        if not isinstance(manifest.get(key), kind):
            raise ManifestError(f"{NAME}: {key} missing or not a {kind.__name__}")
    if not VERSION.fullmatch(manifest["graceui"]):
        raise ManifestError(f"{NAME}: graceui is not x.y.z")
    for name, entry in manifest["files"].items():
        check_name(name)
        if set(entry) != {"size", "sha256"} or not isinstance(entry["size"], int) \
                or not isinstance(entry["sha256"], str) or not HEX64.fullmatch(entry["sha256"]):
            raise ManifestError(f"{NAME}: {name}: wants exactly size and a lowercase SHA-256")
    check_served([(name, entry["size"]) for name, entry in manifest["files"].items()])
    return manifest


def check(folder):
    """The differences between the folder and its graceui.toml, as lines; empty when they agree."""
    manifest = read(folder)
    listed = {name: (e["size"], e["sha256"]) for name, e in manifest["files"].items()}
    present = {name: (size, digest) for name, size, digest in listing(pathlib.Path(folder))}
    out = []
    for name in sorted(listed.keys() - present.keys()):
        out.append(f"{name}: listed, missing")
    for name in sorted(present.keys() - listed.keys()):
        out.append(f"{name}: present, not listed")
    for name in sorted(listed.keys() & present.keys()):
        if listed[name][0] != present[name][0]:
            out.append(f"{name}: {present[name][0]} bytes, listed {listed[name][0]}")
        elif listed[name][1] != present[name][1]:
            out.append(f"{name}: its SHA-256 differs from the listed one")
    return out


def pack(folder, out, beside=()):
    """Writes a player's package of the whole folder; answers its names. Refuses a folder that is not whole, or a file to
    go beside it that is not there; a package that was there before stays until the new one is finished."""
    folder, out = pathlib.Path(folder), pathlib.Path(out)
    problems = check(folder)
    present = [name for name, _, _ in listing(folder)]
    problems += [f"{name}: a package is never without it" for name in lacking(present)]
    if problems:
        raise ManifestError("the folder is not whole: " + "; ".join(problems))
    beside = [pathlib.Path(path) for path in beside]
    if missing := [path.name for path in beside if not path.is_file()]:
        raise ManifestError("not there to go beside the folder: " + ", ".join(missing))
    names = []
    unfinished = out.with_name(out.name + ".partial")
    try:
        with zipfile.ZipFile(unfinished, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
            for path in beside:
                z.write(path, path.name)
                names.append(path.name)
            for name in sorted([*present, NAME]):
                z.write(folder / name, f"GraceUI/{name}")
                names.append(f"GraceUI/{name}")
        unfinished.replace(out)
    finally:
        unfinished.unlink(missing_ok=True)
    return names


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = parser.add_subparsers(dest="command", required=True)
    w = sub.add_parser("write")
    w.add_argument("folder")
    w.add_argument("--released", default=None, help="the release date, YYYY-MM-DD (default: SOURCE_DATE_EPOCH's, "
                   "else today's, in UTC)")
    c = sub.add_parser("check")
    c.add_argument("folder")
    p = sub.add_parser("zip")
    p.add_argument("folder")
    p.add_argument("out")
    p.add_argument("--with", dest="beside", nargs="*", default=[], help="files to lie beside the folder, a read-me say")
    args = parser.parse_args(argv)
    try:
        if args.command == "zip":
            names = pack(args.folder, args.out, args.beside)
            print(f"manifest: packed {len(names)} files, the whole folder")
            return 0
        if args.command == "write":
            released = args.released
            if released is None:
                epoch = os.environ.get("SOURCE_DATE_EPOCH")
                when = datetime.datetime.fromtimestamp(int(epoch), datetime.UTC) if epoch else \
                    datetime.datetime.now(datetime.UTC)
                released = when.date().isoformat()
            text = write(args.folder, released)
            print(f"manifest: wrote {NAME}, {text.count(' sha256 = ')} files")
            return 0
        problems = check(args.folder)
        for p in problems:
            print(f"manifest: {p}", file=sys.stderr)
        print(f"manifest: {'ok' if not problems else f'{len(problems)} difference(s)'}")
        return 0 if not problems else 1
    except (ManifestError, OSError, tomllib.TOMLDecodeError) as e:
        print(f"manifest: {e}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
