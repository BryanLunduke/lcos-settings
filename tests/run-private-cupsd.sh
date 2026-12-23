#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Starts a private cupsd as the current user, the way the CUPS test suite
# does, for the printer integration test. Nothing touches /etc/cups or the
# system cupsd.
#
#   run-private-cupsd.sh CUPS_ROOT WORKDIR PORT
#
# CUPS_ROOT is a tree with usr/sbin/cupsd and usr/lib/cups (an extracted
# cups-daemon, cups, and cups-ipp-utils). Prints the cupsd PID on stdout.
set -eu
root=$1
work=$2
port=$3
mkdir -p "$work/conf/ppd" "$work/conf/ssl" "$work/spool/tmp" "$work/cache" "$work/state/certs" \
  "$work/log" "$work/bin/backend" "$work/bin/filter" "$work/bin/daemon" "$work/bin/cgi-bin" \
  "$work/bin/notifier" "$work/bin/monitor" "$work/bin/driver"
chmod 700 "$work/spool/tmp" "$work/state/certs"
for leaf in daemon filter cgi-bin notifier monitor driver; do
  if [ -d "$root/usr/lib/cups/$leaf" ]; then
    cp -a "$root/usr/lib/cups/$leaf/." "$work/bin/$leaf/" 2>/dev/null || true
  fi
done
for backend in ipp ipps http https socket lpd; do
  for from in "$root/usr/lib/cups/backend/$backend" "$root/usr/lib/cups/backend-available/$backend"; do
    if [ -e "$from" ]; then
      cp -L "$from" "$work/bin/backend/$backend"
      chmod 0755 "$work/bin/backend/$backend"
      break
    fi
  done
done
cat > "$work/conf/cupsd.conf" <<CONF
LogLevel debug
Listen 127.0.0.1:$port
Browsing No
DefaultAuthType None
WebInterface No
<Location />
  Order Allow,Deny
  Allow from all
</Location>
<Policy default>
  <Limit All>
    Order Allow,Deny
    Allow from all
  </Limit>
</Policy>
CONF
cat > "$work/conf/cups-files.conf" <<CONF
FileDevice Yes
Printcap /dev/null
User $(id -un)
Group $(id -gn)
SystemGroup $(id -gn)
ServerRoot $work/conf
StateDir $work/state
CacheDir $work/cache
DataDir $root/usr/share/cups
DocumentRoot $root/usr/share/cups/doc-root
RequestRoot $work/spool
TempDir $work/spool/tmp
ServerBin $work/bin
AccessLog $work/log/access_log
ErrorLog $work/log/error_log
PageLog $work/log/page_log
Sandboxing Relaxed
CONF
export CUPS_SERVERROOT="$work/conf"
LD_LIBRARY_PATH="$root/usr/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
  "$root/usr/sbin/cupsd" -f -c "$work/conf/cupsd.conf" -s "$work/conf/cups-files.conf" \
  >"$work/log/cupsd.out" 2>&1 &
echo $!
