#!/bin/bash
# Captures ONE Lunduke Terminal window 1:1.
# usage: capture-shot.sh OUT.png SCALE PROFILE INTENSITY W H FONTPX FRAMESIZE|- TEXTFILE [terminal options...]
# W x H are logical pixels of the terminal area; SCALE 1 or 2 is GDK_SCALE, so a scale-2 capture is a real
# HiDPI render of the same window, not an enlargement. The window is 3 logical px taller than asked: the menu
# bar is squeezed to those 3 rows (a capture-only gtk.css) and cropped off by process-previews.py.
# Env: DISPNUM (the Xvfb display, default 363), LTERM (lunduke-terminal binary), FONTCONFIG_FILE (retro fonts).
OUT=$1; SC=$2; PROF=$3; INT=$4; W=$5; H=$6; FPX=$7; FS=$8; TF=$9; shift 9
NUM=363; [ -n "$DISPNUM" ] && NUM=$DISPNUM
BIN=lunduke-terminal; [ -n "$LTERM" ] && BIN=$LTERM
[ -n "$FONTCONFIG_FILE" ] && export FONTCONFIG_FILE
export DISPLAY=:$NUM LIBGL_ALWAYS_SOFTWARE=1 NO_AT_BRIDGE=1 GDK_SCALE=$SC
HM=$(mktemp -d); mkdir -p $HM/config/gtk-3.0
printf 'menubar, menubar > menuitem { padding: 0; margin: 0; min-height: 0; min-width: 0; font-size: 1px; border: 0; }\n' > $HM/config/gtk-3.0/gtk.css
H3=$((H+3))
FOPT=""
[ "$FS" != "-" ] && FOPT="--frame-size $FS"
HOME=$HM XDG_CONFIG_HOME=$HM/config $BIN --profile $PROF --effects-intensity $INT --effects-quality full \
  --no-crt-animation --no-cursor-blink $FOPT --size $W"x"$H3 --font-px $FPX --geometry +0+0 "$@" \
  -e sh -c 'clear; cat '"$TF"'; sleep 60' >/dev/null 2>&1 &
P=$!
WID=$(xdotool search --sync --onlyvisible --pid $P 2>/dev/null | head -1)
sleep 2.5
xdotool windowfocus $WID; sleep 1.5
eval "$(xdotool getwindowgeometry --shell $WID)"
# xdotool reports device pixels: the window is (W x SCALE) by ((H+3) x SCALE).
if [ "$WIDTH" != "$((W*SC))" ] || [ "$HEIGHT" != "$((H3*SC))" ]; then echo "WRONG SIZE $OUT: window $WIDTH x $HEIGHT, wanted $((W*SC)) x $((H3*SC))" >&2; fi
ffmpeg -loglevel error -y -f x11grab -draw_mouse 0 -video_size $WIDTH"x"$HEIGHT -i :$NUM+$X,$Y -frames:v 1 "$OUT"
kill $P; wait $P 2>/dev/null
rm -rf $HM
