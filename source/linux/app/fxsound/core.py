"""FxSound for Linux: state, .fac presets and PipeWire control. AGPL-3.0.

Every PipeWire call has a timeout and reports failure as False / empty result,
so the CLI and GUI keep working while the fxsound_sink node is absent.
"""
import contextlib
import fcntl
import json
import os
import subprocess
import threading
from pathlib import Path

EFFECTS = ("fidelity", "ambience", "surround", "dynboost", "bass", "voice")
LEVELS = ("front", "back")  # dB, -24..12, 0 = unchanged
EQ_BANDS = 10
# k10BandDefaultFreqs in dsp/ptutil/DspUtil/GraphicEq/GraphicEqSet.cpp
DEFAULT_EQ_FREQS = [62.5, 115.734, 214.311, 396.85, 734.867, 1360.79, 2519.84, 4666.12, 8640.48, 16000.0]
SINK, OUTPUT = "fxsound_sink", "fxsound_output"
DEFAULT_PRESET = "Movie Voice"  # user's choice: first-run state and first in the preset list
PARAMS = ("power",) + EFFECTS + tuple("eq%d" % i for i in range(1, 11)) + tuple("eqf%d" % i for i in range(1, 11)) + LEVELS

# .fac layout, from dsp/DfxDspPreset.cpp (DFXG_VALS_*_INDEX): effect -> "Main N" line.
# Values are MIDI 0..127, linear to the UI 0..1 (qntIToR/qntRToI with MIDI_MAX_VALUE 127).
# "Main 2" is unused by the original app (0 in all its presets); FxSound for Linux/Windows with voice keeps it there.
FAC_MAIN = {"fidelity": 0, "surround": 1, "voice": 2, "ambience": 3, "dynboost": 4, "bass": 5}
FAC_APP_INTS = [1, 1, 1, 1, 1, 0, 2]  # 5 "effect on" flags, headphone off, music mode 2


def _config():
    return Path(os.environ.get("XDG_CONFIG_HOME") or Path.home() / ".config") / "fxsound"


def _preset_dirs():
    data = Path(os.environ.get("XDG_DATA_HOME") or Path.home() / ".local/share")
    repo = Path(__file__).resolve().parents[3] / "bin"
    app = Path(__file__).resolve().parents[1] / "presets"
    return [app, repo / "x64/Factsoft", repo / "BonusPresets", data / "fxsound/presets", _config() / "presets"]


def default_state():
    """State of the DEFAULT_PRESET file (source tree or installed copy); neutral if it is missing."""
    st = {"power": True, "effects": {e: 0.0 for e in EFFECTS}, "levels": dict.fromkeys(LEVELS, 0.0),
          "eq": [{"freq": f, "gain": 0.0} for f in DEFAULT_EQ_FREQS],
          "preset": None, "output": None, "prev_default": None, "lang": None,
          "default": True}  # the user wants FxSound to be the default sink, see follow_default
    for d in _preset_dirs()[::3]:  # <app>/presets, ~/.local/share/fxsound/presets
        p = load_preset(d / (DEFAULT_PRESET + ".fac"))
        if p:
            st.update(p)
            break
    return st


def _num(v, lo, hi, fallback):
    if isinstance(v, bool) or not isinstance(v, (int, float)) or v != v:
        return fallback
    return min(max(float(v), lo), hi)


def _merge(state, raw):
    """Copy valid fields of raw into state; anything missing or malformed keeps state's value."""
    if not isinstance(raw, dict):
        return state
    for k in ("power", "default"):
        if isinstance(raw.get(k), bool):
            state[k] = raw[k]
    eff = raw.get("effects")
    if isinstance(eff, dict):
        # A file saved before voice/front/back existed must sound as it did: neutral, not the default preset.
        eff = {"voice": 0.0, **eff}
        state["levels"] = dict.fromkeys(LEVELS, 0.0)
        for e in EFFECTS:
            state["effects"][e] = _num(eff.get(e), 0.0, 1.0, state["effects"][e])
    lev = raw.get("levels")
    if isinstance(lev, dict):
        for k in LEVELS:
            state["levels"][k] = _num(lev.get(k), -24.0, 12.0, state["levels"][k])
    eq = raw.get("eq")
    if isinstance(eq, list):
        for band, b in zip(state["eq"], eq):
            if isinstance(b, dict):
                band["freq"] = _num(b.get("freq"), 20.0, 20000.0, band["freq"])
                band["gain"] = _num(b.get("gain"), -12.0, 12.0, band["gain"])
    for k in ("preset", "output", "prev_default", "lang"):
        if k in raw and (raw[k] is None or isinstance(raw[k], str)):
            state[k] = raw[k]
    return state


def load_state():
    try:
        raw = json.loads((_config() / "state.json").read_text(encoding="utf-8"))
    except (OSError, ValueError):
        raw = None
    return _merge(default_state(), raw)


def _write_atomic(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name("%s.%d.tmp" % (path.name, threading.get_native_id()))  # GUI threads and CLI may write at once
    try:
        with open(tmp, "w", encoding="utf-8") as f:
            f.write(text)
            f.flush()
            os.fsync(f.fileno())  # without it a power cut can leave an empty file under the final name
        os.replace(tmp, path)
    except OSError:
        tmp.unlink(missing_ok=True)
        raise


def save_state(state):
    _write_atomic(_config() / "state.json", json.dumps(state, indent=1, ensure_ascii=False))


@contextlib.contextmanager
def edit_state():
    """Read, change, write state.json as one step: the window and fxsound-ctl must not undo each other."""
    _config().mkdir(parents=True, exist_ok=True)
    with open(_config() / "state.lock", "w") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        st = load_state()
        yield st
        save_state(st)


# ---------- PipeWire ----------

def _run(*cmd, timeout=2):
    """Return combined output, or None if the command failed or timed out."""
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, errors="replace", timeout=timeout)
    except (OSError, subprocess.SubprocessError):
        return None
    return None if r.returncode else r.stdout + r.stderr


def _dump():
    out = _run("pw-dump")
    try:
        return json.JSONDecoder().raw_decode(out)[0] if out else []  # log lines from stderr may follow the JSON
    except ValueError:
        return []


def _nodes(dump):
    for o in dump:
        if o.get("type") == "PipeWire:Interface:Node":
            yield o["id"], (o.get("info") or {}).get("props") or {}


def _node_id(dump, name):
    return next((i for i, p in _nodes(dump) if p.get("node.name") == name), None)


def _default_sink(dump, key="default.audio.sink"):
    for o in dump:
        if o.get("type") == "PipeWire:Interface:Metadata" and (o.get("props") or {}).get("metadata.name") == "default":
            for m in o.get("metadata") or []:
                if m.get("subject") == 0 and m.get("key") == key:
                    v = m.get("value")
                    return v.get("name") if isinstance(v, dict) else None
    return None


def _looped(dump):
    """True if fxsound_output leads back into fxsound_sink through another app: nothing reaches the speakers."""
    nodes = dict(_nodes(dump))
    links = [(i.get("output-node-id"), i.get("input-node-id")) for i in
             (o.get("info") or {} for o in dump if o.get("type") == "PipeWire:Interface:Link")]
    seen, todo = set(), [b for a, b in links if a == _node_id(dump, OUTPUT)]
    while todo:
        n = todo.pop()
        p = nodes.get(n, {})
        if p.get("node.name") == SINK:
            return True
        if n in seen or "device.id" in p:  # real hardware: the sound got out
            continue
        seen.add(n)
        todo += [b for a, b in links if a == n]
        group = p.get("node.link-group")  # the two halves of a filter-chain/loopback are not linked to each other
        todo += [m for m, q in nodes.items() if group and q.get("node.link-group") == group]
    return False


def _bypass(dump):
    """Apps that play straight to a device, e.g. pinned to it in pavucontrol: no slider changes their sound."""
    nodes = dict(_nodes(dump))
    links = [(nodes.get(i.get("output-node-id"), {}), nodes.get(i.get("input-node-id"), {})) for i in
             (o.get("info") or {} for o in dump if o.get("type") == "PipeWire:Interface:Link")]
    return sorted({a.get("application.name") or a.get("node.name") or "?" for a, b in links
                   if a.get("media.class") == "Stream/Output/Audio" and "node.link-group" not in a  # not a filter-chain, ours included
                   and b.get("media.class") == "Audio/Sink" and b.get("node.name") != SINK})


def status():
    dump = _dump()
    sid = _node_id(dump, SINK)
    return {"running": sid is not None, "node_id": sid,
            "default_sink_is_fx": sid is not None and _default_sink(dump) == SINK,
            "loop": _looped(dump), "bypass": _bypass(dump), "outputs": outputs(dump)}


def _set(pairs):
    body = "{ params = [ %s ] }" % " ".join('"fx:%s" %r' % (k, float(v)) for k, v in pairs)
    # By name, not by id: after a restart the old id can belong to another node, and pw-cli would report success.
    out = _run("pw-cli", "set-param", SINK, "Props", body)
    return out is not None and "Error" not in out  # pw-cli exits 0 even on errors


def apply(state):
    pairs = [("power", 1.0 if state["power"] else 0.0)]
    pairs += [(e, state["effects"][e]) for e in EFFECTS]
    pairs += [("eq%d" % (i + 1), b["gain"]) for i, b in enumerate(state["eq"])]
    pairs += [("eqf%d" % (i + 1), b["freq"]) for i, b in enumerate(state["eq"])]
    pairs += [(k, state["levels"][k]) for k in LEVELS]
    return _set(pairs)


def set_param(name, value):
    return name in PARAMS and _set([(name, value)])


def outputs(dump=None):
    return [(p["node.name"], p.get("node.description") or p.get("node.nick") or p["node.name"])
            for _, p in _nodes(_dump() if dump is None else dump)
            if p.get("media.class") == "Audio/Sink" and p.get("node.name") not in (None, SINK)]


def set_output(node_name):
    dump = _dump()
    oid = _node_id(dump, OUTPUT)
    # No "default" metadata until WirePlumber is up: pw-metadata would then do nothing and still exit 0.
    if oid is None or not any((o.get("props") or {}).get("metadata.name") == "default" for o in dump):
        return False
    if node_name is None:
        _run("pw-metadata", "-d", str(oid), "target.node")  # legacy key; EasyEffects writes both
        return _run("pw-metadata", "-d", str(oid), "target.object") is not None
    return _run("pw-metadata", str(oid), "target.object", node_name) is not None


def _take_default(st, dump, cur):
    sid = _node_id(dump, SINK)
    if sid is None:
        return False
    if cur and cur != SINK:
        st["prev_default"] = cur
    return _run("wpctl", "set-default", str(sid)) is not None


def make_default(on):
    with edit_state() as st:  # held to the end: follow_default in the app must not run in between
        st["default"] = on
        dump = _dump()
        cur = _default_sink(dump)
        if on:
            return _take_default(st, dump, cur)
        if cur != SINK:
            return True
        prev = st["prev_default"]
        sinks = [n for n, _ in outputs()]
        target = prev if prev in sinks else (sinks[0] if sinks else None)
        tid = _node_id(dump, target) if target else None
        return tid is not None and _run("wpctl", "set-default", str(tid)) is not None


def follow_default(pick=None):
    """The user chose the sink `pick` in the system settings (None: look the choice up). It made FxSound a bystander,
    so play to that device and become the default again, unless the user switched "default" off."""
    if pick == SINK:
        return False
    with edit_state() as st:
        dump = _dump()
        # Not default.audio.sink: that one also falls back to the speakers when our service restarts.
        pick = pick or _default_sink(dump, "default.configured.audio.sink")
        if not st["default"] or _node_id(dump, SINK) is None or pick == SINK:
            return False
        if pick:
            if pick not in dict(outputs(dump)) or not set_output(pick):
                return False
            st["output"] = pick
        return _take_default(st, dump, pick or _default_sink(dump))


# ---------- .fac presets ----------

def _parse_fac(text):
    """Mirror of valsRead() in dsp/ptutil/VALS/Valsfile.cpp: fixed line order, number before ':'."""
    lines = text.splitlines()
    pos = 1
    def num():
        nonlocal pos
        pos += 1
        return float(lines[pos - 1].split(":")[0])
    version = num()
    name = lines[pos].strip(); pos += 1
    double = int(num()) if version > 1 else 0
    elements = int(num())
    main = []
    for _ in range(6):
        main.append(int(num()))
        pos += double
    pos += elements * (1 + 7 * (1 + double))
    n_int, n_real, n_str = int(num()), int(num()), int(num())
    pos += n_int + n_real + 2 * n_str
    eq = [{"freq": f, "gain": 0.0} for f in DEFAULT_EQ_FREQS]
    if version >= 9:
        n_bands = int(num())
        pos += 1  # EQ on/off flag
        # shortcut: files with != 10 bands are truncated/padded, not resampled like DfxDspEq.cpp; upgrade if such presets show up.
        for i in range(n_bands):
            pos += 1  # "Band N"
            freq, gain = num(), num()
            if i < EQ_BANDS:
                eq[i] = {"freq": _num(freq, 20.0, 20000.0, eq[i]["freq"]), "gain": _num(gain, -12.0, 12.0, 0.0)}
    levels = dict.fromkeys(LEVELS, 0.0)
    for line in lines[pos:]:  # our tail after the EQ; the original app does not write it
        v, _, label = line.partition(":")
        for k in LEVELS:
            if label.strip() == k.title() + " Level":
                levels[k] = _num(float(v), -24.0, 12.0, 0.0)
    eff = {e: min(max(main[i], 0), 127) / 127 for e, i in FAC_MAIN.items()}
    if version < 3:
        eff["bass"] = 0.0
    return {"effects": {e: eff[e] for e in EFFECTS}, "levels": levels, "eq": eq, "preset": name}


def load_preset(path):
    """Partial state {effects, levels, eq, preset}; {} if the file is unreadable or malformed."""
    try:
        return _parse_fac(Path(path).read_text(encoding="utf-8", errors="replace"))
    except (OSError, ValueError, IndexError, OverflowError):  # OverflowError: int(inf)
        return {}


def _fac_text(name, state):
    main = [0] * 6
    for e, i in FAC_MAIN.items():
        main[i] = int(min(max(state["effects"][e], 0.0), 1.0) * 127 + 0.5)
    out = ["CLASS1 : Effect Type", "9: Version", name, "0: Double Params Flag", "1: Total number of elements"]
    out += ["%d: Main %d" % (v, i) for i, v in enumerate(main)]
    out += ["0: Element Number"] + ["   0: Param %d" % i for i in range(7)]
    out += ["7: Number of Application Dependent Integers", "0: Number of Application Dependent Reals",
            "0: Number of Application Dependent Strings"]
    out += ["%d: Integer[%d]" % (v, i) for i, v in enumerate(FAC_APP_INTS)]
    out += ["%d: Number of EQ Bands" % EQ_BANDS, "1: On/Off Flag"]
    for i, b in enumerate(state["eq"]):
        out += ["Band %d" % (i + 1), "   %g: CF" % b["freq"], "   %g: Boost/Cut" % b["gain"]]
    if any(state["levels"].values()):  # neutral presets stay identical to the original format
        out += ["%g: %s Level" % (state["levels"][k], k.title()) for k in LEVELS]
    return "\n".join(out) + "\n"


def save_preset(name, state):
    name = " ".join(name.split())  # the name is one line of the file
    fname = name.replace("/", "_").lstrip(".").encode()[:230].decode(errors="ignore") or "preset"  # NAME_MAX is 255 bytes
    path = _config() / "presets" / (fname + ".fac")
    _write_atomic(path, _fac_text(name, state))
    return str(path)


def is_user_preset(path):
    return bool(path) and Path(path).parent == _config() / "presets"


def delete_preset(path):
    """Delete a preset saved by the user; a built-in one with the same name shows up again."""
    if is_user_preset(path):
        Path(path).unlink(missing_ok=True)


def list_presets():
    found = {}
    for d in _preset_dirs():  # later dirs (user presets) override earlier ones with the same name
        for f in sorted(d.glob("*.fac"), key=lambda f: (f.stem.isdecimal() and int(f.stem), f.stem)) if d.is_dir() else []:
            p = load_preset(f)
            if p:
                found[p["preset"] or f.stem] = str(f)
    return sorted(found.items(), key=lambda kv: kv[0] != DEFAULT_PRESET)  # stable: default first
