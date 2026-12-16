#!/bin/sh
dir="$(dirname "$0")"
echo "$@" >> "$dir/args.log"
out=""
prev=""
for a in "$@"; do
  if [ "$prev" = "-P" ]; then out="$a"; fi
  prev="$a"
  url="$a"
done
mkdir -p "$out"
case "$url" in
  *fail*)
    echo "[youtube] abc: Downloading webpage"
    echo "ERROR: [youtube] abc: Video unavailable"
    exit 1 ;;
  *slow*)
    echo "[download] Destination: $out/Slow.webm"
    echo "[download]  10.0% of 3.00MiB at 1.00MiB/s ETA 00:03"
    sleep 30
    exit 0 ;;
  *list*)
    for n in 1 2; do
      echo "[download] Downloading item $n of 2"
      echo "[download] Destination: $out/Song $n.webm"
      echo "[download]  50.0% of 3.00MiB at 1.50MiB/s ETA 00:01"
      echo "[download] 100% of 3.00MiB in 00:02 at 1.50MiB/s"
      echo "[ExtractAudio] Destination: $out/Song $n.mp3"
      echo x > "$out/Song $n.mp3"
    done
    exit 0 ;;
  *)
    echo "[youtube] abc: Downloading webpage"
    echo "[download] Destination: $out/Some Song.webm"
    echo "[download]   0.0% of 3.00MiB at Unknown B/s ETA Unknown"
    echo "[download]  50.0% of 3.00MiB at 1.50MiB/s ETA 00:01"
    echo "[download] 100% of 3.00MiB in 00:02 at 1.50MiB/s"
    echo "[ExtractAudio] Destination: $out/Some Song.mp3"
    echo "[Metadata] Adding metadata to \"$out/Some Song.mp3\""
    echo x > "$out/Some Song.mp3"
    exit 0 ;;
esac
