# SPDX-License-Identifier: MIT
"""Tests for report.py, the spike reports' reader (D175), on invented reports."""
import contextlib
import io
import json
import pathlib
import tempfile
import unittest

import report


def line(kind, **keys):
    return {"report": "graceui_spike", "schema": 1, "t": 1000, "k": kind, **keys}


def header(spike, **keys):
    base = {"spike": spike, "graceui": [0, 2, 0], "abi_minor": 0, "found": "by_name", "build": "test",
            "eldennet_at_find": "absent", "steam_overlay": "absent", "standin": "absent", "connect": "ok",
            "typing_ms": 60000, "state_ms": 5000}
    base.update(keys)
    return line("header", **base)


def state(**keys):
    base = {"host": "hooked", "install_runs": 1, "init_threads": 1, "hooks": 7, "frames_drawn": 100, "render_off": 0,
            "allocations": 12, "lists_refused": 0, "consumers": 1, "eldennet": "absent", "standin": "absent",
            "standin_presents": 0, "atlas": [1024, 2048], "ui_scale_x100": 100, "handles": 900, "private_kb": 4000,
            "prologue": "plain"}
    base.update(keys)
    return line("state", **base)


def typing(**keys):
    base = {"started": 2000, "held_ms": 60050, "target_ms": 60000, "chars": 240, "end": "released",
            "passed": [0, 3, 0, 0, 0], "masked_held": [300, 200, 0]}
    base.update(keys)
    return line("typing", **base)


def window(**keys):
    base = {"held_ms": 30000, "layout": "full", "windowed_seen": "no", "end": "escape", "moves": 12, "resizes": 3,
            "size": [520, 260], "outside": 0, "focus": [2, 1], "received": [4, 1, 0], "clicks": 2,
            "passed": [0, 1, 0, 0, 0], "places": 1}
    base.update(keys)
    return line("window", **base)


class Reader(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.root = pathlib.Path(self.folder.name)

    def tearDown(self):
        self.folder.cleanup()

    def write(self, run, lines, tail=""):
        path = self.root / run / report.FILE
        path.parent.mkdir(parents=True)
        path.write_text("".join(json.dumps(item) + "\n" for item in lines) + tail, encoding="utf-8")
        return path

    def results(self, verdict):
        return {r["rule"]: r["result"] for r in verdict["rules"]}

    def test_s4_passes_with_the_owners_word_on_movement(self):
        path = self.write("s4-1", [header("s4"), state(frames_drawn=0), state(), typing(), state(frames_drawn=4000)])
        verdict = report.judge(path, {"movement": True})
        self.assertEqual(verdict["verdict"], "passed", verdict)
        self.assertEqual(self.results(verdict)["pad_masked"], "not_measured")  # no pad: optional

    def test_s4_without_movement_is_incomplete_never_failed(self):
        path = self.write("s4-1", [header("s4"), state(), typing(), state(frames_drawn=200)])
        verdict = report.judge(path, {})
        self.assertEqual(verdict["verdict"], "incomplete")
        self.assertEqual(self.results(verdict)["movement"], "not_measured")

    def test_a_key_that_reached_the_game_fails_s4(self):
        path = self.write("s4-1", [header("s4"), state(), typing(passed=[1, 0, 0, 0, 0]), state()])
        verdict = report.judge(path, {"movement": True})
        self.assertEqual(verdict["verdict"], "failed")
        self.assertEqual(self.results(verdict)["nothing_passed"], "failed")

    def test_a_typing_test_stopped_early_is_not_measured(self):
        path = self.write("s4-1", [header("s4"), state(), typing(end="player", held_ms=20000), state()])
        self.assertEqual(self.results(report.judge(path, {}))["typing_60s"], "not_measured")

    def test_what_the_panel_received_is_judged_when_the_typing_line_has_it(self):
        def result(**keys):
            path = self.write(f"s4-{len(list(self.root.iterdir())) + 1}", [header("s4"), state(), typing(**keys),
                                                                         state()])
            return self.results(report.judge(path, {}))["panel_received"]
        self.assertEqual(result(), "not_measured")  # a typing line from before 0.2.1: optional
        heard = {"received": [239, 300, 40, 0], "dropped": 0, "end_event": "released", "imgui_chars": 239}
        self.assertEqual(result(**heard), "passed")  # one character typed as the test ended: within the slack
        self.assertEqual(result(**{**heard, "received": [200, 300, 40, 0]}), "failed")
        self.assertEqual(result(**{**heard, "imgui_chars": 100}), "failed")  # feed lost them
        self.assertEqual(result(**{**heard, "end_event": "none"}), "failed")
        self.assertEqual(result(**{**heard, "received": [0, 0, 0, 0], "chars": 0}), "not_measured")

    def test_the_window_test_is_judged_from_a_build_with_windows(self):
        def judged(*windows, **keys):
            path = self.write(f"s4-{len(list(self.root.iterdir())) + 1}",
                              [header("s4", **keys), state(), typing(), *windows, state()])
            verdict = report.judge(path, {"movement": True})
            return self.results(verdict), verdict["verdict"]
        results, verdict = judged()  # a test build before 0.2.129: optional, the run still passes
        self.assertEqual((results["window_test"], verdict), ("not_measured", "passed"))
        self.assertNotIn("window_windowed", results)
        results, verdict = judged(windows="yes")  # windows, and no test: the run is incomplete
        self.assertEqual((results["window_test"], verdict), ("not_measured", "incomplete"))
        results, verdict = judged(window(), windows="yes")
        self.assertEqual((results["window_test"], verdict), ("passed", "passed"))
        self.assertEqual(results["window_windowed"], "not_measured")  # optional
        self.assertEqual(results["window_pad"], "not_measured")  # optional, by hand
        results, _ = judged(window(end="desktop"), window(moves=0, resizes=0, end="close_button"), windows="yes")
        self.assertEqual(results["window_test"], "passed")  # what each opening did, together
        self.assertEqual(judged(window(clicks=0), windows="yes")[0]["window_test"], "not_measured")
        self.assertEqual(judged(window(end="desktop"), windows="yes")[0]["window_test"], "not_measured")
        self.assertEqual(judged(window(passed=[0, 0, 0, 2, 0]), windows="yes"), ({**results, "window_test": "failed"},
                                                                               "failed"))
        self.assertEqual(judged(window(outside=1), windows="yes")[0]["window_test"], "failed")
        self.assertEqual(judged(window(windowed_seen="yes"), windows="yes")[0]["window_windowed"], "passed")

    def test_s0e_with_eldennet_and_the_stand_in_passes(self):
        lines = [header("s0e", standin="patched"),
                 state(standin="patched", standin_presents=10, frames_drawn=50),
                 state(eldennet="present", consumers=2, standin="patched", standin_presents=900, frames_drawn=880)]
        verdict = report.judge(self.write("s0e-1", lines), {})
        self.assertEqual(verdict["verdict"], "passed", verdict)
        self.assertEqual(self.results(verdict)["steam_overlay"], "not_measured")

    def test_s0e_alone_with_eldennet_in_the_process_fails(self):
        lines = [header("s0e_alone", eldennet_at_find="present"), state(eldennet="present"), state()]
        self.assertEqual(self.results(report.judge(self.write("s0e_alone-1", lines), {}))["alone"], "failed")

    def test_an_allocation_after_warm_up_fails_no_leak(self):
        lines = [header("s0e_alone"), state(allocations=12), state(allocations=13)]
        verdict = report.judge(self.write("s0e_alone-1", lines), {})
        self.assertEqual(self.results(verdict)["no_leak"], "failed")
        self.assertEqual(verdict["verdict"], "failed")

    def test_a_stand_in_that_stopped_counting_fails(self):
        lines = [header("s0e_alone", standin="patched"), state(standin="patched", standin_presents=40),
                 state(standin="patched", standin_presents=40, frames_drawn=300)]
        self.assertEqual(self.results(report.judge(self.write("s0e_alone-1", lines), {}))["beside_standin"], "failed")

    def test_an_init_that_never_hooked_says_where_it_stopped(self):
        lines = [header("s0e_alone"), state(host="started", install_runs=0, hooks=0, frames_drawn=0, init_step=4)]
        verdict = report.judge(self.write("s0e_alone-1", lines), {})
        hooks = [r for r in verdict["rules"] if r["rule"] == "hooks_once"][0]
        self.assertEqual(hooks["result"], "failed")
        self.assertIn("step 4, reading the hook targets", hooks["detail"])
        # An older test build has no step: nothing is said of it.
        older = report.judge(self.write("s0e_alone-2", [header("s0e_alone"), state(host="started", install_runs=0)]), {})
        self.assertNotIn("step", [r for r in older["rules"] if r["rule"] == "hooks_once"][0]["detail"])

    def test_a_run_that_fell_in_graceuis_first_frames_says_where(self):  # D230
        lines = [header("s0e"), state(frames_drawn=0, frame_step=7)]
        verdict = report.judge(self.write("s0e-7", lines), {})
        drawing = [r for r in verdict["rules"] if r["rule"] == "drawing"][0]
        self.assertEqual(drawing["result"], "failed")
        self.assertIn("step 7, Dear ImGui's backends begun", drawing["detail"])
        # Past its first frames, or from an older test build, nothing is said of it.
        done = report.judge(self.write("s0e-8", [header("s0e"), state(frame_step=11)]), {})
        self.assertNotIn("step", [r for r in done["rules"] if r["rule"] == "drawing"][0]["detail"])
        older = report.judge(self.write("s0e-9", [header("s0e"), state()]), {})
        self.assertNotIn("step", [r for r in older["rules"] if r["rule"] == "drawing"][0]["detail"])

    def test_faults_are_listed_never_judged(self):  # D231
        fault = {"report": "graceui_spike", "schema": 1, "t": 9, "k": "fault", "code": 3221225477, "access": "execute",
                 "null_target": 1, "frame_step": 2, "thread": 7, "at": ["null+0x0", "other+0x1a2b", "graceui+0x40"]}
        lines = [header("s0e"), state(), fault]
        verdict = report.judge(self.write("s0e-f", lines), {})
        clean = report.judge(self.write("s0e-g", [header("s0e"), state()]), {})
        self.assertEqual(verdict["verdict"], clean["verdict"])
        self.assertEqual(verdict["faults"], [{"code": 3221225477, "access": "execute", "null_target": 1, "frame_step": 2,
                                              "at": ["null+0x0", "other+0x1a2b", "graceui+0x40"]}])
        self.assertEqual(clean["faults"], [])

    def test_a_heap_guard_breach_is_listed_with_its_maker(self):  # D235
        breach = {"report": "graceui_spike", "schema": 1, "t": 9, "k": "fault", "code": 0xE0475548, "access": "none",
                  "null_target": 0, "frame_step": 11, "thread": 7, "at": ["kernel+0x13f07", "graceui+0x4f5e"],
                  "heap_guard": {"breach": "past_end", "size": 24, "block": 4163,
                                 "made_at": ["graceui+0x5161", "eldennet+0x68dc"]}}
        lines = [header("s0e"), state(heap=[1200, 9900000, 4096, 0, 40, 0], heap_read=1, heap_breach="none"),
                 state(heap=[0, 0, 0, 0, 0, 0], heap_read=0, heap_breach="none"), breach]
        verdict = report.judge(self.write("s0e-h", lines), {})
        self.assertEqual(verdict["faults"][0]["heap_guard"],
                         {"breach": "past_end", "size": 24, "block": 4163, "made_at": ["graceui+0x5161", "eldennet+0x68dc"]})
        # The last state line that read the counts; one that could not (the guard held at that moment) is passed over.
        self.assertEqual(verdict["heap_guard"], {"live_blocks": 1200, "live_bytes": 9900000, "kept": 4096, "damaged": 0,
                                                 "checks": 40, "breaches": 0, "breach": "none"})
        older = report.judge(self.write("s0e-i", [header("s0e"), state()]), {})
        self.assertIsNone(older["heap_guard"])

    def test_the_games_window_is_listed_when_it_was_not_in_front(self):  # D238
        lines = [header("s0e"),
                 state(t=1000, window_focus=[1, 1, 1, 1, 0, 0, 0], free_downs=[3, 1, 3, 1]),
                 state(t=6000, window_focus=[0, 0, 0, 1, 1, 0, 1], free_downs=[3, 1, 3, 1]),
                 state(t=11000, window_focus=[1, 1, 1, 2, 1, 1, 1], free_downs=[9, 4, 9, 4])]
        verdict = report.judge(self.write("s0e-w", lines), {})
        window = verdict["window"]
        self.assertEqual(window["not_foreground"], [6000])
        self.assertEqual(window["no_focus"], [6000])
        self.assertEqual((window["focus_lost"], window["focus_gained"], window["app_inactive"]), (1, 2, 1))
        self.assertEqual(window["free_downs"], {"dinput_keys": 9, "dinput_buttons": 4, "window_keys": 9,
                                                "window_buttons": 4})
        clean = report.judge(self.write("s0e-x", [header("s0e"), state()]), {})
        self.assertEqual(verdict["verdict"], clean["verdict"])
        self.assertIsNone(clean["window"])

    def test_the_input_detours_stalls_and_the_reads_gaps_are_listed(self):  # D239
        lines = [header("s0e"),
                 state(t=1000, stall_max_us=[40, 30, 20], stalls_over=[0, 0, 0, 0, 0, 0], poll_gaps=[17, 17, 0, 0],
                       guard_in_detour_us=0, heap_check_us=[900, 900]),
                 state(t=6000, stall_max_us=[40, 9100, 20], stalls_over=[0, 1, 0, 0, 1, 0], poll_gaps=[17, 17, 0, 0],
                       guard_in_detour_us=12, heap_check_us=[800, 1500]),
                 state(t=11000, stall_max_us=[40, 9100, 20], stalls_over=[0, 1, 0, 0, 1, 0], poll_gaps=[240, 17, 1, 0],
                       guard_in_detour_us=12, heap_check_us=[700, 1500])]
        stalls = report.judge(self.write("s0e-s", lines), {})["stalls"]
        self.assertEqual(stalls["max_us"], {"window": 40, "dinput": 9100, "xinput": 20})
        self.assertEqual(stalls["over_8ms"], {"window": 0, "dinput": 1, "xinput": 0})
        self.assertEqual(stalls["slow_calls_at"], [6000])
        self.assertEqual(stalls["gap_max_ms"], {"keyboard": 240, "mouse": 17})
        self.assertEqual(stalls["long_gaps_at"], [11000])
        self.assertEqual((stalls["guard_in_detour_us"], stalls["heap_check_max_us"]), (12, 1500))
        self.assertIsNone(report.judge(self.write("s0e-t", [header("s0e"), state()]), {})["stalls"])

    def test_the_buffers_formats_are_listed_in_order_never_judged(self):  # D322
        lines = [header("s0e", standin="absent"),
                 state(buffer_format=28, display="hdr10", hdr="direct"),
                 state(buffer_format=28, display="hdr10", hdr="direct"),
                 state(buffer_format=24, display="hdr10", hdr="hdr10", hdr_composites=300),
                 state(buffer_format=24, display="sdr", hdr="direct")]
        verdict = report.judge(self.write("a1-hdr", lines), {"hdr_menu": True})
        buffers = next(r for r in verdict["rules"] if r["rule"] == "buffers")
        self.assertEqual(buffers["result"], "passed")
        self.assertTrue(buffers["optional"])
        self.assertEqual(buffers["detail"],
                         "R8G8B8A8_UNORM on a display hdr10, drawn direct; then R10G10B10A2_UNORM on a display hdr10, "
                         "drawn hdr10; then R10G10B10A2_UNORM on a display sdr, drawn direct; a 10-bit buffer on a "
                         "display not in HDR")
        self.assertEqual(self.results(verdict)["hdr_menu"], "passed")

    def test_a_build_before_the_format_leaves_the_buffers_unmeasured_and_the_run_whole(self):  # D322
        lines = [header("s0e", standin="patched"),
                 state(standin="patched", standin_presents=10, frames_drawn=50),
                 state(eldennet="present", consumers=2, standin="patched", standin_presents=900, frames_drawn=880)]
        verdict = report.judge(self.write("a1-old", lines), {})
        self.assertEqual(self.results(verdict)["buffers"], "not_measured")
        self.assertEqual(self.results(verdict)["hdr_menu"], "not_measured")
        self.assertEqual(verdict["verdict"], "passed", verdict)

    def test_the_atlas_at_150_is_judged_against_its_limit(self):
        lines = [header("s4"), state(ui_scale_x100=150, atlas=[4096, 8192]), typing(), state()]
        self.assertEqual(self.results(report.judge(self.write("s4-1", lines), {}))["atlas_150"], "failed")

    def test_a_last_line_cut_short_by_a_crash_is_left_out(self):
        path = self.write("s4-1", [header("s4"), state()], tail='{"report":"graceui_spike","sch')
        self.assertEqual(len(report.read_lines(path)), 2)

    def test_a_line_of_another_kind_is_a_bad_report(self):
        path = self.write("s4-1", [header("s4"), {"report": "recording", "schema": 1}, state()])
        with self.assertRaises(report.ReportError):
            report.read_lines(path)

    def test_a_clean_log_beside_the_report_passes_nothing_personal(self):  # U8
        path = self.write("s0e-1", [header("s0e_alone"), state(), state()])
        (path.parent / report.LOG).write_text(
            "GraceUI: serving the browser view on http://127.0.0.1:41234/\n"
            "GraceUI: fonts/Cinzel-Bold.ttf does not match graceui.toml (D335)\n"
            "GraceUI: Dear ImGui 1.93.0, GraceUI 0.2.114, the back buffer's format 87\n"
            "GraceUI: serving on http://[::1]:41234/ at 12:34:56; grace::host::input took it\n"
            "GraceUI: a library v1.2.3.4, version " + "10.20." + "30.40\n",  # in parts: D346, none is an address
            encoding="utf-8")
        (path.parent / report.FAULTS).write_text("graceui.dll\neldenring.exe\n", encoding="utf-8")
        rules = {r["rule"]: r for r in report.judge(path, {})["rules"]}
        self.assertEqual(rules["nothing_personal"]["result"], "passed")
        self.assertFalse(rules["nothing_personal"]["optional"])

    def test_anything_personal_in_a_runs_files_fails_it_by_kind_and_line_never_by_its_text(self):  # U8
        path = self.write("s0e-1", [header("s0e_alone"), state(), state()])
        folder = "D" + ":\\Games\\" + "Placeholder"  # invented, built in parts
        (path.parent / report.LOG).write_text(
            "GraceUI: started\n"
            f"GraceUI: opened {folder}\\graceui.toml\n"
            "GraceUI: paired with " + "192." + "168.40.7" + "\n"
            "GraceUI: someone" + "@" + "example.org asked\n", encoding="utf-8")
        verdict = report.judge(path, {})
        rule = {r["rule"]: r for r in verdict["rules"]}["nothing_personal"]
        self.assertEqual(rule["result"], "failed")
        self.assertEqual(verdict["verdict"], "failed")
        self.assertIn(f"a path in {report.LOG} (line 2)", rule["detail"])
        self.assertIn(f"a network address in {report.LOG} (line 3)", rule["detail"])
        self.assertIn(f"an e-mail address in {report.LOG} (line 4)", rule["detail"])
        for text in ("Placeholder", "192.168", "example.org"):
            self.assertNotIn(text, rule["detail"])  # never repeated

    def test_an_ipv6_address_in_a_runs_files_fails_it_too(self):  # U8, D346
        path = self.write("s0e-6", [header("s0e_alone"), state(), state()])
        (path.parent / report.LOG).write_text(
            "GraceUI: started\n"
            "GraceUI: paired with [" + "2001:" + "db8:4:2::17" + "]\n"  # invented, in parts
            "GraceUI: and with " + "10." + "1.2.3.\n", encoding="utf-8")  # a full stop after it (D348)
        rule = {r["rule"]: r for r in report.judge(path, {})["rules"]}["nothing_personal"]
        self.assertEqual(rule["result"], "failed")
        self.assertIn(f"a network address in {report.LOG} (line 2, 3)", rule["detail"])
        self.assertNotIn("db8", rule["detail"])

    def test_run_bs_ways_out_are_judged_from_the_close_counts(self):  # U3, D339
        def run(name, menu, panel, passed=0, version=(0, 2, 118), counts=None):
            lines = [header("s4", graceui=list(version)), state(),
                     typing(), state(menu_closes=menu, panel_closes=panel, passed=counts or [passed, 0, 0, 0, 0])]
            return {r["rule"]: r for r in report.judge(self.write(name, lines), {})["rules"]}["exit_paths"]
        walked = run("b1", [1, 2, 0, 0, 1, 0, 0, 0, 0], [1, 0, 0, 0, 0, 0, 0, 2, 0])
        self.assertEqual(walked["result"], "passed")
        self.assertIn("2 times by its key, 1 by Esc, and let go 1 times at an Alt+Tab", walked["detail"])
        self.assertEqual(run("b2", [0, 2, 0, 0, 1, 0, 0, 0, 0], [1, 0, 0, 0, 0, 0, 0, 2, 0])["result"],
                         "failed")  # Esc never closed it
        self.assertEqual(run("b3", [1, 2, 0, 0, 1, 0, 0, 0, 0], [1, 0, 0, 0, 0, 0, 0, 2, 0], passed=1)["result"],
                         "failed")  # a press reached the game
        # Characters, the mouse and raw input reaching the game fail it too (D346).
        for i, leaked in enumerate(([0, 0, 1, 0, 0], [0, 0, 0, 1, 0], [0, 0, 0, 0, 1])):
            self.assertEqual(run(f"b8{i}", [1, 2, 0, 0, 1, 0, 0, 0, 0], [1, 0, 0, 0, 0, 0, 0, 2, 0],
                                 counts=leaked)["result"], "failed", leaked)
        self.assertEqual(run("b9", [1, 2, 0, 0, 1, 0, 0, 0, 0], [1, 0, 0, 0, 0, 0, 0, 2, 0],
                             counts=[0, 4, 0, 0, 0])["result"], "passed")  # releases of the game's own presses
        self.assertEqual(run("b6", [1, 2, 0, 0, 1, 0, 0, 0, 0], [1, 0, 0, 0, 0, 0, 0, 1, 0])["result"],
                         "failed")  # one of the player's two exits did not end the typing test
        no_alt_tab = run("b7", [1, 2, 0, 0, 0, 0, 0, 0, 0], [1, 0, 0, 0, 0, 0, 0, 2, 0])
        self.assertEqual(no_alt_tab["result"], "not_measured")
        self.assertIn("Alt+Tab not done", no_alt_tab["detail"])
        skipped = run("b4", [0] * 9, [1, 0, 0, 0, 0, 0, 0, 0, 0])
        self.assertEqual(skipped["result"], "not_measured")
        self.assertTrue(skipped["optional"])
        older = run("b5", [0] * 9, [0] * 9, version=(0, 2, 117))
        self.assertEqual(older["result"], "not_measured")

    def test_the_menus_frame_cost_is_judged_once_enough_frames_drew_it(self):  # U4, D338
        def run(name, *states):
            return report.judge(self.write(name, [header("s0e", eldennet_at_find="present"), *states]), {})
        fast = dict(menu_cost_frames=600, menu_own_p50_us=210, menu_own_p99_us=640, buffer_size=[2560, 1440],
                    steam_deck="no")
        verdict = run("a1", state(consumers=2, menu_cost_frames=0, buffer_size=[2560, 1440], steam_deck="no"),
                      state(consumers=2, **fast))
        rule = {r["rule"]: r for r in verdict["rules"]}["menu_cost"]
        self.assertEqual(rule["result"], "passed")
        self.assertIn("p99 640 us", rule["detail"])
        self.assertIn("2560x1440", rule["detail"])
        slow = dict(fast, menu_own_p99_us=950)
        self.assertEqual(self.results(run("a2", state(consumers=2, **fast), state(consumers=2, **slow)))["menu_cost"],
                         "failed")  # the worst line is judged
        deck = dict(slow, buffer_size=[1280, 800], steam_deck="yes")
        self.assertEqual(self.results(run("a3", state(consumers=2, **deck)))["menu_cost"], "passed")  # 1500 us there

    def test_the_menus_first_frames_after_f5_are_judged(self):  # §8, D342
        def run(name, *states, version=(0, 2, 121)):
            lines = [header("s0e", eldennet_at_find="present", graceui=list(version)), *states]
            return {r["rule"]: r for r in report.judge(self.write(name, lines), {})["rules"]}["menu_opening"]
        rule = run("a1", state(consumers=2, menu_openings=1, menu_opening_max_us=700, steam_deck="no"),
                   state(consumers=2, menu_openings=3, menu_opening_max_us=1100, steam_deck="no"))
        self.assertEqual(rule["result"], "passed")
        self.assertIn("at most 1100 us over 3 openings", rule["detail"])
        self.assertEqual(run("a2", state(consumers=2, menu_openings=2, menu_opening_max_us=1300))["result"], "failed")
        self.assertEqual(run("a3", state(consumers=2, menu_openings=2, menu_opening_max_us=1300,
                                         steam_deck="yes"))["result"], "passed")  # 2250 us there
        never = run("a4", state(consumers=2, menu_openings=0, menu_opening_max_us=0))
        self.assertEqual((never["result"], never["detail"]), ("not_measured", "the menu never opened"))
        self.assertEqual(run("a5", state(consumers=2))["result"], "not_measured")  # before 0.2.121
        # An older build's state lines carry the fields as 0 (its filled state is shorter, D346): the header tells.
        older = run("a6", state(consumers=2, menu_openings=0, menu_opening_max_us=0), version=(0, 2, 120))
        self.assertEqual(older["result"], "not_measured")
        self.assertIn("before 0.2.121", older["detail"])

    def test_the_panels_frame_cost_is_judged_with_the_menu_closed(self):  # U4, D340
        def run(name, kind, *states):
            first = header("s0e", eldennet_at_find="present") if kind == "s0e" else header("s4")
            return {r["rule"]: r for r in report.judge(self.write(name, [first, *states]), {})["rules"]}["panel_cost"]
        quick = dict(panel_cost_frames=1200, panel_own_p50_us=180, panel_own_p99_us=420)
        rule = run("a1", "s0e", state(consumers=2, panel_cost_frames=40), state(consumers=2, **quick))
        self.assertEqual(rule["result"], "passed")
        self.assertIn("p99 420 us", rule["detail"])
        slow = dict(quick, panel_own_p99_us=1300)
        self.assertEqual(run("b1", "s4", state(**quick), typing(), state(**slow))["result"], "failed")
        brief = run("a2", "s0e", state(consumers=2, panel_cost_frames=120, panel_own_p99_us=99999))
        self.assertEqual(brief["result"], "not_measured")
        self.assertTrue(brief["optional"])
        self.assertEqual(run("a3", "s0e", state(consumers=2))["result"], "not_measured")  # before 0.2.119

    def test_a_menu_open_too_briefly_leaves_its_cost_unmeasured_and_the_run_whole(self):  # U4, D338
        lines = [header("s0e", eldennet_at_find="present"),
                 state(consumers=2, menu_cost_frames=120, menu_own_p99_us=99999)]
        verdict = report.judge(self.write("a1", lines), {})
        rule = {r["rule"]: r for r in verdict["rules"]}["menu_cost"]
        self.assertEqual(rule["result"], "not_measured")
        self.assertTrue(rule["optional"])
        self.assertIn("at most 120 frames", rule["detail"])

    def test_run_cs_answer_on_the_half_copied_folder_is_an_optional_row(self):  # U9, D335
        lines = [header("s0e", eldennet_at_find="present"), state(consumers=2), state(consumers=2)]
        self.assertEqual(self.results(report.judge(self.write("c-1", lines), {"folder_notice": True}))["folder_notice"],
                         "passed")
        verdict = report.judge(self.write("c-2", lines), {"folder_notice": False})
        self.assertEqual(self.results(verdict)["folder_notice"], "failed")
        self.assertEqual(verdict["verdict"], "failed")

    def test_a_run_with_no_log_leaves_nothing_personal_unmeasured_and_the_run_whole(self):  # U8
        path = self.write("s0e-1", [header("s0e_alone"), state(), state()])
        verdict = report.judge(path, {})
        rule = {r["rule"]: r for r in verdict["rules"]}["nothing_personal"]
        self.assertEqual(rule["result"], "not_measured")
        self.assertTrue(rule["optional"])
        self.assertNotEqual(verdict["verdict"], "incomplete")

    def test_the_command_line_finds_reports_in_folders_and_exits_1_on_a_failure(self):
        self.write("s4-1", [header("s4"), state(), typing(passed=[0, 0, 2, 0, 0]), state()])
        self.write("s0e-1", [header("s0e", eldennet_at_find="present"), state(consumers=2), state()])
        with contextlib.redirect_stdout(io.StringIO()) as out, contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(report.run([str(self.root)]), 1)
            self.assertEqual(report.run([str(self.root / "s0e-1"), "--json"]), 0)
            self.assertEqual(report.run([str(self.root), "--by-hand", "speed=yes"]), 2)
        self.assertIn("s4-1 (s4): failed", out.getvalue())


if __name__ == "__main__":
    unittest.main()
