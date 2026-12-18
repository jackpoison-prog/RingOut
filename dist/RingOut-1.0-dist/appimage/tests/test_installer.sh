#!/bin/bash
# The AppImage installer's flow, driven through the terminal-prompt backend
# (RINGOUT_UI=tty) with fake packages, fake discs and stub tools. Every path has a
# space in it: SD cards and "Steam Games" folders are where players install.
#
#   bash dist/RingOut-1.0-dist/appimage/tests/test_installer.sh
set -u
A="$(cd "$(dirname "$0")/.." && pwd)"
source "$A/ui.sh"
RINGOUT_INSTALLER_LIB=1 source "$A/installer.sh"
fail=0
check() { # name expected actual
    if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1: want '$2', got '$3'"; fail=1; fi
}
T="$(mktemp -d)"; trap 'chmod -R u+w "$T"; rm -rf "$T"' EXIT
export RINGOUT_UI=tty

# ---- the dialog layer
check "backend override" "kdialog" "$(RINGOUT_UI=kdialog ui_backend)"
check "no display: terminal prompts" "tty" "$(env -u RINGOUT_UI -u DISPLAY -u WAYLAND_DISPLAY bash -c "source '$A/ui.sh'; ui_backend")"
echo y | ask_yes_no "Go?" 2>/dev/null; check "yes" "0" "$?"
echo n | ask_yes_no "Go?" 2>/dev/null; check "no" "1" "$?"

# ---- what is in the chosen folder
check "missing folder"  "new"     "$(install_state "$T/Not Here")"
mkdir "$T/Empty Folder";                               check "empty folder" "new" "$(install_state "$T/Empty Folder")"
mkdir "$T/Old Install"; touch "$T/Old Install/setup.sh" "$T/Old Install/RingOut"
check "existing install" "update" "$(install_state "$T/Old Install")"
mkdir "$T/Other Stuff"; touch "$T/Other Stuff/notes.txt"
check "someone else's folder" "foreign" "$(install_state "$T/Other Stuff")"

# ---- copying: a new package over an older install
SRC="$T/App Dir/package"; TC="$T/App Dir/toolchain"
mkdir -p "$SRC/lib" "$TC/bin"
echo new > "$SRC/setup.sh"; echo new > "$SRC/RingOut"; echo new > "$SRC/lib/new.so"
echo newclang > "$TC/bin/clang"
mkdir -p "$SRC/userdata/Config" "$SRC/userdata/GameSettings"
echo shipped > "$SRC/userdata/Config/x.ini"; echo cheats > "$SRC/userdata/GameSettings/GRSE.ini"
D="$T/Old Install"
mkdir -p "$D/userdata/GC" "$D/userdata/Config" "$D/lib" "$D/game/files"
echo card > "$D/userdata/GC/card.raw"; echo cfg > "$D/userdata/Config/x.ini"
echo stale > "$D/lib/stale.so"; echo disc > "$D/game/files/x"
copy_package "$SRC" "$TC" "$D" 2>/dev/null; check "update copies" "0" "$?"
check "save card kept"    "card"     "$(cat "$D/userdata/GC/card.raw")"
check "settings kept"     "cfg"      "$(cat "$D/userdata/Config/x.ini")"
check "game kept"         "disc"     "$(cat "$D/game/files/x")"
check "new shipped userdata file arrives" "cheats" "$(cat "$D/userdata/GameSettings/GRSE.ini")"
check "stale lib removed" "no"       "$([ -e "$D/lib/stale.so" ] && echo yes || echo no)"
check "new lib"           "new"      "$(cat "$D/lib/new.so")"
check "new setup.sh"      "new"      "$(cat "$D/setup.sh")"
check "toolchain copied"  "newclang" "$(cat "$D/toolchain/bin/clang")"

copy_package "$SRC" "$TC" "$T/Fresh Install" 2>/dev/null; check "new install copies" "0" "$?"
check "new install has setup.sh" "new" "$(cat "$T/Fresh Install/setup.sh")"

# ---- refusals: nothing copied
mkdir "$T/Read Only"; chmod 555 "$T/Read Only"
msg="$(copy_package "$SRC" "$TC" "$T/Read Only/RingOut" 2>&1 >/dev/null)"; rc=$?
check "read-only parent refused" "1" "$rc"
check "read-only message" "Cannot write to $T/Read Only/RingOut: choose another folder." "$msg"
check "nothing created" "no" "$([ -e "$T/Read Only/RingOut" ] && echo yes || echo no)"

mkdir -p "$T/stub"; printf '#!/bin/sh\necho "Filesystem 1024-blocks Used Available Capacity Mounted"\necho "/dev/x 9 9 1000 99%% /"\n' > "$T/stub/df"
chmod +x "$T/stub/df"
msg="$(PATH="$T/stub:$PATH" copy_package "$SRC" "$TC" "$T/Small Disk" 2>&1 >/dev/null)"; rc=$?
check "low space refused" "1" "$rc"
check "low space message" "Not enough free space in $T/Small Disk: RingOut needs about 0.5 GB to install (and 5 GB to build)." "$msg"
check "nothing created on low space" "no" "$([ -e "$T/Small Disk" ] && echo yes || echo no)"

# ---- the discs
I="$T/Disc Install"; mkdir -p "$I/tools/guests"
cat > "$I/tools/guests/setup_guests.py" <<'PY'
import sys
image = sys.argv[sys.argv.index('--spawn') + 1] if '--spawn' in sys.argv else sys.argv[sys.argv.index('--heihachi') + 1]
assert '--check-image' in sys.argv and '--game' in sys.argv and '--log' in sys.argv
if 'unknown' in image: print('WARNING: this Default.xbe ... MAY NOT WORK ...\nSpawn: US Xbox disc recognised (unknown executable)')
elif 'bad' in image: print('not Soul Calibur II (no root.olk on the disc)'); sys.exit(3)
elif 'crash' in image: print('python: cannot run the driver'); sys.exit(2)
else: print('recognised')
PY
printf 'GRSEAF' > "$T/My GC.iso"; printf 'GRSJAF' > "$T/bad gc.iso"; printf 'GRSEAF' > "$T/MY GC UPPER.ISO"
printf 'x' > "$T/odd.rvz"; printf 'x' > "$T/My Xbox unknown.iso"; printf 'x' > "$T/My PS2.iso"; printf 'x' > "$T/bad xbox.iso"; printf 'x' > "$T/crash PS2.iso"

check_gc_disc "$T/My GC.iso" >/dev/null;  check "US GameCube disc" "0" "$?"
check_gc_disc "$T/MY GC UPPER.ISO" >/dev/null; check "upper-case .ISO checked" "0" "$?"
msg="$(check_gc_disc "$T/bad gc.iso")"; rc=$?
check "Japanese disc refused" "1" "$rc"
check "refusal message" "This is not the US GameCube disc (found GRSJAF). RingOut needs GRSEAF." "$msg"
check_gc_disc "$T/odd.rvz" >/dev/null;    check "other formats left to setup.sh" "0" "$?"

check_guest_disc "$I" spawn "$T/My Xbox unknown.iso" >/dev/null; check "unknown executable: may not work" "2" "$?"
check_guest_disc "$I" spawn "$T/bad xbox.iso" >/dev/null;        check "guest refused" "3" "$?"
check_guest_disc "$I" heihachi "$T/My PS2.iso" >/dev/null;       check "guest accepted" "0" "$?"
check_guest_disc "$I" heihachi "$T/crash PS2.iso" >/dev/null;    check "driver failing with 2 is not MAY NOT WORK" "1" "$?"

pick_discs "$I" >/dev/null 2>&1 <<< ""; rc=$?
check "GameCube cancelled: stop" "1" "$rc"
check "no conf written on cancel" "no" "$([ -e "$I/work/installer.conf" ] && echo yes || echo no)"

# a wrong GameCube disc, then the right one; PS2 skipped; a bad Xbox disc, then one that may not work, kept
pick_discs "$I" >/dev/null 2>&1 <<EOF2
$T/bad gc.iso
$T/My GC.iso

$T/bad xbox.iso
$T/My Xbox unknown.iso
y
EOF2
check "pick: ok" "0" "$?"
check "pick: GameCube" "$T/My GC.iso" "$GC_IMAGE"
check "pick: PS2 skipped" "" "$PS2_IMAGE"
check "pick: Xbox kept after the warning" "$T/My Xbox unknown.iso" "$XBOX_IMAGE"
check "conf round-trips spaced paths" "$T/My GC.iso|$T/My Xbox unknown.iso" \
      "$(source "$I/work/installer.conf"; echo "$GC_IMAGE|$XBOX_IMAGE")"

# rerun: the saved discs are offered; GameCube kept, PS2 now given, Xbox kept (warning accepted again)
GC_IMAGE=""; XBOX_IMAGE=""
pick_discs "$I" >/dev/null 2>&1 <<EOF2
y
$T/My PS2.iso
y
y
EOF2
check "rerun: ok" "0" "$?"
check "rerun: saved GameCube" "$T/My GC.iso" "$GC_IMAGE"
check "rerun: new PS2" "$T/My PS2.iso" "$PS2_IMAGE"
check "rerun: saved Xbox" "$T/My Xbox unknown.iso" "$XBOX_IMAGE"

# ---- the terminal the build runs in
mkdir -p "$T/terms both" "$T/terms xterm" "$T/terms none"
for t in konsole xterm; do printf '#!/bin/sh\n' > "$T/terms both/$t"; chmod +x "$T/terms both/$t"; done
printf '#!/bin/sh\n' > "$T/terms xterm/xterm"; chmod +x "$T/terms xterm/xterm"
check "konsole first" "konsole --nofork -e" "$(PATH="$T/terms both" pick_terminal)"
check "xterm alone"   "xterm -e"            "$(PATH="$T/terms xterm" pick_terminal)"
check "no terminal"   ""                    "$(PATH="$T/terms none" pick_terminal)"

# ---- double-clicked with no dialog program: the prompts move to a terminal window
ntw() { needs_terminal_window </dev/null && echo yes || echo no; }
check "desktop, no dialogs: window"   "yes" "$(DISPLAY=:9 RINGOUT_UI=tty ntw)"
check "desktop, kdialog: no window"   "no"  "$(DISPLAY=:9 RINGOUT_UI=kdialog ntw)"
check "no desktop: no window"         "no"  "$(env -u DISPLAY -u WAYLAND_DISPLAY RINGOUT_UI=tty bash -c "source '$A/ui.sh'; RINGOUT_INSTALLER_LIB=1 source '$A/installer.sh'; needs_terminal_window </dev/null && echo yes || echo no")"
check "already relaunched: no window" "no"  "$(DISPLAY=:9 RINGOUT_UI=tty RINGOUT_IN_TERMINAL=1 ntw)"
printf '#!/bin/sh\nprintf "%%s|" "$RINGOUT_IN_TERMINAL" "$@" > "%s/relaunched"\n' "$T" > "$T/terms xterm/xterm"
PATH="$T/terms xterm" relaunch_in_terminal "$T/App Run" "an arg"; check "relaunch: ok" "0" "$?"
check "relaunch: xterm runs AppRun, marked" "1|-e|$T/App Run|an arg|" "$(cat "$T/relaunched")"
PATH="$T/terms none" relaunch_in_terminal "$T/App Run"; check "relaunch: no terminal program" "1" "$?"

# ---- build-step.sh: setup.sh's status reaches the installer, the paths arrive whole
B="$T/Build Install"; mkdir -p "$B"
printf '#!/bin/bash\nprintf "%%s|" "$@" > "%s/args"\nexit 7\n' "$T" > "$B/setup.sh"; chmod +x "$B/setup.sh"
bash "$A/build-step.sh" "$B" "$T/status file" "$T/My GC.iso" --spawn "$T/My Xbox unknown.iso" </dev/null >/dev/null 2>&1
check "status written" "7" "$(cat "$T/status file")"
check "args intact" "--yes|$T/My GC.iso|--spawn|$T/My Xbox unknown.iso|" "$(cat "$T/args")"

# ---- the whole flow, from a fake AppImage
APPDIR="$T/Fake App"; mkdir -p "$APPDIR/package/tools/guests" "$APPDIR/toolchain/bin"
cp "$A/build-step.sh" "$APPDIR/"
cat > "$APPDIR/package/setup.sh" <<'SH'
#!/bin/bash
here="$(dirname "$(readlink -f "$0")")"
[ "$1" = --check-toolchain ] && { echo checked >> "$here/calls"; exit 0; }
printf '%s|' "$@" >> "$here/calls"; echo >> "$here/calls"
SH
chmod +x "$APPDIR/package/setup.sh"; echo launcher > "$APPDIR/package/RingOut"; echo clang > "$APPDIR/toolchain/bin/clang"
export APPDIR
H="$T/Home Dir"; mkdir -p "$H"
HOME="$H" installer_main >/dev/null 2>&1 <<EOF2
y
$T/My GC.iso


y
EOF2
check "flow: installed" "0" "$?"
R="$H/Applications/RingOut"
check "flow: toolchain checked, then built for Steam" "checked
--yes|--add-to-steam|$T/My GC.iso|" "$(cat "$R/calls")"
check "flow: toolchain copied" "clang" "$(cat "$R/toolchain/bin/clang")"

rm "$R/calls"
HOME="$H" installer_main >/dev/null 2>&1 <<EOF2
y
y


n
EOF2
check "update: ok" "0" "$?"
check "update: same disc, no Steam" "checked
--yes|--no-steam|$T/My GC.iso|" "$(cat "$R/calls")"

H2="$T/Home Two"; mkdir -p "$H2/Applications/RingOut"; echo mine > "$H2/Applications/RingOut/notes.txt"
HOME="$H2" installer_main >/dev/null 2>&1 <<< "y"
check "foreign folder refused" "1" "$?"
check "foreign folder untouched" "notes.txt" "$(ls "$H2/Applications/RingOut")"

exit $fail
