# The installer's dialogs: KDE's kdialog (the Steam Deck's desktop), then zenity,
# then plain terminal prompts when neither exists or there is no display.
# RINGOUT_UI=kdialog|zenity|tty forces one (the tests use tty).
# Questions and messages go to stderr in tty mode; answers to stdout.

ui_backend() {
    if [ -n "${RINGOUT_UI:-}" ]; then echo "$RINGOUT_UI"; return; fi
    if [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ]; then
        if command -v kdialog >/dev/null 2>&1; then echo kdialog; return; fi
        if command -v zenity >/dev/null 2>&1; then echo zenity; return; fi
    fi
    echo tty
}

# A path typed or dropped into a terminal: drop surrounding quotes, expand a leading ~.
_tty_path() {
    local p="$1"
    p="${p#\'}"; p="${p%\'}"; p="${p#\"}"; p="${p%\"}"
    case "$p" in "~"|"~/"*) p="$HOME${p#\~}" ;; esac
    printf '%s' "$p"
}

# ask_file <title> <text> <optional 0|1> [start path] -> the chosen file on stdout; 1 on cancel/skip.
ask_file() {
    local title="$1" text="$2" optional="$3" start="${4:-$HOME}" out
    case "$(ui_backend)" in
        kdialog) out="$(kdialog --title "$title: $text" --getopenfilename "$start" 2>/dev/null)" || return 1 ;;
        zenity)  out="$(zenity --file-selection --title="$title: $text" --filename="$start" 2>/dev/null)" || return 1 ;;
        *)
            printf '\n%s\n%s\n' "$title" "$text" >&2
            if [ "$optional" = 1 ]; then printf 'Path (Enter to skip): ' >&2; else printf 'Path (Enter to cancel): ' >&2; fi
            IFS= read -r out || return 1
            out="$(_tty_path "$out")" ;;
    esac
    [ -n "$out" ] || return 1
    printf '%s\n' "$out"
}

# ask_folder <title> <start> -> a folder on stdout; 1 on cancel. tty: Enter keeps <start>.
ask_folder() {
    local title="$1" start="$2" out
    case "$(ui_backend)" in
        kdialog) out="$(kdialog --title "$title" --getexistingdirectory "$start" 2>/dev/null)" || return 1 ;;
        zenity)  out="$(zenity --file-selection --directory --title="$title" --filename="$start/" 2>/dev/null)" || return 1 ;;
        *)
            printf '\n%s\nFolder [%s]: ' "$title" "$start" >&2
            IFS= read -r out || return 1
            out="$(_tty_path "$out")"; [ -n "$out" ] || out="$start" ;;
    esac
    [ -n "$out" ] || return 1
    printf '%s\n' "$out"
}

# ask_yes_no <text> -> 0 yes, 1 no. tty: Enter is yes.
ask_yes_no() {
    local a
    case "$(ui_backend)" in
        kdialog) kdialog --title RingOut --yesno "$1" 2>/dev/null ;;
        zenity)  zenity --question --title=RingOut --text="$1" 2>/dev/null ;;
        *)
            printf '\n%s [Y/n] ' "$1" >&2
            IFS= read -r a || return 1
            case "$a" in [Nn]*) return 1 ;; *) return 0 ;; esac ;;
    esac
}

show_message() {
    case "$(ui_backend)" in
        kdialog) kdialog --title RingOut --msgbox "$1" 2>/dev/null ;;
        zenity)  zenity --info --title=RingOut --text="$1" 2>/dev/null ;;
        *)       printf '\n%s\n' "$1" >&2 ;;
    esac
    return 0
}

show_error() {
    case "$(ui_backend)" in
        kdialog) kdialog --title RingOut --error "$1" 2>/dev/null ;;
        zenity)  zenity --error --title=RingOut --text="$1" 2>/dev/null ;;
        *)       printf '\nERROR: %s\n' "$1" >&2 ;;
    esac
    return 0
}
