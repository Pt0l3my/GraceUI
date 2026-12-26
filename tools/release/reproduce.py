# SPDX-License-Identifier: MIT
"""Builds a release's GraceUI folder from a commit so that anybody gets the same bytes (D489). On Linux, with the tools
BUILD.md names, from anywhere in the checkout:

    python3 -I tools/release/reproduce.py build   [--commit REF] [--jobs N] [--place DIR]
    python3 -I tools/release/reproduce.py twice   [--commit REF] [--place DIR]
    python3 -I tools/release/reproduce.py compare FOLDER FOLDER

`build` prints the SHA-256 of each file of the folder it built, whose path stands on the last line. `twice` builds it
two times, the second with another number of jobs, and holds the two together. `compare` says which files of two
GraceUI folders differ, and in which part of a program.

A program holds a trace of where its sources lay (EldenNet's finding, its WHY 1916): Clang names the types of an unnamed
namespace after a hash of the source's path as it was given, and a PDB, whose hash every program carries, holds the paths
of its parts. So a release is built at one place whatever the PC, /tmp/graceui-release: the commit's files are put in
src there, xwin beside it points at the pinned SDK, COMMIT names the commit in one line (src has no .git to ask), and
the build is src/build-release. The browser view is built from its lock file. The release's date is the commit's, so
that graceui.toml is the same on another day.

Nothing is uploaded. The place is this script's own: it refuses one that it did not make, and empties its own first.
"""
import argparse
import hashlib
import os
import pathlib
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import manifest  # noqa: E402

ROOT = pathlib.Path(__file__).resolve().parents[2]
PLACE = "/tmp/graceui-release"  # the bytes follow it: a release is built nowhere else
MARK = "made-by-graceui-reproduce"
COMMIT = "COMMIT"
FLAGS = ("CFLAGS", "CXXFLAGS", "LDFLAGS", "CPPFLAGS")  # a PC's own would change the bytes


class Refused(Exception):
    """Why nothing is built or compared, in words."""


def whole_commit(name, repo=ROOT):
    """The commit's whole number, looked up once: a branch may move on while something is built."""
    found = subprocess.run(["git", "-C", str(repo), "rev-parse", "--verify", "--quiet", "--end-of-options",
                            name + "^{commit}"], capture_output=True, text=True, check=False)
    if found.returncode != 0:
        raise Refused(f"{name}: this checkout holds no such commit")
    return found.stdout.strip()


def empty_place(place):
    place = pathlib.Path(place)
    if os.path.lexists(place):
        if place.is_symlink() or not (place / MARK).is_file():
            raise Refused(f"{place} is there and is not this script's: move it away first")
        shutil.rmtree(place)
    place.mkdir(parents=True, mode=0o700)
    (place / MARK).touch()
    return place


def put_files(commit, source, repo=ROOT):
    """The commit's files, and nothing else of the checkout. Not a clone: one holds only what a branch of the checkout
    leads to, and a commit may be known by another name alone, such as origin/main."""
    with tempfile.TemporaryFile() as kept:
        done = subprocess.run(["git", "-C", str(repo), "archive", "--format=tar", commit], stdout=kept, check=False)
        if done.returncode != 0:
            raise Refused(f"git archive failed ({done.returncode})")
        kept.seek(0)
        with tarfile.open(fileobj=kept) as tar:
            tar.extractall(source, filter="data")


def name_commit(commit, place):
    (place / COMMIT).write_text(commit + "\n", encoding="ascii")


def run(command, log, cwd=None, env=None):
    with open(log, "ab") as out:
        done = subprocess.run([str(c) for c in command], cwd=cwd, env=env, stdout=out, stderr=subprocess.STDOUT,
                              check=False)
    if done.returncode != 0:
        raise Refused(f"{pathlib.Path(str(command[0])).name} failed ({done.returncode}): see {log}")


def build(commit="HEAD", jobs=0, place=PLACE):
    """The GraceUI folder of the commit, built at the place. What is not committed is no part of it."""
    sdk = pathlib.Path(os.environ.get("XWIN_ROOT") or pathlib.Path.home() / ".cache" / "xwin")
    if not (sdk / "crt").is_dir():
        raise Refused("XWIN_ROOT names no splat of the CRT and the SDK (BUILD.md)")
    commit = whole_commit(commit)
    place = empty_place(place)
    source, log = place / "src", place / "build.log"
    (place / "xwin").symlink_to(sdk.resolve())
    put_files(commit, source)
    name_commit(commit, place)
    made = subprocess.run(["git", "-C", str(ROOT), "show", "-s", "--format=%ct", commit], capture_output=True,
                          text=True, check=True).stdout.strip()
    env = {k: v for k, v in os.environ.items() if k not in FLAGS} | {"XWIN_ROOT": str(place / "xwin"),
                                                                    "SOURCE_DATE_EPOCH": made}
    web = source / "web"
    tree = source / "build-release"
    configure = ["cmake", "-S", source, "-B", tree, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
                 "-DGRACEUI_UNIT_TESTS=OFF", f"-DCMAKE_TOOLCHAIN_FILE={source / 'cmake' / 'clang-cl-xwin.cmake'}"]
    run(configure, log, None, env)  # it fetches the fonts, which the browser view's faces are cut from (D494)
    run(["npm", "ci", "--ignore-scripts", "--no-audit", "--no-fund"], log, web, env)
    run(["node", "tools/fonts.ts", tree / "bin" / "fonts"], log, web, env)
    run(["npm", "run", "build"], log, web, env)
    run([sys.executable, "-I", source / "tools" / "web" / "licences.py"], log, web, env)
    run(configure, log, None, env)  # once more, now that there is a browser view to lay in the folder
    run(["ninja", "-C", tree, *(["-j", jobs] if jobs else [])], log, None, env)
    folder = tree / "GraceUI"
    problems = manifest.check(folder) + [
        f"{name}: missing" for name in manifest.lacking(name for name, _, _ in manifest.listing(folder))]
    if problems:
        raise Refused("the folder built is not whole: " + "; ".join(problems))
    return folder


def files(folder):
    """The folder's files by name, graceui.toml among them."""
    folder = pathlib.Path(folder)
    if not (folder / manifest.NAME).is_file():
        raise Refused(f"{folder} is no GraceUI folder")
    return {name: folder / name for name in sorted([manifest.NAME, *(n for n, _, _ in manifest.listing(folder))])}


def sections(data):
    """A Windows program's parts as (name, first byte, bytes); none for any other file."""
    if len(data) < 0x40 or data[:2] != b"MZ":
        return []
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe:pe + 4] != b"PE\0\0":
        return []
    count, optional = struct.unpack_from("<H", data, pe + 6)[0], struct.unpack_from("<H", data, pe + 20)[0]
    out = []
    for i in range(count):
        at = pe + 24 + optional + 40 * i
        size, first = struct.unpack_from("<II", data, at + 16)
        out.append((data[at:at + 8].rstrip(b"\0").decode("ascii", "replace"), first, size))
    return out


def differs(a, b):
    """How two files differ, in words; "" where they are the same."""
    if a == b:
        return ""
    if len(a) != len(b):
        return f"{len(a)} bytes and {len(b)}"
    parts, found = sections(a), {}
    for i, (x, y) in enumerate(zip(a, b)):
        if x != y:
            name = next((n for n, first, size in parts if first <= i < first + size), "the header" if parts else "it")
            found[name] = found.get(name, 0) + 1
    return ", ".join(f"{n} bytes in {name}" for name, n in found.items())


def compare(first, second):
    """What is not the same in two GraceUI folders, as lines; none where they are."""
    a, b = files(first), files(second)
    out = [f"{name}: in one of them alone" for name in sorted(a.keys() ^ b.keys())]
    for name in sorted(a.keys() & b.keys()):
        if words := differs(a[name].read_bytes(), b[name].read_bytes()):
            out.append(f"{name}: {words}")
    return out


def tell(folder):
    for name, path in files(folder).items():
        print(f"{hashlib.sha256(path.read_bytes()).hexdigest()}  {name}")
    print(folder)


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = parser.add_subparsers(dest="command", required=True)
    for name in ("build", "twice"):
        p = sub.add_parser(name)
        p.add_argument("--commit", default="HEAD")
        p.add_argument("--place", default=PLACE, help="another place gives other bytes: for trying this script out")
        if name == "build":
            p.add_argument("--jobs", type=int, default=0)
    p = sub.add_parser("compare")
    p.add_argument("first")
    p.add_argument("second")
    a = parser.parse_args(argv)
    try:
        if a.command == "build":
            tell(build(a.commit, a.jobs, a.place))
            return 0
        if a.command == "compare":
            problems = compare(a.first, a.second)
        else:
            commit = whole_commit(a.commit)
            print(f"commit {commit}", flush=True)
            with tempfile.TemporaryDirectory() as kept:
                first = pathlib.Path(kept) / "GraceUI"
                shutil.copytree(build(commit, 0, a.place), first)
                second = build(commit, max(1, (os.cpu_count() or 2) - 1), a.place)
                tell(second)
                problems = compare(first, second)
        print("\n".join(problems) or "the same, byte for byte")
        return 1 if problems else 0
    except (Refused, manifest.ManifestError) as e:
        print(f"reproduce: {e}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
