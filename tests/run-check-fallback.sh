#!/bin/sh
# Regression test for the checked-box fallback (H1).
#
# When the SVG pixbuf loader is missing, Command Center draws its own check.
# That check used to be written to $XDG_CACHE_HOME/lcos-settings/check-symbolic.png,
# which followed a symlink and aborted startup on a read-only home. It is now
# kept in memory. This test forces the fallback path and checks both cases.
#
# Usage: run-check-fallback.sh /path/to/lcos-settings
set -u

BIN=$1
case "$BIN" in /*) ;; *) BIN=$(pwd)/$BIN ;; esac

WORK=$(mktemp -d)
trap 'chmod -R u+w "$WORK" 2>/dev/null; rm -rf "$WORK"' EXIT

# Pixbuf loaders without SVG, so the Adwaita check-symbolic.svg cannot load
# and the fallback always runs, even where librsvg is installed.
SYS_CACHE=$(pkg-config --variable=gdk_pixbuf_cache_file gdk-pixbuf-2.0 2>/dev/null)
if [ -z "$SYS_CACHE" ] || [ ! -f "$SYS_CACHE" ]; then
  SYS_CACHE=$(ls /usr/lib/*/gdk-pixbuf-2.0/*/loaders.cache /usr/lib/gdk-pixbuf-2.0/*/loaders.cache 2>/dev/null | head -n 1)
fi
if [ -z "$SYS_CACHE" ] || [ ! -f "$SYS_CACHE" ]; then
  echo "SKIP: no gdk-pixbuf loaders.cache found"
  exit 77
fi
awk 'BEGIN { skip = 0 }
     /^#/ { skip = (tolower($0) ~ /svg/) ? 1 : 0; if (!skip) print; next }
     /^[[:space:]]*$/ { skip = 0; print; next }
     !skip { print }' "$SYS_CACHE" > "$WORK/loaders.cache"
if grep -qi svg "$WORK/loaders.cache"; then
  echo "FAIL: could not drop the SVG loader from $SYS_CACHE"
  exit 1
fi

fail=0

# launch HOME_DIR LOG: start the app, give it time to draw, stop it.
launch() {
  h=$1
  log=$2
  mkdir -p "$h/run"
  chmod 700 "$h/run"
  env HOME="$h" XDG_CACHE_HOME="$h/.cache" XDG_CONFIG_HOME="$h/.config" \
      XDG_RUNTIME_DIR="$h/run" GDK_PIXBUF_MODULE_FILE="$WORK/loaders.cache" \
      "$BIN" startup > "$log" 2>&1 &
  pid=$!
  sleep 3
  if kill -0 "$pid" 2>/dev/null; then
    alive=yes
  else
    alive=no
  fi
  kill -TERM "$pid" 2>/dev/null
  wait "$pid"
  rc=$?
}

warns() {
  grep -E 'Theme parsing error|parsing-error|CRITICAL|Could not load a pixbuf|unhandled exception' "$1" || true
}

# 1. A symlinked cache file must not be followed.
S="$WORK/symlink"
mkdir -p "$S/.cache/lcos-settings" "$S/.config"
printf 'CANARY-ORIGINAL-CONTENT\n' > "$WORK/canary.txt"
before=$(sha256sum "$WORK/canary.txt" | cut -d' ' -f1)
ln -s "$WORK/canary.txt" "$S/.cache/lcos-settings/check-symbolic.png"
launch "$S" "$WORK/symlink.log"
after=$(sha256sum "$WORK/canary.txt" | cut -d' ' -f1)
if [ "$before" != "$after" ]; then
  echo "FAIL: symlink case overwrote the canary ($before -> $after)"
  fail=1
elif [ ! -L "$S/.cache/lcos-settings/check-symbolic.png" ]; then
  echo "FAIL: symlink case replaced the symlinked cache file"
  fail=1
elif [ "$alive" != yes ] || [ "$rc" -ne 0 ]; then
  echo "FAIL: symlink case did not stay up and exit cleanly (alive=$alive rc=$rc)"
  fail=1
else
  echo "ok: symlinked check-symbolic.png left the canary unchanged"
fi
if [ -n "$(warns "$WORK/symlink.log")" ]; then
  echo "FAIL: symlink case logged warnings:"
  warns "$WORK/symlink.log"
  fail=1
fi

# 2. A read-only home and cache must not abort startup.
R="$WORK/readonly"
mkdir -p "$R/.cache/lcos-settings" "$R/.config" "$R/run"
chmod 700 "$R/run"
chmod -R 0555 "$R/.cache" "$R/.config" "$R"
launch "$R" "$WORK/readonly.log"
chmod -R u+w "$R"
if [ "$alive" != yes ] || [ "$rc" -ne 0 ]; then
  echo "FAIL: read-only home aborted startup (alive=$alive rc=$rc)"
  cat "$WORK/readonly.log"
  fail=1
elif [ -e "$R/.cache/lcos-settings/check-symbolic.png" ]; then
  echo "FAIL: read-only case wrote check-symbolic.png"
  fail=1
else
  echo "ok: read-only home started and exited cleanly (rc=$rc)"
fi
if [ -n "$(warns "$WORK/readonly.log")" ]; then
  echo "FAIL: read-only case logged warnings:"
  warns "$WORK/readonly.log"
  fail=1
fi

# 3. A normal home must not get a cache file either.
N="$WORK/normal"
mkdir -p "$N/.cache" "$N/.config"
launch "$N" "$WORK/normal.log"
if [ -e "$N/.cache/lcos-settings/check-symbolic.png" ]; then
  echo "FAIL: fallback still wrote $N/.cache/lcos-settings/check-symbolic.png"
  fail=1
elif [ "$alive" != yes ] || [ "$rc" -ne 0 ]; then
  echo "FAIL: normal case did not stay up and exit cleanly (alive=$alive rc=$rc)"
  fail=1
else
  echo "ok: normal home wrote no check-symbolic.png"
fi
if [ -n "$(warns "$WORK/normal.log")" ]; then
  echo "FAIL: normal case logged warnings:"
  warns "$WORK/normal.log"
  fail=1
fi

exit $fail
