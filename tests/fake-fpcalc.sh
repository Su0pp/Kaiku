#!/bin/sh
# Stands in for Chromaprint's fpcalc: fpcalc -json -length 120 FILE
for a in "$@"; do f="$a"; done
case "$f" in
  *broken*) echo "ERROR: Error decoding audio frame" >&2; exit 2 ;;
esac
echo "{\"duration\": 3, \"fingerprint\": \"AQAA$(basename "$f" | tr -c 'A-Za-z0-9' '_')\"}"
