Install / Установка:

- Debian, Ubuntu, Mint, Pop!_OS, Kali: `sudo apt install ./fxsound-linux_*_amd64.deb`
- Fedora, Nobara: `sudo dnf install ./fxsound-linux-*.x86_64.rpm`
- Arch, Manjaro, CachyOS: `linux/packaging/arch/PKGBUILD` (`makepkg -si`)
- Other distros with PipeWire / другие: `linux/install.sh` from source

Then log out and back in (or run `systemctl --user start fxsound`), open **FxSound** from the menu and turn on **"Default output"**.
После установки перезайдите в систему (или `systemctl --user start fxsound`), откройте **FxSound** и включите **«Звук по умолчанию»**.
