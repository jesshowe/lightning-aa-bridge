#!/usr/bin/env bash
# Install lightning-aa-bridge onto the Pi you built it on (deploy-card.sh does the same job for a card in a USB reader).
# Run from the repo root:   sudo ./deploy-local.sh
# Copies files only. It does NOT start or enable the service, and does not touch Wi-Fi.
# ROOT=/some/dir installs into a scratch directory instead, to preview the result.
set -euo pipefail
ROOT="${ROOT:-}"
REPO="$(cd "$(dirname "$0")" && pwd)"
BIN="$REPO/build/aa-bridge"
[ -f "$BIN" ] || { echo "No $BIN - build first"; exit 1; }
[ -d "$REPO/scripts" ] && [ -d "$REPO/systemd" ] || { echo "Put this script in the repo root"; exit 1; }
[ -n "$ROOT" ] || [ "$(id -u)" = 0 ] || { echo "Run with sudo"; exit 1; }

# put MODE SRC DST : install a file, keeping a changed older copy as DST.prev
put() {
  local dst="$ROOT$3"
  if [ -f "$dst" ] && ! cmp -s "$2" "$dst"; then cp -pf "$dst" "$dst.prev"; fi
  install -D -m "$1" "$2" "$dst"
  echo "installed $3"
}

put 755 "$BIN" /usr/local/bin/aa-bridge
for s in setup snapshot health apwatch; do
  put 755 "$REPO/scripts/aa-bridge-$s.sh" "/usr/local/bin/aa-bridge-$s.sh"
done
put 644 "$REPO/systemd/aa-bridge.service"       /etc/systemd/system/aa-bridge.service
put 644 "$REPO/systemd/aa-bridge-btmon.service" /etc/systemd/system/aa-bridge-btmon.service
put 644 "$REPO/systemd/journald.conf.d/persist.conf" /etc/systemd/journald.conf.d/persist.conf
install -d -m 755 "$ROOT/var/lib/aa-bridge" "$ROOT/var/log"

# Config: only on the first install, so your edits survive a redeploy
CONF=/etc/aa-bridge/aa-bridge.conf
if [ -f "$ROOT$CONF" ]; then
  echo "kept      $CONF"
else
  put 600 "$REPO/config/aa-bridge.conf" "$CONF"
  PW="$(od -An -N8 -tx1 /dev/urandom | tr -d ' \n')"
  sed -i "s/^ap_password=.*/ap_password=$PW/" "$ROOT$CONF"
  echo "          random Wi-Fi password set: $PW"
fi

# Head-unit identity shown to the phone: the copy that aasdk's "make install" put in /etc/aasdk
if [ ! -f "$ROOT/etc/aa-bridge/hu_cert.pem" ]; then
  if [ -r /etc/aasdk/headunit.crt ] && [ -r /etc/aasdk/headunit.key ]; then
    put 644 /etc/aasdk/headunit.crt /etc/aa-bridge/hu_cert.pem
    put 600 /etc/aasdk/headunit.key /etc/aa-bridge/hu_key.pem
  else
    echo "WARNING: /etc/aasdk/headunit.* not found; run 'sudo make install' in aasdk/build"
  fi
fi

echo "aa-bridge $(md5sum "$BIN" | cut -c1-8)" > "$ROOT/etc/aa-bridge-build"
[ -n "$ROOT" ] || systemctl daemon-reload
echo "Done. Nothing has been started."
