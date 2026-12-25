# FxSound Voice 1.0.1

**English** | [Русский](README.ru.md)

Hear the words in movies, not just the music and explosions.

## Why

I simply got tired of movies where the background and rear sounds are louder than the voices. So we took the old open-source [FxSound](https://github.com/fxsound2/fxsound-app) and reworked it for movies.

To our ears it sounds better than before, especially on old TVs.

**This is a beta.** We have tested it, but it still needs work and may have bugs.

## What is new compared to FxSound

- **Voice:** words get louder (up to +20 dB), everything else goes down only a little (-2 dB at most).
- **Front Sounds and Background Sounds:** separate volume for each.
- **Movie Voice:** a ready preset for movies. You can adjust any preset and save it.
- **Dynamic Boost:** raises the whole sound by a constant amount, +10 dB at 5 and +40 dB at 10. Only peaks are limited.
- **No volume pumping:** the boost stays where you set it.
- **Lower CPU load:** about 10 times less than the original with the window behind a browser. Measured in Wine, not on real Windows yet.
- **Bug fixes:** a loud click when switching presets, sound lost after a crash, lost settings and more.
- **Linux version** (PipeWire), which did not exist before.

## New in 1.0.1

- Voice is now applied last, so other effects no longer distort the lifted words. The sound stays clean at higher settings.
- Raising Voice no longer pulls music and effects down by 6 dB.
- Dynamic Boost works over its whole range. Before, it did almost nothing above 6.
- The Movie Voice preset is set up again by ear.
- Windows: a new window, the same as on Linux. Sliders move in steps of 0.1, each one has a tooltip that explains it, and there are 32 presets.
- Windows: if you had overwritten the Movie Voice preset, your version stays in the list as "Movie Voice (old)".
- Linux: when you choose speakers or HDMI in the system settings, FxSound follows. Before, the sound bypassed it and the sliders did nothing.
- About 20 bug fixes on Windows and Linux.

## Install

The files are in [downloads](downloads).

**Windows 10 and 11, 64-bit:** run `FxSound-Voice-1.0.1.exe`, it installs everything by itself. The driver is included, the regular FxSound is not needed. If the driver is not installed yet, Windows asks for permission once: click Yes. The file is not signed, so Windows may warn about an unknown publisher. The app icon first hides under the "^" arrow near the clock. The app has 10 languages, but installer messages are only in Russian for now.

**Linux (Debian 13, Ubuntu 24.04, Mint 22, Kali and newer):**

```bash
sudo apt install ./FxSound-Voice-1.0.1-amd64.deb
systemctl --user start fxsound
```

Then open FxSound from the menu. It becomes the default output by itself.

**For a movie**, choose the Movie Voice preset. Words too quiet: raise Voice. Background too loud: lower Background Sounds.

## Known limits

- Music in the center of the sound gets louder together with the voice.
- In very loud scenes Voice adds less, because there is no headroom left.
- The sound stops for about half a second when you switch speakers or headphones.
- Version 1.0.1 was tested on Kali Linux and, for Windows, only in Wine. Version 1.0 beta also ran on one Windows 10 computer. Other systems may behave differently.

Found a bug on Windows? Attach `%APPDATA%\FxSound\fxsound.log`.

## ❤️ Thank you

USDT (TRC20):

```
TBtzcAiWroHQuvURrwjMXiRh4uG3Yfru7j
```

Bitcoin (BTC):

```
bc1qe0k47qldcerlry70xm88x7p4fjle2xxjt5tyef
```

## Credits and license

Based on [FxSound](https://github.com/fxsound2/fxsound-app), © FxSound LLC and contributors. Modified in December 2026. This is an unofficial version, not affiliated with FxSound LLC. The FxSound Audio Enhancer driver is included unchanged. The Windows app uses the DejaVu Sans font ([license](source/fxsound/Project/DejaVuSans.LICENSE.txt)).

This is a non-commercial project: it is free, and we ask you not to sell it. The license is the same as the original: [AGPL-3.0](LICENSE). The source code is in [source](source). To build for Windows, run `windows/build.sh`; for Linux, `source/linux/packaging/build-pkg.sh deb`.
