#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Reads grace-spike.dll's reports from the in-game spikes S0-E and S4 (D175) and applies their pass rules.

Each report is one run's graceui-spike.jsonl: JSON Lines, kind "graceui_spike", schema 1, in a closed vocabulary
(numbers, fixed words and our own labels). Give the files, or the folders that hold them (each run's folder, or the
spikes folder above them). For each run it prints every rule's result and the run's verdict, as EldenNet's
spike-report does: a run passes when every rule it needs passes, is incomplete when one is not measured, and fails
otherwise. A rule marked optional (a pad, the Steam overlay, the Steam floating keyboard, Proton: "if you have one")
never makes a run incomplete. What only the owner can see is folded in with --by-hand RULE=yes|no. Every run's files
(the report, GraceUI's log beside it and the faults' modules) are scanned for anything personal (U8): a hit fails the
run, named by its kind, file and line, never by its text.

  python3 -I tools/grace-spike/report.py SPIKES_FOLDER [--by-hand movement=yes] [--json]

Exit status 0 when no run failed (passed or incomplete), 1 when one did, 2 for a file it cannot read.
"""
import argparse
import ipaddress
import json
import pathlib
import re
import sys

REPORT = "graceui_spike"
SCHEMA = 1
FILE = "graceui-spike.jsonl"
TYPING_MS = 60000
# GraceUI's init thread's steps (D220), as GraceUI_Test_InitStep names them.
INIT_STEPS = {1: "its fonts", 2: "waiting for the game's window", 3: "binding Direct3D",
              4: "reading the hook targets from a swap chain of its own", 5: "finding the input targets",
              6: "the install", 7: "done"}
# How far GraceUI's first frames got (D230), as GraceUI_Test_FrameStep names them.
FRAME_STEPS = {1: "a Present through GraceUI's detour", 2: "the game's swap chain bound", 3: "the present queue found",
               4: "the atlas asked of GraceUI's thread", 5: "the atlas baked",
               6: "the renderer's objects made on the game's device", 7: "Dear ImGui's backends begun",
               8: "the atlas's upload submitted", 9: "the atlas on the GPU", 10: "GraceUI's first frame submitted",
               11: "the game's Present returned after it"}
ATLAS_LIMIT = 4096  # DESIGN §3.16: within 4096 x 4096 at 4K or 150%
# U4 (DESIGN §1.4, D338): the menu open, GraceUI's own work on the present thread at p99, on a PC and on a Steam Deck;
# judged over a state line's newest frames that drew the menu, once it holds this many.
MENU_BUDGET_US = 800
DECK_BUDGET_US = 1500
MENU_FRAMES_LEAST = 300
# §8's first frames after F5 (D342): no frame of an opening over 1.5 times the menu's budget, on a PC or a Steam Deck.
OPENING_FACTOR = 1.5
# U4 with the menu closed (D340): GraceUI's own work at p99 over the frames that drew a mod's panel, all together.
PANEL_BUDGET_US = 1000
RECEIVED_SLACK = 2  # characters typed as a test ends, discarded with its holder before its panel took them (D176)
HAND_RULES = ("movement", "steam_overlay", "steam_keyboard", "proton", "hdr_menu", "folder_notice", "window_pad")
# The window test's ways out (G46): by its own X or by Escape, the ones the player is asked to try.
WINDOW_CLOSES = ("close_button", "escape")
# DXGI's formats a game's swap chain may have (D322), by their numbers.
FORMATS = {28: "R8G8B8A8_UNORM", 87: "B8G8R8A8_UNORM", 24: "R10G10B10A2_UNORM", 10: "R16G16B16A16_FLOAT"}

# What may never be in a run's files (U8; PV3, PV6, PV7, and EldenNet's PV1 to PV8): each kind, by its shape. A hit is
# reported by its kind, file and line, never by its text, so that the report repeats nothing it found.
LOG = "graceui-log.txt"
FAULTS = "graceui-faults.txt"
PERSONAL = (
    ("a path", re.compile(r"(?<![A-Za-z0-9])[A-Za-z]:[\\/]|\\\\[^\\\s]+\\|(?<![A-Za-z0-9])/(?:home|Users)/[^/\s]+",
                          re.IGNORECASE)),
    ("a user's folder", re.compile(r"\\Users\\|\\Documents and Settings\\|\bAppData\b", re.IGNORECASE)),
    ("an e-mail address", re.compile(r"[A-Za-z0-9._%+-]+@[A-Za-z0-9-]+(?:\.[A-Za-z0-9-]+)*\.[A-Za-z]{2,}")),
    ("a SteamID", re.compile(r"(?<!\d)7656119\d{10}(?!\d)")),
    ("a key", re.compile(r"\bsk-[A-Za-z0-9_-]{16,}|\bBearer\s+[A-Za-z0-9._~+/-]{16,}|\bapi[_-]?key\s*[:=]\s*\S{8,}",
                         re.IGNORECASE)),
)
# Not inside a longer run of numbers and dots, though a sentence's full stop may follow (D348).
ADDRESS = re.compile(r"(?<![\d.])(\d{1,3}(?:\.\d{1,3}){3})(?!\d|\.\d)")
# An IPv6 address's shape (D346): two to seven colons between groups of up to four hex digits, with a digit in it, so
# that a C++ name such as "grace::host" or a time such as 12:34:56 is no candidate (the parse turns those away too).
ADDRESS6 = re.compile(r"(?<![0-9A-Za-z:])((?:[0-9A-Fa-f]{0,4}:){2,7}[0-9A-Fa-f]{0,4})(?![0-9A-Za-z:])")
# Four numbers after "v" or "version" are a version, not an address (a library's "v1.2.3.4").
VERSION_BEFORE = re.compile(r"(?:\bv|\bversion[\s:=]*)$", re.IGNORECASE)

PASSED, FAILED, NOT_MEASURED = "passed", "failed", "not_measured"


class ReportError(Exception):
    pass


def read_lines(path):
    lines = []
    for number, text in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if not text.strip():
            continue
        try:
            line = json.loads(text)
        except json.JSONDecodeError as error:
            # A crash may cut the last line short; any other bad line is a bad report.
            if number == len(path.read_text(encoding="utf-8").splitlines()):
                break
            raise ReportError(f"{path.name} line {number}: not JSON ({error.msg})") from None
        if not isinstance(line, dict) or line.get("report") != REPORT or line.get("schema") != SCHEMA:
            raise ReportError(f"{path.name} line {number}: not a {REPORT} line of schema {SCHEMA}")
        lines.append(line)
    return lines


def of(lines, kind):
    return [line for line in lines if line.get("k") == kind]


def rule(name, result, detail, optional=False):
    return {"rule": name, "result": result, "detail": detail, "optional": optional}


def order_of(header, states):
    if header.get("eldennet_at_find") == "present":
        return "eldennet_first"
    if any(state.get("eldennet") == "present" for state in states):
        return "graceui_first"
    return "graceui_alone"


def common_rules(header, states):
    rules = []
    connected = header.get("connect") == "ok" and header.get("build") == "test"
    rules.append(rule("connected", PASSED if connected else FAILED,
                      f"GraceUI {header.get('found', 'absent')}, connect {header.get('connect', 'absent')}, "
                      f"build {header.get('build', '?')}"))
    if not states:
        rules.append(rule("hooks_once", NOT_MEASURED, "no state line"))
        return rules
    last = states[-1]
    once = last.get("host") == "hooked" and last.get("install_runs") == 1 and last.get("init_threads", 0) <= 1
    # Where an init that never hooked stopped (D220): the step GraceUI's init thread reached, from a test build that has it.
    stopped = ""
    if not once and last.get("init_step", 0) in INIT_STEPS and last.get("init_step") != 7:
        stopped = f"; its init stopped at step {last['init_step']}, {INIT_STEPS[last['init_step']]}"
    rules.append(rule("hooks_once", PASSED if once else FAILED,
                      f"host {last.get('host')}, {last.get('hooks')} hooks from {last.get('install_runs')} install "
                      f"run(s), {last.get('init_threads')} init thread(s){stopped}"))
    drawn = max(state.get("frames_drawn", 0) for state in states)
    off = any(state.get("render_off", 0) for state in states)
    # Where GraceUI's first frames stopped (D230), from a test build that has the step, when the run ended before them.
    step = last.get("frame_step", 0)
    first = f"; its first frames stopped at step {step}, {FRAME_STEPS[step]}" if step in FRAME_STEPS and step != 11 else ""
    rules.append(rule("drawing", PASSED if drawn > 0 and not off else FAILED,
                      f"{drawn} frames drawn, render {'OFF' if off else 'on'}, Present's prologue "
                      f"{last.get('prologue')}{first}"))
    warm = [state for state in states if state.get("frames_drawn", 0) > 0]
    if warm:
        grew = warm[-1].get("allocations", 0) - warm[0].get("allocations", 0)
        refused = last.get("lists_refused", 0)
        rules.append(rule("no_leak", PASSED if grew == 0 and refused == 0 else FAILED,
                          f"{grew} allocations on the present thread after warm-up, {refused} lists refused; "
                          f"handles {warm[0].get('handles')} to {last.get('handles')}, private "
                          f"{warm[0].get('private_kb')} to {last.get('private_kb')} KB (shown, not judged)"))
    else:
        rules.append(rule("no_leak", NOT_MEASURED, "nothing drawn"))
    rules.append(buffers_rule(states))
    return rules


def buffers_rule(states):
    """The back buffer's formats and the display's colour spaces a run saw, in order, and the path GraceUI drew each
    by (D322): never judged, since it is what the run is to find out. A 10-bit buffer on a display that is not in HDR
    is named, since GraceUI then draws directly unless ui.hdr is on."""
    seen = []
    for state in states:
        if "buffer_format" not in state or not state.get("buffer_format"):
            continue
        key = (state["buffer_format"], state.get("display"), state.get("hdr"))
        if not seen or seen[-1] != key:
            seen.append(key)
    if not seen:
        return rule("buffers", NOT_MEASURED, "no bound swap chain's format recorded (a test build before 0.2.99?)",
                    optional=True)
    parts = []
    for fmt, display, path in seen:
        name = FORMATS.get(fmt, f"format {fmt}")
        note = "; a 10-bit buffer on a display not in HDR" if fmt == 24 and display != "hdr10" else ""
        parts.append(f"{name} on a display {display}, drawn {path}{note}")
    return rule("buffers", PASSED, "; then ".join(parts), optional=True)


def s0e_rules(spike, header, states, hand):
    rules = []
    order = order_of(header, states)
    if spike == "s0e":
        connected = any(state.get("consumers", 0) >= 2 for state in states) and order != "graceui_alone"
        rules.append(rule("eldennet_connected", PASSED if connected else FAILED,
                          f"order {order}, at most {max((s.get('consumers', 0) for s in states), default=0)} mods "
                          f"connected"))
    else:
        rules.append(rule("alone", PASSED if order == "graceui_alone" else FAILED, f"order {order}"))
    standin = [state for state in states if state.get("standin") not in (None, "absent")]
    if standin:
        rising = standin[-1].get("standin_presents", 0) > standin[0].get("standin_presents", 0)
        drawn = standin[-1].get("frames_drawn", 0) > standin[0].get("frames_drawn", 0)
        ok = standin[-1].get("standin") == "patched" and rising and drawn
        rules.append(rule("beside_standin", PASSED if ok else FAILED,
                          f"the stand-in {standin[-1].get('standin')}, its Present "
                          f"{'called' if rising else 'NOT CALLED'}, GraceUI {'drawing' if drawn else 'NOT DRAWING'}"))
    else:
        rules.append(rule("beside_standin", NOT_MEASURED, "the stand-in was not loaded", optional=True))
    rules.append(hand_rule("steam_overlay", hand, f"the Steam overlay {header.get('steam_overlay', 'absent')}",
                           optional=True))
    rules.append(menu_cost_rule(states))
    rules.append(panel_cost_rule(states))
    rules.append(menu_opening_rule(header, states))
    rules.append(hand_rule("hdr_menu", hand, "with the game's HDR on, the menu and notices read as in SDR, neither "
                           "glaring nor washed out", optional=True))
    rules.append(hand_rule("folder_notice", hand, "with NOTICE.txt renamed (run C, U9, D335), GraceUI's notice and its "
                           "Compatibility page named it, and said nothing once it was back", optional=True))
    return rules


def s4_rules(header, states, typings, hand, windows=()):
    rules = []
    full = [t for t in typings if t.get("end") == "released" and t.get("held_ms", 0) >= TYPING_MS]
    if full:
        rules.append(rule("typing_60s", PASSED, f"held {full[0]['held_ms']} ms, {full[0].get('chars', 0)} characters"))
    elif typings:
        early = typings[-1]
        rules.append(rule("typing_60s", NOT_MEASURED,
                          f"ended '{early.get('end')}' after {early.get('held_ms')} ms (target "
                          f"{early.get('target_ms')} ms)"))
    else:
        rules.append(rule("typing_60s", NOT_MEASURED, "no typing test"))
    if typings:
        passed = [sum(t.get("passed", [0] * 5)[i] for t in typings) for i in range(5)]
        leaked = passed[0] + passed[2] + passed[3] + passed[4]
        rules.append(rule("nothing_passed", PASSED if leaked == 0 else FAILED,
                          f"while held: {passed[0]} presses, {passed[2]} characters, {passed[3]} mouse, {passed[4]} "
                          f"raw input passed to the game; {passed[1]} releases of presses the game saw begin"))
        masked = [sum(t.get("masked_held", [0] * 3)[i] for t in typings) for i in range(3)]
        rules.append(rule("pad_masked", PASSED if masked[2] > 0 else NOT_MEASURED,
                          f"XInput reads masked while held: {masked[2]} (DirectInput: {masked[0]} keyboard, "
                          f"{masked[1]} mouse)", optional=True))
    else:
        rules.append(rule("nothing_passed", NOT_MEASURED, "no typing test"))
    rules.append(received_rule(typings))
    rules.append(hand_rule("movement", hand, "EldenNet's recording measures it once EldenNet's start is ready (S10.1.m)"))
    scaled = [state for state in states if state.get("ui_scale_x100", 0) >= 150]
    if scaled:
        largest = max(max(state.get("atlas", [0, 0])) for state in scaled)
        rules.append(rule("atlas_150", PASSED if largest <= ATLAS_LIMIT else FAILED,
                          f"atlas side at ui.scale 1.5 or more: {largest} (limit {ATLAS_LIMIT})", optional=True))
    else:
        rules.append(rule("atlas_150", NOT_MEASURED, "ui.scale never reached 1.5", optional=True))
    rules.append(hand_rule("steam_keyboard", hand, "the Steam floating keyboard", optional=True))
    rules.append(hand_rule("proton", hand, "Proton", optional=True))
    rules.append(exit_paths_rule(header, states))
    rules.append(panel_cost_rule(states))
    rules.append(menu_opening_rule(header, states))
    rules += window_rules(header, windows, hand)
    return rules


def window_rules(header, windows, hand):
    """The window test (G46, from GraceUI 0.2.129): the observer's window in GraceUI's desktop, opened on F8 in run B.
    It passes once the player has moved it, resized it, pressed its button and closed it by its X or Escape, with
    nothing reaching the game while it was open and the window always inside GraceUI's area; either of those last two
    failing fails it. A test build without windows does not measure it, and it then never makes a run incomplete. The
    windowed layout and the pad are optional; the pad is judged by hand."""
    if header.get("windows") != "yes":
        return [rule("window_test", NOT_MEASURED, "a test build without windows (before GraceUI 0.2.129)",
                     optional=True)]
    rules = []
    if not windows:
        rules.append(rule("window_test", NOT_MEASURED, "no window test (F8 in run B)"))
    else:
        passed = [sum(w.get("passed", [0] * 5)[i] for w in windows) for i in range(5)]
        leaked = passed[0] + passed[2] + passed[3] + passed[4]
        outside = sum(w.get("outside", 0) for w in windows)
        moves = sum(w.get("moves", 0) for w in windows)
        resizes = sum(w.get("resizes", 0) for w in windows)
        clicks = sum(w.get("clicks", 0) for w in windows)
        presses = sum(w.get("received", [0, 0, 0])[0] for w in windows)
        ends = [w.get("end", "none") for w in windows]
        detail = (f"{len(windows)} opening(s): moved at {moves} look(s), resized {resizes} time(s), its button pressed "
                  f"{clicks} time(s) ({presses} pointer presses in it), closed by {', '.join(ends)}; while it was open "
                  f"{passed[0]} presses, {passed[2]} characters, {passed[3]} mouse and {passed[4]} raw input passed to "
                  f"the game; outside GraceUI's area at {outside} look(s)")
        missing = [what for what, done in (("moved", moves > 0), ("resized", resizes > 0),
                                           ("its button pressed", clicks > 0),
                                           ("closed by its X or Escape", any(e in WINDOW_CLOSES for e in ends)))
                   if not done]
        if leaked > 0 or outside > 0:
            rules.append(rule("window_test", FAILED, detail))
        elif missing:
            rules.append(rule("window_test", NOT_MEASURED, f"{detail}; not yet: {', '.join(missing)}"))
        else:
            rules.append(rule("window_test", PASSED, detail))
    windowed = [w for w in windows if w.get("windowed_seen") == "yes"]
    rules.append(rule("window_windowed", PASSED if windowed else NOT_MEASURED,
                      f"the window open in the windowed menu (Layout in game: Windowed) in {len(windowed)} opening(s)",
                      optional=True))
    rules.append(hand_rule("window_pad", hand, "with a pad, View with RB or LB moved the focus between the menu and "
                           "the window, and with Pad pointer on the left stick moved the pointer and A pressed the "
                           "window's button", optional=True))
    return rules


def received_rule(typings):
    """What the observer's own panel received through its holder's events (GraceUI 0.2.1, D176), beside what GraceUI's
    own Dear ImGui counted, and whether it heard its holder end as GraceUI recorded it."""
    with_events = [t for t in typings if "received" in t]
    if not with_events:
        return rule("panel_received", NOT_MEASURED, "no typing test with its holder's events (before GraceUI 0.2.1)",
                    optional=True)
    got = [sum(t.get("received", [0] * 4)[i] for t in with_events) for i in range(4)]
    counted = sum(t.get("chars", 0) for t in with_events)
    dropped = sum(t.get("dropped", 0) for t in with_events)
    fed = sum(t.get("imgui_chars", 0) for t in with_events)
    ends = [f"{t.get('end_event')} (GraceUI: {t.get('end')})" for t in with_events]
    detail = (f"its panel received {got[0]} characters, {got[1]} keys, {got[2]} pointer and {got[3]} pad events "
              f"({dropped} dropped: its own polling), and its Dear ImGui took {fed} characters from feed; GraceUI's "
              f"own Dear ImGui counted {counted} characters; its end heard as {', '.join(ends)}")
    slack = RECEIVED_SLACK * len(with_events)
    lost = got[0] + slack < counted or fed + slack < got[0]
    misheard = any(t.get("end_event") != t.get("end") for t in with_events)
    if lost or misheard:
        return rule("panel_received", FAILED, detail)
    if counted == 0 and got[0] == 0:
        return rule("panel_received", NOT_MEASURED, detail)
    return rule("panel_received", PASSED, detail)


def hand_rule(name, hand, what, optional=False):
    if name not in hand:
        return rule(name, NOT_MEASURED, f"by hand: {what}", optional=optional)
    return rule(name, PASSED if hand[name] else FAILED, f"by hand: {what}: {'yes' if hand[name] else 'no'}",
                optional=optional)


def personal_in(text):
    """Each kind of personal datum in a text, with the lines it is on (1-based): a path, a user's folder, an e-mail
    address, a SteamID, a key, or an IPv4 or IPv6 address that is not loopback's or the unspecified one."""
    found = {}
    for number, words in enumerate(text.splitlines(), start=1):
        kinds = [kind for kind, shape in PERSONAL if shape.search(words)]
        if network_address_in(words):
            kinds.append("a network address")
        for kind in kinds:
            found.setdefault(kind, []).append(number)
    return found


def network_address_in(words):
    """Whether a line holds an IPv4 or IPv6 address other than loopback's or the unspecified one (D346: IPv6 too, and
    a version's four numbers are not an address)."""
    for match in ADDRESS.finditer(words):
        if VERSION_BEFORE.search(words[max(0, match.start() - 12):match.start()]):
            continue
        try:
            address = ipaddress.IPv4Address(match.group(1))
        except ValueError:
            continue  # not an address: a number with four parts over 255
        if not address.is_loopback and not address.is_unspecified:
            return True
    for candidate in ADDRESS6.findall(words):
        if not any(c.isdigit() for c in candidate):
            continue
        try:
            address = ipaddress.IPv6Address(candidate)
        except ValueError:
            continue
        if not address.is_loopback and not address.is_unspecified:
            return True
    return False


# The ways out in the order the observer writes each kind's closes (GRACEUI_TEST_CLOSED_* from 1, D339).
WAYS_OUT = ("released", "menu_key", "danger", "loading", "focus_lost", "no_render", "fault", "player", "page_key")


def exit_paths_rule(header, states):
    """U3 in game (D339): run B's step 8 closes the menu by its key and by Esc twice, lets an Alt+Tab end its hold while
    it stays open (D233: the close routine runs, reason focus_lost, and the menu takes input again on the return), and
    ends the typing test by the player's exit twice (the menu key twice within 2 s, then Escape held 1 s); nothing a
    holder takes reaches the game meanwhile. Optional: a run without the step, or a test build before 0.2.118, leaves it
    unmeasured, as does a run without the Alt+Tab, unless on a Steam Deck, which has none."""
    if tuple(header.get("graceui", [0, 0, 0])) < (0, 2, 118) or not states or "menu_closes" not in states[-1]:
        return rule("exit_paths", NOT_MEASURED, "no close counts (a test build before 0.2.118)", optional=True)
    last = states[-1]
    menu = dict(zip(WAYS_OUT, last.get("menu_closes", [])))
    panel = dict(zip(WAYS_OUT, last.get("panel_closes", [])))
    # What a holder takes and the game must not see (D346): presses, characters, mouse and raw input; releases of
    # presses the game saw begin are its own, as nothing_passed counts them.
    counts = last.get("passed", [0] * 5)
    passed = counts[0] + counts[2] + counts[3] + counts[4]
    deck = any(s.get("steam_deck") == "yes" for s in states)
    detail = (f"the menu closed {menu.get('menu_key', 0)} times by its key, {menu.get('released', 0)} by Esc, and let "
              f"go {menu.get('focus_lost', 0)} times at an Alt+Tab; the typing test ended {panel.get('player', 0)} "
              f"times by the player's exit; {passed} inputs reached the game while a holder held ({counts[0]} "
              f"presses, {counts[2]} characters, {counts[3]} mouse, {counts[4]} raw)")
    if menu.get("menu_key", 0) == 0 and menu.get("released", 0) == 0 and panel.get("player", 0) == 0:
        return rule("exit_paths", NOT_MEASURED, f"step 8 not done: {detail}", optional=True)
    ok = menu.get("menu_key", 0) >= 1 and menu.get("released", 0) >= 1 and panel.get("player", 0) >= 2 and passed == 0
    if ok and menu.get("focus_lost", 0) == 0 and not deck:
        return rule("exit_paths", NOT_MEASURED, f"step 8's Alt+Tab not done: {detail}", optional=True)
    return rule("exit_paths", PASSED if ok else FAILED, detail, optional=True)


def menu_cost_rule(states):
    """U4 with the menu open (D338): the worst p99 of GraceUI's own work over the frames that drew the menu, on the
    state lines that hold at least MENU_FRAMES_LEAST of them, within 800 us, or 1500 us on a Steam Deck. Optional: a run
    whose menu was not open long enough (step 3 keeps it open for 20 s), or a test build before 0.2.117, leaves it
    unmeasured."""
    measured = [s for s in states if s.get("menu_cost_frames", 0) >= MENU_FRAMES_LEAST]
    if not measured:
        most = max((s.get("menu_cost_frames", 0) for s in states), default=0)
        why = ("no state line holds the menu's frames (a test build before 0.2.117)"
               if not any("menu_cost_frames" in s for s in states)
               else f"at most {most} frames drew the menu; {MENU_FRAMES_LEAST} are needed")
        return rule("menu_cost", NOT_MEASURED, why, optional=True)
    worst = max(measured, key=lambda s: s.get("menu_own_p99_us", 0))
    deck = any(s.get("steam_deck") == "yes" for s in states)
    budget = DECK_BUDGET_US if deck else MENU_BUDGET_US
    size = worst.get("buffer_size", [0, 0])
    p99 = worst.get("menu_own_p99_us", 0)
    return rule("menu_cost", PASSED if p99 <= budget else FAILED,
                f"GraceUI's own work with the menu drawn: p99 {p99} us, p50 {worst.get('menu_own_p50_us', 0)} us, over "
                f"{worst.get('menu_cost_frames', 0)} frames at {size[0]}x{size[1]}"
                f"{' on a Steam Deck' if deck else ''} (budget {budget} us, U4)", optional=True)


def menu_opening_rule(header, states):
    """§8's first frames after F5 (D342): GraceUI's own work at its worst over the first five frames of each opening of
    the menu, within 1.5 times the menu's budget (1200 us, or 2250 us on a Steam Deck). Optional: a run in which the
    menu never opened, or a test build before 0.2.121, leaves it unmeasured. The version is the header's: an older
    build's state lines carry the two fields as 0 (D346)."""
    if tuple(header.get("graceui", [0, 0, 0])) < (0, 2, 121) or not any("menu_openings" in s for s in states):
        return rule("menu_opening", NOT_MEASURED, "no count of the menu's openings (a test build before 0.2.121)",
                    optional=True)
    opened = [s for s in states if s.get("menu_openings", 0) >= 1]
    if not opened:
        return rule("menu_opening", NOT_MEASURED, "the menu never opened", optional=True)
    worst = max(s.get("menu_opening_max_us", 0) for s in opened)
    openings = max(s.get("menu_openings", 0) for s in opened)
    deck = any(s.get("steam_deck") == "yes" for s in states)
    budget = round(OPENING_FACTOR * (DECK_BUDGET_US if deck else MENU_BUDGET_US))
    return rule("menu_opening", PASSED if worst <= budget else FAILED,
                f"the menu's first frames after F5: GraceUI's own work at most {worst} us over {openings} openings"
                f"{' on a Steam Deck' if deck else ''} (budget {budget} us, 1.5 times the menu's, §8)", optional=True)


def panel_cost_rule(states):
    """U4 with the menu closed (D340): the worst p99 of GraceUI's own work over the frames that drew a mod's panel with
    the menu not drawn (EldenNet's F11 view in step 4 of A0 to A4, the typing test in run B), on the state lines that
    hold at least MENU_FRAMES_LEAST of them, within 1000 us, on a PC or a Steam Deck. Optional: a run whose panels were
    shown too briefly, or a test build before 0.2.119, leaves it unmeasured."""
    measured = [s for s in states if s.get("panel_cost_frames", 0) >= MENU_FRAMES_LEAST]
    if not measured:
        most = max((s.get("panel_cost_frames", 0) for s in states), default=0)
        why = ("no state line holds the panels' frames (a test build before 0.2.119)"
               if not any("panel_cost_frames" in s for s in states)
               else f"at most {most} frames drew a panel with the menu closed; {MENU_FRAMES_LEAST} are needed")
        return rule("panel_cost", NOT_MEASURED, why, optional=True)
    worst = max(measured, key=lambda s: s.get("panel_own_p99_us", 0))
    p99 = worst.get("panel_own_p99_us", 0)
    return rule("panel_cost", PASSED if p99 <= PANEL_BUDGET_US else FAILED,
                f"GraceUI's own work with panels drawn and the menu closed: p99 {p99} us, p50 "
                f"{worst.get('panel_own_p50_us', 0)} us, over {worst.get('panel_cost_frames', 0)} frames (budget "
                f"{PANEL_BUDGET_US} us, all panels together, U4)", optional=True)


def privacy_rule(folder):
    """U8 over a run's files (its report, GraceUI's log the observer copied beside it, and the faults' modules): fails
    on any personal datum, by kind, file and line. Needed once the log is there; with no log (a test build before
    0.2.27, D230) it is not measured, and does not make the run incomplete."""
    hits = []
    scanned = []
    for name in (FILE, LOG, FAULTS):
        path = folder / name
        if not path.is_file():
            continue
        scanned.append(name)
        for kind, lines in personal_in(path.read_text(encoding="utf-8", errors="replace")).items():
            shown = ", ".join(str(n) for n in lines[:5]) + (f" and {len(lines) - 5} more" if len(lines) > 5 else "")
            hits.append(f"{kind} in {name} (line {shown})")
    has_log = LOG in scanned
    if hits:
        return rule("nothing_personal", FAILED, "; ".join(hits), optional=not has_log)
    if not has_log:
        return rule("nothing_personal", NOT_MEASURED, f"no {LOG} beside the report; {', '.join(scanned)} clean",
                    optional=True)
    return rule("nothing_personal", PASSED, f"{', '.join(scanned)}: no path, user's folder, e-mail address, SteamID, "
                                            "key or network address")


def judge(path, hand):
    lines = read_lines(path)
    headers = of(lines, "header")
    if not headers:
        raise ReportError(f"{path.name}: no header line")
    header = headers[0]
    states = of(lines, "state")
    spike = header.get("spike", "unknown")
    rules = common_rules(header, states)
    if spike in ("s0e", "s0e_alone"):
        rules += s0e_rules(spike, header, states, hand)
    elif spike == "s4":
        rules += s4_rules(header, states, of(lines, "typing"), hand, of(lines, "window"))
    rules.append(privacy_rule(path.parent))
    results = [r["result"] for r in rules]
    needed = [r["result"] for r in rules if not r["optional"]]
    verdict = FAILED if FAILED in results else "incomplete" if NOT_MEASURED in needed else PASSED
    # The faults the observer recorded (D231): listed, never judged, since a game's own first-chance faults are no
    # failure of a run; a run that fell has its last one among them. The modules' names are in graceui-faults.txt.
    faults = []
    for f in of(lines, "fault"):
        fault = {"code": f.get("code"), "access": f.get("access"), "null_target": f.get("null_target"),
                 "frame_step": f.get("frame_step"), "at": f.get("at", [])}
        if isinstance(f.get("heap_guard"), dict):  # D235: the guard's breach, its block and the code that made it
            guard = f["heap_guard"]
            fault["heap_guard"] = {"breach": guard.get("breach"), "size": guard.get("size"),
                                   "block": guard.get("block"), "made_at": guard.get("made_at", [])}
        faults.append(fault)
    return {"run": path.parent.name, "spike": spike, "verdict": verdict, "rules": rules, "faults": faults,
            "heap_guard": heap_guard_of(states), "window": window_of(states), "stalls": stalls_of(states)}


def stalls_of(states):
    """The input detours' longest calls and the game's longest gaps between DirectInput reads (D239), at the run's
    last state line, with the times of the state lines at which a call over 8 ms or a gap over 100 ms was first
    counted; None from a build without them. Listed, never judged: a loading screen makes long gaps too."""
    seen = [s for s in states if isinstance(s.get("stall_max_us"), list) and isinstance(s.get("poll_gaps"), list)]
    if not seen:
        return None
    last = seen[-1]
    over = [s.get("stalls_over", [0] * 6) for s in seen]
    gaps = [s["poll_gaps"] for s in seen]
    slow_at = [seen[i].get("t") for i in range(1, len(seen)) if sum(over[i][3:6]) > sum(over[i - 1][3:6])]
    gap_at = [seen[i].get("t") for i in range(1, len(seen)) if gaps[i][2] + gaps[i][3] > gaps[i - 1][2] + gaps[i - 1][3]]
    return {"max_us": dict(zip(("window", "dinput", "xinput"), last["stall_max_us"])),
            "over_2ms": dict(zip(("window", "dinput", "xinput"), last.get("stalls_over", [0] * 6)[0:3])),
            "over_8ms": dict(zip(("window", "dinput", "xinput"), last.get("stalls_over", [0] * 6)[3:6])),
            "gap_max_ms": {"keyboard": last["poll_gaps"][0], "mouse": last["poll_gaps"][1]},
            "gaps_over_100ms": {"keyboard": last["poll_gaps"][2], "mouse": last["poll_gaps"][3]},
            "guard_in_detour_us": last.get("guard_in_detour_us", 0),
            "heap_check_max_us": (last.get("heap_check_us") or [0, 0])[1],
            "slow_calls_at": slow_at, "long_gaps_at": gap_at}


def window_of(states):
    """The game's window across the run (D238), from a build that reports it, else None: the state lines on which it
    was not the foreground window or had no keyboard focus (with their times), its focus messages and the presses that
    reached the game while no one held input, at the last state line. Listed, never judged."""
    seen = [s for s in states if isinstance(s.get("window_focus"), list) and len(s["window_focus"]) == 7]
    if not seen:
        return None
    last = seen[-1]
    downs = last.get("free_downs", [0, 0, 0, 0])
    return {"lines": len(seen),
            "not_foreground": [s.get("t") for s in seen if s["window_focus"][0] == 0],
            "no_focus": [s.get("t") for s in seen if s["window_focus"][2] == 0],
            "focus_gained": last["window_focus"][3], "focus_lost": last["window_focus"][4],
            "app_active": last["window_focus"][5], "app_inactive": last["window_focus"][6],
            "free_downs": {"dinput_keys": downs[0], "dinput_buttons": downs[1], "window_keys": downs[2],
                           "window_buttons": downs[3]}}


def heap_guard_of(states):
    """The heap guard's counts at the run's last state line that read them (D235), or None from a build without it.
    Listed, never judged: a breach ends the run, and its fault line says where."""
    for s in reversed(states):
        heap = s.get("heap")
        if isinstance(heap, list) and len(heap) == 6 and s.get("heap_read", 1) == 1:
            return {"live_blocks": heap[0], "live_bytes": heap[1], "kept": heap[2], "damaged": heap[3],
                    "checks": heap[4], "breaches": heap[5], "breach": s.get("heap_breach", "none")}
    return None


def reports_in(paths):
    found = []
    for given in paths:
        path = pathlib.Path(given)
        if path.is_dir():
            found += sorted(path.rglob(FILE))
        else:
            found.append(path)
    return found


def parse_hand(values):
    hand = {}
    for value in values or []:
        name, _, answer = value.partition("=")
        if name not in HAND_RULES or answer not in ("yes", "no"):
            raise ReportError(f"--by-hand takes {', '.join(HAND_RULES)} = yes or no, not {value!r}")
        hand[name] = answer == "yes"
    return hand


def run(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("paths", nargs="+", help="reports, or folders that hold them")
    parser.add_argument("--by-hand", action="append", metavar="RULE=yes|no", help="what the owner saw")
    parser.add_argument("--json", action="store_true", help="print the verdicts as JSON")
    args = parser.parse_args(argv)
    try:
        hand = parse_hand(args.by_hand)
        runs = [judge(path, hand) for path in reports_in(args.paths)]
    except (OSError, ReportError) as error:
        print(f"report: {error}", file=sys.stderr)
        return 2
    if not runs:
        print("report: no report found", file=sys.stderr)
        return 2
    if args.json:
        print(json.dumps({"report": "graceui_spike_verdicts", "schema": 1, "runs": runs}, indent=1))
    else:
        for verdict in runs:
            print(f"{verdict['run']} ({verdict['spike']}): {verdict['verdict']}")
            for r in verdict["rules"]:
                tag = " (if you have one)" if r["optional"] else ""
                print(f"  {r['rule']}: {r['result']}{tag}: {r['detail']}")
            guard = verdict["heap_guard"]
            if guard is not None:
                print(f"  heap guard (recorded, not judged): {guard['checks']} whole checks; at the last state line "
                      f"{guard['live_blocks']} live blocks ({guard['live_bytes']} bytes), {guard['kept']} kept after "
                      f"their free, {guard['damaged']} damaged; breach: {guard['breach']}")
            w = verdict["window"]
            if w is not None:
                def spans(times):
                    return f"{len(times)} (from t={times[0]} ms to t={times[-1]} ms)" if times else "0"
                print(f"  the game's window (recorded, not judged): of {w['lines']} state lines, not the foreground "
                      f"window on {spans(w['not_foreground'])}, without the keyboard's focus on {spans(w['no_focus'])}; "
                      f"focus lost {w['focus_lost']} and gained {w['focus_gained']} times, the game deactivated "
                      f"{w['app_inactive']} and activated {w['app_active']} times")
                d = w["free_downs"]
                print(f"  presses that reached the game with no holder: DirectInput {d['dinput_keys']} keys and "
                      f"{d['dinput_buttons']} buttons; window messages {d['window_keys']} keys and "
                      f"{d['window_buttons']} buttons")
            st = verdict["stalls"]
            if st is not None:
                m, o2, o8 = st["max_us"], st["over_2ms"], st["over_8ms"]
                print(f"  input detours (recorded, not judged): longest call {m['window']} us in the window filter, "
                      f"{m['dinput']} us in DirectInput's, {m['xinput']} us in XInput's; over 2 ms {o2['window']}, "
                      f"{o2['dinput']}, {o2['xinput']}; over 8 ms {o8['window']}, {o8['dinput']}, {o8['xinput']}"
                      f"{' (first counted at t=' + ', '.join(str(t) for t in st['slow_calls_at'][:5]) + ' ms)' if st['slow_calls_at'] else ''}")
                g, n = st["gap_max_ms"], st["gaps_over_100ms"]
                print(f"  the game's DirectInput reads: longest gap {g['keyboard']} ms (keyboard), {g['mouse']} ms "
                      f"(mouse); gaps over 100 ms: {n['keyboard']} and {n['mouse']}"
                      f"{' (counted at t=' + ', '.join(str(t) for t in st['long_gaps_at'][:8]) + ' ms)' if st['long_gaps_at'] else ''}; "
                      f"the heap guard's longest time in a detour {st['guard_in_detour_us']} us, its longest check "
                      f"{st['heap_check_max_us']} us")
            for f in verdict["faults"]:
                code = f["code"] if isinstance(f["code"], int) else 0
                print(f"  fault (recorded, not judged): {code:#x}, {f['access']}"
                      f"{' of the null page' if f['null_target'] else ''}, frame_step {f['frame_step']}, "
                      f"at {', '.join(str(a) for a in f['at'][:6])}")
                if "heap_guard" in f:
                    g = f["heap_guard"]
                    print(f"    heap guard: {g['breach']}, a block of {g['size']} bytes (block {g['block']}), "
                          f"made at {', '.join(str(a) for a in g['made_at'])}")
    return 1 if any(v["verdict"] == FAILED for v in runs) else 0


if __name__ == "__main__":
    sys.exit(run(sys.argv[1:]))
