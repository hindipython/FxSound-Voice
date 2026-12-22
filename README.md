# FxSound Voice 1.0 beta

**English** | [Русский](README.ru.md)

Hear the words in movies, not just the music and explosions.

## Why

I simply got tired of movies where the background and rear sounds are louder than the voices. So we took the old open-source [FxSound](https://github.com/fxsound2/fxsound-app) and reworked it for movies.

To our ears it sounds better than before, especially on old TVs.

**This is a beta.** We have tested it, but it still needs work and may have bugs.

## What is new compared to FxSound

- **Voice:** words get louder (up to +10 dB), everything else gets quieter (down to -6 dB).
- **Front Sounds and Background Sounds:** separate volume for each.
- **Movie Voice:** a ready preset for movies. You can adjust any preset and save it.
- **No volume pumping:** the boost stays where you set it.
- **Lower CPU load:** about 10 times less than the original with the window behind a browser. Measured in Wine, not on real Windows yet.
- **Bug fixes:** a loud click when switching presets, sound lost after a crash, lost settings and more.
- **Linux version** (PipeWire), which did not exist before.

## Install

The files are in [downloads](downloads).

**Windows 10 and 11, 64-bit:** run `FxSound-Voice-1.0-beta.exe`, it installs everything by itself. The driver is included, the regular FxSound is not needed. If the driver is not installed yet, Windows asks for permission once: click Yes. The file is not signed, so Windows may warn about an unknown publisher. The app icon first hides under the "^" arrow near the clock. The app speaks English, but installer messages are only in Russian for now.

**Linux (Debian 13, Ubuntu 24.04, Mint 22, Kali and newer):**

```bash
sudo apt install ./FxSound-Voice-1.0-beta-amd64.deb
systemctl --user start fxsound
```

Then open FxSound from the menu and turn on "Default output".

**For a movie**, choose the Movie Voice preset. Words too quiet: raise Voice. Background too loud: lower Background Sounds.

## Known limits

- Music in the center of the sound gets louder together with the voice.
- The sound stops for about half a second when you switch speakers or headphones.
- Tested on one Windows 10 computer and on Kali Linux. Other systems may behave differently.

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

Based on [FxSound](https://github.com/fxsound2/fxsound-app), © FxSound LLC and contributors. Modified in December 2026. This is an unofficial version, not affiliated with FxSound LLC. The FxSound Audio Enhancer driver is included unchanged.

This is a non-commercial project: it is free, and we ask you not to sell it. The license is the same as the original: [AGPL-3.0](LICENSE). The source code is in [source](source). To build for Windows, run `windows/build.sh`; for Linux, `source/linux/packaging/build-pkg.sh deb`.
