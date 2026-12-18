# The AppImage installer: copy RingOut and its toolchain into a folder the player
# chooses, ask for the discs, and run setup.sh there. Sourced by AppRun after ui.sh;
# RINGOUT_INSTALLER_LIB=1 stops before the flow runs (the tests use it).

NEED_KB=512000   # what the copy needs; setup.sh checks the ~5 GB the build needs itself

# install_state <dir> -> new (missing or empty) | update (a RingOut install) | foreign
install_state() {
    if [ ! -e "$1" ] || { [ -d "$1" ] && [ -z "$(ls -A "$1" 2>/dev/null)" ]; }; then echo new
    elif [ -f "$1/setup.sh" ] && [ -f "$1/RingOut" ]; then echo update
    else echo foreign; fi
}

# The nearest folder that exists: where a folder not made yet would go.
_existing_parent() {
    local p="$1"
    while [ ! -d "$p" ]; do p="$(dirname "$p")"; done
    printf '%s' "$p"
}

# Copy what <src> has and <dst> lacks; never overwrite. (cp -n's exit status changed
# between coreutils releases, so it is not used.)
_add_missing() {
    local f rel
    mkdir -p "$2" || return 1
    while IFS= read -r -d '' f; do
        rel="${f#"$1"/}"
        if [ -d "$f" ]; then mkdir -p "$2/$rel" || return 1
        elif [ ! -e "$2/$rel" ]; then cp -a "$f" "$2/$rel" || return 1; fi
    done < <(find "$1" -mindepth 1 -print0)
}

# copy_package <package> <toolchain> <dir>: a new install, or an update that keeps the
# player's userdata/ (copied without overwriting) and game/; toolchain/ is replaced
# whole and lib/ mirrored. Refuses, copying nothing, a folder it cannot write or one
# without the space.
copy_package() {
    local src="$1" tc="$2" dir="$3" at kb
    at="$(_existing_parent "$dir")"
    if [ ! -w "$at" ] || { [ -e "$dir" ] && [ ! -w "$dir" ]; }; then
        echo "Cannot write to $dir: choose another folder." >&2; return 1
    fi
    kb="$(df -Pk "$at" 2>/dev/null | awk 'NR==2 {print $4}')"
    if [ -n "$kb" ] && [ "$kb" -lt "$NEED_KB" ]; then
        echo "Not enough free space in $dir: RingOut needs about 0.5 GB to install (and 5 GB to build)." >&2; return 1
    fi
    mkdir -p "$dir" || return 1
    local e name
    for e in "$src"/* "$src"/.[!.]*; do
        [ -e "$e" ] || continue
        name="$(basename "$e")"
        case "$name" in
            userdata) _add_missing "$e" "$dir/userdata" || return 1 ;;
            game) ;;                                    # never shipped; the player's extracted disc
            lib) rm -rf "$dir/lib"; cp -a "$e" "$dir/lib" || return 1 ;;
            *) if [ -d "$e" ]; then mkdir -p "$dir/$name"; cp -a "$e/." "$dir/$name/" || return 1
               else cp -a "$e" "$dir/$name" || return 1; fi ;;
        esac
    done
    rm -rf "$dir/toolchain"
    cp -a "$tc" "$dir/toolchain"
}

# check_gc_disc <path>: a .iso/.gcm must be the US disc (its first 6 bytes are the disc
# ID). Other formats the extractor reads are left to setup.sh, which checks them itself.
check_gc_disc() {
    local id
    case "${1,,}" in
        *.iso|*.gcm)
            id="$(head -c 6 "$1" 2>/dev/null | tr -c 'A-Za-z0-9' '?')"
            if [ "$id" != GRSEAF ]; then
                echo "This is not the US GameCube disc (found ${id:-nothing}). RingOut needs GRSEAF."; return 1
            fi ;;
    esac
    return 0
}

# check_guest_disc <install> spawn|heihachi <path>: setup.sh's own guest check, run now so a
# wrong disc sends the player back to its dialog. 0 usable, 2 usable but MAY NOT WORK
# (an Xbox executable RingOut does not know), anything else refused; prints what it said.
check_guest_disc() {
    local out rc
    mkdir -p "$1/work"
    out="$(python3 "$1/tools/guests/setup_guests.py" "--$2" "$3" --game "$1/game" \
           --log "$1/work/check.log" --check-image 2>&1)"; rc=$?
    printf '%s\n' "$out"
    # 2 means MAY NOT WORK here; python itself exits 2 when it cannot run the driver.
    if [ "$rc" = 2 ]; then return 1; fi
    if [ "$rc" = 0 ] && [[ "$out" == *"MAY NOT WORK"* ]]; then return 2; fi
    return "$rc"
}

# _pick_one <install> <kind> <title> <text> <saved path> -> the chosen path, or nothing (skipped).
# 1 = cancelled (the GameCube disc only). kind: gc | heihachi | spawn.
_pick_one() {
    local install="$1" kind="$2" title="$3" text="$4" saved="$5" path msg rc
    local optional=1; [ "$kind" = gc ] && optional=0
    while :; do
        path=""
        if [ -n "$saved" ] && [ -f "$saved" ]; then
            if ask_yes_no "$title: use the same disc as last time?
$saved"; then path="$saved"; fi
            saved=""
        fi
        if [ -z "$path" ]; then
            path="$(ask_file "$title" "$text" "$optional")" || { [ "$kind" = gc ] && return 1; return 0; }
        fi
        if [ "$kind" = gc ]; then
            msg="$(check_gc_disc "$path")" && { printf '%s\n' "$path"; return 0; }
            show_error "$msg"; continue
        fi
        msg="$(check_guest_disc "$install" "$kind" "$path")"; rc=$?
        if [ "$rc" = 0 ]; then printf '%s\n' "$path"; return 0; fi
        if [ "$rc" = 2 ]; then
            if ask_yes_no "$msg

Use this disc anyway?"; then printf '%s\n' "$path"; return 0; fi
            continue
        fi
        show_error "$msg"
    done
}

# pick_discs <install>: sets GC_IMAGE (required), PS2_IMAGE and XBOX_IMAGE (empty = skipped),
# and saves them in <install>/work/installer.conf for the next run. 1 = cancelled.
pick_discs() {
    local install="$1" conf="$1/work/installer.conf"
    local s_gc="" s_ps2="" s_xbox=""
    if [ -f "$conf" ]; then
        s_gc="$(GC_IMAGE=""; source "$conf"; printf '%s' "$GC_IMAGE")"
        s_ps2="$(PS2_IMAGE=""; source "$conf"; printf '%s' "$PS2_IMAGE")"
        s_xbox="$(XBOX_IMAGE=""; source "$conf"; printf '%s' "$XBOX_IMAGE")"
    fi
    GC_IMAGE="$(_pick_one "$install" gc "GameCube disc" \
        "your Soulcalibur II (USA) GameCube disc image (required)" "$s_gc")" || return 1
    PS2_IMAGE="$(_pick_one "$install" heihachi "PS2 disc (optional)" \
        "your Soulcalibur II (USA) PS2 disc image, to add Heihachi; cancel to skip" "$s_ps2")"
    XBOX_IMAGE="$(_pick_one "$install" spawn "Xbox disc (optional)" \
        "your Soulcalibur II Xbox disc image, to add Spawn; cancel to skip" "$s_xbox")"
    mkdir -p "$install/work"
    printf 'GC_IMAGE=%q\nPS2_IMAGE=%q\nXBOX_IMAGE=%q\n' "$GC_IMAGE" "$PS2_IMAGE" "$XBOX_IMAGE" > "$conf"
}

# pick_terminal -> the command that runs a program in a new terminal window and waits for
# it to close (words on one line), or nothing.
pick_terminal() {
    if command -v konsole >/dev/null 2>&1; then echo "konsole --nofork -e"
    elif command -v gnome-terminal >/dev/null 2>&1; then echo "gnome-terminal --wait --"
    elif command -v xfce4-terminal >/dev/null 2>&1; then echo "xfce4-terminal --disable-server -x"
    elif command -v xterm >/dev/null 2>&1; then echo "xterm -e"
    fi
}

# needs_terminal_window: 0 when the questions would be terminal prompts that nobody can
# see: started from the desktop (a double-click, no terminal on stdin) with no kdialog or
# zenity. Not again once relaunched in a terminal window (RINGOUT_IN_TERMINAL).
needs_terminal_window() {
    [ -z "${RINGOUT_IN_TERMINAL:-}" ] && [ ! -t 0 ] &&
    [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ] && [ "$(ui_backend)" = tty ]
}

# relaunch_in_terminal <AppRun> <args...>: run the installer again in a new terminal window
# and wait for it. 1 when there is no terminal program to open.
relaunch_in_terminal() {
    local term
    read -ra term <<< "$(pick_terminal)"
    [ "${#term[@]}" -gt 0 ] || return 1
    RINGOUT_IN_TERMINAL=1 "${term[@]}" "$@"
    return 0
}

# run_build <install> <setup.sh arguments...> -> setup.sh's status. In a terminal window
# when there is a desktop; in this terminal for terminal prompts; with no terminal program,
# into work/installer-build.log.
run_build() {
    local install="$1"; shift
    local status="$install/work/installer-build.status" log="$install/work/installer-build.log" term
    mkdir -p "$install/work"; rm -f "$status"
    if [ "$(ui_backend)" = tty ]; then
        bash "$APPDIR/build-step.sh" "$install" "$status" "$@"
    else
        read -ra term <<< "$(pick_terminal)"
        if [ "${#term[@]}" -gt 0 ]; then
            "${term[@]}" bash "$APPDIR/build-step.sh" "$install" "$status" "$@"
        else
            show_message "Building RingOut now. This takes several minutes; a message appears when it is done."
            bash "$APPDIR/build-step.sh" "$install" "$status" "$@" > "$log" 2>&1 < /dev/null
        fi
    fi
    [ -f "$status" ] && return "$(cat "$status")"
    return 1
}

# The folder dialog picks where the RingOut folder goes, unless the folder picked is
# already an install (dialogs cannot pick a folder that does not exist yet).
resolve_install_dir() {
    if [ "$(install_state "$1")" = update ]; then printf '%s' "$1"; else printf '%s' "${1%/}/RingOut"; fi
}

installer_main() {
    local default="$HOME/Applications/RingOut" dir picked state err steam rc
    local verb=Install; [ "$(install_state "$default")" = update ] && verb=Update
    if ask_yes_no "$verb RingOut in $default?"; then dir="$default"
    else
        picked="$(ask_folder "Where should the RingOut folder go?" "$HOME")" || return 1
        dir="$(resolve_install_dir "$picked")"
    fi
    state="$(install_state "$dir")"
    if [ "$state" = foreign ]; then
        show_error "$dir already holds other files. Choose an empty folder or an existing RingOut install."
        return 1
    fi
    if [ "$state" = update ] && [ "$dir" != "$default" ] &&
       ! ask_yes_no "Update the RingOut install in $dir? Saves and settings are kept."; then return 1; fi
    if ! err="$(copy_package "$APPDIR/package" "$APPDIR/toolchain" "$dir" 2>&1)"; then
        show_error "$err"; return 1
    fi
    pick_discs "$dir" || { show_message "Cancelled. RingOut is copied to $dir; run this again to build it."; return 1; }
    if ! err="$("$dir/setup.sh" --check-toolchain 2>&1)"; then
        show_error "The build tools in $dir do not work:
$(printf '%s' "$err" | tail -5)"; return 1
    fi
    steam=--no-steam; ask_yes_no "Add RingOut to Steam when the build is done?" && steam=--add-to-steam
    local args=("$steam")
    [ -n "$PS2_IMAGE" ] && args+=(--heihachi "$PS2_IMAGE")
    [ -n "$XBOX_IMAGE" ] && args+=(--spawn "$XBOX_IMAGE")
    args+=("$GC_IMAGE")
    rc=0; run_build "$dir" "${args[@]}" || rc=$?
    if [ "$rc" != 0 ]; then
        show_error "The build did not finish (status $rc). The logs are in $dir/work/; the folder is kept, so running this again retries."
        return 1
    fi
    show_message "RingOut is installed in $dir. Start it with $dir/RingOut$( [ "$steam" = --add-to-steam ] && echo ', or from Steam')."
    return 0
}

if [ "${RINGOUT_INSTALLER_LIB:-0}" = 1 ]; then return 0; fi
