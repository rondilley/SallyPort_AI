#!/bin/sh
# play_x11.sh - start a Linux SallyPort executable with the SDL3 X11 video
# driver. On a Wayland desktop, the window goes through XWayland.
#
#   sh tools/play_x11.sh GAME [game options]
#
# GAME is the name of an executable in build/ports-linux/ (for example joust).
# Set SALLYPORT_PORTS to use a different folder. Other arguments go to the
# game (for example --run-in-background).

set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
PORTS=${SALLYPORT_PORTS:-$ROOT/build/ports-linux}

list_games() {
    echo "games in $PORTS:" >&2
    for f in "$PORTS"/*; do
        [ -f "$f" ] && [ -x "$f" ] && echo "  $(basename -- "$f")" >&2
    done
    return 0
}

if [ $# -lt 1 ]; then
    echo "usage: $0 GAME [game options]" >&2
    list_games
    exit 2
fi
GAME=$1
shift

case $GAME in
    ''|*[!A-Za-z0-9_-]*)
        echo "$0: the game name can have only letters, digits, '-' and '_'" >&2
        exit 2
        ;;
esac
EXE=$PORTS/$GAME
if [ ! -f "$EXE" ] || [ ! -x "$EXE" ]; then
    echo "$0: no executable $EXE" >&2
    list_games
    exit 2
fi

if [ -z "${DISPLAY:-}" ]; then
    echo "$0: DISPLAY is not set; start the script from a terminal on the desktop" >&2
    exit 1
fi

echo "starting $GAME with X11 (DISPLAY=$DISPLAY)"
SDL_VIDEO_DRIVER=x11
export SDL_VIDEO_DRIVER
exec "$EXE" "$@"
