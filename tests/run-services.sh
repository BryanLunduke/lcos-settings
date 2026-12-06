#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Runs the service tests against stand-ins, never the real system services:
#   * a private bus used as the system bus, with python-dbusmock's
#     NetworkManager and BlueZ templates on it,
#   * tests/dbusmock/bluez5_obex_lcos.py (obexd) on a private session bus,
#   * a private cupsd (LCOS_TEST_CUPS_ROOT or /usr/sbin/cupsd) on a loopback
#     port, with tests/mock-ipp-printer.py as an IPP Everywhere printer.
# A part whose tools are missing is skipped. If every part is missing the
# test exits 77 (skipped).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
binary=$1
work=$(mktemp -d)
pids=""
cleanup() {
  for pid in $pids; do
    kill "$pid" 2>/dev/null || true
  done
  for pid in $pids; do
    wait "$pid" 2>/dev/null || true
  done
  # cupsd is not our child, so wait does not cover it; give it time to
  # finish writing its cache before the work tree goes.
  for pid in $pids; do
    for _ in $(seq 1 50); do
      kill -0 "$pid" 2>/dev/null || break
      sleep 0.1
    done
  done
  rm -rf "$work" 2>/dev/null || { sleep 1; rm -rf "$work"; }
}
trap cleanup EXIT INT TERM

if [ -z "${LCOS_SERVICES_BUS:-}" ]; then
  export LCOS_SERVICES_BUS=1
  unset DBUS_SESSION_BUS_ADDRESS
  exec dbus-run-session -- "$0" "$@"
fi

parts=0
if python3 -c 'import dbusmock' 2>/dev/null; then
  dbus-daemon --session --fork --nopidfile --print-address=3 --print-pid=4 3>"$work/bus.addr" 4>"$work/bus.pid"
  bus_pid=$(cat "$work/bus.pid")
  pids="$pids $bus_pid"
  DBUS_SYSTEM_BUS_ADDRESS=$(cat "$work/bus.addr")
  export DBUS_SYSTEM_BUS_ADDRESS
  python3 -m dbusmock --system --template "$here/dbusmock/networkmanager_lcos.py" >"$work/nm.log" 2>&1 &
  pids="$pids $!"
  python3 -m dbusmock --system --template bluez5 >"$work/bluez.log" 2>&1 &
  pids="$pids $!"
  python3 -m dbusmock --session --template "$here/dbusmock/bluez5_obex_lcos.py" >"$work/obex.log" 2>&1 &
  pids="$pids $!"
  for _ in $(seq 1 50); do
    if busctl --address="$DBUS_SYSTEM_BUS_ADDRESS" list 2>/dev/null | grep -q org.bluez &&
       busctl --address="$DBUS_SYSTEM_BUS_ADDRESS" list 2>/dev/null | grep -q org.freedesktop.NetworkManager &&
       busctl --address="$DBUS_SESSION_BUS_ADDRESS" list 2>/dev/null | grep -q org.bluez.obex; then
      break
    fi
    sleep 0.1
  done
  export LCOS_TEST_NM_MOCK=1 LCOS_TEST_BLUEZ_MOCK=1
  parts=$((parts + 1))
else
  echo "SKIP: python3-dbusmock is not importable; NetworkManager and BlueZ parts skipped"
fi

cups_root=${LCOS_TEST_CUPS_ROOT:-}
if [ -z "$cups_root" ] && [ -x /usr/sbin/cupsd ]; then
  cups_root=/
fi
if [ -n "$cups_root" ] && [ -x "$cups_root/usr/sbin/cupsd" ]; then
  port=$(python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1])')
  printer_port=$(python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1])')
  cups_pid=$("$here/run-private-cupsd.sh" "$cups_root" "$work/cups" "$port")
  pids="$pids $cups_pid"
  python3 "$here/mock-ipp-printer.py" "$printer_port" >"$work/ipp.log" 2>&1 &
  pids="$pids $!"
  for _ in $(seq 1 50); do
    if python3 -c "import socket,sys; socket.create_connection(('127.0.0.1',$port),0.2); socket.create_connection(('127.0.0.1',$printer_port),0.2)" 2>/dev/null; then
      break
    fi
    sleep 0.1
  done
  export CUPS_SERVER="127.0.0.1:$port"
  export LCOS_TEST_CUPS=1 LCOS_TEST_IPP_PRINTER="ipp://127.0.0.1:$printer_port/ipp/print"
  parts=$((parts + 1))
else
  echo "SKIP: no cupsd (set LCOS_TEST_CUPS_ROOT to an extracted cups tree); CUPS part skipped"
fi

if [ "$parts" -eq 0 ]; then
  exit 77
fi
status=0
"$binary" || status=$?
if [ "$status" -ne 0 ] && [ -n "${LCOS_TEST_CUPS:-}" ]; then
  tail -n 40 "$work/cups/log/error_log" 2>/dev/null || true
fi
exit "$status"
