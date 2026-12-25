"""Tests for fxsound.core without a real PipeWire. Run: python3 -m unittest discover -s linux/app/tests"""
import json
import os
import runpy
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from fxsound import core  # noqa: E402

REPO = Path(__file__).resolve().parents[3]
FACS = sorted(REPO.glob("bin/**/*.fac")) + sorted(REPO.glob("Installer/**/*.fac")) + sorted(REPO.glob("linux/app/presets/*.fac"))


def node(i, name, cls="Audio/Sink", desc=None):
    return {"id": i, "type": "PipeWire:Interface:Node",
            "info": {"props": {"node.name": name, "media.class": cls, "node.description": desc or name}}}


def dump(default="alsa_out", fx=True, picked=None):
    d = [node(40, "alsa_out", desc="Speakers"), node(41, "hdmi_out"), node(42, "mic", "Audio/Source"),
         {"id": 9, "type": "PipeWire:Interface:Metadata", "props": {"metadata.name": "default"},
          "metadata": [{"subject": 0, "key": "default.audio.sink", "value": {"name": default}}]}]
    if picked:
        d[3]["metadata"].append({"subject": 0, "key": "default.configured.audio.sink", "value": {"name": picked}})
    if fx:
        d += [node(77, "fxsound_sink", desc="FxSound"), node(78, "fxsound_output", "Stream/Output/Audio")]
    return d


class FakePw:
    """Stands in for subprocess.run; records commands."""
    def __init__(self, dump_obj, cli_out=""):
        self.dump, self.cli_out, self.calls = dump_obj, cli_out, []

    def __call__(self, cmd, **kw):
        self.calls.append(list(cmd))
        assert kw.get("timeout"), "every subprocess call needs a timeout"
        out = json.dumps(self.dump) if cmd[0] == "pw-dump" else self.cli_out if cmd[0] == "pw-cli" else ""
        return subprocess.CompletedProcess(cmd, 0, out, "")

    def cmds(self, prog):
        return [c for c in self.calls if c[0] == prog]


class Base(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.env = mock.patch.dict(os.environ, {"XDG_CONFIG_HOME": self.tmp.name + "/cfg",
                                                "XDG_DATA_HOME": self.tmp.name + "/data"})
        self.env.start()
    def tearDown(self):
        self.env.stop()
        self.tmp.cleanup()

    def pw(self, *a, **kw):
        fake = FakePw(*a, **kw)
        p = mock.patch.object(core.subprocess, "run", fake)
        p.start()
        self.addCleanup(p.stop)
        return fake


class Presets(Base):
    def test_all_fac_parse(self):
        self.assertGreaterEqual(len(FACS), 31)
        for f in FACS:
            p = core.load_preset(f)
            self.assertTrue(p, f)
            self.assertTrue(p["preset"], f)
            self.assertEqual(len(p["eq"]), core.EQ_BANDS)
            for v in p["effects"].values():
                self.assertTrue(0 <= v <= 1, f)
            for b in p["eq"]:
                self.assertTrue(20 <= b["freq"] <= 20000 and -12 <= b["gain"] <= 12, f)

    def test_pop_values(self):
        p = core.load_preset(REPO / "bin/BonusPresets/Pop.fac")
        self.assertEqual(p["preset"], "Pop")
        e = {k: round(v * 127) for k, v in p["effects"].items()}
        self.assertEqual(e, {"fidelity": 38, "surround": 0, "ambience": 13, "dynboost": 55, "bass": 25, "voice": 0})
        self.assertEqual(p["levels"], {"front": 0.0, "back": 0.0})
        self.assertEqual(p["eq"][0], {"freq": 62.5, "gain": 1.9685})
        self.assertEqual(p["eq"][9]["freq"], 12000)

    def test_round_trip_all(self):
        for f in FACS:
            p = core.load_preset(f)
            st = core.default_state()
            st.update(p)
            q = core.load_preset(core.save_preset(p["preset"], st))
            self.assertEqual(q["preset"], p["preset"], f)
            self.assertEqual(q["eq"], p["eq"], f)
            for k in core.EFFECTS:
                self.assertAlmostEqual(q["effects"][k], p["effects"][k], places=9, msg=f)

    def test_writes_windows_format_bit_exact(self):
        # Pop.fac uses exactly the flags we write, so the text must match the original file.
        src = REPO / "bin/BonusPresets/Pop.fac"
        st = core.default_state()
        st.update(core.load_preset(src))
        self.assertEqual(Path(core.save_preset("Pop", st)).read_text(), src.read_text().replace("\r\n", "\n"))

    def test_voice_and_levels(self):
        for f in FACS:  # "Main 2" and the tail are ours: no stock preset may switch voice on by accident
            if f.stem != "Movie Voice":
                p = core.load_preset(f)
                self.assertEqual((p["effects"]["voice"], set(p["levels"].values())), (0.0, {0.0}), f)
        st = core.default_state()
        st["effects"]["voice"], st["levels"] = 80 / 127, {"front": -3.5, "back": -12.0}
        path = Path(core.save_preset("v", st))
        text = path.read_text()
        self.assertIn("\n80: Main 2\n", text)
        self.assertTrue(text.endswith("\n-3.5: Front Level\n-12: Back Level\n"))
        self.assertEqual({k: st[k] for k in ("effects", "levels")},
                         {k: core.load_preset(path)[k] for k in ("effects", "levels")})
        path.write_text(text.replace("-12: Back", "-99: Back").replace("-3.5: Front", "nan: Front"))
        self.assertEqual(core.load_preset(path)["levels"], {"front": 0.0, "back": -24.0})

    def test_awkward_names(self):
        for name in ("Film 1/2", "Ф" * 200, "..hidden", "²"):  # "²".isdigit() is True, int("²") fails
            core.save_preset(name, core.default_state())
            self.assertIn(name, dict(core.list_presets()))

    def test_broken_fac(self):
        bad = Path(self.tmp.name) / "bad.fac"
        bad.write_text("CLASS1 : Effect Type\n9: Version\nX\n0: Double\n")
        self.assertEqual(core.load_preset(bad), {})
        self.assertEqual(core.load_preset(Path(self.tmp.name) / "missing.fac"), {})

    def test_inf_and_nan_in_fac(self):
        names = [n for n, _ in core.list_presets()]
        path = Path(core.save_preset("Odd", core.default_state()))
        lines = path.read_text().splitlines()
        for junk in ("inf", "nan", "1e999", "-1", "99999999999", ""):
            for i in range(len(lines)):
                path.write_text("\n".join(lines[:i] + [junk + ": x"] + lines[i + 1:]))
                for b in core.load_preset(path).get("eq", []):
                    self.assertTrue(20 <= b["freq"] <= 20000 and -12 <= b["gain"] <= 12, (junk, i, b))
                self.assertLessEqual(set(names), {n for n, _ in core.list_presets()}, (junk, i))

    def test_list_user_overrides(self):
        st = core.default_state()
        path = core.save_preset("Pop", st)
        names = dict(core.list_presets())
        self.assertEqual(names["Pop"], path)
        self.assertIn("General", names)
        self.assertEqual(core.list_presets()[0][0], "Movie Voice")

    def test_overwrite_built_in_and_get_it_back(self):
        before = core.list_presets()
        for name in ("Movie Voice", "General"):
            st = core.default_state()
            st["effects"]["bass"] = 1.0
            path = core.save_preset(name, st)
            now = core.list_presets()
            self.assertEqual([n for n, _ in now], [n for n, _ in before])  # same place, no second entry
            self.assertEqual(dict(now)[name], path)
            self.assertTrue(core.is_user_preset(path))
            core.delete_preset(path)
            self.assertEqual(core.list_presets(), before)
            self.assertFalse(core.is_user_preset(dict(before)[name]))
        copy = Path(self.tmp.name) / "built-in.fac"
        copy.write_text("x")
        core.delete_preset(str(copy))
        self.assertTrue(copy.exists())  # only the user's own presets can be deleted

    def test_default_is_movie_voice(self):
        p = core.load_preset(Path(core.__file__).resolve().parents[1] / "presets/Movie Voice.fac")
        self.assertEqual(p["preset"], "Movie Voice")
        st = core.default_state()
        self.assertTrue(st["power"])
        self.assertEqual({k: st[k] for k in p}, p)
        with mock.patch.object(core, "DEFAULT_PRESET", "no such preset"):
            st = core.default_state()
        self.assertEqual(st["preset"], None)
        self.assertEqual(set(st["effects"].values()), {0.0})


class State(Base):
    def path(self):
        return Path(self.tmp.name) / "cfg/fxsound/state.json"

    def test_missing_and_garbage(self):
        self.assertEqual(core.load_state(), core.default_state())
        self.path().parent.mkdir(parents=True)
        for junk in ("{not json", "[]", "null", '{"effects": 5, "eq": "x"}'):
            self.path().write_text(junk)
            self.assertEqual(core.load_state(), core.default_state(), junk)

    def test_partial_and_clamped(self):
        self.path().parent.mkdir(parents=True)
        self.path().write_text(json.dumps({"power": False, "effects": {"bass": 7, "fidelity": "x"},
                                           "eq": [{"gain": 3}, None], "output": 5}))
        st = core.load_state()
        self.assertFalse(st["power"])
        self.assertEqual(st["effects"]["bass"], 1.0)
        self.assertEqual(st["effects"]["fidelity"], core.default_state()["effects"]["fidelity"])
        self.assertEqual(st["eq"][0], {"freq": 62.5, "gain": 3.0})
        self.assertEqual(len(st["eq"]), 10)
        self.assertIsNone(st["output"])

    def test_state_from_before_voice(self):
        self.path().parent.mkdir(parents=True)
        self.path().write_text(json.dumps({"effects": {"bass": 0.5}, "preset": "Movie Voice"}))
        with mock.patch.object(core, "default_state", lambda d=core.default_state: dict(
                d(), levels={"front": -3.0, "back": -6.0})):
            st = core.load_state()
        self.assertEqual((st["effects"]["voice"], st["effects"]["bass"]), (0.0, 0.5))
        self.assertEqual(st["levels"], {"front": 0.0, "back": 0.0})

    def test_save_round_trip(self):
        st = core.default_state()
        st["effects"]["surround"] = 0.25
        st["effects"]["voice"], st["levels"]["back"] = 0.4, -6.0
        st["preset"] = "Рок"
        core.save_state(st)
        self.assertEqual(core.load_state(), st)
        self.assertEqual([p.name for p in self.path().parent.iterdir()], ["state.json"])


    def test_two_writers(self):
        core.save_state(core.default_state())
        code = ("import sys; sys.path.insert(0, %r)\nfrom fxsound import core\n"
                "for i in range(40):\n with core.edit_state() as st: st['eq'][int(sys.argv[1])]['gain'] += 0.25"
                % str(Path(core.__file__).resolve().parents[1]))
        start = [b["gain"] for b in core.load_state()["eq"]]
        for p in [subprocess.Popen([sys.executable, "-c", code, str(i)]) for i in (0, 9)]:
            self.assertEqual(p.wait(), 0)
        got = [b["gain"] for b in core.load_state()["eq"]]
        self.assertEqual((got[0], got[9]), (min(start[0] + 10, 12), min(start[9] + 10, 12)))

    def test_failed_write_keeps_the_old_file(self):
        core.save_state(core.default_state())
        before = self.path().read_text()
        with mock.patch.object(core.os, "fsync", side_effect=OSError(28, "No space left on device")):
            self.assertRaises(OSError, core.save_state, dict(core.default_state(), preset="x"))
        self.assertEqual(self.path().read_text(), before)
        self.assertEqual([p.name for p in self.path().parent.iterdir()], ["state.json"])

    def test_ctl_rejects_nan(self):
        ctl = Path(core.__file__).resolve().parents[1] / "fxsound-ctl"
        r = subprocess.run([sys.executable, str(ctl), "set", "voice", "nan"], capture_output=True, text=True)
        self.assertEqual(r.returncode, 2, r.stderr)
        self.assertFalse(self.path().exists())


class PipeWire(Base):
    def test_apply_one_call(self):
        fake = self.pw(dump())
        self.assertTrue(core.apply(core.default_state()))
        cli = fake.cmds("pw-cli")
        self.assertEqual(len(cli), 1)
        self.assertEqual(cli[0][:4], ["pw-cli", "set-param", "fxsound_sink", "Props"])
        self.assertEqual(cli[0][4].count('"fx:'), 1 + 6 + 20 + 2)
        self.assertIn('"fx:power" 1.0', cli[0][4])
        self.assertIn('"fx:eqf1" 62.5', cli[0][4])

    def test_no_node(self):
        self.pw(dump(fx=False), cli_out='Error: "set-param: unknown global \'fxsound_sink\'"')
        self.assertFalse(core.apply(core.default_state()))
        self.assertFalse(core.set_param("bass", 0.5))

    def test_set_param_goes_by_name_and_validates(self):
        fake = self.pw(dump())
        self.assertTrue(core.set_param("bass", 0.5))
        self.assertTrue(core.set_param("eq3", -2))
        self.assertEqual(fake.cmds("pw-dump"), [])
        self.assertEqual(fake.cmds("pw-cli")[1][2], "fxsound_sink")  # an id can belong to another node after a restart
        self.assertEqual(fake.cmds("pw-cli")[1][4], '{ params = [ "fx:eq3" -2.0 ] }')
        self.assertFalse(core.set_param("volume", 1))

    def test_timeout_and_missing_binary(self):
        for exc in (subprocess.TimeoutExpired("pw-dump", 2), FileNotFoundError()):
            with mock.patch.object(core.subprocess, "run", side_effect=exc):
                self.assertEqual(core.status(), {"running": False, "node_id": None, "default_sink_is_fx": False,
                                                 "loop": False, "bypass": [], "outputs": []})
                self.assertFalse(core.set_param("bass", 0.1))
                self.assertEqual(core.outputs(), [])

    def test_status_outputs(self):
        fake = self.pw(dump(default="fxsound_sink"))
        outs = [("alsa_out", "Speakers"), ("hdmi_out", "hdmi_out")]
        self.assertEqual(core.status(), {"running": True, "node_id": 77, "default_sink_is_fx": True, "loop": False, "bypass": [],
                                         "outputs": outs})
        self.assertEqual(len(fake.calls), 1)  # the window polls this: one pw-dump, nothing else
        self.assertEqual(core.outputs(), outs)

    def test_set_output(self):
        fake = self.pw(dump())
        self.assertTrue(core.set_output("hdmi_out"))
        self.assertTrue(core.set_output(None))
        self.assertEqual(fake.cmds("pw-metadata"), [["pw-metadata", "78", "target.object", "hdmi_out"],
                                                    ["pw-metadata", "-d", "78", "target.node"],
                                                    ["pw-metadata", "-d", "78", "target.object"]])

    def test_restore_waits_for_the_session_manager(self):
        # At login wireplumber starts at the same time; until it has made "default" pw-metadata does nothing and exits 0.
        core.save_state(dict(core.default_state(), output="hdmi_out"))
        fake = self.pw([o for o in dump() if o["id"] != 9])
        self.assertFalse(core.set_output("hdmi_out"))
        main = runpy.run_path(str(Path(core.__file__).resolve().parents[1] / "fxsound-ctl"))["main"]
        with mock.patch("time.sleep", lambda _: setattr(fake, "dump", dump())):
            self.assertEqual(main(["restore"]), 0)
        self.assertEqual(fake.cmds("pw-metadata"), [["pw-metadata", "78", "target.object", "hdmi_out"]])

    def test_ctl_power_is_on_or_off(self):
        fake = self.pw(dump())
        main = runpy.run_path(str(Path(core.__file__).resolve().parents[1] / "fxsound-ctl"))["main"]
        self.assertEqual(main(["set", "power", "0.3"]), 0)
        self.assertFalse(core.load_state()["power"])
        self.assertIn('"fx:power" 0.0', fake.cmds("pw-cli")[0][4])  # PipeWire takes any value above 0 as "on"

    def test_dump_with_log_lines_and_bad_utf8(self):
        # Another app's title in a legacy encoding, and PIPEWIRE_DEBUG lines on stderr, must not hide our node.
        tool = Path(self.tmp.name) / "pw-dump"
        text = json.dumps(dump() + [node(90, "player", "", "caf@")]).encode().replace(b"@", b"\xe9")
        tool.write_text("#!%s\nimport sys\nsys.stdout.buffer.write(%r)\nsys.stderr.write('[I] log')\n" % (sys.executable, text))
        tool.chmod(0o755)
        with mock.patch.dict(os.environ, {"PATH": self.tmp.name}):
            self.assertTrue(core.status()["running"])

    def test_loop(self):
        def links(*pairs):
            return [{"id": 200 + i, "type": "PipeWire:Interface:Link",
                     "info": {"output-node-id": a, "input-node-id": b}} for i, (a, b) in enumerate(pairs)]
        ee = [node(50, "easyeffects_sink"), node(51, "ee_soe_output_level", "")]
        self.assertFalse(core._looped(dump() + links((78, 40))))
        self.assertTrue(core._looped(dump() + ee + links((78, 50), (50, 51), (51, 77))))
        self.assertFalse(core._looped(dump() + ee + links((78, 50), (50, 51), (51, 40))))
        half = [node(60, "other_sink"), node(61, "other_output", "Stream/Output/Audio")]
        for n in half:  # another filter-chain: its two nodes share only node.link-group
            n["info"]["props"]["node.link-group"] = "filter-chain-1"
        self.assertTrue(core._looped(dump() + half + links((78, 60), (61, 77))))

    def test_make_default_remembers_previous(self):
        fake = self.pw(dump(default="hdmi_out"))
        self.assertTrue(core.make_default(True))
        self.assertEqual(core.load_state()["prev_default"], "hdmi_out")
        fake.dump = dump(default="fxsound_sink")
        self.assertTrue(core.make_default(False))
        self.assertEqual(fake.cmds("wpctl"), [["wpctl", "set-default", "77"], ["wpctl", "set-default", "41"]])

    def test_follow_default(self):
        fake = self.pw(dump(default="hdmi_out", picked="hdmi_out"))
        for pick in ("hdmi_out", None):  # an event, and the look at app start
            fake.calls.clear()
            core.save_state(core.default_state())
            self.assertTrue(core.follow_default(pick))
            st = core.load_state()
            self.assertEqual((st["output"], st["prev_default"]), ("hdmi_out", "hdmi_out"))
            self.assertEqual([c for c in fake.calls if c[0] != "pw-dump"],
                             [["pw-metadata", "78", "target.object", "hdmi_out"], ["wpctl", "set-default", "77"]])
        # The metadata may already show an earlier choice of ours: the picked device in the event counts.
        self.assertTrue(core.follow_default("alsa_out"))
        self.assertEqual(core.load_state()["output"], "alsa_out")

    def test_follow_default_first_start(self):
        fake = self.pw(dump())  # nobody has chosen a device yet: take over, leave the output on automatic
        self.assertTrue(core.follow_default())
        self.assertEqual((core.load_state()["output"], core.load_state()["prev_default"]), (None, "alsa_out"))
        self.assertEqual((fake.cmds("pw-metadata"), fake.cmds("wpctl")), ([], [["wpctl", "set-default", "77"]]))

    def test_follow_default_ignores(self):
        for d, pick in ((dump(), "fxsound_sink"), (dump(picked="fxsound_sink"), None),  # fell back while restarting
                        (dump(), "gone"), (dump(picked="gone"), None), (dump(fx=False), "hdmi_out")):
            fake = self.pw(d)
            self.assertFalse(core.follow_default(pick))
            self.assertEqual((fake.cmds("wpctl"), fake.cmds("pw-metadata")), ([], []))
            self.assertIsNone(core.load_state()["output"])

    def test_default_off_stays_off(self):
        fake = self.pw(dump(default="fxsound_sink"))
        self.assertTrue(core.load_state()["default"])  # a state file from before the key existed
        self.assertTrue(core.make_default(False))
        fake.dump = dump(default="hdmi_out", picked="hdmi_out")
        fake.calls.clear()
        self.assertFalse(core.follow_default("hdmi_out"))
        self.assertFalse(core.follow_default())
        self.assertTrue(core.make_default(False))  # already off: still a wish to remember
        self.assertEqual((fake.cmds("wpctl"), core.load_state()["output"]), ([], None))
        self.assertTrue(core.make_default(True))
        self.assertTrue(core.follow_default("hdmi_out"))


class Bypass(unittest.TestCase):
    def test_names_apps_that_play_past_fxsound(self):
        def node(i, **p):
            return {"id": i, "type": "PipeWire:Interface:Node", "info": {"props": {k.replace("_", "."): v for k, v in p.items()}}}
        def link(a, b):
            return {"id": a * 100 + b, "type": "PipeWire:Interface:Link", "info": {"output-node-id": a, "input-node-id": b}}
        out = "Stream/Output/Audio"
        dump = [node(1, node_name=core.SINK, media_class="Audio/Sink"), node(2, node_name="hw", media_class="Audio/Sink"),
                node(3, node_name=core.OUTPUT, media_class=out, **{"node_link-group": "g"}),
                node(4, application_name="Firefox", media_class=out), node(5, node_name="mpv", media_class=out),
                link(3, 2), link(4, 2), link(5, 1)]
        self.assertEqual(core._bypass(dump), ["Firefox"])


if __name__ == "__main__":
    unittest.main()
