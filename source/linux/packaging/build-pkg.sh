#!/usr/bin/env bash
# Package FxSound for Linux. No root needed. AGPL-3.0.
#   build-pkg.sh deb [version]      -> linux/dist/fxsound-linux_<ver>_<arch>.deb  (Debian, Ubuntu, Mint, Pop!_OS, Kali...)
#   build-pkg.sh rpm [version]      -> linux/dist/fxsound-linux-<ver>-1.<arch>.rpm (Fedora, Nobara...)
#   build-pkg.sh stage <dir>        -> install tree into <dir> (used by the Arch PKGBUILD)
set -euo pipefail
umask 022   # the package must not carry the builder's group-writable modes

SRC=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)   # linux/
REPO=$(dirname "$SRC")
MODE=${1:?usage: $0 deb|rpm [version] | stage <dir>}
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
if [ "$MODE" = stage ]; then R=${2:?stage dir}; VER=; else R=$TMP/root; VER=${2:-0.1.0}; fi
SHARE=$R/usr/share/fxsound
STAGE=$TMP

cmake -S "$SRC" -B "$SRC/build" -DCMAKE_BUILD_TYPE=Release
cmake --build "$SRC/build" -j --target fxsound_ladspa

install -Dm755 "$SRC/build/ladspa/fxsound_ladspa.so" "$R/usr/lib/ladspa/fxsound_ladspa.so"
strip --strip-unneeded "$R/usr/lib/ladspa/fxsound_ladspa.so"
install -Dm644 "$SRC/pipewire/fxsound.conf" "$SHARE/fxsound.conf"

mkdir -p "$SHARE/presets" "$R/usr/bin"
cp -r "$SRC/app/fxsound" "$SHARE/"
rm -rf "$SHARE/fxsound/__pycache__"
install -m755 "$SRC/app/fxsound-ctl" "$SRC/app/fxsound-gui" "$SHARE/"
# Bonus presets first, so the default "Movie Voice" wins on a name clash.
install -m644 "$REPO"/bin/BonusPresets/*.fac "$SRC"/app/presets/*.fac "$SHARE/presets/"
ln -s ../share/fxsound/fxsound-ctl "$R/usr/bin/fxsound-ctl"
ln -s ../share/fxsound/fxsound-gui "$R/usr/bin/fxsound-gui"

install -Dm644 "$SRC/app/fxsound.desktop" "$R/usr/share/applications/fxsound.desktop"
install -Dm644 "$SRC/app/fxsound/fxsound.png" "$R/usr/share/icons/hicolor/256x256/apps/fxsound.png"
install -Dm644 "$REPO/LICENSE" "$R/usr/share/doc/fxsound-linux/copyright"

# System paths instead of the per-user ones install.sh uses.
sed -e 's|^Environment=LADSPA_PATH=.*|Environment=LADSPA_PATH=/usr/lib/ladspa|' \
    -e 's|^ExecStart=.*|ExecStart=/usr/bin/pipewire -c /usr/share/fxsound/fxsound.conf|' \
    -e 's|^ExecStartPost=.*|ExecStartPost=-/usr/bin/fxsound-ctl restore|' \
    "$SRC/systemd/fxsound.service" > "$STAGE/fxsound.service"
install -Dm644 "$STAGE/fxsound.service" "$R/usr/lib/systemd/user/fxsound.service"
[ "$MODE" = stage ] && exit 0

# libc floor = newest GLIBC symbol the plugin really uses.
GLIBC=$(objdump -T "$R/usr/lib/ladspa/fxsound_ladspa.so" | grep -oE 'GLIBC_[0-9.]+' | sed 's/GLIBC_//' | sort -Vu | tail -1)
DESC="FxSound audio enhancer for Linux (PipeWire)"
LONG="The original open-source FxSound DSP engine as a PipeWire virtual output
device: dialogue boost with separate front and background levels, fidelity, ambience, 3D surround, dynamic boost, bass boost and a
10-band equalizer, with a GTK tray app and the fxsound-ctl command line tool."
ENABLE='systemctl --global enable fxsound.service >/dev/null 2>&1 || true'
DISABLE='systemctl --global disable fxsound.service >/dev/null 2>&1 || true'
mkdir -p "$SRC/dist"

case $MODE in
deb)
    ARCH=$(dpkg --print-architecture)
    mkdir -p "$R/DEBIAN"
    cat > "$R/DEBIAN/control" <<EOF
Package: fxsound-linux
Version: $VER
Architecture: $ARCH
Maintainer: FxSound for Linux contributors
Section: sound
Priority: optional
Depends: libc6 (>= $GLIBC), libstdc++6, pipewire (>= 1.0), pipewire-bin, libspa-0.2-modules, wireplumber, python3, python3-gi, gir1.2-gtk-3.0
Recommends: gir1.2-ayatanaappindicator3-0.1
Installed-Size: $(du -sk "$R" | cut -f1)
Description: $DESC
$(echo "$LONG" | sed 's/^/ /')
EOF
    # Start with every user's pipewire from the next login.
    printf '#!/bin/sh\nset -e\n[ "$1" = configure ] && %s\nexit 0\n' "$ENABLE" > "$R/DEBIAN/postinst"
    printf '#!/bin/sh\nset -e\n[ "$1" = remove ] && %s\nexit 0\n' "$DISABLE" > "$R/DEBIAN/prerm"
    chmod 755 "$R/DEBIAN/postinst" "$R/DEBIAN/prerm"
    OUT=$SRC/dist/fxsound-linux_${VER}_$ARCH.deb
    dpkg-deb --root-owner-group -Zxz --build "$R" "$OUT" >/dev/null
    ;;
rpm)
    ARCH=$(uname -m)
    cat > "$TMP/fxsound.spec" <<EOF
Name: fxsound-linux
Version: $VER
Release: 1
Summary: $DESC
License: AGPL-3.0-or-later
Requires: glibc >= $GLIBC, libstdc++, pipewire >= 1.0, pipewire-utils, pipewire-libs, wireplumber, python3, python3-gobject, gtk3
Recommends: libayatana-appindicator-gtk3
AutoReqProv: no
%description
$LONG
%install
cp -a "$R/." %{buildroot}/
%post
$ENABLE
%preun
[ \$1 -eq 0 ] && $DISABLE
exit 0
%files
/usr/bin/fxsound-ctl
/usr/bin/fxsound-gui
/usr/lib/ladspa/fxsound_ladspa.so
/usr/lib/systemd/user/fxsound.service
/usr/share/fxsound
/usr/share/applications/fxsound.desktop
/usr/share/icons/hicolor/256x256/apps/fxsound.png
%license /usr/share/doc/fxsound-linux/copyright
EOF
    rpmbuild -bb --quiet --define "_topdir $TMP/rpm" --define "_build_id_links none" "$TMP/fxsound.spec"
    OUT=$SRC/dist/$(basename "$(find "$TMP/rpm/RPMS" -name '*.rpm')")
    cp "$TMP"/rpm/RPMS/*/*.rpm "$OUT"
    ;;
*) echo "unknown mode: $MODE" >&2; exit 2 ;;
esac
echo "$OUT"
