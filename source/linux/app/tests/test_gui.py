"""Tests for the logic of fxsound.gui that needs no display."""
import copy
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from fxsound import core  # noqa: E402
try:
    from fxsound import gui
except (ImportError, ValueError):
    gui = None


@unittest.skipUnless(gui, "PyGObject or GTK 3 is not installed")
class Window(unittest.TestCase):
    def setUp(self):
        self.app = mock.Mock(state=core.default_state(), dirty=set(), saving=set(), marked=False, outs=[("a", "A")], node_id=7)

    def test_takes_over_ctl_changes(self):
        disk = copy.deepcopy(self.app.state)
        gui.App.got_disk(self.app, disk)
        self.app.sync_widgets.assert_not_called()  # our own save comes back as an event too
        disk["effects"]["voice"], disk["power"], disk["lang"] = 0.1, False, "xx"
        self.app.state["effects"]["bass"], self.app.state["levels"]["back"] = 0.9, -5.0
        disk["effects"]["bass"], disk["levels"]["back"] = 0.2, 0.0
        self.app.dirty, self.app.saving = {"bass"}, {"back"}
        gui.App.got_disk(self.app, disk)  # what was moved here and is not on disk yet wins, the rest is taken over
        self.assertEqual((self.app.state["effects"]["voice"], self.app.state["power"]), (0.1, False))
        self.assertEqual((self.app.state["effects"]["bass"], self.app.state["levels"]["back"]), (0.9, -5.0))
        self.assertIsNone(self.app.state["lang"])
        self.app.sync_widgets.assert_called_once()

    def test_saves_only_what_changed_here(self):
        with mock.patch.dict("os.environ", {"XDG_CONFIG_HOME": self.enterContext(tempfile.TemporaryDirectory())}):
            old = core.default_state()
            core.save_state(dict(old, prev_default="hdmi", power=False))
            old["effects"]["voice"] = 0.123
            old["eq"][3]["gain"] = 7.5
            self.assertTrue(gui.save_state(old, {"voice", "eq4"}))
            st = core.load_state()
        self.assertEqual((st["power"], st["prev_default"], st["effects"]["voice"], st["eq"][3]["gain"]),
                         (False, "hdmi", 0.123, 7.5))

    def test_failed_save_is_tried_again(self):
        self.app.dirty = {"voice"}
        gui.App.save(self.app)
        self.assertEqual((self.app.dirty, self.app.saving), (set(), {"voice"}))
        self.assertTrue(gui.App.save(self.app))  # one write at a time
        self.app.writer.call.call_args.kwargs["done"](None)
        self.assertEqual((self.app.dirty, self.app.saving), ({"voice"}, set()))

    def test_edited_preset_gets_its_own_row(self):
        path = str(Path(core.__file__).resolve().parents[1] / "presets" / (core.DEFAULT_PRESET + ".fac"))
        self.app.presets = [(core.DEFAULT_PRESET, path)]
        gui.App.show_preset(self.app)
        self.assertFalse(self.app.marked)
        self.app.preset_box.set_active_id.assert_called_with(path)
        self.app.state["effects"]["voice"] = 0.05
        gui.App.show_preset(self.app)
        self.assertTrue(self.app.marked)
        self.app.preset_box.set_active_id.assert_called_with("*")

    def test_picked_device(self):
        out = mock.Mock()
        for key, name in (("default.configured.audio.sink", "hdmi"), ("default.audio.sink", "speakers"),
                          ("default.configured.audio.source", "mic")):
            out.read_line_finish_utf8.return_value = (
                '      { "subject": 0, "key": "%s", "type": "Spa:String:JSON", "value": { "name": "%s" } },' % (key, name), 90)
            gui.App.read_default(self.app, out, mock.Mock())
        self.app.writer.call.assert_called_once_with(core.follow_default, "hdmi")
        self.assertEqual(out.read_line_async.call_count, 3)
        out.read_line_finish_utf8.return_value = (None, 0)  # PipeWire restarts: start anew later, do not spin
        with mock.patch.object(gui.GLib, "timeout_add_seconds") as later:
            gui.App.read_default(self.app, out, mock.Mock())
        self.assertEqual((out.read_line_async.call_count, later.call_count), (3, 1))

    def test_node_back_follows_the_picked_device(self):
        gui.App.got_status(self.app, {"running": True, "node_id": 7})
        self.app.writer.call.assert_not_called()
        gui.App.got_status(self.app, {"running": True, "node_id": 8})
        self.app.writer.call.assert_called_once_with(core.follow_default)

    def test_outputs_follow_status(self):
        st = {"running": True, "node_id": 7, "outputs": [("a", "A")]}
        gui.App.got_status(self.app, st)
        self.app.got_outputs.assert_not_called()  # same list: do not rebuild an open combo box
        st["outputs"].append(("b", "Headphones"))
        self.app.outs = [("a", "A")]
        gui.App.got_status(self.app, st)
        self.app.got_outputs.assert_called_once_with(st["outputs"])


if __name__ == "__main__":
    unittest.main()
