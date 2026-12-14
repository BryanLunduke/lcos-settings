#!/bin/bash
# Captures Lunduke Terminal looks for the Command Center Terminal page.
# usage: capture-previews.sh OUTDIR [DISPLAY_NUMBER]
# Env: LTERM (lunduke-terminal binary, default lunduke-terminal),
#      FONTCONFIG_FILE (a fonts.conf that has the retro fonts).
# Starts its own Xvfb and kills only the processes it started.
OUT=$1
[ -n "$OUT" ] || { echo "usage: capture-previews.sh OUTDIR [DISPLAY_NUMBER]" >&2; exit 2; }
NUM=$2
[ -n "$NUM" ] || NUM=361
BIN=$LTERM
[ -n "$BIN" ] || BIN=lunduke-terminal
mkdir -p "$OUT"
TMPHOME=$(mktemp -d)
export DISPLAY=:$NUM LIBGL_ALWAYS_SOFTWARE=1 NO_AT_BRIDGE=1 XDG_CONFIG_HOME=$TMPHOME/config HOME=$TMPHOME
Xvfb ":$NUM" -screen 0 1280x1000x24 -nolisten tcp +extension GLX +render >/dev/null 2>&1 &
XPID=$!
sleep 2
TXT='clear; printf "lcos@desk:~\$ ls\nDesktop    Documents  Downloads\nMusic      Pictures   Videos\n\nlcos@desk:~\$ uname -sr\nLinux 7.3.8-lunduke\n\nlcos@desk:~\$ "; sleep 120'
shot() { # name profile intensity [options]
  local name=$1 prof=$2 inten=$3; shift 3
  "$BIN" --profile "$prof" --effects-intensity "$inten" --effects-quality full --no-crt-animation \
    --hide-menubar --geometry +0+0 "$@" -e sh -c "$TXT" >/dev/null 2>&1 &
  local P=$!
  local W; W=$(xdotool search --sync --onlyvisible --pid $P 2>/dev/null | head -1)
  sleep 4
  eval "$(xdotool getwindowgeometry --shell "$W")"
  ffmpeg -loglevel error -y -f x11grab -draw_mouse 0 -video_size "$WIDTH"x"$HEIGHT" -i ":$NUM+$X,$Y" \
    -frames:v 1 "$OUT/$name.png"
  kill $P; wait $P 2>/dev/null
}
for p in plain amber green green-scanlines ibm-dos ibm-3278 vintage futuristic paper-white pixel-8bit \
         pixel-hires-mono pixel-16bit pixel-40col ibm-5151 ibm-5153 dec-vt220 commodore-1702 apple-ii modern; do
  for i in 0 50 100; do shot "$p-$i" $p $i; done
done
for c in block underline bar; do shot "cursor-$c" dec-vt220 100 --cursor-shape $c --no-cursor-blink; done
ffmpeg -loglevel error -y -f x11grab -draw_mouse 0 -framerate 30 -video_size 760x580 -i ":$NUM+0,0" -t 4 \
  "$OUT/warmup-%03d.png" &
F=$!
sleep 0.3
"$BIN" --profile dec-vt220 --effects-quality full --crt-animation --hide-menubar --geometry +0+0 \
  -e sh -c "$TXT" >/dev/null 2>&1 &
P=$!
wait $F
kill $P; wait $P 2>/dev/null
kill $XPID
rm -rf "$TMPHOME"
