# FxSound for Linux

Port of the open-source [FxSound](https://github.com/fxsound2/fxsound-app) to Linux (PipeWire).
It uses the original FxSound DSP engine; presets are compatible with the Windows app.
Порт открытого FxSound на Linux: оригинальный движок FxSound, те же эффекты и пресеты, что в Windows-версии.

- **For movies: three separate sliders** — Voice (words +2 dB per step, up to +20 dB), Front sounds, Background sounds.
  Voice turns the rest down only a little (-2 dB at 10) and does not follow the speech. Music in the center rises together with the words.
  In very loud moments the lift is smaller, because there is no headroom left. Front sounds leave the pitch range of speech alone
  In plain stereo the background is an estimate: there are no real rear channels
- Effects: Fidelity, Ambience, 3D Surround, Dynamic Boost, Bass Boost, 10-band EQ
- Dynamic Boost raises the whole sound: +10 dB at 5, +40 dB at 10. The boost is constant, only peaks are limited
- Presets in FxSound `.fac` format (compatible with the Windows app), default preset **Movie Voice**
- GTK window with tray icon and hover hints in plain words, `fxsound-ctl` command line
- Runs as a separate PipeWire process: if it crashes, sound keeps playing without effects and it restarts itself
- ~150 KB package, <1% CPU

## Install / Установка

Download a package from [Releases](../../releases):

| Distro | Command |
|---|---|
| Debian 13+, Ubuntu 24.04+, Mint 22+, Pop!_OS 24.04+, Kali | `sudo apt install ./fxsound-linux_*_amd64.deb` |
| Fedora, Nobara | `sudo dnf install ./fxsound-linux-*.x86_64.rpm` |
| Arch, Manjaro, CachyOS, EndeavourOS | `cd linux/packaging/arch && makepkg -si` |
| Any other distro with PipeWire | from source, see below |

After installing, log out and back in (or run `systemctl --user start fxsound`).
Open **FxSound** from the app menu and turn on **Default output** ("Звук по умолчанию").

Requires PipeWire 1.0+ with WirePlumber (default on all current desktop distros).
PulseAudio-only systems are not supported.

### From source (any distro, no root)

Needs `cmake`, `g++`, `python3`, PyGObject with GTK 3.

```bash
git clone <this repo> && cd */linux
./install.sh              # installs into ~/.local and starts the service
./install.sh --uninstall  # removes it (settings in ~/.config/fxsound are kept)
```

## Use / Использование

```bash
fxsound-gui                    # window + tray
fxsound-ctl status
fxsound-ctl default on|off     # route all sound through FxSound / back to speakers
fxsound-ctl on|off             # effects on/off (compare by ear)
fxsound-ctl preset list
fxsound-ctl preset load "Movie Voice"
fxsound-ctl set voice 0.6      # words louder by a fixed amount (0.6 = +12 dB), the rest a little quieter; 0 = as in the original
fxsound-ctl set back -6        # front / back: level of other sounds, dB -24..12, 0 = unchanged
fxsound-ctl set fidelity 0.6   # effects 0..1
fxsound-ctl eq 6 +4            # band 1-10, dB -12..12
fxsound-ctl output list|set <name>
```

## EasyEffects

FxSound and EasyEffects can run together: apps -> EasyEffects -> FxSound -> speakers.
`fxsound_output` carries `target.object = "fxsound_auto"` in `fxsound.conf`, so EasyEffects does not grab it
and the sound always leaves through a real device. Do not remove that line.

If another program still loops the sound back, `fxsound-ctl status` and the window say so. Close that program or
exclude `fxsound_output` in it, then run `fxsound-ctl output default`.

Звук пропал вместе с EasyEffects? Обновите FxSound и перезапустите сервис: `systemctl --user restart fxsound`.

Presets: `voice` is stored in `Main 2` of the `.fac` file, front/back in two lines after the EQ bands.
Presets without them load with these three sliders neutral.

## How it works

```
apps -> "FxSound" virtual sink -> fxsound_ladspa.so (original FxSound DSP) -> your speakers/headphones
```

- `dsp/` — original FxSound engine, built for Linux by `linux/dsp`
- `linux/ladspa` — LADSPA plugin, loaded by PipeWire `filter-chain` (`linux/pipewire/fxsound.conf`)
- `linux/systemd/fxsound.service` — user service, restarts on failure
- `linux/app` — `fxsound-ctl` and the GTK app (Python, no extra dependencies)
- `linux/packaging` — `build-pkg.sh deb|rpm`, Arch PKGBUILD; CI builds packages on tags `linux-v*`.
  A package asks for the glibc its plugin was linked with: build on an old distro (CI uses Ubuntu 22.04) to share it

Build and test:

```bash
cmake -S linux -B linux/build && cmake --build linux/build -j && ctest --test-dir linux/build
python3 -m unittest discover -s linux/app/tests
```

## License

AGPL-3.0, same as FxSound. FxSound is a trademark of FxSound LLC; this is an unofficial port.
