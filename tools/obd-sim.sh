#!/bin/sh
# Switch the simulated OBD adapter on or off (survives reboots, so it works in a parked car). INVENTED numbers: turn it off before driving.
#   sudo tools/obd-sim.sh on [mache|lightning] [demo|drive|charge]   |   sudo tools/obd-sim.sh off
set -e
U=aa-bridge-obdsim.service; REAL=aa-bridge-ble.service; BIN=/usr/local/bin/aa-bridge-obdsim; HERE=$(cd "$(dirname "$0")" && pwd)
has_real() { systemctl cat "$REAL" >/dev/null 2>&1; }
[ "$(id -u)" = 0 ] || { echo "run it with sudo"; exit 1; }
case "$1" in
on)
  V=${2:-mache}; M=${3:-demo}
  case "$V" in mache|lightning) ;; *) echo "vehicle: mache or lightning"; exit 2;; esac
  case "$M" in demo|drive|charge) ;; *) echo "mode: demo, drive or charge"; exit 2;; esac
  T=$(mktemp); g++ -O2 -std=c++17 "$HERE/obd-sim.cpp" -o "$T"; install -m755 "$T" "$BIN"; rm -f "$T"
  cat > /etc/systemd/system/$U <<EOF
[Unit]
Description=SIMULATED OBD adapter for aa-bridge (invented numbers)
Before=aa-bridge.service
[Service]
ExecStart=$BIN --vehicle $V --mode $M
Restart=on-failure
RestartSec=2
[Install]
WantedBy=multi-user.target
EOF
  systemctl daemon-reload
  if has_real; then systemctl disable --now "$REAL"; fi
  systemctl enable "$U"; systemctl restart "$U"; sleep 1
  systemctl is-active "$U"; journalctl -u "$U" -n 2 --no-pager -o cat
  echo "Simulated data is ON until you run: sudo tools/obd-sim.sh off";;
off)
  systemctl disable --now "$U" 2>/dev/null || true
  rm -f /etc/systemd/system/$U "$BIN"; systemctl daemon-reload
  if has_real; then systemctl enable --now "$REAL"; echo "real OBD adapter script is back on"; fi
  echo "Simulated data is OFF";;
*) echo "usage: sudo $0 on [mache|lightning] [demo|drive|charge] | off"; exit 2;;
esac
