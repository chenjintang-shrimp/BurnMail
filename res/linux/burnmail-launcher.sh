#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="${APPDIR:-$SCRIPT_DIR}"
if [[ ! -d "$ROOT_DIR/gnome" && ! -d "$ROOT_DIR/kde" && ! -d "$ROOT_DIR/cmp" && -d "$SCRIPT_DIR/../.." ]]; then
    ROOT_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"
fi
CONF_DIR="${XDG_CONFIG_HOME:-$HOME/.config}/burnmail"
CONF_FILE="$CONF_DIR/launcher.conf"
mkdir -p "$CONF_DIR"

UI=""
NO_SAVE=0
PRINT_TARGET=0
PASS_ARGS=()

while [[ $# -gt 0 ]]; do
    case "$1" in
        --ui|-u)
            UI="${2:-}"
            shift 2
            ;;
        --no-save)
            NO_SAVE=1
            shift
            ;;
        --print-target)
            PRINT_TARGET=1
            shift
            ;;
        *)
            PASS_ARGS+=("$1")
            shift
            ;;
    esac
done

if [[ -z "$UI" && -f "$CONF_FILE" ]]; then
    UI="$(tr -d '[:space:]' < "$CONF_FILE" || true)"
fi

if [[ -n "$UI" && "$NO_SAVE" -eq 0 ]]; then
    echo "$UI" > "$CONF_FILE"
fi

detect_default_ui() {
    local de="${XDG_CURRENT_DESKTOP:-${DESKTOP_SESSION:-}}"
    de="${de,,}"
    if [[ "$de" == *kde* || "$de" == *plasma* ]]; then
        echo "kde"
    elif [[ "$de" == *gnome* ]]; then
        echo "gnome"
    else
        echo "gnome"
    fi
}

case "${UI,,}" in
    gnome|adwaita|gtk) TARGET="gnome" ;;
    kde|breeze|qt)     TARGET="kde" ;;
    cmp|compose|md3e|md3|md2|material) TARGET="cmp" ;;
    ""|auto)           TARGET="$(detect_default_ui)" ;;
    *)                 TARGET="$(detect_default_ui)" ;;
esac

resolve_bin() {
    case "$1" in
        gnome) [[ -x "$ROOT_DIR/gnome/BurnMail.Gnome" ]] && echo "$ROOT_DIR/gnome/BurnMail.Gnome" ;;
        kde)   [[ -x "$ROOT_DIR/kde/BurnMail.Breeze" ]] && echo "$ROOT_DIR/kde/BurnMail.Breeze" ;;
        cmp)
            if [[ -x "$ROOT_DIR/cmp/BurnMail/bin/BurnMail" ]]; then
                echo "$ROOT_DIR/cmp/BurnMail/bin/BurnMail"
            elif [[ -x "$ROOT_DIR/cmp/bin/BurnMail" ]]; then
                echo "$ROOT_DIR/cmp/bin/BurnMail"
            elif [[ -x "$ROOT_DIR/cmp/BurnMail" ]]; then
                echo "$ROOT_DIR/cmp/BurnMail"
            fi
            ;;
    esac
}

BIN="$(resolve_bin "$TARGET" || true)"
if [[ -z "$BIN" ]]; then
    for fb in gnome kde cmp; do
        BIN="$(resolve_bin "$fb" || true)"
        if [[ -n "$BIN" ]]; then
            TARGET="$fb"
            break
        fi
    done
fi

if [[ "$PRINT_TARGET" -eq 1 ]]; then
    echo "preferred=${UI:-auto} concrete=$TARGET bin=${BIN:-}"
    [[ -n "$BIN" ]] && exit 0 || exit 2
fi

if [[ -z "$BIN" ]]; then
    echo "BurnMail: no Linux frontend binary found under $ROOT_DIR" >&2
    exit 1
fi

export LD_LIBRARY_PATH="$ROOT_DIR/lib:$ROOT_DIR/usr/lib:$(dirname "$BIN")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
exec "$BIN" "${PASS_ARGS[@]}"
