#!/bin/sh
# "Flag an issue" (the flag tile of the control bar, config issue_flag_button): keep what the logs say right now.
# The daemon has already written the marker line "[Ui] ISSUE FLAGGED #n" to its log; this saves the log tails around it as
# one file, synced to the card at once: a power cut or a log rotation a moment later does not lose it.
# usage: aa-bridge-flag.sh N     Output: $LOGDIR/aa-bridge-flag-<boot>-<uptime s>.tgz (the newest 20 are kept)
# The clock may be wrong until the network is up: boot id + uptime are what line the file up with the logs.
N=${1:-0}; LOGDIR=${AAB_LOG_DIR:-/var/log}; TMP=${TMPDIR:-/run}
BOOT=$(cut -c1-8 /proc/sys/kernel/random/boot_id); UP=$(cut -d. -f1 /proc/uptime)
NAME=aa-bridge-flag-$BOOT-$(printf %06d "$UP"); D=$(mktemp -d "$TMP/aab-flag.XXXXXX") || exit 1
trap 'rm -rf "$D"' EXIT
mkdir "$D/$NAME"; O=$D/$NAME
{ echo "flag=$N"; echo "boot=$BOOT"; echo "uptime_s=$UP"; echo "clock=$(date '+%Y-%m-%dT%H:%M:%S%z')"; echo "build=$(cat /etc/aa-bridge-build 2>/dev/null)"; } > "$O/flag.txt"
tail -c 4000000 "$LOGDIR/aa-bridge.log" > "$O/aa-bridge.log" 2>/dev/null
# just after a rotation the interesting part is in the previous file
[ "$(stat -c %s "$LOGDIR/aa-bridge.log" 2>/dev/null || echo 0)" -lt 2000000 ] && tail -c 4000000 "$LOGDIR/aa-bridge.log.1" > "$O/aa-bridge.log.1" 2>/dev/null
tail -c 200000 "$LOGDIR/aa-bridge-health.log" > "$O/health.log" 2>/dev/null
b=$(ls -t "$LOGDIR"/aa-bridge-btmon-* 2>/dev/null | head -1); [ -n "$b" ] && tail -c 4000000 "$b" > "$O/$(basename "$b").tail"
timeout 20 journalctl -b -n 3000 -o short-monotonic --no-pager > "$O/journal.txt" 2>/dev/null
# (busybox tar has no -z)
tar cf - -C "$D" "$NAME" | gzip -c > "$D/out.tgz" && [ "$(stat -c %s "$D/out.tgz")" -gt 200 ] && cp "$D/out.tgz" "$LOGDIR/.$NAME.tmp" && mv "$LOGDIR/.$NAME.tmp" "$LOGDIR/$NAME.tgz" || exit 1
sync "$LOGDIR/$NAME.tgz" "$LOGDIR" "$LOGDIR/aa-bridge.log" 2>/dev/null
ls -t "$LOGDIR"/aa-bridge-flag-*.tgz | tail -n +21 | while read -r f; do rm -f "$f" "$f.sent"; done
echo "[flag] #$N saved: $LOGDIR/$NAME.tgz ($(stat -c %s "$LOGDIR/$NAME.tgz") bytes)"
# optional builder's hook (e.g. send it somewhere); absent in a stock image
[ -x /usr/local/bin/aa-bridge-flag-local.sh ] && /usr/local/bin/aa-bridge-flag-local.sh "$LOGDIR/$NAME.tgz"
exit 0
