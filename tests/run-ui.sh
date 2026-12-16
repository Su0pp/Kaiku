#!/bin/sh
# Runs tst_ui. Qt 6.4's software Shape renderer (the only one the offscreen test setup can use)
# now and then crashes with a signal while icons are drawn; the app itself uses the GPU renderers.
# A crash like that is run again (up to five times); a test that really fails is not.
bin="$1"
shift
try=1
while :; do
    "$bin" "$@"
    status=$?
    if [ "$status" -le 128 ] || [ "$try" -ge 5 ]; then
        exit "$status"
    fi
    echo "tst_ui died with signal $((status - 128)); running it again ($try/4)" >&2
    try=$((try + 1))
done
