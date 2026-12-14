#!/bin/bash
# Records the DEC VT220 power-on animation in a small window (72x54 logical px, like the row pictures) at 120 fps and keeps every
# frame, for process-previews.py to pick from. Run capture-previews.sh first (it writes RAWDIR/txt).
# usage: capture-warmup.sh RAWDIR SCALE [DISPLAY_NUMBER]
RAW=$1; SC=$2; NUM=363; [ -n "$3" ] && NUM=$3
BIN=lunduke-terminal; [ -n "$LTERM" ] && BIN=$LTERM
[ -n "$FONTCONFIG_FILE" ] && export FONTCONFIG_FILE
export DISPLAY=:$NUM LIBGL_ALWAYS_SOFTWARE=1 NO_AT_BRIDGE=1 GDK_SCALE=$SC
OUT=$RAW/warm$SC; rm -rf "$OUT"; mkdir -p "$OUT"
HM=$(mktemp -d); mkdir -p $HM/config/gtk-3.0
printf 'menubar, menubar > menuitem { padding: 0; margin: 0; min-height: 0; min-width: 0; font-size: 1px; border: 0; }\n' > $HM/config/gtk-3.0/gtk.css
PW=$((72*SC)); PH=$((57*SC))
ffmpeg -loglevel error -y -f x11grab -draw_mouse 0 -framerate 120 -video_size $PW"x"$PH -i :$NUM+0,0 -t 3 "$OUT/f-%04d.png" &
F=$!
sleep 0.4
HOME=$HM XDG_CONFIG_HOME=$HM/config $BIN --profile dec-vt220 --effects-quality full --crt-animation --no-cursor-blink \
  --frame-size 6 --size 72x57 --font-px 12 --geometry +0+0 -e sh -c 'clear; cat '"$RAW/txt/WARM.txt"'; sleep 60' >/dev/null 2>&1 &
P=$!
wait $F
kill $P; wait $P 2>/dev/null
rm -rf $HM
