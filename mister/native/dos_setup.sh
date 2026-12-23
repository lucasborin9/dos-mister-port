#!/bin/bash
# dos_setup.sh - Dawn of Sorrow's setup, for MiSTer's Scripts menu (/media/fat/Scripts/dos_setup.sh).
#
# The first run finds your ROM and checks it, puts "CV Dawn of Sorrow" in MiSTer's menu (_Other) and starts the
# launcher that plays it, now and at every boot. Then, and at every run after, it asks for the settings: the display,
# the layout of the two screens and the CRT's 240 lines. Run it again to change them; they apply from the next start.
#   dos_setup.sh --off    takes the game out of the menu and the launcher out of the boot (the game's folder stays)
# Based on the Pinedra SDK's standalone setup.sh (docs/08-shipping.md, "A standalone port").
PORT_DIR=/media/fat/dos-native
CORE=dos-native/core/PinedraSDK
MENU_DIR=/media/fat/_Other
SHORTCUT="CV Dawn of Sorrow"
DAEMON="$PORT_DIR/launcher.sh"
ROM_NAME="Castlevania - Dawn of Sorrow (USA).nds"
ROM_SHA1=47530ff87e608f88105a314fdf36dc385f8dec94
ROM_SIZE=67108864
STARTUP=${STARTUP:-/media/fat/linux/user-startup.sh}
TAG="[pinedra-port $PORT_DIR]"
SETTINGS="$PORT_DIR/settings.txt"

has_line() { grep -qF "$TAG" "$STARTUP" 2> /dev/null; }
pause() { echo; read -r -p "Press Enter (A) to close." _; }

if [ "${1:-}" = --off ]; then
    [ -x "$DAEMON" ] && "$DAEMON" --stop > /dev/null
    if has_line; then grep -vF -e "$TAG" "$STARTUP" > "$STARTUP.new" && mv "$STARTUP.new" "$STARTUP"; fi
    rm -f "$MENU_DIR/$SHORTCUT.mgl"
    rmdir "$MENU_DIR" 2> /dev/null
    echo "Done: Dawn of Sorrow is out of the menu and its launcher no longer starts at boot."
    exit 0
fi

echo "Dawn of Sorrow for MiSTer: setup"
echo
[ -f "$PORT_DIR/nitrosdk-pc" ] && [ -f "/media/fat/$CORE.rbf" ] || {
    echo "The game's folder isn't complete: copy dos-native to /media/fat/ first."
    pause; exit 1
}

# The ROM: in the folder under its name, else the first .nds with the right checksum in the folder or games/NDS,
# copied in under the name the game looks for. Yours stays where it is.
rom_ok() { [ "$(stat -L -c %s "$1" 2> /dev/null)" = "$ROM_SIZE" ] && [ "$(sha1sum "$1" | cut -c1-40)" = "$ROM_SHA1" ]; }
if [ -f "$PORT_DIR/$ROM_NAME" ]; then
    if rom_ok "$PORT_DIR/$ROM_NAME"; then
        echo "ROM: checked."
    else
        echo "ROM: $PORT_DIR/$ROM_NAME isn't the USA release this port was made for (or is damaged)."
        echo "     It may not work. The right one has SHA-1 $ROM_SHA1."
    fi
else
    echo "Looking for your ROM ..."
    FOUND=
    while IFS= read -r -d '' F; do
        if rom_ok "$F"; then FOUND=$F; break; fi
    done < <(find "$PORT_DIR" /media/fat/games/NDS /media/fat/games/nds -maxdepth 3 -iname '*.nds' -print0 2> /dev/null)
    if [ -z "$FOUND" ]; then
        echo "No Dawn of Sorrow (USA) ROM found. Put yours in $PORT_DIR or /media/fat/games/NDS and run this again."
        pause; exit 1
    fi
    cp "$FOUND" "$PORT_DIR/$ROM_NAME" && echo "ROM: found and checked, $FOUND copied in."
fi

# The menu and the launcher, as the SDK's setup does it
chmod +x "$DAEMON" "$PORT_DIR/play.sh" "$PORT_DIR/run_dos.sh" "$PORT_DIR/nitrosdk-pc" 2> /dev/null
if ! has_line; then
    mkdir -p "$(dirname "$STARTUP")"
    [ -f "$STARTUP" ] || printf '#!/bin/sh\n' > "$STARTUP"
    [ -n "$(tail -c 1 "$STARTUP")" ] && echo >> "$STARTUP"
    printf '%s\n%s\n' "# $TAG: starts Dawn of Sorrow on the Pinedra core (dos_setup.sh added this)" \
        "[ -x \"$DAEMON\" ] && $DAEMON # $TAG" >> "$STARTUP"
fi
mkdir -p "$MENU_DIR"
printf '<mistergamedescription>\n  <rbf>%s</rbf>\n  <setname>%s</setname>\n</mistergamedescription>\n' \
    "$CORE" "$SHORTCUT" > "$MENU_DIR/$SHORTCUT.mgl"
"$DAEMON"
echo "Menu: \"$SHORTCUT\" is in MiSTer's menu, under $(basename "$MENU_DIR" | sed 's/^_//')."
echo

# The settings: what settings.txt holds now is the starting choice
current() { sed -n "s/^$1=//p" "$SETTINGS" 2> /dev/null | tr -d '\r' | tail -n 1; }
SCALE=$(current DOS_SCALE); SCALE=${SCALE:-int}
SCREENS=$(current DOS_SCREENS); SCREENS=${SCREENS:-pip}
CORNER=$(current DOS_PIP_CORNER); CORNER=${CORNER:-tr}
MAIN=$(current DOS_PIP_MAIN); MAIN=${MAIN:-bottom}
P240=$(current PND_240P); P240=${P240:-0}
WAS_SCALE=$SCALE

# choose VARIABLE "question" value "label" value "label" ...: a menu with dialog when there is one, else numbers
choose() {
    local var=$1 question=$2 now=${!1} pick i
    shift 2
    if command -v dialog > /dev/null; then
        local items=() v
        while [ $# -gt 0 ]; do
            v=$1; items+=("$v" "$2$([ "$v" = "$now" ] && echo ' (now)')"); shift 2
        done
        pick=$(dialog --stdout --no-tags --default-item "$now" --menu "$question" 15 60 6 "${items[@]}") || return 1
    else
        echo "$question"
        local values=() n=1
        while [ $# -gt 0 ]; do
            values+=("$1"); echo "  $n) $2$([ "$1" = "$now" ] && echo ' (now)')"; n=$((n + 1)); shift 2
        done
        read -r -p "Number (Enter keeps the one now): " i
        [ -z "$i" ] && return 0
        pick=${values[$((i - 1))]}
        [ -n "$pick" ] || return 0
        echo
    fi
    printf -v "$var" '%s' "$pick"
}

choose SCALE "Display" \
    int "Integer 2x: every pixel the same size" \
    fill "Full picture: 2.5x, pixels uneven" \
    border "Integer 2x with a border (the right stick changes it)" || exit 0
choose SCREENS "The two screens" \
    pip "The game's screen big, the other small in a corner" \
    stacked "One above the other" \
    side "Side by side" \
    bottom "The game's screen only" \
    top "The map screen only" || exit 0
if [ "$SCREENS" = pip ]; then
    choose CORNER "The small screen's corner" tr "Top right" tl "Top left" br "Bottom right" bl "Bottom left" || exit 0
    choose MAIN "Big at the start (R3 swaps them while playing)" bottom "The game's screen" top "The map screen" || exit 0
fi
choose P240 "Analog video" 0 "As MiSTer sets it" 1 "240 lines, no interlace (15 kHz CRT)" || exit 0
command -v dialog > /dev/null && clear

{
    echo "# Written by dos_setup.sh (MiSTer's Scripts menu): run it again to change these. settings.sh lists them all."
    echo "DOS_SCALE=$SCALE"
    echo "DOS_SCREENS=$SCREENS"
    echo "DOS_PIP_CORNER=$CORNER"
    echo "DOS_PIP_MAIN=$MAIN"
    echo "PND_240P=$P240"
    # Lines it doesn't ask about stay
    grep -vE '^(#|DOS_SCALE=|DOS_SCREENS=|DOS_PIP_CORNER=|DOS_PIP_MAIN=|PND_240P=)' "$SETTINGS" 2> /dev/null || true
} > "$SETTINGS.new" && mv "$SETTINGS.new" "$SETTINGS"
# The display style picked in play with the right stick is remembered over settings.txt: a new choice here wins
[ "$SCALE" != "$WAS_SCALE" ] && rm -f "$PORT_DIR/config/dos-border.txt"

echo "Settings saved: display $SCALE, screens $SCREENS$([ "$SCREENS" = pip ] && echo ", corner $CORNER, $MAIN big"), 240p $P240."
echo "Start the game from MiSTer's menu: $(basename "$MENU_DIR" | sed 's/^_//') > $SHORTCUT."
echo "Map the controller there the first time (A to R3), and Stick 2 in the main menu for the right stick."
pause
