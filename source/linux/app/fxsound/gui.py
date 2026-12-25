"""FxSound for Linux - GTK3 window and tray icon over fxsound.core. AGPL-3.0."""
import copy
import os
import re
import sys
import threading
import time

import gi
gi.require_version('Gtk', '3.0')
gi.require_version('Gdk', '3.0')
from gi.repository import Gdk, Gio, GLib, Gtk
try:
    gi.require_version('AyatanaAppIndicator3', '0.1')
    from gi.repository import AyatanaAppIndicator3 as AppIndicator
except (ValueError, ImportError):
    AppIndicator = None  # no tray: closing the window still hides it, relaunch shows it again

from fxsound import core, i18n
from fxsound.i18n import t

ICON = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'fxsound.png')
EQ = ['eq%d' % i for i in range(1, core.EQ_BANDS + 1)]

# Upper bounds (Hz) of the EQ hint zones eq0..eq6 in i18n/*.json.
EQ_BOUNDS = (90, 250, 600, 1500, 3500, 7000, float('inf'))


def eq_hint(hz):
    i = next(i for i, top in enumerate(EQ_BOUNDS) if hz < top)
    where = '%g %s' % ((round(hz / 1000, 1), t('unit.khz')) if hz >= 1000 else (round(hz, 1), t('unit.hz')))
    return '%s — %s\n%s' % (where, t('eq%d.what' % i), t('eq%d.move' % i))
POLL_S = 4  # one pw-dump per poll, and only while the window is on screen
PRESET = core.EFFECTS + core.LEVELS + tuple(EQ) + ('preset',)  # what loading a preset changes
SHARED = ('power', 'output') + PRESET  # state that fxsound-ctl changes too
PICKED = re.compile(r'"default\.configured\.audio\.sink".*"name": *"([^"]+)"')  # one line of pw-dump
PARAM_GAP = 0.04  # each parameter reaches core.set_param at most once per 40 ms


def safe(fn, *args):
    try:
        return fn(*args)
    except Exception as e:  # core/PipeWire failures must never kill the GUI
        print('fxsound-gui: %s: %s' % (getattr(fn, '__name__', fn), e), file=sys.stderr)
        return None


def in_thread(fn, *args, done=None):
    """Run a possibly slow core call off the UI thread; deliver its result via idle_add."""
    def run():
        r = safe(fn, *args)
        if done:
            GLib.idle_add(lambda: done(r) and False)
    threading.Thread(target=run, daemon=True).start()


def preset_label(name):
    """The default preset keeps its name in files and settings; only the list shows it translated."""
    return t('preset.movie') if name == core.DEFAULT_PRESET else name


class Writer(threading.Thread):
    """One thread for all core writes: keeps them in order, coalesces slider floods
    (only the latest value per parameter is sent) and never blocks the UI."""

    def __init__(self):
        super().__init__(daemon=True)
        self.cv = threading.Condition()
        self.params, self.jobs = {}, []

    def param(self, name, value):
        with self.cv:
            self.params[name] = value
            self.cv.notify()

    def call(self, fn, *args, done=None, apply_state=False):
        with self.cv:
            if apply_state:
                self.params.clear()  # the full state being applied already holds the latest values
            self.jobs.append((fn, args, done))
            self.cv.notify()

    def run(self):
        while True:
            with self.cv:
                while not (self.params or self.jobs):
                    self.cv.wait()
                jobs, self.jobs = self.jobs, []
                params, self.params = self.params, {}
            for fn, args, done in jobs:
                r = safe(fn, *args)
                if done:
                    GLib.idle_add(lambda d=done, r=r: d(r) and False)
            for name, value in params.items():
                safe(core.set_param, name, value)
            if params:
                time.sleep(PARAM_GAP)


def get(state, name):
    if name == 'power':
        return state['power']
    if name in core.EFFECTS:
        return state['effects'][name]
    if name in core.LEVELS:
        return state['levels'][name]
    return state['eq'][int(name[2:]) - 1]['gain']


def put(state, name, value):
    if name == 'power':
        state['power'] = value
    elif name in core.EFFECTS:
        state['effects'][name] = value
    elif name in core.LEVELS:
        state['levels'][name] = value
    else:
        state['eq'][int(name[2:]) - 1]['gain'] = value


def take(dst, src, names):
    """Copy only the named parameters: two programs that change different ones must not undo each other."""
    for n in names:
        if n in EQ:
            dst['eq'][EQ.index(n)] = dict(src['eq'][EQ.index(n)])
        elif n in ('preset', 'output', 'lang'):
            dst[n] = src[n]
        else:
            put(dst, n, get(src, n))


def save_state(state, names):
    with core.edit_state() as disk:
        take(disk, state, names)
    return True


def save_preset(name, state):
    try:
        return core.save_preset(name, state)
    except OSError as e:
        return e


def freq_text(hz):
    return '%gk' % round(hz / 1000, 1) if hz >= 1000 else '%g' % round(hz, 1)


class App(Gtk.Application):
    def __init__(self):
        super().__init__(application_id='org.fxsound.FxSound')
        self.win = None

    def do_activate(self):
        if not self.win:
            self.build()
        self.win.present()

    # ---------- UI ----------
    def build(self):
        Gtk.Settings.get_default().set_property('gtk-application-prefer-dark-theme', True)
        self.state = safe(core.load_state) or core.default_state()
        i18n.use(self.state.get('lang') or i18n.detect())
        Gtk.Widget.set_default_direction(Gtk.TextDirection.RTL if i18n.rtl() else Gtk.TextDirection.LTR)
        self.writer = Writer()
        self.writer.start()
        self.syncing = False  # True while widgets are set from state (suppresses their handlers)
        self.save_id = 0
        self.dirty, self.saving = set(), set()  # parameters changed here: not saved yet / being written now
        self.marked = False  # True while the first row of preset_box is "NAME *"
        self.node_id = None
        self.polling = False
        self.presets = []
        self.outs = None
        self.timer = 0
        self.dump = None

        w = self.win = Gtk.ApplicationWindow(application=self, title='FxSound')
        w.set_default_size(720, 680)
        if os.path.exists(ICON):
            w.set_icon_from_file(ICON)
        w.connect('delete-event', lambda *a: w.hide() or True)
        w.connect('map', self.on_map)
        w.connect('unmap', self.on_unmap)
        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=10, margin=14)
        w.add(box)

        top = Gtk.Box(spacing=8)
        self.power = Gtk.Switch(valign=Gtk.Align.CENTER, tooltip_text=t('tip.power'))
        self.power.connect('notify::active', self.on_power)
        top.pack_start(Gtk.Label(label=t('power')), False, False, 0)
        top.pack_start(self.power, False, False, 0)
        top.pack_start(Gtk.Label(label=t('preset')), False, False, 6)
        self.preset_box = Gtk.ComboBoxText(tooltip_text=t('tip.preset'))
        self.preset_box.connect('changed', self.on_preset)
        top.pack_start(self.preset_box, True, True, 0)
        save = Gtk.Button(label=t('save_as'))
        save.connect('clicked', self.on_save_as)
        top.pack_start(save, False, False, 0)
        self.delete = Gtk.Button.new_from_icon_name('user-trash-symbolic', Gtk.IconSize.BUTTON)
        self.delete.set_tooltip_text(t('tip.delete'))
        self.delete.get_accessible().set_name(t('delete'))
        self.delete.set_sensitive(False)
        self.delete.connect('clicked', self.on_delete)
        self.preset_box.connect('changed', lambda b: self.delete.set_sensitive(core.is_user_preset(b.get_active_id())))
        top.pack_start(self.delete, False, False, 0)
        self.lang_box = Gtk.ComboBoxText(tooltip_text=t('tip.language'))
        for code, name in i18n.LANGS.items():
            self.lang_box.append(code, name)
        self.lang_box.set_active_id(i18n.current())
        self.lang_box.connect('changed', self.on_lang)
        top.pack_start(self.lang_box, False, False, 0)
        box.pack_start(top, False, False, 0)

        out = Gtk.Box(spacing=8)
        out.pack_start(Gtk.Label(label=t('output')), False, False, 0)
        self.output_box = Gtk.ComboBoxText(tooltip_text=t('tip.output'))
        self.output_box.connect('changed', self.on_output)
        out.pack_start(self.output_box, True, True, 0)
        box.pack_start(out, False, False, 0)

        self.scales = {}
        mix = Gtk.Frame()  # what is said / what is in front / what is around: the sliders for movies
        mix.add(self.slider_grid(('voice',) + core.LEVELS, margin=8))
        box.pack_start(mix, False, False, 0)
        box.pack_start(self.slider_grid([e for e in core.EFFECTS if e != 'voice']), False, False, 0)

        eq = Gtk.Box(spacing=4, homogeneous=True)
        eq.set_direction(Gtk.TextDirection.LTR)  # bass on the left and "-2.0" (not "2.0-") in RTL languages too
        self.freq_labels = []
        for name in EQ:
            col = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=2)
            s = Gtk.Scale.new_with_range(Gtk.Orientation.VERTICAL, -12, 12, 0.5)
            s.set_direction(Gtk.TextDirection.LTR)
            s.set_inverted(True)
            s.set_vexpand(True)
            s.add_mark(0, Gtk.PositionType.LEFT, None)
            s.connect('value-changed', self.on_scale, name, 1)
            lab = Gtk.Label()
            col.pack_start(s, True, True, 0)
            col.pack_start(lab, False, False, 0)
            eq.pack_start(col, True, True, 0)
            self.scales[name] = s
            self.freq_labels.append(lab)
        box.pack_start(eq, True, True, 0)

        bottom = Gtk.Box(spacing=8)
        self.status_label = Gtk.Label(label=t('status.checking'), xalign=0, wrap=True)
        bottom.pack_start(self.status_label, True, True, 0)
        bottom.pack_start(Gtk.Label(label=t('default')), False, False, 0)
        self.default = Gtk.Switch(valign=Gtk.Align.CENTER,
                                  tooltip_text=t('tip.default'))
        self.default.connect('notify::active', self.on_default)
        bottom.pack_start(self.default, False, False, 0)
        reset = Gtk.Button(label=t('reset'), tooltip_text=t('tip.reset'))
        reset.connect('clicked', self.on_reset)
        bottom.pack_start(reset, False, False, 0)
        box.pack_start(bottom, False, False, 0)

        self.build_tray()
        self.sync_widgets()
        box.show_all()
        in_thread(core.list_presets, done=self.got_presets)
        self.got_outputs([])  # the first status fills it
        safe(self.watch_state)
        safe(self.watch_default)

    def slider_grid(self, names, **props):
        grid = Gtk.Grid(column_spacing=10, row_spacing=2, **props)
        for row, name in enumerate(names):
            db = name in core.LEVELS
            s = Gtk.Scale.new_with_range(Gtk.Orientation.HORIZONTAL, *((-24, 12, 0.5) if db else (0, 10, 0.1)))
            if db:
                s.add_mark(0, Gtk.PositionType.BOTTOM, None)
            s.set_hexpand(True)
            s.set_value_pos(Gtk.PositionType.RIGHT)
            s.connect('value-changed', self.on_scale, name, 1 if db else 0.1)
            s.set_direction(Gtk.TextDirection.LTR)  # "right = more" in every language, also RTL
            s.set_tooltip_text(t('hint.' + name))
            grid.attach(Gtk.Label(label=t('effect.' + name), xalign=0,
                                  tooltip_text=t('hint.' + name)), 0, row, 1, 1)
            grid.attach(s, 1, row, 1, 1)
            self.scales[name] = s
        return grid

    def build_tray(self):
        self.tray_power = Gtk.CheckMenuItem(label=t('tray.onoff'))
        self.tray_power.connect('toggled', lambda m: self.syncing or self.power.set_active(m.get_active()))
        self.tray_presets = Gtk.Menu()
        if not AppIndicator:
            return
        menu = Gtk.Menu()
        show = Gtk.MenuItem(label=t('tray.show'))
        show.connect('activate', lambda *a: self.win.present())
        presets = Gtk.MenuItem(label=t('tray.presets'))
        presets.set_submenu(self.tray_presets)
        quit_ = Gtk.MenuItem(label=t('tray.quit'))
        quit_.connect('activate', lambda *a: self.quit_app())
        for item in (show, self.tray_power, presets, Gtk.SeparatorMenuItem(), quit_):
            menu.append(item)
        menu.show_all()
        self.ind = AppIndicator.Indicator.new('fxsound', ICON, AppIndicator.IndicatorCategory.APPLICATION_STATUS)
        self.ind.set_status(AppIndicator.IndicatorStatus.ACTIVE)
        self.ind.set_title('FxSound')
        self.ind.set_menu(menu)

    def sync_widgets(self):
        self.syncing = True
        on = bool(self.state['power'])
        self.power.set_active(on)
        self.tray_power.set_active(on)
        for name, s in self.scales.items():
            s.set_value(get(self.state, name) * (10 if name in core.EFFECTS else 1))
        for name, band, lab in zip(EQ, self.state['eq'], self.freq_labels):
            lab.set_text(freq_text(band['freq']))
            hint = eq_hint(band['freq'])  # band frequency differs per preset
            lab.set_tooltip_text(hint)
            self.scales[name].set_tooltip_text(hint)
        self.syncing = False

    # ---------- handlers ----------
    def changed(self, *names):
        self.dirty.update(names)
        if self.save_id:
            GLib.source_remove(self.save_id)
        self.save_id = GLib.timeout_add(500, self.save)

    def save(self):
        if self.saving:
            return True  # the previous write still runs: try again in 0.5 s
        self.save_id = 0
        names = self.saving = self.dirty
        self.dirty = set()

        def done(ok):
            self.saving = set()
            if not ok:
                self.dirty |= names  # goes out with the next save
        self.writer.call(save_state, copy.deepcopy(self.state), names, done=done)
        return False

    def apply(self):
        self.writer.call(core.apply, copy.deepcopy(self.state), apply_state=True)

    def on_power(self, sw, _):
        on = sw.get_active()
        self.syncing, was = True, self.syncing
        self.tray_power.set_active(on)
        self.syncing = was
        if was:
            return
        self.state['power'] = on
        self.writer.param('power', 1.0 if on else 0.0)
        self.changed('power')

    def on_scale(self, s, name, k):
        if self.syncing:
            return
        v = round(s.get_value() * k, 3)
        put(self.state, name, v)
        self.writer.param(name, v)
        self.changed(name)
        if self.preset_box.get_active_id() not in (None, '*'):
            self.show_preset()  # not that preset any more

    def on_reset(self, _):
        d = core.default_state()
        self.state.update({k: d[k] for k in ('effects', 'levels', 'eq', 'preset')})
        self.sync_widgets()
        self.show_preset()
        self.apply()
        self.changed(*PRESET)

    def on_preset(self, box):
        if self.syncing or box.get_active_id() in (None, '*'):
            return
        self.load_preset(self.active_preset(), box.get_active_id())

    def active_preset(self):
        path = self.preset_box.get_active_id()
        return next((n for n, p in self.presets if p == path), None)

    def load_preset(self, name, path):
        def done(p):
            if p:
                self.state.update(p)
                self.state['preset'] = name
                self.sync_widgets()
                self.apply()
                self.changed(*PRESET)
            self.show_preset()
        self.writer.call(core.load_preset, path, done=done)  # in order: of two quick picks the last one wins

    def on_save_as(self, _):
        d = Gtk.Dialog(title=t('dlg.save_title'), transient_for=self.win, modal=True)
        d.add_buttons(t('dlg.cancel'), Gtk.ResponseType.CANCEL, t('dlg.save'), Gtk.ResponseType.OK)
        d.set_default_response(Gtk.ResponseType.OK)
        entry = Gtk.Entry(text=preset_label(self.state.get('preset') or ''), activates_default=True, margin=10)
        d.get_content_area().add(entry)
        d.show_all()
        name = ' '.join(entry.get_text().split()) if d.run() == Gtk.ResponseType.OK else ''  # as core.save_preset does
        d.destroy()
        if name == preset_label(core.DEFAULT_PRESET):
            name = core.DEFAULT_PRESET
        if name:
            self.writer.call(save_preset, name, copy.deepcopy(self.state), done=lambda r: self.saved_preset(name, r))

    def saved_preset(self, name, result):
        if not isinstance(result, str):
            d = Gtk.MessageDialog(transient_for=self.win, modal=True, message_type=Gtk.MessageType.ERROR,
                                  buttons=Gtk.ButtonsType.CLOSE, text='%s: %s' % (t('dlg.save_title'), name),
                                  secondary_text=str(result))
            d.connect('response', lambda d, _: d.destroy())
            d.show()
            return
        self.state['preset'] = name
        self.changed('preset')
        in_thread(core.list_presets, done=self.got_presets)

    def on_delete(self, _):
        name, path = self.active_preset(), self.preset_box.get_active_id()
        d = Gtk.MessageDialog(transient_for=self.win, modal=True, message_type=Gtk.MessageType.QUESTION,
                              text='%s: %s' % (t('delete'), preset_label(name)), secondary_text=t('tip.delete'))
        d.add_buttons(t('dlg.cancel'), Gtk.ResponseType.CANCEL, t('delete'), Gtk.ResponseType.OK)
        ok = d.run() == Gtk.ResponseType.OK
        d.destroy()
        if ok:
            self.delete_preset(name, path)

    def delete_preset(self, name, path):
        def done(presets):
            self.got_presets(presets)
            original = dict(self.presets).get(name)
            if original:
                self.load_preset(name, original)
        self.writer.call(core.delete_preset, path, done=lambda _: in_thread(core.list_presets, done=done))

    def got_presets(self, presets):
        self.presets = presets or []
        self.syncing = True
        self.preset_box.remove_all()
        self.marked = False
        for c in self.tray_presets.get_children():
            self.tray_presets.remove(c)
        for name, path in self.presets:
            self.preset_box.append(path, preset_label(name))
            item = Gtk.MenuItem(label=preset_label(name))
            item.connect('activate', lambda _, n=name, p=path: self.select_preset(n, p))
            self.tray_presets.append(item)
        self.tray_presets.show_all()
        self.syncing = False
        self.show_preset()

    def show_preset(self):
        """Select state['preset'] in the combo without loading it again.
        If the sliders were moved since, select an extra row "NAME *": picking NAME then brings the preset back."""
        name = self.state.get('preset')
        path = dict(self.presets).get(name)
        preset = path and core.load_preset(path)
        self.syncing = True
        if self.marked:
            self.preset_box.remove(0)
        self.marked = bool(preset) and core._fac_text('', preset) != core._fac_text('', self.state)
        if self.marked:
            self.preset_box.insert(0, '*', preset_label(name) + ' *')
        if path is None or not self.preset_box.set_active_id('*' if self.marked else path):
            self.preset_box.set_active(-1)
        self.syncing = False

    def select_preset(self, name, path):
        self.syncing = True
        self.preset_box.set_active_id(path)
        self.syncing = False
        self.load_preset(name, path)

    def got_outputs(self, outs):
        self.outs = outs
        self.syncing = True
        self.output_box.remove_all()
        self.output_box.append('', t('output.auto'))
        for name, desc in outs or []:
            self.output_box.append(name, desc)
        if not self.output_box.set_active_id(self.state.get('output') or ''):
            self.output_box.set_active_id('')
        self.syncing = False

    def on_output(self, box):
        if self.syncing or box.get_active_id() is None:
            return
        self.state['output'] = box.get_active_id() or None
        self.writer.call(core.set_output, self.state['output'])
        self.changed('output')

    def on_default(self, sw, _):
        if not self.syncing:
            self.writer.call(core.make_default, sw.get_active())

    # ---------- changes made by fxsound-ctl ----------
    def watch_state(self):
        """File events instead of polling: they also keep the tray right while the window is hidden."""
        f = Gio.File.new_for_path(str(core._config() / 'state.json'))
        os.makedirs(core._config(), exist_ok=True)
        self.monitor = f.monitor_file(Gio.FileMonitorFlags.NONE, None)
        self.monitor.connect('changed', lambda m, f, other, event:
                             event == Gio.FileMonitorEvent.DELETED or self.got_disk(safe(core.load_state)))

    def got_disk(self, disk):
        """Take over what fxsound-ctl saved, except the parameters moved here and not written yet."""
        if not disk:
            return
        old = copy.deepcopy(self.state)
        take(self.state, disk, set(SHARED) - self.dirty - self.saving)
        if self.state == old:
            return
        self.sync_widgets()
        self.show_preset()
        self.got_outputs(self.outs)
        if self.state['preset'] and self.preset_box.get_active_id() is None:  # new: fxsound-ctl preset save
            in_thread(core.list_presets, done=self.got_presets)

    # ---------- device picked in the system settings ----------
    def watch_default(self):
        """Events instead of polling, also while the window is hidden.
        pw-dump, because "pw-metadata -m" goes deaf when WirePlumber restarts; setpriv, so that it dies with the app."""
        self.dump = Gio.Subprocess.new(['setpriv', '--pdeathsig', 'TERM', 'pw-dump', '-m', 'default'],
                                       Gio.SubprocessFlags.STDOUT_PIPE | Gio.SubprocessFlags.STDERR_SILENCE)
        self.read_default(Gio.DataInputStream.new(self.dump.get_stdout_pipe()))

    def read_default(self, out, res=None):
        if res:
            line = (safe(out.read_line_finish_utf8, res) or [None])[0]
            if line is None:  # PipeWire went away
                self.dump.force_exit()
                GLib.timeout_add_seconds(3, lambda: safe(self.watch_default))
                return
            pick = PICKED.search(line)
            if pick:
                self.writer.call(core.follow_default, pick[1])
        out.read_line_async(GLib.PRIORITY_DEFAULT, None, self.read_default)

    # ---------- service status ----------
    def on_map(self, _):
        self.poll()
        self.timer = GLib.timeout_add_seconds(POLL_S, self.poll)

    def on_unmap(self, _):
        if self.timer:
            GLib.source_remove(self.timer)
            self.timer = 0

    def poll(self):
        gdk = self.win.get_window()
        if gdk and gdk.get_state() & Gdk.WindowState.ICONIFIED:  # minimized windows stay mapped
            return True
        if not self.polling:  # never stack status calls if PipeWire hangs
            self.polling = True
            in_thread(core.status, done=self.got_status)
        return True

    def got_status(self, st):
        self.polling = False
        st = st or {}
        running = bool(st.get('running'))
        self.status_label.set_text(t('status.loop') if st.get('loop') else t('status.stopped') if not running else
                                   '%s %s' % (t('status.bypass'), ', '.join(st['bypass'])) if st.get('bypass') else t('status.running'))
        self.syncing = True
        self.default.set_active(bool(st.get('default_sink_is_fx')))
        self.syncing = False
        if st.get('outputs') and st['outputs'] != self.outs:
            self.got_outputs(st['outputs'])  # headphones or HDMI plugged in or out
        node = st.get('node_id') if running else None
        if node is not None and node != self.node_id:
            self.apply()  # node (re)appeared: push our state to it
            self.writer.call(core.follow_default)  # a device picked before that, or none at all (first start)
        self.node_id = node

    def quit_app(self):
        for d in Gtk.Window.list_toplevels():
            if isinstance(d, Gtk.Dialog):
                d.response(Gtk.ResponseType.CANCEL)  # an open dialog runs its own loop and would hold the exit
        if self.save_id:
            GLib.source_remove(self.save_id)
            self.save_id = 0
        if self.dump:
            self.dump.force_exit()  # on_lang keeps this process, so --pdeathsig does not fire
        written = threading.Event()  # through the writer: an older save still queued there must not land last
        self.writer.call(save_state, copy.deepcopy(self.state), self.dirty | self.saving)
        self.writer.call(written.set)
        if not written.wait(5):  # PipeWire hangs
            safe(save_state, self.state, self.dirty | self.saving)
        self.quit()

    def on_lang(self, box):
        code = box.get_active_id()
        if code and code != i18n.current():
            self.state['lang'] = code
            self.dirty.add('lang')
            self.quit_app()
            # Restart is simpler and safer than relabelling every widget; state is already saved.
            os.execv(sys.executable, [sys.executable] + sys.argv)


def main():
    return App().run(sys.argv)


if __name__ == '__main__':
    sys.exit(main())
