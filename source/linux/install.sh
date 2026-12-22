#!/usr/bin/env bash
# FxSound for Linux: per-user install into ~/.local, no sudo. AGPL-3.0.
# Usage: linux/install.sh [--no-enable] [--uninstall]
set -euo pipefail

SRC=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)   # linux/
REPO=$(dirname "$SRC")
BIN=$HOME/.local/bin
LADSPA=$HOME/.local/lib/ladspa
APP=$HOME/.local/share/fxsound
CONF=$HOME/.config/fxsound
UNIT=$HOME/.config/systemd/user
DESKTOP=$HOME/.local/share/applications/fxsound.desktop
ICON=$HOME/.local/share/icons/hicolor/256x256/apps/fxsound.png

enable=1 uninstall=0
for a in "$@"; do
    case $a in
        --no-enable) enable=0 ;;
        --uninstall) uninstall=1 ;;
        *) echo "usage: $0 [--no-enable] [--uninstall]" >&2; exit 2 ;;
    esac
done

if ((uninstall)); then
    systemctl --user disable --now fxsound.service 2>/dev/null || true
    rm -f "$UNIT/fxsound.service" "$LADSPA/fxsound_ladspa.so" "$CONF/fxsound.conf" \
          "$BIN/fxsound-ctl" "$BIN/fxsound-gui" "$DESKTOP" "$ICON"
    rm -rf "$APP"
    systemctl --user daemon-reload 2>/dev/null || true
    echo "FxSound removed. Settings and user presets are kept in $CONF."
    exit 0
fi

cmake -S "$SRC" -B "$SRC/build" -DCMAKE_BUILD_TYPE=Release
cmake --build "$SRC/build" -j --target fxsound_ladspa

install -Dm755 "$SRC/build/ladspa/fxsound_ladspa.so" "$LADSPA/fxsound_ladspa.so"
install -Dm644 "$SRC/pipewire/fxsound.conf" "$CONF/fxsound.conf"
install -Dm644 "$SRC/systemd/fxsound.service" "$UNIT/fxsound.service"

rm -rf "$APP"   # app-owned copy; user data lives in $CONF
mkdir -p "$APP/presets" "$BIN"
cp -r "$SRC/app/fxsound" "$APP/"
rm -rf "$APP/fxsound/__pycache__"
install -m755 "$SRC/app/fxsound-ctl" "$SRC/app/fxsound-gui" "$APP/"
# Bonus presets first, so linux/app/presets (user's default "Movie Voice") wins on a name clash.
install -m644 "$REPO"/bin/BonusPresets/*.fac "$SRC"/app/presets/*.fac "$APP/presets/"
ln -sfn "$APP/fxsound-ctl" "$BIN/fxsound-ctl"
ln -sfn "$APP/fxsound-gui" "$BIN/fxsound-gui"

install -Dm644 "$SRC/app/fxsound/fxsound.png" "$ICON"
mkdir -p "$(dirname "$DESKTOP")"
# Absolute Exec: ~/.local/bin is not always in the desktop session PATH.
sed "s|^Exec=fxsound-gui|Exec=$BIN/fxsound-gui|" "$SRC/app/fxsound.desktop" > "$DESKTOP"

systemctl --user daemon-reload
if ((enable)); then
    systemctl --user enable fxsound.service
    systemctl --user restart fxsound.service   # restart picks up a rebuilt plugin
fi
echo "FxSound installed. Run: fxsound-gui (or fxsound-ctl --help)."
