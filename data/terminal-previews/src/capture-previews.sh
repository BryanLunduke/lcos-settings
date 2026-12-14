#!/bin/bash
# Captures Lunduke Terminal for the Command Center Terminal page, at the exact size each picture is shown
# (scale 1) and as a real GDK_SCALE=2 render (the @2x pictures). Nothing is resized afterwards.
# usage: capture-previews.sh RAWDIR [FIRST_DISPLAY_NUMBER]   (uses three Xvfb displays, starting at 361)
# Env: LTERM (lunduke-terminal binary), FONTCONFIG_FILE (a fonts.conf that has the retro fonts),
#      KINDS (which pictures to capture, default "big card row cursor").
# It starts its own Xvfb servers and kills only the processes it started.
RAW=$1
[ -n "$RAW" ] || { echo "usage: capture-previews.sh RAWDIR [FIRST_DISPLAY_NUMBER]" >&2; exit 2; }
BASE=361; [ -n "$2" ] && BASE=$2
KINDS_DEFAULT="big card row cursor"; [ -z "$KINDS" ] && KINDS=$KINDS_DEFAULT
HERE=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$RAW"
T="$RAW/txt"; mkdir -p "$T"
printf '%s\n' "lcos@desk:~\$ ls" "Desktop   Documents" "Music     Pictures" "" "lcos@desk:~\$ uname -sr" "Linux 7.3.8-lunduke" "" > "$T/W8.txt"; printf 'lcos@desk:~$ ' >> "$T/W8.txt"
printf '%s\n' "lcos@desk:~\$ ls" "Desktop   Documents" "Music     Pictures" "" "lcos@desk:~\$ uname -sr" "Linux 7.3.8-lunduke" "" "lcos@desk:~\$ whoami" "bryan" "" > "$T/W11.txt"; printf 'lcos@desk:~$ ' >> "$T/W11.txt"
printf '%s\n' "lcos:~\$ ls" "Desktop  Docs" "Music    Videos" "" "lcos:~\$ uname -s" "Linux" "" > "$T/N8.txt"; printf 'lcos:~$ ' >> "$T/N8.txt"
printf '%s\n' "~\$ ls" "Desktop Docs" "Music   Videos" > "$T/C4.txt"; printf '~$ ' >> "$T/C4.txt"
printf '%s\n' "~\$ ls" "Desktop" > "$T/C3.txt"; printf '~$ ' >> "$T/C3.txt"
printf '%s\n' "~\$ ls" > "$T/C2.txt"; printf '~$ ' >> "$T/C2.txt"
printf '~$ ' > "$T/C1.txt"
printf '%s\n' "lcos:~\$ ls" "Desktop" > "$T/WARM.txt"; printf 'lcos:~$ ' >> "$T/WARM.txt"
X0=0; X1=0; X2=0
Xvfb ":$BASE" -screen 0 1280x1000x24 -nolisten tcp +extension GLX +render >/dev/null 2>&1 &
X0=$!
Xvfb ":$((BASE+1))" -screen 0 1280x1000x24 -nolisten tcp +extension GLX +render >/dev/null 2>&1 &
X1=$!
Xvfb ":$((BASE+2))" -screen 0 1280x1000x24 -nolisten tcp +extension GLX +render >/dev/null 2>&1 &
X2=$!
sleep 2
job() { # worker number 0..2
  local k=$1 n=0
  export DISPNUM=$((BASE+k))
  while IFS=$'\t' read -r id bf bfr bt cf cfr ct rf rfr rt; do
    case "$id" in ''|\#*) continue;; esac
    n=$((n+1)); [ $((n % 3)) -eq "$k" ] || continue
    for sc in 1 2; do
      suf=""; [ $sc = 2 ] && suf="@2x"
      for lv in 0 50 100; do
        case " $KINDS " in *" big "*) "$HERE/capture-shot.sh" "$RAW/big-$id-$lv$suf.png" $sc "$id" $lv 336 252 $bf "$bfr" "$T/$bt.txt";; esac
        case " $KINDS " in *" card "*) "$HERE/capture-shot.sh" "$RAW/card-$id-$lv$suf.png" $sc "$id" $lv 112 84 $cf "$cfr" "$T/$ct.txt";; esac
      done
      case " $KINDS " in *" row "*) "$HERE/capture-shot.sh" "$RAW/row-$id$suf.png" $sc "$id" 100 72 54 $rf "$rfr" "$T/$rt.txt";; esac
    done
  done < "$HERE/looks.tsv"
}
job 0 & J0=$!
job 1 & J1=$!
job 2 & J2=$!
wait $J0; wait $J1; wait $J2
# Cursor tiles: the DEC VT220 prompt with each cursor shape, effects off so the shapes are clean, 336x252, 16 px text.
export DISPNUM=$BASE
case " $KINDS " in *" cursor "*)
for sc in 1 2; do
  suf=""; [ $sc = 2 ] && suf="@2x"
  for c in block underline bar; do
    "$HERE/capture-shot.sh" "$RAW/cursor-$c$suf.png" $sc dec-vt220 0 336 252 16 28 "$T/W8.txt" --cursor-shape $c
  done
done;; esac
kill $X0 $X1 $X2
