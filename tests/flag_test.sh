#!/bin/sh
# scripts/aa-bridge-flag.sh against a scratch log directory: contents, rotation case, keep-20 limit.
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; F=0
ok() { if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; F=1; fi; }
run() { AAB_LOG_DIR=$T TMPDIR=$T sh scripts/aa-bridge-flag.sh "$1" > "$T/out" 2>&1; }
head -c 6000000 /dev/zero | tr '\0' 'x' > "$T/aa-bridge.log"; echo "[Ui] ISSUE FLAGGED #1" >> "$T/aa-bridge.log"; echo previous > "$T/aa-bridge.log.1"
run 1; f=$(ls "$T"/aa-bridge-flag-*.tgz | head -1)
ok "snapshot written" '[ -s "$f" ] && gzip -t "$f"'
ok "holds the marker" 'tar xOzf "$f" --wildcards "*/aa-bridge.log" | grep -aq "ISSUE FLAGGED #1"'
ok "log tail bounded" '[ "$(tar xOzf "$f" --wildcards "*/aa-bridge.log" | wc -c)" -eq 4000000 ]'
ok "flag.txt has number and boot" 'tar xOzf "$f" --wildcards "*/flag.txt" | grep -q "^flag=1" && tar xOzf "$f" --wildcards "*/flag.txt" | grep -q "^boot="'
ok "no previous part needed" '! tar tzf "$f" | grep -q "log.1"'
rm -f "$f"; echo short > "$T/aa-bridge.log"; run 2; f=$(ls "$T"/aa-bridge-flag-*.tgz | head -1)
ok "just rotated: previous part included" 'tar xOzf "$f" --wildcards "*/aa-bridge.log.1" | grep -q previous'
i=0; while [ $i -lt 25 ]; do touch -d "2020-01-01 00:00:$(printf %02d $i)" "$T/aa-bridge-flag-old-$i.tgz"; i=$((i+1)); done; run 3
ok "keeps 20, newest first" '[ "$(ls "$T"/aa-bridge-flag-*.tgz | wc -l)" -eq 20 ] && [ ! -e "$T/aa-bridge-flag-old-0.tgz" ]'
ok "no scratch left" '[ -z "$(ls -d "$T"/aab-flag.* 2>/dev/null)" ]'
[ $F = 0 ] && echo "FLAG TEST: ALL PASSED" || exit 1
