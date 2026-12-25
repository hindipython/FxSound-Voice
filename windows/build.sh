#!/bin/bash
# Builds the Windows x64 program and its installer on Linux with llvm-mingw: bash windows/build.sh
# The result is windows/FxSound-Voice-<version>.exe. The compiler and JUCE are downloaded into $TOOLS once.
# source/ is not modified: it is mirrored to $TOOLS/build and patched there.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
R="$HERE/../source"
VERSION="1.0.1"
TOOLS="${TOOLS:-$HOME/.cache/fxsound-mingw}"
W="$TOOLS/build"; J="$TOOLS/juce/JUCE"; T="$TOOLS/llvm/bin/x86_64-w64-mingw32"
mkdir -p "$TOOLS"

if [ ! -x "$T-clang++" ]; then
  A=llvm-mingw-20261215-ucrt-ubuntu-22.04-x86_64.tar.xz
  curl -sSfL -o "$TOOLS/$A" "https://github.com/mstorsjo/llvm-mingw/releases/download/20261215/$A"
  echo "7f4e94c4c3a22644d55d161c15c3c0cb4aae2373a83af87e460bb8c0af7058be  $TOOLS/$A" | sha256sum -c
  mkdir -p "$TOOLS/llvm"; tar xf "$TOOLS/$A" -C "$TOOLS/llvm" --strip-components=1
fi
[ -d "$J" ] || git clone -q --depth 1 -b 9.0.6 https://github.com/juce-framework/JUCE.git "$J"

rm -rf "$W/src" "$W/obj" "$W/inc"; mkdir -p "$W/src" "$W/obj" "$W/inc" "$W/libs"
cp -r "$R/dsp" "$R/audiopassthru" "$R/fxsound" "$W/src/"
cp -r "$J/modules" "$W/src/juce"

python3 -I - "$W" "$TOOLS/llvm/x86_64-w64-mingw32/include" <<'PY'
import os, pathlib, re, sys
w, sysinc = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
src = w / 'src'
def sub(path, *pairs):
    p = src / path; s = p.read_text(encoding='utf-8-sig')
    for a, b in pairs:
        assert a in s, f'{path}: nothing to patch: {a}'
        s = s.replace(a, b)
    p.write_text(s)

# MSVC reads these as is; clang on a case-sensitive disk needs help.
files = [p for e in ('*.c', '*.cpp', '*.h', '*.H', '*.hpp') for p in src.rglob(e)]
index = {}
for p in files:
    if 'juce' not in p.relative_to(src).parts[0]: index.setdefault(p.name.lower(), p)
have = {p.name for p in files}
inc = re.compile(r'(#[ \t]*include[ \t]*)([<"])([^>"\n]+)([>"])')
for p in files:
    raw = p.read_bytes()
    text = raw.decode('utf-16') if raw[:2] == b'\xff\xfe' else raw.decode('utf-8', 'surrogateescape')
    new = inc.sub(lambda m: m[1] + m[2] + m[3].replace('\\', '/') + m[4], text)
    if new != text or raw[:2] == b'\xff\xfe': p.write_bytes(new.encode('utf-8', 'surrogateescape'))
    for m in inc.finditer(new):
        n = os.path.basename(m[3])
        if n.lower() in index and n not in have:
            t = index[n.lower()]; have.add(n)
            if not (t.parent / n).exists(): (t.parent / n).symlink_to(t.name)
        elif '/' not in m[3] and n != n.lower() and not (sysinc / n).exists() and (sysinc / n.lower()).exists() and n.lower() not in index:
            (w / 'inc' / n).write_text(f'#include <{n.lower()}>\n')

# What mingw-w64 lacks or declares differently.
sub('juce/juce_core/system/juce_TargetPlatform.h', ('#error "MinGW is not supported. Please use an alternative compiler."', ''))
# If the display driver cannot report vertical blank (wine, some basic drivers), JUCE would never paint
sub('juce/juce_gui_basics/native/juce_VBlank_windows.cpp', ('output->WaitForVBlank() == S_OK', 'output->WaitForVBlank() == S_OK || (sleep (16), true)'),
    ('            if (output->WaitForVBlank()', '            if (! Process::isForegroundProcess()) sleep (100); // FxSound: no 60 wakeups a second behind a video\n            if (output->WaitForVBlank()'))
# Two characters in a row that the font lacks: JUCE gave a null text for the second one, wine's dwrite crashed on it (tooltips)
sub('juce/juce_graphics/native/juce_DirectWriteTypeface_windows.cpp', ('''            if (textPosition == 0)
            {
                const auto utf16 = character.toUTF16();
                *textString = utf16.getAddress();
                *textLength = numUtf16Words (utf16);
            }
            else
            {
                // We don't expect this to be hit. If you see this, alert the JUCE team!
                jassertfalse;
                *textString = nullptr;
                *textLength = 0;
            }
''', '''            const auto utf16 = character.toUTF16();
            const auto numWords = numUtf16Words (utf16);
            const auto start = jmin (textPosition, numWords);
            *textString = start < numWords ? utf16.getAddress() + start : nullptr;
            *textLength = numWords - start;
'''))
sub('juce/juce_graphics/native/juce_Direct2DGraphicsContext_windows.cpp',
    ('ComSmartPtr<IDWriteRenderingParams> customParams;', 'ComSmartPtr<IDWriteRenderingParams3> customParams;'),
    ('oldParams->GetEnhancedContrast(),', 'oldParams->GetEnhancedContrast(), 0.0f,'),
    ('                                                          renderMode,', ' DWRITE_RENDERING_MODE1_OUTLINE, DWRITE_GRID_FIT_MODE_DEFAULT,'))
sub('fxsound/Source/Main.cpp', ('#include <JuceHeader.h>\n#include <comdef.h>\n', '#define _COM_NO_STANDARD_GUIDS_\n#include <comdef.h>\n#include <JuceHeader.h>\n'))
p = src / 'fxsound/Source/GUI/FxSettingsDialog.cpp'
p.write_text(re.sub(r'(?<![:\w])min\(', 'std::min<int>(', p.read_text()))
p = src / 'audiopassthru/include/PolicyConfig.h'
s = re.sub(r'\b__(in|out)(_opt)?\b', '', p.read_text(errors='replace'))
ids = re.findall(r'DECLSPEC_UUID\("([0-9a-fA-F-]+)"\)[^\n]*\n\s*(?://[^\n]*\n\s*)*(\w+);', s) + re.findall(r'(?:interface|class) DECLSPEC_UUID\("([^"]+)"\)\s+(\w+);', s)
decl = ''
for uuid, name in dict((n, u) for u, n in ids).items() and [(u, n) for n, u in dict((n, u) for u, n in ids).items()]:
    a, b, c, d, e = uuid.split('-'); t = d + e
    decl += f'__CRT_UUID_DECL({name},0x{a},0x{b},0x{c},' + ','.join('0x' + t[i:i+2] for i in range(0, 16, 2)) + ')\n'
print(decl)
assert all(n in decl for n in ('IPolicyConfig,', 'CPolicyConfigClient,', 'IPolicyConfigVista,', 'CPolicyConfigVistaClient,'))
i = s.rstrip().rfind('#endif'); p.write_text(s + '\n#ifndef FX_POLICY_UUIDS\n#define FX_POLICY_UUIDS\n' + decl + '#endif\n')

# Exactly the files of the three Visual Studio projects.
out = []
for proj, d in (('dsp/DfxDsp.vcxproj', 'dsp'), ('audiopassthru/audiopassthru.vcxproj', 'audiopassthru'), ('fxsound/Project/FxSound_App.vcxproj', 'fxsound/Project')):
    s = (src / proj).read_text(encoding='utf-8-sig')
    for m in re.finditer(r'<ClCompile Include="([^"]+)"', s):
        x = m[1].replace('\\', '/')
        if 'JUCE/modules' in x: continue
        q = (src / d / x).resolve()
        if not q.exists(): q = next(c for c in q.parent.iterdir() if c.name.lower() == q.name.lower())
        out.append(str(q.relative_to(src)))
(w / 'files.txt').write_text('\n'.join(out) + '\n')
PY

cat > "$W/obj/uuids.cpp" <<'EOF'
// Real identifiers MSVC takes from its own libraries.
#include <windows.h>
#include <dxgi.h>
namespace juce { template <class T> class ComSmartPtr; }
extern "C" const GUID CLSID_SpVoice { 0x96749377, 0x3391, 0x11D2, { 0x9E, 0xE3, 0x00, 0xC0, 0x4F, 0x79, 0x73, 0x96 } };
template <> const GUID &__mingw_uuidof<juce::ComSmartPtr<IDXGIDevice>>() { return __uuidof(IDXGIDevice); }
template <> const GUID &__mingw_uuidof<juce::ComSmartPtr<IDXGISurface>>() { return __uuidof(IDXGISurface); }
EOF

export T W
compile() {
  f="$1"; o="$W/obj/$(echo "$f" | tr '/' '_').o"; S="$W/src"
  # -march=x86-64: plain SSE2, runs on any 64-bit processor
  C="-ffile-prefix-map=$W=. -O2 -march=x86-64 -mtune=generic -fno-strict-aliasing -ffunction-sections -fdata-sections -DWIN32 -D_WINDOWS -DNDEBUG -DUNICODE -D_UNICODE -D_CRT_SECURE_NO_WARNINGS -fms-extensions -Wa,-mbig-obj -w -I$W/inc -DWINVER=0x0A00 -D_WIN32_WINNT=0x0A00 -DNTDDI_VERSION=0x0A00000C"
  case "$f" in
    fxsound/*) C="$C -DJUCE_64BIT=1 -DWTS_SESSION_DESKTOP_READY=0xf -DD2D1_SATURATION_PROP_SATURATION=0 -DCaretPosition=int -DCaretPosition_Unknown=0 -DCaretPosition_EndOfLine=1 -DCaretPosition_BeginningOfLine=2 -DJUCE_APP_VERSION=1.2.19.0 -DJUCE_APP_VERSION_HEX=0x1021300 -DJUCER_VS2026_50C8E2F9=1 -I$S/fxsound/JuceLibraryCode -I$S/juce -I$S/audiopassthru/include -I$S/dsp/include -I$S/fxsound/Source/GUI" ;;
    *) C="$C -D_LIB -DPT_NON_MFC -DDSPSOFT_TARGET -DPT_DSP_BUILD=PT_DSP_DFX -D_CRT_NON_CONFORMING_SWPRINTFS -I$S/dsp -I$S/dsp/ptutil/include -I$S/dsp/include -I$S/audiopassthru/include -I$S/audiopassthru/src" ;;
  esac
  case "$f" in *.c) "$T-clang" $C -Wno-error=implicit-function-declaration -Wno-error=int-conversion -Wno-error=incompatible-pointer-types -c "$W/src/$f" -o "$o" ;;
    *) "$T-clang++" $C -std=c++20 -c "$W/src/$f" -o "$o" ;; esac || { echo "FAILED $f"; return 255; }
}
export -f compile
nice -n 19 ionice -c3 xargs -a "$W/files.txt" -d '\n' -P "${JOBS:-$(nproc)}" -I{} bash -c 'compile "$1"' _ {} > "$W/compile.log" 2>&1 || { grep -E "FAILED|error:" "$W/compile.log" | head -40; exit 1; }
"$T-clang++" -c "$W/obj/uuids.cpp" -o "$W/obj/uuids.o"

cat > "$W/obj/app.manifest" <<'EOF'
<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">
  <trustInfo xmlns="urn:schemas-microsoft-com:asm.v3"><security><requestedPrivileges><requestedExecutionLevel level="asInvoker" uiAccess="false"/></requestedPrivileges></security></trustInfo>
  <compatibility xmlns="urn:schemas-microsoft-com:compatibility.v1"><application><supportedOS Id="{8e0f7a12-bfb3-4fe8-b9a5-48fd50a15a9a}"/></application></compatibility>
  <dependency><dependentAssembly><assemblyIdentity type="win32" name="Microsoft.Windows.Common-Controls" version="6.0.0.0" processorArchitecture="*" publicKeyToken="6595b64144ccf1df" language="*"/></dependentAssembly></dependency>
</assembly>
EOF
( cat "$W/src/fxsound/Project/resources.rc"; printf '\n1 24 "app.manifest"\n' ) > "$W/obj/app.rc"
cp "$W"/src/fxsound/Project/*.ico "$W/obj/"
( cd "$W/obj" && "$T-windres" -I "$R/fxsound/Project" app.rc -O coff -o app_rc.o )

# "#pragma comment(lib)" names in the sources use Windows casing
for n in DbgHelp Dwrite D2d1 DXGI D3D11 DComp OpenGL32; do ln -sf "$TOOLS/llvm/x86_64-w64-mingw32/lib/lib${n,,}.a" "$W/libs/lib$n.a"; done
[ -e "$W/libs/libcomsuppw.a" ] || "$T-ar" rcs "$W/libs/libcomsuppw.a"

# Static libraries, as in the Visual Studio solution: unused objects refer to code that no longer exists
rm -f "$W/libs/libfxengine.a"; "$T-ar" rcs "$W/libs/libfxengine.a" "$W"/obj/dsp_*.o "$W"/obj/audiopassthru_*.o
# Keep the default subsystem version 6.0: from 6.3 up Windows wants a security cookie, which mingw
# does not provide, and refuses the exe with 0xc000007b. Wine does not check this.
"$T-clang++" -static -mwindows -Wl,--gc-sections -s -L"$W/libs" -o "$W/FxSound.exe" "$W"/obj/fxsound_*.o "$W/obj/uuids.o" "$W/obj/app_rc.o" -lfxengine \
  -lole32 -loleaut32 -lwinmm -lversion -lshlwapi -luuid -lksuser -lcrypt32 -lwtsapi32 -lcomdlg32 -lgdi32 -limm32 -lwininet -lws2_32 -ldwmapi -lopengl32 -ldbghelp -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp -ldxguid -lpropsys -lsetupapi -lshcore

# Installer: one exe with the program, the presets and the signed driver of FxSound LLC inside
S="$W/setup"; rm -rf "$S"; mkdir -p "$S/p/Factsoft"
cp "$W/FxSound.exe" "$HERE/readme.txt" "$S/p/"; cp "$R/LICENSE" "$S/p/LICENSE.txt"; cp -r "$HERE/driver" "$S/p/Driver"
cp "$R"/Installer/Resources/Factsoft/[0-9]*.fac "$R"/bin/BonusPresets/*.fac "$R/linux/app/presets/Movie Voice.fac" "$S/p/Factsoft/"
cp "$HERE"/{setup.cpp,setup.rc,m.xml,i.ico} "$S/"; cd "$S"; "$T-windres" setup.rc setup.o
"$T-clang++" -O2 -Wall -static -municode -fms-extensions "-I$R/audiopassthru/include" -mwindows -DUNICODE -D_WIN32_WINNT=0x0A00 -s setup.cpp setup.o \
  -o "$HERE/FxSound-Voice-$VERSION.exe" -lole32 -loleaut32 -luuid -lshell32 -ladvapi32 -luser32 -lsetupapi -lnewdev -lcfgmgr32
ls -la "$HERE/FxSound-Voice-$VERSION.exe"
